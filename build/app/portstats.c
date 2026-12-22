/* SPDX-License-Identifier: GPL-2.0-only */
/* Read cached RTL839x hardware statistics through rtnetlink; no register writes. */
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <linux/if.h>
#include <linux/if_link.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <syslog.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#define PORTS 50
struct sample {
    bool present;
    int index, carrier;
    struct rtnl_link_stats64 stats;
};
static volatile sig_atomic_t stopping;
static bool to_stdout;
static uint32_t sequence;

static void interrupted(int sig) { (void)sig; stopping = 1; }
static uint64_t micros(clockid_t id) {
    struct timespec ts;
    if (clock_gettime(id, &ts)) { perror("clock_gettime"); exit(1); }
    return (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
}
static void emit(const char *line) {
    if (to_stdout) puts(line);
    else syslog(LOG_INFO, "%s", line);
}
static int port_number(const char *name) {
    if (strncmp(name, "lan", 3)) return 0;
    char *end;
    long p = strtol(name + 3, &end, 10);
    if (*end || p < 1 || p > PORTS) return 0;
    char exact[IFNAMSIZ];
    snprintf(exact, sizeof(exact), "lan%ld", p);
    return !strcmp(name, exact) ? (int)p : 0;
}
static int parse_link(const struct nlmsghdr *h, struct sample out[PORTS + 1]) {
    if (h->nlmsg_len < NLMSG_LENGTH(sizeof(struct ifinfomsg))) return -1;
    const struct ifinfomsg *info = NLMSG_DATA(h);
    int len = (int)h->nlmsg_len - (int)NLMSG_LENGTH(sizeof(*info));
    const struct rtattr *a = IFLA_RTA(info);
    char name[IFNAMSIZ] = "";
    struct sample s = {.index = info->ifi_index, .carrier = -1};
    for (; RTA_OK(a, len); a = RTA_NEXT(a, len)) {
        size_t n = RTA_PAYLOAD(a);
        if (a->rta_type == IFLA_IFNAME && n && n <= sizeof(name) &&
            memchr(RTA_DATA(a), 0, n)) memcpy(name, RTA_DATA(a), n);
        if (a->rta_type == IFLA_CARRIER && n >= 1)
            s.carrier = !!*(const unsigned char *)RTA_DATA(a);
        if (a->rta_type == IFLA_STATS64 && n >= offsetof(struct rtnl_link_stats64, rx_crc_errors) + sizeof(uint64_t)) {
            memcpy(&s.stats, RTA_DATA(a), n < sizeof(s.stats) ? n : sizeof(s.stats));
            s.present = true;
        }
    }
    if (len) return -1;
    int port = port_number(name);
    if (port) {
        if (!s.present || out[port].present) return -1;
        out[port] = s;
    }
    return 0;
}
static int collect(struct sample out[PORTS + 1]) {
    memset(out, 0, sizeof(struct sample) * (PORTS + 1));
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) return -1;
    struct sockaddr_nl local = {.nl_family = AF_NETLINK}, kernel = {.nl_family = AF_NETLINK};
    int rc = -1;
    if (bind(fd, (void *)&local, sizeof(local))) goto done;
    struct { struct nlmsghdr h; struct ifinfomsg i; } req = {
        .h = {.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifinfomsg)),
              .nlmsg_type = RTM_GETLINK, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
              .nlmsg_seq = ++sequence}, .i = {.ifi_family = AF_UNSPEC}
    };
    if (sendto(fd, &req, req.h.nlmsg_len, 0, (void *)&kernel, sizeof(kernel)) != (ssize_t)req.h.nlmsg_len) goto done;
    uint64_t deadline = micros(CLOCK_MONOTONIC) + 2000000;
    while (!stopping && micros(CLOCK_MONOTONIC) < deadline) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        int ready = poll(&p, 1, 200);
        if (ready < 0) { if (errno == EINTR) continue; goto done; }
        if (!ready) continue;
        union { struct nlmsghdr align; char data[32768]; } buffer;
        struct sockaddr_nl sender = {0};
        struct iovec iov = {.iov_base = buffer.data, .iov_len = sizeof(buffer.data)};
        struct msghdr msg = {.msg_name = &sender, .msg_namelen = sizeof(sender), .msg_iov = &iov, .msg_iovlen = 1};
        ssize_t bytes = recvmsg(fd, &msg, 0);
        if (bytes <= 0 || msg.msg_flags & MSG_TRUNC || sender.nl_pid) goto done;
        int left = (int)bytes;
        for (struct nlmsghdr *h = (void *)buffer.data; NLMSG_OK(h, left); h = NLMSG_NEXT(h, left)) {
            if (h->nlmsg_seq != sequence || h->nlmsg_flags & NLM_F_DUMP_INTR) goto done;
            if (h->nlmsg_type == NLMSG_DONE) {
                if (h->nlmsg_len >= NLMSG_LENGTH(sizeof(int))) {
                    int error;
                    memcpy(&error, NLMSG_DATA(h), sizeof(error));
                    if (error) goto done;
                }
                rc = 0; goto done;
            }
            if (h->nlmsg_type == NLMSG_ERROR) goto done;
            if (h->nlmsg_type == RTM_NEWLINK && parse_link(h, out)) goto done;
        }
        if (left) goto done;
    }
