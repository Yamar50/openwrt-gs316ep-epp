'use strict';
'require baseclass';

// The original badge sets src even on detached nodes. Only activate the
// image when a new card is actually needed, never during comparison.
function activate(card) {
    const img = card.querySelector('img[data-gs316ep-icon]');
    if (img)
        img.src = img.getAttribute('data-gs316ep-icon');
    return card;
}

function updatePart(current, next) {
    if (!current.isEqualNode(next))
        current.replaceWith(next);
}

function updateCard(current, next) {
    const oldBody = current.querySelector('.ifacebox-body');
    const newBody = next.querySelector('.ifacebox-body');
    const oldIcon = current.querySelector('img[data-gs316ep-icon]');
    const newIcon = next.querySelector('img[data-gs316ep-icon]');
    if (!oldBody?.firstElementChild || !newBody?.firstElementChild ||
        !oldIcon?.nextElementSibling || !newIcon?.nextElementSibling ||
        oldIcon.getAttribute('src') !== newIcon.getAttribute('data-gs316ep-icon')) {
        current.replaceWith(activate(next));
        return;
    }

    // Header, connection details (including uptime), and device/MAC text
    // are separate siblings. Neither the image nor its parent has to move.
    updatePart(current.firstElementChild, next.firstElementChild);
    updatePart(oldBody.firstElementChild, newBody.firstElementChild);
    updatePart(oldIcon.nextElementSibling, newIcon.nextElementSibling);
    if (oldIcon.title !== newIcon.title)
        oldIcon.title = newIcon.title;
}

return baseclass.extend({
    badge: function(renderBadge, url, ...fields) {
        const badge = renderBadge(null, ...fields);
        badge.querySelector('img').setAttribute('data-gs316ep-icon', url);
        return badge;
    },

    update: function(network, connections) {
        // First render or re-open after "Hide" replaced the section with
        // the loading indicator. The overview owns the section container.
        if (!this.network?.isConnected || !this.connections?.isConnected) {
            Array.from(network.children).forEach(activate);
            this.network = network;
            this.connections = connections;
            return E([network, connections]);
        }

        const cards = Array.from(network.children);
        cards.forEach((card, i) => {
            const current = this.network.children[i];
            if (current)
                updateCard(current, card);
            else
                this.network.appendChild(activate(card));
        });
        while (this.network.childElementCount > cards.length)
            this.network.lastElementChild.remove();

        if (!this.connections.isEqualNode(connections)) {
            this.connections.replaceWith(connections);
            this.connections = connections;
        }
        // status/index.js skips dom.content() on a null result.
        return null;
    }
});
