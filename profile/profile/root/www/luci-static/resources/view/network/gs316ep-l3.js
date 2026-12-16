'use strict';
'require view';
'require rpc';
'require poll';
'require dom';
'require ui';

const status = rpc.declare({object:'gs316ep.l3',method:'status',reject:true});
const configure = rpc.declare({object:'gs316ep.l3',method:'configure',
    params:['mode4','limit','targets','revision','mode6'],reject:true});
const states = {
    link:'リンクまたはVLANの準備待ち', learning:'通信の学習待ち', active:'ASIC転送中',
    disabled:'自動登録は無効', startup:'開始待ち', firewall:'許可条件または対象VLANが不一致',
    policy:'ルーティングポリシーを確認してください', network:'IPv4転送は無効',
    expired:'監視サービスの応答待ち', route:'対応する経路がありません',
    arp:'ARPの解決待ち', port:'転送ポートの確認中', fdb:'MACアドレスの学習待ち',
    busy:'転送テーブルを他の機能が使用中', io:'ASICの書き込み・照合エラー',
    restore:'復元未確認。配線を変えずにログを確認してください'
};
function txt(s) { return document.createTextNode(String(s)); }
function table(head,rows,empty) {
    const th=head.map(h=>E('th',{scope:'col'},txt(h)));
    return E('div',{class:'sheet',tabindex:'0'},[E('table',{},[
        E('thead',{},[E('tr',{},th)]),
        E('tbody',{},rows.length?rows.map(row=>E('tr',{},row.map(c=>E('td',{},txt(c))))):
            [E('tr',{},[E('td',{colspan:head.length,class:'empty'},txt(empty))])])
    ])]);
}
function warn(s) { return E('p',{class:'alert-message warning'},txt(s)); }
function button(label,fn,cls) { return E('button',{type:'button',class:'cbi-button '+(cls||''),click:fn},label); }
function ipv6(v) {
    if (!v) return [warn('IPv6の状態を取得できません。')];
    const active=v.verified && v.state==='active' && v.rules.length>0;
    const item=v.state==='error'?'照合エラー':({absent:'未導入',ready:'試験待ち',restored:'解除済み',active:'登録中',disabled:'無効',learning:'学習待ち',policy:'許可条件外',network:'転送無効',busy:'使用中',link:'リンク待ち',expired:'更新待ち',neighbor:'近隣端末の確認待ち',fdb:'MAC学習待ち',port:'ポート条件外',firewall:'許可条件外',startup:'起動中',io:'読出しエラー',restore:'復元エラー'})[v.state]||'未確認';
    const fields=[['Linux IPv6転送',v.forwarding?'有効':'無効'],['ASIC登録済み',active?v.rules.length+' 件':v.state==='error'?'未確認':'0 件'],
        ['登録方式',({trial:'一時試験',auto:'自動登録',none:'未導入'})[v.mode]||'未確認'],['CPU転送パケット',v.cpu??'—']];
    const rows=active?v.rules.map(r=>[
        r.tagged?r.src+'/128':'—',r.dst+'/128',({58:'ICMPv6',6:'TCP',17:'UDP'})[r.proto],r.sport||r.dport?(r.sport||'任意')+' → '+(r.dport||'任意'):'—',r.input+' → '+r.output,r.ingress+' → '+r.egress,
        v.mode==='trial'?'—':r.tagged?'タグ付き':'タグなし',r.mac,r.tagged?r.pie+' + '+r.peer:r.pie]):[];
    const out=[E('div',{class:'strip'},[E('strong',{class:active?'mark':''},txt('IPv6 ASIC　'+item)),
        E('small',{},txt('取得 '+new Date().toLocaleTimeString()+'　10秒ごとに更新'))]),
        E('div',{class:'metrics'},fields.map(([label,value])=>E('div',{},[E('span',{},txt(label)),E('b',{},txt(value))]))),
        E('h3',{},'IPv6 ハードウェア(ASIC)経路表'),
        table(['送信元','宛先','通信','L4ポート','VLAN','物理ポート','接続','転送先MAC','PIE'],rows,v.state==='error'?'読み戻しに失敗しました。':'登録済みのIPv6ルールはありません。'),
        E('p',{class:'muted'},'VLAN・物理ポートは入力 → 出力、L4ポートは送信元 → 宛先の順です。ASICで照合できたルールだけを表示します。'),
        E('h3',{},'IPv6 ソフトウェア経路表'),
        table(['宛先','次ホップ','デバイス','メトリック'],v.routes.map(r=>[r.prefix,r.via||'直接接続',r.device,r.metric??'—']),v.available?'該当するIPv6経路はありません。':'経路を取得できません。'),
        E('p',{class:'muted'},'メインテーブルのユニキャスト経路を表示します。リンクローカルは除外しています。CPU転送パケットはLinux全体の累計です。')];
    if(v.mode==='auto') out.push(E('p',{class:'muted'},'相互通信を許可したVLAN間で、異なる物理ポートがどちらもタグ付き（802.1Q）またはどちらもタグなし専用の場合に高速転送します。タグ付きは入力VLANと送信元も照合し、PIEの2行で登録枠を1件使います。タグなしは送信元を照合しません。送信元を制限する場合はソフトウェア転送を選んでください。'));
    if(v.truncated) out.push(warn('先頭128件を表示しています。'));
    if(v.mode==='trial') out.push(E('p',{class:'muted'},'一時試験のルールは試験終了時に自動で解除されます。'));
    return out;
}

