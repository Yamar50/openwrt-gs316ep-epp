'use strict';
'require view';
'require rpc';
'require poll';
'require ui';
'require dom';

var getStatus = rpc.declare({ object: 'gs750e.l3', method: 'status', expect: { '': {} } });
var configure = rpc.declare({ object: 'gs750e.l3', method: 'configure',
    params: ['enabled', 'max_hosts', 'interfaces', 'revision'], expect: { '': {} } });

function cell(value) { return E('td', { 'class': 'td' }, value == null ? '—' : String(value)); }
function table(headers, rows, empty) {
    return E('div', { 'style': 'overflow-x:auto' }, [E('table', { 'class': 'table' }, [
        E('tr', { 'class': 'tr table-titles' }, headers.map(function(h) { return E('th', { 'class': 'th' }, h); }))
    ].concat(rows.length ? rows.map(function(row) {
        return E('tr', { 'class': 'tr' }, row.map(cell));
    }) : [E('tr', { 'class': 'tr' }, [E('td', { 'class': 'td', colspan: headers.length }, empty)])]))]);
}

return view.extend({
    load: function() { return getStatus(); },

    updateState: function(data) {
        this.latest = data;
        var hw = data.hardware || {}, rows = hw.rows || [];
        var counts = { offloaded: 0, cpu: 0, unresolved: 0 };
        rows.forEach(function(r) { counts[r.state] = (counts[r.state] || 0) + 1; });
        var svc = data.service || {};
        var statusText = !data.config.enabled ? '無効' : svc.running ? '稼働中' : '有効設定・サービス停止中';
        var content = [
            E('h3', {}, '現在の状態'),
            table(['L3自動登録', '起動サービス登録', 'IPv4転送', 'IPv6転送'], [[
                statusText, svc.autostart ? '有効' : '無効',
                data.forwarding.ipv4 ? '有効' : '無効', data.forwarding.ipv6 ? '有効' : '無効'
            ]]),
            E('p', {}, '取得時刻: ' + new Date(data.sampled_at * 1000).toLocaleString() + '（10秒ごとに更新）')
        ];
        if (!hw.available || hw.error)
            content.push(E('p', { 'class': 'alert-message warning' }, hw.error || 'ASIC状態は取得できていません。'));
        content.push(E('p', {}, 'ASIC登録 ' + counts.offloaded + '件 ／ CPUへ転送 ' + counts.cpu + '件 ／ 未解決 ' + counts.unresolved + '件'));
        if (data.config.enabled && !svc.running)
            content.push(E('p', { 'class': 'alert-message warning' }, '有効設定ですがサービスの稼働は確認できていません。対象VLANとシステムログを確認してください。'));
        content.push(E('h3', {}, 'ASIC経路表'));
        content.push(E('p', {}, '「ASIC登録済み」はドライバーのハードウェア経路表で確認した状態です。パケット数の増加が、その経路を使った転送の手がかりになります。カウンターは32ビットで、経路の作り直しでもリセットされます。'));
        content.push(table(['宛先', '処理', '出力ポート', 'VLAN', '宛先MAC', 'パケット数', 'PIE'], rows.map(function(r) {
            var states = { offloaded: 'ASIC登録済み', cpu: 'CPUへ転送', unresolved: '未解決' };
            var port = r.port == null ? null : r.port < 50 ? String(r.port + 1) + '番' : 'ASIC ' + r.port;
            return [r.destination, states[r.state] || '不明', port, r.vlan,
                r.gateway_mac == '-' ? null : r.gateway_mac, r.packets, r.pie];
        }), hw.available ? '経路はありません。' : '経路表を取得できません。'));
        content.push(E('h3', {}, 'VLANインターフェース'));
        content.push(table(['デバイス', 'VLAN', '状態', 'IPアドレス', '対象に設定済み'], (data.devices || []).map(function(d) {
            return [d.name, d.vlan, d.up ? 'UP' : 'DOWN', d.addresses.join(', ') || '未設定', data.config.interfaces.indexOf(d.name) >= 0 ? '対象' : '対象外'];
        }), 'VLANデバイスはありません。'));
        dom.content(this.statusNode, content);
    },

    reload: function() {
        return getStatus().then(L.bind(function(data) {
            this.updateState(data);
        }, this)).catch(L.bind(function(error) {
            dom.content(this.statusNode, E('p', { 'class': 'alert-message warning' }, '状態取得に失敗しました。前回の状態を現在値として表示しません。' + error.message));
        }, this));
    },

    applySettings: function() {
        var enabled = this.enabledInput.checked, max = Number(this.limitInput.value);
        var interfaces = Array.from(this.interfaceInput.selectedOptions).map(function(o) { return o.value; });
        if (!Number.isInteger(max) || max < 1 || max > 256) {
            ui.addNotification(null, E('p', {}, 'ホスト経路数の上限は1～256です。'), 'error');
            return;
        }
        if (enabled && !interfaces.length) {
            ui.addNotification(null, E('p', {}, '対象VLANを選択してください。'), 'error');
            return;
        }
        this.saveButton.disabled = true;
        return configure(enabled, max, interfaces, this.revision).then(L.bind(function(result) {
            if (result.config) this.revision = result.config.revision;
            if (!result.ok) throw new Error(result.error || '保存に失敗しました。');
            ui.addNotification(null, E('p', {}, '設定を保存し、L3自動登録サービスの適用を要求しました。現在の状態で稼働を確認できます。'), 'info');
            return this.reload();
        }, this)).catch(function(error) {
            ui.addNotification(null, E('p', {}, error.message), 'error');
        }).finally(L.bind(function() { this.saveButton.disabled = !L.hasViewPermission(); }, this));
    },

    render: function(data) {
        if (!data.config) throw new Error('ASIC L3 RPCから設定を取得できません。');
        this.revision = data.config.revision;
        this.statusNode = E('div');
        this.enabledInput = E('input', { type: 'checkbox', id: 'gs-l3-enabled' });
        this.enabledInput.checked = data.config.enabled;
        this.limitInput = E('input', { type: 'number', id: 'gs-l3-limit', min: 1, max: 256, value: data.config.max_hosts });
        var devices = (data.devices || []).map(function(d) { return d.name; });
        data.config.interfaces.forEach(function(name) { if (devices.indexOf(name) < 0) devices.push(name); });
        this.interfaceInput = E('select', { multiple: true, id: 'gs-l3-interfaces', size: Math.min(8, Math.max(3, devices.length)) }, devices.map(function(name) {
            var option = E('option', { value: name }, name);
            option.selected = data.config.interfaces.indexOf(name) >= 0;
            return option;
        }));
        this.saveButton = E('button', { 'class': 'cbi-button cbi-button-apply', click: ui.createHandlerFn(this, 'applySettings') }, '保存して適用');
        if (!L.hasViewPermission()) {
            this.enabledInput.disabled = this.limitInput.disabled = this.interfaceInput.disabled = this.saveButton.disabled = true;
        }
        function field(label, id, control, note) {
            return E('div', { 'class': 'cbi-value' }, [E('label', { 'class': 'cbi-value-title', 'for': id }, label),
                E('div', { 'class': 'cbi-value-field' }, [control, note ? E('div', { 'class': 'cbi-value-description' }, note) : ''])]);
        }
        var node = E('div', {}, [
            E('h2', {}, 'ASIC L3ルーティング'),
            E('p', {}, '直接接続したVLANのIPv4・IPv6ユニキャストを対象に、ARP/NDで学習した端末の経路をASICへ自動登録します。'),
            E('p', {}, [E('a', { href: L.url('admin/network/network') }, 'VLANのIPアドレスを設定'), ' ／ ',
                E('a', { href: L.url('admin/network/switch-vlan') }, 'ポートとVLANを設定')]),
            E('div', { 'class': 'cbi-section' }, [E('h3', {}, '自動登録の設定'),
                E('p', { 'class': 'alert-message warning' }, 'ASIC転送はCPUのファイアウォールを通りません。相互通信を許可するVLANだけを選択してください。NAT・ポリシールーティング・VLAN間マルチキャストは対象外です。'),
                field('自動登録を有効にする', 'gs-l3-enabled', this.enabledInput),
                field('対象VLAN', 'gs-l3-interfaces', this.interfaceInput, '複数選択できます。VLANのIPと端末側のゲートウェイを設定して利用します。'),
                field('ホスト経路数の上限', 'gs-l3-limit', this.limitInput, 'IPv4とIPv6の合計。上限を超えた端末は通常のソフトウェア経路を使います。'),
                E('div', { 'class': 'cbi-page-actions' }, [this.saveButton])]),
            E('div', { 'class': 'cbi-section' }, [this.statusNode])
        ]);
        this.updateState(data);
        poll.add(L.bind(this.reload, this), 10);
        return node;
    },
    handleSaveApply: null,
    handleSave: null,
    handleReset: null
});
