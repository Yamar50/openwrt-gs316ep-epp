// SPDX-License-Identifier: GPL-2.0-only
// NETGEAR GS316EP EP1. No route or register values are accepted from userspace.
// Learn only routed IPv4/IPv6 packets seen after the approved forward policy.
#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/seq_file.h>
#include <linux/etherdevice.h>
#include <linux/if_vlan.h>
#include <linux/if_bridge.h>
#include <linux/inetdevice.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>
#include <linux/netfilter_ipv4.h>
#include <net/arp.h>
#include <net/addrconf.h>
#include <net/ip6_route.h>
#include <net/ndisc.h>
#include <linux/netfilter_ipv6.h>
#include <net/ip.h>
#include <net/ip_fib.h>
#include <net/fib_notifier.h>
#include <net/netevent.h>
#include <net/route.h>
#include "otto_dsa.h"
#include "ep1_hw.h"

#define CHECK_MS 500
#define LEASE (6*HZ)
#define REFRESH (90*HZ)
static struct otto_dsa_priv *sw;
static struct net_device *port;
static struct dentry *dir;
static DEFINE_SPINLOCK(q_lock);
static DEFINE_MUTEX(control_lock);
static struct ep_hw hw;
/* SPDX-License-Identifier: GPL-2.0-only
 * Family, bridge and SVI bindings precede this check. IPv4 may use
 * explicit next hops, including a separate gateway on the return path.
 * Do not guess either address before the first successful FIB lookup.
 */
struct ep_binding {
    u64 src, dst;
    u32 forward, reverse;
};
static bool ep_affected(const struct ep_key *key, const struct ep_binding *pin,
                        bool v6, u16 vid, const u32 address[4])
{
    if (!vid || key->v6!=v6 || (vid!=key->in_vid && vid!=key->out_vid))
        return false;
    if (v6)
        return !memcmp(address,vid==key->in_vid ? key->src6 : key->dst6,16);
    if (!pin->src)
        return true;
    return address[0]==(vid==key->in_vid ? pin->reverse : pin->forward);
}

/* A replacement endpoint requires a new Linux-forwarded observation. */
static bool ep_matches(const struct ep_binding *pin,const struct ep_path *a,u32 reverse)
{
    return !pin->src || (pin->src==a->source && pin->dst==a->mac &&
                         pin->forward==a->via && pin->reverse==reverse);
}

static atomic_t adj_dirty=ATOMIC_INIT(0);
static struct candidate {
    struct ep_binding pin;
    struct ep_key key;
    unsigned long until;
} learned[EP_CAP], copy[EP_CAP];
static struct ep_path plan[EP_CAP];
static unsigned int queued;
static unsigned long deadline;
static atomic_t invalid=ATOMIC_INIT(0);
static atomic_t identity_lost=ATOMIC_INIT(0);
static bool learning, stopping, fatal;
static const char *mode="disabled", *reason="disabled";
static int seen, last_error;
static unsigned int updates, withdrawn, failures;
#include "zone.h"
static atomic64_t cpu = ATOMIC64_INIT(0);
static struct ep_zone zone;
static atomic64_t overflow=ATOMIC64_INIT(0);
static void ep_sync(struct work_struct *w);
static DECLARE_DELAYED_WORK(worker,ep_sync);

/* Writer: control_lock and q_lock. Readers hold either lock. */
static bool permitted(u16 vid)
{
    return ep_index(&zone,vid)>0;
}
static u16 ep_vid(const struct net_device *d)
{
    const struct net_device *lower;
    u16 vid;
    if (!d || !net_eq(dev_net(d),&init_net) || !is_vlan_dev(d) ||
        vlan_dev_vlan_proto(d)!=htons(ETH_P_8021Q))
        return 0;
    lower=vlan_dev_real_dev(d);
    if (!lower || !netif_is_bridge_master(lower) || !net_eq(dev_net(lower),&init_net))
        return 0;
    vid=vlan_dev_vlan_id(d);
    return ep_bound(&zone,vid,d->ifindex,lower->ifindex) ? vid : 0;
}
static bool devices_match(const struct ep_zone *z)
{
    bool ok=true;
    struct net_device *lower;
    rcu_read_lock();
    lower=dev_get_by_index_rcu(&init_net,z->bridge);
    if (!lower || !netif_is_bridge_master(lower))
        ok=false;
    for (int i=0;ok && i<z->size;i++) {
        struct net_device *v=dev_get_by_index_rcu(&init_net,z->svi[i].index);
        if (!v || !is_vlan_dev(v) || vlan_dev_real_dev(v)!=lower ||
            vlan_dev_vlan_proto(v)!=htons(ETH_P_8021Q) ||
            vlan_dev_vlan_id(v)!=z->svi[i].vid)
            ok=false;
    }
    rcu_read_unlock();
    return ok;
}

/* SPDX-License-Identifier: GPL-2.0-only */
static void invalidate(void);
static bool six, four;
static atomic64_t cpu6=ATOMIC64_INIT(0);

static bool packet6(struct sk_buff *skb,struct ep_key *k)
{
    const struct ipv6hdr *ip=ipv6_hdr(skb);
    __be16 buf[2], *ports;
    if (ip->version!=6 || !ip->hop_limit || !ip->payload_len)
        return false;
    k->v6=true;
    k->proto=ip->nexthdr;
    if (k->proto==IPPROTO_TCP || k->proto==IPPROTO_UDP) {
        ports=skb_header_pointer(skb,skb_network_offset(skb)+sizeof(*ip),sizeof(buf),buf);
        if (!ports) return false;
        k->sport=ntohs(ports[0]);
        k->dport=ntohs(ports[1]);
    } else if (k->proto!=IPPROTO_ICMPV6)
        return false;
    for (int i=0;i<4;i++) {
        k->src6[i]=ntohl(ip->saddr.s6_addr32[i]);
        k->dst6[i]=ntohl(ip->daddr.s6_addr32[i]);
    }
    return true;
}

