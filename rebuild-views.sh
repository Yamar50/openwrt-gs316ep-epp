#!/usr/bin/env bash
# Verify the editable inputs against the four shipped views without writing to the source.
set -euo pipefail
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -f "$work/jsmin" "$work/jsmin.c" "$work/out"; rmdir "$work"' EXIT
tar -xOf input/luci-*.tar.gz --wildcards '*/modules/luci-base/src/jsmin.c' >"$work/jsmin.c"
cc -O2 "$work/jsmin.c" -o "$work/jsmin"
target=profile/profile/root/www/luci-static/resources
for view in 30_network gs316ep_ports gs316ep_memory gs316ep_storage; do
    case $view in 30_network) folder=view/status/include;; *) folder=tools;; esac
    "$work/jsmin" <"compliance/editable/$view.js" >"$work/out"
    cmp "$work/out" "$target/$folder/$view.js"
    printf '%s matched\n' "$view"
done
