/* SPDX-License-Identifier: GPL-2.0-only */
/* GS750E connected IPv4/IPv6 host-route manager.
 * Keep the IPv4 self-gateway convention. IPv6 uses a direct /128 so the
 * neighbour can also be selected as a gateway by other routes. Its offload
 * requires support for direct IPv6 host routes in the switch driver.
 * No direct register writes, kernel instruction patches, or config-store writes.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fib_rules.h>
#include <linux/if_addr.h>
#include <linux/neighbour.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <unistd.h>

#define CAP 8192
#define ADDR_CAP 1024
#define IF_CAP 32
#define OWN_PROTOCOL 201
#define OWN_METRIC 42700
struct iface { char name[IFNAMSIZ]; unsigned index, flags; };
struct ipaddr { unsigned family; unsigned char bytes[16]; };
struct address { struct ipaddr ip; unsigned ifindex, prefix, flags; };
struct neighbor { struct ipaddr ip; unsigned ifindex, state; bool lladdr; };
struct route {
    struct ipaddr dst, gateway;
    uint32_t metric;
    unsigned ifindex, prefix, table, protocol, type, scope, flags;
};
struct snapshot {
    struct address addresses[ADDR_CAP]; unsigned naddr;
    struct neighbor neighbors[CAP]; unsigned nneigh;
    struct route routes[CAP]; unsigned nroute;
    bool custom_rules_v4, custom_rules_v6;
};
struct host { struct ipaddr ip; unsigned ifindex; };
static struct iface interfaces[IF_CAP];
static unsigned nif, sequence, limit = 128;
static int command_fd = -1, event_fd = -1;
static volatile sig_atomic_t stopping;
static bool dry_run, once, cleanup_only;
static unsigned added, removed;

static void interrupted(int sig) { (void)sig; stopping = 1; }
static uint32_t value32(const struct rtattr *a) {
    uint32_t v = 0;
    if (RTA_PAYLOAD(a) >= sizeof(v)) memcpy(&v, RTA_DATA(a), sizeof(v));
    return v;
}
static unsigned ip_size(unsigned family) { return family == AF_INET ? 4 : 16; }
static unsigned ip_bits(unsigned family) { return 8 * ip_size(family); }
static bool ip_equal(const struct ipaddr *a, const struct ipaddr *b) {
    return a->family == b->family && !memcmp(a->bytes, b->bytes, ip_size(a->family));
}
static bool ip_zero(const struct ipaddr *a) {
    static const unsigned char zero[16];
    return !memcmp(a->bytes, zero, ip_size(a->family));
}
static int ip_read(struct ipaddr *ip, const struct rtattr *a) {
    if (RTA_PAYLOAD(a) != ip_size(ip->family)) return -1;
    memcpy(ip->bytes, RTA_DATA(a), ip_size(ip->family));
    return 0;
}
static bool contains(const struct ipaddr *prefix, unsigned bits, const struct ipaddr *ip) {
    if (prefix->family != ip->family || bits > ip_bits(ip->family)) return false;
    unsigned whole = bits / 8, rem = bits % 8;
    return !memcmp(prefix->bytes, ip->bytes, whole) &&
        (!rem || !((prefix->bytes[whole] ^ ip->bytes[whole]) & (0xffU << (8 - rem))));
}
static bool owns(const struct route *r) {
    return r->table == RT_TABLE_MAIN && r->protocol == OWN_PROTOCOL &&
        r->metric == OWN_METRIC && r->type == RTN_UNICAST &&
        (r->scope == (r->dst.family == AF_INET ? RT_SCOPE_LINK : RT_SCOPE_UNIVERSE) ||
         (r->scope == RT_SCOPE_UNIVERSE && !ip_zero(&r->gateway))) &&
        r->prefix == ip_bits(r->dst.family) && r->ifindex && !ip_zero(&r->dst) &&
        ((ip_equal(&r->gateway, &r->dst) && (r->flags & RTNH_F_ONLINK)) ||
         (ip_zero(&r->gateway) && !(r->flags & RTNH_F_ONLINK)));
}
/* Recognize the old form only to withdraw it during reconciliation. */
static bool legacy_via(const struct route *r) {
    return !ip_zero(&r->gateway);
}
static bool configured(unsigned index) {
    for (unsigned i = 0; i < nif; i++)
        if (interfaces[i].index && interfaces[i].index == index) return true;
    return false;
}
static bool interface_up(unsigned index) {
    for (unsigned i = 0; i < nif; i++)
        if (interfaces[i].index == index)
            return (interfaces[i].flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING);
    return false;
}
static int parse(struct snapshot *s, const struct nlmsghdr *n) {
    int len;
    struct rtattr *a;
    if (n->nlmsg_type == RTM_NEWADDR) {
        if (NLMSG_PAYLOAD(n, 0) < sizeof(struct ifaddrmsg)) return -1;
        struct ifaddrmsg *m = NLMSG_DATA(n);
        if (m->ifa_family != AF_INET && m->ifa_family != AF_INET6) return 0;
        if (m->ifa_prefixlen > ip_bits(m->ifa_family)) return -1;
        if (s->naddr == ADDR_CAP) return -1;
        struct address x = {.ip.family = m->ifa_family, .ifindex = m->ifa_index,
            .prefix = m->ifa_prefixlen, .flags = m->ifa_flags};
        bool local = false;
        len = IFA_PAYLOAD(n);
        for (a = IFA_RTA(m); RTA_OK(a, len); a = RTA_NEXT(a, len)) {
            if (a->rta_type == IFA_LOCAL) { if (ip_read(&x.ip, a)) return -1; local = true; }
            else if (a->rta_type == IFA_ADDRESS && !local) { if (ip_read(&x.ip, a)) return -1; }
            else if (a->rta_type == IFA_FLAGS) x.flags = value32(a);
        }
        if (!ip_zero(&x.ip)) s->addresses[s->naddr++] = x;
    } else if (n->nlmsg_type == RTM_NEWNEIGH) {
        if (NLMSG_PAYLOAD(n, 0) < sizeof(struct ndmsg)) return -1;
        struct ndmsg *m = NLMSG_DATA(n);
        if (m->ndm_family != AF_INET && m->ndm_family != AF_INET6) return 0;
        if (s->nneigh == CAP) return -1;
        struct neighbor x = {.ip.family = m->ndm_family,
            .ifindex = (unsigned)m->ndm_ifindex, .state = m->ndm_state};
        len = (int)NLMSG_PAYLOAD(n, sizeof(*m));
        for (a = (void *)((char *)m + NLMSG_ALIGN(sizeof(*m))); RTA_OK(a, len); a = RTA_NEXT(a, len)) {
            if (a->rta_type == NDA_DST) { if (ip_read(&x.ip, a)) return -1; }
            else if (a->rta_type == NDA_LLADDR && RTA_PAYLOAD(a) == 6) {
                const unsigned char *mac = RTA_DATA(a);
                x.lladdr = !(mac[0] & 1) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]);
            }
        }
        if (!ip_zero(&x.ip)) s->neighbors[s->nneigh++] = x;
    } else if (n->nlmsg_type == RTM_NEWROUTE) {
        if (NLMSG_PAYLOAD(n, 0) < sizeof(struct rtmsg)) return -1;
        struct rtmsg *m = NLMSG_DATA(n);
        if (m->rtm_family != AF_INET && m->rtm_family != AF_INET6) return 0;
        if (m->rtm_dst_len > ip_bits(m->rtm_family)) return -1;
        if (s->nroute == CAP) return -1;
        struct route x = {.dst.family = m->rtm_family, .gateway.family = m->rtm_family,
            .prefix = m->rtm_dst_len, .table = m->rtm_table, .protocol = m->rtm_protocol,
            .type = m->rtm_type, .scope = m->rtm_scope, .flags = m->rtm_flags};
        len = RTM_PAYLOAD(n);
        for (a = RTM_RTA(m); RTA_OK(a, len); a = RTA_NEXT(a, len)) {
            switch (a->rta_type) {
                case RTA_DST: if (ip_read(&x.dst, a)) return -1; break;
                case RTA_GATEWAY: if (ip_read(&x.gateway, a)) return -1; break;
                case RTA_OIF: x.ifindex = value32(a); break;
                case RTA_TABLE: x.table = value32(a); break;
                case RTA_PRIORITY: x.metric = value32(a); break;
                case RTA_MULTIPATH: case RTA_NH_ID: case RTA_ENCAP: case RTA_VIA:
                    x.type = RTN_UNSPEC; break;
            }
        }
        if (m->rtm_src_len || m->rtm_tos) x.type = RTN_UNSPEC;
        s->routes[s->nroute++] = x;
    } else if (n->nlmsg_type == RTM_NEWLINK) {
        if (NLMSG_PAYLOAD(n, 0) < sizeof(struct ifinfomsg)) return -1;
        struct ifinfomsg *m = NLMSG_DATA(n);
        for (unsigned i = 0; i < nif; i++)
            if (interfaces[i].index == (unsigned)m->ifi_index) interfaces[i].flags = m->ifi_flags;
    } else if (n->nlmsg_type == RTM_NEWRULE) {
        if (NLMSG_PAYLOAD(n, 0) < sizeof(struct fib_rule_hdr)) return -1;
        struct fib_rule_hdr *m = NLMSG_DATA(n);
        if (m->family != AF_INET && m->family != AF_INET6) return 0;
        uint32_t priority = 0, table = m->table;
        bool custom = m->src_len || m->dst_len || m->tos || m->action != FR_ACT_TO_TBL || m->flags;
        len = (int)NLMSG_PAYLOAD(n, sizeof(*m));
        for (a = (void *)((char *)m + NLMSG_ALIGN(sizeof(*m))); RTA_OK(a, len); a = RTA_NEXT(a, len)) {
            switch (a->rta_type) {
                case FRA_PRIORITY: priority = value32(a); break;
                case FRA_TABLE: table = value32(a); break;
                case FRA_PROTOCOL: case FRA_PAD: break;
                case FRA_SUPPRESS_PREFIXLEN: case FRA_SUPPRESS_IFGROUP:
                    if (value32(a) != UINT32_MAX) custom = true;
                    break;
                default: custom = true; break;
            }
        }
        if (!((priority == 0 && table == RT_TABLE_LOCAL) ||
              (priority == 32766 && table == RT_TABLE_MAIN) ||
              (priority == 32767 && table == RT_TABLE_DEFAULT))) custom = true;
        if (m->family == AF_INET) s->custom_rules_v4 |= custom;
        else s->custom_rules_v6 |= custom;
    }
    return 0;
}
static int transact(struct nlmsghdr *request, struct snapshot *s) {
    char buffer[65536];
    struct sockaddr_nl kernel = {.nl_family = AF_NETLINK};
    request->nlmsg_seq = ++sequence;
    if (sendto(command_fd, request, request->nlmsg_len, 0, (void *)&kernel, sizeof(kernel)) < 0) return -1;
    for (unsigned round = 0; round < 512; round++) {
        struct pollfd p = {.fd = command_fd, .events = POLLIN};
        int ready = poll(&p, 1, 2000);
        if (ready < 0 && errno == EINTR && !stopping) continue;
        if (ready <= 0) { if (!ready) errno = ETIMEDOUT; return -1; }
        ssize_t received = recv(command_fd, buffer, sizeof(buffer), MSG_TRUNC);
        if (received < 0) return -1;
        if (received > (ssize_t)sizeof(buffer)) { errno = EMSGSIZE; return -1; }
        int len = (int)received;
        for (struct nlmsghdr *n = (void *)buffer; NLMSG_OK(n, len); n = NLMSG_NEXT(n, len)) {
            if (n->nlmsg_seq != request->nlmsg_seq) continue;
            if (n->nlmsg_flags & NLM_F_DUMP_INTR) { errno = EINTR; return -1; }
            if (n->nlmsg_type == NLMSG_ERROR) {
                if (NLMSG_PAYLOAD(n, 0) < sizeof(struct nlmsgerr)) { errno = EPROTO; return -1; }
                int error = ((struct nlmsgerr *)NLMSG_DATA(n))->error;
                errno = error < 0 ? -error : error;
                return error ? -1 : 0;
            }
            if (n->nlmsg_type == NLMSG_DONE) {
                if (NLMSG_PAYLOAD(n, 0) >= sizeof(int)) {
                    int error; memcpy(&error, NLMSG_DATA(n), sizeof(error));
                    if (error) { errno = error < 0 ? -error : error; return -1; }
                }
                return 0;
            }
            if (s && parse(s, n)) { errno = EOVERFLOW; return -1; }
        }
    }
    errno = ELOOP; return -1;
}
static int open_command_socket(void) {
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    int buffer_size = 1024 * 1024;
    if (fd < 0) return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &buffer_size, sizeof(buffer_size))) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    return fd;
}
struct dump_step { const char *name; unsigned family; };
static int dump(struct snapshot *s, struct dump_step *step, unsigned type, size_t payload, unsigned family) {
    step->family = family;
    switch (type) {
        case RTM_GETLINK:  step->name = "RTM_GETLINK"; break;
        case RTM_GETADDR:  step->name = "RTM_GETADDR"; break;
        case RTM_GETNEIGH: step->name = "RTM_GETNEIGH"; break;
        case RTM_GETROUTE: step->name = "RTM_GETROUTE"; break;
        case RTM_GETRULE:  step->name = "RTM_GETRULE"; break;
        default: errno = EINVAL; return -1;
    }
    struct { struct nlmsghdr n; unsigned char data[sizeof(struct ifinfomsg)]; } r = {0};
    r.n.nlmsg_len = (unsigned)NLMSG_LENGTH(payload);
    r.n.nlmsg_type = (uint16_t)type; r.n.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    r.data[0] = (unsigned char)family;
    return transact(&r.n, s);
}
static int snapshot_once(struct snapshot *s, struct dump_step *step) {
    memset(s, 0, sizeof(*s));
    for (unsigned i = 0; i < nif; i++) { interfaces[i].index = if_nametoindex(interfaces[i].name); interfaces[i].flags = 0; }
    if (dump(s, step, RTM_GETLINK, sizeof(struct ifinfomsg), AF_UNSPEC)) return -1;
    const unsigned families[] = {AF_INET, AF_INET6};
    for (unsigned i = 0; i < 2; i++) {
        unsigned f = families[i];
        if (dump(s, step, RTM_GETADDR, sizeof(struct ifaddrmsg), f) ||
            dump(s, step, RTM_GETNEIGH, sizeof(struct ndmsg), f) ||
            dump(s, step, RTM_GETROUTE, sizeof(struct rtmsg), f) ||
            dump(s, step, RTM_GETRULE, sizeof(struct fib_rule_hdr), f)) return -1;
    }
    return 0;
}
/* A dump can be interrupted before NLMSG_DONE. Reusing its socket can
 * collide with the kernel's still active dump. Keep the event subscription
 * intact and start the entire read again, never a route write. */
