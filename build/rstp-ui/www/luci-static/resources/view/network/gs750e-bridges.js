'use strict';
'require view';
'require ui';
'require rpc';
'require request';
'require dom';

const TIMEOUT = 90;
const fields = [
    ['stp','RSTP'], ['priority','ブリッジ優先度'],
    ['hello_time','Hello Time',1,10], ['max_age','Max Age',6,40],
    ['forward_delay','Forward Delay',4,30]
];
const api = (object,method,params) => rpc.declare({object,method,params,reject:true});
const readConfig = api('uci','get',['config','section']);
const changes = api('uci','changes',[]);
const stage = api('uci','set',['config','section','values']);
const apply = api('uci','apply',['timeout','rollback']);
const confirmChange = api('uci','confirm',[]);
const device = api('network.device','status',['name']);

const access = api('session','access',['scope','object','function']);

function checked(raw) {
    const result = {};
    for (const [k,label,min,max] of fields) {
        const v = raw[k];
        if (typeof v !== 'string' || !/^(0|[1-9][0-9]{0,4})$/.test(v))
            throw new Error(label+' は整数で指定してください。');
        const n = Number(v);
        if (k === 'stp' && n > 1) throw new Error('RSTP の指定が不正です。');
        if (k === 'priority' && (n > 61440 || n % 4096))
            throw new Error('優先度は 0〜61440 の範囲で 4096 刻みにしてください。');
        if (min && (n < min || n > max))
            throw new Error(label+' は '+min+'〜'+max+' 秒で指定してください。');
        result[k] = v;
    }
    if (+result.max_age < 2*(+result.hello_time+1) || +result.max_age > 2*(+result.forward_delay-1))
        throw new Error('Max Age は Hello Time に1を足した値の2倍以上、Forward Delay から1を引いた値の2倍以下にしてください。');
    return result;
}
function diff(a,b) {
    const out = {};
    for (const [k] of fields) if (a[k] !== b[k]) out[k] = b[k];
    return out;
}
function empty(obj) {
    return !!obj && typeof obj === 'object' && !Array.isArray(obj) && !Object.keys(obj).length;
}
function ownDelta(ch,br,patch) {
    if (!ch || Object.keys(ch).length !== 1 || !Array.isArray(ch.network)) return false;
    const keys = new Set(Object.keys(patch));
    return keys.size > 0 && ch.network.every(row => Array.isArray(row) && row.length===4 &&
        row[0]==='set' && row[1]===br.sid && row[3]===patch[row[2]] && keys.delete(row[2])) && !keys.size;
}
const readDevices=api('uci','get',['config','type']);
const report=api('gs750e.portstp','get',[]);
const status=async()=> {
    const r=await report();
    return {spanning:r.spanning, physical:r.ports, groups:r.bonds};
};
function discover(raw) {
    const result=[];
    for (const [sid,v] of Object.entries(raw || {})) {
        if (v['.type']!=='device' || v.type!=='bridge' || typeof v.name!=='string' || !v.name) continue;
        const usable=/^[\w-][\w.-]{0,14}$/.test(v.name) && /^[A-Za-z0-9_]+$/.test(sid);
        result.push({sid,name:v.name,usable,ports:[].concat(v.ports||[]).sort()});
    }
    for(const br of result)
        if(result.filter(x=>x.name===br.name).length!==1)br.usable=false;
    return result.sort((a,b)=>a.name.localeCompare(b.name,'en',{numeric:true}));
}
function compatible(br,v) {
    return br.usable && v && v.type==='bridge' && v.name===br.name &&
        (v.stp_kernel ?? '0')==='0' && (v.stp_proto==='rstp' || (!v.stp_proto && v.stp==='0')) &&
        JSON.stringify([].concat(v.ports||[]).sort())===JSON.stringify(br.ports);
}
function agrees(br,values,dev,st) {
    const a=dev && dev['bridge-attributes'], t=st.spanning;
    const b=t?.bridges?.find(x=>x.name===br.name);
    if(!b || !a || a.stp!==(values.stp==='1') || a.stp_kernel!==false || (a.stp_proto!=='rstp' && (a.stp || !!a.stp_proto)) ||
        fields.slice(1).some(([k])=>a[k]!==+values[k]))return false;
    if(values.stp==='0')return b.mode==='0';
    const ports=dev['bridge-members'] || [];
    if(!t.fresh || !b.active || b.mode!=='2' || b.proto!==2 || !b.id ||
        parseInt(b.id.slice(0,4),16)!==+values.priority || !ports.length || b.ports.length!==ports.length)return false;
    return ports.every(n=>{
        const p=b.ports.find(x=>x.name===n);
        if(!p || !p.aligned || p.equal===false)return false;
        if(st.physical.includes(n))return p.state!=null;
        return st.groups.some(g=>g.name===n) || p.state!=null;
    });
}
async function snapshot(br,known,info) {
    if(!br.usable)throw new Error('名前を一意に識別できません。');
    const [cfg,dev,st]=await Promise.all([known || readConfig('network',br.sid),device(br.name),info || status()]);
    if(!compatible(br,cfg.values))throw new Error('RSTP用のデバイス設定を確認してください。');
    const v=cfg.values;
    const attrs=dev['bridge-attributes'] || {};
    const values=checked(Object.fromEntries(fields.map(([k])=>[k,
        v[k] ?? (k==='stp' ? (attrs.stp?'1':'0'):String(attrs[k]))])));
    return {values, dev, st, raw:v, ok:agrees(br,values,dev,st)};
}
async function pending() {
    const data = (await changes()).changes;
    if (!data || typeof data!=='object' || Array.isArray(data)) throw new Error('未適用の変更を確認できません。');
    return data;
}
const otherChanges = 'LuCIに未適用の変更があります。先に「未適用の変更」で内容を確認し、適用または破棄してからページを再読込してください。';
async function begin(br,old,wanted) {
    const values = checked(wanted);
    const patch = diff(old,values);
    if (empty(patch)) throw new Error('設定の変更はありません。');
    const now = await snapshot(br);
    if (!now.ok || !empty(diff(old,now.values))) throw new Error('設定または稼働状態が変わりました。再読込してください。');
    if (!empty(await pending())) throw new Error(otherChanges);
    if (values.stp==='1') {
        if (now.raw.stp_proto==null) patch.stp_proto='rstp';
        if (now.raw.stp_kernel==null) patch.stp_kernel='0';
    }
    await stage('network',br.sid,patch);
    if (!ownDelta(await pending(),br,patch)) throw new Error('保存内容と変更一覧が一致しないため、適用を中止しました。'+otherChanges);
    return {br,old,values,patch};
}
// The rpcd watchdog copies its own pending delta back on timeout. Never discard
// any other edit. The stock LuCI controller checks the CSRF token and session.
async function discardTrial(t) {
    const ch = await pending();
    if (empty(ch)) return;
    if (!ownDelta(ch,t.br,t.patch)) throw new Error(otherChanges);
    const r = await request.request(L.url('admin/uci/revert'), {
        method:'post',query:{sid:L.env.sessionid,token:L.env.token}
    });
    if (r.status!==200 || !empty(await pending())) throw new Error(otherChanges);
}
async function verify(br,expected) {
    const current = await snapshot(br);
    return current.ok && empty(diff(current.values,expected)) && empty(await pending());
}
function showNotice(msg,kind) {
    ui.addNotification(null,E('p',{},msg),kind||'warning');
}
function button(text,click,style) {
    return E('button',{'class':'btn cbi-button '+(style||''),type:'button',click},text);
}
function summary(v,key) {
    if (key==='stp') return v==='1'?'有効':'無効';
    return v+(key==='priority'?'':' 秒');
}
function warning(br,old,next) {
    const lines=[];
    lines.push('管理に使用中のブリッジを変更するとSSHやLuCIが一時的に切断されることがあります。');
    if (next.stp==='0' && old.stp==='1') lines.push('ループ防止が無効になります。冗長配線を外してから操作してください。');
    return lines;
}

