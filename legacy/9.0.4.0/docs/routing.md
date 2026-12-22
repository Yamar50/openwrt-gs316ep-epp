# Inter-VLAN routing in LuCI

[Overview](../README.md) · **English** · [日本語](routing.ja.md) · [First login](first-login.md)

Open **ネットワーク → ASIC L3ルーティング** (Network → ASIC L3 Routing). Version 9.0.4.0 lets you choose a forwarding mode for each IP version.

| Mode shown in LuCI | What happens to traffic between VLANs |
| --- | --- |
| 無効（L2スイッチ） | IP forwarding is off for this IP version. Switching within a VLAN continues. |
| ソフトウェアルーティング | The switch routes permitted traffic in software on the CPU. Choose this mode to check routing and firewall behavior first. |
| ハードウェアルーティング | The switch accelerates eligible traffic in hardware (ASIC). It forwards initial packets and other permitted traffic in software. |

**Use software routing for IPv6 if you filter traffic by source address.** Tagged hardware rules match the source address to identify traffic. Apply source-based access policies in software.

## What qualifies for hardware acceleration?

The initial configuration has a management zone only. The controller checks the running firewall against a small set of supported OpenWrt firewall (fw4) templates, including a routed zone named `ep1rt`. It also checks the policy routing rules and requires at least two VLAN interfaces on the same VLAN-aware bridge. A zone name alone cannot satisfy these checks.

LuCI can list eligible VLANs while forwarding is still off. If the list is empty, keep your firewall policy intact and use software routing where appropriate. The complete path from the clean defaults to hardware routing on 9.0.4.0 still needs validation.

## Choosing IPv6 ports

Hardware acceleration covers TCP, UDP and ICMPv6 between directly connected subnets that may communicate in both directions. Use two different copper ports (1–15). Both must be in the forwarding state.

| Ingress and egress | IPv6 hardware acceleration |
| --- | --- |
| Both 802.1Q tagged | Supported. One port can carry multiple VLANs. The switch matches the ingress port and VLAN ID, source and destination IPv6 addresses, protocol and both TCP or UDP port numbers. |
| Both dedicated untagged access ports | Supported. The switch matches the ingress port, destination IPv6 address and traffic type. It does not match the source IPv6 address. |
| One tagged and one untagged port, traffic returning through the ingress port, a LAG, an SFP link or double tagging (QinQ) | Outside hardware coverage. The switch forwards traffic in software when routing and firewall policy permit it. |

## Untagged example

This example keeps port 1 for management and uses two access ports for test hosts. It illustrates a possible configuration after setup.

| Port | Untagged VLAN | Role |
| --- | --- | --- |
| 1 | 1 | Management computer |
| 2 | 10 | Host A, using the switch’s VLAN 10 address as its gateway |
| 3 | 20 | Host B, using the switch’s VLAN 20 address as its gateway |

1. Configure VLANs 10 and 20 on the same VLAN-aware bridge, give each VLAN interface its own subnet and set the firewall policy for the test traffic. Keep management separate. The routing page does not create VLANs or change firewall permissions.
2. Select software routing for the IP version you want to test. Choose **変更を確認** (review changes), then **保存して適用** (save and apply). Verify permitted traffic and any intended restrictions between A and B.
3. For an eligible configuration, select hardware routing. Clear **許可されたすべてのVLANに追従する** (follow all eligible VLANs) and select VLANs 10 and 20. Review and apply again. Enabling or disabling IP forwarding affects the whole switch. The VLAN selection limits only hardware acceleration. IPv4 and IPv6 share that selection.
4. Send traffic again and inspect the **IPv4** or **IPv6** tab. Check the destination, protocol and input → output VLANs against the traffic you sent.

## Tagged example

Use port 2 for VLANs 10 and 30 and port 3 for VLAN 20. Keep port 1 for management.

| Port | Tagged VLANs | Peer |
| --- | --- | --- |
| 2 | 10, 30 | Switch carrying VLANs 10 and 30 |
| 3 | 20 | Switch or host carrying VLAN 20 |

1. Configure matching tagged VLAN IDs on each peer. Do not make these VLANs the PVID or an untagged VLAN on their respective ports.
2. Assign a different IPv6 prefix to each VLAN. Set each host’s gateway to the switch address on its VLAN. Follow the checks above, then select hardware routing for IPv6 and include VLANs 10, 20 and 30.
3. Send traffic from VLAN 10 to 20 and from 30 to 20. On the **IPv6** tab, look for タグ付き (tagged) under 接続 (link type). Both rows should show `2 → 3` under 物理ポート (physical ports). The VLAN column should distinguish `10 → 20` from `30 → 20`. Traffic from 10 to 30 returns through port 2, so it is outside hardware coverage.

## Reading the tables

| Display | Meaning |
| --- | --- |
| ASIC登録済み | Number of rules confirmed in hardware. A zero count can be normal before eligible traffic arrives. |
| ASIC経路表 / IPv6 ハードウェア(ASIC)経路表 | Ingress and egress VLANs and ports, next-hop MAC and hardware match table (PIE) row numbers. For tagged IPv6 the table also shows the source address. Two PIE rows such as `160 + 161` consume one rule slot. |
| IPv6 ソフトウェア経路表 | IPv6 routes known to the switch. A route can exist here even when no matching hardware rule exists. |
| CPU転送パケット | Cumulative IPv6 packets forwarded in software across the switch. This counter cannot measure throughput for a particular rule. |

The software allows **1–32 rules in total** across IPv4 and IPv6. For example, if the two directions of an IPv4 conversation each need a rule, those two entries consume two slots. Another protocol can consume more slots on the same VLAN pair. When the table fills, the switch forwards additional permitted traffic in software.

## Why the rule count can change during traffic

The switch periodically checks whether IPv6 neighbors still respond. If it can no longer confirm reachability, it withdraws the affected rules. Once the neighbor returns and normal traffic meets the conditions again, hardware forwarding resumes. The switch relearns active rules about every 90 seconds. During that interval you may see the rule count briefly drop and the software packet count increase.

LuCI refreshes about every 10 seconds. To avoid duplicate checks, the page can reuse a recently verified list of eligible VLANs from the L3 monitor. The switch checks the settings again when you save.

If the count stays at zero, check that the monitoring service is running, at least two eligible VLANs are selected and the switch has learned the neighbors and their MAC addresses. Check the firewall before changing the rule limit. Applying changes clears existing hardware entries and learning starts again.

To stop offloading while keeping IP forwarding, return to software routing. To return to Layer 2 only, select **無効（L2スイッチ）** for both IPv4 and IPv6 and apply the change.
