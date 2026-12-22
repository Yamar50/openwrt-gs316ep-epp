// SPDX-License-Identifier: MIT
// Units at the UART are 0.1 W. No user-provided limit, save, reset or port command.
enum { EP_DW=1800, EPP_DW=2310, BD_BYTES=65536 };

static int identify(const unsigned char *buf,size_t n) {
    int model=0, flag=0;
    if (n!=BD_BYTES) return 0;
    for (size_t i=0;i<n;) {
        const unsigned char *end=memchr(buf+i,0,n-i);
        if (!end) {
            // Reject an incomplete field. Only erased bytes may follow the last NUL.
            for (;i<n;i++) if(buf[i]!=0xff) return 0;
            break;
        }
        const char *p=(const char *)buf+i;
        if (!strncmp(p,"boardmodel=",11)) {
            if (model) return 0;
            if (!strcmp(p,"boardmodel=GS316EP_RTL8380_BOARD")) model=-1; else if (!strcmp(p,"boardmodel=GS316EP")) model=EP_DW;
            else if (!strcmp(p,"boardmodel=GS316EP_RTL8380_8218D") || !strcmp(p,"boardmodel=GS316EPP_RTL8380_BOARD") || !strcmp(p,"boardmodel=GS316EPP")) model=EPP_DW;
            else return 0;
        } else if (!strncmp(p,"prjflag=",8)) {
            if (flag) return 0;
            if (!strcmp(p,"prjflag=0")) flag=EP_DW;
            else if (!strcmp(p,"prjflag=1")) flag=EPP_DW;
            else return 0;
        }
        i=(size_t)(end-buf)+1;
    }
    return model==-1 ? flag : (model==flag ? model : 0);
}
static int board_model(void) {
    static unsigned char bd[BD_BYTES];
    if (!identity("/sys/class/mtd/mtd1/name","bdinfo\n") ||
        !identity("/sys/class/mtd/mtd1/size","65536\n")) return 0;
    FILE *f=fopen("/dev/mtd1ro","rb");
    if (!f) return 0;
    size_t n=fread(bd,1,sizeof bd,f);
    int ok=!ferror(f);
    fclose(f);
    int value=ok ? identify(bd,n) : 0;
    memset(bd,0,sizeof bd);
    return value;
}
static int profile(void) {
    int value=board_model();
    // Deployment requires the original model-specific PSU. It cannot be sensed.
    if (!identity("/rom/usr/lib/gs316ep/oem-supply","GS316EP 200W GS316EPP 254W\n")) return 0;
    return value;
}
static int in_window(unsigned target, unsigned prev, unsigned used) {
    if(used>prev) return 0;
    return (target==EP_DW && prev==EP_DW) ||
           (target==EPP_DW && prev>=2200 && prev<=EPP_DW);
}
static int allowed_now(unsigned target,unsigned limit,unsigned used) {
    if(!in_window(target,limit,used)) return 0;
    char expected[160],s[160];
    FILE *f=fopen("/tmp/ep1-budget/status","rb");
    if(!f) return 0;
    size_t n=fread(s,1,sizeof s,f);
    int ok=!ferror(f) && n<sizeof s;
    fclose(f);
    if(!ok) return 0;
    const char *model=target==EP_DW?"GS316EP":"GS316EPP";
    int k=snprintf(expected,sizeof expected,"model=%s target_mW=%u prior_mW=%u\nresult=unchanged\n",
                   model,limit*100,limit*100);
    if(k>0 && n==(size_t)k && !memcmp(s,expected,n)) return 1;
    k=snprintf(expected,sizeof expected,"model=%s target_mW=%u prior_mW=0\nreadback_mW=%u ack=1\nresult=applied\n",
               model,limit*100,limit*100);
    return limit==target && k>0 && n==(size_t)k && !memcmp(s,expected,n);
}
static int set_once(int fd,unsigned target,const char *marker) {
    frame q,r;
    if (target!=EP_DW && target!=EPP_DW) return 1;
    memset(q,0xff,sizeof q);
    q[0]=0x18; q[1]=0x70; q[2]=0; q[3]=target>>8; q[4]=target&255;
    q[5]=q[6]=0; q[11]=sum(q);
    int once=open(marker,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    if (once<0 || close(once)) return 2;
    if (tcflush(fd,TCIFLUSH) || write(fd,q,sizeof q)!=sizeof q) return 3;
    size_t n=0;
    int64_t end=nowms()+1000;
    while (n<sizeof r) {
        int ms=(int)(end-nowms());
        struct pollfd p={.fd=fd,.events=POLLIN};
        if(ms<=0 || ms>1000 || poll(&p,1,ms)<1 || !(p.revents&POLLIN)) break;
        int got=read(fd,r+n,sizeof r-n);
        if(got<=0) break;
        n+=got;
    }
    int ack=n==sizeof r && valid(q,r) && r[3]==0;
    usleep(200000);
    // Read back even after an ambiguous response. Do not transmit the setter twice.
    if (query(fd,BUDGET,-1,r) || r[6]!=0 || be16(r+4)!=target) return 4;
    printf("readback_mW=%u ack=%d\n",100U*be16(r+4),ack);
    return ack ? 0 : 5;
}
static int reconcile(int fd,unsigned target,int write_allowed,const char *marker) {
    frame r;
    if (target!=EP_DW && target!=EPP_DW) return 20;
    if (query(fd,INFO,-1,r) || r[3]!=16 || be16(r+5)!=0xe1ff || r[8]!=6 || (r[9]&4)) return 21;
    if (query(fd,BUDGET,-1,r) || r[6]) return 22;
    unsigned prev=be16(r+4);
    if (prev==0 ? be16(r+2)!=0 : !in_window(target,prev,be16(r+2))) return 23;
    if (query(fd,BUDGET,-1,r) || r[6] || be16(r+4)!=prev || be16(r+2)>prev) return 25;
    printf("model=%s target_mW=%u prior_mW=%u\n",target==EP_DW?"GS316EP":"GS316EPP",
           (prev?prev:target)*100,prev*100);
    if (prev) {
        // No writes to a live supply. Disagreement is visible through status.
        if (write_allowed) (void)restore_policy(fd,0);
        puts("result=unchanged"); return 0; }
    if (!write_allowed) { puts("result=different"); return 24; }
    if (access(marker,F_OK)==0 || errno!=ENOENT) return 39;
    int rc=restore_off(fd,target);
    if (rc) return rc;
    rc=restore_policy(fd,1);
    if (rc) return rc;
    rc=set_once(fd,target,marker);
    if (rc) return 30+rc;
    puts("result=applied");
    return 0;
}
