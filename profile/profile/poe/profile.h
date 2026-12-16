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
