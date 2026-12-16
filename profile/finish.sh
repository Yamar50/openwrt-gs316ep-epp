#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The base image is a local build intermediate. Only the checked .image is a candidate.
set -euo pipefail
umask 022
export LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=1795744758
export PATH=/usr/local/bin:/usr/bin:/bin
test "$(id -un)" = builder
src=$(cd "$(dirname "$0")" && pwd)
cd "$src"
sha256sum -c profile.sha256 >/dev/null
tree=/build/openwrt
base="$tree/bin/targets/realtek/rtl838x/openwrt-realtek-rtl838x-netgear_gs316ep-squashfs-ep1.bin"
test -s "$base"
test "$(cat "$tree/version")" = r38580-87b6393560
dst=$(mktemp -d /build/release.XXXXXXXX)
printf 'Staging %s\n' "$dst"
cd "$dst"
mkdir asic
cp "$src"/profile/asic/* asic/
(cd "$tree"; bash "$dst/asic/build.sh")
tc="$tree/staging_dir"
export STAGING_DIR="$tc/target-mips_24kc_musl"
cc=( "$tc"/toolchain-mips_24kc_gcc-*_musl/bin/mips-openwrt-linux-musl-gcc )
test "${#cc[@]}" -eq 1
flags=(-ffile-prefix-map=/build=. -fdebug-prefix-map=/build=. -Wall -Wextra -Werror -Os -s)
p="$src/profile"
(cd "$tree"; bash "$p/build-window.sh" "$dst/built")
"$cc" "${flags[@]}" -std=gnu11 -o gs316-image "$p/image.c"
"$cc" "${flags[@]}" -std=gnu11 -I"$STAGING_DIR/usr/include" -L"$STAGING_DIR/usr/lib" -o inherit "$p/inherit.c" -lz
for tool in ports pse; do
    "$cc" "${flags[@]}" -std=gnu11 -o "$tool" "$p/poe/$tool.c"
done
"$cc" "${flags[@]}" -std=gnu11 -o watch "$p/watch.c"
"$cc" "${flags[@]}" -std=gnu11 -o first "$p/first.c"
"$cc" "${flags[@]}" -std=gnu11 -DROOT='"."' -o test-cgi "$p/first.c"
mkdir ustp
tar xf "$tree"/dl/ustp-*.tar.zst --strip-components=1 -C ustp
for step in status ports fast; do python3 -B "$p/$step/patch.py" ustp; done
(
    cd ustp
    prefix="$STAGING_DIR/usr"
    # Use the same warning set as the separately tested ustp build.
    "$cc" -ffile-prefix-map=/build=. -fdebug-prefix-map=/build=. -Wall -Werror -Os -s -mips16 -minterlink-mips16 -flto=auto -std=gnu99 \
       -Wmissing-declarations -Wno-error=missing-declarations -I. -I"$prefix/include" \
       -ffunction-sections -fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
       -fPIE -pie -Wl,-z,relro,-z,now,--gc-sections -L"$prefix/lib" \
       -o ../ustpd *.c -lubox -lubus -luci -lpthread
)
# Preserve the console as SquashFS metadata without creating a device on the host.
extract_root() {
    unsquashfs -lln -o 4194304 "$1" >"$2.list"
    grep -Eq '^crw------- +0/0 +5, *1 .*dev/console$' "$2.list"
    unsquashfs -no-progress -o 4194304 -d "$2" -excludes "$1" dev/console >"$2.log"
    test ! -e "$2/dev/console"
}
extract_root "$base" dhcp
python3 -B "$p/assemble.py" dhcp
(cd dhcp; sha256sum -c usr/lib/gs316ep/role/guard.sha256 >../guard.new)
python3 -B "$p/test-first.py"
for f in usr/share/rpcd/ucode/gs316ep-maintain; do
    qemu-mips-static -L "$PWD/dhcp" dhcp/usr/bin/ucode -L "$PWD/dhcp/usr/lib/ucode/*.so" -c -o /dev/null "dhcp/$f"
done
for tool in ports pse; do qemu-mips-static -L "$PWD/dhcp" "$tool" selftest; done
for file in lib/upgrade/platform.sh usr/libexec/gs316-maintain usr/sbin/gs316ep-route etc/init.d/{dropbear,firstnet,ep1ui,ep1route,ep1budget} usr/libexec/{gs316-firstnet,gs316-keys,gs316ep-mgmt} etc/hotplug.d/iface/93-ep1-mgmt; do
    sh -n "dhcp/$file"
done
"$tc/host/bin/mksquashfs4" dhcp fs.sqfs -nopad -noappend -root-owned -p "/dev/console c 600 0 0 5 1" \
    -comp xz -Xpreset 9 -Xe -Xlc 0 -Xlp 2 -Xpb 2 -b 256k -no-xattrs \
    -block-readers 2 -small-readers 2 -processors 3 -no-progress >pack.log
python3 -B "$p/factory.py" "$base" fs.sqfs >SHA256SUMS
img=GS316-DHCP-9.0.4.0.image
python3 -IB "$p/checkflashimage" -B GS316EP -O 32 --profile openwrt --expect-version 9.0.4.0 "$img"
extract_root "$img" checked
(cd checked; sha256sum -c usr/lib/gs316ep/role/guard.sha256 >../guard.checked)
cmp guard.new guard.checked
cmp checked/usr/lib/gs316ep/ep1route.ko checked/usr/lib/gs316ep/role/ep1route.ko
grep -aFq 'version=9.7' checked/usr/lib/gs316ep/role/ep1route.ko
for f in etc/init.d/ep1route usr/sbin/gs316ep-route usr/share/rpcd/ucode/gs316ep-l3 www/luci-static/resources/view/network/gs316ep-l3.js; do
    cmp "checked/$f" "$p/root/$f"
done
cmp checked/usr/share/doc/gs316/THIRD-PARTY-NOTICES.txt "$p/THIRD-PARTY-NOTICES.txt"
python3 -B "$src/privacy.py" checked --image "$img" >privacy.json || { cat privacy.json; exit 1; }
cp "$p/THIRD-PARTY-NOTICES.txt" .
sha256sum THIRD-PARTY-NOTICES.txt >>SHA256SUMS
sha256sum -c SHA256SUMS
# Keep the report and tested image together. No upload or device access.
tar cf review.tar -C checked .
printf '%s\n' "$dst" >/build/logs/candidate.path
cat SHA256SUMS