/* Revalidate IPv6 peers while traffic bypasses the host. All bookkeeping
 * belongs to control_lock. Store no pointers across a reconciliation. */
struct ep_probe6 {
    int index;
    struct in6_addr ip;
    unsigned long retry;
};
static struct ep_probe6 probes6[2*EP_CAP];
static unsigned long window6;
static unsigned int burst6, queries6, stale6;

/* Account for both ends of every flow, including many flows to one peer.
 * A full table or a busy window defers work. Neither implies reachability. */
static bool budget6(int index,const struct in6_addr *ip,unsigned long now)
{
    struct ep_probe6 *free_slot=NULL;
    if (!burst6 || time_after_eq(now,window6)) {
        window6=now+HZ;
        burst6=0;
    }
    if (burst6>=16) return false;
    for (unsigned int i=0;i<2*EP_CAP;i++) {
        struct ep_probe6 *p=&probes6[i];
        if (!p->index || time_after_eq(now,p->retry)) {
            if (!free_slot) free_slot=p;
        } else if (p->index==index && ipv6_addr_equal(&p->ip,ip)) {
            return false;
        }
    }
    if (!free_slot) return false;
    *free_slot=(struct ep_probe6){index,*ip,now+2*HZ};
    burst6++;
    return true;
}

static bool due6(unsigned long now,unsigned long confirmed,int lifetime)
{
    if (lifetime<=0) return false;
    return time_after_eq(now,confirmed+clamp_t(unsigned long,lifetime/2,HZ,15*HZ));
}

/* Hold a reference and RCU, never the neighbour lock, queue or ASIC locks.
 * Let Linux select the source and issue NS. Only the kernel's NUD state
 * decides admission; transmission itself never refreshes a confirmation. */
static void recheck6(struct neighbour *n,const struct in6_addr *ip,u8 state)
{
    if (!READ_ONCE(learning) || READ_ONCE(stopping) ||
        time_after_eq(jiffies,deadline) || atomic_read(&invalid) ||
        READ_ONCE(n->dead) || READ_ONCE(n->nud_state)!=state ||
        !n->ops || !n->ops->solicit ||
        !budget6(n->dev->ifindex,ip,jiffies)) return;
    if (state==NUD_STALE) {
        stale6++;
        neigh_event_send_probe(n,NULL,false);
    } else if (state==NUD_REACHABLE) {
        queries6++;
        local_bh_disable();
        n->ops->solicit(n,NULL);
        local_bh_enable();
    }
}

static int nd6_show(struct seq_file *s,void *v)
{
    mutex_lock(&control_lock);
    seq_printf(s,"ns_requests=%u stale_requests=%u\n",queries6,stale6);
    mutex_unlock(&control_lock);
    return 0;
}
DEFINE_SHOW_ATTRIBUTE(nd6);

static bool attached6(const struct in6_addr *ip,struct net_device *dev,u64 *mac)
{
    struct neighbour *n;
    bool ok=false,request;
    u8 state;
    struct inet6_dev *idev=__in6_dev_get(dev);
    struct flowi6 fl={.daddr=*ip};
    struct dst_entry *dst;
    struct rt6_info *rt;
    struct fib6_info *f;
    if (!idev || !READ_ONCE(idev->cnf.forwarding) || idev->cnf.disable_ipv6 ||
        !netif_running(dev) || !netif_carrier_ok(dev) || dev->mtu!=1500 ||
        ether_addr_to_u64(dev->dev_addr)!=ep_router ||
        !ipv6_chk_prefix(ip,dev) || ipv6_chk_addr(&init_net,ip,NULL,0))
        return false;
    dst=ip6_route_output_flags(&init_net,NULL,&fl,0);
    if (!dst || IS_ERR(dst))
        return false;
    if (!dst->error && dst->dev==dev && !dst->lwtstate && dst_mtu(dst)>=1500) {
        rt=dst_rt6_info(dst);
        f=rcu_dereference(rt->from);
        ok=f && f->fib6_table && f->fib6_table->tb6_id==RT_TABLE_MAIN &&
           f->fib6_type==RTN_UNICAST && !f->fib6_nsiblings && !f->nh &&
           f->fib6_dst.plen && !f->fib6_src.plen &&
           ipv6_addr_any(&rt->rt6i_gateway) &&
           !(rt->rt6i_flags & (RTF_GATEWAY|RTF_REJECT|RTF_LOCAL|RTF_ANYCAST));
    }
    dst_release(dst);
    if (!ok) return false;
    n=neigh_lookup(&nd_tbl,ip,dev);
    if (!n) return false;
    read_lock_bh(&n->lock);
    state=n->nud_state;
    ok=!n->dead && is_valid_ether_addr(n->ha) && !(n->flags&NTF_ROUTER) &&
       ether_addr_to_u64(n->ha)!=ep_router;
    request=ok && (state==NUD_STALE ||
        (state==NUD_REACHABLE && due6(jiffies,READ_ONCE(n->confirmed),
                                           READ_ONCE(n->parms->reachable_time))));
    ok=ok && (state==NUD_REACHABLE || state==NUD_PERMANENT);
    if (ok) *mac=ether_addr_to_u64(n->ha);
    read_unlock_bh(&n->lock);
    if (request) recheck6(n,ip,state);
    neigh_release(n);
    return ok;
}
static bool path6(struct ep_path *a,struct net_device *in,struct net_device *out)
{
    struct in6_addr src,dst;
    if (!six || !in || !out || !READ_ONCE(init_net.ipv6.devconf_all->forwarding))
        return false;
    for (int i=0;i<4;i++) {
        src.s6_addr32[i]=htonl(a->key.src6[i]);
        dst.s6_addr32[i]=htonl(a->key.dst6[i]);
    }
    /* Recheck both peers even if the first one is stale. */
    bool from=attached6(&src,in,&a->source);
    bool to=attached6(&dst,out,&a->mac);
    return from && to;
}

/* The single-row IPv6 template lacks a VID field. Require one untagged PVID, no
 * other membership. Cache only within a single locked reconciliation. */
