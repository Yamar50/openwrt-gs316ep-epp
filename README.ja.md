# GS316EP / GS316EPP 9.1.0.0

[English](README.md) · [Releases](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/tag/v9.1.0.0) · [SHA256SUMS](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/SHA256SUMS) · [ソース一式](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316-9.1.0.0-source.tar.zst) · [Build](BUILD.md) · [Licenses](LICENSES.md)

OpenWrtをベースにした非公式ファームウェアです。LuCI、LACP、RSTP、IPv4・IPv6のハードウェア転送に対応します。設定、パスワード、SSH鍵は機器ごとに管理してください。

すでにこの版をお使いの場合は、[ustpd のみ更新](USTPD.ja.md)できます。ファームウェアの再書き込みは不要です。

## 機種を確認して2ファイルをダウンロード

本体底面の型番で行を選んでください。どちらも純正画面では同じ機種名を示す場合があります。**GS316EPにGS316EPP用を入れないでください。** 電源容量に合わせて自動で切り替わる仕組みはありません。

| 型番 | ① 純正Webから導入 | ② OpenWrtから書き込み |
|---|---|---|
| GS316EP | [GS316EP-9.1.0.0-initramfs-factory.image](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EP-9.1.0.0-initramfs-factory.image) | [GS316EP-9.1.0.0-sysupgrade.bin](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EP-9.1.0.0-sysupgrade.bin) |
| GS316EPP | [GS316EPP-9.1.0.0-initramfs-factory.image](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EPP-9.1.0.0-initramfs-factory.image) | [GS316EPP-9.1.0.0-sysupgrade.bin](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/GS316EPP-9.1.0.0-sysupgrade.bin) |

**旧公開版9.0.4.0をお使いの場合**　旧版独自の更新画面はこの形式を受け付けません。[9.0.4.0の復旧手順](https://github.com/Yamar50/openwrt-gs316ep-epp/blob/668ad3626a18bce6636c32cc20ee369b93358a93/docs/maintenance.ja.md)で純正2.0.0.5に戻してから進めてください。設定の引き継ぎはありません。

## 純正2.0.0.5からのインストール

1. 1番と管理PCだけを隔離した有線LANに接続します。PoE受電機器とほかのケーブルを外します。純正の **設定 → 設定ファイル → バックアップ** で設定を保存します。管理IPはDHCPリースを確認してください。工場出荷時にDHCPがなければ `192.168.0.239` です。
2. PCで2ファイルのSHA-256を上の一覧と照合します。macOSでは `shasum -a 256 GS316*-9.1.0.0-*`、Linuxでは `sha256sum GS316*-9.1.0.0-*` を使えます。純正の **設定 → ファームウェア** で①の `.image` を選び、アップデートします。フラッシュに書き込まれ、再起動後は一時的にRAM上で動きます。更新中は電源を切らないでください。
3. PCの有線LANに `192.168.1.2/24` を設定します。次のPC用コマンドで②を転送してSSH接続します。初回接続でホスト鍵が変わっていたら、接続先の機種とMACを確認してください。

**以下は本体の型番に合う1組だけを実行します。**

**GS316EP** · 管理PCで実行

```sh
scp -O GS316EP-9.1.0.0-sysupgrade.bin root@192.168.1.1:/tmp/fw.bin && ssh root@192.168.1.1
```

スイッチのSSHで実行

```sh
[ "$(cat /tmp/sysinfo/board_name)" = "netgear,gs316ep" ] &&
echo "570392638e4add23d66e8cd02270173d873f406b4b75a17e09f0d2e59e68ca2a  /tmp/fw.bin" | sha256sum -c - &&
sysupgrade -T -n /tmp/fw.bin && sysupgrade -n /tmp/fw.bin
```

**GS316EPP** · 管理PCで実行

```sh
scp -O GS316EPP-9.1.0.0-sysupgrade.bin root@192.168.1.1:/tmp/fw.bin && ssh root@192.168.1.1
```

スイッチのSSHで実行

```sh
[ "$(cat /tmp/sysinfo/board_name)" = "netgear,gs316epp" ] &&
echo "9476a911745f90d8a042674ee6fafe3a9907763816c4f54952673bae705e1caa  /tmp/fw.bin" | sha256sum -c - &&
sysupgrade -T -n /tmp/fw.bin && sysupgrade -n /tmp/fw.bin
```

機種・ハッシュ・起動スロット0の確認に失敗したら中止します。`-F` は使いません。`-n` で設定が初期化されます。SSHが切れても再実行せず再起動を待ちます。

[http://192.168.1.1/](http://192.168.1.1/) でLuCIに入り、最初にrootパスワードを設定します。SSHで `cat /rom/etc/gs316-public` が `9.1.0.0`、`cat /etc/openwrt_version` が `r-e0ea37ca49` になることを確認してください。HTTPは信頼できる管理LAN内で使います。

## ネットワーク設定

[IPv4・IPv6のVLAN間ルーティング](L3.ja.md) · 管理用の1番を確保してから設定してください。

## PoE

**ネットワーク → PoE** で状態を確認し、ポートごとに給電を切り替えられます。画面での操作は即時変更です。次回起動時も停止するには、対象ポートの既存の `config device` に `option pse '0'` を保存します。以下は15番の定義がまだない場合の `/etc/config/network` の例です。

```uci
config device
    option name 'lan15'
    option pse '0'
```

起動時は保存した停止設定を給電枠の復元前に適用します。GS316EPは181Wから7Wを確保して174W、GS316EPPは231Wから7Wを確保して224Wを報告する設計です。

今回の更新試験はGS316EPで実施しました。GS316EPPはファイルと機種設定を検査しました。今回のビルドでは純正からの導入、純正復帰、EPP実機は未検証です。

[9.0.4.0 の資料](legacy/9.0.4.0/README.ja.md)
