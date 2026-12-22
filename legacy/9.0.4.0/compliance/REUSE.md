# Reused code and examples in the GS316EP/EPP port

This notice accompanies the 9.0.4.0 sources. Paths below refer to the
source archive. The input archives retain the upstream files, notices
and license terms. Keep this notice with [the license map](../LICENSES.md),
[the per-file inventory](local-files.tsv) and the
[third-party notices](../profile/profile/THIRD-PARTY-NOTICES.txt).

## Switch hardware description

The copper wiring in `input/rtl8382_netgear_gs316ep.dts` follows OpenWrt
revision `87b6393560`, file
`target/linux/realtek/dts/rtl8382_d-link_dgs-1210-16.dts`. The GS316
description uses the PHY definitions and switch port pattern for copper
ports 1 through 15. It provides its own board identification, flash layout
and port 16 SFP configuration. It includes `rtl838x.dtsi`, which includes
`macros.dtsi`. The four files carry **GPL-2.0-or-later OR MIT**.
Keep both alternatives available under their original terms. See
[GPL version 2](GPL-2.0.txt) and [the MIT terms](MIT.txt).
The original DTS license and credits remain with the source files.
The project credit in MIT.txt covers only the port's original contributions.
The OpenWrt switch driver changes in [the change list](changes.tsv)
use GPL-2.0-only.

## LuCI components

The starting point for these four components is LuCI revision
`edae9ed926d82eeda5f9c1d4e2ef757aa8d13b08`, under
`modules/luci-mod-status/htdocs/luci-static/resources/view/status/include/`.
They use the [Apache License 2.0](Apache-2.0.txt). Preserve the
[LuCI NOTICE](LuCI-NOTICE.txt), including the Steven Barth and
Jo-Philipp Wich copyright notices.

| Upstream source | Editable source in this distribution | Treatment |
|---|---|---|
| 20_memory.js | [gs316ep_memory.js](editable/gs316ep_memory.js) | Renamed and minified for the image |
| 25_storage.js | [gs316ep_storage.js](editable/gs316ep_storage.js) | Renamed and minified for the image |
| 29_ports.js | [gs316ep_ports.js](editable/gs316ep_ports.js) | Modified 2026-12-15 to defer port icons, renamed and minified |
| 30_network.js | [30_network.js](editable/30_network.js) | Modified 2026-12-15 to update existing widgets and defer badge icons, then minified |

The two menu entries for ports and resources and the three scripts
`gs316ep_overview.js`, `gs316ep-ports.js` and `gs316ep-resources.js`
reuse the project's GS750E interface with renamed identifiers. They
are separate from the four LuCI components in the table. The QR encoder
and loading indicator retain their own MIT notices in the main
third-party notices.

## Functions and sample code

- **PoE.** `profile/profile/poe/issue.h` contains an adapted extract of
  the project's MIT-licensed `issue()` function from the earlier
  `ports.c`. The extract takes an explicit port and omits diagnostic
  output. The distributed `ports.c` includes that header. Both use
  [MIT](MIT.txt). The separate license entry preserves the attribution
  when the original file header falls outside the extracted function.
- **RSTP.** In ustp `2026.10.28~1be05eb1`, `hmac_md5.c` identifies the
  [RFC 2104 appendix](https://www.rfc-editor.org/rfc/rfc2104.html#page-7)
  as the source of its sample function. RFC 2104 is by H. Krawczyk,
  M. Bellare and R. Canetti. Its acknowledgments credit Jeff Kraemer
  and Pau-Chen Cheng for the sample and test vectors. This component is
  **derived from the RSA Data Security, Inc. MD5 Message-Digest Algorithm**.
  Copyright (C) 1991-2, RSA Data Security, Inc. See the complete permission
  and identification conditions in the file and section 07 of the main
  notices. The port leaves that file unchanged. The libubox digest
  implementation has its own notices.
- **Message catalogs.** The LuCI file `modules/luci-base/src/lib/lmo.c`
  credits the hash used in `sfh_hash()` to Paul Hsieh, Copyright (C)
  2004-2008. The [author's page](https://www.azillionmonkeys.com/qed/hash.html)
  offers [LGPL version 2.1](LGPL-2.1.txt) as an additional option for
  the specific listing there. This option does not cover every example on
  that site. Preserve the function credit and the separate Apache notice
  for the surrounding LuCI file. See [the supplement](SUPPLEMENT.txt).

## Firmware maintenance and configuration migration

The LuCI system view at `modules/luci-mod-system/htdocs/luci-static/resources/view/system/flash.js` retains its upstream Apache-2.0 terms. On 2026-12-16 the project removed the generic flash action from its minified output. The upstream source is in the LuCI archive, and `profile/profile/assemble.py` applies that change. [Change notice](changes/luci/modules/luci-mod-system/htdocs/luci-static/resources/view/system/flash.js.replacement).

The project replaced the Realtek platform upgrade script on 2026-12-16. See the [replacement notice](changes/openwrt/target/linux/realtek/base-files/lib/upgrade/platform.sh.replacement). Both that script and the flash access module retain GPL-2.0-only identifiers. The first-boot reader uses zlib and reads the existing configuration area without modifying it. The source archive includes the zlib source and notice. NETGEAR firmware, configuration exports and signing secrets are excluded.

## Changes to upstream sources

[The change list](changes.tsv) links the work to the original paths.
The corresponding patches and replacement records in `changes/` are
dated 2026-12-15 and 2026-12-16. They cover the OpenWrt boot and service scripts,
firewall configuration, switch driver, image definitions, LuCI and ustp.
The OpenWrt driver sources use GPL-2.0-only. The Ethernet driver
`rtl838x_eth.c` credits B. Koblitz, Copyright (C) 2020. For the firewall4
configuration see the ISC package notice in the supplement.

The upstream ustp files `bridge_track.c` and `mstp.h` permit GPL version 2
or later. The former credits EMC Corporation (2006) and Factor-SPE (2011).
The latter names Vitalii Demianets. The project adds monitoring, port
settings and fast ageing, and changes the build linkage. Its added C
fragments carry GPL-2.0-only. Keep the original notices with their
respective sources and consult the individual headers for exceptions.
