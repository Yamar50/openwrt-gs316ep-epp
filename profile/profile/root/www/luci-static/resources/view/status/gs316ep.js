'use strict';
'require view';
'require rpc';
'require poll';
'require dom';
'require ui';
const setPse = rpc.declare({ object:'gs316ep.power',method:'apply',params:['port','action','state','confirm'],reject:true });
let busy = false;
function powerControl(p, c) {
    if (!c || p < 1 || p > 15) return '—';
    const wanted = !c.enabled;
    const name = p === 5 || p === 15 ? 'ポート ' + p : 'PoE チャンネル ' + p;
    const verb = wanted ? '有効にする' : '無効にする';
    const btn = E('button', { 'class':'btn cbi-button ' + (wanted?'cbi-button-apply':'cbi-button-reset'),
        'type':'button', 'click': async function(ev) {
            ev.preventDefault();
            if (busy) return;
            const note = ((p === 5 || p === 15) ? '' : '前面の番号との対応は未確認です。') +
                (wanted ? '対応機器を検出すると給電します。' : '給電中の機器は電源が切れます。');
            if (!window.confirm(name + '（'+(c.power/1000).toFixed(1)+' W）のPoEを' + verb + '操作を実行しますか？ ' + note)) return;
            busy = true;
            const el = ev.currentTarget;
            el.disabled = true;
            try {
                const result = await setPse(p, wanted?'enable':'disable',c.state,true);
                if (!result.ok) throw new Error('readback');
                ui.addNotification(null,E('p',{},name + ' のPoE設定を変更し、機器から読み戻しました。'),'info');
                const data = await status();
                const box = document.getElementById('ep1-panel');
                if (box) dom.content(box,renderPanel(data));
            } catch (_) {
                ui.addNotification(null,E('p',{},name + ' の結果を確認できません。再操作の前に状態を読み直してください。'),'warning');
            } finally { el.disabled = false; busy = false; }
        }}, verb);
    return btn;
}

const hardware = rpc.declare({ object:'gs316ep.status',method:'get',reject:true });
const topology = rpc.declare({ object:'gs316ep.portstp',method:'get',reject:true });
async function status() {
    const [hw,t]=await Promise.all([hardware(),topology().catch(()=>null)]);
    return Object.assign({},hw,{spanning:t?.spanning || null});
}
function poeLabel(channel) {
    if (!channel) return '—';
    const labels = ['無効', '検出中', '給電中', '試験中', '給電異常 (Fault)', 'その他の給電異常', '給電要求中'];
    const state = channel.state;
    const text = labels[state] || '不明';
    if (state !== 2 && state !== 4 && state !== 5) return text;
    const color = state === 2 ? '#16a34a' : '#facc15';
    return E('span', {style:'white-space:nowrap'}, [
        E('span', {'aria-hidden':'true', style:'display:inline-block;width:.72em;height:.72em;border-radius:50%;border:1px solid #0004;margin-right:.45em;background:'+color}),
        text
    ]);
}
function lagLabel(b) {
    const prefix = [b.name, b.mode, b.members].join('　');
    if (!b.status || !/^802\.3ad/.test(b.mode)) return prefix;
    const rows = b.status.split(/^Slave Interface: /m).slice(1);
    if (!rows.length) return prefix;
    const active = rows.filter(row => {
        const states = Array.from(row.matchAll(/^\s*port state: (\d+)/gm), m => Number(m[1]));
        return /^MII Status: up$/m.test(row) && states.length === 2 &&
            states.every(f => (f & 0xfc) === 0x3c);
    });
    return prefix+'　送受信可能 '+active.length+' / '+rows.length+'本';
}
const routeStates = {
    disabled:'無効', startup:'開始待ち', learning:'通信の学習待ち', active:'ASIC に登録済み',
    link:'リンクまたは VLAN の準備待ち', firewall:'ファイアウォール構成が変わったため停止',
    policy:'ルーティングポリシーの変更で停止', network:'IPv4 転送が無効',
    expired:'監視プロセスの応答待ち', route:'対応する経路なし', arp:'ARP の解決待ち',
    port:'対象ポートの転送条件を確認中', fdb:'MAC アドレスの学習待ち', busy:'他の機能がテーブルを使用中',
    io:'ASIC の書き込みまたは照合エラー', restore:'復元未確認。配線を変更せずログを確認してください。',
    unavailable:'ドライバーの状態を取得できません'
};
function routingPanel(r) {
    const panel = E('div',{class:'cbi-section'},[E('h3',{},'IPv4 ハードウェア転送')]);
    if (!r || r.state==='unavailable')
        return E('div',{class:'alert-message warning'},routeStates.unavailable);
    const btn = E('a',{class:'btn cbi-button',href:L.url('admin/network/gs316ep-l3')},'IPv4・IPv6のルーティング設定');
    const uncertain=r.state==='restore';
    const actual=uncertain ? '要確認' : r.active+' / '+r.capacity+' 件';
    panel.appendChild(E('p',{},['自動登録 '+(r.enabled?'有効':'無効')+'　'+(routeStates[r.state]||r.state)+'　',btn]));
    panel.appendChild(E('p',{},'登録中 '+actual+'　転送先 '+r.hops+' 件　学習候補 '+r.learned+' 件'));
    panel.appendChild(E('p',{},'対象 VLAN　'+(r.vlans && r.vlans.length ? r.vlans.join('・') : 'なし')));
    panel.appendChild(E('p',{},'Linux 経由の VLAN 間転送（累計）　'+(r.cpu == null ? '—' : r.cpu+' パケット')));
    panel.appendChild(E('p',{},'更新 '+r.updates+' 回　撤去 '+r.withdrawn+' 回　登録失敗 '+r.failures+' 回　上限超過 '+r.overflow+' 回'));
    if (r.error) panel.appendChild(E('p',{class:'alert-message warning'},'最近のエラー '+r.error));
    panel.appendChild(E('p',{class:'cbi-section-descr'},'対象VLANはASIC制御プログラムの登録条件を満たすものに限られます。ブリッジの追加だけでは対象になりません。最初の通信と対象外の経路は Linux が処理します。登録数は ASIC の実転送パケット数を示すものではありません。'));
    if (r.rules.length) {
        const rows=[E('tr',{class:'tr table-titles'},['VLAN','ポート','送信元','宛先','プロトコル','次ホップ'].map(x=>E('th',{class:'th'},x)))];
        for (const x of r.rules) rows.push(E('tr',{class:'tr'},[
            x.input+' → '+x.output,x.ingress+' → '+x.egress,x.src,x.dst,({1:'ICMP',6:'TCP',17:'UDP'})[x.proto],
            x.via===x.dst?'直接接続':x.via].map(v=>E('td',{class:'td'},v))));
        panel.appendChild(E('table',{class:'table'},rows));
    }
    return panel;
}

