/* SPDX-License-Identifier: GPL-2.0-only
 * Included only in bridge_track.c. No access outside the ustpd worker.
 * Key by the actual bridge port's ifname: the bonding master, never a slave.
 * UCI option p<hex-encoded-ifname> 'participate:cost:priority:edge'. */
#include <uci.h>
#include <sys/stat.h>
#include <ctype.h>
#ifndef EP1_CONFIG
#define EP1_CONFIG "/etc/config/ep1rstp"
#endif
#define EP1_LIMIT 64
struct ep_policy {
    char name[IFNAMSIZ];
    unsigned enabled, cost, priority, edge;
};
static const struct ep_policy ep_default = { "", 1, 0, 128, 0 };
static struct ep_policy ep_entries[EP1_LIMIT];
static unsigned ep_count;
static bool ep_loaded, ep_valid;

static int ep_hex(char x)
{
    return x >= '0' && x <= '9' ? x-'0' :
           x >= 'a' && x <= 'f' ? x-'a'+10 : -1;
}
static bool ep_decode(struct ep_policy *p, const struct uci_option *opt)
{
    const char *name = opt->e.name;
    if (opt->type != UCI_TYPE_STRING || *name++ != 'p')
        return false;
    size_t n = strlen(name);
    if (!n || n%2 || n >= 2*IFNAMSIZ)
        return false;
    for (size_t i = 0; i < n; i+=2) {
        int a=ep_hex(name[i]), b=ep_hex(name[i+1]);
        if (a < 0 || b < 0)
            return false;
        unsigned char c = (a << 4) | b;
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.'))
            return false;
        p->name[i/2] = c;
    }
    p->name[n/2] = 0;
    if (p->name[0] == '.') return false;
    const char *s = opt->v.string;
    unsigned *val[] = { &p->enabled, &p->cost, &p->priority, &p->edge };
    for (int i=0; i<4; ++i) {
        if (*s < '0' || *s > '9') return false;
        unsigned v=0, digits=0;
        while (*s >= '0' && *s <= '9') {
            if (++digits>9 || (digits>1 && v==0)) return false;
            v=v*10+(*s++-'0');
        }
        *val[i]=v;
        if (i<3 && *s++ != ':') return false;
    }
    return !*s && p->enabled<=1 && p->cost<=MAX_PATH_COST &&
           p->priority<=240 && p->priority%16==0 && p->edge<=2;
}
static bool ep_parse(FILE *in, struct ep_policy *out, unsigned *count)
{
    struct uci_context *c=uci_alloc_context();
    struct uci_package *pkg=NULL;
    struct uci_element *el;
    bool valid=false;
    if (!c) return false;
    if (uci_import(c,in,"ep1rstp",&pkg,true)!=UCI_OK || !pkg || ferror(in)) goto done;
    uci_foreach_element(&pkg->sections,el) {
        struct uci_section *sec=uci_to_section(el);
        struct uci_element *e;
        if (valid || strcmp(sec->type,"policy") || strcmp(el->name,"ports")) {
            valid=false;
            goto done;
        }
        uci_foreach_element(&sec->options,e) {
            if (*count>=EP1_LIMIT || !ep_decode(&out[*count],uci_to_option(e))) goto done;
            ++*count;
        }
        valid=true;
    }
done:
    uci_free_context(c);
    return valid;
}
static void ep_load(void)
{
    struct ep_policy tmp[EP1_LIMIT] = {0};
    unsigned count=0;
    FILE *file=fopen(EP1_CONFIG,"r");
    struct stat st;
    ep_valid=file && fstat(fileno(file),&st)==0 && S_ISREG(st.st_mode) &&
        st.st_size>0 && st.st_size<=16384 && ep_parse(file,tmp,&count);
    if (file) fclose(file);
    ep_loaded=true;
    /* Never replace a valid configuration with a partially read one. */
    if (!ep_valid) return;
    memcpy(ep_entries,tmp,count*sizeof(tmp[0]));
    ep_count=count;
}
static const struct ep_policy *ep_find(const char *name)
{
    for (unsigned i=0; i<ep_count; ++i)
        if (strcmp(name,ep_entries[i].name)==0) return &ep_entries[i];
    return &ep_default;
}
static void ep_apply(port_t *p)
{
    if (!ep_loaded) ep_load();
    const struct ep_policy *v=ep_find(p->sysdeps.name);
    per_tree_port_t *pt=GET_CIST_PTP_FROM_PORT(p);
    const bool off=!v->enabled;
    const bool edge=off || v->edge==1, automatic=!off && v->edge==0;
    const bool filter=off || get_bpdu_filter(p->sysdeps.name)>0;
    if (p->dontTxmtBpdu==off && p->bpduFilterPort==filter &&
        p->AdminEdgePort==edge && p->AutoEdge==automatic &&
        p->AdminExternalPortPathCost==v->cost && pt->AdminInternalPortPathCost==v->cost &&
        GET_PRIORITY_FROM_IDENTIFIER(pt->portId)==v->priority) return;

    /* Participating again must start a fresh handshake, without stale root
     * information. Never force BR_STATE_FORWARDING via a separate writer. */
    bool reset=p->portEnabled && (p->dontTxmtBpdu!=off || p->bpduFilterPort!=filter);
    if (reset) MSTP_IN_set_port_enable(p,false,p->sysdeps.speed,p->sysdeps.duplex);
    CIST_PortConfig cfg={
        .set_admin_external_port_path_cost=true, .admin_external_port_path_cost=v->cost,
        .set_admin_edge_port=true, .admin_edge_port=edge,
        .set_auto_edge_port=true, .auto_edge_port=automatic,
        .set_bpdu_filter_port=true, .bpdu_filter_port=filter,
        .set_dont_txmt=true, .dont_txmt=off
    };
    MSTI_PortConfig tree={
        .set_admin_internal_port_path_cost=true, .admin_internal_port_path_cost=v->cost,
        .set_port_priority=true, .port_priority=v->priority/16
    };
    MSTP_IN_set_cist_port_config(p,&cfg);
    MSTP_IN_set_msti_port_config(pt,&tree);
    if (reset) MSTP_IN_set_port_enable(p,true,p->sysdeps.speed,p->sysdeps.duplex);
}
static void ep_export(FILE *out)
{
    fprintf(out,"policy 1 %u\n",ep_valid);
    for (unsigned i=0;i<ep_count;i++) {
        const struct ep_policy *v=&ep_entries[i];
        fprintf(out,"saved %s %u:%u:%u:%u\n",v->name,v->enabled,v->cost,v->priority,v->edge);
    }
}
static void ep_export_port(FILE *out,port_t *p)
{
    per_tree_port_t *pt=GET_CIST_PTP_FROM_PORT(p);
    fprintf(out,"applied %s %s %u %u %u %u %u %u %u %u\n",
        p->bridge->sysdeps.name,p->sysdeps.name,!p->dontTxmtBpdu,
        (unsigned)p->AdminExternalPortPathCost,
        (unsigned)GET_PRIORITY_FROM_IDENTIFIER(pt->portId),
        p->AdminEdgePort ? 1u : (p->AutoEdge ? 0u : 2u),
        (unsigned)p->ExternalPortPathCost,(unsigned)p->bpduFilterPort,
        (unsigned)pt->AdminInternalPortPathCost,(unsigned)p->sysdeps.up);
}
