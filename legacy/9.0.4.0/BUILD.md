# Building the GS316EP/EPP 9.0.4.0 factory image

Download the [complete source archive](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.0.4.0/GS316-DHCP-9.0.4.0-source.tar.zst) from Releases. The Git tree contains the editable project files. The release archive also includes the pinned upstream archives and build cache. GitHub’s automatically generated ZIP and tarball omit these inputs.

Use a fresh, disposable, case-sensitive Linux filesystem. The reference
environment is Ubuntu 24.04 on arm64, with three CPU cores, 3 GiB of RAM
plus 2 GiB of swap, and a 32 GiB disk. Use an unprivileged account named
`builder` with home `/home/builder`. Start with an empty `/build` owned by
that account. No vendor firmware, previous switch backup, private signing
key or extra source checkout is required.

Install the build prerequisites as an administrator.

```sh
sudo apt-get update
sudo apt-get install build-essential clang flex bison g++ gawk gettext git \
  libncurses-dev libssl-dev python3-setuptools rsync swig unzip zlib1g-dev \
  file wget zstd libelf-dev python3-pyelftools patch perl bzip2 xz-utils \
  qemu-user-static squashfs-tools device-tree-compiler curl ca-certificates jq time
sudo install -d -o builder -g builder -m 0755 /build
```

Extract the source archive and change into its top-level directory as
`builder`. Check the outer archive hash separately before extraction.

```sh
set -eu
test "$(id -un)" = builder
sha256sum --quiet -c SHA256SUMS
test ! -e /build/openwrt
test ! -e /build/input
test ! -e /build/profile
mkdir -p /build/logs
cp -a input profile reference /build/
cd /build
bash input/compile.sh
cmp openwrt/.config reference/openwrt.config
(cd openwrt && sha256sum --quiet -c ../reference/downloads.sha256)
cmp openwrt/build_dir/target-mips_24kc_musl/linux-realtek_rtl838x/linux-6.18.64/.config reference/kernel.config
bash profile/finish.sh
cd "$(cat /build/logs/candidate.path)"
sha256sum -c SHA256SUMS
sha256sum -c /build/reference/factory.sha256
```

The last check compares against the reference release. Fresh builds may
generate different APK signing keys. Investigate any mismatch before use.
Keep all generated signing keys private. The last step also produces a
local review tarball for inspection. It is not a firmware image.

## Sources and changes

- `input/` contains the pinned OpenWrt, packages and LuCI trees, the
  dependency cache, the device definition, DTS, kernel patches, seed and
  compile script. OpenWrt is r38580-87b6393560, Linux is 6.18.64.
- `profile/profile/` contains the module, RSTP changes, PoE management,
  monitoring, first-run and LuCI source, installation templates, packer
  and image checker. `profile/finish.sh` builds and assembles these.
- `compliance/editable/` contains readable sources for four compact LuCI
  files. Run `bash rebuild-views.sh` from the extracted directory to
  verify their output. To modify the image, update the matching files in
  `profile/profile/root/` and refresh the affected hash lists.
- `compliance/changes/` documents the source differences. The build
  already implements these changes. Do not apply the patches a second time.
- `reference/` contains the effective configurations, package versions,
  hashes of all 104 dependency archives and the reference factory hashes.
- `LICENSES.md` explains the component terms and notices.

## Image format and management

Only `GS316-DHCP-9.0.4.0.image` is intended for initial installation
through the NETGEAR web interface. The intermediate `ep1.bin` is not
installable. Neither file is a generic OpenWrt sysupgrade image. Back up
the original settings first. For upgrades and restoration, see the [maintenance guide](docs/maintenance.md).

Use an isolated LAN with one management cable for initial setup. For an imported static management address, use that address.
For DHCP, check the lease or use the fallback address `192.168.0.239/24` after about
30 seconds without a lease. Open the address over HTTP. The first-run
screen requires replacing the factory default password before LuCI can
be used. Add an SSH public key in LuCI to enable SSH.

The factory image includes a public key for checking future updates. Building a factory image does not require its matching private key. To maintain a separate distribution, substitute your own verification key and refresh the profile manifest before building. A local change will invalidate the published image digest.