static bool access6(int p,u16 vid,u32 *checked)
{
    struct net_device *d=sw->ports[p].dp->user;
    struct bridge_vlan_info info={};
    struct net_device *br;
    bool ok=false;
    if (*checked & BIT(p)) return true;
    rcu_read_lock();
    br=netdev_master_upper_dev_get_rcu(d);
    if (!br || !br_vlan_enabled(br) || br_vlan_get_info_rcu(d,vid,&info) ||
        !(info.flags&BRIDGE_VLAN_INFO_UNTAGGED) || !(info.flags&BRIDGE_VLAN_INFO_PVID))
        goto done;
    for (int v=1;v<4095;v++)
        if (v!=vid && br_vlan_get_info_rcu(d,v,&info)!=-ENOENT)
            goto done;
    *checked |= BIT(p);
    ok=true;
done:
    rcu_read_unlock();
    return ok;
}
static int address6_changed(struct notifier_block *nb,unsigned long ev,void *arg)
{
    struct inet6_ifaddr *ifa=arg;
    if (net_eq(dev_net(ifa->idev->dev),&init_net) && READ_ONCE(six))
        invalidate();
    return NOTIFY_DONE;
}
static struct notifier_block addr6_nb={.notifier_call=address6_changed};

static unsigned int observe(void *unused, struct sk_buff *skb, const struct nf_hook_state *s)
{
    const struct iphdr *ip;
    struct ep_key k;
    u16 in,out;
    const struct net_device *lower;
    if (!s->in || !s->out || !is_vlan_dev(s->in) || !is_vlan_dev(s->out) ||
        vlan_dev_vlan_proto(s->in)!=htons(ETH_P_8021Q) ||
        vlan_dev_vlan_proto(s->out)!=htons(ETH_P_8021Q))
        return NF_ACCEPT;
    lower=vlan_dev_real_dev(s->in);
    if (!lower || lower!=vlan_dev_real_dev(s->out) || !netif_is_bridge_master(lower))
        return NF_ACCEPT;
    in=vlan_dev_vlan_id(s->in);
    out=vlan_dev_vlan_id(s->out);
    if (!in || !out || in==out || in>=4095 || out>=4095)
        return NF_ACCEPT;
    /* Keep counting CPU paths during an intentional offload suspension.
     * The zone is checked separately, under q_lock, before learning. */
    atomic64_inc(s->pf==NFPROTO_IPV6?&cpu6:&cpu);
    if (!READ_ONCE(learning) || skb->mark || skb->encapsulation)
        return NF_ACCEPT;
    k=(struct ep_key){.in_vid=in,.out_vid=out};
    if (s->pf==NFPROTO_IPV6) {
        if (!READ_ONCE(six) || !packet6(skb,&k)) return NF_ACCEPT;
    } else {
        ip=ip_hdr(skb);
        if (!READ_ONCE(four) || ip->version!=4 || ip->ihl!=5 || ip_is_fragment(ip) || ip->ttl<1)
            return NF_ACCEPT;
        k.src=ntohl(ip->saddr);
        k.dst=ntohl(ip->daddr);
        k.proto=ip->protocol;
    }
    if (!ep_eligible(&k))
        return NF_ACCEPT;
    spin_lock_bh(&q_lock);
    if (!learning || !(k.v6?six:four) || time_after_eq(jiffies,deadline) || ep_vid(s->in)!=in || ep_vid(s->out)!=out)
        goto out;
    for (int i=0;i<queued;i++)
        if (ep_candidate_equal(&learned[i].key,&k))
            goto out;
    if (queued<zone.limit && queued<EP_CAP)
        learned[queued++]=(struct candidate){.key=k,.until=jiffies+REFRESH};
    else
        atomic64_inc(&overflow);
out:
    spin_unlock_bh(&q_lock);
    return NF_ACCEPT;
}
static const struct nf_hook_ops hook6={
    .hook=observe, .pf=NFPROTO_IPV6,
    .hooknum=NF_INET_FORWARD, .priority=NF_IP6_PRI_LAST,
};
static const struct nf_hook_ops hook={
    .hook=observe, .pf=NFPROTO_IPV4,
    .hooknum=NF_INET_FORWARD, .priority=NF_IP_PRI_LAST,
};

static void invalidate(void)
{
    atomic_set(&invalid,1);
    if (READ_ONCE(learning) && !READ_ONCE(stopping))
        mod_delayed_work(system_wq,&worker,0);
}
static atomic_t stp_revoked=ATOMIC_INIT(0), stp_errors=ATOMIC_INIT(0);

/* Runs under the driver's reg_mutex. Never take control_lock here.
 * Disable lookup immediately. The worker releases the rows and reservation
 * in the normal lock order. Unrelated ports leave active paths alone. */
static void ep_before_block(int p)
{
    lockdep_assert_held(&sw->reg_mutex);
    if (!hw.live || p<0 || p>=15)
        return;
    for (int i=0;i<hw.n;i++) {
        const struct ep_path *a=&hw.rules[i].path;
        if (a->ingress!=p && a->egress!=p)
            continue;
        mutex_lock(&sw->pie_mutex);
        if (ep_switch(sw,hw.mask,0)) {
            atomic_inc(&stp_errors);
            pr_err_ratelimited("ep1route: STP lookup disable not verified\n");
        } else {
            atomic_inc(&stp_revoked);
        }
        mutex_unlock(&sw->pie_mutex);
        invalidate();
        break;
    }
}

static int fib_changed(struct notifier_block *nb,unsigned long ev,void *arg)
{
    struct fib_notifier_info *i=arg;
    if (i->family==AF_INET || (i->family==AF_INET6 && READ_ONCE(six)))
        invalidate();
    return NOTIFY_DONE;
}
static void fib_reset(struct notifier_block *nb) { invalidate(); }

