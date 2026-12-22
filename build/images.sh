#!/bin/bash
set -euo pipefail
umask 022
src=$1; gs=$2; ep=$3; out=$4
for target in ep gs; do
  cd "$ep";soc=rtl838x
  if [ "$target" = gs ];then cd "$gs";soc=rtl839x;fi
  cmp version "$src/$target/version"
  cmp version.date "$src/$target/version.date"
  sha256sum --quiet -c "$out/$target-files.sha256"
  for stage in package/install target/install package/index json_overview_image_info checksum; do
    nj=6
    case "$stage" in package/install|package/index|json_overview_image_info|checksum) nj=1;; esac
    echo "$target $stage $(date -u)"
    make -j"$nj" "$stage" >>"$out/$target.log" 2>&1 || { tail -15 "$out/$target.log"; exit 1; }
  done
  k=build_dir/target-mips_24kc_musl/linux-realtek_$soc/linux-6.18.68
  for mod in otto_l3 otto_fdb; do
    d=drivers/net/dsa/rtl_otto
    cmp "$k/$d/$mod.c" "target/linux/realtek/files-6.18/$d/$mod.c"
    test "$k/$d/$mod.o" -nt "$k/$d/$mod.c"
  done
  cd "bin/targets/realtek/$soc"
  ls -lh *netgear_gs* || exit 1
done
