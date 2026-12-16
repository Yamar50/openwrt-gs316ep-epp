'use strict';
'require view';
'require dom';
'require poll';
'require tools.gs316ep_memory as memoryStatus';
'require tools.gs316ep_storage as storageStatus';

return view.extend({
    load: function() {
        // Storage loads [system.info, luci.getMountPoints]. Share its snapshot.
        return storageStatus.load();
    },

    updateResources: function(data) {
        var info = data[0] || {};
        var mounts = Array.isArray(data[1]);
        var memoryOK = info.memory && info.memory.total > 0;
        var storageOK = info.root && info.root.total > 0 && info.tmp && info.tmp.total > 0;
        dom.content(this.memoryNode, memoryOK ? memoryStatus.render(info) :
            E('p', { 'class': 'alert-message warning' }, 'メモリー情報を取得できません。'));
        dom.content(this.storageNode, storageOK ? storageStatus.render([info, mounts ? data[1] : []]) :
            E('p', { 'class': 'alert-message warning' }, 'ストレージ情報を取得できません。'));
        if (storageOK && !mounts)
            this.storageNode.appendChild(E('p', { 'class': 'alert-message warning' },
                '追加のマウント情報を取得できません。'));
        dom.content(this.timeNode, '最終更新 ' + new Date().toLocaleString() + '（10秒ごとに更新）');
    },

    render: function(data) {
        this.timeNode = E('p');
        this.memoryNode = E('div');
        this.storageNode = E('div');
        this.updateResources(data);
        poll.add(L.bind(function() {
            return this.load().then(L.bind(this.updateResources, this));
        }, this), 10);
        return E('div', {}, [
            E('h2', {}, 'メモリーとストレージ'),
            E('p', {}, E('a', { href: L.url('admin/status/overview') }, '概要へ戻る')),
            this.timeNode,
            E('div', { 'class': 'cbi-section' }, [ E('h3', {}, memoryStatus.title), this.memoryNode ]),
            E('div', { 'class': 'cbi-section' }, [ E('h3', {}, storageStatus.title), this.storageNode ])
        ]);
    },

    handleSaveApply: null,
    handleSave: null,
    handleReset: null
});