static int link_changed(struct notifier_block *nb,unsigned long ev,void *arg)
{
    struct net_device *d=netdev_notifier_info_to_dev(arg);
    if (net_eq(dev_net(d),&init_net) && !strcmp(d->name,"eth0") &&
        (ev==NETDEV_UNREGISTER || ((ev==NETDEV_CHANGEADDR || ev==NETDEV_REGISTER) &&
         (d->addr_len!=ETH_ALEN || ether_addr_to_u64(d->dev_addr)!=ep_router)))) {
        atomic_set(&identity_lost,1);
        invalidate();
    }
    if (net_eq(dev_net(d),&init_net) &&
        (is_vlan_dev(d) || netif_is_bridge_master(d) || netif_is_bridge_port(d) ||
         ev==NETDEV_CHANGEUPPER || ev==NETDEV_UNREGISTER || !strncmp(d->name,"lan",3)))
        invalidate();
    return NOTIFY_DONE;
}
static int address_changed(struct notifier_block *nb,unsigned long ev,void *arg)
{
    struct in_ifaddr *ifa=arg;
    if (net_eq(dev_net(ifa->ifa_dev->dev),&init_net))
        invalidate();
    return NOTIFY_DONE;
}
/* SPDX-License-Identifier: GPL-2.0-only
 * Called with the neighbour protected by the notifier. Never acquire a
 * neighbour lock or a sleeping hardware lock from this callback. */
static int neigh_changed(struct notifier_block *nb,unsigned long ev,void *arg)
{
    struct neighbour *n=arg;
    u32 address[4]={};
    bool v6, dirty=false;
    u16 vid;
    if (ev!=NETEVENT_NEIGH_UPDATE || !n || !n->dev ||
        (n->tbl!=&arp_tbl && n->tbl!=&nd_tbl) || !is_vlan_dev(n->dev) ||
        !net_eq(dev_net(n->dev),&init_net))
        return NOTIFY_DONE;
    v6=n->tbl==&nd_tbl;
    if (n->tbl->key_len!=(v6 ? 16 : 4))
        return NOTIFY_DONE;
    for (int i=0;i<(v6 ? 4 : 1);i++) {
        __be32 part;
        memcpy(&part,n->primary_key+4*i,sizeof(part));
        address[i]=ntohl(part);
    }
    spin_lock_bh(&q_lock);
    vid=ep_vid(n->dev);
    if (vid && (v6 ? six : four))
        for (int i=0;i<queued;i++)
            if (ep_affected(&learned[i].key,&learned[i].pin,v6,vid,address)) {
                atomic_set(&adj_dirty,1);
                dirty=true;
                break;
            }
    spin_unlock_bh(&q_lock);
    if (dirty && !READ_ONCE(stopping))
        mod_delayed_work(system_wq,&worker,0);
    return NOTIFY_DONE;
}

/* The worker owns control_lock. Between snapshot and this call observe()
 * may only append entries. A changed binding expires in place, and is
 * removed by the next snapshot. Never substitute a newly observed MAC
 * into an old hardware rule. */
static bool verify_binding(int index, const struct ep_path *a, u32 reverse)
{
    struct candidate *c=&learned[index];
    bool ok;
    spin_lock_bh(&q_lock);
    ok=ep_matches(&c->pin,a,reverse);
    if (ok)
        c->pin=(struct ep_binding){a->source,a->mac,a->via,reverse};
    else
        c->until=jiffies;
    spin_unlock_bh(&q_lock);
    return ok;
}

static bool pending_change(void)
{
    return atomic_read(&invalid) || atomic_read(&adj_dirty);
}
static struct notifier_block fib_nb={.notifier_call=fib_changed};
static struct notifier_block link_nb={.notifier_call=link_changed};
static struct notifier_block addr_nb={.notifier_call=address_changed};
static struct notifier_block neigh_nb={.notifier_call=neigh_changed};

/* Both endpoints must forward on the authorized bridge.
 * Multiple members of the same VLAN are allowed. The FDB chooses the port. */
static bool ep_port_ok(int p,u16 vid,bool tagged)
{
    const struct dsa_port *dp;
    struct otto_vlan_info info={};
    struct net_device *bridge;
    if (p<0 || p>=15 || !vid || vid>=4095 ||
        (sw->ports[p].pvid==vid)==tagged ||
        (tagged && (!sw->ports[p].vlan_filtering || sw->ports[p].qinq ||
                    sw->ports[p].isolated)) ||
        sw->r->stp_get(sw,0,p)!=3 || atomic_read(&stp_errors))
        return false;
    dp=sw->ports[p].dp;
    if (!dp || !dp->user || dp->lag || !netif_carrier_ok(dp->user) ||
        !netif_running(dp->user) || READ_ONCE(dp->stp_state)!=BR_STATE_FORWARDING)
        return false;
    rcu_read_lock();
    bridge=netdev_master_upper_dev_get_rcu(dp->user);
    if (!bridge || !netif_is_bridge_master(bridge) || !net_eq(dev_net(bridge),&init_net) ||
        bridge->ifindex!=zone.bridge) {
        rcu_read_unlock();
        return false;
    }
    if (tagged) {
        struct bridge_vlan_info v={};
        if (!br_vlan_enabled(bridge) || br_vlan_get_info_rcu(dp->user,vid,&v) ||
            (v.flags&(BRIDGE_VLAN_INFO_UNTAGGED|BRIDGE_VLAN_INFO_PVID))) {
            rcu_read_unlock();
            return false;
        }
    }
    rcu_read_unlock();
    sw->r->vlan_tables_read(vid,&info);
    return (info.member_ports & (BIT(28)|BIT(p)))==(BIT(28)|BIT(p)) &&
        (info.untagged_ports & (BIT(28)|BIT(p)))==(tagged?0:BIT(p));
}
static bool ep_tagged_path(int in,int out,u16 vid,u16 dst)
{
    u32 matrix;
    return in!=out && vid!=dst && ep_port_ok(in,vid,true) && ep_port_ok(out,dst,true) &&
        sw->r->port_iso_ctrl &&
        !regmap_read(sw->map,sw->r->port_iso_ctrl(in),&matrix) &&
        (matrix&(BIT(28)|BIT(out)))==(BIT(28)|BIT(out)) &&
        !regmap_read(sw->map,sw->r->port_iso_ctrl(out),&matrix) &&
        (matrix&(BIT(28)|BIT(in)))==(BIT(28)|BIT(in));
}
static bool ep_links(void)
{
    u16 first=0;
    for (int p=0;p<15;p++) {
        u16 vid=sw->ports[p].pvid;
        if (vid!=first && permitted(vid) && ep_port_ok(p,vid,false)) {
            if (first)
                return true;
            first=vid;
        }
    }
    return false;
}
static int select_ports(int n)
{
    u32 checked=0;
    int ready=0;
    for (int i=0;i<n;i++) {
        struct ep_path *a=&plan[i];
        int in=ep_locate(sw,&hw,a->source,a->key.in_vid);
        int out=ep_locate(sw,&hw,a->mac,a->key.out_vid);
        if (in<0 || out<0) {
            reason="fdb";
            continue;
        }
        if (in==out) {
            reason="port";
            continue;
        }
        if (a->key.v6 && ep_tagged_path(in,out,a->key.in_vid,a->key.out_vid)) {
            a->key.tagged=true;
        } else if (!ep_port_ok(in,a->key.in_vid,false) ||
                   !ep_port_ok(out,a->key.out_vid,false) ||
                   (a->key.v6 && (!access6(in,a->key.in_vid,&checked) ||
                                  !access6(out,a->key.out_vid,&checked)))) {
            reason="port";
            continue;
        }
        /* Dedicated access-port keys omit source; do not program duplicates. */
        if (a->key.v6 && !a->key.tagged) {
            int j;
            for (j=0;j<ready;j++)
                if (plan[j].ingress==in && ep_equal(&a->key,&plan[j].key)) break;
            if (j<ready) continue;
        }
        a->ingress=in;
        a->egress=out;
        plan[ready++]=*a;
    }
    return ready;
}

