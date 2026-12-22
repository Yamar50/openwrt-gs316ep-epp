static int issue(int fd,int port,struct po_step op) {
    if(op.index!=port-1 || op.index>=PORTS) return -1;
    frame q,r;
    memset(q,255,sizeof q);
    if(op.function==PRIORITY && op.value<=3) q[0]=0x1a;
    else if(op.function==PORT_LIMIT && op.value>=15 && op.value<=150) q[0]=0x16;
    else return -1;
    q[1]=0x75; q[2]=op.index; q[3]=op.value; q[11]=sum(q);
    if(tcflush(fd,TCIFLUSH) || write(fd,q,12)!=12) return -1;
    int n=0;
    int64_t end=nowms()+800;
    while(n<12){
        int ms=(int)(end-nowms());
        struct pollfd p={.fd=fd,.events=POLLIN};
        if(ms<=0 || ms>800 || poll(&p,1,ms)<1 || !(p.revents&POLLIN)) break;
        int got=read(fd,r+n,12-n);
        if(got<=0) break;
        n+=got;
    }
    int ack=n==12 && valid(q,r);
    // No repeating a setter, even when the command reply is ambiguous.
    return ack && r[3]!=0 ? -1 : 0;
}
