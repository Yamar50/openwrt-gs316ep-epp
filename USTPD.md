# ustpd AutoEdge r1

[日本語](USTPD.ja.md) · [ustpd-autoedge-r1.tar.gz](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/ustpd-autoedge-r1.tar.gz) · [SHA-256](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/ustpd-autoedge-r1.tar.gz.sha256)

```text
405c04a25f5ebf67feadf403bce4e16fc8473f80716f4bcb45eb843be37f9541  ustpd-autoedge-r1.tar.gz
```

When a redundant uplink returns, RSTP can briefly treat it as an edge port. This kit lets you temporarily disable automatic edge detection per port via `ubus`. Installing it leaves the default behavior unchanged. For a permanent inter-switch role, you can already use the LuCI port settings.

For GS750E-L3 1.1.0 and GS316EP / GS316EPP 9.1.0.0. Check the archive against the checksum in the release guide before using it. Use a maintenance window, keep a management path and disconnect redundant links until RSTP has recovered.

On a GS316EP and a GS750E running lab firmware, we tested rollback before reboot, then reinstalled, rebooted and tested failover. Only the target list was adapted for the test builds. For GS316EPP we checked the published build files offline.

This update replaces only `/sbin/ustpd` and keeps your settings. The old process runs until reboot. Do not carry this executable over to a different firmware version.

## Update

1. On your management computer, download both files into the same working directory. On Linux, you can use `sha256sum` in place of `shasum -a 256`. Stop if any check fails.

```sh
url=https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0
curl -fLO "$url/ustpd-autoedge-r1.tar.gz" &&
curl -fLO "$url/ustpd-autoedge-r1.tar.gz.sha256" &&
shasum -a 256 -c ustpd-autoedge-r1.tar.gz.sha256
```

2. Replace `192.168.1.1` with the management IP, transfer the file and log in.

```sh
scp -O ustpd-autoedge-r1.tar.gz root@192.168.1.1:/tmp/ &&
ssh root@192.168.1.1
```

3. Back up your settings first. On the switch, run the following commands. The updater checks the board, ROM revision, original executable and available space, then renames the verified executable in place.

```sh
cd /tmp &&
mkdir -p ustp-check &&
cd ustp-check &&
tar xzf /tmp/ustpd-autoedge-r1.tar.gz &&
cd ustpd-autoedge-r1 &&
sha256sum -c SHA256SUMS &&
sh update.sh check &&
sh update.sh install
```

4. After `Staged install`, run `sync && reboot` during the maintenance window. Repeat step 2 after the switch boots, then verify the running version. Look for `Running updated, ubus OK`. Reconnect redundant links one at a time, checking the RSTP port roles as you go.

```sh
cd /tmp &&
mkdir -p ustp-check &&
cd ustp-check &&
tar xzf /tmp/ustpd-autoedge-r1.tar.gz &&
cd ustpd-autoedge-r1 &&
sha256sum -c SHA256SUMS &&
sh update.sh verify
```

5. To revert, run the following command in the extracted kit directory. Repeat step 2 and the verification commands after reboot. Look for `Running original, ubus OK`.

```sh
sh update.sh rollback && sync && reboot
```

## Temporarily disable automatic edge detection

On a participating port configured for automatic edge detection, use the bridge and its logical member name. For example, if switch contains lag1, use the bond itself.

```sh
ubus call ustp get_port_status '{"bridge":"switch","port":"lag1"}'
ubus call ustp set_port_config '{"bridge":"switch","port":"lag1","auto_edge_port":false}'
ubus call ustp get_port_status '{"bridge":"switch","port":"lag1"}'
```

Set the boolean to true to restore automatic detection. The override expires when the port is recreated or ustpd restarts. For a persistent inter-switch policy, use the existing LuCI RSTP port settings. Fixed roles and ports excluded from RSTP reject temporary writes. Port roles, costs, priorities and participation settings are not rewritten.

## Rebuild

The extracted kit includes the complete daemon sources in src, based on OpenWrt ustp 1be05eb1 with the switch-specific policy, status and FDB changes, per-port ubus methods from [openwrt/ustp #11](https://github.com/openwrt/ustp/pull/11) and integration with the saved policy. Use the matching OpenWrt source kit from either release. After the package build, set STAGING_DIR to the absolute path of the build/ep/staging_dir directory. Run `sh build.sh` on the Linux build host. The output is ustpd.rebuilt. The updater accepts the distributed executable by SHA-256. Rebuilding with a different toolchain can change the hash.

See LICENSE and NOTICE and preserve individual file notices. Development assisted by OpenAI Codex.
