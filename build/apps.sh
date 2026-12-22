set -eu
cd "$1"
export X=$PWD
d="$2";export STAGING_DIR="$d/staging_dir"
cc=$(echo "$STAGING_DIR"/toolchain-*/bin/mips-openwrt-linux-musl-gcc)
prefix="$STAGING_DIR/target-mips_24kc_musl/usr"
mkdir -p ustp out/{sbin,usr/sbin} gs-bin/usr/sbin
tar xf port9/rstp/ustp-*.tar.zst --strip-components=1 -C ustp
python3 port9/rstp/patch.py ustp
python3 ports/patch.py ustp
python3 fix/patch.py ustp
(cd ustp
 "$cc" -Os -mips16 -minterlink-mips16 -flto=auto -Wall -Werror -std=gnu99 -Wmissing-declarations -Wno-error=missing-declarations -I. -I"$prefix/include" -ffunction-sections -fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE -pie -Wl,-z,relro,-z,now,--gc-sections -s -L"$prefix/lib" -o ../out/sbin/ustpd *.c -lubox -lubus -luci -lpthread
 install -m755 scripts/bridge-stp ../out/sbin/bridge-stp)
cp -a app/common/. out
cp -a app/gs/. gs-bin/
for i in onlinkd portstats;do out=out;[ "$i" = portstats ] && out=gs-bin
 "$cc" -Os -std=c11 -mips32r2 -msoft-float -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE -pie -Wl,-z,relro,-z,now,--gc-sections -s -o "$out/usr/sbin/gs750e-$i" "app/$i.c"
done
chmod 755 out gs-bin
find gs-bin out -type d -exec chmod 755 {} +
sha256sum out/sbin/* out/usr/sbin/* gs-bin/usr/sbin/*
readelf -d out/sbin/ustpd |grep NEEDED
