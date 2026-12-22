#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Execute as builder on a fresh Linux filesystem. No user-specific overlays.
set -euo pipefail
umask 022
export HOME=/home/builder LANG=C LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=1795744758
export PATH=/usr/local/bin:/usr/bin:/bin
export KBUILD_BUILD_USER=builder KBUILD_BUILD_HOST=build
unset SSH_AUTH_SOCK GIT_DIR GIT_WORK_TREE CDPATH
test "$(id -un)" = builder
cd /build/input
sha256sum -c input.sha256
sha256sum -c upstream.sha256
src=/build/input
cd /build
mkdir openwrt packages luci
tar xzf "$src"/openwrt-source-*.tgz -C openwrt --strip-components=1
tar xzf "$src"/packages-feed-*.tgz -C packages --strip-components=1
tar xzf "$src"/luci-*.tar.gz -C luci --strip-components=1
cd openwrt
tar --zstd -xf "$src/dl.tar.zst"
cp "$src"/*~*.tar.zst dl/
printf 'r38580-87b6393560\n' > version
echo "$SOURCE_DATE_EPOCH" > version.date
printf 'src-cpy packages /build/packages\nsrc-cpy luci /build/luci\n' > feeds.conf
patch -p1 --batch --fuzz=0 < "$src/rtl838x-lag.patch"
patch -p1 --batch --fuzz=0 < "$src/rtl838x-next-hop.patch"
python3 -B "$src/guard.py" target/linux/realtek/files-6.18/drivers/net/dsa/rtl83xx
cat "$src/device.mk" >>target/linux/realtek/image/rtl838x.mk
install -m644 "$src/rtl8382_netgear_gs316ep.dts" target/linux/realtek/dts/
cfg=target/linux/realtek/rtl838x/config-6.18
grep -qx '# CONFIG_MTD_SPLIT_SQUASHFS_ROOT is not set' "$cfg" || echo '# CONFIG_MTD_SPLIT_SQUASHFS_ROOT is not set' >>"$cfg"
sed -i 's/^START=50$/START=18/' package/network/services/ustp/files/ustpd.init
./scripts/feeds update -a >/build/logs/feeds.log 2>&1
./scripts/feeds install -p luci luci-light luci-app-firewall luci-mod-admin-full luci-proto-ipv6 rpcd-mod-rrdns >>/build/logs/feeds.log 2>&1
cp "$src/seed" .config
make defconfig >/build/logs/config.log 2>&1
for opt in TARGET_realtek_rtl838x_DEVICE_netgear_gs316ep TARGET_ROOTFS_SQUASHFS PACKAGE_luci-base PACKAGE_ustp PACKAGE_uhttpd PACKAGE_kmod-bonding; do
    grep -qx "CONFIG_$opt=y" .config || { echo "missing $opt"; exit 1; }
done
./scripts/diffconfig.sh >/build/logs/diffconfig
date -u
echo 'Building toolchain, kernel, packages and staging root'
make -j3 > /build/logs/world.log 2>&1 || { tail -30 /build/logs/world.log; exit 1; }
test -s bin/targets/realtek/rtl838x/openwrt-realtek-rtl838x-netgear_gs316ep-squashfs-ep1.bin
date -u
echo 'base build complete'
