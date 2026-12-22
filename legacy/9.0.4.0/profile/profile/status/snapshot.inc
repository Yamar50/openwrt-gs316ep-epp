/* SPDX-License-Identifier: GPL-2.0-only
 * Called only by the ustp worker, after updating every bridge. No state
 * machine pointers escape this thread. Publish a complete tmpfs snapshot. */
#include <time.h>
#include <stdio.h>
#include <stdlib.h>

static void ep1_id(FILE *fp, const bridge_identifier_t *id)
{
    const unsigned char *v = (const unsigned char *)id;
    for (unsigned int i = 0; i < 8; i++)
        fprintf(fp, "%02x", v[i]);
}

static void ep1_snapshot(void)
{
    char path[] = "/var/run/ep1-rstp.XXXXXX";
    const char *dest = "/var/run/ep1-rstp";
    struct timespec stamp;
    bridge_t *br;
    port_t *p;
    if (clock_gettime(CLOCK_BOOTTIME, &stamp))
        return;
    int fd = mkstemp(path);
    if (fd < 0)
        return;
    FILE *out = fdopen(fd, "w");
    if (!out) {
        close(fd);
        unlink(path);
        return;
    }
    fprintf(out, "uptime %lu\n", (unsigned long)stamp.tv_sec);
    list_for_each_entry(br, &bridges, list) {
        tree_t *tree = GET_CIST_TREE(br);
        fprintf(out, "bridge %s %u %u ", br->sysdeps.name,
                (unsigned)br->ForceProtocolVersion, (unsigned)br->bridgeEnabled);
        ep1_id(out, &tree->BridgeIdentifier);
        fputc(' ',out);
        ep1_id(out, &tree->rootPriority.RootID);
        fprintf(out," %u\n",tree->topology_change_count);
        list_for_each_entry(p, &br->ports, br_list) {
            per_tree_port_t *pt = GET_CIST_PTP_FROM_PORT(p);
            fprintf(out, "port %s %s %u %d %u %u %u %u %u\n",
                    br->sysdeps.name, p->sysdeps.name, (unsigned)pt->role, pt->state,
                    (unsigned)p->sendRSTP, (unsigned)p->operEdge,
                    (unsigned)p->operPointToPointMAC, p->num_rx_bpdu, p->num_tx_bpdu);
        }
    }
    int err = ferror(out);
    if (fclose(out) || err || rename(path,dest))
        unlink(path);
}
