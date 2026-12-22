// SPDX-License-Identifier: MIT
// The board firmware and kernel gen1 driver both use port command 0x00.
// Normal 802.3 detection only. No power mode, global, reset or save commands.
static int admin(int fd, int port, int enable, unsigned target, int cold) {
    if (port<0 || port>=15 || (enable!=0 && enable!=1)) return 2;
    frame r, q;
    if (query(fd,INFO,-1,r) || r[3]!=16 || be16(r+5)!=0xe1ff || r[8]!=6) return 8;
    if (query(fd,BUDGET,-1,r) || r[6]!=0 || (cold ?
        (enable || be16(r+4) || be16(r+2)) :
        !allowed_now(target,be16(r+4),be16(r+2)))) return 9;
    if (query(fd,CONFIG,port,r) || r[3]>1) return 10;
    if (r[3]==enable) { if (!cold) puts("unchanged"); return 0; }
    if (query(fd,STATUS,port,r) || (enable && r[3]!=0) || (cold && r[3]!=1)) return 11;
    if (query(fd,CONFIG,port,r) || r[3]!=1-enable) return 12;
    memset(q,0xff,sizeof(q));
    q[0]=0x00; q[1]=0x72; q[2]=port; q[3]=enable; q[11]=sum(q);
    if (tcflush(fd,TCIFLUSH) || write(fd,q,12)!=12) return 13;
    int n=0;
    int64_t end=nowms()+800;
    while(n<12) {
        int ms=(int)(end-nowms());
        struct pollfd f={.fd=fd,.events=POLLIN};
        if(ms<=0 || ms>800 || poll(&f,1,ms)<1 || !(f.revents&POLLIN)) break;
        int got=read(fd,r+n,12-n);
        if(got<=0) break;
        n+=got;
    }
    int ack=n==12 && valid(q,r) && r[3]==0;
    // A missing acknowledgement is ambiguous. Never repeat the setter.
    usleep(250000);
    int nack=n==12 && valid(q,r) && r[3]!=0;
    int cfg=query(fd,CONFIG,port,r) ? -1 : r[3];
    if (cold) {
        int log=open("/tmp/ep1-budget/off.log",O_WRONLY|O_APPEND|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600);
        if (log>=0) {
            dprintf(log,"port=%d bytes=%d ack=%d nack=%d first_config=%d\n",port+1,n,ack,nack,cfg);
            close(log);
        }
        if (nack || cfg<0 || cfg>1) return 15;
    }
    if(cfg!=enable || !ack) return 14;
    if (!cold) puts("verified");
    return 0;
}
