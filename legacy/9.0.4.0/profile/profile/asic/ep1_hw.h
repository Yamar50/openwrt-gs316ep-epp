/* SPDX-License-Identifier: GPL-2.0-only */
/* Shared by the RTL8382 module and the standalone simulated table tests.
 * All operations on a live device hold reg_mutex and pie_mutex.
 * Reserve an otherwise unused IACL block. Commit by enabling lookup last. */
#define EP_CAP 32
#define EP_LOOK 0x6100
#define EP_TMPL 0x6108
/* Initialized only once, before publishing hooks. VLAN devices must
 * share this address. Never substitute a user-provided route MAC. */
static u64 ep_router __ro_after_init;
static bool ep_bind_router(u64 mac)
{
    if (ep_router || !mac || (mac >> 48) || (mac & BIT_ULL(40)))
        return false;
    ep_router=mac;
    return true;
}
#define EP_AGE (3U << 17)

struct ep_key {
    u32 src, dst;               /* host byte order */
    u16 in_vid, out_vid;
    u8 proto;
    bool v6;
    u16 sport, dport;
    u32 src6[4], dst6[4];
    bool tagged;
};
struct ep_path {
    struct ep_key key;
    u32 via;
    u64 mac, source;
    u8 ingress, egress;
};
struct ep_rule {
    struct ep_path path;
    u32 acl[18], peer[18];
};
struct ep_nh {
    u64 mac;
    u32 before[3], after[3], route[2];
    int vid, port, l2, slot;
    bool staged, pinned;
};
struct ep_hw {
    struct ep_nh nh[EP_CAP];
    struct ep_rule rules[EP_CAP];
    int n, adj;
    bool reserved, live;
    u32 lookup_before, mask;
};

/* SPDX-License-Identifier: GPL-2.0-only */
static bool allowed6(const u32 *ip)
{
    return (ip[0]>>29)==1 || (ip[0]>>25)==126; /* global unicast or ULA */
}
static bool eligible6(const struct ep_key *k)
{
    return k->in_vid && k->in_vid<4095 && k->out_vid && k->out_vid<4095 &&
        k->in_vid!=k->out_vid && allowed6(k->src6) && allowed6(k->dst6) &&
        memcmp(k->src6,k->dst6,16) &&
        ((k->proto==58 && !k->sport && !k->dport) ||
         ((k->proto==6 || k->proto==17) && k->sport && k->dport));
}

/* Template 3 alone matches one /128 on dedicated access ports.
 * Tagged routes also require template 4 for the source /128 and VID.
 * Neither mode supports policy routing, restricted zones or gateways. */
static void encode6(u32 *r,const struct ep_key *k,unsigned int port)
{
    r[0]=(u32)k->proto<<16;
    r[7]=0xff0000;
    if (k->proto!=58) {
        r[1]=((u32)k->sport<<16)|k->dport;
        r[8]=0xffffffff;
    }
    memcpy(r+2,k->dst6,16);
    r[9]=r[10]=r[11]=r[12]=0xffffffff;
    r[6]=(port<<16)|BIT(14)|(3<<8)|1;
}
static int rowid(struct ep_hw *h,int i)
{
    if (h->rules[i].path.key.tagged) return 222-2*i;
    return (h->rules[i].path.key.v6 ? 255 : 127)-i;
}

static bool ep_unicast(u32 a)
{
    unsigned int first = a >> 24;
    return first && first < 224 && first != 127 && (a >> 16) != 0xa9fe;
}

static bool ep_eligible(const struct ep_key *k)
{
    if (k->tagged && !k->v6) return false;
    if (k->v6) return eligible6(k);
    return k->in_vid>0 && k->in_vid<4095 && k->out_vid>0 && k->out_vid<4095 &&
        k->in_vid!=k->out_vid && k->src != k->dst && ep_unicast(k->src) && ep_unicast(k->dst) &&
        (k->proto == 1 || k->proto == 6 || k->proto == 17);
}

static bool ep_equal(const struct ep_key *a, const struct ep_key *b)
{
    if (a->v6 || b->v6)
        return a->v6 && b->v6 && a->tagged==b->tagged &&
            (!a->tagged || !memcmp(a->src6,b->src6,16)) && a->in_vid==b->in_vid && a->out_vid==b->out_vid &&
            a->proto==b->proto && a->sport==b->sport && a->dport==b->dport &&
            !memcmp(a->dst6,b->dst6,16);
    return a->src == b->src && a->dst == b->dst &&
           a->proto == b->proto && a->in_vid == b->in_vid && a->out_vid == b->out_vid;
}

/* Physical membership is unknown when observing the forwarded skb.
 * Never merge different source addresses before resolving both ports. */
