#!/bin/bash
# Run after building both targets and staging LuCI. Inputs are absolute paths.
set -euo pipefail
umask 022
src=$1
gs=$2
ep=$3
out=$4
mkdir -p "$out"
export PYTHONDONTWRITEBYTECODE=1
bash "$src/apps.sh" "$src" "$ep"
python3 "$src/assemble.py" "$gs" "$out"
for target in gs ep; do
  build="$gs"
  if [ "$target" = ep ]; then build="$ep"; fi
  cd "$build"
  test ! -e files
  mkdir files
  cp -a "$src/out/." files
  if [ "$target" = gs ]; then
    cp -a "$src/gs-bin/." files
  else
    tool=$(find "$gs"/build_dir/target-mips_24kc_musl -path '*/.pkgdir/ethtool-full/usr/sbin/ethtool' -print -quit)
    test -n "$tool"
    install -Dm755 "$tool" files/usr/libexec/switch-ethtool
    cp -a "$out"/payload/{usr,www} files
    for file in usr/lib/rpcd/ucode.so usr/lib/ucode/log.so usr/sbin/uhttpd usr/lib/uhttpd_ubus.so usr/lib/uhttpd_ucode.so;do
      if [ -e files/"$file" ]; then rm files/"$file"; fi
    done
    find files/usr/share files/www -type f -name '*gs750e*' -exec sed -i 's/GS750E/GS316EP\/EPP/g' {} +
    find files/usr/lib files/usr/libexec files/usr/sbin -type f | while read -r f; do
      if readelf -h "$f" >/dev/null 2>&1;then staging_dir/toolchain-*/bin/mips-openwrt-linux-musl-strip "$f";fi
    done
  fi
  cp -a "$src/$target/overlay/." files
  if [ "$target" = gs ]; then
    sha256sum "$out"/GS750E-L3-1.1.0-luci.tar.gz | cut -d' ' -f1 >files/etc/gs750e-luci.sha256
  fi
  find files -type d -exec chmod 755 {} +
  find files -type f -exec chmod a+r {} +
  find files/etc/init.d -type f -exec chmod 755 {} +
  test -x files/sbin/bridge-stp && test -x files/sbin/ustpd
  find files -type f -print0 | sort -z | xargs -0 sha256sum > "$out/$target-files.sha256"
done