function trial(t,finish) {
    const deadline = Date.now()+TIMEOUT*1000;
    const message = E('p',{role:'status'},'設定を反映しています。');
    const counter = E('strong',{});
    let timer,interval,done=false,abandon=false,confirming=false;
    const approve = button('この設定を確定', async () => {
        if (done || abandon || confirming || Date.now()>=deadline) return;
        confirming=true;
        approve.disabled=undo.disabled=true;
        clearTimeout(timer);
        try {
            if (!await verify(t.br,t.values) || Date.now()>=deadline-2000) throw new Error();
            const rc=await confirmChange();
            if (rc!==0) throw new Error();
            await end(true);
        } catch (_) {
            if (done) return;
            confirming=false;
            abandon=true;
            message.textContent='確定を確認できません。期限後に実際の設定を再確認します。';
            schedule();
        }
    },'cbi-button-apply');
    const undo=button('確定せず復元を待つ',()=>{
        if (confirming || done) return;
        abandon=true;
        approve.disabled=undo.disabled=true;
        message.textContent='確定を取り消しました。期限が来ると機器が自動で元の設定に戻します。';
    });
    approve.disabled=true;
    function countdown() {
        const left=Math.max(0,Math.ceil((deadline-Date.now())/1000));
        counter.textContent=left ? '自動復元まで '+left+' 秒' : '復元結果を確認中';
        if (left<3) approve.disabled=true;
    }
    async function end(confirmed) {
        done=true;
        clearInterval(interval);
        clearTimeout(timer);
        ui.hideModal();
        try {
            if (!await verify(t.br,confirmed?t.values:t.old)) throw new Error();
            showNotice(t.br.name+(confirmed?' の設定を確定し、稼働状態と照合しました。':' を元の設定に戻したことを確認しました。'),'info');
        } catch (_) {
            showNotice('設定の最終確認ができません。再読込して「スイッチ状態」と未適用の変更を確認してください。');
        }
        await finish();
    }
    function schedule() {
        if (!done && !confirming) timer=setTimeout(check,2200);
    }
    async function check() {
        if (done || confirming) return;
        if (Date.now()>=deadline+3000) {
            try {
                await discardTrial(t);
                if (await verify(t.br,t.old)) return end(false);
            } catch (_) { /* Allow the network and daemon time to recover. */ }
            if (Date.now()>deadline+35000) return end(false);
        } else if (!abandon && Date.now()<deadline-2000) {
            let valid=false;
            try { valid=await verify(t.br,t.values); } catch (_) {}
            if (confirming || done || abandon) return;
            approve.disabled=!valid || Date.now()>=deadline-2000;
            message.textContent=valid ? '設定と実際の動作が一致しました。接続に問題がなければ確定してください。' :
                '再接続と設定の反映を確認中です。確認できなければ自動復元します。';
        }
        schedule();
    }
    countdown();
    interval=setInterval(countdown,1000);
    ui.showModal(t.br.name+' の設定を確認',[counter,message,
        E('p',{},'確定するまでこの画面を開いたままお待ちください。'),
        E('div',{'class':'right'},[undo,' ',approve])]);
    // If the request was accepted but its reply was lost, allow only a timed
    // rollback. An ambiguous apply must never confirm a different transaction.
    return apply(TIMEOUT,true).then(rc=>{
        if (rc!==0) throw new Error();
    }).catch(()=>{
        abandon=true;
        undo.disabled=true;
        message.textContent='反映の応答を受信できません。期限後に設定と未適用の変更を確認します。';
    }).finally(schedule);
}

