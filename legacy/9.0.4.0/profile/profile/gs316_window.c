// SPDX-License-Identifier: GPL-2.0-only
// GS316-DHCP. No erase or write operations. Only the RAM upgrader loads this.
#include <linux/module.h>
#include <linux/mtd/mtd.h>
#include <linux/of.h>

static struct mtd_info *parts[2];

static int valid_part(struct mtd_info *p, int i)
{
    struct mtd_info *flash = mtd_get_master(p);
    u8 header[64];
    size_t n;
    int err;
    if (p->index != 5 + i || !mtd_is_partition(p) || mtd_has_partitions(p) ||
        flash->size != 0x2000000 || !(flash->flags & MTD_WRITEABLE) ||
        p->type != MTD_NORFLASH || mtd_get_master_ofs(p, 0) != (i ? 0x700000 : 0x300000) ||
        p->size != (i ? 0x700000 : 0x400000) || p->erasesize != 0x10000 ||
        p->writesize != 1 || READ_ONCE(p->flags) != MTD_BIT_WRITEABLE)
        return -EINVAL;
    err = mtd_read(p, 0, sizeof(header), &n, header);
    if (err || n != sizeof(header))
        return -EIO;
    if (i)
        return memcmp(header, "hsqs", 4) ? -ESTALE : 0;
    return memcmp(header, "\x27\x05\x19\x56", 4) ||
        memcmp(header + 32, "GS316EP\0\0\0\0\0\0\0\0", 16) ||
        memcmp(header + 56, GS_RELEASE, 8) ? -ESTALE : 0;
}

static int __init begin(void)
{
    int err;
    if (!of_machine_is_compatible("netgear,gs316ep"))
        return -ENODEV;
    parts[0] = get_mtd_device_nm("kernel");
    if (IS_ERR(parts[0]))
        return PTR_ERR(parts[0]);
    parts[1] = get_mtd_device_nm("rootfs");
    if (IS_ERR(parts[1])) {
        put_mtd_device(parts[0]);
        return PTR_ERR(parts[1]);
    }
    err = valid_part(parts[0], 0);
    if (!err)
        err = valid_part(parts[1], 1);
    if (!err && mtd_get_master(parts[0]) != mtd_get_master(parts[1]))
        err = -EINVAL;
    if (err) {
        put_mtd_device(parts[1]);
        put_mtd_device(parts[0]);
        return err;
    }
    for (int i = 0; i < 2; i++)
        WRITE_ONCE(parts[i]->flags, MTD_BIT_WRITEABLE | MTD_WRITEABLE);
    return 0;
}

static void __exit end(void)
{
    for (int i = 1; i >= 0; i--) {
        WRITE_ONCE(parts[i]->flags, MTD_BIT_WRITEABLE);
        put_mtd_device(parts[i]);
    }
}
module_init(begin);
module_exit(end);
MODULE_INFO(description, "GS316EP/EPP RAM update window " GS_RELEASE);
MODULE_LICENSE("GPL");
