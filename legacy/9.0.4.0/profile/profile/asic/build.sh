#!/bin/bash
# Build the EP1 offload module against the exact completed kernel tree.
set -euo pipefail
src=$(cd "$(dirname "$0")"; pwd)
K=$PWD/build_dir/target-mips_24kc_musl/linux-realtek_rtl838x/linux-6.18.64
test -s "$K/Module.symvers"
dsa=$K/drivers/net/dsa/rtl83xx
tc=( "$PWD"/staging_dir/toolchain-mips_24kc_gcc-*_musl/bin )
export STAGING_DIR="$PWD/staging_dir/target-mips_24kc_musl"
export PATH="${tc[0]}:$PWD/staging_dir/host/bin:$PATH"
cross=mips-openwrt-linux-musl-
dest=$src/../built
mkdir -p "$dest"
work=$(mktemp -d "$PWD/../route.XXXXXX")
cd "$work"
cp "$src"/{ep1_hw.h,ep1route.c,zone.h} .
printf 'obj-m += ep1route.o\nccflags-y += -I%s\n' "$dsa" >Makefile
make -s -C "$K" ARCH=mips CROSS_COMPILE="$cross" M="$PWD" KCFLAGS="-ffile-prefix-map=$PWD=." modules
"${cross}strip" --strip-debug ep1route.ko
"${cross}nm" -u ep1route.ko | awk '{print $NF}' | sort >need
awk '{print $2}' "$K/Module.symvers" | sort -u >available
test -z "$(comm -23 need available)"
for name in nf_register_net_hook otto_table_read_bytes otto_table_write_bytes register_fib_notifier register_netevent_notifier; do grep -qx "$name" need; done
if grep -E 'mtd_|iowrite|__raw_write' need; then exit 1; fi
"${cross}readelf" -p .modinfo ep1route.ko
install -m 644 ep1route.ko "$dest/"
sha256sum ep1route.ko
