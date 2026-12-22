#!/bin/sh
# Compile the pinned LuCI components.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
TREE=${1:?Usage: build.sh OPENWRT_TREE OUTPUT_DIRECTORY}
OUT=${2:?Output directory is required}
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
TREE=$(CDPATH= cd -- "$TREE" && pwd)
WORK=$OUT/work
mkdir -p "$WORK"
[ -f "$TREE/.config" ] && [ -f "$TREE/feeds.conf" ]
if grep -qE '^src-[^ ]+ luci ' "$TREE/feeds.conf"; then
    echo 'Use the archived base build tree without an existing luci feed.' >&2
    exit 1
fi
cp "$TREE/.config" "$WORK/config-before"
cp "$TREE/feeds.conf" "$WORK/feeds-before"
restore() {
    cp "$WORK/config-before" "$TREE/.config"
    cp "$WORK/feeds-before" "$TREE/feeds.conf"
}
trap restore EXIT
trap 'exit 130' INT TERM
ARCHIVE=$HERE/sources/luci-edae9ed926d82eeda5f9c1d4e2ef757aa8d13b08.tar.gz
printf '%s  %s\n' 05857f206ce1a3723970068e27dbda789495de7fff6d9fb4be8382ff68bed8d3 "$ARCHIVE" | sha256sum -c -
mkdir -p "$WORK/luci"
tar -xzf "$ARCHIVE" --strip-components=1 -C "$WORK/luci"
(cd "$HERE/sources/dependencies" && sha256sum -c SHA256SUMS)
cp "$HERE"/sources/dependencies/*.tar.zst "$TREE/dl/"
printf 'src-link luci %s\n' "$WORK/luci" >> "$TREE/feeds.conf"
cd "$TREE"
./scripts/feeds update luci
./scripts/feeds install -p luci luci-light
for package in luci-base luci-mod-admin-full luci-theme-bootstrap luci-proto-ipv6 luci-app-firewall rpcd-mod-rrdns uhttpd uhttpd-mod-ubus uhttpd-mod-ucode; do
    printf 'CONFIG_PACKAGE_%s=m\n' "$package" >> .config
done
printf 'CONFIG_LUCI_LANG_ja=y\n' >> .config
make defconfig
cp .config "$OUT/build.config"
make -j6 package/feeds/luci/luci-mod-admin-full/compile \
    package/feeds/luci/luci-theme-bootstrap/compile \
    package/feeds/luci/luci-proto-ipv6/compile \
    package/feeds/luci/luci-app-firewall/compile \
    package/feeds/luci/rpcd-mod-rrdns/compile \
    package/network/services/uhttpd/compile
