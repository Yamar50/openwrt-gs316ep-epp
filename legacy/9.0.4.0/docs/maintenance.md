# Upgrade OpenWrt or restore NETGEAR firmware

[Overview](../README.md) · **English** · [日本語](maintenance.ja.md)

Open **システム → ファームウェア更新・純正復旧** (System → Firmware update and stock recovery) in LuCI. The 9.0.4.0 image is for initial installation from NETGEAR firmware. For a future upgrade, wait for a newer signed update file from this project.

| Operation | File to upload | Settings after reboot |
| --- | --- | --- |
| Upgrade OpenWrt | A newer signed `GS316-DHCP-<version>-sysupgrade.bin` from this project | Keeps OpenWrt settings |
| Return to NETGEAR | `GS316EP_EPP_GS116EP_EPP_V2.0.0.5-runtime.image` extracted from the original 2.0.0.5 ZIP | Clears OpenWrt settings and leaves the NETGEAR configuration area intact |

On return to stock firmware, the switch uses the NETGEAR configuration stored on the device. This is normally the configuration in effect immediately before installation. Expect the previous NETGEAR management IP settings, password, VLANs and LAGs. Keep one cable connected until you check them. Changes made in OpenWrt do not carry over.

Use `GS316-DHCP-9.0.4.0.image` only for first installation through the NETGEAR web interface. Resetting LuCI settings leaves OpenWrt installed.

## Before you start

1. Expect interruptions to network traffic and PoE. Record the management port, VLAN, IP address and cable positions. Confirm that you can reach LuCI from a PC over a single wired management connection. Disconnect LAG members, redundant links and PoE devices for maintenance.
2. Apply or discard pending changes. Open **System → ファームウェア更新・純正復旧** (Firmware update and stock recovery). Follow **設定のバックアップ** to generate an OpenWrt configuration backup. Save it privately on your PC because it contains credentials.
3. For stock recovery, locate the previous NETGEAR IP address, password and saved `.cfg` file. OpenWrt and NETGEAR backups are incompatible.

## Upgrade OpenWrt

1. Download the signed **`-sysupgrade.bin`** from a newer compatible release of this project. The switch rejects the same version and older versions.
2. Open **System → ファームウェア更新・純正復旧 → OpenWrtを更新**. Click **更新ファイルを選択** and upload the file.
3. After signature verification, check the model, current and target versions, filename and SHA-256 against the release. Click **キャンセル** to cancel if anything differs.
4. Check the box to confirm the backup and target. Within five minutes, click **更新して再起動** (Update and reboot) once.
5. Leave power and the management cable connected. After reboot, log in at the previous management address or check the DHCP lease list. Confirm the version on the same page and check management addressing, VLANs, LAGs, RSTP and PoE before reconnecting cables one at a time.

## Restore NETGEAR firmware

1. This project does not include NETGEAR firmware. Download the original **2.0.0.5** firmware for your model yourself from the NETGEAR Download Center. Extract the ZIP. The switch accepts only the exact runtime file listed above.
2. Open **System → ファームウェア更新・純正復旧 → NETGEAR純正に戻す**. Click **純正ファイルを選択** and upload the extracted `-runtime.image`.
3. Confirm the model, target **2.0.0.5** and SHA-256 of the extracted file.

   ```text
   8688015dc3da3bb1fed5af9e814e5ebd97f94539580e4fa83ec149033edad92b
   ```

4. **This erases OpenWrt settings and login credentials.** Check the box to confirm the backup and target. Within five minutes, click **純正に戻して再起動** (Restore stock firmware and reboot) once.
5. Leave power and the management cable connected. After reboot, try the previous NETGEAR static address or check the DHCP lease list. With factory defaults and no DHCP server, temporarily set the PC to an address such as `192.168.0.10/24` and open `http://192.168.0.239/`.
6. Verify the model and version in the NETGEAR interface. If the previous settings are missing, use **SETTINGS → CONFIGURATION FILE → RESTORE** to restore this switch's NETGEAR backup. Reconnect if the address changes. Check VLANs, LAGs, loop prevention and PoE before reconnecting other cables. Restore your PC's previous IP settings.

## If the outcome is unclear

“更新を受け付けました” means the request was accepted. Verify the installed version after reboot. If the page disconnects, leave power connected, check the link and management IP, and avoid resubmitting the update. This procedure requires a working LuCI login. A switch that cannot boot may require UART diagnostics. We cannot answer questions about UART diagnostics or recovery.