static bool ep_dev_ok(struct net_device *d)
{
    struct in_device *in;
    if (!ep_vid(d) || !netif_running(d) || !netif_carrier_ok(d) ||
        d->mtu!=1500 || ether_addr_to_u64(d->dev_addr)!=ep_router)
        return false;
    in=__in_dev_get_rcu(d);
    return in && IN_DEV_FORWARD(in);
}

/* Validate both directions against current main-table unicast routes.
 * This handles direct neighbors and explicit IPv4 next hops. Only the
 * exact addresses that Linux forwarded become hardware matches. */
static bool ep_fib(const struct ep_key *k, u16 vid, bool rev,
                   struct net_device *dev, u32 *via)
{
    u32 dst=rev?k->src:k->dst;
    struct flowi4 fl={.daddr=htonl(dst),.saddr=htonl(rev?k->dst:k->src),
        .flowi4_iif=dev->ifindex,.flowi4_proto=k->proto};
    struct fib_result res={};
    struct fib_nh_common *nh;
    if (fib_lookup(&init_net,&fl,&res,0) || res.type!=RTN_UNICAST ||
        !res.table || res.table->tb_id!=RT_TABLE_MAIN || !res.fi ||
        res.fi->fib_nhs!=1 || res.fi->nh || res.dscp || res.fi->fib_dead ||
        (res.fi->fib_mtu && res.fi->fib_mtu<1500))
        return false;
    nh=res.nhc;
    if (!nh || !nh->nhc_dev || ep_vid(nh->nhc_dev)!=vid || nh->nhc_lwtstate ||
        (nh->nhc_flags&(RTNH_F_DEAD|RTNH_F_LINKDOWN)) ||
        (nh->nhc_gw_family && nh->nhc_gw_family!=AF_INET))
        return false;
    *via=nh->nhc_gw_family==AF_INET ? ntohl(nh->nhc_gw.ipv4) : dst;
    return ep_unicast(*via);
}

static bool ep_neighbor(struct net_device *d, u32 address, u64 *mac)
{
    __be32 key=htonl(address);
    struct neighbour *n=neigh_lookup(&arp_tbl,&key,d);
    bool ok=false;
    if (!n)
        return false;
    read_lock_bh(&n->lock);
    if ((n->nud_state&(NUD_REACHABLE|NUD_PERMANENT)) &&
        !n->dead && is_valid_ether_addr(n->ha)) {
        *mac=ether_addr_to_u64(n->ha);
        ok=*mac!=ep_router;
    }
    read_unlock_bh(&n->lock);
    neigh_release(n);
    return ok;
}

static struct net_device *svi(u16 vid)
{
    int index=ep_index(&zone,vid);
    struct net_device *v=index ? dev_get_by_index_rcu(&init_net,index) : NULL;
    return v && ep_vid(v)==vid ? v : NULL;
}

static int prepare_paths(int n)
{
    int count=0;
    rcu_read_lock();
    for (int i=0;i<n;i++) {
        const struct ep_key *k=&copy[i].key;
        struct ep_path a={.key=*k};
        struct net_device *in=svi(k->in_vid), *out=svi(k->out_vid);
        u32 reverse;
        if (k->v6) {
            if (path6(&a,in,out) && verify_binding(i,&a,0)) plan[count++]=a;
            else reason="neighbor";
            continue;
        }
        if (!four || !permitted(k->in_vid) || !permitted(k->out_vid) ||
            !ep_dev_ok(in) || !ep_dev_ok(out)) {
            reason="link";
            continue;
        }
        if (inet_addr_type(&init_net,htonl(k->src))!=RTN_UNICAST ||
            inet_addr_type(&init_net,htonl(k->dst))!=RTN_UNICAST ||
            !ep_fib(k,k->out_vid,false,in,&a.via) || !ep_fib(k,k->in_vid,true,out,&reverse)) {
            reason="route";
            continue;
        }
        if (!ep_neighbor(in,reverse,&a.source) || !ep_neighbor(out,a.via,&a.mac) ||
            !verify_binding(i,&a,reverse)) {
            reason="arp";
            continue;
        }
        plan[count++]=a;
    }
    rcu_read_unlock();
    return count;
}

