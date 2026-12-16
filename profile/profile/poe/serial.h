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
    case INFO: case BUDGET:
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
static int identity(const char *path,const char *want) {
    char buf[80];
    FILE *f=fopen(path,"r");
    if(!f) return 0;
    int ok=fgets(buf,sizeof(buf),f) && !strcmp(buf,want);
    fclose(f);
    return ok;
}

static int serial(int (*fn)(int)) {
    int fd=open("/dev/ttyS1",O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
    if(fd<0 || flock(fd,LOCK_EX|LOCK_NB)) {perror("serial1");return 4;}
    struct termios t,save;
    if(tcgetattr(fd,&save)) return 5;
    t=save;
    cfmakeraw(&t);
    t.c_cflag &= ~(CSTOPB|PARENB|CRTSCTS|CSIZE);
    t.c_cflag |= (CS8|CLOCAL|CREAD);
    if(cfsetispeed(&t,B19200) || cfsetospeed(&t,B19200) || tcsetattr(fd,TCSANOW,&t)) return 6;
    int result=fn(fd);
    if(tcsetattr(fd,TCSANOW,&save)) result=7;
    close(fd);
    return result;
}
static int target_ok(void) {
    return identity("/tmp/sysinfo/board_name","netgear,gs316ep\n") && !access(EP1_DRIVER,F_OK);
}
static int controller(int fd, unsigned *limit) {
    frame r;
    if(query(fd,INFO,-1,r) || r[3]!=16 || be16(r+5)!=0xe1ff || r[8]!=6 ||
       query(fd,BUDGET,-1,r) || r[6]) return -1;
    *limit=be16(r+4)*100U;
    return 0;
}