static bool ep_candidate_equal(const struct ep_key *a,const struct ep_key *b)
{
    return ep_equal(a,b) && (!a->v6 || !memcmp(a->src6,b->src6,16));
}

/* Template 2, exact source/destination, protocol, ingress port, VLAN, DMAC.
 * word 14 bit 27 is asserted on readback on this chip. */
static int ep_encode(u32 r[18], const struct ep_key *k, unsigned int port, unsigned int l2)
{
    memset(r, 0, 18 * sizeof(u32));
    if (!ep_router || !ep_eligible(k) || port>=15 || l2 >= 8192)
        return -EINVAL;
    if (k->v6) {
        encode6(r,k,port);
    } else {
        r[0] = k->dst;
        r[1] = k->src;
        r[3] = ((u32)k->proto << 16) | 0x0800;
        r[4] = ((u32)k->in_vid << 16) | (ep_router >> 32);
        r[5] = (u32)ep_router;
        r[6] = (port << 16) | BIT(14) | (2 << 8) | 2;
        r[7] = r[8] = 0xffffffff;
        r[10] = 0x00ffffff;
        r[11] = 0x0fffffff;
        r[12] = 0xffffffff;
    }
    r[13] = (0x3f << 16) | BIT(14) | BIT(13) | (3 << 8) | 3;
    r[14] = BIT(31) | BIT(27);
    r[16] = (6U << 13) | l2;
    r[17] = BIT(13);
    return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only */
/* One inner 802.1Q tag, no outer tag. Only the even row routes.
 * Pairs occupy 160..223. Single IPv6 rules occupy 224..255. */
static void make_pair(struct ep_rule *rule)
{
    const struct ep_key *key=&rule->path.key;
    u32 *a=rule->acl,*b=rule->peer;
    a[6]|=BIT(4);
    a[13]|=BIT(4)|BIT(5);
    a[14]|=BIT(29);
    memset(b,0,18*sizeof(*b));
    b[6]=(a[6]&~3U)|2;  /* second match uses slot 2, fixed format 4 */
    b[13]=a[13];
    b[1]=key->in_vid;   /* ITAG at field 8. Exclude PCP and DEI. */
    b[8]=0xfff;
    memcpy(b+2,key->src6,16);
    b[9]=b[10]=b[11]=b[12]=0xffffffff;
    b[14]=BIT(31)|BIT(27);
}

static int ep_read(enum otto_table_id t, int n, u32 *v, int words)
{
    return otto_table_read_bytes(t, n, v, 0, words*sizeof(u32));
}
static bool ep_same(enum otto_table_id t, int n, const u32 *v, int words)
{
    u32 r[18];
    return !ep_read(t,n,r,words) && !memcmp(r,v,words*sizeof(u32));
}
static int ep_write(enum otto_table_id t, int n, const u32 *v, int words)
{
    if (otto_table_write_bytes(t,n,v,words*sizeof(u32)) || !ep_same(t,n,v,words))
        return -EIO;
    return 0;
}

static int ep_switch(struct otto_dsa_priv *p, u32 mask, u32 on)
{
    u32 v;
    if (regmap_update_bits(p->map,EP_LOOK,mask,on) ||
        regmap_read(p->map,EP_LOOK,&v) || (v&mask)!=on)
        return -EIO;
    return 0;
}

static int ep_reserve(struct otto_dsa_priv *p, struct ep_hw *h, bool dual)
{
    int span=dual?256:128;
    u32 lookup, tmpl, r[18];
    if (h->reserved)
        return 0;
    if (regmap_read(p->map, EP_TMPL,&tmpl) || ((tmpl>>6)&7)!=2 ||
        regmap_read(p->map,EP_LOOK,&lookup) ||
        (dual && (regmap_read(p->map, EP_TMPL+4,&tmpl) || (tmpl&0x1ff)!=0x118)) ||
        find_first_bit(p->pie_use_bm,span)!=span)
        return -EBUSY;
    for (int i=0; i<span; i++)
        if (ep_read(RTL8380_TBL_IACL,i,r,18) || memchr_inv(r,0,sizeof(r)))
            return -EBUSY;
    /* 0x0fff on EP1 after normal boot: enabled lookup does not imply
     * ownership. Only after the allocator and ALL rows prove this block
     * empty, turn its lookup off and verify before the first table write.
     * Other blocks are never changed. Caller unwinds a failed disable. */
    bitmap_set(p->pie_use_bm,0,span);
    h->mask=dual?3:1;
    h->reserved=true;
    h->lookup_before=lookup&h->mask;
    return ep_switch(p,h->mask,0);
}

/* Resolve a learned MAC in its own routing VID. Never infer a destination
 * from the VLAN number or from the order of the ports on the front panel.
 * Accept our own next-hop row only if its entire encoding still matches. */
static int ep_locate(struct otto_dsa_priv *p, const struct ep_hw *h, u64 mac, u16 vid)
{
    u64 seed=(mac<<12)|vid;
    u32 hash=p->r->l2_hash_key(p,seed);
    if (!vid || vid>=4095 || hash>=2048 || !mac || mac==ep_router ||
        (mac>>48) || (mac&BIT_ULL(40)))
        return -EINVAL;
    for (int j=0;j<4;j++) {
        u32 r[3];
        int port, index=hash*4+j;
        if (ep_read(RTL8380_TBL_L2_UC,index,r,3))
            return -EIO;
        if ((r[1]&0x0fffffff)!=(u32)(seed>>32) || r[2]!=(u32)seed)
            continue;
        port=(r[0]>>12)&0x1f;
        if (port>=15)
            return -EAGAIN;
        if (r[1]==(u32)(seed>>32) && (r[0]&~EP_AGE)==((u32)port<<12) &&
            (r[0]&EP_AGE))
            return port;
        for (int n=0;h->live && n<h->adj;n++) {
            const struct ep_nh *a=&h->nh[n];
            if (a->l2==index && a->mac==mac && a->vid==vid && a->port==port &&
                !memcmp(a->after,r,sizeof(r)))
                return port;
        }
        return -EAGAIN;
    }
    return -ENOENT;
}

/* One L2 entry per next-hop MAC and egress VLAN. Multiple destinations
 * reached through the same router share a slot. No unknown row is replaced. */
static int ep_find(struct otto_dsa_priv *p, struct ep_nh *a)
{
    u64 seed=(a->mac<<12)|a->vid;
    u32 hash=p->r->l2_hash_key(p,seed);
    if (hash>=2048 || !a->mac || a->mac==ep_router || (a->mac>>48) || (a->mac&BIT_ULL(40)))
        return -EINVAL;
    for (int j=0;j<4;j++) {
        u32 *r=a->before;
        a->l2=hash*4+j;
        if (ep_read(RTL8380_TBL_L2_UC,a->l2,r,3))
            return -EIO;
        if (r[1]!=(u32)(seed>>32) || r[2]!=(u32)seed)
            continue;
        /* Match by RVID. Only accept the observed zero auxiliary VID. */
        if ((r[0]&~EP_AGE)!=((u32)a->port<<12) || !(r[0]&EP_AGE))
            return -EAGAIN;
        a->route[0]=a->mac>>32;
        a->route[1]=(u32)a->mac;
        a->after[0]=r[0]|BIT(19)|a->slot;
        a->after[1]=r[1]|BIT(28);
        a->after[2]=r[2];
        return 0;
    }
    return -ENOENT;
}
static const u32 ep_empty[18];

static int ep_restore(struct otto_dsa_priv *p, struct ep_hw *h)
{
    int failed=0;
    if (!h->reserved)
        return 0;
    /* Never release the block while a write or its restoration is unverified. */
    if (ep_switch(p,h->mask,0))
        return -EIO;
    h->live=false;
    for (int i=h->n-1;i>=0;i--) {
        int row=rowid(h,i);
        if (ep_write(RTL8380_TBL_IACL,row,ep_empty,18))
            failed=1;
        if (h->rules[i].path.key.tagged && ep_write(RTL8380_TBL_IACL,row+1,ep_empty,18))
            failed=1;
    }
    for (int i=h->adj-1;i>=0;i--) {
        struct ep_nh *a=&h->nh[i];
        if (a->pinned) {
            u32 v[3];
            if (ep_read(RTL8380_TBL_L2_UC,a->l2,v,3))
                failed=1;
            else if (v[1]==a->after[1] && v[2]==a->after[2] &&
                     (v[0]&~EP_AGE)==(a->after[0]&~EP_AGE)) {
                if (ep_write(RTL8380_TBL_L2_UC,a->l2,a->before,3))
                    failed=1;
            } else if (v[1]==a->after[1] && v[2]==a->after[2]) {
                /* A changed next-hop row may still refer to our route slot. */
                failed=1;
                continue;
            }
            /* A deleted or re-learned row now belongs to the switch. */
        }
        if (a->staged && ep_write(RTL8380_TBL_ROUTING,a->slot,ep_empty,2))
            failed=1;
    }
    /* Never reactivate a table with an unverified partial restoration. */
    if (failed || ep_switch(p,h->mask,h->lookup_before))
        return -EIO;
    bitmap_clear(p->pie_use_bm,0,h->mask==3?256:128);
    memset(h,0,sizeof(*h));
    return 0;
}

/* A batch is constructed only after revoking the previous one. Caller
 * invokes ep_restore() on every error, including partial I/O. */
static int ep_program(struct otto_dsa_priv *p, struct ep_hw *h,
                      const struct ep_path *paths, int count)
{
    int rc;
    if (count < 1 || count > EP_CAP || h->reserved)
        return -EINVAL;
    bool dual=false;
    for (int i=0;i<count;i++) dual |= paths[i].key.v6;
    rc=ep_reserve(p,h,dual);
    if (rc)
        return rc;
    for (int i=0;i<count;i++) {
        const struct ep_path *path=&paths[i];
        struct ep_nh *a=NULL;
        struct ep_rule *rule=&h->rules[h->n];
        int vid=path->key.out_vid;
        if (!ep_eligible(&path->key) || (!path->key.v6 && !ep_unicast(path->via)) ||
            path->ingress>=15 || path->egress>=15 || path->ingress==path->egress)
            return -EINVAL;
        for (int j=0;j<h->adj;j++)
            if (h->nh[j].mac==path->mac && h->nh[j].vid==vid)
                a=&h->nh[j];
        if (!a) {
            a=&h->nh[h->adj];
            a->vid=vid;
            a->port=path->egress;
            a->mac=path->mac;
            a->slot=511-h->adj;
            rc=ep_find(p,a);
            if (rc==-EAGAIN || rc==-ENOENT)
                continue;
            if (rc)
                return rc;
            if (!ep_same(RTL8380_TBL_ROUTING,a->slot,ep_empty,2))
                return -EBUSY;
            h->adj++;
        }
        rule->path=*path;
        if (a->port!=path->egress || ep_encode(rule->acl,&path->key,path->ingress,a->l2))
            return -EINVAL;
        if (path->key.tagged) make_pair(rule);
        h->n++;
    }
    if (!h->n)
        return -EAGAIN;
    for (int i=0;i<h->adj;i++) {
        struct ep_nh *a=&h->nh[i];
        a->staged=true;
        if (ep_write(RTL8380_TBL_ROUTING,a->slot,a->route,2))
            return -EIO;
        if (!ep_same(RTL8380_TBL_L2_UC,a->l2,a->before,3))
            return -ESTALE;
        a->pinned=true;
        if (ep_write(RTL8380_TBL_L2_UC,a->l2,a->after,3))
            return -EIO;
    }
    for (int i=0;i<h->n;i++) {
        int row=rowid(h,i);
        if (h->rules[i].path.key.tagged && ep_write(RTL8380_TBL_IACL,row+1,h->rules[i].peer,18))
            return -EIO;
        if (ep_write(RTL8380_TBL_IACL,row,h->rules[i].acl,18))
            return -EIO;
    }
    /* Programming the even row mirrors AND1 onto the odd row. Its
     * immediate readback before pairing must still match the passive row.
     * Recheck all pairs after the batch, before enabling either block. */
    for (int i=0;i<h->n;i++) {
        struct ep_rule *r=&h->rules[i];
        if (!r->path.key.tagged) continue;
        r->peer[14]|=BIT(29);
        if (!ep_same(RTL8380_TBL_IACL,rowid(h,i),r->acl,18) ||
            !ep_same(RTL8380_TBL_IACL,rowid(h,i)+1,r->peer,18))
            return -EIO;
    }
    if (ep_switch(p,h->mask,h->mask))
        return -EIO;
    h->live=true;
    return 0;
}

static bool ep_intact(struct otto_dsa_priv *p, struct ep_hw *h)
{
    u32 lookup, tmpl;
    if (!h->live || regmap_read(p->map,EP_LOOK,&lookup) || (lookup&h->mask)!=h->mask ||
        (h->mask==3 && (regmap_read(p->map,EP_TMPL+4,&tmpl) || (tmpl&0x1ff)!=0x118)) ||
        regmap_read(p->map,EP_TMPL,&tmpl) || ((tmpl>>6)&7)!=2)
        return false;
    for (int i=0;i<h->adj;i++) {
        struct ep_nh *a=&h->nh[i];
        if (!ep_same(RTL8380_TBL_ROUTING,a->slot,a->route,2) ||
            !ep_same(RTL8380_TBL_L2_UC,a->l2,a->after,3))
            return false;
    }
    for (int i=0;i<h->n;i++)
        if (!ep_same(RTL8380_TBL_IACL,rowid(h,i),h->rules[i].acl,18) ||
            (h->rules[i].path.key.tagged &&
             !ep_same(RTL8380_TBL_IACL,rowid(h,i)+1,h->rules[i].peer,18)))
            return false;
    return true;
}
