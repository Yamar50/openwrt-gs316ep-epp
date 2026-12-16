// SPDX-License-Identifier: MIT
// Called from budget-boot inside the existing UART lock. With a nonzero budget
// inspect only. Never toggle PoE or raise a budget here.
#include "port_policy.h"
#include "saved.h"
#include "issue.h"
static int observe(int fd,int i,int cold,struct saved *cur) {
    frame r;
    if((cold && (!idle_budget(fd)||!idle_port(fd,i,-1))) ||
       query(fd,EXT,i,r) || r[4]!=USER_MODE || r[6]>3 ||
       !po_oem_ui_limit(r[5]*UNIT_MW))return -1;
    cur->pr=r[6];cur->mw=r[5]*UNIT_MW;
    return 0;
}
static int equal_policy(struct saved a,struct saved b) {
    return a.pr==b.pr && a.mw==b.mw;
}
static int replay(int fd,int i,struct po_step op,struct saved before,struct saved after) {
    frame r;
    struct saved got;
    if(observe(fd,i,1,&got)||!equal_policy(got,before)||query(fd,BUDGET,-1,r)||
        r[6]||be16(r+4)||be16(r+2))return -1;
    int rc=issue(fd,i+1,op);
    for(int check=0;check<2;check++){
        usleep(200000);
        if(observe(fd,i,1,&got)||!equal_policy(got,after))return -1;
    }
    return rc;
}
static int restore_policy(int fd,int cold) {
    struct table wanted,initial={0};
    if(load_table(&wanted))return 50;
    unsigned n=0,changed=0;
    for(int i=0;i<PORTS;i++) {
        if(!wanted.row[i].mw)continue;
        n++;
        if(observe(fd,i,cold,&initial.row[i]))return 51;
    }
    if(!n)return 0;
    FILE *log=fopen("/tmp/ep1-budget/policy","w");
    if(!log)return 52;
    int rc=0;
    for(int i=0;i<PORTS;i++) {
        struct saved w=wanted.row[i],cur=initial.row[i],got;
        struct po_plan plan;
        if(!w.mw)continue;
        fprintf(log,"port=%d prior=%u/%u wanted=%u/%u\n",i+1,cur.pr,cur.mw,w.pr,w.mw);
        if(cold && cur.mw!=w.mw){
            struct saved next={cur.pr,w.mw};
            if(po_user_limit(i+1,(int)w.mw,&plan)||replay(fd,i,plan.steps[0],cur,next)){rc=53;break;}
            cur=next;
            changed++;
        }
        if(cold && cur.pr!=w.pr){
            if(po_priority(i+1,(int)w.pr,&plan)||replay(fd,i,plan.steps[0],cur,w)){rc=54;break;}
            changed++;
        }
        if(observe(fd,i,cold,&got)||!equal_policy(got,w)){rc=55;break;}
    }
    if(!rc && cold && !idle_budget(fd))rc=56;
    fprintf(log,"cold=%d entries=%u writes=%u rc=%d\n",cold,n,changed,rc);
    fclose(log);
    return rc;
}