function stats(d) {
    const v=d.config, ok=d.verified, pending=d.active && !ok;
    const summary=[
        ['自動登録',v.enabled?'有効':'無効'],
        ['ASIC登録済み',pending?'照合待ち':d.active+' / '+v.limit],
        ['次ホップ',pending?'—':d.hops+' 件'],
        ['監視サービス',d.running?'稼働中':'停止中']
    ];
    let note=!v.enabled && !d.active?states.disabled:!d.running?'監視サービス停止中':
        pending?'転送テーブルの照合待ち':(states[d.state]||'状態を確認できません');
    const devices=d.devices.map(x=>[x.name,x.bridge,x.vid,x.up?'UP':'DOWN',x.addresses.join(', ')||'未設定',
        v.targets==='all'||v.targets.split(',').includes(String(x.vid))?'対象':'対象外',
        d.vlans.includes(x.vid)?'許可中':'—']);
    const rules=d.rules.map(r=>[r.dst,ok?'ASIC登録済み':'未確認',r.src,({1:'ICMP',6:'TCP',17:'UDP'})[r.proto],
        r.input+' → '+r.output,r.ingress+' → '+r.egress,r.dst===r.via?'直接接続':r.via,r.mac||'—',r.pie??'—']);
    const out=[
        E('div',{class:'strip'},[E('strong',{class:ok?'mark':''},txt(note)),
            E('small',{},txt('取得 '+new Date().toLocaleTimeString()+'　10秒ごとに更新'))]),
        E('div',{class:'metrics'},summary.map(([k,v])=>E('div',{},[E('span',{},txt(k)),E('b',{},txt(v))]))),
        E('p',{class:'muted'},txt('IPv4転送 '+(d.forwarding4?'有効':'無効')+
            '　 監視の自動起動 '+(d.autostart?'有効':'無効')))
    ];
    if (pending || d.error || d.state==='restore') out.push(warn('ASICの読み戻しを確認してください。未確認の行は登録数に含めません。エラーコード '+d.error));
    if ((v.enabled||v.six) && d.policy!=='allow') out.push(warn(states[d.policy]||'許可中のVLANを取得できません。'));
    if (v.enabled && d.policy==='allow' && (!d.applied_limit || d.applied_limit!==v.limit ||
            (v.targets!=='all' && v.targets!==d.vlans.join(','))))
        out.push(warn('設定とドライバーへの反映状況が一致していません。対象VLANと監視サービスを確認してください。'));
    out.push(E('h3',{},'ASIC経路表'),
        table(['宛先','処理','送信元','通信','VLAN','ポート','次ホップ','転送先MAC','PIE'],rules,
            v.enabled?'登録済みの経路はありません。対象VLAN間の通信を検出すると表示します。':'登録済みの経路はありません。'),
        E('p',{class:'muted'},'VLANとポートは入力 → 出力の順です。直接接続では宛先のMAC、経由する場合は次ホップのMACを表示します。'),
        E('h3',{},'VLANインターフェース'),
        table(['デバイス','ブリッジ','VID','リンク','IPv4アドレス','保存設定','ドライバー'],devices,'許可条件を満たすVLANがありません。'),
        E('h3',{},'転送カウンター'),
        table(['学習候補','更新','撤去','登録失敗','上限超過','CPU転送パケット'],[[d.learned,d.updates,d.withdrawn,d.failures,d.overflow,d.cpu]]),
        E('p',{class:'muted'},'次ホップ数・学習候補・更新回数はIPv4とIPv6の合計です。ほかはモジュール起動後の累計です。CPU転送は同じ親のVLAN間をLinuxが転送したIPv4パケットを数えます。経路ごとのASICパケット数は取得できません。'));
    return out;
}
const css='#ep-l3 [hidden]{display:none!important}#ep-l3 .family{display:flex;gap:.5rem;margin:1rem 0}#ep-l3 .family button[aria-pressed=true]{background:#17669c;color:white;border-color:#17669c}#ep-l3 .family button:last-child{margin-left:auto}#ep-l3 .metrics b{overflow-wrap:anywhere}\
#ep-l3{min-width:0;max-width:100%;--line:rgba(127,140,155,.32);--sub:rgba(127,140,155,.08)}\
#ep-l3 section{min-width:0;padding:1rem;border:1px solid var(--line);border-radius:6px;margin:1rem 0}\
#ep-l3 .strip,#ep-l3 .actions,#ep-l3 .options{display:flex;align-items:center;flex-wrap:wrap;gap:.8rem;justify-content:space-between}\
#ep-l3 .metrics{display:grid;grid-template-columns:repeat(4,1fr);gap:.6rem;margin:.8rem 0}\
#ep-l3 .metrics div{padding:.7rem .9rem;border-left:3px solid #4387b8;background:var(--sub)}\
#ep-l3 .metrics b{font-size:1.25em;display:block;margin-top:.25rem}\
#ep-l3 .mark{color:#14815e}#ep-l3 .muted,#ep-l3 small{opacity:.82;font-size:.93em;line-height:1.6}\
#ep-l3 .sheet{overflow-x:auto;margin:.65rem 0}#ep-l3 table{width:100%;border-collapse:collapse;display:table}\
#ep-l3 th,#ep-l3 td{display:table-cell;white-space:nowrap;text-align:left;padding:.6rem;border-bottom:1px solid var(--line)}\
#ep-l3 th{background:var(--sub)}#ep-l3 td.empty{white-space:normal;text-align:center;padding:1.2rem}\
#ep-l3 h3{margin:1.3rem 0 .5rem}#ep-l3 h3:first-child{margin-top:0}\
#ep-l3 label{display:inline-flex;align-items:center;gap:.45rem;cursor:pointer;margin:0;float:none;width:auto}\
#ep-l3 input[type=number]{width:5.4rem;min-width:0}#ep-l3 input[type=checkbox]{margin:0}\
#ep-l3 .options{justify-content:flex-start;margin:.75rem 0}#ep-l3 .vlist label{border:1px solid var(--line);border-radius:4px;padding:.45rem .65rem}\
#ep-l3 .vlist label:has(:checked){background:var(--sub);border-color:#4387b8}\
#ep-l3 .actions{justify-content:flex-end;margin-top:1rem}#ep-l3 p{margin:.5rem 0}\
@media(max-width:760px){#ep-l3 .metrics{grid-template-columns:1fr 1fr}#ep-l3 section{padding:.7rem}#ep-l3 tr{display:table-row}#ep-l3 .metrics div{padding:.55rem}#ep-l3 .actions{justify-content:start}}';
return view.extend({
    load:()=>status().catch(()=>null),
    handleSaveApply:null,handleSave:null,handleReset:null,
    render:function(first) {
        const form=E('section',{}), live=E('section',{}), msg=E('div',{'aria-live':'polite'});
        const six=E('section',{id:'gs6panel'}), four=E('div',{},[live]);
        const b4=button('IPv4',()=>choose(false)), b6=button('IPv6',()=>choose(true));
        function choose(is6) {
            b4.setAttribute('aria-pressed',String(!is6)); b6.setAttribute('aria-pressed',String(is6));
            four.hidden=is6; six.hidden=!is6;
        }
        choose(false);
        const node=E('div',{id:'ep-l3'},[E('style',{},css+'#ep-l3 .modes{display:grid;gap:1rem;grid-template-columns:repeat(2,minmax(0,1fr))}\n#ep-l3 .mode{padding:.85rem 1rem .45rem;background:var(--sub);border-radius:.35rem;min-width:0}\n#ep-l3 .mode label{font-size:1.1rem;font-weight:600}\n#ep-l3 .mode select{display:block;box-sizing:border-box;width:100%;max-width:100%;min-width:0;min-height:2.35rem;margin:.5rem 0 0;font:inherit}\n#ep-l3 .advanced{border-top:1px solid var(--line);margin-top:1rem}\n#ep-l3 .family{flex-wrap:wrap}\n@media(max-width:760px){#ep-l3 .modes{grid-template-columns:minmax(0,1fr);gap:.65rem}#ep-l3 .mode{padding:.65rem}}\n'),
            E('div',{class:'strip'},[E('h2',{},'ASIC L3ルーティング'),
                E('div',{},[E('a',{href:L.url('admin','network','network')},'インターフェース'),'　',
                E('a',{href:L.url('admin','status','gs316ep')},'スイッチ状態')])]),
            form, E('div',{class:'family',role:'group','aria-label':'IPバージョン'},[b4,b6,button('状態を更新',()=>refresh())]),four,six]);
        let orig=null, latest=null, save, busy=false, version=0, editing=false;
        const writable=L.hasViewPermission();
        const notice=(s)=>dom.content(msg,s?[warn(s)]:[]);
function reset(d) {
            orig=d.config; editing=false;
            const labels={off:'無効（L2スイッチ）',software:'ソフトウェアルーティング',hardware:'ハードウェアルーティング'};
            const hints={off:'VLAN間のIP転送を停止します。',software:'許可された通信をLinux（CPU）が転送します。',
                hardware:'Linuxが転送し、条件を満たす通信をASICに自動登録します。'};
            const saved=(a,l)=>a?'hardware':l?'software':'off';
            function field(ip,prev) {
                const id='l3-mode'+ip, hint=E('p',{class:'muted',id:id+'-hint'}), now=E('small',{});
                const control=E('select',{id,'aria-describedby':hint.id},
                    Object.entries(labels).map(([value,label])=>E('option',{value},label)));
                control.value=prev;
                return {prev,control,hint,now,box:E('div',{class:'mode'},[
                    E('div',{class:'strip'},[E('label',{for:id},'IPv'+ip),now]),control,hint])};
            }
            const v4=field(4,saved(orig.enabled,orig.linux4)), v6=field(6,saved(orig.six,orig.linux6));
            const all=E('input',{type:'checkbox',id:'l3-all'});
            const limit=E('input',{type:'number',id:'l3-limit',min:1,max:32,step:1,required:'required'});
            all.checked=orig.targets==='all'; limit.value=orig.limit;
            const picks=d.devices.map(x=>{
                const e=E('input',{type:'checkbox',value:x.vid});
                e.checked=all.checked||orig.targets.split(',').includes(String(x.vid));
                return {e,label:E('label',{},[e,txt('VLAN '+x.vid+' · '+x.name)])};
            });
            const ids=()=>picks.filter(p=>p.e.checked).map(p=>p.e.value);
            const advanced=E('div',{class:'advanced'},[
                E('div',{class:'options'},[E('strong',{},'ASIC自動登録'),E('label',{},['登録ルール数の上限',limit,'/ 32'])]),
                E('p',{class:'muted'},'登録枠はIPv4・IPv6で共有します。上限を超えた通信や対象外の通信はLinuxが転送します。'),
                E('label',{},[all,'許可されたすべてのVLANに追従する']),
                E('div',{class:'options vlist'},picks.map(p=>p.label))]);
            const hardware=()=>[v4,v6].some(f=>f.control.value==='hardware');
            const args=()=>[v4.control.value,hardware()?Number(limit.value):orig.limit,
                hardware()?(all.checked?'all':ids().join(',')):orig.targets,orig.revision,v6.control.value];
            function validate() {
                const hw=hardware(), [a,n,v,,b]=args();
                advanced.hidden=!hw;
                all.disabled=limit.disabled=!hw||!writable||busy;
                for(const p of picks) { p.e.disabled=all.disabled||all.checked; if(all.checked) p.e.checked=true; }
                for(const f of [v4,v6]) {
                    f.control.disabled=busy||!writable;
                    f.hint.textContent=hints[f.control.value];
                    const linux=latest&&(f===v4?latest.forwarding4:latest.forwarding6);
                    f.now.textContent=latest?'Linux転送 '+(linux?'有効':'無効'):'状態未取得';
                }
                reload.disabled=busy;
                let why='';
                if (!latest) why='状態を取得できません。再取得後に操作してください。';
                else if (latest.config.revision!==orig.revision) why='設定が変わりました。「設定を再読込」で最新の値を確認してください。';
                else if (!writable) why='閲覧のみの権限です。';
                else if (!Number.isInteger(n)||n<1||n>32) why='上限には1〜32の整数を指定してください。';
                else if (hw && !latest.running) why='ハードウェアルーティングには監視サービスの稼働が必要です。';
                else if (hw && latest.devices.length<2) why='ASICの対象になるVLANが2つ以上必要です。VLANとファイアウォールの許可設定を確認してください。';
                else if (hw && !all.checked && ids().length<2) why='対象VLANを2つ以上選択してください。';
                const different=a!==v4.prev||b!==v6.prev||n!==orig.limit||v!==orig.targets||
                    (a!=='off')!==d.forwarding4||(b!=='off')!==d.forwarding6;
                save.disabled=busy||!different||!!why;
                notice(why);
            }
            async function apply(request) {
                if(form.validate!==validate)return;
                validate();
                if(save.disabled||JSON.stringify(request)!==JSON.stringify(args()))return;
                const [a,n,v,,b]=request;
                busy=true; ++version; validate();
                try {
                    const r=await configure(...request);
                    if(!r.ok) throw Error(({pending:'未適用の変更を先に処理してください。',stale:'ほかの操作で設定が変わりました。設定を再読込してください。',
                        selection:'許可済みVLANを選び直してください。',firewall:'ファイアウォールの転送ポリシーを確認してください。',
                        rules:'経路選択ルールがASICの条件に一致しません。',monitor:'監視サービスが停止しています。',
                        rollback:'元の状態への復元を確認できません。転送状態を確認してください。'})[r.error]||'適用を確認できません。設定を再読込してください。');
                    const x=await status(), c=x.config;
                    if (!x.valid||!c?.managed||c.enabled!==(a==='hardware')||c.six!==(b==='hardware')||
                        c.linux4!==(a!=='off')||c.linux6!==(b!=='off')||x.forwarding4!==c.linux4||x.forwarding6!==c.linux6||
                        c.limit!==n||c.targets!==v||(!c.enabled&&(x.active||x.state!=='disabled'))||
                        (!c.six&&x.ipv6?.state!=='disabled')||
                        ((c.enabled||c.six)&&(x.applied_limit!==n||x.vlans.join(',')!==(v==='all'?x.devices.map(z=>z.vid).join(','):v))))
                        throw Error('保存後の稼働状態を確認できません。設定を再読込してください。');
                    busy=false; update(x,true);
                    ui.addNotification(null,E('p',{},'設定を保存し、IPv4・IPv6の転送状態を確認しました。'),'info');
                } catch(e) {
                    busy=false; ui.addNotification(null,E('p',{},txt(e.message)),'error'); await refresh();
                }
            }
            function confirm() {
                validate();
                if(save.disabled)return;
                const request=args(), [a,n,v,,b]=request;
                ui.showModal('ルーティング設定の変更を確認',[
                    E('p',{},'IPv4　'+labels[v4.prev]+' → '+labels[a]),
                    E('p',{},'IPv6　'+labels[v6.prev]+' → '+labels[b]),
                    E('p',{},hardware()?'ASIC対象VLAN　'+(v==='all'?'許可されたすべて':v)+'　上限 '+n+' 件':'ASIC自動登録を停止します。'),
                    E('p',{},'Linuxの転送設定は機器全体に適用されます。VLANとファイアウォールの設定は変更しません。既存のASIC登録は一度解除されます。'),
                    E('div',{class:'right'},[button('キャンセル',()=>ui.hideModal()),' ',
                        button('保存して適用',()=>{ui.hideModal();return apply(request);},'cbi-button-apply')])]);
            }
            save=button('変更を確認',confirm,'cbi-button-apply');
            const reload=button('設定を再読込',()=>refresh(true));
            dom.content(form,[E('h3',{},'ルーティングモード'),E('div',{class:'modes'},[v4.box,v6.box]),advanced,
                msg,E('div',{class:'actions'},[reload,save])]);
            for(const e of form.querySelectorAll('input,select'))e.addEventListener(e.tagName==='SELECT'?'change':'input',()=>{editing=true;validate();});
            form.validate=validate;
        }
        function update(d,replace) {
            dom.content(six,ipv6(d?.ipv6));
            if (!d?.valid || !d.config) {
                latest=null;
                dom.content(live,[warn('状態を取得できません。10秒後に再試行します。'),button('再取得',()=>refresh(true))]);
                if (save) form.validate();
                dom.content(six,[warn('IPv6の状態を取得できません。')]);
                return;
            }
            latest=d;
            if (!orig||replace||(!editing&&orig.revision!==d.config.revision)) reset(d);
            form.validate(); dom.content(live,stats(d));
        }
        async function refresh(force=false) {
            if(busy)return;
            const v=++version;
            const d=await status().catch(()=>null);
            if(v===version) update(d,force===true);
        }
        update(first,true);
        poll.add(()=>refresh(),10);
        return node;
    }
});