static int snapshot(bool clear)
{
    int kept=0;
    spin_lock_bh(&q_lock);
    if (!clear)
        for (int i=0;i<queued;i++)
            if (time_before(jiffies,learned[i].until))
                learned[kept++]=learned[i];
    queued=kept;
    memcpy(copy,learned,sizeof(copy[0])*kept);
    spin_unlock_bh(&q_lock);
    return kept;
}
static bool unchanged(int n)
{
    if (hw.n!=n || !hw.live)
        return false;
    for (int i=0;i<n;i++) {
        const struct ep_path *a=&hw.rules[i].path;
        if (!ep_equal(&a->key,&plan[i].key) ||
            a->mac!=plan[i].mac || a->source!=plan[i].source || a->via!=plan[i].via ||
            a->ingress!=plan[i].ingress || a->egress!=plan[i].egress)
            return false;
    }
    return ep_intact(sw,&hw);
}

static int withdraw(void)
{
    if (!hw.reserved)
        return 0;
    if (ep_restore(sw,&hw)) {
        fatal=true;
        reason="restore";
        last_error=-EIO;
        failures++;
        return -EIO;
    }
    withdrawn++;
    return 0;
}

static void reconcile(void)
{
    bool changed=atomic_xchg(&invalid,0);
    bool enabled=!stopping && !fatal && !atomic_read(&identity_lost) && time_before(jiffies,deadline) &&
        !strcmp(mode,"allow");
    int n=0,rc=0;
    if (!enabled)
        reason=fatal ? "restore" : atomic_read(&identity_lost) ? "network" : !strcmp(mode,"allow") ? "expired" : mode;
    else
        reason="learning";
    WRITE_ONCE(learning,enabled);
    /* Neighbor changes request immediate fresh validation of both paths.
     * Topology, FIB, policy and lease invalidations still purge the queue. */
    atomic_xchg(&adj_dirty,0);
    seen=snapshot(!enabled || changed);
    if (enabled && seen)
        n=prepare_paths(seen);
    mutex_lock(&sw->reg_mutex);
    mutex_lock(&sw->pie_mutex);
    /* The IPv4-only shortcut requires two PVIDs. For dual-stack or IPv6
     * check each learned (port, VID) below instead of scanning every SVI
     * on every port. No flow can reach ep_program without select_ports. */
    if (enabled && !six && !ep_links()) {
        reason="link";
        n=0;
        snapshot(true);
    }
    if (pending_change() || time_after_eq(jiffies,deadline))
        n=0;
    if (n)
        n=select_ports(n);
    if (n && unchanged(n)) {
        reason="active";
        goto done;
    }
    if (withdraw() || !n)
        goto done;
    if (pending_change() || time_after_eq(jiffies,deadline))
        goto done;
    rc=ep_program(sw,&hw,plan,n);
    if (rc) {
        last_error=rc;
        failures++;
        reason=(rc==-ENOENT || rc==-EAGAIN || rc==-ESTALE)?"fdb":rc==-EBUSY?"busy":"io";
        withdraw();
    } else if (pending_change() || time_after_eq(jiffies,deadline)) {
        withdraw();
    } else {
        updates++;
        last_error=0;
        reason="active";
    }
done:
    mutex_unlock(&sw->pie_mutex);
    mutex_unlock(&sw->reg_mutex);
}

static void ep_sync(struct work_struct *w)
{
    mutex_lock(&control_lock);
    reconcile();
    if (!stopping)
        queue_delayed_work(system_wq,&worker,msecs_to_jiffies(CHECK_MS));
    mutex_unlock(&control_lock);
}

/* SPDX-License-Identifier: GPL-2.0-only */
static int count6(void)
{
    int n=0;
    for (int i=0;hw.live && i<hw.n;i++)
        n+=hw.rules[i].path.key.v6;
    return n;
}
static int l3v6_show(struct seq_file *s,void *v)
{
    int n;
    const char *state;
    mutex_lock(&control_lock);
    mutex_lock(&sw->reg_mutex);
    mutex_lock(&sw->pie_mutex);
    n=count6();
    state=!six ? (!strcmp(mode,"allow")?"disabled":mode) :
        !strcmp(reason,"active")?"learning":reason;
    if (fatal) state="error";
    if (n) {
        if (six && !fatal && !pending_change() && time_before(jiffies,deadline) &&
            ep_intact(sw,&hw))
            state="active";
        else {
            n=0;
            state="error";
        }
    }
    seq_printf(s,"v6 auto %s %d %u %u\n",state,n,updates,withdrawn);
    for (int i=0;n && i<hw.n;i++) {
        const struct ep_path *p=&hw.rules[i].path;
        const struct ep_key *k=&p->key;
        struct in6_addr src,dst;
        u8 mac[ETH_ALEN];
        if (!k->v6) continue;
        for (int j=0;j<4;j++) {
            src.s6_addr32[j]=htonl(k->src6[j]);
            dst.s6_addr32[j]=htonl(k->dst6[j]);
        }
        u64_to_ether_addr(p->mac,mac);
        seq_printf(s,"r %u %u %u %u %pI6c %u %u %u %pM %d",k->in_vid,k->out_vid,
            p->ingress+1,p->egress+1,&dst,k->proto,k->sport,k->dport,mac,rowid(&hw,i));
        if (k->tagged)
            seq_printf(s," tag %pI6c %d",&src,rowid(&hw,i)+1);
        seq_putc(s,'\n');
    }
    mutex_unlock(&sw->pie_mutex);
    mutex_unlock(&sw->reg_mutex);
    mutex_unlock(&control_lock);
    return 0;
}
DEFINE_SHOW_ATTRIBUTE(l3v6);

