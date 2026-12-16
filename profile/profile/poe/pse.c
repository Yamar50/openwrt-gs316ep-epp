// SPDX-License-Identifier: MIT
// EP1 gen1 status. Only explicit administrative on/off may change a channel.
#define _DEFAULT_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/file.h>
#include <termios.h>
#include <poll.h>
#include <time.h>

#define EP1_BUILD "GS316-DHCP\n"
#define EP1_DRIVER "/sys/bus/platform/drivers/of_serial/18002100.uart"
typedef uint8_t frame[12];
enum { INFO=0x20, STATUS=0x21, EXT=0x26, CONFIG=0x25, SUPPLY=0x27, BUDGET=0x23, METER=0x30 };
static unsigned be16(const uint8_t *p) {return ((unsigned)p[0]<<8)|p[1];}
static uint8_t sum(const frame f) {
    uint8_t s=0;
    for (int i=0;i<11;i++) s+=f[i];
    return s;
}
static int make_query(frame q, int op, int port, uint8_t seq) {
    switch (op) {
    case INFO: case BUDGET: case SUPPLY:
        if (port!=-1) return -1;
        break;
    case STATUS: case EXT: case CONFIG: case METER:
        if (port<0 || port>14) return -1;
        break;
    default: return -1;
    }
    memset(q,0xff,12);
    q[0]=(uint8_t)op;
    q[1]=seq;
    q[2]=(uint8_t)port;
    q[11]=sum(q);
    return 0;
}
static int valid(const frame q, const frame r) {
    if (q[0]!=r[0] || q[1]!=r[1] || sum(r)!=r[11] || !memcmp(q,r,12)) return 0;
    if (q[0]==INFO) return r[3]>=15 && r[3]<=16 && be16(r+5)!=65535;
    if (q[0]==BUDGET) return r[6]<8;
    if (q[0]==SUPPLY) return 1;
    if (q[2]!=r[2]) return 0;
    if (q[0]==STATUS && r[3]>6) return 0;
    return 1;
}
static int64_t nowms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return -1;
    return (int64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}
static int query(int fd, int op, int port, frame r) {
    static unsigned seq=0;
    frame q;
    if (make_query(q,op,port,seq++)) return -1;
    if (tcflush(fd,TCIFLUSH) || write(fd,q,12)!=12) {perror("serial send"); return -1;}
    int64_t end=nowms()+400;
    int n=0;
    while (n<12) {
        int ms=(int)(end-nowms());
        struct pollfd p={.fd=fd,.events=POLLIN};
        if (ms<=0 || ms>400 || poll(&p,1,ms)<1 || !(p.revents&POLLIN)) break;
        int got=read(fd,r+n,12-n);
        if (got<=0) break;
        n+=got;
    }
    if (n!=12 || !valid(q,r)) {
        fprintf(stderr,"PSE query %02x index=%d count=%d rejected",op,port,n);
        for (int i=0;i<n;i++) fprintf(stderr," %02x",r[i]);
        fputc('\n',stderr);
        return -1;
    }
    return 0;
}
static int allowed_now(unsigned,unsigned,unsigned);
#include "channel.h"
static int capture(int fd, const char *what) {
    frame r;
    if (query(fd,INFO,-1,r)) return 1;
    printf("info ports=%u id=%04x mcu=%u remote=%u\n",r[3],be16(r+5),r[8],(r[9]>>2)&1);
    if (r[3]!=16 || be16(r+5)!=0xe1ff || r[8]!=6) return 1;
    if (!strcmp(what,"info")) return 0;
    if (query(fd,BUDGET,-1,r)) return 1;
    printf("budget index=%u limit_mW=%u used_raw=%u\n", r[6],be16(r+4)*100U,be16(r+2));
    if (query(fd,SUPPLY,-1,r)) return 1;
    printf("supply raw=%u,%u\n",be16(r+3),be16(r+5));
    for (int p=(!strcmp(what,"last") ? 14:0);p<15;p++) {
        frame config, meter;
        if (query(fd,STATUS,p,r) || query(fd,CONFIG,p,config) || query(fd,METER,p,meter)) return 1;
        printf("index=%d config=%u state=%u detail=%u class_raw=%u mA=%u mW=%u\n",
            p,config[3],r[3],r[4],r[5],be16(meter+5),be16(meter+9)*100U);
    }
    return 0;
}
static int selftest(void) {
    frame q,r;
    if (make_query(q,INFO,-1,0) || q[11]!=0x17 || valid(q,q)) return 1;
    memcpy(r,q,12); r[3]=16; r[5]=0x59; r[6]=0x01; r[11]=sum(r);
    if (!valid(q,r)) return 2;
    for (int i=0;i<12;i++) {r[i]^=1; if(valid(q,r)) return 3; r[i]^=1;}
    for (int op=0;op<=255;op++) for (int i=-1;i<=16;i++) {
        int allowed=(i==-1 && (op==INFO || op==BUDGET || op==SUPPLY)) ||
                    (i>=0 && i<=14 && (op==STATUS || op==EXT || op==CONFIG || op==METER));
        if ((make_query(q,op,i,0)==0)!=allowed) return 4;
    }
    if(make_query(q,STATUS,14,0) || q[11]!=0x27) return 5;
    memcpy(r,q,12); r[3]=2; r[11]=sum(r);
    if(!valid(q,r)) return 6;
    r[2]--; r[11]=sum(r); if(valid(q,r)) return 7;
    r[2]++; r[1]++; r[11]=sum(r); if(valid(q,r)) return 8;
    puts("PASS 4608 opcode/index combinations, echo, bit flips, port and sequence");
    return 0;
}
static int identity(const char *path,const char *want) {
    char buf[80];
    FILE *f=fopen(path,"r");
    if(!f) return 0;
    int ok=fgets(buf,sizeof(buf),f) && !strcmp(buf,want);
    fclose(f);
    return ok;
}
// SPDX-License-Identifier: MIT
// This file is included by the userspace helper, after the existing UART
// primitives. There are no new opcodes. Never enable a channel during boot.
#include <sys/stat.h>
#define SAVED_OFF "/etc/gs316ep-poe-off"
#define DEFAULT_OFF "/rom/usr/lib/gs316ep/poe-off-expected"

