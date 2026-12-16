/* SPDX-License-Identifier: GPL-2.0-only
 * A zone can hold at most one SVI per VID and one lower bridge. ifindex
 * values are local to init_net. No textual interface names cross this ABI. */
#define EP_MAX_VLANS 64
#define EP_REQUEST_MAX (32+16*EP_MAX_VLANS)
struct ep_zone {
    int limit;
    int bridge;
    int size;
    struct { int index; u16 vid; } svi[EP_MAX_VLANS];
};
static int ep_decimal(const char **p, int max)
{
    const char *s=*p;
    int v=0;
    if (*s<'1' || *s>'9') return 0;
    while (*s>='0' && *s<='9') {
        int d=*s-'0';
        if (v>(max-d)/10) return 0;
        v=v*10+d;
        ++s;
    }
    *p=s;
    return v;
}
/* Require canonical ascending VIDs so a harmless nft set reorder does not
 * invalidate the cache. Any change of device identity does invalidate it. */
static bool ep_parse_zone(struct ep_zone *z,const char *spec)
{
    int last=0;
    if (!spec) return false;
    z->limit=EP_CAP;
    if (*spec=='@') {
        ++spec;
        z->limit=ep_decimal(&spec,EP_CAP);
        if (!z->limit || *spec++!=' ') return false;
    }
    if (!(z->bridge=ep_decimal(&spec,2147483647))) return false;
    while (*spec) {
        int vid,index;
        if (z->size>=EP_MAX_VLANS || *spec++!=' ') return false;
        vid=ep_decimal(&spec,4094);
        if (vid<=last || *spec++!=':') return false;
        index=ep_decimal(&spec,2147483647);
        if (!index || index==z->bridge) return false;
        for (int j=0;j<z->size;j++)
            if (z->svi[j].index==index) return false;
        z->svi[z->size].vid=vid;
        z->svi[z->size++].index=index;
        last=vid;
    }
    return z->size>=2;
}
static int ep_index(const struct ep_zone *z,u16 vid)
{
    for (int i=0;i<z->size;i++)
        if (z->svi[i].vid==vid) return z->svi[i].index;
    return 0;
}
static bool ep_bound(const struct ep_zone *z,u16 vid,int index,int parent)
{
    return parent>0 && z->bridge==parent && index>0 && ep_index(z,vid)==index;
}
