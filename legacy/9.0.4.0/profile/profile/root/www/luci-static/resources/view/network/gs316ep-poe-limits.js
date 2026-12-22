'use strict';
'require view';
'require rpc';
'require poll';
'require dom';
'require ui';

const readPower = rpc.declare({object:'gs316ep.power',method:'status',reject:true});
const readLimits = rpc.declare({object:'gs316ep.limits',method:'status',reject:true});
const configure = rpc.declare({object:'gs316ep.limits',method:'configure',
    params:['port','state','previousPriority','previousLimit','priority','limit','confirm'],reject:true});
const priorities=['低','標準','高','最優先'];
async function read(){
    // Serialize both calls. The status and settings readers share one UART.
    const d=await readPower();
    if(d&&d.poe){
        const r=await readLimits().catch(()=>null);
        if(r&&r.ok&&Array.isArray(r.ports)&&r.ports.length===15&&
           r.ports.every((v,i)=>v&&v.port===i+1&&d.poe.ports[i]?.port===v.port))
            d.limits=r.ports;
        if(d.limits)for(const c of d.poe.ports)c.checked=d.limits[c.port-1].checked===true;
    }
    return d;
}
function idle(c){
    return !c.link && c.current===0 && c.power===0 && c.state===(c.enabled?1:0);
}
function parseLimit(input){
    if(!/^(?:[3-9]|[12][0-9]|30)(?:\.[02468])?$/.test(input))return null;
    const mw=Math.round(Number(input)*1000);
    return mw<=30000 && mw%200===0 ? mw : null;
}
const change = rpc.declare({object:'gs316ep.power',method:'apply',
    params:['port','action','state','confirm'],reject:true});
