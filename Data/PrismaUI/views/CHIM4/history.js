/* Read-only History commands and receipt-gated rendering. No requests, storage or mutation controls.
   Version 2 groups lines under day headings with the time of day, keeps the shown rows while a Refresh
   reads, offers Retry inside the error and focuses the list on opening. */
(function () {
    'use strict';
    window.chim4HistoryVersion = 2;
    // The plugin's game clock: GameDaysPassed times ten million (SaveState::GAMETS_PER_DAY).
    var GAMETS_PER_DAY = 10000000;
    // The native view refuses more than this many lines, so a full list says it was cut.
    var MAX_ITEMS = 100;
    var opening = '', request = '', active = false, retired = false;
    var number = /^[1-9][0-9]{0,19}$/;
    var list = document.getElementById('history-list');
    // The scrolling part of the window, holding the list.
    var body = list.parentNode;
    var refresh = document.getElementById('history-refresh');
    var retry = document.getElementById('history-retry');
    var close = document.getElementById('history-close');
    var cap = document.getElementById('history-cap');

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

    // "Day 12" and "2:05 PM" from a gamets string; null for a value that is not a game time.
    function gameTime(gamets) {
        if (!/^\d{1,20}$/.test(gamets)) { return null; }
        var days = Number(gamets) / GAMETS_PER_DAY;
        if (!isFinite(days)) { return null; }
        var day = Math.floor(days);
        var minutes = Math.floor((days - day) * 24 * 60);
        var hour = Math.floor(minutes / 60) % 24;
        var minute = minutes % 60;
        var clock = (hour % 12 === 0 ? 12 : hour % 12) + ':' + (minute < 10 ? '0' : '') + minute + (hour < 12 ? ' AM' : ' PM');
        return {day: 'Day ' + day, clock: clock};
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
            list.textContent = '';
            // The list takes the focus, so arrows and Page Up/Down scroll at once.
            body.focus();
        } else if (data.opening !== opening || !active || (retired && data.status !== 'closed')) { return; }
        if (newer(request, data.request)) { return; }
        request = data.request;
        // A live update replaces rows that are still shown: the reader keeps their place, and one who
        // was at the end stays at the end, where the new line appears.
        var hadRows = list.childElementCount > 0;
        var scrollTop = body.scrollTop;
        var atEnd = body.scrollTop + body.clientHeight >= body.scrollHeight - 4;
        // A Refresh keeps the shown rows, dimmed, until its answer replaces them, so the list never flashes.
        if (data.status === 'loading' && hadRows) {
            list.classList.add('is-stale');
            list.setAttribute('aria-busy', 'true');
            return;
        }
        list.textContent = '';
        list.classList.remove('is-stale');
        list.removeAttribute('aria-busy');
        cap.hidden = true;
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
        var lastDay = null;
        data.items.forEach(function (item) {
            var when = gameTime(item.gamets);
            // A heading starts each game day; a line without a game time stays under the last one.
            if (when && when.day !== lastDay) {
                lastDay = when.day;
                var heading = document.createElement('h3');
                heading.className = 'history-day';
                heading.textContent = when.day;
                list.appendChild(heading);
            }
            var row = document.createElement('article');
            row.className = 'history-entry ' + item.kind;
            var header = document.createElement('div');
            header.className = 'entry-header';
            var speaker = document.createElement('span');
            speaker.className = 'entry-speaker';
            speaker.textContent = item.speaker;
            var time = document.createElement('span');
            time.className = 'entry-timestamp';
            time.textContent = when ? when.clock : '';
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
        cap.hidden = data.items.length < MAX_ITEMS;
        if (hadRows) {
            body.scrollTop = atEnd ? body.scrollHeight : scrollTop;
        }
    };
    // Refresh never reads a URL in the page; native code captures the ready session for each read.
    function refreshHistory() {
        if (!active || retired) { return; }
        // Advance locally before native receives the click, so an already queued old response is stale.
        var digits = request.split(''), i = digits.length - 1;
        while (i >= 0 && digits[i] === '9') { digits[i--] = '0'; }
        if (i < 0) { digits.unshift('1'); } else { digits[i] = String(Number(digits[i]) + 1); }
        var next = digits.join('');
        if (next.length > 20 || newer(next, '18446744073709551615')) { return; }
        request = next;
        // Rows already shown stay, dimmed, until the answer arrives; an empty or failed list shows Loading.
        if (list.childElementCount > 0) {
            list.classList.add('is-stale');
            list.setAttribute('aria-busy', 'true');
        } else {
            document.getElementById('loading-indicator').hidden = false;
            document.getElementById('empty-message').hidden = true;
            document.getElementById('error-message').hidden = true;
            // Retry is about to be hidden, so the list keeps the focus.
            body.focus();
        }
        command('refresh');
    }
    refresh.addEventListener('click', refreshHistory);
    retry.addEventListener('click', refreshHistory);
    // Escape and close both give input back to gameplay through the native owner.
    function closeHistory() {
        command('close');
        retired = true;
        list.textContent = '';
        cap.hidden = true;
    }
    close.addEventListener('click', closeHistory);
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            closeHistory();
        }
    });
}());
