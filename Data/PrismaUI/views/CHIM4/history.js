/* Read-only History commands and receipt-gated rendering. No requests, storage or mutation controls. */
(function () {
    'use strict';
    window.chim4HistoryVersion = 1;
    var opening = '', request = '', active = false, retired = false;
    var number = /^[1-9][0-9]{0,19}$/;
    var list = document.getElementById('history-list');
    // The scrolling part of the window, holding the list.
    var body = list.parentNode;
    var refresh = document.getElementById('history-refresh');
    var close = document.getElementById('history-close');

    // Decimal receipts stay exact even beyond JavaScript's integer precision.
    function newer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // Only navigation commands belonging to a native opening can leave the page.
    function command(action) {
        if (active && typeof window.chim4HistoryCommand === 'function') {
            var message = {action: action, opening: opening};
            if (action === 'refresh') { message.request = request; }
            window.chim4HistoryCommand(JSON.stringify(message));
        }
    }

    // A closed/older opening or refresh cannot restore rows, even after an asynchronous interop delay.
    window.chim4HistorySetState = function (json) {
        var data;
        try { data = JSON.parse(json); } catch (error) { return; }
        if (!data || typeof data.opening !== 'string' || !number.test(data.opening)
            || typeof data.request !== 'string' || !number.test(data.request)
            || ['loading', 'ready', 'error', 'closed'].indexOf(data.status) < 0) { return; }
        var first = newer(data.opening, opening);
        if (first) {
            if (data.status !== 'loading') { return; }
            opening = data.opening;
            request = '';
            active = true;
            retired = false;
            refresh.focus();
        } else if (data.opening !== opening || !active || (retired && data.status !== 'closed')) { return; }
        if (newer(request, data.request)) { return; }
        request = data.request;
        // A live update replaces rows that are still shown: the reader keeps their place, and one who
        // was at the end stays at the end, where the new line appears.
        var hadRows = list.childElementCount > 0;
        var scrollTop = body.scrollTop;
        var atEnd = body.scrollTop + body.clientHeight >= body.scrollHeight - 4;
        list.textContent = '';
        document.getElementById('loading-indicator').hidden = data.status !== 'loading';
        document.getElementById('empty-message').hidden = true;
        document.getElementById('error-message').hidden = data.status !== 'error';
        if (data.status === 'closed') { active = false; return; }
        if (data.status !== 'ready') { return; }
        if (!Array.isArray(data.items) || data.items.length > 100 || data.items.some(function (item) {
            return !item || typeof item.speaker !== 'string' || typeof item.text !== 'string'
                || typeof item.gamets !== 'string' || ['player', 'npc'].indexOf(item.kind) < 0;
        })) {
            document.getElementById('error-message').hidden = false;
            return;
        }
        data.items.forEach(function (item) {
            var row = document.createElement('article');
            row.className = 'history-entry ' + item.kind;
            var header = document.createElement('div');
            header.className = 'entry-header';
            var speaker = document.createElement('span');
            speaker.className = 'entry-speaker';
            speaker.textContent = item.speaker;
            var time = document.createElement('span');
            time.className = 'entry-timestamp';
            time.textContent = /^\d{1,20}$/.test(item.gamets) ? 'Day ' + Math.floor(Number(item.gamets) / 10000000) : '';
            header.appendChild(speaker);
            header.appendChild(time);
            var text = document.createElement('div');
            text.className = 'entry-text';
            text.textContent = item.text;
            row.appendChild(header);
            row.appendChild(text);
            list.appendChild(row);
        });
        document.getElementById('empty-message').hidden = data.items.length !== 0;
        if (hadRows) {
            body.scrollTop = atEnd ? body.scrollHeight : scrollTop;
        }
    };
    // Refresh never reads a URL in the page; native code captures the ready session for each read.
    refresh.addEventListener('click', function () {
        if (!active || retired) { return; }
        // Advance locally before native receives the click, so an already queued old response is stale.
        var digits = request.split(''), i = digits.length - 1;
        while (i >= 0 && digits[i] === '9') { digits[i--] = '0'; }
        if (i < 0) { digits.unshift('1'); } else { digits[i] = String(Number(digits[i]) + 1); }
        var next = digits.join('');
        if (next.length > 20 || newer(next, '18446744073709551615')) { return; }
        request = next;
        list.textContent = '';
        document.getElementById('loading-indicator').hidden = false;
        document.getElementById('empty-message').hidden = true;
        document.getElementById('error-message').hidden = true;
        command('refresh');
    });
    // Escape and close both give input back to gameplay through the native owner.
    function closeHistory() {
        command('close');
        retired = true;
        list.textContent = '';
    }
    close.addEventListener('click', closeHistory);
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            closeHistory();
        }
    });
}());
