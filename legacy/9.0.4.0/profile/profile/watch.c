// SPDX-License-Identifier: GPL-2.0-only
// A 6 second kernel lease backs up the event-driven policy checks.
#include <sys/socket.h>
#include <sys/wait.h>
#include <linux/netlink.h>
#include <linux/netfilter/nfnetlink.h>
#include <poll.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>

// SPDX-License-Identifier: GPL-2.0-only
// The kernel still requires a policy verified in the last six seconds.
// Avoid a fixed two-second sleep on top of a slow validation.
#include <stdint.h>
#include <time.h>
#include <sys/resource.h>
#include <sys/stat.h>
static int64_t monotonic_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static int delay_ms(int64_t elapsed) {
    if (elapsed<0) return 0;
    return elapsed>=1500 ? 500 : 2000-(int)elapsed;
}
struct stats {
    int64_t last, peak, gap;
    unsigned count, slow;
};
static void note(struct stats *v,int64_t start,int64_t end) {
    int64_t gap=v->last?end-v->last:0;
    v->last=end;
    v->count++;
    if (end-start>v->peak) v->peak=end-start;
    if (gap>v->gap) v->gap=gap;
    if (gap>=6000) v->slow++;
    // RAM-only observations. Never issue a refresh or prolong a lease here.
    char path[]="/var/run/ep1-watch.XXXXXX";
    int fd=mkstemp(path);
    if (fd<0) return;
    char line[256];
    int n=snprintf(line,sizeof line,
        "cycles=%u end_ms=%lld run_ms=%lld gap_ms=%lld max_run_ms=%lld max_gap_ms=%lld gap_ge_6000=%u\n",
        v->count,(long long)end,(long long)(end-start),(long long)gap,
        (long long)v->peak,(long long)v->gap,v->slow);
    int ok=n>0 && n<(int)sizeof line && write(fd,line,n)==n;
    if (close(fd) || !ok || rename(path,"/var/run/ep1-watch.stats")) unlink(path);
}

static volatile sig_atomic_t stop;
static void done(int sig) { (void)sig; stop=1; }
static int command(const char *op) {
    pid_t p=fork();
    if(p<0) return -1;
    if(!p) {
        execl("/usr/sbin/gs316ep-route","gs316ep-route",op,(char *)0);
        _exit(127);
    }
    int status;
    while(waitpid(p,&status,0)<0) if(errno!=EINTR)return -1;
    return WIFEXITED(status)?WEXITSTATUS(status):-1;
}
static void block(void) {
    int fd=open("/sys/kernel/debug/ep1route/policy",O_WRONLY|O_CLOEXEC);
    if(fd>=0) {
        if(write(fd,"firewall\n",9)!=9)perror("ep1route withdrawal");
        close(fd);
    }
}
int main(void) {
    struct sockaddr_nl local={.nl_family=AF_NETLINK,
        .nl_groups=1U<<(NFNLGRP_NFTABLES-1)};
    int fd=socket(AF_NETLINK,SOCK_RAW|SOCK_NONBLOCK|SOCK_CLOEXEC,NETLINK_NETFILTER);
    if(fd<0 || bind(fd,(struct sockaddr*)&local,sizeof(local))) {
        block(); return 1;
    }
    signal(SIGTERM,done);
    signal(SIGINT,done);
    struct pollfd pollfd={.fd=fd,.events=POLLIN};
    struct stats stats={0};
    // A small scheduling preference for the validator and its children.
    // No real-time scheduling, no inherited boost for the web server.
    if (setpriority(PRIO_PROCESS,0,-4)) perror("ep1route priority");
    while(!stop){
        int64_t start=monotonic_ms();
        if(start<0 || command("renew")) break;
        int64_t end=monotonic_ms();
        if(end<start || stop) break;
        note(&stats,start,end);
        int64_t now=monotonic_ms();
        if(now<end) break;
        int rc=poll(&pollfd,1,delay_ms(now-start));
        if(!rc)continue;
        if(rc<0 && errno==EINTR)continue;
        block();
        if(rc<0 || (pollfd.revents & (POLLHUP|POLLNVAL)))break;
        unsigned char buf[8192];
        while(!stop && recv(fd,buf,sizeof(buf),0)>0) {}
        if(!stop && errno!=EAGAIN && errno!=ENOBUFS)break;
    }
    command("suspend");
    close(fd);
    return !stop;
}