static int decode_off(const char *s, size_t len, unsigned *mask) {
    unsigned bits=0, last=0;
    if (!len || len>36 || s[len-1]!='\n') return -1;
    for (size_t pos=0;pos<len-1;) {
        if (s[pos]<'1' || s[pos]>'9') return -1;
        unsigned port=(unsigned)(s[pos++]-'0');
        if (s[pos]>='0' && s[pos]<='9')
            port=port*10+(unsigned)(s[pos++]-'0');
        if (port>15 || port<=last) return -1;
        last=port;
        bits|=1U<<(port-1);
        if (pos<len-1 && (s[pos++]!=' ' || pos==len-1)) return -1;
    }
    *mask=bits;
    return 0;
}

static int load_off(unsigned *mask) {
    int f=open(SAVED_OFF,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if (f<0 && errno==ENOENT)
        f=open(DEFAULT_OFF,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if (f<0) return -1;
    char s[40];
    struct stat st;
    int ok=!fstat(f,&st) && S_ISREG(st.st_mode) && !st.st_uid &&
           !(st.st_mode&022) && st.st_size>=1 && st.st_size<(off_t)sizeof s;
    ssize_t n=ok ? read(f,s,sizeof s) : -1;
    close(f);
    return n>0 && n==st.st_size ? decode_off(s,(size_t)n,mask) : -1;
}

// Called by the locked management wrapper only for an explicit verified
// ON/OFF, never for either half of a reset. No device writes in this path.
static int remember_off(int port,int enable) {
    unsigned old,readback;
    if (port<0 || port>=15 || (enable!=0 && enable!=1) || load_off(&old))
        return 61;
    unsigned bits=enable ? old&~(1U<<port) : old|(1U<<port);
    if (bits==old) return 0;
    char text[48],tmp[]=SAVED_OFF ".XXXXXX";
    int len=0;
    for (int i=0;i<15;i++)
        if (bits&(1U<<i))
            len+=snprintf(text+len,sizeof(text)-(size_t)len,"%s%d",len?" ":"",i+1);
    text[len++]='\n';
    int fd=mkstemp(tmp);
    if (fd<0) return 62;
    int ok=write(fd,text,len)==len && !fsync(fd);
    if (close(fd) || !ok || rename(tmp,SAVED_OFF)) {
        unlink(tmp);
        return 63;
    }
    int dir=open("/etc",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if (dir<0) return 64;
    int synced=!fsync(dir);
    close(dir);
    if (!synced || load_off(&readback) || readback!=bits) return 64;
    return 0;
}

static int idle_budget(int fd) {
    frame r;
    return !query(fd,BUDGET,-1,r) && !r[6] && !be16(r+4) && !be16(r+2);
}
static int idle_port(int fd,int port,int expected) {
    frame r;
    if (query(fd,CONFIG,port,r) || r[3]>1) return 0;
    unsigned c=r[3];
    if (expected>=0 && c!=(unsigned)expected) return 0;
    if (query(fd,STATUS,port,r) || r[3]!=c) return 0;
    return !query(fd,METER,port,r) && !be16(r+5) && !be16(r+9);
}
// SPDX-License-Identifier: MIT
// A port OFF can take effect even if its reply is lost. The only retries
// permitted here are reads. Never relax the budget setter acknowledgement.
static int stop_once(int fd,int i,unsigned target) {
    int result=admin(fd,i,0,target,1);
    if (result && result!=14) return 0;
    int consecutive=0;
    for (int j=0;j<5;j++) {
        if (j) usleep(250000);
        if (!idle_budget(fd)) return 0;
        frame r;
        if (query(fd,METER,i,r) || be16(r+5) || be16(r+9)) return 0;
        if (query(fd,CONFIG,i,r) || r[3]>1) return 0;
        int cfg=r[3];
        if (query(fd,STATUS,i,r) || r[3]>1) return 0;
        consecutive=(!cfg && !r[3]) ? consecutive+1 : 0;
        if (consecutive==2) return 1;
    }
    return 0;
}

static int restore_off(int fd,unsigned target) {
    unsigned mask;
    if (load_off(&mask) || !idle_budget(fd)) return 40;
    // Validate the whole profile before the first setter.
    for (int i=0;i<15;i++)
        if ((mask&(1U<<i)) && !idle_port(fd,i,-1)) return 41;
    if (mask) {
        int once=open("/tmp/ep1-budget/ports-attempt",
                      O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
        if (once<0 || close(once)) return 42;
        for (int i=0;i<15;i++) {
            if ((mask&(1U<<i)) && !stop_once(fd,i,target)) return 43;
        }
        for (int i=0;i<15;i++)
            if ((mask&(1U<<i)) && !idle_port(fd,i,0)) return 44;
    }
    return idle_budget(fd) ? 0 : 45;
}

#include "restore.h"
#include "budget.h"
int main(int argc,char **argv) {
    // Read-only identification is available independently for pre-upgrade inspection.
    if (argc==2 && !strcmp(argv[1],"board-model")) {
        int id=board_model();
        if (!id) return 10;
        printf("model=%s nominal_max_mW=%u\n",id==EP_DW?"GS316EP":"GS316EPP",100U*id);
        return 0;
    }
    int boot=argc==2 && !strcmp(argv[1],"budget-boot");
    int inspect=argc==2 && !strcmp(argv[1],"budget-check");
    int port = -1, enable = -1;
    int remember=argc==4 && !strcmp(argv[1],"remember");
    if (remember || (argc==4 && !strcmp(argv[1],"admin"))) {
        for (int i=1;i<=15;i++) {
            char name[4];
            snprintf(name,sizeof(name),"%d",i);
            if (!strcmp(name,argv[2])) port=i-1;
        }
        if (!strcmp(argv[3],"enable")) enable=1;
        if (!strcmp(argv[3],"disable")) enable=0;
        if (port<0 || enable<0) return 2;
    } else if (argc!=2) return 2;
    if (!strcmp(argv[1],"selftest")) return selftest();
    if (!boot && !inspect && port<0 && strcmp(argv[1],"info") && strcmp(argv[1],"last") && strcmp(argv[1],"all")) return 2;
    if (!identity("/etc/gs316ep-build",EP1_BUILD) ||
        !identity("/tmp/sysinfo/board_name","netgear,gs316ep\n") ||
        access(EP1_DRIVER,F_OK)) return 3;
    unsigned target=0;
    if (boot || inspect || port>=0) {
        target=profile();
        if (!target) return 11;
    }
    if (remember) return remember_off(port,enable);
    int fd=open("/dev/ttyS1",O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
    if(fd<0 || flock(fd,LOCK_EX|LOCK_NB)) {perror("serial1");return 4;}
    struct termios t,save;
    if(tcgetattr(fd,&save)) return 5;
    t=save;
    cfmakeraw(&t);
    t.c_cflag &= ~(CSTOPB|PARENB|CRTSCTS|CSIZE);
    t.c_cflag |= (CS8|CLOCAL|CREAD);
    if(cfsetispeed(&t,B19200) || cfsetospeed(&t,B19200) || tcsetattr(fd,TCSANOW,&t)) return 6;
    int result=boot || inspect ? reconcile(fd,target,boot,"/tmp/ep1-budget/attempt") :
        port<0 ? capture(fd,argv[1]) : admin(fd,port,enable,target,0);
    if(tcsetattr(fd,TCSANOW,&save)) result=7;
    close(fd);
    return result;
}
