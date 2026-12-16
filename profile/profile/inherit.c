/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Yamar50/a.b.c.
 * Consume the local read-only config partition on stdin.
 * Emit only canonical management parameters and numeric LACP members.
 */
#include "read-store.h"
#include <arpa/inet.h>

#define E "1.3.6.1.4.1.2076."
#define S "1.3.6.1.2.1."
#define V E "116.7.1.4."
#define A E "27.1.5.1."
#define ROUTES S "4.24.4.1."
#define DEFAULT_ROUTE ROUTES "16.0.0.0.0.0.0.0.0.0."
#define PREFIX(s,p) (!strncmp((s),(p),sizeof(p)-1))

static unsigned decimal(const char *s)
{
    unsigned n=0;
    if (!*s || (*s=='0' && s[1])) return 99999;
    for (; *s; s++) {
        if (*s<'0' || *s>'9' || n>999) return 99999;
        n=10*n+(unsigned)(*s-'0');
    }
    return n;
}

/* Only repeated identical values may describe the same port. */
static int set(unsigned *slot, unsigned value)
{
    CHECK(value<=4094 && (!*slot || *slot==value+1));
    *slot=value+1;
    return 1;
}

struct management {
    unsigned fields, method, route;
    struct in_addr address, mask, broadcast, gateway;
};

static int valid_host(uint32_t ip)
{
    unsigned first=ip>>24;
    return first && first!=127 && first<224;
}

/* Fields are independent of the order of the OEM address table. Accept
 * a default route only after both creation and activation of the same row. */
static int management_row(struct management *m, const char *oid,
                          const char *type, const char *value, char op)
{
    if (PREFIX(oid,ROUTES)) {
        struct in_addr gw;
        CHECK(PREFIX(oid,DEFAULT_ROUTE) && !strcmp(type," 2"));
        CHECK(inet_pton(AF_INET,oid+sizeof(DEFAULT_ROUTE)-1,&gw)==1);
        if (!m->route) {
            CHECK(op=='1' && !strcmp(value,"5"));
            m->gateway=gw;
        } else {
            CHECK(m->route==1 && op=='2' && !strcmp(value,"1") &&
                  m->gateway.s_addr==gw.s_addr);
        }
        m->route++;
        return 1;
    }
    if (!strcmp(oid,A "1.25")) {
        CHECK(op=='2' && !strcmp(type," 2") && !(m->fields&1));
        m->method=decimal(value);
        CHECK(m->method==1 || m->method==3);
        m->fields|=1;
        return 1;
    }
    unsigned bit;
    struct in_addr *dst;
    if (!strcmp(oid,A "2.25")) {bit=2;dst=&m->address;}
    else if (!strcmp(oid,A "3.25")) {bit=4;dst=&m->mask;}
    else if (!strcmp(oid,A "4.25")) {bit=8;dst=&m->broadcast;}
    else return 1;
    CHECK(op=='2' && !strcmp(type,"64") && !(m->fields&bit));
    CHECK(inet_pton(AF_INET,value,dst)==1);
    m->fields|=bit;
    return 1;
}

static int management_ok(const struct management *m)
{
    uint32_t ip=ntohl(m->address.s_addr), mask=ntohl(m->mask.s_addr);
    uint32_t bcast=ntohl(m->broadcast.s_addr), gw=ntohl(m->gateway.s_addr);
    CHECK(m->fields==15);
    if (m->method==3) return !ip && !mask && bcast==UINT32_MAX && !m->route;
    uint32_t host=~mask, net=ip&mask;
    CHECK(m->method==1 && mask && host>=3 && !(host&(host+1)));
    CHECK(valid_host(ip) && ip!=net && ip!=bcast && bcast==(net|host));
    if (m->route) {
        CHECK(m->route==2 && valid_host(gw) && (gw&mask)==net);
        CHECK(gw!=net && gw!=bcast && gw!=ip);
    }
    return 1;
}

