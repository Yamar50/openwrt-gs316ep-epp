# ustpd AutoEdge r1

[English](USTPD.md) · [ustpd-autoedge-r1.tar.gz](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/ustpd-autoedge-r1.tar.gz) · [SHA-256](https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0/ustpd-autoedge-r1.tar.gz.sha256)

```text
405c04a25f5ebf67feadf403bce4e16fc8473f80716f4bcb45eb843be37f9541  ustpd-autoedge-r1.tar.gz
```

冗長構成でスイッチ間の回線が復帰したとき、RSTP が一時的に端末用ポートと判定することがあります。このキットでは、指定したポートの自動判定を `ubus` から一時停止できます。導入しただけではポートの動作は変わりません。常に自動判定を止める場合は、既存の LuCI でポート種別を「スイッチ間」に設定できます。

GS750E-L3 1.1.0 と GS316EP / GS316EPP 9.1.0.0 が対象です。配布ページ記載の SHA-256 を照合してから使います。通信が一時停止するため、管理経路を確保し、冗長経路を切り離して保守時間に作業してください。

GS316EP と GS750E では試験用ファームウェアに合わせて対象一覧だけを変更し、再起動前の切り戻しと、再インストール後の再起動・経路切り替えを確認しました。GS316EPP は公開版のファイルとの照合のみです。

この更新では `/sbin/ustpd` だけを交換し、設定を保持します。再起動までは旧版が動作します。別のファームウェアにはこのバイナリを引き継がないでください。

## 更新手順

1. 管理用 PC で次の2ファイルを同じ作業ディレクトリにダウンロードして検証します。Linux では `shasum -a 256` を `sha256sum` に置き換えられます。エラーが出た場合は先へ進まないでください。

```sh
url=https://github.com/Yamar50/openwrt-gs316ep-epp/releases/download/v9.1.0.0
curl -fLO "$url/ustpd-autoedge-r1.tar.gz" &&
curl -fLO "$url/ustpd-autoedge-r1.tar.gz.sha256" &&
shasum -a 256 -c ustpd-autoedge-r1.tar.gz.sha256
```

2. 例の `192.168.1.1` を管理 IP に置き換えて転送し、SSH 接続します。

```sh
scp -O ustpd-autoedge-r1.tar.gz root@192.168.1.1:/tmp/ &&
ssh root@192.168.1.1
```

3. スイッチ上で実行します。対応機種、ROM のバージョン、元の実行ファイル、更新先の空き容量を確認し、検証済みの実行ファイルを同じディレクトリ内で置き換えます。設定をバックアップしてから作業してください。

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

4. `Staged install` を確認したら、保守時間内に `sync && reboot` を実行します。再接続後は手順2を繰り返し、次のコマンドで稼働中の版を照合します。`Running updated, ubus OK` が表示され、RSTP のポートの役割が想定どおりであることを確認しながら、冗長経路を1本ずつ戻します。

```sh
cd /tmp &&
mkdir -p ustp-check &&
cd ustp-check &&
tar xzf /tmp/ustpd-autoedge-r1.tar.gz &&
cd ustpd-autoedge-r1 &&
sha256sum -c SHA256SUMS &&
sh update.sh verify
```

5. 元に戻す場合は、同じキットのディレクトリ内で次を実行します。再起動後は手順2と確認コマンドを繰り返し、`Running original, ubus OK` を確認します。

```sh
sh update.sh rollback && sync && reboot
```

## 自動エッジ判定を一時的に止める

RSTP に参加し「自動判定」に設定したポートで使います。以下は switch に lag1 が所属する例です。LACP では束ねた論理ポートを指定します。

```sh
ubus call ustp get_port_status '{"bridge":"switch","port":"lag1"}'
ubus call ustp set_port_config '{"bridge":"switch","port":"lag1","auto_edge_port":false}'
ubus call ustp get_port_status '{"bridge":"switch","port":"lag1"}'
```

true で自動判定に戻ります。ポートの作り直しや ustpd の再起動で一時指定は解除されます。常に無効にする場合は LuCI の RSTP ポート設定で「スイッチ間」を選びます。役割を明示したポートや不参加のポートへの一時指定は拒否します。保存済みのポート種別・コスト・優先度・参加設定は変更しません。

## 再ビルド

src にデーモンのソース一式を収録しています。OpenWrt ustp 1be05eb1 に公開版の保存設定、状態表示、FDB 消去処理、[openwrt/ustp #11](https://github.com/openwrt/ustp/pull/11) の ubus 操作と保存設定との連携を加えました。どちらかのリリースのソース一式でパッケージのビルドまで済ませ、Linux 側で STAGING_DIR に build/ep/staging_dir の絶対パスを設定し、`sh build.sh` を実行します。成果物は ustpd.rebuilt です。更新スクリプトは配布バイナリの SHA-256 を照合します。ツールチェーンが異なるとハッシュが変わる場合があります。

LICENSE、NOTICE、各ソースファイルの表示を保持してください。開発に OpenAI Codex を使用しました。
