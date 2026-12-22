> Archived version. [Current installation guide](../../README.md)

# Turn the GS316EP or GS316EPP into a Layer 3 switch

**English** · [日本語](README.ja.md)

Turn your NETGEAR GS316EP or GS316EPP into a **managed PoE+ Layer 3 switch** with this unofficial OpenWrt firmware. The switch’s built-in hardware (ASIC) accelerates IPv4 and IPv6 traffic between VLANs. You can configure the switch in LuCI, the web interface.

This build is based on OpenWrt `r38580-87b6393560` and Linux `6.18.64`.

## Key features

- **Layer 3 routing** supports hardware acceleration (ASIC), including IPv6 forwarding over tagged VLANs. Choose how to forward IPv4 and IPv6 traffic, select VLANs for acceleration and set the rule limit.
- **RSTP** prevents loops between switches and redirects traffic to a backup path if a link fails. Adjust settings for the whole switch, a port or a link aggregation group (LAG). RSTP treats each LAG as a single link.
- **PoE+** lets you monitor power consumption, turn power on or off and reset power on a port. With the cable unplugged and power delivery stopped, you can choose one of four priority levels and set a power limit from 3.0 to 30.0 W in 0.2 W steps.
- **Settings migration** preserves your NETGEAR configuration wherever possible during installation.

The initial setup screen and switch-specific LuCI pages are in Japanese. The [first-login guide](docs/first-login.md) translates the controls and shows where to find each page. See [Inter-VLAN routing](docs/routing.md) for hardware acceleration requirements and examples.

## Installation

These instructions cover installing OpenWrt 9.0.4.0 on the **GS316EP or GS316EPP** from **NETGEAR firmware 2.0.0.5**.

Use the factory `.image` only in the NETGEAR web interface. If you already run OpenWrt, see [Upgrade OpenWrt or restore NETGEAR firmware](docs/maintenance.md). Do not pass the factory image to `sysupgrade`.

> A switch that fails to boot may need UART diagnostics. We cannot answer questions about UART diagnostics or recovery.

1. Download the factory image [`GS316-DHCP-9.0.4.0.image`](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.0.4.0/GS316-DHCP-9.0.4.0.image) to your PC. Verify its SHA-256 against the value below. If the checksums do not match, do not install the image.

   ```text
   c5c7dac26c6f482270f7bdb3e6551405b168e12ffbcd5df2c83a00a4d1fec0b1
   ```

2. As a precaution, disconnect the switch from your production network and unplug the LAG cables, backup links and PoE devices. Connect only the PC you’ll use to manage the switch, using one Ethernet cable. If you configured a fixed IP address, open that address. For a factory-default switch without DHCP, set your PC’s Ethernet address to `192.168.0.10/24`, for example, and open `http://192.168.0.239/`. If you use DHCP, open the management address assigned to the switch. Sign in to the NETGEAR web interface and check the model and firmware version.
3. Open **SETTINGS → CONFIGURATION FILE**, select the **BACKUP** tab and click **BACKUP**. Save the configuration file to your PC. You can restore this backup in the stock firmware. OpenWrt cannot import it.
4. Open **SETTINGS → FIRMWARE**. Click the file icon, select the `.image` file from step 1, check the filename and click **UPDATE**.
5. The web session will disconnect. **Keep power and Ethernet connected until the update and automatic reboot are complete.** Then continue to “First connection” below.

## First connection

1. On the **初回パスワード設定** (initial password setup) screen, enter the initial password `password` and choose a new password of at least 12 characters.
2. Wait a few seconds, reload the page and sign in to LuCI as `root` with your new password. SSH stays off until you register a public key in LuCI.
3. Use the [first-login guide](docs/first-login.md) to check LAG membership, VLANs, management access and PoE before reconnecting devices. Restore the previous network settings on your PC.

## Returning to NETGEAR firmware

Use **システム → ファームウェア更新・純正復旧** in LuCI with your own copy of NETGEAR 2.0.0.5. If the original configuration area is intact, the switch starts with the NETGEAR settings it had immediately before you installed OpenWrt. This erases OpenWrt settings and login credentials. See the [recovery guide](docs/maintenance.md).

## No warranty

This firmware is provided as is, without warranty of any kind.

## Credits and licenses

Yamar50 developed this firmware with assistance from OpenAI Codex. See the SPDX identifiers and bundled licenses for copyright and licensing details.

The [MIT License](LICENSES/MIT.txt) applies to this guide and original work explicitly marked MIT. OpenWrt, Linux, LuCI and other third-party components retain their respective licenses and copyright notices.

[Build instructions](BUILD.md) · [Complete corresponding source](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.0.4.0/GS316-DHCP-9.0.4.0-source.tar.zst) · [Third-party notices](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.0.4.0/THIRD-PARTY-NOTICES.txt) · [License map](LICENSES.md) · [Checksums](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.0.4.0/SHA256SUMS)
