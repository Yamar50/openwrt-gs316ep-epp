#!/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
src=$(cd "$(dirname "$0")"; pwd)
k="$PWD/build_dir/target-mips_24kc_musl/linux-realtek_rtl838x/linux-6.18.64"
tc=( "$PWD"/staging_dir/toolchain-mips_24kc_gcc-*_musl/bin )
export STAGING_DIR="$PWD/staging_dir/target-mips_24kc_musl"
export PATH="${tc[0]}:$PWD/staging_dir/host/bin:$PATH"
cross=mips-openwrt-linux-musl-
v=$(cat "$src/root/usr/lib/gs316ep/release")
[[ $v =~ ^9\.0\.[0-9]\.[0-9]$ ]]
dest=$1
cd "$(mktemp -d "$PWD/../window.XXXXXX")"
printf '#define GS_RELEASE "%s"\n' "$v" >gs316_window.c
cat "$src/gs316_window.c" >>gs316_window.c
echo 'obj-m += gs316_window.o' >Makefile
make -s -C "$k" ARCH=mips CROSS_COMPILE="$cross" M="$PWD" KCFLAGS="-ffile-prefix-map=$PWD=." modules
"${cross}strip" --strip-debug gs316_window.ko
"${cross}nm" -u gs316_window.ko | awk '{print $NF}' | sort >need
awk '{print $2}' "$k/Module.symvers" | sort -u >available
test -z "$(comm -23 need available)"
grep -qx mtd_read need
if grep -E 'mtd_(write|erase|unlock)|iowrite' need; then exit 1; fi
install -m 644 gs316_window.ko "$dest/"
