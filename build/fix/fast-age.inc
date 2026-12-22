/* SPDX-License-Identifier: GPL-2.0-only
 * Only called from ustpd's CIST propagation callback. Never change STP state.
 * The Realtek age_out control has no VID selector: require a single access VID.
 */
#include <errno.h>
#include <linux/if_link.h>
#include <linux/rtnetlink.h>
#include <linux/if_bridge.h>

#ifndef FA_NET
#define FA_NET "/sys/class/net"
#endif
#ifndef FA_CHIP
#define FA_CHIP "/sys/kernel/debug/realtek_otto_fdb"
#endif
#define FA_MAX 16

static bool fa_name(const char *s)
{
    return s && *s && *s != '.' && strlen(s)<IFNAMSIZ &&
        strspn(s,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_.-")==strlen(s);
}

static bool fa_read(const char *base, const char *dev, const char *leaf, char *s, size_t size)
{
    char path[256];
    if (!fa_name(dev) ||
        snprintf(path,sizeof(path),"%s/%s/%s",base,dev,leaf)>=(int)sizeof(path)) return false;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return false;
    ssize_t n=read(fd,s,size-1);
    int err=errno;
    close(fd);
    if (n<=0 || (size_t)n>=size-1 || s[n-1]!='\n' || memchr(s,0,n)) {
        errno=n<0?err:EINVAL;
        return false;
    }
    s[n-1]=0;
    return true;
}

static bool fa_eq(const char *dev,const char *leaf,unsigned v)
{
    char s[32],expect[32];
    snprintf(expect,sizeof(expect),"%u",v);
    return fa_read(FA_NET,dev,leaf,s,sizeof(s)) && !strcmp(s,expect);
}

/* Parse one AF_BRIDGE RTM_NEWLINK for the requested bridge port. */
static int fa_access(const struct nlmsghdr *h,int idx,int bridge)
{
    if (h->nlmsg_len<NLMSG_LENGTH(sizeof(struct ifinfomsg))) return -1;
    const struct ifinfomsg *ii=NLMSG_DATA(h);
    if (ii->ifi_index!=idx) return 0;
    if (ii->ifi_family!=AF_BRIDGE) return -1;
    int len=IFLA_PAYLOAD(h),vid=0;
    unsigned master=0;
    for (struct rtattr *a=IFLA_RTA(ii); RTA_OK(a,len); a=RTA_NEXT(a,len)) {
        int attr=a->rta_type & NLA_TYPE_MASK;
        if (attr==IFLA_MASTER) {
            if (RTA_PAYLOAD(a)!=sizeof(master)) return -1;
            memcpy(&master,RTA_DATA(a),sizeof(master));
        }
        if (attr!=IFLA_AF_SPEC) continue;
        int sublen=RTA_PAYLOAD(a);
        for (struct rtattr *v=RTA_DATA(a);RTA_OK(v,sublen);v=RTA_NEXT(v,sublen)) {
            if ((v->rta_type & NLA_TYPE_MASK)!=IFLA_BRIDGE_VLAN_INFO) continue;
            struct bridge_vlan_info info;
            if (vid || RTA_PAYLOAD(v)!=sizeof(info)) return -1;
            memcpy(&info,RTA_DATA(v),sizeof(info));
            if (info.flags!=(BRIDGE_VLAN_INFO_PVID|BRIDGE_VLAN_INFO_UNTAGGED)
                || !info.vid || info.vid>=4095) return -1;
            vid=info.vid;
        }
        if (sublen) return -1;
    }
    return (!len && master==(unsigned)bridge && vid)?vid:-1;
}

/* A separate, bounded read-only request; never consume the daemon's events. */
static int fa_vlan(int idx,int bridge)
{
    struct {
        struct nlmsghdr h;
        struct ifinfomsg i;
        struct rtattr mask;
        unsigned flags;
    } req={
        .h={.nlmsg_len=sizeof(req),.nlmsg_type=RTM_GETLINK,
            .nlmsg_flags=NLM_F_REQUEST|NLM_F_DUMP,.nlmsg_seq=1},
        .i={.ifi_family=AF_BRIDGE},
        .mask={.rta_type=IFLA_EXT_MASK,.rta_len=RTA_LENGTH(sizeof(unsigned))},
        .flags=RTEXT_FILTER_BRVLAN
    };
    struct sockaddr_nl kernel={.nl_family=AF_NETLINK};
    int fd=socket(AF_NETLINK,SOCK_RAW|SOCK_CLOEXEC|SOCK_NONBLOCK,NETLINK_ROUTE);
    if (fd<0) return -1;
    int vid=0,rc=-1;
    if (sendto(fd,&req,sizeof(req),0,(void *)&kernel,sizeof(kernel))!=sizeof(req)) goto done;
    for (unsigned round=0;round<64;round++) {
        union {struct nlmsghdr h; char b[16384];} buf;
        struct sockaddr_nl src={0};
        socklen_t slen=sizeof(src);
        int n=recvfrom(fd,buf.b,sizeof(buf.b),MSG_TRUNC,(void *)&src,&slen);
        if (n<=0 || n>(int)sizeof(buf.b) || src.nl_pid!=0) goto done;
        for (struct nlmsghdr *h=&buf.h;NLMSG_OK(h,n);h=NLMSG_NEXT(h,n)) {
            if (h->nlmsg_seq!=1 || h->nlmsg_flags & NLM_F_DUMP_INTR) goto done;
            if (h->nlmsg_type==NLMSG_DONE) {
                int status=0;
                if (h->nlmsg_len>=NLMSG_LENGTH(sizeof(status)))
                    memcpy(&status,NLMSG_DATA(h),sizeof(status));
                if (!status && vid) rc=vid;
                goto done;
            }
            if (h->nlmsg_type!=RTM_NEWLINK) goto done;
            int v=fa_access(h,idx,bridge);
            if (v<0 || (v && vid)) goto done;
            if (v) vid=v;
        }
        if (n) break;
    }
done:
    close(fd);
    return rc;
}

struct fa_member {char name[IFNAMSIZ]; int fd; unsigned id;};
static bool fa_physical(const char *name,int master,unsigned *id)
{
    char port[32];
    if (!fa_eq(name,"master/ifindex",master) ||
        !fa_read(FA_NET,name,"phys_port_name",port,sizeof(port)) ||
        port[0]!='p' || !port[1] || strlen(port)>3 ||
        strspn(port+1,"0123456789")!=strlen(port+1)) return false;
    *id=(unsigned)atoi(port+1);
    return *id<52;
}

/* Preflight every member and open only existing age_out nodes. Recheck
 * ownership before writing. Failure never falls back to a global flush. */
static int fa_apply(const char *name,int idx,int bridge,unsigned *writes,unsigned *vid)
{
    struct fa_member list[FA_MAX]={0};
    char path[256],slaves[512],original[512],*tok,*save=NULL;
    int count=0,rc=-1;
    if (idx<=0 || bridge<=0 || !fa_name(name) || !fa_eq(name,"ifindex",idx) ||
        !fa_eq(name,"master/ifindex",bridge) || !fa_eq(name,"brport/state",BR_STATE_FORWARDING)) return -1;
    int vlan=fa_vlan(idx,bridge);
    if (vlan<=0) return -2;
    *vid=vlan;
    bool bond=fa_read(FA_NET,name,"bonding/slaves",slaves,sizeof(slaves));
    if (!bond) {
        if (errno!=ENOENT) return -3;
        strcpy(slaves,name);
    }
    strcpy(original,slaves);
    for(tok=strtok_r(slaves," ",&save);tok;tok=strtok_r(NULL," ",&save)) {
        if (count>=FA_MAX || !fa_name(tok)) goto end;
        struct fa_member *m=&list[count];
        if (!fa_physical(tok,bond?idx:bridge,&m->id)) goto end;
        for(int j=0;j<count;j++) if (list[j].id==m->id) goto end;
        strcpy(m->name,tok);
        snprintf(path,sizeof(path),"%s/rstp_age",FA_CHIP);
        m->fd=open(path,O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
        if (m->fd<0) {rc=-3;goto end;}
        count++;
    }
    if (!count || !fa_eq(name,"ifindex",idx) || !fa_eq(name,"master/ifindex",bridge) ||
        !fa_eq(name,"brport/state",BR_STATE_FORWARDING)) goto end;
    if (bond && (!fa_read(FA_NET,name,"bonding/slaves",slaves,sizeof(slaves)) ||
        strcmp(slaves,original))) goto end;
    for(int i=0;i<count;i++) {
        unsigned id;
        if (!fa_physical(list[i].name,bond?idx:bridge,&id) || id!=list[i].id) goto end;
    }
    /* No kernel transaction spans sysfs, rtnetlink and debugfs. Catch a
     * concurrent VID change before issuing even the first member request. */
    if (fa_vlan(idx,bridge)!=vlan) {rc=-2;goto end;}
    for(int i=0;i<count;i++) {
        char buf[32];
        int len=snprintf(buf,sizeof(buf),"%u\n",(list[i].id<<12)|(unsigned)vlan);
        if (len<=0 || len>=(int)sizeof(buf) || write(list[i].fd,buf,len)!=len) {rc=-4;goto end;}
        (*writes)++;
    }
    rc=0;
end:
    for(int i=0;i<count;i++) close(list[i].fd);
    return rc;
}

#ifndef FA_TEST
static void fa_propagate(per_tree_port_t *pt)
{
    port_t *p=pt->port;
    bridge_t *br=p->bridge;
    if (pt->MSTID || pt->TCSM_state!=TCSM_PROPAGATING || !pt->tcProp ||
        br->ForceProtocolVersion!=protoRSTP || !br->bridgeEnabled ||
        !p->portEnabled || p->deleted || !p->sendRSTP || p->operEdge ||
        p->bpduFilterPort || p->dontTxmtBpdu || !pt->forwarding ||
        pt->state!=BR_STATE_FORWARDING ||
        (pt->role!=roleRoot && pt->role!=roleDesignated) ||
        (!p->num_rx_bpdu && ep_find(p->sysdeps.name)->edge!=2)) return;
    p->fa_calls++;
    unsigned writes=0,vid=0;
    int rc=-1;
    if (fa_eq(br->sysdeps.name,"ifindex",br->sysdeps.if_index) &&
        fa_eq(br->sysdeps.name,"bridge/vlan_filtering",1) &&
        fa_eq(br->sysdeps.name,"bridge/stp_state",2))
        rc=fa_apply(p->sysdeps.name,p->sysdeps.if_index,br->sysdeps.if_index,&writes,&vid);
    p->fa_writes+=writes;
    p->fa_vid=vid;
    p->fa_rc=rc;
    if (rc) {
        if (!p->fa_failures++)
            ERROR_PRTNAME(br,p,"ASIC fast age skipped or incomplete (%d)",rc);
    }
}
#endif