static void print_status(struct seq_file *s)
{
    lockdep_assert_held(&control_lock);
    seq_printf(s,"state=%s active=%u learned=%u hops=%u capacity=%u updates=%u withdrawn=%u failures=%u error=%d overflow=%lld cpu=%lld\n",
        !four && !strcmp(mode,"allow")?"disabled":count6() && count6()==hw.n?"learning":reason,hw.live?hw.n-count6():0,seen,hw.live?hw.adj:0,EP_CAP,updates,withdrawn,failures,
        last_error,atomic64_read(&overflow),atomic64_read(&cpu));
    for (int i=0;i<zone.size;i++)
        seq_printf(s,"vlan %u\n",zone.svi[i].vid);
    for (int i=0;hw.live && i<hw.n;i++) {
        const struct ep_path *a=&hw.rules[i].path;
        if (a->key.v6) continue;
        __be32 src=htonl(a->key.src), dst=htonl(a->key.dst), via=htonl(a->via);
        seq_printf(s,"rule %u %u %pI4 %pI4 %u %pI4 %u %u\n",a->key.in_vid,a->key.out_vid,
                   &src,&dst,a->key.proto,&via,a->ingress+1,a->egress+1);
    }
}

static int status_show(struct seq_file *s,void *v)
{
    mutex_lock(&control_lock);
    print_status(s);
    mutex_unlock(&control_lock);
    return 0;
}
DEFINE_SHOW_ATTRIBUTE(status);

/* One coherent sample. Read back existing rows, never select a user-supplied
 * register. The original status format and its polling cost are unchanged. */
static int l3_show(struct seq_file *s,void *v)
{
    int ok;
    mutex_lock(&control_lock);
    mutex_lock(&sw->reg_mutex);
    mutex_lock(&sw->pie_mutex);
    ok=hw.live && ep_intact(sw,&hw) && !pending_change() &&
       time_before(jiffies,deadline) && !fatal;
    print_status(s);
    seq_printf(s,"bound %d %d %d\n",zone.bridge,zone.limit,ok);
    if (ok)
        for (int i=0;i<hw.n;i++) {
            u8 mac[ETH_ALEN];
            if (hw.rules[i].path.key.v6) continue;
            u64_to_ether_addr(hw.rules[i].path.mac,mac);
            seq_printf(s,"entry %d %pM\n",127-i,mac);
        }
    mutex_unlock(&sw->pie_mutex);
    mutex_unlock(&sw->reg_mutex);
    mutex_unlock(&control_lock);
    return 0;
}
DEFINE_SHOW_ATTRIBUTE(l3);

/* On-demand readback. The caller cannot specify a register, row or value.
 * Keep the same lock ordering as reconcile(). No changes to CPU statistics. */
static int cist_show(struct seq_file *s,void *unused)
{
    mutex_lock(&sw->reg_mutex);
    seq_printf(s,"revoked=%d errors=%d\n",atomic_read(&stp_revoked),atomic_read(&stp_errors));
    for (int p=0;p<16;p++) {
        int port_idx=p==15 ? 26 : p;
        seq_printf(s,"lan%d %d\n",p+1,sw->r->stp_get(sw,0,port_idx));
    }
    mutex_unlock(&sw->reg_mutex);
    return 0;
}
DEFINE_SHOW_ATTRIBUTE(cist);

static int audit_show(struct seq_file *s, void *unused)
{
    u32 lookup, tmpl, row[18];
    int populated=0, valid=0, routes=0, intact=0, rc=-EIO;

    mutex_lock(&control_lock);
    mutex_lock(&sw->reg_mutex);
    mutex_lock(&sw->pie_mutex);
    if (regmap_read(sw->map,EP_LOOK,&lookup) || regmap_read(sw->map,EP_TMPL,&tmpl))
        goto out;
    for (int i=0;i<256;i++) {
        if (ep_read(RTL8380_TBL_IACL,i,row,18))
            goto out;
        populated+=!!memchr_inv(row,0,sizeof(row));
        valid+=!!(row[14]&BIT(31));
    }
    for (int i=0;i<EP_CAP;i++) {
        if (ep_read(RTL8380_TBL_ROUTING,511-i,row,2))
            goto out;
        routes+=!!(row[0] || row[1]);
    }
    if (hw.live)
        intact=ep_intact(sw,&hw);
    seq_printf(s,"lookup=%08x template=%08x used=%u populated=%d valid=%d routes=%d reserved=%d live=%d intact=%d\n",
               lookup,tmpl,(unsigned int)bitmap_weight(sw->pie_use_bm,256),populated,
               valid,routes,hw.reserved,hw.live,intact);
    rc=0;
out:
    mutex_unlock(&sw->pie_mutex);
    mutex_unlock(&sw->reg_mutex);
    mutex_unlock(&control_lock);
    return rc;
}
DEFINE_SHOW_ATTRIBUTE(audit);

static ssize_t set_policy(struct file *file,const char __user *buf,size_t n,loff_t *pos)
{
    static const char *const states[]={"allow","disabled","firewall","policy","network","startup"};
    char *request, *word, *rest;
    struct ep_zone next;
    bool v4=true,v6=false;
    int i;
    memset(&next,0,sizeof(next));
    if (!capable(CAP_NET_ADMIN) || !n || n>=EP_REQUEST_MAX)
        return -EINVAL;
    request=memdup_user_nul(buf,n);
    if (IS_ERR(request)) return PTR_ERR(request);
    if (request[n-1]!='\n' || memchr(request,0,n))
        goto reject;
    request[n-1]=0;
    rest=request;
    word=strsep(&rest," ");
    if (!strcmp(word,"dual") || !strcmp(word,"six")) {
        v6=true;
        v4=!strcmp(word,"dual");
        word="allow";
    }
    for (i=0;i<ARRAY_SIZE(states);i++)
        if (!strcmp(word,states[i]))
            break;
    if (i==ARRAY_SIZE(states) || (i!=0 && rest) ||
        (!i && (!ep_parse_zone(&next,rest) || !devices_match(&next))))
        goto reject;
    kfree(request);
    mutex_lock(&control_lock);
    mode=states[i];
    spin_lock_bh(&q_lock);
    v4=v4 && !i;
    if (four!=v4 || six!=v6 || memcmp(&zone,&next,sizeof(zone))) {
        WRITE_ONCE(four,v4);
        WRITE_ONCE(six,v6);
        zone=next;
        atomic_set(&invalid,1);
    }
    deadline=jiffies+(i==0?LEASE:0);
    spin_unlock_bh(&q_lock);
    reconcile();
    mutex_unlock(&control_lock);
    return fatal ? -EIO : n;
reject:
    kfree(request);
    /* A failed renewal must not leave a formerly valid offload active. */
    mutex_lock(&control_lock);
    mode="firewall";
    spin_lock_bh(&q_lock);
    deadline=jiffies;
    WRITE_ONCE(four,false);
    WRITE_ONCE(six,false);
    memset(&zone,0,sizeof(zone));
    atomic_set(&invalid,1);
    spin_unlock_bh(&q_lock);
    reconcile();
    mutex_unlock(&control_lock);
    return -EINVAL;
}
static const struct file_operations policy_ops={
    .owner=THIS_MODULE,.open=simple_open,.write=set_policy,
};

