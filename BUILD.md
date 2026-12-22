# Build both switch families

Use the [full source archive](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316-9.1.0.0-source.tar.zst) from Releases. The GitHub-generated zip omits the source cache. Both releases use the same source kit. Unpack on a case-sensitive Linux filesystem outside any Git working tree, in a directory without spaces. Use an unprivileged account with OpenWrt build prerequisites, Bash, GNU tar, Git, Python 3.10+, zstd and binutils. Leave room for two build trees. The build system may download additional host dependencies.

```sh
tar --zstd -xf *-source.tar.zst
cd switch-source
bash build.sh
```

Use a fresh directory for each run. The script verifies the source archives, applies each target patch, builds both targets, stages LuCI using the GS750E build and compiles the common services with the RTL838x toolchain. Both targets use mips_24kc. The last stage adds the overlays and the generated GS750E bundle checksum.

| Directory | Output |
|---|---|
| build/ep/bin/targets/realtek/rtl838x | Separate GS316EP and GS316EPP factory and sysupgrade images |
| build/gs/bin/targets/realtek/rtl839x | GS750E sysupgrade |
| build/web | GS750E LuCI tarball |

Rename the chosen outputs as shown in the release. Use the LuCI bundle from the same build as the firmware. The published images used incremental build trees. A fresh build may differ in signing keys, toolchain or timestamps. Do not expect byte-identical output.

## Sources and changes

OpenWrt 2ceb5eb29b5ed7ded2830e44234dabeacef86c73, Linux 6.18.68. See sources/openwrt.tar.zst. The package feed snapshot and download cache are in sources/inputs.tar.zst. LuCI edae9ed926d82eeda5f9c1d4e2ef757aa8d13b08 and dependencies are in sources/. The ep and gs directories contain each seed, full target changes, tree ID, release marker, kernel configuration, installed package list and overlay. Additional files copied by install.sh do not appear in the package list. The gs package selection also builds optional modules for shared components.

The driver changes include direct IPv4 host routes from OpenWrt PR 27702 (692b4c95845949c2a823f9bf8e78cde06df691f8), RSTP FDB aging and GS316 support including the per-model PoE changes from PR 27629 (130b276bc6e7f2d5541da4de2776de3fc816dffa). The first ten characters of each patched Git tree ID form its OpenWrt revision. Service overlays and LuCI are versioned by the release tag.

See apps.sh for ustp 1be05eb1 and the port9, ports and fix transformations. app/ contains the host-route manager, optional port statistics and LuCI additions. app_payload.py, assemble.py and rstp-ui adapt the LuCI status panels, theme and network controls. The ep overlay adds the PoE view and RPC service.

[Corresponding source](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316-9.1.0.0-source.tar.zst) · [Checksums](SHA256SUMS) · [Editable build files](build/)

## Optional ustpd AutoEdge r1

The [standalone update kit](USTPD.md) includes the patched source in `src/`, the build script and the installation and rollback tool. It is separate from the base firmware build above. After building the EP packages, set `STAGING_DIR` to the absolute path of `build/ep/staging_dir`. In the extracted update kit, run `sh build.sh` to create `ustpd.rebuilt`. Use `cmp ustpd ustpd.rebuilt` to compare against the distributed binary. The EP and GS versions share this executable.
