/* Background Life page. Every value comes from the native view through chim4BglSetState and
   chim4BglSetWrite; every action goes back through chim4BglCommand. The page makes no requests and
   keeps no storage. Commands from an earlier opening, and answers to an earlier read, are ignored.

   Commands, each with the opening of the last state:
     {"action": "close"}                       close the page
     {"action": "refresh", "request"}          read the roster again
     {"action": "enrol", "write"}              enrol the NPC under the crosshair
     {"action": "remove", "write", "id"}       take NPC id off the roster
     {"action": "server" | "serverHistory"}    close and open the server's page (or its History)
*/
(function () {
    'use strict';
    window.chim4BglVersion = 1;
    var STATES = {travel: 'Travelling', stay: 'Kept by Background Life', own: 'Own routine'};
    var STAY_WORDS = {sleep: 'Sleeping at', eat: 'Eating at', work: 'Working at', socialize: 'With others at', relax: 'Staying at'};
    var MESSAGES = {
        error: 'Background Life is unavailable.',
        stale: 'The server follows another game. Load the save again, then refresh.',
        unsupported: "This server doesn't offer the in-game roster yet. Update the server, or use Open on server."
    };
    var RUN_NOW_HELP = "Run now isn't available in game yet. Use Open on server.";
    var number = /^(0|[1-9][0-9]{0,19})$/;
    var characterId = /^[1-9][0-9]{0,18}$/;
    var opening = '', request = '', write = '0', active = false, retired = false, pendingWrite = '';
    var npcs = [], target = null, selectedId = '', currentTab = 'roster';
    var panel = document.getElementById('bgl-panel');
    var rows = document.getElementById('bgl-rows');
    var status = document.getElementById('bgl-status');
    var enrol = document.getElementById('bgl-enrol');
    var tabs = Array.prototype.slice.call(document.querySelectorAll('.bgl-tab'));
    var sections = {roster: document.getElementById('bgl-roster'), map: document.getElementById('bgl-map'), history: document.getElementById('bgl-history')};
    // The map tab's renderer (bgl_map.js), when this build ships it.
    var map = window.ChimBglMap ? window.ChimBglMap.create(sections.map, {onOpen: openInRoster}) : null;

    // Decimal receipts stay exact even beyond JavaScript's integer precision.
    function newer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // The next decimal receipt after value, or '' past the 64-bit range.
    function next(value) {
        var digits = (value || '0').split(''), i = digits.length - 1;
        while (i >= 0 && digits[i] === '9') { digits[i--] = '0'; }
        if (i < 0) { digits.unshift('1'); } else { digits[i] = String(Number(digits[i]) + 1); }
        var result = digits.join('');
        return result.length > 20 || newer(result, '18446744073709551615') ? '' : result;
    }

    function command(action, extra) {
        if (active && typeof window.chim4BglCommand === 'function') {
            var message = {action: action, opening: opening};
            Object.keys(extra || {}).forEach(function (key) { message[key] = extra[key]; });
            window.chim4BglCommand(JSON.stringify(message));
        }
    }

    function element(tag, className, text) {
        var node = document.createElement(tag);
        if (className) { node.className = className; }
        if (text !== undefined) { node.textContent = text; }
        return node;
    }

    function sentence(text) {
        return text ? text.charAt(0).toUpperCase() + text.slice(1) : '';
    }

    // What Background Life has the NPC do now, in words.
    function doing(npc) {
        var drive = npc.drive;
        if (!drive || !drive.action) { return 'On their own routine'; }
        var words = drive.action === 'travel' ? (drive.home ? 'Going home to' : 'Travelling to') : (STAY_WORDS[drive.intent] || 'Staying at');
        return words + ' ' + (drive.place || 'an unknown place') + (drive.status === 'proposed' ? ' (sending)' : '');
    }

    // Where the game says the NPC is now, when that adds to the server's last-seen place.
    function now(npc) {
        if (!npc.found) { return 'Not found in this game'; }
        var pos = npc.pos;
        if (pos.interior && pos.cell && pos.cell !== npc.place) { return 'Now indoors: ' + pos.cell; }
        if (pos.interior) { return 'Now indoors'; }
        if (pos.map === 'other' && pos.worldspace) { return 'Now in ' + pos.worldspace; }
        return '';
    }

    function when(clock) {
        return clock && clock.date ? clock.date + (clock.time ? ', ' + clock.time : '') : '';
    }

    // Checks one row as the native view builds it; a page never shows a row of another shape.
    function validNpc(npc) {
        return npc && typeof npc.id === 'string' && characterId.test(npc.id) && typeof npc.name === 'string'
            && typeof STATES[npc.state] === 'string' && typeof npc.found === 'boolean' && typeof npc.runPending === 'boolean'
            && npc.pos && ['skyrim', 'other', 'none'].indexOf(npc.pos.map) >= 0 && typeof npc.pos.x === 'number'
            && typeof npc.pos.y === 'number' && isFinite(npc.pos.x) && isFinite(npc.pos.y) && typeof npc.pos.interior === 'boolean'
            && typeof npc.pos.cell === 'string' && typeof npc.pos.worldspace === 'string' && typeof npc.pos.source === 'string'
            && (npc.place === null || typeof npc.place === 'string')
            && (npc.seen === null || (typeof npc.seen === 'object' && typeof npc.seen.near === 'boolean'))
            && (npc.lastRun === null || typeof npc.lastRun === 'object')
            && (npc.drive === null || typeof npc.drive === 'object');
    }

    function showMessage(text, retry) {
        document.getElementById('bgl-message-text').textContent = text;
        document.getElementById('bgl-retry').hidden = !retry;
        document.getElementById('bgl-message').hidden = false;
    }

    function setBusy(busy) {
        panel.classList.toggle('is-stale', busy);
        if (busy) { panel.setAttribute('aria-busy', 'true'); } else { panel.removeAttribute('aria-busy'); }
    }

    function renderTarget() {
        var line = document.getElementById('bgl-target');
        line.textContent = '';
        enrol.hidden = true;
        if (!target) {
            line.textContent = 'To enrol an NPC, look at them, then open this page.';
            return;
        }
        line.appendChild(document.createTextNode('Under the crosshair: '));
        line.appendChild(element('strong', '', target.name || 'Unnamed NPC'));
        if (target.enrolled) {
            line.appendChild(document.createTextNode(' (on the roster)'));
            return;
        }
        enrol.hidden = false;
        enrol.disabled = pendingWrite !== '';
        enrol.textContent = 'Enrol ' + (target.name || 'NPC');
    }

    function renderRows() {
        rows.textContent = '';
        npcs.forEach(function (npc) {
            var row = element('tr');
            row.dataset.id = npc.id;
            if (npc.id === selectedId) { row.className = 'is-selected'; }
            var name = element('td', 'bgl-name');
            var title = element('strong', '', npc.name);
            title.tabIndex = -1;
            name.appendChild(title);
            name.appendChild(element('small', '', '#' + npc.id));
            row.appendChild(name);

            var modes = element('td');
            modes.textContent = sentence([npc.schedule, npc.control, npc.relation].filter(Boolean).join(' · '));
            row.appendChild(modes);

            var state = element('td');
            var badge = element('span', 'bgl-state-badge bgl-' + npc.state, STATES[npc.state]);
            state.appendChild(badge);
            state.appendChild(element('small', '', doing(npc)));
            row.appendChild(state);

            var seen = element('td');
            seen.appendChild(element('span', '', npc.seen === null ? 'No position yet' : (npc.place || 'Unknown place')));
            if (npc.seen !== null) {
                seen.appendChild(element('small', '', when(npc.seen) + (npc.seen.near ? ' · near the player' : '')));
            }
            if (now(npc)) { seen.appendChild(element('small', 'bgl-now', now(npc))); }
            row.appendChild(seen);

            var run = element('td');
            if (npc.lastRun === null) {
                run.textContent = 'Never';
            } else {
                var label = npc.lastRun.status === 'done' ? (npc.lastRun.trigger === 'manual' ? 'Done (Run now)' : 'Done') : 'Invalid answer';
                run.appendChild(element('span', '', label));
                run.appendChild(element('small', '', when(npc.lastRun)));
            }
            row.appendChild(run);

            var actions = element('td', 'bgl-actions');
            var runNow = element('button', 'btn-action', npc.runPending ? 'Queued' : 'Run now');
            runNow.type = 'button';
            runNow.disabled = true;
            runNow.title = npc.runPending ? 'A run is already queued.' : RUN_NOW_HELP;
            actions.appendChild(runNow);
            // Only the confirming Remove inside the row is red.
            var remove = element('button', 'btn-action', 'Remove…');
            remove.type = 'button';
            remove.disabled = !npc.found || pendingWrite !== '';
            remove.title = npc.found ? 'Take ' + npc.name + ' off the Background Life roster' : 'This NPC is not in this game.';
            remove.addEventListener('click', function () { askRemove(actions, npc); });
            actions.appendChild(remove);
            row.appendChild(actions);
            rows.appendChild(row);
        });
        document.getElementById('bgl-roster').querySelector('.bgl-table-wrap').hidden = npcs.length === 0;
    }

    // Remove asks once, inside the row; Cancel or Escape puts the buttons back.
    function askRemove(cell, npc) {
        cell.textContent = '';
        cell.classList.add('is-confirming');
        cell.appendChild(element('span', 'bgl-confirm-text', 'Remove ' + npc.name + '?'));
        var yes = element('button', 'btn-danger', 'Remove');
        yes.type = 'button';
        var no = element('button', 'btn-action', 'Cancel');
        no.type = 'button';
        yes.addEventListener('click', function () { startWrite('remove', npc); });
        no.addEventListener('click', function () { renderRows(); focusRow(npc.id); });
        cell.appendChild(yes);
        cell.appendChild(no);
        no.focus();
    }

    function startWrite(action, npc) {
        if (!active || retired || pendingWrite !== '') { return; }
        var serial = next(write);
        if (!serial) { return; }
        write = serial;
        pendingWrite = serial;
        status.textContent = action === 'enrol' ? 'Enrolling ' + (target ? target.name : 'NPC') + '...' : 'Removing ' + npc.name + '...';
        renderRows();
        renderTarget();
        command(action, action === 'remove' ? {write: serial, id: npc.id} : {write: serial});
    }

    function focusRow(id) {
        var row = rows.querySelector('tr[data-id="' + id + '"] strong');
        if (row) { row.focus(); }
    }

    // A pin or list entry of the map opens that NPC's row in the roster.
    function openInRoster(id) {
        selectedId = id;
        selectTab('roster');
        renderRows();
        var row = rows.querySelector('tr[data-id="' + id + '"]');
        if (row) {
            row.scrollIntoView({block: 'nearest'});
            focusRow(id);
        }
    }

    function selectTab(name, focus) {
        currentTab = name;
        tabs.forEach(function (tab) {
            var on = tab.dataset.tab === name;
            tab.setAttribute('aria-selected', on ? 'true' : 'false');
            tab.tabIndex = on ? 0 : -1;
            if (on && focus) { tab.focus(); }
        });
        Object.keys(sections).forEach(function (key) { sections[key].hidden = key !== name || !document.getElementById('bgl-message').hidden; });
        if (name === 'map' && map) { map.show(); }
    }

    window.chim4BglSetState = function (json) {
        var data;
        try { data = JSON.parse(json); } catch (error) { return; }
        if (!data || typeof data.opening !== 'string' || !number.test(data.opening)
            || typeof data.request !== 'string' || !number.test(data.request)
            || ['loading', 'ready', 'error', 'stale', 'unsupported', 'closed'].indexOf(data.status) < 0) { return; }
        if (newer(data.opening, opening)) {
            if (data.status !== 'loading') { return; }
            opening = data.opening;
            request = '';
            active = true;
            retired = false;
            pendingWrite = '';
            npcs = [];
            target = null;
            selectedId = '';
            status.textContent = '';
            rows.textContent = '';
            if (map) { map.clear(); }
            selectTab('roster');
            document.getElementById('bgl-tab-roster').focus();
        } else if (data.opening !== opening || !active || (retired && data.status !== 'closed')) { return; }
        if (newer(request, data.request)) { return; }
        request = data.request;
        document.getElementById('bgl-loading').hidden = true;
        document.getElementById('bgl-message').hidden = true;
        if (data.status === 'closed') {
            active = false;
            rows.textContent = '';
            if (map) { map.clear(); }
            return;
        }
        if (data.status === 'loading') {
            // Rows already shown stay, dimmed, until the answer replaces them.
            if (npcs.length > 0) {
                setBusy(true);
            } else {
                document.getElementById('bgl-loading').hidden = false;
            }
            return;
        }
        setBusy(false);
        var payload = data.data;
        if (data.status !== 'ready' || !payload || !Array.isArray(payload.npcs) || payload.npcs.length > 200
            || !payload.npcs.every(validNpc)
            || (payload.target !== null && (typeof payload.target !== 'object' || typeof payload.target.name !== 'string'))) {
            npcs = [];
            rows.textContent = '';
            if (map) { map.clear(); }
            showMessage(MESSAGES[data.status] || MESSAGES.error, true);
            selectTab(currentTab);
            return;
        }
        npcs = payload.npcs;
        target = payload.target;
        document.getElementById('bgl-truncated').hidden = payload.truncated !== true;
        renderTarget();
        renderRows();
        if (map) { map.setNpcs(npcs); }
        if (npcs.length === 0) {
            showMessage('No NPC is on the Background Life roster yet. To enrol one, look at them, open this page and choose Enrol.', false);
        }
        selectTab(currentTab);
    };

    window.chim4BglSetWrite = function (json) {
        var data;
        try { data = JSON.parse(json); } catch (error) { return; }
        if (!data || data.opening !== opening || !active || retired || typeof data.write !== 'string' || data.write !== pendingWrite
            || ['done', 'refused', 'unknown', 'not_sent'].indexOf(data.outcome) < 0 || typeof data.message !== 'string') { return; }
        pendingWrite = '';
        status.textContent = data.outcome === 'done' ? 'Saved. Reading the roster again...' : data.message;
        renderRows();
        renderTarget();
    };

    function refresh() {
        if (!active || retired) { return; }
        var serial = next(request);
        if (!serial) { return; }
        request = serial;
        if (npcs.length > 0) {
            setBusy(true);
        } else {
            document.getElementById('bgl-message').hidden = true;
            document.getElementById('bgl-loading').hidden = false;
        }
        command('refresh', {request: serial});
    }

    function closePage() {
        command('close');
        retired = true;
        rows.textContent = '';
        if (map) { map.clear(); }
    }

    function openServer(history) {
        command(history ? 'serverHistory' : 'server');
        retired = true;
    }

    document.getElementById('bgl-refresh').addEventListener('click', refresh);
    document.getElementById('bgl-retry').addEventListener('click', refresh);
    document.getElementById('bgl-close').addEventListener('click', closePage);
    document.getElementById('bgl-server').addEventListener('click', function () { openServer(false); });
    document.getElementById('bgl-history-server').addEventListener('click', function () { openServer(true); });
    enrol.addEventListener('click', function () { startWrite('enrol', null); });
    tabs.forEach(function (tab, index) {
        tab.addEventListener('click', function () { selectTab(tab.dataset.tab); });
        tab.addEventListener('keydown', function (event) {
            if (event.key === 'ArrowRight' || event.key === 'ArrowLeft') {
                event.preventDefault();
                var step = event.key === 'ArrowRight' ? 1 : tabs.length - 1;
                selectTab(tabs[(index + step) % tabs.length].dataset.tab, true);
            }
        });
    });
    document.addEventListener('keydown', function (event) {
        if (event.key !== 'Escape' && event.keyCode !== 27) { return; }
        event.preventDefault();
        var confirming = rows.querySelector('.is-confirming');
        if (confirming) {
            var id = confirming.parentNode.dataset.id;
            renderRows();
            focusRow(id);
            return;
        }
        closePage();
    });
}());