done:
    close(fd);
    return rc;
}
static bool reset_counters(const struct sample *now, const struct sample *old) {
    if (now->index != old->index) return true;
#define RESET(field) if (now->stats.field < old->stats.field) return true
    RESET(rx_bytes); RESET(tx_bytes); RESET(rx_packets); RESET(tx_packets);
    RESET(rx_errors); RESET(tx_errors); RESET(rx_dropped); RESET(tx_dropped);
    RESET(rx_crc_errors); RESET(collisions); RESET(multicast);
#undef RESET
    return false;
}
static void rate(char out[32], uint64_t bytes, uint64_t dt) {
    if (!dt) { strcpy(out, "NA"); return; }
    /* Avoid uint64 multiplication overflow for very large counters. */
    snprintf(out, 32, "%.0f", (double)bytes * 8000000.0 / (double)dt);
}
static void report_port(int port, const struct sample *now, const struct sample *old,
                        uint64_t seq, uint64_t at, uint64_t dt) {
    const char *kind = !old->present ? "baseline" : reset_counters(now, old) ? "reset" : "delta";
    char rx[32] = "NA", tx[32] = "NA", line[1024];
    if (!strcmp(kind, "delta")) {
        rate(rx, now->stats.rx_bytes - old->stats.rx_bytes, dt);
        rate(tx, now->stats.tx_bytes - old->stats.tx_bytes, dt);
    }
    snprintf(line, sizeof(line),
        "v=1 seq=%"PRIu64" mono_ms=%"PRIu64" port=%d link=%s sample=%s dt_ms=%"PRIu64
        " rx_bytes=%"PRIu64" tx_bytes=%"PRIu64" rx_pkts=%"PRIu64" tx_pkts=%"PRIu64
        " rx_err=%"PRIu64" tx_err=%"PRIu64" rx_drop=%"PRIu64" tx_drop=%"PRIu64
        " rx_crc=%"PRIu64" collisions=%"PRIu64" multicast=%"PRIu64" rx_bps=%s tx_bps=%s",
        seq, at / 1000, port, now->carrier < 0 ? "unknown" : now->carrier ? "up" : "down", kind, dt / 1000,
        (uint64_t)now->stats.rx_bytes, (uint64_t)now->stats.tx_bytes,
        (uint64_t)now->stats.rx_packets, (uint64_t)now->stats.tx_packets,
        (uint64_t)now->stats.rx_errors, (uint64_t)now->stats.tx_errors,
        (uint64_t)now->stats.rx_dropped, (uint64_t)now->stats.tx_dropped,
        (uint64_t)now->stats.rx_crc_errors, (uint64_t)now->stats.collisions,
        (uint64_t)now->stats.multicast, rx, tx);
    emit(line);
}
static unsigned number(const char *s, unsigned max) {
    char *end;
    errno = 0;
    unsigned long n = strtoul(s, &end, 10);
    if (errno || !*s || *end || *s == '-' || n > max) { fprintf(stderr, "invalid number: %s\n", s); exit(2); }
    return (unsigned)n;
}
int main(int argc, char **argv) {
    unsigned interval = 30, count = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--stdout")) to_stdout = true;
        else if (!strcmp(argv[i], "--once")) count = 1;
        else if (!strcmp(argv[i], "--interval") && i + 1 < argc) interval = number(argv[++i], 86400);
        else if (!strcmp(argv[i], "--count") && i + 1 < argc) count = number(argv[++i], 10000);
        else { fprintf(stderr, "usage: %s [--interval SEC] [--count N|--once] [--stdout]\n", argv[0]); return 2; }
    }
    if (!interval && (!count || !to_stdout)) { fputs("zero interval requires bounded count and stdout\n", stderr); return 2; }
    int lock = -1;
    if (!to_stdout) {
        lock = open("/var/run/gs750e-portstats.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) { perror("portstats lock"); return 1; }
    }
    signal(SIGTERM, interrupted); signal(SIGINT, interrupted);
    openlog("gs750e-portstats", LOG_PID, LOG_DAEMON);
    struct sample old[PORTS + 1] = {0}, now[PORTS + 1];
    uint64_t last = 0, next = micros(CLOCK_MONOTONIC);
    bool failed = false;
    for (uint64_t n = 1; !stopping && (!count || n <= count); n++) {
        uint64_t start = micros(CLOCK_MONOTONIC), cpu = micros(CLOCK_PROCESS_CPUTIME_ID);
        char summary[256];
        if (collect(now)) {
            if (!stopping) emit("v=1 event=collection_failed counters=unavailable");
            failed = true;
        } else {
            unsigned ports = 0;
            uint64_t at = micros(CLOCK_MONOTONIC);
            for (int p = 1; p <= PORTS; p++) if (now[p].present) {
                report_port(p, &now[p], &old[p], n, at, last ? at - last : 0); ports++;
            }
            snprintf(summary, sizeof(summary), "v=1 event=sample_done seq=%"PRIu64" ports=%u elapsed_us=%"PRIu64" cpu_us=%"PRIu64,
                     n, ports, micros(CLOCK_MONOTONIC) - start, micros(CLOCK_PROCESS_CPUTIME_ID) - cpu);
            emit(summary);
            if (!ports) failed = true;
            memcpy(old, now, sizeof(old)); last = at;
        }
        if (count && n == count) break;
        next += (uint64_t)interval * 1000000;
        uint64_t at = micros(CLOCK_MONOTONIC);
        if (next < at) next = at; /* never catch up with a burst */
        struct timespec ts = {.tv_sec = (time_t)(next / 1000000), .tv_nsec = (long)(next % 1000000) * 1000};
        while (!stopping && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {}
    }
    if (lock >= 0) close(lock);
    closelog();
    return failed && count ? 1 : 0;
}