function portLink(p) {
    if (p.link == null) return '取得不可';
    const label = p.link ? '接続中' : '未接続';
    return p.link_source === 'asic' ? label + '（試験中・ASIC）' : label;
}

function ipv4Summary(d) {
    if (!d.forwarding4) return '無効';
    const r = d.routing;
    if (!r || r.state === 'unavailable') return '有効（ASIC 状態不明）';
    if (r.state === 'restore') return '有効（ASIC 復元要確認）';
    if (r.active > 0) return '有効（ASIC 登録 ' + r.active + ' 件、その他は Linux）';
    return '有効（Linux）　' + (routeStates[r.state] || r.state);
}

function spanningPanel(s) {
    const title = E('h3',{},'RSTP とループ防止');
    const rows = [title,E('p',{},[
        E('a',{href:L.url('admin','network','gs316ep-rstp')},'ブリッジの設定'),'　',
        E('a',{href:L.url('admin','network','gs316ep-rstp-ports')},'ポート・LAGの設定')])];
    if (!s || !s.bridges) return E('div',{},[title,E('p',{},'状態を取得できません')]);
    const roles = ['無効','ルート','指定','代替','予備','マスター'];
    const states = ['無効','待機','学習中','転送','遮断'];
    const hw = ['無効','遮断','学習中','転送'];
    if(!s.bridges.length)rows.push(E('p',{},'稼働中のブリッジがありません。'));
    s.bridges.forEach(b => {
        const live = s.fresh && b.mode === '2' && b.active;
        const label = b.mode === '1' ? 'STP（カーネル）' : b.mode === '0' ? '無効' :
            !live ? '状態を確認できません' : b.proto === 2 ? 'RSTP' : b.proto === 0 ? 'STP' : 'MSTP';
        rows.push(E('h4',{},b.name + '　' + label));
        if (!live) return;
        rows.push(E('p',{},'ルート ID　'+b.root + (b.id===b.root ? '（自機）' : '') +
            '　自機 ID　'+b.id+'　構成変更 '+b.changes+' 回'));
        const table=E('table',{class:'table'},[E('tr',{class:'tr table-titles'},
            ['ポート','役割','Linux','ASIC','動作','BPDU 受信 / 送信'].map(c=>E('th',{class:'th'},c)))]);
        b.ports.slice().sort((x,y)=>x.name.localeCompare(y.name,'en',{numeric:true})).forEach(p=>{
            const badge = p.state === '0' ? '—' : (p.rapid ? 'RSTP' : 'STP') + (p.edge?'・エッジ':'') + (p.p2p?'・P2P':'');
            table.appendChild(E('tr',{class:'tr'},[p.name,p.participating===false?'不参加':roles[p.role]||'—',states[p.state]||'—',
                p.asic==null?'取得不可':hw[p.asic]+(p.equal===false?'（状態不一致）':''),badge,p.rx+' / '+p.tx]
                .map(v=>E('td',{class:'td'},v))));
        });
        rows.push(table);
    });
    if (s.revoked!=null) rows.push(E('p',{},'ポート遮断に伴う IPv4 ASIC 転送の停止 '+s.revoked+' 回　エラー '+s.errors+' 件'));
    return E('div',{class:'cbi-section'},rows);
}

