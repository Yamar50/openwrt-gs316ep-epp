// SPDX-License-Identifier: MIT
// Bounded GS316 Gen1 policy changes. Cannot enable power or change total budget.
#include "serial.h"
#include "profile.h"
#include "port_policy.h"

#define POLICY_WRITER
#include "saved.h"
static struct table settings;
struct pair { int pr, mw; };
struct request { int port, state; struct pair was,want; };
static struct request req;
static const char *result="unavailable";
static int target;
static int same(struct pair a,struct pair b) { return a.mw==b.mw && a.pr==b.pr; }
static int fail(const char *s) { result=s; return 1; }
static int number(const char *s) {
    if(!*s || (*s=='0' && s[1]) || strlen(s)>5) return -1;
    int x=0;
    while(*s) {
        if(*s<'0' || *s>'9') return -1;
        x=x*10+*s++-'0';
    }
    return x;
}
static int usable(struct pair p) {
    return p.pr>=0 && p.pr<=PRIORITY_MAX && po_oem_ui_limit(p.mw);
}
static int parse(char **a) {
    req.port=number(a[0]);
    req.state=number(a[1]);
    req.was=(struct pair){number(a[2]),number(a[3])};
    req.want=(struct pair){number(a[4]),number(a[5])};
    return req.port>=1 && req.port<=PORTS && (req.state==0 || req.state==1) &&
           usable(req.was) && usable(req.want);
}
static int healthy(int fd) {
    unsigned limit;
    frame r;
    return !controller(fd,&limit) && !query(fd,BUDGET,-1,r) && !r[6] &&
        limit==be16(r+4)*100U && allowed_now(target,limit/100U,be16(r+2));
}
static int show(int fd) {
    int valid_settings=!load_table(&settings);
    if(!healthy(fd)) return 1;
    for(int i=0;i<PORTS;i++){
        frame r;
        if(query(fd,EXT,i,r)) return 1;
        struct saved v=settings.row[i];
        printf("%d %u %u %u %d %u %u\n",i+1,r[4],r[5],r[6],valid_settings,v.mw,v.pr);
    }
    return 0;
}
// Limit changes only in the confirmed user-defined mode. Never change detection,
// PSE type, disconnect handling, enable bit or mode as a side effect.
static int guard(int fd,struct pair expected) {
    int i=req.port-1;
    frame cfg,st,mt,r;
    char name[64];
    snprintf(name,sizeof name,"/sys/class/net/lan%d/carrier",req.port);
    if(!healthy(fd) || query(fd,CONFIG,i,cfg) || query(fd,STATUS,i,st) ||
       query(fd,METER,i,mt) || query(fd,EXT,i,r)) return fail("unavailable");
    if(cfg[3]!=req.state || st[3]!=req.state || be16(mt+5) || be16(mt+9) ||
       !identity(name,"0\n")) return fail("busyport");
    if(r[4]!=USER_MODE) return fail("mode");
    if(r[6]!=expected.pr || (int)r[5]*UNIT_MW!=expected.mw) return fail("stale");
    return 0;
}
#include "issue.h"
static int step(int fd,struct po_step op,struct pair want) {
    int rc=issue(fd,req.port,op);
    for(int n=0;n<2;n++){
        usleep(200000);
        if(guard(fd,want)) return fail("uncertain");
    }
    if(rc) return fail("uncertain");
    return 0;
}
static int update(int fd) {
    struct po_plan p;
    struct pair cur=req.was;
    if(guard(fd,cur) || guard(fd,cur)) return 1;
    if(same(cur,req.want)) {result="unchanged";return 0;}
    if(cur.mw!=req.want.mw){
        if(po_user_limit(req.port,req.want.mw,&p)) return fail("invalid");
        cur.mw=req.want.mw;
        // Mode 2 was checked twice, so there is no reason to set it again.
        if(step(fd,p.steps[0],cur)) return 1;
    }
    if(cur.pr!=req.want.pr){
        if(guard(fd,cur)) return fail("uncertain");
        if(po_priority(req.port,req.want.pr,&p)) return fail("invalid");
        if(step(fd,p.steps[0],req.want)) return 1;
    }
    result="verified"; return 0;
}
static int apply(int fd) {
    if(load_table(&settings))return fail("profile");
    if(update(fd))return 1;
    struct saved *s=&settings.row[req.port-1];
    if(s->pr==(unsigned)req.want.pr && s->mw==(unsigned)req.want.mw)return 0;
    *s=(struct saved){req.want.pr,req.want.mw};
    if(save_table(&settings))return fail("unsaved");
    result="verified";
    return 0;
}
static int selftest(void) {
    if(number("1x")!=-1 || number("0001")!=-1 || number("123456")!=-1 ||
       number("-1")!=-1 || number("0") || number("30000")!=30000)return 1;
    for(int pr=-1;pr<=4;pr++)for(int x=-1;x<=30001;x++)
        if(usable((struct pair){pr,x})!=(pr>=0 && pr<=3 && x>=3000 && x<=30000 && !(x%200))) return 1;
    puts("PASS 180018 policy pairs and decimal parsing");
    return 0;
}
int main(int argc,char **argv) {
    int list=argc==2 && !strcmp(argv[1],"list");
    if(argc==2 && !strcmp(argv[1],"selftest"))return selftest();
    if(!list && (argc!=8 || strcmp(argv[1],"set") || !parse(argv+2))) {
        puts("invalid");return 2;
    }
    if(!target_ok() || !(target=profile())) {puts("identity");return 3;}
    int l=open("/var/lock/ep1-poe.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if(l<0 || flock(l,LOCK_EX|LOCK_NB)){puts("busy");return 4;}
    int rc=serial(list?show:apply);
    if(!list) puts(rc==7 ? "uncertain":result);
    close(l);
    return rc;
}
