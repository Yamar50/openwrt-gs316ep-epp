// SPDX-License-Identifier: MIT
'use strict';
'require view';
'require ui';
'require rpc';

function method(name, params) {
    return rpc.declare({object:'gs316ep.maintenance', method:name, params:params, nobatch:true, expect:{'':{}}});
}
const version = method('version', []);
const inspect = method('inspect', ['mode', 'sha']);
const cancel = method('cancel', ['token']);
const commit = method('commit', ['token', 'mode', 'confirm']);
const errors = {
    stale:'確認の有効期限が切れたか、別の操作が始まりました。ファイルを選び直してください。',
    busy:'ほかの更新処理が進行中です。再実行せず、状態を確認してください。',
    image:'選んだ操作とファイルが一致しないか、対応する新しいバージョンではありません。',
    signature:'更新ファイルの署名または純正ファイルのSHA-256が一致しません。',
    upload:'アップロードしたファイルを確認できません。ファイルを選び直してください。',
    device:'機種または現在のバージョンを確認できません。',
    preflight:'本体の事前検査に失敗しました。未適用の設定、管理接続、空きメモリと起動状態を確認してください。',
    metadata:'更新ファイルを準備できません。メモリの空きを確認してください。',
    sysupgrade:'システムの事前検査に失敗しました。書き込みは行っていません。'
};
function errorMessage(e) {
    ui.hideModal();
    ui.addNotification(null,E('p',{},errors[e.result] || e.message || '処理結果を確認できません。電源を切らず、本体の状態を確認してください。'));
}
function confirmImage(mode, file, info) {
    const stock = mode === 'stock';
    const check = E('input',{type:'checkbox'});
    const proceed = E('button',{class:'btn cbi-button-negative',disabled:true},stock ? '純正に戻して再起動' : '更新して再起動');
    const back = E('button',{class:'btn'},'キャンセル');
    back.onclick = () => { ui.hideModal(); cancel(info.token).catch(errorMessage); };
    check.onchange = () => { proceed.disabled = !check.checked; };
    proceed.onclick = async () => {
        if (proceed.disabled || !check.checked) return;
        proceed.disabled = back.disabled = check.disabled = true;
        ui.showModal('最終確認中',[E('p',{class:'spinning'},'本体とファイルを再確認しています。電源を切らないでください。')]);
        try {
            const r = await commit(info.token, mode, true);
            if (!r.ok || r.result !== 'queued') throw r;
            ui.showModal('更新を受け付けました',[
                E('p',{},'通信とPoE給電が中断することがあります。電源を切らず、再起動をお待ちください。'),
                E('p',{},stock ? '以前の純正管理IPを確認し、純正画面でバージョンを確認してください。' :
                  '再起動後に管理画面を開き直し、バージョンと設定を確認してください。')
            ]);
        } catch(e) { errorMessage(e); }
    };
    ui.showModal(stock ? 'NETGEAR純正ファームウェアへの復旧' : 'OpenWrtのアップグレード',[
        E('p',{},info.model+'　'+info.source+' → '+info.target),
        E('p',{},file.name), E('p',{style:'overflow-wrap:anywhere'},'SHA-256　'+info.sha),
        E('p',{},stock ? 'OpenWrtの設定とログイン情報を消去します。純正の設定領域は初期化しません。' :
          'OpenWrtの設定を保持して更新します。'),
        E('p',{},'再起動に伴い、通信とPoE給電が中断することがあります。'),
        E('label',{},[check,' 設定をバックアップし、対象機種とバージョンを確認しました。']),
        E('div',{class:'right'},[back,' ',proceed])
    ]);
}
async function upload(mode) {
    try {
        const file = await ui.uploadFile('/tmp/gs316-upload.bin');
        if (!/^[0-9a-f]{64}$/.test(file.sha256sum || '')) throw {result:'upload'};
        ui.showModal('ファイルを検査中',[E('p',{class:'spinning'},'ファイルと本体の互換性を確認しています。')]);
        const info = await inspect(mode,file.sha256sum);
        if (!info.ok || info.result !== 'checked' || info.sha !== file.sha256sum) throw info;
        confirmImage(mode,file,info);
    } catch(e) { errorMessage(e); }
}
return view.extend({
    load:()=>version(),
    render(data) {
        const panel = (mode, title, desc, label) => E('div',{class:'cbi-section'},[
            E('h3',{},title), E('p',{},desc),
            E('button',{class:'btn cbi-button-action',disabled:!L.hasViewPermission() || null, click:()=>upload(mode)}, label)
        ]);
        return E('div',{},[
            E('h2',{},'ファームウェア更新・純正復旧'),
            E('p',{},'GS316EP/EPP　現在のバージョン　'+(data.version || '取得できません')),
            E('p',{},[E('a',{href:L.url('admin/system/flash')},'設定のバックアップ'),
                'をPCに保存し、管理用のケーブル1本だけを残してください。']),
            panel('upgrade','OpenWrtを更新','このプロジェクトの署名付き更新用 .bin を選びます。設定は保持されます。','更新ファイルを選択'),
            panel('stock','NETGEAR純正に戻す','純正ファームウェアは同梱していません。NETGEARのサイトからご自身で2.0.0.5をダウンロードし、ZIP内の -runtime.image を選びます。OpenWrtの設定は消去されます。','純正ファイルを選択')
        ]);
    },
    handleSaveApply:null, handleSave:null, handleReset:null
});
