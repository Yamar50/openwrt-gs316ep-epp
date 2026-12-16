// SPDX-License-Identifier: MIT
// File local to the installed configuration. No inferred defaults for unset ports.
#include <sys/stat.h>
#define POLICY "/etc/gs316ep-port-policy"
struct saved { unsigned pr, mw; };
struct table { struct saved row[PORTS]; };
static unsigned checksum(const char *p,int n) {
    unsigned h=2166136261U;
    for(int i=0;i<n;i++) h=(h^(unsigned char)p[i])*16777619U;
    return h;
}
static int encode(const struct table *s,char *buf) {
    int n=snprintf(buf,512,"v1\n");
    for(unsigned i=0;i<PORTS;i++) {
        const struct saved *v=s->row+i;
        if(!v->mw)continue;
        if(v->pr>3 || v->mw>30000 || !po_oem_ui_limit((int)v->mw))return -1;
        n+=snprintf(buf+n,512-n,"%u %u %u\n",i+1,v->pr,v->mw);
    }
    return n+snprintf(buf+n,512-n,"end %08x\n",checksum(buf,n));
}
static int load_table(struct table *s) {
    char raw[513],expected[512];
    struct stat st;
    memset(s,0,sizeof *s);
    int f=open(POLICY,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(f<0)return errno==ENOENT?0:-1;
    int ok=!fstat(f,&st)&&S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<512;
    ssize_t n=ok?read(f,raw,512):-1;
    if(close(f)||n<16||n!=st.st_size||memcmp(raw,"v1\n",3))return -1;
    raw[n]=0;
    char *p=raw+3;
    unsigned last=0;
    while(*p>='1' && *p<='9') {
        unsigned port,pr,mw;
        int len=0;
        if(sscanf(p,"%2u %1u %5u%n",&port,&pr,&mw,&len)!=3||len<=0||p[len]!='\n'||
           port<=last||port>PORTS||pr>3||mw>30000||!po_oem_ui_limit((int)mw))return -1;
        s->row[port-1]=(struct saved){pr,mw};
        last=port; p+=len+1;
    }
    return last && encode(s,expected)==n && !memcmp(expected,raw,n)?0:-1;
}
#ifdef POLICY_WRITER
static int save_table(const struct table *s) {
    char buf[512],tmp[]=POLICY ".XXXXXX";
    int n=encode(s,buf);
    if(n<=0)return -1;
    int f=mkstemp(tmp);
    if(f<0)return -1;
    int ok=write(f,buf,n)==n && !fsync(f);
    if(close(f)||!ok||rename(tmp,POLICY)){unlink(tmp);return -1;}
    f=open("/etc",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if(f<0)return -1;
    ok=!fsync(f);
    struct table check;
    if(close(f)||!ok||load_table(&check)||memcmp(s,&check,sizeof check))return -1;
    return 0;
}
#endif
