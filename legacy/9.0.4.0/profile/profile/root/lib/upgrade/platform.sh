# SPDX-License-Identifier: GPL-2.0-only
# GS316-DHCP v1. Only a fully checked, confirmed RAM job is eligible.
REQUIRE_IMAGE_METADATA=1
PART_NAME=rootfs
GS_LIB=/usr/lib/gs316ep
GS_JOB=/tmp/gs316-job
GS_OEM=8688015dc3da3bb1fed5af9e814e5ebd97f94539580e4fa83ec149033edad92b
GS_EMPTY=956af3d2f08aee452c814374c90b0236c331562df4c0042c940539c2a11c6749
RAMFS_COPY_BIN='/usr/bin/sha256sum /usr/bin/head /usr/bin/strings /usr/bin/cmp /sbin/insmod /sbin/rmmod /usr/bin/usign /usr/libexec/gs316-image /usr/sbin/gs316ep-pse'
RAMFS_COPY_DATA="/etc/gs316ep-build $GS_LIB/gs316_window.ko $GS_LIB/window.sha256 $GS_LIB/upgrade.pub $GS_LIB/release /lib/modules/6.18.64/modules.builtin /lib/modules/6.18.64/modules.builtin.modinfo"

gs_hash() {
    local h
    h=$(sha256sum "$1") || return 1
    printf '%s\n' "${h%% *}"
}

gs_model() {
    local info
    info=$(/usr/sbin/gs316ep-pse board-model) || return 1
    case "$info" in
        'model=GS316EP nominal_max_mW=180000') echo GS316EP;;
        'model=GS316EPP nominal_max_mW=231000') echo GS316EPP;;
        *) return 1;;
    esac
}

gs_layout() {
    local phase="$1" part p flags
    [ "$(cat /etc/gs316ep-build)" = GS316-DHCP ] &&
    [ "$(cat /tmp/sysinfo/board_name)" = netgear,gs316ep ] &&
    [ "$(strings /dev/mtd2ro | grep -o 'bootpartition=[^[:space:]]*')" = bootpartition=0 ] &&
    [ ! -e /sys/class/mtd/mtd9 ] || return 1
    for part in '0 u-boot 0 917504' '1 bdinfo 917504 65536' \
        '2 sysinfo 983040 65536' '3 oem-config 1048576 1048576' \
        '4 oem-log 2097152 1048576' '5 kernel 3145728 4194304' \
        '6 rootfs 7340032 7340032' '7 rootfs_data 14680064 3670016' '8 runtime2 18350080 15204352'; do
        set -- $part
        p=/sys/class/mtd/mtd$1
        flags=0x800
        case "$1:$phase" in 7:*|5:open|6:open) flags=0xc00;; esac
        [ -c "/dev/mtd$1" ] && [ -c "/dev/mtd${1}ro" ] &&
        [ "$(cat "$p/name")" = "$2" ] && [ "$(cat "$p/offset")" = "$3" ] &&
        [ "$(cat "$p/size")" = "$4" ] && [ "$(cat "$p/type")" = nor ] &&
        [ "$(cat "$p/erasesize")" = 65536 ] && [ "$(cat "$p/flags")" = "$flags" ] || return 1
    done
}

gs_auth() {
    local digest
    digest=$(gs_hash payload) && [ -n "$digest" ] && [ "$digest" = "$2" ] || return 1
    case "$1" in
        stock) [ "$digest" = "$GS_OEM" ];;
        upgrade)
            [ "$(cat manifest)" = "GS316-DHCP-v1 $digest" ] &&
            /usr/bin/usign -V -q -p "$GS_LIB/upgrade.pub" -m manifest -x proof;;
        *) return 1;;
    esac
}

gs_sealed() (
    cd "$GS_JOB" && [ "$1" = "$GS_JOB/update.bin" ] &&
    [ -f update.bin ] && [ ! -L update.bin ] && [ ! -L payload ] &&
    [ "$(cat boot)" = "$(cat /proc/sys/kernel/random/boot_id)" ] &&
    [ "$(cat model)" = "$(gs_model)" ] && [ -s model ] &&
    [ "$(cat source)" = "$(cat "$GS_LIB/release")" ] &&
    [ -s "$GS_LIB/window.sha256" ] &&
    [ "$(cat sealed)" = "$(gs_hash update.bin)" ] && [ -s sealed ] &&
    [ "$(cat "$GS_LIB/window.sha256")" = "$(gs_hash "$GS_LIB/gs316_window.ko")" ] &&
    gs_layout closed
)

platform_check_image() {
    gs_sealed "$1" && return 0
    echo 'Use the GS316EP/EPP firmware page to verify and confirm an update.' >&2
    return 74
}

