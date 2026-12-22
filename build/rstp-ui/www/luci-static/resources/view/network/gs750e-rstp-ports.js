'use strict';
'require view';
'require ui';
'require rpc';
'require request';
'require dom';

const TIMEOUT = 90;
const api = (object,method,params) => rpc.declare({object,method,params,reject:true});
const readConfig = api('uci','get',['config','section']);
const changes = api('uci','changes',[]);
const stage = api('uci','set',['config','section','values']);
const apply = api('uci','apply',['timeout','rollback']);
const confirmChange = api('uci','confirm',[]);
const access = api('session','access',['scope','object','function']);

function empty(obj) {
    return !!obj && typeof obj === 'object' && !Array.isArray(obj) && !Object.keys(obj).length;
}
function ownDelta(ch,br,patch) {
    if (!ch || Object.keys(ch).length !== 1 || !Array.isArray(ch.ep1rstp)) return false;
    const keys = new Set(Object.keys(patch));
    return keys.size > 0 && ch.ep1rstp.every(row => Array.isArray(row) && row.length===4 &&
        row[0]==='set' && row[1]===br.sid && row[3]===patch[row[2]] && keys.delete(row[2])) && !keys.size;
}
async function pending() {
    const data = (await changes()).changes;
    if (!data || typeof data!=='object' || Array.isArray(data)) throw new Error('未適用の変更を確認できません。');
    return data;
}
const otherChanges = 'LuCIに未適用の変更があります。先に「未適用の変更」で内容を確認し、適用または破棄してからページを再読込してください。';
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
function showNotice(msg,kind) {
    ui.addNotification(null,E('p',{},msg),kind||'warning');
}
function button(text,click,style) {
    return E('button',{'class':'btn cbi-button '+(style||''),type:'button',click},text);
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
            showNotice(t.br.name+(confirmed?' の設定を確定し、制御プログラムと照合しました。':' を元の設定に戻したことを確認しました。'),'info');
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
            message.textContent=valid ? '保存内容と制御プログラムの読込結果が一致しました。接続に問題がなければ確定してください。' :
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

const report=api('gs750e.portstp','get',[]);
const initial='1:0:128:0';
const labels=['RSTPへの参加','パスコスト','ポート優先度','Edge（Fast Link）'];
const edges=['自動判定','端末用','スイッチ間'];
const roles=['無効','ルート','指定','代替','予備','マスター'];
const states=['停止','リッスン','学習','転送','遮断'];
function valid(v) {
    if(typeof v!=='string' || !/^[01]:(0|[1-9]\d{0,8}):(0|[1-9]\d{0,2}):[012]$/.test(v)) return false;
    const [on,cost,priority]=v.split(':').map(Number);
    return cost<=200000000 && priority<=240 && priority%16===0;
}
function key(n) {
    if(!/^[\w-][\w.-]{0,14}$/.test(n)) throw new Error('デバイス名を確認してください。');
    return 'p'+Array.from(n,c=>c.charCodeAt(0).toString(16)).join('');
}
function describe(v) {
    const [on,cost,priority,edge]=v.split(':');
    return [on==='1'?'参加':'不参加',cost==='0'?'自動':cost,priority,edges[edge]];
}
function rows(s,cfg) {
    const members=new Map(),groups=new Map(),result=[];
    for (const b of s.bonds) {
        groups.set(b.name,b.members);
        for (const slave of b.members) members.set(slave,b.name);
    }
    for (const name of new Set([...groups.keys(),...[...s.ports].sort((a,b)=>a.localeCompare(b,'en',{numeric:true}))])) {
        const master=members.get(name), slaves=groups.get(name);
        const parent=s.parents[name],br=parent?parent.br:'';
        const mode=br?s.modes[br]:null;
        const a=s.applied[name],r=s.runtime[name];
        const v=cfg[key(name)]||initial;
        const [on,cost,priority,edge]=valid(v)?v.split(':').map(Number):[];
        const saved=s.saved[name]||initial;
        const healthy=s.fresh && s.valid && valid(v) && v===saved && cfg['.type']==='policy';
        const ready=!!(healthy && !master && br && mode==='2' && s.active[br] &&
            a && r && a.br===br && r.br===br && a.enabled===on && a.cost===cost &&
            a.internal===cost && a.priority===priority && a.edge===(on?edge:1) &&
            a.filter===1-on && parent.state!=null &&
            (+parent.state===r.state || (!a.up && parent.state==='0' && r.role===0 && r.state===4)));
        const reserve=!!(healthy && !master && (!br || mode==='0') && !a && !r);
        const detail=master?master+' で設定':reserve?(br?'ブリッジのRSTP無効・予約のみ':'ブリッジ未所属・予約のみ'):
            !ready?'稼働状態を確認できません':!a.up?'リンクダウン':(!on?'不参加':roles[r.role])+' / '+states[r.state];
        const topology=JSON.stringify([name,br,mode,slaves && [...slaves].sort(),master]);
        result.push({name,master,slaves,br,detail,v,topology,sid:'ports',ready,reserve,
            editable:ready||reserve,actual:ready && a.up?a.effective:null});
    }
    return result;
}
async function loadData() {
    const [rights,dirty,cfg,s]=await Promise.all([
        access('uci','ep1rstp','write').then(x=>x.access===true).catch(()=>false),
        pending(),readConfig('ep1rstp','ports'),report()]);
    return {rights,dirty,rows:rows(s,cfg.values),fresh:s.fresh,valid:s.valid};
}
async function matches(br,expected) {
    const now=await loadData();
    const item=now.rows.find(x=>x.name===br.name);
    return !!(now.rights && empty(now.dirty) && item && item.editable &&
        item.topology===br.topology && item.v===expected);
}
async function verify(br,expected) {
    return await matches(br,expected) && empty(await pending());
}
async function begin(br,old,values) {
    if(!br.editable || !valid(values) || values===old) throw new Error('入力値を確認してください。');
    if(!await matches(br,old)) throw new Error('対象の所属、設定または稼働状態が変化しました。再読込してください。');
    if(!empty(await pending())) throw new Error(otherChanges);
    const patch={[key(br.name)]:values};
    await stage('ep1rstp','ports',patch);
    if(!ownDelta(await pending(),br,patch)) throw new Error('変更内容が一致しません。'+otherChanges);
    return {br,old,values,patch};
}
let transaction=false,panel;
function editor(row) {
    if(transaction || !row.editable) return;
    const fields=[],error=E('p',{role:'alert',style:'color:var(--error-color,#be382e)'});
    const submit=button('変更を確認',review,'cbi-button-action');
    const old=row.v;
    const opt=(values)=>values.map((v,i)=>E('option',{value:String(i)},v));
    fields.push(E('select',{},opt(['不参加','参加'])),
        E('input',{type:'number',min:0,max:200000000,step:1,inputmode:'numeric'}),
        E('select',{},Array.from({length:16},(_,i)=>E('option',{value:String(i*16)},String(i*16)))),
        E('select',{},opt(edges)));
    function read(){return fields.map(f=>f.value).join(':');}
    function check() {
        for(const f of fields.slice(1)) f.disabled=fields[0].value==='0';
        error.textContent=valid(read())?'':'コストは0〜200000000の整数です。';
        submit.disabled=read()===old || !valid(read());
    }
    function set(v){v.split(':').forEach((x,i)=>{fields[i].value=x;});check();}
    fields.forEach((f,i)=>{
        f.id='ep1-policy-'+i;
        f.style.width='100%';
        f.addEventListener('change',check);
        f.addEventListener('input',check);
    });
    set(old);
    const notes=['不参加ではループを防げません。','0 は回線速度から自動計算します。',
        '小さい値が優先されます。標準は128です。','端末用はスイッチ同士の接続には使わないでください。'];
    function edit() {
        ui.showModal(row.name+' のRSTP設定',[
            E('p',{},[row.br||'ブリッジ未所属','　',row.detail]),
            ...fields.map((f,i)=>E('div',{style:'margin:.75rem 0'},[
                E('label',{for:f.id},labels[i]),f,E('small',{},notes[i])])),
            error,E('div',{style:'display:flex;flex-wrap:wrap;gap:.4rem;justify-content:end'},[
                button('キャンセル',()=>ui.hideModal()),button('初期値',()=>set(initial)),submit])]);
    }
    function review() {
        const wanted=read();
        if(transaction || !valid(wanted) || wanted===old) return;
        const prev=describe(old), next=describe(wanted);
        const changes=labels.map((k,i)=>prev[i]===next[i]?null:E('li',{},k+'　'+prev[i]+' → '+next[i])).filter(Boolean);
        const warnings=['経路の切り替わりでSSHやLuCIが一時的に切断されることがあります。'];
        if(row.reserve) warnings.push('予約として保存します。RSTPが有効なブリッジに所属してから反映されます。');
        if(wanted[0]==='0') warnings.push('BPDUの送受信を止めるためループ防止が働きません。冗長な配線を外してください。');
        if(wanted[0]==='1' && wanted.endsWith(':1')) warnings.push('端末用は転送をすぐ開始します。対向がスイッチの場合は選ばないでください。');
        const ack=E('input',{type:'checkbox'});
        const go=button('90秒間試す',async()=>{
            if(transaction || !ack.checked) return;
            transaction=true;
            go.disabled=true;
            const finish=async()=>{transaction=false;await refresh();};
            ui.hideModal();
            try { await trial(await begin(row,old,wanted),finish); }
            catch(e){showNotice(e.message);await finish();}
        },'cbi-button-apply');
        go.disabled=true;
        ack.addEventListener('change',()=>{go.disabled=!ack.checked;});
        ui.showModal(row.name+' の変更を確認',[
            E('ul',{},changes),...warnings.map(w=>E('p',{},w)),
            E('label',{},[ack,' 対象と配線を確認しました']),
            E('p',{},'確定しなければ90秒後に元の設定に戻ります。'),
            E('div',{class:'right'},[button('戻る',edit),' ',go])]);
    }
    edit();
}
function renderRows(data) {
    const locked=!data.rights || !empty(data.dirty) || !data.fresh || !data.valid;
    const content=[];
    if(locked) content.push(E('p',{class:'alert-message warning'},!data.rights?'変更権限がありません。':
        !empty(data.dirty)?otherChanges:'制御プログラムの最新状態を取得できません。設定は変更できません。'));
    for(const group of [true,false]) {
        const table=E('table',{class:'table'},[E('tr',{class:'tr table-titles'},
            ['対象','所属','役割 / 状態','コスト設定 / 実効値','優先度','Edge',''].map(s=>E('th',{class:'th'},s)))]);
        for(const row of data.rows.filter(x=>!!x.slaves===group)) {
            const x=describe(valid(row.v)?row.v:initial);
            const edit=button('設定',()=>{if(!locked)editor(row);},'cbi-button-edit');
            edit.disabled=locked || !row.editable;
            const enabled=!row.master && row.v[0]==='1';
            const cols=[row.name+(row.slaves?'（'+row.slaves.join('・')+'）':''),row.master||row.br||'—',
                row.detail+(row.reserve && !enabled?'（不参加）':''),enabled?x[1]+' / '+(row.actual||'—'):'—',enabled?x[2]:'—',enabled?x[3]:'—',row.master?'':edit];
            table.appendChild(E('tr',{class:'tr','data-device':row.name},cols.map(v=>E('td',{class:'td'},v))));
        }
        content.push(E('section',{class:'cbi-section',style:'min-width:0'},[
            E('h3',{},group?'LAG':'物理ポート'),E('div',{style:'overflow-x:auto'},[table])]));
    }
    return content;
}
async function refresh() {
    if(transaction) return;
    try {const d=await loadData();if(!transaction)dom.content(panel,renderRows(d));}
    catch(_){showNotice('再読込できません。接続を確認してください。');}
}
return view.extend({
    load:loadData,
    render:function(data) {
        panel=E('div',{id:'ep1-portstp'},renderRows(data));
        return E('div',{},[E('h2',{},'RSTP ポート・LAG'),
            E('p',{},'LAGのメンバーはグループ単位で設定します。転送と遮断はRSTPが自動で決めます。'),
            E('p',{},[E('a',{href:L.url('admin','network','gs750e-rstp')},'ブリッジのRSTP設定'),'　',
                E('a',{href:L.url('admin','network','network')},'デバイスとLAGの構成'),'　',
                button('状態を更新',refresh)]),panel]);
    },
    handleSave:null,handleSaveApply:null,handleReset:null
});
