# First login and LuCI menu guide

[Overview](../README.md) · **English** · [日本語](first-login.ja.md) · [Routing](routing.md)

This guide starts **after the first boot** of the GS316EP / GS316EPP firmware, version 9.0.4.0. For installation instructions, see the [README](../README.md).

## 1. Find the management address

Use a trusted, isolated network. Setup and LuCI use plain HTTP on port 80. Keep other devices disconnected until you have changed the initial password and reviewed the switch configuration.

| Connection | How to reach the switch |
| --- | --- |
| Imported static IP address | Put your PC on the same subnet and open the previous management address over HTTP. |
| Isolated LAN with DHCP | Connect port 1 to that LAN. From a computer on the same LAN, find the switch in the DHCP lease list and open its IPv4 address using `http://`. |
| Direct cable without DHCP | Connect your computer to port 1. For example, temporarily assign the computer `192.168.0.10/24` with no gateway. Once the management link has been up for about 30 seconds without a lease, open `http://192.168.0.239/`. |

With a static IP address, DHCP stays off. In DHCP mode, the client keeps running while the fallback address is active. If the page disappears after a DHCP server comes online, look up the new address. The fallback address is removed automatically. Restore your computer’s previous network settings when you finish.

## 2. Change the initial password

The first page is **初回パスワード設定** (initial password setup). Enter the following fields from top to bottom.

| Japanese control | Action |
| --- | --- |
| root の初期パスワード | Enter the one-time default `password` in lowercase. |
| 新しいパスワード（12文字以上） | Choose a unique password of at least 12 characters. |
| 新しいパスワードの確認 | Enter the new password again. |
| ログインして変更する | Submit the change. |

Wait a few seconds, reload the same address and sign in to LuCI as `root` with your new password. If you see **初期設定は完了しています**, setup has already finished.

After setup, use your new password. Neither the one-time `password` nor your NETGEAR login works for LuCI. If you lose the page during setup, check the management address and reopen it. If the regular login form appears, enter the new password.

## 3. Enable SSH if needed

In **システム → 管理 → SSH キー** (System → Administration → SSH-Keys), add your **public** key, for example the contents of an Ed25519 `.pub` file. Keep the private key on your computer. SSH starts on TCP port 22 after a recognized public key is present. Password login over SSH is disabled.

## 4. Check the switch before connecting devices

| LuCI menu | What to check |
| --- | --- |
| 状態 → スイッチ状態 | Switch status, bridge membership and link groups |
| 状態 → ポート状態 | Individual port links |
| ネットワーク → PoE管理 | The controller’s total power budget and power settings for ports 1–15. Port 16 is SFP. |
| ネットワーク → RSTP設定 | RSTP settings for each bridge |
| ネットワーク → RSTP ポート・LAG | RSTP parameters for individual ports and aggregated links |
| ネットワーク → ASIC L3ルーティング | IPv4 and IPv6 routing modes, hardware rules and IPv6 VLAN tags |

Automatic migration supports untagged VLAN 1 on all ports, with either no LAG or one LACP group (LAG 1) using 2–8 ports from ports 2–15. For static addressing, it preserves the IP address, subnet mask and any configured default gateway.

If you use link aggregation, check the LAG mode and member ports under **状態 → スイッチ状態** (Switch status) and **ネットワーク → インターフェース → デバイス** (Network → Interfaces → Devices). If migration fails, all ports start on untagged VLAN 1 with no LAG. Keep only the management cable connected while you configure the switch.

Review management access, VLAN membership and PoE settings before adding devices. Configure both ends of an aggregate or redundant path before attaching a second link.