gs_unmounted() {
    [ -r /proc/self/mountinfo ] || return 1
    awk 'NF { n++ } / \/(overlay|rom|mnt) |mtdblock[567]| - (jffs2|squashfs) /{bad=1}
         END {exit !(n && !bad)}' /proc/self/mountinfo
}

gs_snapshot() {
    local dev="$1" path="$2" count="$3" first second
    dd if="$dev" of="$path" bs=65536 count="$count" 2>/dev/null &&
    [ "$(wc -c <"$path")" -eq $((count*65536)) ] &&
    first=$(gs_hash "$path") && second=$(gs_hash "$dev") && [ -n "$first" ] && [ "$first" = "$second" ]
}

gs_prepare() {
    [ -z "${UPGRADE_BACKUP:-}" ] && [ -z "${MTD_ARGS:-}" ] &&
    [ -z "${MTD_CONFIG_ARGS:-}" ] && [ "${FORCE:-0}" = 0 ] &&
    gs_unmounted && gs_sealed "$1" && cd "$GS_JOB" || return 1
    MODE=$(cat mode) && FINAL=$(cat digest) && gs_auth "$MODE" "$FINAL" &&
    [ "$(/usr/libexec/gs316-image split "$MODE" "$(cat source)" payload)" = "$(cat target)" ] &&
    [ -s target ] && [ -f new-k ] && [ -f new-r ] &&
    [ "$( (cat new-k; head -c $(( $(wc -c <payload) - 4194304 )) new-r) | gs_hash -)" = "$FINAL" ] &&
    NEW_K=$(gs_hash new-k) && NEW_R=$(gs_hash new-r) &&
    gs_snapshot /dev/mtd5ro old-k 64 && gs_snapshot /dev/mtd6ro old-r 112 &&
    OLD_K=$(gs_hash old-k) && OLD_R=$(gs_hash old-r) &&
    SAVED=$(gs_hash /dev/mtd7ro) &&
    sha256sum /dev/mtd0ro /dev/mtd1ro /dev/mtd2ro /dev/mtd3ro /dev/mtd4ro /dev/mtd8ro >protected &&
    gs_unmounted
}

gs_same() {
    [ "$(gs_hash /dev/mtd5ro)" = "$1" ] && [ "$(gs_hash /dev/mtd6ro)" = "$2" ]
}

gs_put() {
    local dev
    case "$2" in kernel) dev=/dev/mtd5ro;; rootfs) dev=/dev/mtd6ro;; *) return 1;; esac
    gs_layout open && [ -n "$3" ] && [ "$(gs_hash "$1")" = "$3" ] &&
    mtd write - "$2" <"$1" && [ "$(gs_hash "$dev")" = "$3" ]
}

gs_close() {
    /sbin/rmmod gs316_window && gs_layout closed
}

gs_write_both() (
    /sbin/insmod "$GS_LIB/gs316_window.ko" || exit 1
    trap 'gs_close' EXIT
    if gs_put new-r rootfs "$NEW_R" && gs_put new-k kernel "$NEW_K" &&
       gs_same "$NEW_K" "$NEW_R"; then
        result=0
    else
        # The verified, full previous contents include any vendor tail bytes.
        [ "$(gs_hash /dev/mtd6ro)" = "$OLD_R" ] || gs_put old-r rootfs "$OLD_R" || :
        [ "$(gs_hash /dev/mtd5ro)" = "$OLD_K" ] || gs_put old-k kernel "$OLD_K" || :
        result=1
    fi
    gs_close || exit 2
    trap - EXIT
    exit "$result"
)

gs_transaction() {
    if ! gs_write_both; then
        gs_layout closed && gs_same "$OLD_K" "$OLD_R" &&
        [ "$(gs_hash /dev/mtd7ro)" = "$SAVED" ] && sha256sum -c protected >/dev/null || return 2
        return 1
    fi
    gs_layout closed && gs_same "$NEW_K" "$NEW_R" &&
    [ "$(gs_hash /dev/mtd7ro)" = "$SAVED" ] && sha256sum -c protected >/dev/null || return 2
    case "$MODE" in
        upgrade) return 0;;
        stock)
            [ "$FINAL" = "$GS_OEM" ] && gs_unmounted &&
            mtd erase rootfs_data && [ "$(gs_hash /dev/mtd7ro)" = "$GS_EMPTY" ] &&
            sha256sum -c protected >/dev/null && gs_layout closed || return 2;;
        *) return 2;;
    esac
}

platform_do_upgrade() {
    umask 077
    if ! gs_prepare "$1"; then
        echo 'Update cancelled before writing. Restarting unchanged.' >&2
        return 0
    fi
    gs_transaction
    case "$?" in
        0) echo 'GS316 firmware verified.';;
        1) echo 'Update failed. Previous firmware verified, restarting.' >&2;;
        *) echo 'Flash contents not verified. UART diagnostics required.' >&2; exit 1;;
    esac
}