static int __init ep_start(void)
{
    struct dsa_port *dp;
    struct net_device *dev;
    int rc=-ENODEV;
    if (!of_machine_is_compatible("netgear,gs316ep"))
        return -ENODEV;
    dev=dev_get_by_name(&init_net,"eth0");
    if (!dev)
        return -ENODEV;
    if (dev->addr_len!=ETH_ALEN || !is_valid_ether_addr(dev->dev_addr) ||
        !ep_bind_router(ether_addr_to_u64(dev->dev_addr))) {
        dev_put(dev);
        return -ENODEV;
    }
    dev_put(dev);
    port=dev_get_by_name(&init_net,"lan16");
    if (!port)
        return -ENODEV;
    dp=dsa_port_from_netdev(port);
    if (IS_ERR_OR_NULL(dp) || dp->index!=26 || !dp->ds || !dp->ds->priv)
        goto fail;
    sw=dp->ds->priv;
    if (sw->family_id!=RTL8380_FAMILY_ID || sw->ports[26].dp!=dp)
        goto fail;
    deadline=jiffies;
    rc=register_fib_notifier(&init_net,&fib_nb,fib_reset,NULL);
    if (rc) goto fail;
    rc=register_netdevice_notifier(&link_nb);
    if (rc) goto fib;
    rc=register_inetaddr_notifier(&addr_nb);
    if (rc) goto net;
    rc=register_netevent_notifier(&neigh_nb);
    if (rc) goto addr;
    rc=nf_register_net_hook(&init_net,&hook);
    if (rc) goto neigh;
    rc=register_inet6addr_notifier(&addr6_nb);
    if (rc) goto nf4;
    rc=nf_register_net_hook(&init_net,&hook6);
    if (rc) goto addr6;
    dir=debugfs_create_dir("ep1route",NULL);
    if (IS_ERR_OR_NULL(dir)) {
        rc=-ENODEV;
        goto nf;
    }
    if (IS_ERR_OR_NULL(debugfs_create_file("l3v6",0400,dir,NULL,&l3v6_fops)) ||
        IS_ERR_OR_NULL(debugfs_create_file("nd6",0400,dir,NULL,&nd6_fops)) ||
        IS_ERR_OR_NULL(debugfs_create_file("cist",0400,dir,NULL,&cist_fops)) ||
        IS_ERR_OR_NULL(debugfs_create_file("l3",0400,dir,NULL,&l3_fops)) ||
        IS_ERR_OR_NULL(debugfs_create_file("status",0400,dir,NULL,&status_fops)) ||
        IS_ERR_OR_NULL(debugfs_create_file("audit",0400,dir,NULL,&audit_fops)) ||
        IS_ERR_OR_NULL(debugfs_create_file("policy",0200,dir,NULL,&policy_ops))) {
        debugfs_remove_recursive(dir);
        rc=-ENODEV;
        goto nf;
    }
    mutex_lock(&sw->reg_mutex);
    sw->ep1_before_block=ep_before_block;
    mutex_unlock(&sw->reg_mutex);
    queue_delayed_work(system_wq,&worker,msecs_to_jiffies(CHECK_MS));
    return 0;
nf:
    nf_unregister_net_hook(&init_net,&hook6);
addr6:
    unregister_inet6addr_notifier(&addr6_nb);
nf4:
    nf_unregister_net_hook(&init_net,&hook);
neigh:
    unregister_netevent_notifier(&neigh_nb);
addr:
    unregister_inetaddr_notifier(&addr_nb);
net:
    unregister_netdevice_notifier(&link_nb);
fib:
    unregister_fib_notifier(&init_net,&fib_nb);
fail:
    dev_put(port);
    return rc;
}
static void __exit ep_stop(void)
{
    debugfs_remove_recursive(dir);
    WRITE_ONCE(stopping,true);
    mutex_lock(&sw->reg_mutex);
    sw->ep1_before_block=NULL;
    mutex_unlock(&sw->reg_mutex);
    nf_unregister_net_hook(&init_net,&hook6);
    unregister_inet6addr_notifier(&addr6_nb);
    nf_unregister_net_hook(&init_net,&hook);
    unregister_netevent_notifier(&neigh_nb);
    unregister_inetaddr_notifier(&addr_nb);
    unregister_netdevice_notifier(&link_nb);
    unregister_fib_notifier(&init_net,&fib_nb);
    cancel_delayed_work_sync(&worker);
    mutex_lock(&control_lock);
    reconcile();
    if (hw.reserved)
        pr_err("ep1route: hardware restore not verified\n");
    mutex_unlock(&control_lock);
    dev_put(port);
}
module_init(ep_start);
module_exit(ep_stop);
MODULE_INFO(version,"9.7");
MODULE_LICENSE("GPL");
MODULE_INFO(description,"GS316EP EP1 guarded dual-stack unicast routing cache");
