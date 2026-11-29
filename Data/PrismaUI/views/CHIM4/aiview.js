/*
 * Read-only Terminator View rendering. Native code pushes state in; the page sends nothing out and stores nothing.
 * Native -> web:
 *   window.chim4NpcViewSetState(json) {"opening", "request", "status", "data"}  what the view shows
 *   window.chim4NpcViewSetLayout(json) {"profile"}  whether the Profile & LLMs group is unfolded;
 *     the CHIM menu switch changes it, so the passive view never needs the mouse or the keyboard.
 */
(function () {
    'use strict';
    window.chim4NpcViewVersion = 2;

    var NUMBER = /^[1-9][0-9]{0,19}$/;
    var STATUSES = ['loading', 'none', 'unavailable', 'ready', 'closed'];
    var STATUS_TEXT = {
        loading: 'Reading NPC information...',
        none: 'No NPC targeted.',
        unavailable: 'NPC information is unavailable.'
    };
    var MAP_NAMES = ['identity', 'profile', 'models', 'settings', 'bio'];
    var MAX_JSON_LENGTH = 262144;
    var MAX_ROWS = 16;
    var MAX_NAME_LENGTH = 80;
    var MAX_LABEL_LENGTH = 60;
    var MAX_VALUE_LENGTH = 240;
    var MAX_BIO_LENGTH = 1200;

    var opening = '', request = '', active = false;
    var targetBar = document.getElementById('target-bar');
    var statusLine = document.getElementById('view-status');
    var targetMeta = document.getElementById('target-meta');
    var nameLine = document.getElementById('npc-name');
    var panels = ['config-panel', 'settings-panel', 'bio-panel'].map(function (id) {
        return document.getElementById(id);
    });
    var profileBody = document.getElementById('profile-group-body');
    var profileFold = document.getElementById('profile-fold');
    var profileFolded = document.getElementById('profile-folded');

    // Decimal receipts stay exact even beyond JavaScript's integer precision.
    function newer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // Long text is cut with an ellipsis because a passive view cannot scroll.
    // A cut never leaves half of a two-unit character behind.
    function clip(text, limit) {
        if (text.length <= limit) { return text; }
        var last = text.charCodeAt(limit - 1);
        var end = last >= 0xD800 && last <= 0xDBFF ? limit - 1 : limit;
        return text.slice(0, end) + '…';
    }

    // Ready data must carry a name and five maps of text labels to text values.
    // Anything else is treated as unavailable rather than shown in part.
    function validData(data) {
        if (!data || typeof data !== 'object' || Array.isArray(data) || typeof data.name !== 'string') {
            return false;
        }
        return MAP_NAMES.every(function (mapName) {
            var map = data[mapName];
            return map && typeof map === 'object' && !Array.isArray(map)
                && Object.keys(map).every(function (label) { return typeof map[label] === 'string'; });
        });
    }

    // Writes one map as label and value rows using text nodes only, never markup.
    // Rows past the limit are counted in a note so the cut is visible.
    function fillRows(mapName, map, valueLimit) {
        var rows = document.getElementById(mapName + '-rows');
        var labels = Object.keys(map);
        labels.slice(0, MAX_ROWS).forEach(function (label) {
            var row = document.createElement('div');
            row.className = 'row';
            var labelText = document.createElement('span');
            labelText.className = 'row-label';
            labelText.textContent = clip(label, MAX_LABEL_LENGTH);
            var valueText = document.createElement('span');
            valueText.className = 'row-value';
            valueText.textContent = clip(map[label], valueLimit);
            row.appendChild(labelText);
            row.appendChild(valueText);
            rows.appendChild(row);
        });
        if (labels.length === 0 || labels.length > MAX_ROWS) {
            var note = document.createElement('div');
            note.className = 'rows-note';
            note.textContent = labels.length === 0 ? 'Not provided.' : '+' + (labels.length - MAX_ROWS) + ' more';
            rows.appendChild(note);
        }
    }

    // Shows exactly one state. Earlier NPC text is always removed first,
    // so loading, no target, unavailable and closed never leave old values on screen.
    function render(status, data) {
        nameLine.textContent = '';
        targetMeta.textContent = '';
        MAP_NAMES.forEach(function (mapName) {
            document.getElementById(mapName + '-rows').textContent = '';
        });
        if (status === 'ready' && !validData(data)) { status = 'unavailable'; }
        var ready = status === 'ready';
        panels.forEach(function (panel) {
            panel.hidden = status === 'closed';
            panel.querySelector('.panel-body').hidden = !ready;
            var message = panel.querySelector('.state-message');
            message.hidden = ready;
            message.textContent = status === 'none' ? 'Target an AI-enabled NPC' : (STATUS_TEXT[status] || '');
        });
        statusLine.textContent = STATUS_TEXT[status] || '';
        statusLine.hidden = status !== 'loading' && status !== 'unavailable';
        targetBar.hidden = status === 'closed';
        nameLine.textContent = data && typeof data.name === 'string' ? clip(data.name, MAX_NAME_LENGTH) : (status === 'none' ? 'No NPC targeted' : '');
        if (!ready) { return; }
        targetMeta.textContent = [data.identity.Race, data.identity.RefID].filter(function (value) {
            return typeof value === 'string' && value !== 'Unavailable';
        }).map(function (value) { return clip(value, 32); }).join(' · ');
        MAP_NAMES.forEach(function (mapName) {
            fillRows(mapName, data[mapName], mapName === 'bio' ? MAX_BIO_LENGTH : MAX_VALUE_LENGTH);
        });
    }

    // Folds or unfolds the Profile & LLMs group. Its rows are still filled while it is folded, so
    // unfolding shows the current NPC at once.
    function showProfile(shown) {
        profileBody.hidden = !shown;
        profileFolded.hidden = shown;
        profileFold.textContent = shown ? '-' : '+';
    }

    // Native layout entry point: {"profile": true | false}. Anything else is ignored, so the group
    // keeps its last state.
    window.chim4NpcViewSetLayout = function (json) {
        var layout;
        if (typeof json !== 'string' || json.length > 256) { return; }
        try { layout = JSON.parse(json); } catch (error) { return; }
        if (layout && typeof layout.profile === 'boolean') { showProfile(layout.profile); }
    };

    // Native state entry point. An older opening or request is ignored, and once an opening is
    // closed nothing more from that opening is shown, even if it arrives late.
    window.chim4NpcViewSetState = function (json) {
        var state;
        if (typeof json !== 'string' || json.length > MAX_JSON_LENGTH) { return; }
        try { state = JSON.parse(json); } catch (error) { return; }
        if (!state || typeof state.opening !== 'string' || !NUMBER.test(state.opening)
            || typeof state.request !== 'string' || !NUMBER.test(state.request)
            || STATUSES.indexOf(state.status) < 0) { return; }
        if (newer(state.opening, opening)) {
            opening = state.opening;
            request = '';
            active = true;
        } else if (state.opening !== opening || !active) { return; }
        if (state.status === 'closed') {
            active = false;
            render('closed');
            return;
        }
        if (newer(request, state.request)) { return; }
        request = state.request;
        render(state.status, state.data);
    };
}());
