'use strict';
'require view';
'require dom';
'require network';
'require poll';
'require tools.gs316ep_ports as portStatus';

// Blob URLs live only for this document. Coalesce simultaneous requests for
// the same icon, and allow another attempt after a transient download error.
const icons = new Map();
function iconURL(url) {
    if (!icons.has(url)) {
        icons.set(url, fetch(url).then(function(response) {
            if (!response.ok)
                throw new Error('HTTP ' + response.status);
            return response.blob();
        }).then(function(blob) {
            return URL.createObjectURL(blob);
        }).catch(function() {
            icons.delete(url);
            return url;
        }));
    }
    return icons.get(url);
}

// Keep each live port icon mounted when only traffic counters change.
function updateGrid(container, next) {
    const grid = container.firstElementChild;
    if (!grid || !next || grid.childElementCount !== next.childElementCount) {
        dom.content(container, next);
        return;
    }

    Array.from(next.children).forEach(function(card, i) {
        const current = grid.children[i];
        if (current.childElementCount !== card.childElementCount ||
            current.firstElementChild.textContent !== card.firstElementChild.textContent) {
            current.replaceWith(card);
            return;
        }
        // LuCI renders link, network badges and counters in separate sections.
        Array.from(card.children).forEach(function(section, j) {
            const live = current.children[j];
            if (!live.isEqualNode(section))
                live.replaceWith(section);
        });
    });
}

return view.extend({
    load: function() {
        return network.flushCache().then(function() { return portStatus.load(); }).then(async function(data) {
            const grid = portStatus.render(data);
            if (!grid || !grid.childElementCount)
                throw new Error('ポート一覧が空です。');
            await Promise.all(Array.from(grid.querySelectorAll('img[data-gs316ep-icon]'), async function(img) {
                img.src = await iconURL(img.getAttribute('data-gs316ep-icon'));
            }));
            return grid;
        });
    },

    updatePorts: function(grid) {
        updateGrid(this.portNode, grid);
        dom.content(this.timeNode, '取得時刻: ' + new Date().toLocaleString() + '（10秒ごとに更新）');
    },

    refresh: function() {
        return this.load().then(L.bind(this.updatePorts, this)).catch(L.bind(function(error) {
            dom.content(this.timeNode, E('span', { 'class': 'alert-message warning' },
                '更新失敗。前回の値を表示しています。' + error.message));
        }, this));
    },

    render: function(data) {
        this.portNode = E('div');
        this.timeNode = E('p');
        this.updatePorts(data);
        poll.add(L.bind(this.refresh, this), 10);
        return E('div', {}, [
            E('h2', {}, 'ポート状態'),
            E('p', {}, '各ポートのリンク・速度・送受信量を表示します。このページを開いている間だけ、10秒ごとに取得します。'),
            E('p', {}, E('a', { href: L.url('admin/status/overview') }, '概要へ戻る')),
            this.timeNode,
            E('div', { 'class': 'cbi-section' }, [this.portNode])
        ]);
    },
    handleSaveApply: null,
    handleSave: null,
    handleReset: null
});