const states = ['停止中','検出中','給電中','試験中','給電異常','その他の異常','給電要求中'];
const verbs = {enable:'ONにする',disable:'OFFにする',reset:'リセット'};
const resultText = {
    queued:'リセットを受け付けました。',stopping:'給電を停止しています。',off:'給電停止中です。5秒後にONに戻します。',
    restoring:'給電設定をONに戻しています。',restored:'設定がONに戻りました。',
    interrupted:'停止を確認できなかったためリセットを中断し、設定がONであることを確認しました。',
    failed:'ONへの復帰を確認できません。状態を確認してから手動でONにしてください。',
    uncertain:'設定変更の結果が不明です。現在の状態を確認してください。',
    verified:'設定を読み戻して確認しました。'
};
function text(v){return document.createTextNode(String(v));}
function el(t,c,s){return E(t,{'class':c},text(s));}
function watts(v){return (v/1000).toFixed(1)+' W';}
function button(label,cls,fn,disable){
    const b=E('button',{type:'button','class':'btn cbi-button '+cls,click:fn},text(label));
    b.disabled=!!disable;return b;
}
function color(c){return !c.enabled?'off':c.state===2?'on':(c.state===4||c.state===5||c.state===6)?'fault':'wait';}
function status(c){return c.enabled?states[c.state]||'不明':'停止中';}
const css=`
#ep-poe{--edge:rgba(128,140,154,.32);--tint:rgba(112,129,145,.07);--green:#119568;--amber:#d98a16;font-variant-numeric:tabular-nums;max-width:100%;min-width:0}
#ep-poe *{box-sizing:border-box}
#ep-poe .p-head,#ep-poe .p-line,#ep-poe .p-actions{display:flex;align-items:center;gap:.55rem;flex-wrap:wrap}
#ep-poe .p-head,#ep-poe .p-line{justify-content:space-between}
#ep-poe .p-head h2{margin:.5rem 0;border:0;padding:0}
#ep-poe .p-time,#ep-poe .p-note{font-size:.87em;opacity:.82}
#ep-poe .p-cards{display:grid;grid-template-columns:2fr 1fr 1fr;border:1px solid var(--edge);border-radius:8px;margin:1rem 0;overflow:hidden}
#ep-poe .p-card{padding:1rem 1.15rem;border-left:1px solid var(--edge);min-width:0}
#ep-poe .p-card:first-child{border:0;background:var(--tint)}
#ep-poe .p-card strong{font-size:1.6em;line-height:1.5}
#ep-poe .p-meter{border-radius:6px;overflow:hidden;background:var(--edge);height:7px;margin-top:.6rem}
#ep-poe .p-meter div{height:100%;background:var(--green);border-radius:6px}
#ep-poe .p-map{display:grid;grid-template-columns:repeat(15,1fr);gap:5px;margin:.7rem 0 1rem}
#ep-poe .p-port{padding:6px 0;border:1px solid var(--edge);border-bottom:4px solid #8998a5;text-align:center;border-radius:4px;font-weight:600}
#ep-poe .p-port.on{border-bottom-color:var(--green);background:rgba(17,149,104,.12)}
#ep-poe .p-port.fault{border-bottom-color:var(--amber)}
#ep-poe .p-port.off{border-bottom-color:#68717a;opacity:.58}
#ep-poe .p-dot:before{content:'';width:.64rem;height:.64rem;display:inline-block;border-radius:50%;margin-right:.42em;background:#8998a5}
#ep-poe .p-dot.on:before{background:var(--green)}
#ep-poe .p-dot.fault:before{background:var(--amber)}
#ep-poe .p-dot.off:before{background:transparent;border:1px solid #8998a5}
#ep-poe .p-row{display:grid;grid-template-columns:.75fr .65fr 1.04fr .91fr .93fr .92fr .89fr 1.07fr minmax(17.8em,3.3fr);align-items:center;padding:.46rem .7rem;gap:.4rem;border-bottom:1px solid var(--edge)}
#ep-poe .p-title{background:var(--tint);font-weight:600}
#ep-poe .p-num{text-align:right}
#ep-poe .p-actions{justify-content:flex-end}
#ep-poe .p-actions button{margin:0;padding:.35rem .5rem;font-size:.9em;min-width:4em}
#ep-poe .p-actions button:disabled{opacity:.46}
#ep-poe .p-row.on{background:rgba(17,149,104,.055)}
#ep-poe .p-msg{padding:.65rem .9rem;border-left:4px solid var(--green);background:var(--tint);margin:.6rem 0}
#ep-poe .p-msg.warn{border-color:var(--amber)}
#ep-poe .p-note{margin:.7rem 0;line-height:1.6}
#ep-poe .p-mobile{display:none}
#ep-poe .p-priority{text-align:center}
#ep-poe .p-limit{font-weight:600}
#ep-poe{container-type:inline-size}
#ep-limit,#ep-priority{width:10em;max-width:55vw}
@container(max-width:870px){
#ep-poe .p-cards{grid-template-columns:1fr 1fr}
#ep-poe .p-card{padding:.65rem}
#ep-poe .p-card:first-child{grid-column:1/-1;border-bottom:1px solid var(--edge)}
#ep-poe .p-card:nth-child(2){border:0}
#ep-poe .p-map{grid-template-columns:repeat(8,1fr)}
#ep-poe .p-title{display:none}
#ep-poe .p-row{grid-template-columns:1fr 1fr 1.3fr;gap:.65rem;margin-bottom:.55rem;border:1px solid var(--edge);border-radius:6px;padding:.75rem}
#ep-poe .p-row .p-actions{grid-column:1/-1;justify-content:stretch}
#ep-poe .p-actions button{flex:1}
#ep-poe .p-num,#ep-poe .p-priority{text-align:left}
#ep-poe .p-mobile{display:block;font-weight:normal;font-size:.84em;opacity:.8}
#ep-poe .p-row [data-key=priority]{grid-column:1/2}
#ep-poe .p-row [data-key=limit]{grid-column:2/-1}
}
`;
return view.extend({
    handleSave:null,handleSaveApply:null,handleReset:null,
    load(){return read().catch(()=>null);},
    render(initial){
        const root=E('div',{id:'ep-poe'}), body=E('div'), time=el('span','p-time','');
        const writable=L.hasViewPermission();
        let busy=false,open=false,refreshing=false,seq=0;
        function notify(msg){ui.addNotification(null,E('p',{},text(msg)),'warning');}
        function confirm(c,op){
            if(busy||open||!writable)return;
            seq++;
            const p=c.port, name='ポート '+p, title=name+' のPoEを'+(op==='reset'?'リセット':op==='enable'?'ONに変更':'OFFに変更');
            const desc=op==='reset'?'停止を確認してから5秒後に設定をONに戻します。給電の再開と接続機器の起動にはさらに時間がかかります。':
                op==='disable'?'給電を停止します。次にONにするまで給電は再開しません。':'対応機器を検出すると給電を開始します。';
            const close=()=>{open=false;ui.hideModal();};
            const cancel=button('キャンセル','',()=>{close();refresh();});
            const yes=button(verbs[op],op==='enable'?'cbi-button-apply':'cbi-button-negative',async()=>{
                if(busy||!open)return;
                busy=true;yes.disabled=true;cancel.disabled=true;close();
                time.textContent='設定を確認中…';
                try{
                    const ans=await change(p,op,c.state,true);
                    if(!ans.ok){
                        const msg={unsaved:'給電設定を変更しましたが、電源投入時の設定を保存できませんでした。給電状態を確認してください。',busy:'他の操作が進行中です。',management:'管理線の状態を確認してください。',stale:'給電状態が変わりました。',unavailable:'給電コントローラーの状態を確認できません。'};
                        notify(name+'　'+(msg[ans.result]||'操作結果を確認できません。')+' 最新の表示を確認してください。');
                    }
                }catch(e){notify(name+' の応答が途切れました。再操作する前に給電状態を確認してください。');}
                finally{busy=false;await refresh();}
            });
            const lines=[E('p',{},text(status(c)+'　'+watts(c.power)+'　'+c.current+' mA')),E('p',{},text(desc))];
            if(!c.checked)lines.push(E('p',{},text('チャンネル '+p+' と前面の番号の対応は実機未確認です。')));
            lines.push(E('div',{'class':'right'},[cancel,text(' '),yes]));
            ui.showModal(title,lines);
            open=yes;
        }
        function edit(c,policy){
            if(busy||open||!writable||!policy?.supported||!policy.disconnected||!idle(c))return;
            seq++;
            const name='ポート '+c.port;
            const field=E('select',{id:'ep-priority','class':'cbi-input-select'},
                priorities.map((label,i)=>E('option',{value:String(i)},text(label+' ('+i+')'))));
            field.value=String(policy.priority);
            const input=E('input',{type:'number',min:'3',max:'30',step:'0.2',id:'ep-limit',
                'class':'cbi-input-text','aria-describedby':'ep-limit-help',inputmode:'decimal'});
            input.value=(policy.limit/1000).toFixed(1);
            const summary=E('p',{'aria-live':'polite',id:'ep-policy-preview'});
            const close=()=>{open=false;ui.hideModal();};
            const cancel=button('キャンセル','',()=>{close();refresh();});
            const save=button('設定を反映','cbi-button-apply',async()=>{
                if(busy||open!==save||!preview())return;
                const pr=Number(field.value), mw=parseLimit(input.value);
                busy=true;save.disabled=true;cancel.disabled=true;close();
                time.textContent='設定を確認中…';
                try{
                    const ans=await configure(c.port,c.state,policy.priority,policy.limit,pr,mw,true);
                    if(ans?.ok&&['verified','unchanged'].includes(ans.result)){
                        ui.addNotification(null,E('p',{},text(name+' の設定を確認しました。優先度 '+priorities[pr]+'、最大電力 '+watts(mw))),'info');
                    }else{
                        const reason={unsaved:'機器に反映しましたが、保存を確認できません。',profile:'保存済みの設定を読み取れません。',busy:'別の操作が進行中です。',management:'管理回線を確認してください。',
                            stale:'表示後に設定が変わりました。',busyport:'接続または給電状態が変わりました。',
                            invalid:'設定値が範囲外です。',mode:'現在の電力制御方式では変更できません。',
                            identity:'機種を確認できません。',unavailable:'給電コントローラーの状態を確認できません。'};
                        notify(name+'　'+(reason[ans?.result]||'一部だけ反映された可能性があります。')+' 最新の値を確認してください。');
                    }
                }catch(e){notify(name+' の応答が途切れました。一部だけ反映された可能性があります。最新の値を確認してください。');}
                finally{busy=false;await refresh();}
            },true);
            function preview(){
                const mw=parseLimit(input.value), pr=Number(field.value);
                const valid=mw!==null && Number.isInteger(pr) && pr>=0 && pr<=3;
                const changes=[];
                if(pr!==policy.priority)changes.push('優先度 '+priorities[policy.priority]+' → '+priorities[pr]);
                if(mw!==policy.limit&&mw!==null)changes.push('最大電力 '+watts(policy.limit)+' → '+watts(mw));
                input.setAttribute('aria-invalid',String(!valid));
                const pending=policy.savedLimit>0 && (policy.savedLimit!==policy.limit||policy.savedPriority!==policy.priority);
                save.disabled=!valid||(changes.length===0&&!pending);
                if(pending&&!changes.length)changes.push('表示中の値で前回の保存内容を置き換えます。');
                summary.textContent=valid?(changes.join('　')||'設定に変更はありません。'):'3.0〜30.0 W の範囲で 0.2 W 刻みで入力してください。';
                return !save.disabled;
            }
            field.addEventListener('change',preview);
            input.addEventListener('input',preview);
            preview();
            const lines=[E('p',{},text('給電のON・OFFは変わりません。')),
                E('p',{},[E('label',{'for':'ep-priority'},text('給電優先度　')),field]),
                E('p',{},[E('label',{'for':'ep-limit'},text('最大電力　　')),input,text(' W')]),
                E('p',{id:'ep-limit-help'},text('3.0〜30.0 W（0.2 W 刻み）。')),
                summary];
            if(!c.checked)lines.push(el('p','','このチャンネルと前面番号の対応は実機未確認です。'));
            lines.push(E('div',{'class':'right'},[cancel,text(' '),save]));
            ui.showModal(name+' のPoE設定',lines);
            open=save;
        }
        function draw(d){
            const items=[],job=d&&d.job,pd=d&&d.poe;
            if(job&&(job.busy||job.age<120||job.result==='failed')){
                let msg=resultText[job.result]||'状態を確認中です。';
                if(job.result==='restored'&&pd)msg+=pd.ports[job.port-1].state===2?' 給電中です。':' 接続機器への給電を待っています。';
                items.push(el('div','p-msg'+(['failed','uncertain','interrupted'].includes(job.result)?' warn':''),'ポート '+job.port+'　'+msg));
            }
            const profile=d&&d.automatic;
            const verified=profile&&pd&&profile.target===pd.budget;
            if(profile){
                const line=profile.model+'　起動時の自動設定　'+watts(profile.target)+'　'+
                    (profile.result==='applied'?watts(profile.prior)+' から変更済み':'設定済みのため書き込みなし');
                items.push(el('div','p-note',line));
            }
            if(!profile||(pd&&!verified))
                items.push(el('div','p-msg warn',profile?'現在の給電上限が機種の設定と一致しません。':'起動時の給電上限を確認できません。システムログの gs316ep-budget を確認してください。'));
            if(!pd||pd.ports.length!==15||!(pd.budget>0)){
                items.push(el('div','p-msg warn','給電状態を取得できません。自動で再取得します。'));
                time.textContent='取得待ち';dom.content(body,items);return;
            }
            const active=pd.ports.filter(c=>c.enabled&&c.state===2).length;
            const faults=pd.ports.filter(c=>c.enabled&&[4,5].includes(c.state)).length;
            const percent=Math.round(pd.total*100/pd.budget);
            const blocked=!verified||!!(job&&job.busy)||!writable||!d.management;
            const card=(label,value,sub)=>E('div',{'class':'p-card'},[el('div','p-time',label),el('strong','',value),sub]);
            const meter=E('div',{'class':'p-meter'},[E('div',{style:'width:'+Math.min(100,percent)+'%'})]);
            items.push(E('div',{'class':'p-cards'},[
                card('使用電力 / 設定上限',watts(pd.total)+' / '+watts(pd.budget),meter),
                card('残りの電力',watts(Math.max(0,pd.budget-pd.total)),el('div','p-time','使用率 '+percent+'%')),
                card('給電中',active+' / 15',el('div','p-time','給電異常 '+faults+' 件'))]));
            if(!d.management)items.push(el('div','p-msg warn','管理インターフェースを確認できないため操作を停止しています。'));
            items.push(E('div',{'class':'p-map'},pd.ports.map(c=>E('div',{'class':'p-port '+color(c),title:status(c)+'　'+watts(c.power)},text(c.port)))));
            items.push(d.limits ? el('p','p-note','優先度と最大電力は、未接続で給電していないポートから変更できます。変更した値は本体に保存され、電源投入時に照合されます。') :
                el('div','p-msg warn','優先度と最大電力を取得できません。自動で再取得します。'));
            items.push(E('div',{'class':'p-row p-title'},['ポート','PoE','給電状態','リンク','電流','電力','優先度','最大電力','操作']
                .map((s,i)=>el('span',i===6?'p-priority':i>3?'p-num':'',s))));
            for(const c of pd.ports){
                const limit=d.limits?.[c.port-1], known=!!limit?.supported;
                const settings=button('設定','',()=>edit(c,limit),blocked||!known||!limit.storageOK||!limit.disconnected||!idle(c));
                settings.setAttribute('data-op','limits');
                settings.setAttribute('aria-label','ポート '+c.port+' のPoE設定');
                settings.title=!known?'設定値または制御方式を確認できません':!limit.carrierKnown?'リンク状態を確認できません。通信ポートが有効か確認してください。':!limit.disconnected||!idle(c)?'未接続・無給電のポートで変更できます':'優先度と最大電力を変更';
                const next=c.enabled?'disable':'enable';
                const toggle=button(verbs[next],c.enabled?'':'cbi-button-apply',()=>confirm(c,next),blocked);
                const cycle=button('リセット','',()=>confirm(c,'reset'),blocked||!c.enabled||c.state!==2);
                toggle.setAttribute('data-op',next);cycle.setAttribute('data-op','reset');
                items.push(E('div',{'class':'p-row '+color(c),'data-port':c.port,'data-state':c.state,'data-on':c.enabled?'1':'0','data-mw':c.power},[
                    el('strong','','#'+c.port),el('span','',c.enabled?'ON':'OFF'),el('span','p-dot '+color(c),status(c)),
                    el('span','',limit&&!limit.carrierKnown?'取得不可':c.link?'接続中':'未接続'),el('span','p-num',c.current+' mA'),el('strong','p-num',watts(c.power)),
                    E('span',{'class':'p-priority','data-key':'priority'},[el('span','p-mobile','優先度'),text(known?priorities[limit.priority]:'—')]),
                    E('span',{'class':'p-num p-limit','data-key':'limit'},[el('span','p-mobile','最大電力'),text(known?watts(limit.limit):'—')]),
                    E('div',{'class':'p-actions'},[settings,toggle,cycle])]));
            }
            if(d.limits?.some(v=>!v.storageOK))
                items.push(el('div','p-msg warn','保存設定を確認できないため優先度と最大電力の変更を停止しています。'));
            else for(const v of d.limits||[]){
                if(v.savedLimit>0&&(v.savedLimit!==v.limit||v.savedPriority!==v.priority||!v.supported))
                    items.push(el('div','p-msg warn','ポート '+v.port+' の現在値と保存値が一致しません。保存値は優先度 '+priorities[v.savedPriority]+'、最大電力 '+watts(v.savedLimit)+' です。'));
            }
            const untested=pd.ports.filter(c=>!c.checked).map(c=>c.port);
            const mapping=!d.limits?'前面番号の照合結果を取得できません。':untested.length===0?
                'この機器では前面1〜15番と給電チャンネルの一致を確認済みです。':
                '前面番号との対応が未確認のチャンネルは '+untested.join('・')+' 番です。';
            const unknown=(d.limits||[]).filter(c=>!c.carrierKnown).map(c=>c.port);
            if(unknown.length)items.push(el('p','p-note',unknown.join('・')+' 番はリンク状態を取得できないため、優先度と最大電力の変更を停止しています。'));
            items.push(el('p','p-note',mapping+'16番はSFPで、PoEの対象外です。ON・OFF の選択は保存されます。給電上限が 0 W で起動した場合は、OFF のポートを先に無効化します。リセットは給電中のみ使え、保存内容は変わりません。'));
            time.textContent=new Date().toLocaleTimeString()+' 更新';
            const focused=document.activeElement;
            const focusRow=focused&&focused.closest('[data-port]');
            const restore=focusRow&&[focusRow.dataset.port,focused.dataset.op];
            dom.content(body,items);
            if(restore){const b=body.querySelector('[data-port="'+restore[0]+'"] [data-op="'+restore[1]+'"]');if(b)b.focus({preventScroll:true});}
        }
        async function refresh(){
            if(open && (!open.isConnected || !open.getClientRects().length))open=false;
            if(busy||open||refreshing)return;
            refreshing=true;
            const rev=++seq;
            const data=await read().catch(()=>null);
            refreshing=false;
            if(rev===seq&&!busy&&!open)draw(data);
        }
        dom.content(root,[E('style',{},text(css)),E('div',{'class':'p-head'},[
            el('h2','','PoE管理'),E('div',{'class':'p-line'},[time,button('更新','',refresh)])]),body]);
        draw(initial);poll.add(refresh,4);return root;
    }
});
