# Source and license map for GS316EP/EPP 9.0.4.0

This unofficial build is independent of NETGEAR and the OpenWrt project. The [complete corresponding source](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.0.4.0/GS316-DHCP-9.0.4.0-source.tar.zst) includes the upstream sources, the editable files and [build instructions](BUILD.md). The Git repository omits the large upstream archives.

## License for original project work

The [MIT License](compliance/MIT.txt) applies to the original project
contributions in the entries marked `MIT` in the **Terms** column of the
[per-file map](compliance/local-files.tsv). Keep the copyright and
permission notices in that license with copies or substantial portions
of this work. The license also covers the project's own text and code
in both README files, the guides in `docs/`, `BUILD.md` and `rebuild-views.sh`.

The map covers 83 MIT entries. The **Basis** column identifies 55
reviewed files covered by this notice (`project`), 27 files with MIT
identifiers in their sources (`declared`) and one function taken from
an MIT source (`extracted`). Each entry includes its path and SHA-256.
For example, the port policy code and the switch-specific LuCI views
are project work. The LuCI components listed in the reuse notice
retain their Apache-2.0 terms. The route controller includes the project's
MIT-licensed display and monitoring code and carries an explicit MIT identifier.
The kernel module and hardware table code retain their GPL-2.0-only headers.

Existing GPL declarations, the device tree's dual license and third-party
licenses remain in effect. Where a project script contains upstream
fragments, their original terms apply to those fragments. The MIT grant
covers the project's own work only. The license of each upstream work
continues to govern the corresponding patched program.

## Code origins and examples

See [Reused code and examples](compliance/REUSE.md) for source paths,
attributions, changes and license references. This includes the board
wiring, four LuCI components, an extracted PoE function, RSTP and
message catalog code. Keep this file and [the MIT terms](compliance/MIT.txt)
with the [per-file map](compliance/local-files.tsv). Copyright notices for
third-party work remain with the corresponding sources and notices.
The extracted PoE function retains the MIT identifier of its source file.

## Reading the inventory

- `compliance/packages.tsv` pairs each installed APK with its version,
  build recipe, declared license and source location. A license inferred
  from a package label cannot override the license in an individual file.
  An in-tree recipe uses the corresponding source tree in `input/`.
  Look for the named download in `input/dl.tar.zst` or directly in `input/`.
- `compliance/rootfs.tsv` lists the regular files in the reference system.
  “original” means the file matches the digest recorded by APK. “changed”
  means it differs. “extra” means there is no APK digest for that path.
  The build scripts also remove some default service files and create
  links. See `profile/profile/assemble.py`, `compliance/symlinks.tsv` and
  `compliance/changes.tsv`.
- `compliance/local-files.tsv` tracks the other inputs and distinguishes
  source declarations, project grants, extracted code, upstream terms,
  notices and data.
- Keep `profile/profile/THIRD-PARTY-NOTICES.txt`, `compliance/SUPPLEMENT.txt`,
  the LuCI NOTICE, applicable license texts, CA source information and the
  exact corresponding source available together with any binary.
  A fresh distribution should include a link to these same-version files.
  No permission to redistribute vendor firmware is implied.

## Component notes

OpenWrt's top-level COPYING specifies GPL-2.0-only with individual file
exceptions. The Linux drivers, loader and switch changes retain their own
terms. The rt-loader source is in target/linux/realtek/image/rt-loader
in the OpenWrt archive. Its decompressor has LGPL-2.1-or-later terms and
its nanoprintf header carries a choice of the Unlicense or 0BSD. The
source and build rules for rebuilding and relinking the loader are included.

The C library uses the musl COPYRIGHT text. The package metadata also
mentions the GCC exception. The GCC runtime terms and GPLv3 are in the
main notices. The package recipes, shared-library sources and build scripts
are included for rebuilding or replacing LGPL libraries. The CA data and
its MPL-2.0 terms are identified in the additional notices.

The LuCI archive contains its Apache license and NOTICE. The RPC
implementations and ucode HTML module have individual ISC notices.
See the supplement for these, the Bootstrap theme and the host-only
jsmin tool. The original jsmin terms apply to that tool. LuCI's QR
encoder and loading indicator have separate MIT notices. The artwork
map identifies the exact source files. Use of project logos for promotion
is outside this inventory.

The ustp hmac_md5.c component is derived from the RSA Data Security, Inc.
MD5 Message-Digest Algorithm. Its original notice is in section 07 of
the main notices. It calls the separate libubox implementation. The
source and terms for both components are included.

## Distribution contents

The [change list](compliance/changes.tsv) identifies changes to upstream files and points to original source locations. Dated change notices, patch files, editable LuCI sources and build transformations are included with the corresponding source. The executable components remain under the applicable component licenses. The MIT license for original contributions does not relicense the firmware as a whole.

The source archive includes unchanged upstream build tools, examples and package feeds, including packages outside this image. Their own terms and notices apply. NETGEAR and OpenWrt names identify compatible devices and the underlying project. The release includes no NETGEAR firmware or stock configuration.