function renderPanel(d) {
    const pd = d.poe;
    const watts = mW => (mW / 1000).toFixed(1) + ' W';
    const info = [
        ['SFP 16', '1000BASE-X　モジュール情報の取得は未対応'],
        ['LACP', d.bonds.length ? d.bonds.map(lagLabel).join(' / ') : '未構成'],
        ['ASIC の LAG マスク', d.lags.map(l => l.group + ' ' + l.bits).join(' / ') || '有効なマスクなし'],
        ['IPv4 転送', ipv4Summary(d)],
        ['IPv6 転送', d.forwarding6 ? '有効（Linux）' : '無効'],
        ['PoE 使用量 / 上限', pd ? watts(pd.total) + ' / ' + watts(pd.budget) : '取得できませんでした']
    ];
    const t = E('table', {class:'table'}, [E('tr',{class:'tr table-titles'}, ['ポート','リンク','速度','全二重','受信エラー','送信エラー','PoE 状態','電流','電力','PoE 操作'].map(v => E('th',{class:'th'},v)))]);
    d.ports.forEach(function(p,i) {
        const channel = pd && pd.ports[i];
        t.appendChild(E('tr',{class:'tr'},[i === 15 ? '16　SFP' : String(i+1),portLink(p),
            p.speed && Number(p.speed)>0 ? p.speed+' Mbps':'—',
            p.link && p.duplex === 'full' ? 'はい' : p.link && p.duplex === 'half' ? 'いいえ' : '—',
            p.rx_errors == null ? '—' : p.rx_errors,p.tx_errors == null ? '—' : p.tx_errors,
            poeLabel(channel),channel ? channel.current+' mA' : '—',channel ? watts(channel.power) : '—',powerControl(i+1,channel)].map(v => E('td',{class:'td'},v))));
    });
    return E('div',{},[E('p',{},d.build+'　'+new Date().toLocaleTimeString()), ...info.map(row => E('div',{class:'cbi-value'},[E('strong',{class:'cbi-value-title'},row[0]),E('div',{class:'cbi-value-field'},row[1])])), t,
        routingPanel(d.routing), spanningPanel(d.spanning),
        ...d.bonds.map(b => E('details',{},[E('summary',{},b.name+' の詳細'),E('pre',{},b.status)])),
        E('details',{},[E('summary',{},'802.1Q VLAN'),E('pre',{},d.vlans || '')])]);
}
return view.extend({
    load: function() { return status(); },
    render: function(d) {
        const box = E('div',{id:'ep1-panel'},[renderPanel(d)]);
        poll.add(function() { if (!busy) return status().then(s => { if (!busy) dom.content(box,renderPanel(s)); }); },5);
        return E('div',{},[E('h2',{},'GS316EP/EPP スイッチ状態'),E('a',{href:L.url('admin/network/gs316ep-poe')},'PoE管理を開く'),E('p',{},'緑は給電中、黄は給電異常です。PoEは制御チップ順で表示し、5番と15番は実配線で確認済みです。切り替えは即時反映されます。起動時の自動再設定は行いません。'),box]);
    },
    handleSaveApply:null,handleSave:null,handleReset:null
});