static int snapshot(struct snapshot *s, bool cleanup) {
    static const int backoff_ms[] = { 20, 40, 80 };
    for (unsigned attempt = 0; ; attempt++) {
        struct dump_step step = { "socket", AF_UNSPEC };
        if (stopping && !cleanup) return -1;
        if (command_fd < 0) command_fd = open_command_socket();
        if (command_fd >= 0 && !snapshot_once(s, &step)) {
            if (attempt) printf("snapshot recovered retries=%u\n", attempt);
            return 0;
        }
        int err = errno;
        if (command_fd >= 0) close(command_fd);
        command_fd = -1;
        if (stopping && !cleanup) return -1;
        bool transient = err == EINTR || err == EBUSY || err == ENOBUFS || err == EAGAIN;
        bool retry = transient && attempt < sizeof(backoff_ms) / sizeof(backoff_ms[0]);
        fprintf(stderr, "snapshot %s request=%s family=%u attempt=%u errno=%d (%s)\n",
                retry ? "retry" : "incomplete; no changes", step.name, step.family,
                attempt + 1, err, strerror(err));
        if (!retry) return -1;
        poll(NULL, 0, backoff_ms[attempt]);
    }
}
static bool usable(const struct snapshot *s, const struct neighbor *n) {
    bool v4 = n->ip.family == AF_INET;
    uint32_t host = 0;
    if (v4) { memcpy(&host, n->ip.bytes, 4); host = ntohl(host); }
    if (v4 ? s->custom_rules_v4 : s->custom_rules_v6) return false;
    if (!interface_up(n->ifindex) || !n->lladdr ||
        !(n->state & (NUD_REACHABLE | NUD_STALE | NUD_DELAY | NUD_PROBE | NUD_PERMANENT)) ||
        (n->state & (NUD_FAILED | NUD_INCOMPLETE))) return false;
    if (v4 && ((host >> 24) == 0 || (host >> 24) == 127 || host >= 0xe0000000U)) return false;
    /* Destination-only offload cannot distinguish IPv6 link-local zones.
     * Only global unicast and ULA destinations are candidates. */
    if (!v4 && (n->ip.bytes[0] & 0xe0) != 0x20 && (n->ip.bytes[0] & 0xfe) != 0xfc) return false;
    bool subnet = false;
    for (unsigned i = 0; i < s->naddr; i++) {
        const struct address *a = &s->addresses[i];
        if (ip_equal(&a->ip, &n->ip)) return false;
        if (a->ifindex != n->ifindex || !contains(&a->ip, a->prefix, &n->ip) ||
            (a->flags & (IFA_F_TENTATIVE | IFA_F_DADFAILED))) continue;
        if (v4 && a->prefix < 31) {
            uint32_t mask = a->prefix ? UINT32_MAX << (32 - a->prefix) : 0;
            if ((host & ~mask) == 0 || (host & ~mask) == ~mask) return false;
        }
        if (!v4 && a->prefix < 127) {
            /* Preserve subnet-router anycast handling; /127 is point-to-point. */
            bool host_part = false;
            for (unsigned bit = a->prefix; bit < 128; bit++)
                host_part |= !!(n->ip.bytes[bit / 8] & (1U << (7 - bit % 8)));
            if (!host_part) return false;
        }
        subnet = true;
    }
    if (!subnet) return false;
    /* Do not override an administrator's more-specific route or policy. */
    const struct route *best = NULL;
    for (unsigned i = 0; i < s->nroute; i++) {
        const struct route *r = &s->routes[i];
        if (r->table != RT_TABLE_MAIN || owns(r) || !contains(&r->dst, r->prefix, &n->ip)) continue;
        if (!best || r->prefix > best->prefix || (r->prefix == best->prefix && r->metric <= best->metric)) best = r;
    }
    if (!best || best->prefix == ip_bits(n->ip.family) || best->type != RTN_UNICAST ||
        !ip_zero(&best->gateway) || best->ifindex != n->ifindex ||
        best->scope != (v4 ? RT_SCOPE_LINK : RT_SCOPE_UNIVERSE) ||
        (!v4 && best->protocol == RTPROT_RA)) return false;
    for (unsigned i = 0; i < s->nneigh; i++)
        if (ip_equal(&s->neighbors[i].ip, &n->ip) && s->neighbors[i].ifindex != n->ifindex &&
            configured(s->neighbors[i].ifindex)) return false;
    return true;
}
static void attribute(struct nlmsghdr *n, unsigned type, const void *value, unsigned size) {
    struct rtattr *a = (void *)((char *)n + NLMSG_ALIGN(n->nlmsg_len));
    a->rta_type = (uint16_t)type; a->rta_len = RTA_LENGTH(size);
    memcpy(RTA_DATA(a), value, size); n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + RTA_ALIGN(a->rta_len);
}
static int change(const struct host *h, const struct route *remove) {
    bool add = !remove;
    struct { struct nlmsghdr n; struct rtmsg r; char attrs[64]; } q = {0};
    char ip[INET6_ADDRSTRLEN]; inet_ntop((int)h->ip.family, h->ip.bytes, ip, sizeof(ip));
    unsigned bits = ip_bits(h->ip.family);
    if (dry_run) { printf("would_%s %s/%u ifindex=%u\n", add ? "add" : "delete", ip, bits, h->ifindex); return 0; }
    q.n.nlmsg_len = NLMSG_LENGTH(sizeof(q.r)); q.n.nlmsg_type = add ? RTM_NEWROUTE : RTM_DELROUTE;
    q.n.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | (add ? NLM_F_CREATE | NLM_F_EXCL : 0);
    q.r.rtm_family = (unsigned char)h->ip.family; q.r.rtm_dst_len = (unsigned char)bits; q.r.rtm_table = RT_TABLE_MAIN;
    q.r.rtm_protocol = OWN_PROTOCOL; q.r.rtm_scope = remove ? remove->scope : (h->ip.family == AF_INET ? RT_SCOPE_LINK : RT_SCOPE_UNIVERSE);
    q.r.rtm_type = RTN_UNICAST;
    attribute(&q.n, RTA_DST, h->ip.bytes, ip_size(h->ip.family));
    if (remove && legacy_via(remove)) {
        q.r.rtm_flags = RTNH_F_ONLINK;
        attribute(&q.n, RTA_GATEWAY, h->ip.bytes, ip_size(h->ip.family));
    }
    const uint32_t metric = OWN_METRIC;
    attribute(&q.n, RTA_OIF, &h->ifindex, sizeof(h->ifindex));
    attribute(&q.n, RTA_PRIORITY, &metric, sizeof(metric));
    if (transact(&q.n, NULL)) {
        if ((!add && errno == ESRCH) || (add && errno == EEXIST)) return 0;
        fprintf(stderr, "%s %s/%u: %s\n", add ? "add" : "delete", ip, bits, strerror(errno)); return -1;
    }
    if (add) added++; else removed++;
    printf("%s %s/%u ifindex=%u\n", add ? "added" : "deleted", ip, bits, h->ifindex);
    return 0;
}
static int host_cmp(const void *a, const void *b) {
    const struct host *x = a, *y = b;
    if (x->ip.family != y->ip.family) return x->ip.family > y->ip.family ? 1 : -1;
    int cmp = memcmp(x->ip.bytes, y->ip.bytes, ip_size(x->ip.family));
    return cmp ? cmp : (x->ifindex > y->ifindex) - (x->ifindex < y->ifindex);
}
static bool wanted(const struct host *hosts, unsigned count, const struct route *r) {
    for (unsigned i = 0; i < count; i++)
        if (ip_equal(&hosts[i].ip, &r->dst) && hosts[i].ifindex == r->ifindex) return true;
    return false;
}
static void reconcile(const struct snapshot *s, bool cleanup) {
    struct host desired[CAP]; unsigned count = 0;
    if (!cleanup) for (unsigned i = 0; i < s->nneigh; i++)
        if (usable(s, &s->neighbors[i])) desired[count++] = (struct host){s->neighbors[i].ip, s->neighbors[i].ifindex};
    qsort(desired, count, sizeof(*desired), host_cmp);
    if (count > limit) count = limit;
    /* Withdraw stale entries before installing any new ones. */
    for (unsigned i = 0; i < s->nroute; i++) {
        const struct route *r = &s->routes[i];
        if (owns(r) && (legacy_via(r) || !wanted(desired, count, r)))
            change(&(struct host){r->dst, r->ifindex}, r);
    }
    for (unsigned i = 0; i < count; i++) {
        bool found = false;
        for (unsigned j = 0; j < s->nroute; j++) {
            const struct route *r = &s->routes[j];
            if (owns(r) && !legacy_via(r) && ip_equal(&r->dst, &desired[i].ip) &&
                r->ifindex == desired[i].ifindex) {
                found = true;
                break;
            }
        }
        if (!found) change(&desired[i], NULL);
    }
}
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dry-run")) dry_run = true;
        else if (!strcmp(argv[i], "--once")) once = true;
        else if (!strcmp(argv[i], "--cleanup")) cleanup_only = once = true;
        else if (!strcmp(argv[i], "--limit") && i + 1 < argc) {
            char *end; unsigned long n = strtoul(argv[++i], &end, 10);
            if (*end || n < 1 || n > 256) return 2;
            limit = (unsigned)n;
        } else {
            if (argv[i][0] == '-' || strlen(argv[i]) >= IFNAMSIZ || nif == IF_CAP) return 2;
            snprintf(interfaces[nif++].name, IFNAMSIZ, "%s", argv[i]);
        }
    }
    if (!nif) { fprintf(stderr, "usage: onlinkd [--dry-run] [--once|--cleanup] [--limit 1..256] VLAN_DEVICE...\n"); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);
    int lock = open("/tmp/gs750e-onlinkd.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) { perror("single-instance lock"); return 1; }
    struct snapshot *s = calloc(1, sizeof(*s));
    if (!s) return 1;
    command_fd = open_command_socket();
    event_fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    struct sockaddr_nl events = {.nl_family = AF_NETLINK, .nl_groups = RTMGRP_LINK | RTMGRP_NEIGH |
        RTMGRP_IPV4_IFADDR | RTMGRP_IPV4_ROUTE | RTMGRP_IPV4_RULE |
        RTMGRP_IPV6_IFADDR | RTMGRP_IPV6_ROUTE};
    if (command_fd < 0 || event_fd < 0 ||
        bind(event_fd, (void *)&events, sizeof(events))) { perror("netlink initialization"); return 1; }
    int ipv6_rules = RTNLGRP_IPV6_RULE;
    if (setsockopt(event_fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &ipv6_rules, sizeof(ipv6_rules))) {
        perror("IPv6 rule subscription"); return 1;
    }
    signal(SIGTERM, interrupted); signal(SIGINT, interrupted);
    int result = 0;
    do {
        int rc = snapshot(s, cleanup_only);
        if (stopping && !once) break;
        if (rc) result = 1;
        else reconcile(s, cleanup_only);
        if (once || stopping) break;
        struct pollfd p = {.fd = event_fd, .events = POLLIN};
        poll(&p, 1, 5000);
        char events_buffer[8192];
        while (recv(event_fd, events_buffer, sizeof(events_buffer), 0) > 0) {}
        /* Debounce bursts (including our own FIB notifications). */
        if (!stopping) poll(NULL, 0, 100);
    } while (!stopping);
    if (!once) {
        if (snapshot(s, true)) result = 1;
        else reconcile(s, true);
    }
    printf("exit added=%u deleted=%u\n", added, removed);
    free(s);
    if (command_fd >= 0) close(command_fd);
    close(event_fd); close(lock); return result;
}
