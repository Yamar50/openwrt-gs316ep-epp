# GS316EP / GS316EPP 9.1.0.0

[日本語](README.ja.md) · [Releases](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/tag/v9.1.0.0) · [SHA256SUMS](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/SHA256SUMS) · [Source kit](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316-9.1.0.0-source.tar.zst) · [Build](BUILD.md) · [Licenses](LICENSES.md)

Unofficial OpenWrt firmware with LuCI, LACP, RSTP and hardware IPv4 and IPv6 routing. Keep configuration, passwords and SSH keys specific to each device.

Already running this release? [Update ustpd separately](USTPD.md) without reflashing the firmware.

## Choose both files for the model on the chassis label

The OEM interface may show the same model name for both files. **Never use GS316EPP firmware on a GS316EP.** The firmware does not detect the power adapter rating.

| Model | 1. Upload in the NETGEAR web interface | 2. Install from OpenWrt |
|---|---|---|
| GS316EP | [GS316EP-9.1.0.0-initramfs-factory.image](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EP-9.1.0.0-initramfs-factory.image) | [GS316EP-9.1.0.0-sysupgrade.bin](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EP-9.1.0.0-sysupgrade.bin) |
| GS316EPP | [GS316EPP-9.1.0.0-initramfs-factory.image](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EPP-9.1.0.0-initramfs-factory.image) | [GS316EPP-9.1.0.0-sysupgrade.bin](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EPP-9.1.0.0-sysupgrade.bin) |

**Upgrading from 9.0.4.0**　The legacy custom updater cannot install these files. [Restore NETGEAR 2.0.0.5 with the previous guide](https://github.com/Yamar50/openwrt-gs316ep-epp/blob/668ad3626a18bce6636c32cc20ee369b93358a93/docs/maintenance.md) first. Plan to recreate your settings.

## Install from NETGEAR 2.0.0.5

1. Use an isolated wired connection between the management PC and port 1. Disconnect powered devices and all other links. Save the stock settings under **Settings → Configuration File → Backup**. Check the DHCP lease or use `192.168.0.239` for a factory-default unit without DHCP.
2. Check both SHA-256 values on the PC against the list above. Use `shasum -a 256 GS316*-9.1.0.0-*` on macOS or `sha256sum GS316*-9.1.0.0-*` on Linux. Under **Settings → Firmware**, upload file 1, the `.image`. This writes flash and starts a temporary RAM system. Keep power connected throughout both upgrades.
3. Set the PC to `192.168.1.2/24`. Transfer file 2 and open SSH from the PC as shown below. If a host key changes, verify the model and MAC before accepting it.

**Run just the pair of blocks matching the model on the chassis.**

**GS316EP** · On the PC

```sh
scp -O GS316EP-9.1.0.0-sysupgrade.bin root@192.168.1.1:/tmp/fw.bin && ssh root@192.168.1.1
```

In the switch SSH session

```sh
[ "$(cat /tmp/sysinfo/board_name)" = "netgear,gs316ep" ] &&
echo "570392638e4add23d66e8cd02270173d873f406b4b75a17e09f0d2e59e68ca2a  /tmp/fw.bin" | sha256sum -c - &&
sysupgrade -T -n /tmp/fw.bin && sysupgrade -n /tmp/fw.bin
```

**GS316EPP** · On the PC

```sh
scp -O GS316EPP-9.1.0.0-sysupgrade.bin root@192.168.1.1:/tmp/fw.bin && ssh root@192.168.1.1
```

In the switch SSH session

```sh
[ "$(cat /tmp/sysinfo/board_name)" = "netgear,gs316epp" ] &&
echo "9476a911745f90d8a042674ee6fafe3a9907763816c4f54952673bae705e1caa  /tmp/fw.bin" | sha256sum -c - &&
sysupgrade -T -n /tmp/fw.bin && sysupgrade -n /tmp/fw.bin
```

Stop if the device, hash or boot slot 0 check fails. Never use `-F`. The `-n` option resets settings. Wait for reboot after SSH disconnects. Do not repeat the write.

Open LuCI at [http://192.168.1.1/](http://192.168.1.1/) on a trusted management LAN and set a root password immediately. Check for `9.1.0.0` in `/rom/etc/gs316-public` and `r-e0ea37ca49` in `/etc/openwrt_version`.

## Network configuration

Keep port 1 available for management while setting up [IPv4 and IPv6 routing between VLANs](L3.md).

## PoE

**Network → PoE** shows status and switches power immediately. To keep a port off at boot, save `option pse '0'` in its existing `config device` section. If there is no definition for port 15, this is an example for `/etc/config/network`.

```uci
config device
    option name 'lan15'
    option pse '0'
```

The saved disable mask is applied before restoring the budget. The GS316EP uses 181 W and the GS316EPP 231 W. Both reserve 7 W, giving expected reported budgets of 174 W and 224 W respectively.

The upgrade was tested on a GS316EP. The EPP images and board settings were checked offline. OEM transitions and EPP hardware were not tested with this build.

[9.0.4.0 archive](legacy/9.0.4.0/README.md)