function editor(br,current,locked) {
    const values=current.values, tree=current.st.spanning;
    const b=tree?.bridges?.find(x=>x.name===br.name);
    const title=E('h3',{},br.name);
    const enabled=values.stp==='1';
    const badge=E('strong',{style:'color:'+(current.ok?'var(--success-color, #187448)':'var(--warning-color, #a0540a)')},
        !current.ok?'稼働状態を確認できません':enabled?'RSTP 有効':'RSTP 無効');
    const ports=(current.dev['bridge-members']||[]).filter(x=>typeof x==='string');
    const portLine=ports.length ? ports.slice().sort((a,b)=>a.localeCompare(b,'en',{numeric:true})).join('、') : '—';
    const notes=[E('p',{},[badge]),E('p',{},'所属ポート　'+portLine)];
    if (enabled && current.ok)
        notes.push(E('p',{},'ルート ID　'+b.root+(b.id===b.root?'（自機）':'')));
    const inputs={}, rows=[];
    const error=E('p',{role:'alert',style:'color:var(--error-color,#b84831);margin:.5em 0'});
    const disabled=!!locked || !current.ok;
    function collect() {
        return checked(Object.fromEntries(fields.map(([k])=>[k,inputs[k].value])));
    }
    function setForm(obj) {
        for (const [k] of fields) inputs[k].value=obj[k];
        validate();
    }
    function validate() {
        try {
            const patch=diff(values,collect());
            submit.disabled=disabled || empty(patch);
            error.textContent='';
        } catch (e) {
            error.textContent=e.message;
            submit.disabled=true;
        }
    }
    function ask() {
        if (disabled || transaction || submit.disabled) return;
        const next=collect();
        const warnings=warning(br,values,next);
        const review=fields.filter(([k])=>values[k]!==next[k]).map(([k,label])=>
            E('li',{},label+'　'+summary(values[k],k)+' → '+summary(next[k],k)));
        if (!review.length) return;
        const proceed=button('90秒間試す',async()=>{
            if (transaction) return;
            transaction=true;
            proceed.disabled=true;
            ui.showModal('変更前の状態を確認中',[E('p',{},br.name+' と未適用の変更を確認しています。')]);
            let t;
            try { t=await begin(br,values,next); }
            catch(e) {
                transaction=false;
                ui.hideModal();
                showNotice('反映を開始できません。'+e.message);
                return;
            }
            await trial(t,async()=>{
                transaction=false;
                await refresh();
            });
        },'cbi-button-apply');
        const content=[E('ul',{},review),E('p',{},'ネットワークを再読込します。90秒以内に確定しなければ元の設定に戻ります。試験中は電源を切らないでください。')];
        if (warnings.length) {
            proceed.disabled=true;
            warnings.forEach(text=>content.push(E('p',{},[E('strong',{},text)])));
            content.push(E('p',{},[E('label',{},[E('input',{type:'checkbox',change:function(ev){proceed.disabled=!ev.target.checked;}}),' 配線と管理接続への影響を確認しました'])]));
        }
        content.push(E('div',{class:'right'},[button('キャンセル',()=>ui.hideModal()),' ',proceed]));
        ui.showModal(br.name+' の変更内容',content);
    }
    const submit=button('変更を確認',ask,'cbi-button-apply');
    for (const [k,label,min,max] of fields) {
        const id='ep1-'+br.sid+'-'+k;
        const attr={id,style:'width:100%;min-width:0',class:'cbi-input-text',input:validate,change:validate};
        let el;
        if (k==='stp') el=E('select',attr,[E('option',{value:'1'},'有効'),E('option',{value:'0'},'無効')]);
        else if (k==='priority') el=E('select',attr,Array.from({length:16},(_,i)=>
            E('option',{value:String(i*4096)},String(i*4096))));
        else el=E('input',Object.assign(attr,{type:'number',min,max,step:1,inputmode:'numeric'}));
        el.disabled=disabled;
        inputs[k]=el;
        rows.push(E('div',{style:'display:grid;grid-template-columns:minmax(0,1fr) minmax(7rem,42%);align-items:center;gap:.7em;margin:.75em 0'},[
            E('label',{for:id},[label,min?E('small',{style:'display:block;opacity:.8'},min+'〜'+max+' 秒'):'']),el]));
    }
    const defaults=button('タイマーを標準値に戻す',()=>setForm({priority:inputs.priority.value,stp:inputs.stp.value,hello_time:'2',max_age:'20',forward_delay:'15'}));
    const reset=button('編集を取り消す',()=>setForm(values));
    defaults.disabled=reset.disabled=disabled;
    setForm(values);
    return E('section',{class:'cbi-section',style:'margin:0;min-width:0;overflow-wrap:anywhere'},[
        title,...notes,...rows,error,
        E('div',{style:'display:flex;flex-wrap:wrap;gap:.5rem;justify-content:flex-end'},[defaults,reset,submit])
    ]);
}
let transaction=false, panel=null;
async function loadData() {
    const [rights,dirty,config,st]=await Promise.all([
        access('uci','network','write').then(x=>x.access===true).catch(()=>false),
        pending(),readDevices('network','device'),status()
    ]);
    const bridges=discover(config.values);
    const snapshots=await Promise.all(bridges.map(br=>snapshot(br,{values:config.values[br.sid]},st).catch(()=>null)));
    const available=st.spanning?.bridges||[];
    const extra=available.filter(b=>!bridges.some(x=>x.name===b.name));
    return {rights,dirty,bridges,snapshots,extra};
}
function cards(data) {
    const locked=!data.rights || !empty(data.dirty);
    const rows=[];
    if (locked)
        rows.push(E('p',{class:'alert-message warning'},!data.rights?'ネットワーク設定の変更権限がありません。':otherChanges));
    if (!data.bridges.length)rows.push(E('p',{},'ネットワーク設定にブリッジがありません。'));
    const items=data.bridges.map((br,i)=>data.snapshots[i] ? editor(br,data.snapshots[i],locked) :
        E('div',{class:'cbi-section'},[E('h3',{},br.name),E('p',{},'設定上の所属　'+(br.ports.join('、')||'—')),
            E('p',{},'読み取り専用です。デバイスの稼働状態、名前の重複、ユーザー空間のRSTP設定を確認してください。')]));
    for (const b of data.extra)
        items.push(E('div',{class:'cbi-section'},[E('h3',{},b.name),E('p',{},'稼働中の一時ブリッジです。保存対象の設定がありません。')]));
    rows.push(E('div',{style:'display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,22rem),1fr));gap:1rem'},items));
    return rows;
}
async function refresh() {
    if (transaction) return;
    try { dom.content(panel,cards(await loadData())); }
    catch (_) { showNotice('再読込できません。管理接続を確認してください。'); }
}
return view.extend({
    load:loadData,
    render:function(data) {
        panel=E('div',{id:'ep1-rstp'},cards(data));
        return E('div',{},[
            E('h2',{},'RSTP設定'),
            E('p',{},['ブリッジごとに変更を確認して適用します。優先度の値が小さいほどルートに選ばれやすくなります。 ',
                E('a',{href:L.url('admin','status','gs750e-ports')},'スイッチ状態'),'　',E('a',{href:L.url('admin','network','gs750e-rstp-ports')},'ポート・LAG別の設定'),'　',E('a',{href:L.url('admin','network','network')},'デバイス構成')]),
            panel,
            E('p',{},'表示は制御プログラムとLinuxブリッジの状態です。冗長配線は対向機のRSTPを確認してから接続してください。'),
            E('div',{class:'right'},[button('設定を再読込',refresh)])
        ]);
    },
    handleSave:null,handleSaveApply:null,handleReset:null
});
