#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
umask 022
export LC_ALL=C TZ=UTC
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"
test "$(id -u)" != 0 || { echo 'Run as an unprivileged user.' >&2; exit 1; }
jobs=${JOBS:-6}
out=$here/build
mkdir "$out"
( cd sources && sha256sum -c SHA256SUMS )
tar --zstd -xf sources/inputs.tar.zst -C "$out"
for target in ep gs; do
 (
  mkdir "$out/$target"
  cd "$out/$target"
  tar --zstd -xf "$here/sources/openwrt.tar.zst"
  git apply --check "$here/$target/openwrt.patch"
  git apply "$here/$target/openwrt.patch"
  cp "$here/$target"/version{,.date} .
  cp "$here/$target/seed" .config
  ln -s ../dl dl
  : >feeds.conf
  if [ "$target" = gs ]; then
    echo "src-link packages $out/packages" >feeds.conf
    ./scripts/feeds update packages
    ./scripts/feeds install -p packages -a
  fi
  make defconfig
  for step in tools/install toolchain/install target/compile package/cleanup package/compile; do
    make -j"$jobs" "$step"
  done
 )
done
bash "$here/luci.sh" "$out/gs" "$out/web"
mkdir "$out/work-source"
cp -a "$here"/{app,app_payload.py,assemble.py,apps.sh,port9,ports,fix,rstp-ui,ep,gs} "$out/work-source/"
bash "$here/install.sh" "$out/work-source" "$out/gs" "$out/ep" "$out/web"
bash "$here/images.sh" "$out/work-source" "$out/gs" "$out/ep" "$out/web"