static int inspect(void)
{
    static const byte ident[]={255,255,255,255,1,0,0,0,'G','S','3','1','6','E','P',0};
    static const char schema[]=E "81.1.39.0\t 4\t   3\t0.7\n";
    CHECK(length>64+sizeof(schema) && !memcmp(cfg,ident,sizeof(ident)));
    CHECK(!memcmp(cfg+64,schema,sizeof(schema)-1));
    size_t end=length;
    /* Web exports may add a NUL for word alignment. The enclosing
     * JFFS2 CRC checks are independent of this vendor trailer. */
    if (cfg[end-1]==0 && !memcmp(cfg+end-10,"\nCKSUM:",7)) end--;
    CHECK(!memcmp(cfg+end-9,"\nCKSUM:",7));
    end-=8;
    unsigned mode[17]={0}, group[17]={0}, vlan=0, pvid=0, member=0;
    unsigned needed=0, enabled=0, members=0, mask=0;
    struct management m={0};
    char parent[100]="", oid[192];
    for (size_t pos=64+sizeof(schema)-1;pos<end;) {
        char *start=(char *)cfg+pos;
        char *nl=memchr(start,'\n',end-pos);
        CHECK(nl && nl>start && nl-start<=2048);
        pos+=(size_t)(nl-start)+1;
        *nl=0;
        char *tail=start, *op=strsep(&tail,"\t");
        CHECK(tail && !memchr(start,0,(size_t)(tail-start)-1));
        if (op[0]=='@') {
            size_t len=(size_t)(nl-tail);
            CHECK(len<sizeof(parent) && strspn(tail,"0123456789.")==len);
            strcpy(parent,tail);
            continue;
        }
        CHECK(!strcmp(op,"1") || !strcmp(op,"2"));
        char *suffix=strsep(&tail,"\t");
        CHECK(tail && *suffix && strspn(suffix,"0123456789.")==strlen(suffix));
        CHECK(*suffix!='.' || *parent);
        int width=snprintf(oid,sizeof(oid),"%s%s",*suffix=='.'?parent:"",suffix);
        CHECK(width>0 && (size_t)width<sizeof(oid));
        char *type=strsep(&tail,"\t");
        CHECK(tail && strspn(type," 0123456789")==strlen(type));
        CHECK((size_t)(tail-start)==strlen(op)+strlen(suffix)+strlen(type)+3);
        if (!strcmp(type," 4")) {
            CHECK(!PREFIX(oid,ROUTES) && !PREFIX(oid,A));
            char *len=strsep(&tail,"\t");
            CHECK(tail);
            while (*len==' ') len++;
            CHECK(decimal(len)==(unsigned)(nl-tail));
            if (nl-tail==8 && !memcmp(tail,"vlanMgmt",8)) {
                CHECK(!strcmp(oid,S "31.1.1.1.18.25"));
                needed|=1;
            }
            continue;
        }
        CHECK(!memchr(tail,0,(size_t)(nl-tail)));
        if (PREFIX(oid,ROUTES) || PREFIX(oid,A)) {
            CHECK(management_row(&m,oid,type,tail,*op));
        } else if (!strcmp(oid,E "27.1.4.1.2.25")) {
            CHECK(!strcmp(type," 2") && !strcmp(tail,"135"));
            needed|=2;
        } else if (!strcmp(oid,E "27.1.4.1.2.17")) {
            CHECK(!strcmp(type," 2") && !strcmp(tail,"161"));
            needed|=4;
        } else if (PREFIX(oid,V "4.1.2.")) {
            CHECK(!strcmp(oid,V "4.1.2.0.1") && !strcmp(type," 2"));
            if (!vlan) CHECK(*op=='1' && !strcmp(tail,"5"));
            else CHECK(vlan==1 && *op=='2' && !strcmp(tail,"1"));
            vlan++;
        } else if (PREFIX(oid,V "5.1.1.")) {
            CHECK(PREFIX(oid,V "5.1.1.0.1.") && !strcmp(type," 2"));
            unsigned n=decimal(oid+sizeof(V "5.1.1.0.1.")-1);
            CHECK(n>=1 && n<=24);
            if (n<=17) {
                CHECK(!strcmp(tail,"2"));
                member|=1u<<(n-1);
            } else CHECK(!strcmp(tail,"5"));
        } else if (PREFIX(oid,V "7.1.1.")) {
            unsigned n=decimal(oid+sizeof(V "7.1.1.")-1);
            CHECK(n>=1 && n<=24 && !strcmp(type,"66") && !strcmp(tail,"1"));
            pvid|=1u<<(n-1);
        } else if (PREFIX(oid,S "2.2.1.7.")) {
            unsigned n=decimal(oid+sizeof(S "2.2.1.7.")-1);
            CHECK(n>=1 && n<=25 && !strcmp(type," 2") && !strcmp(tail,"1"));
            enabled|=1u<<(n-1);
        } else if (PREFIX(oid,E "63.3.1.1.11.")) {
            unsigned n=decimal(oid+sizeof(E "63.3.1.1.11.")-1);
            CHECK(n>=1 && n<=16 && !strcmp(type," 2"));
            CHECK(set(&group[n],decimal(tail)));
        } else if (PREFIX(oid,E "63.3.1.1.2.")) {
            unsigned n=decimal(oid+sizeof(E "63.3.1.1.2.")-1);
            CHECK(n>=1 && n<=16 && !strcmp(type," 2"));
            CHECK(set(&mode[n],decimal(tail)));
        } else if (!strcmp(oid,E "63.2.1.1.5.17")) {
            CHECK(!strcmp(type," 2") && !strcmp(tail,"2"));
            needed|=8;
        }
    }
    CHECK((needed&3)==3 && management_ok(&m) && vlan==2);
    for (unsigned n=1;n<=16;n++) {
        if (group[n]==1 && mode[n]==4) continue;
        /* Code 17 is the first aggregator. Keep port one independent. */
        CHECK(group[n]==18 && mode[n]==2 && n>1 && n<16);
        mask|=1u<<(n-1);
        members++;
    }
    CHECK(!members || (members>=2 && members<=8 && needed==15));
    unsigned required=members ? 0x1ffff : 0xffff;
    CHECK((member&required)==required && (pvid&required)==required && (enabled&required)==required);
    if (m.method==3) printf("dhcp 1");
    else {
        char ip[INET_ADDRSTRLEN], nm[INET_ADDRSTRLEN], gw[INET_ADDRSTRLEN];
        CHECK(inet_ntop(AF_INET,&m.address,ip,sizeof ip));
        CHECK(inet_ntop(AF_INET,&m.mask,nm,sizeof nm));
        CHECK(inet_ntop(AF_INET,&m.gateway,gw,sizeof gw));
        printf("static 1 %s %s %s",ip,nm,gw);
    }
    for (unsigned n=1;n<=16;n++) if (mask&(1u<<(n-1))) printf(" %u",n);
    putchar('\n');
    return fflush(stdout)==0;
}

int main(void)
{
    if (fread(flash,1,AREA,stdin)!=AREA || ferror(stdin)) return 1;
    return config() && inspect()?0:1;
}
