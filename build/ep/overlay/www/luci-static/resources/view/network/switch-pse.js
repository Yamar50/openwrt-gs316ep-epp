'use strict';
'require view';
'require rpc';
'require ui';
const get = rpc.declare({object:'switch.pse',method:'status'});
const set = rpc.declare({object:'switch.pse',method:'admin',params:['port','action']});
return view.extend({
 load: function() { return get(); },
 render: function(data) {
   const rows = [E('tr',{},['ポート','現在の状態','操作'].map(x=>E('th',{},x)))];
   for (const row of data.ports) {
     const normal = (row.status||'').match(/Admin State: (enabled|disabled)/);
     const on = normal && normal[1] === 'enabled';
     const label = on ? '給電を停止' : '給電を許可';
     const btn = E('button',{'type':'button','class':'btn','disabled':!normal || !L.hasViewPermission() || null,
       'click':async function(){
         if(!window.confirm(row.port+' 番の'+label+'しますか？')) return;
         btn.disabled=true;
         try {
           const r=await set(row.port,on?'disable':'enable');
           if(!r.ok) throw new Error('設定の読み戻しに失敗しました');
           location.reload();
         } catch(e) { ui.addNotification(null,E('p',{},e.message)); btn.disabled=false; }
       }},label);
     rows.push(E('tr',{},[E('td',{},String(row.port)),E('td',{},E('pre',{},row.status || '取得できません')),E('td',{},btn)]));
   }
   return E('div',{},[E('h2',{},'PoE'),E('p',{},'操作は現在の起動中のみ有効です。電力の単位は mW です。'),E('table',{'class':'table'},rows)]);
 },
 handleSaveApply:null,handleSave:null,handleReset:null
});
