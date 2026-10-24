/*
 * CHIM 4 MiniHUD view.
 *
 * Native -> web: window.chim4MiniHudRender(json) with a complete snapshot
 *   { revision, visible, state: "ready" | "cleared" | "unavailable" | "",
 *     sequence, found, truncated, scanLimited,
 *     entries: [{ name, ref, meters, state: "alive" | "dead" | "combat" }] }
 * A hidden snapshot has an empty state, no entries and zero counts.
 *
 * The list is a snapshot, not a live view: native captures it only when the
 * player switches the MiniHUD on or presses Refresh MiniHUD in the CHIM menu,
 * and clears it when the place, load or connection changes or a blocking
 * menu opens. This view only shows it: it sends nothing back, never talks to
 * the network, uses no timers and never takes focus or pointer input. Text
 * is set with textContent only.
 */
(function () {
    'use strict';

    var MAX_RENDER_JSON = 8192;
    var MAX_ENTRIES = 10;
    var MAX_RAW_NAME_CHARS = 512;
    var MAX_NAME_CHARS = 32;
    var MAX_METERS = 100000;
    var STATES = ['ready', 'cleared', 'unavailable'];
    var ACTOR_STATES = { alive: 'Alive', dead: 'Dead', combat: 'In combat' };
    var MESSAGES = {
        empty: 'No NPCs nearby when this snapshot was taken.',
        cleared: 'Snapshot cleared: the area, game, connection or menus changed. Use Refresh MiniHUD in the CHIM menu.',
        unavailable: 'Nearby NPCs could not be read. Try Refresh MiniHUD in the CHIM menu.'
    };

    var el = {
        root: document.getElementById('minihud'),
        count: document.getElementById('minihud-count'),
        label: document.getElementById('minihud-label'),
        message: document.getElementById('minihud-message'),
        list: document.getElementById('minihud-list'),
        truncated: document.getElementById('minihud-truncated'),
        scan: document.getElementById('minihud-scan')
    };

    var lastRevision = -1;

    // A single display line: control characters become spaces and the text is
    // cut to max characters (whole code points).
    function cleanLine(value, max) {
        var text = value.replace(/[\u0000-\u001F\u007F]+/g, ' ').trim();
        var chars = Array.from(text);
        if (chars.length <= max) {
            return text;
        }
        return chars.slice(0, max).join('') + '…';
    }

    function isCount(value) {
        // Revisions, capture numbers and counts are non-negative safe integers.
        return typeof value === 'number' && Number.isSafeInteger(value) && value >= 0;
    }

    // Checks one entry and returns a clean copy, or null when it is mistyped.
    function normalizeEntry(entry) {
        if (!entry || typeof entry !== 'object' || Array.isArray(entry)) {
            return null;
        }
        if (typeof entry.name !== 'string' || entry.name.length > MAX_RAW_NAME_CHARS ||
            typeof entry.ref !== 'string' || !/^[0-9A-F]{8}$/.test(entry.ref) ||
            !isCount(entry.meters) || entry.meters > MAX_METERS ||
            !Object.prototype.hasOwnProperty.call(ACTOR_STATES, entry.state)) {
            return null;
        }
        return { name: cleanLine(entry.name, MAX_NAME_CHARS), ref: entry.ref, meters: entry.meters, state: entry.state };
    }

    // Checks a parsed snapshot and returns a clean copy, or null when anything
    // is missing, mistyped or contradictory (a repeated ref, a count below the
    // shown entries, or a truncation flag that does not match the counts).
    function normalize(data) {
        if (!data || typeof data !== 'object' || Array.isArray(data)) {
            return null;
        }
        if (!isCount(data.revision) || typeof data.visible !== 'boolean' || typeof data.state !== 'string' ||
            !isCount(data.sequence) || !isCount(data.found) || typeof data.truncated !== 'boolean' ||
            typeof data.scanLimited !== 'boolean' || !Array.isArray(data.entries) || data.entries.length > MAX_ENTRIES) {
            return null;
        }
        if (!data.visible) {
            return { revision: data.revision, visible: false, state: '', sequence: 0, found: 0, truncated: false, scanLimited: false, entries: [] };
        }
        if (STATES.indexOf(data.state) === -1) {
            return null;
        }
        if (data.state !== 'ready' && (data.entries.length > 0 || data.found !== 0 || data.truncated)) {
            return null;
        }
        var entries = [];
        var refs = {};
        for (var i = 0; i < data.entries.length; i++) {
            var entry = normalizeEntry(data.entries[i]);
            if (!entry || refs[entry.ref]) {
                return null;
            }
            refs[entry.ref] = true;
            entries.push(entry);
        }
        if (data.found < entries.length || data.truncated !== (data.found > entries.length)) {
            return null;
        }
        return {
            revision: data.revision,
            visible: true,
            state: data.state,
            sequence: data.sequence,
            found: data.found,
            truncated: data.truncated,
            scanLimited: data.state === 'ready' && data.scanLimited,
            entries: entries
        };
    }

    function setText(node, text) {
        // Avoids touching the DOM when nothing changed.
        if (node.textContent !== text) {
            node.textContent = text;
        }
    }

    // Builds the rows. A name shared by several people gets its reference, so
    // two people called the same are never shown as one.
    function renderList(entries) {
        var names = {};
        entries.forEach(function (entry) {
            var key = entry.name.toLowerCase();
            names[key] = (names[key] || 0) + 1;
        });
        while (el.list.firstChild) {
            el.list.removeChild(el.list.firstChild);
        }
        entries.forEach(function (entry) {
            var row = document.createElement('li');
            row.className = 'minihud-row ' + entry.state;
            var name = document.createElement('span');
            name.className = 'minihud-name' + (entry.name === '' ? ' unnamed' : '');
            name.textContent = entry.name === '' ? 'Unnamed' : entry.name;
            name.title = name.textContent;
            row.appendChild(name);
            // Kept outside the name, so cutting a long name never hides it.
            if (names[entry.name.toLowerCase()] > 1) {
                var ref = document.createElement('span');
                ref.className = 'minihud-ref';
                ref.textContent = entry.ref;
                row.appendChild(ref);
            }
            var meta = document.createElement('span');
            meta.className = 'minihud-meta';
            meta.appendChild(document.createTextNode('~' + entry.meters + ' m · '));
            var state = document.createElement('span');
            state.className = 'minihud-state';
            state.textContent = ACTOR_STATES[entry.state];
            meta.appendChild(state);
            row.appendChild(meta);
            el.list.appendChild(row);
        });
    }

    // Shows one snapshot. A hidden snapshot also clears every text and row, so
    // a later showing can never flash an older list.
    function apply(snap) {
        el.root.setAttribute('data-state', snap.state);
        if (!snap.visible) {
            el.root.hidden = true;
            renderList([]);
            el.list.hidden = true;
            setText(el.count, '');
            el.count.hidden = true;
            setText(el.label, '');
            setText(el.message, '');
            el.message.hidden = true;
            setText(el.truncated, '');
            el.truncated.hidden = true;
            el.scan.hidden = true;
            return;
        }
        var ready = snap.state === 'ready';
        setText(el.label, ready || snap.state === 'unavailable' ? 'Snapshot #' + snap.sequence + ' · not live' : 'No snapshot');
        // A limited scan only counts the people it checked, so the count is a lower bound.
        setText(el.count, ready ? String(snap.found) + (snap.scanLimited ? '+' : '') : '');
        el.count.hidden = !ready;
        var message = '';
        if (!ready) {
            message = MESSAGES[snap.state];
        } else if (snap.entries.length === 0) {
            message = MESSAGES.empty;
        }
        setText(el.message, message);
        el.message.hidden = message === '';
        renderList(snap.entries);
        el.list.hidden = snap.entries.length === 0;
        var truncatedText = '';
        if (snap.truncated) {
            truncatedText = snap.scanLimited
                ? 'Showing ' + snap.entries.length + ' of ' + snap.found + ' found · nearest among those checked.'
                : 'Showing the nearest ' + snap.entries.length + ' of ' + snap.found + '.';
        }
        setText(el.truncated, truncatedText);
        el.truncated.hidden = !snap.truncated;
        el.scan.hidden = !snap.scanLimited;
        el.root.hidden = false;
    }

    // Entry point for native snapshots. Returns true only when the snapshot was
    // valid and newer than the one on screen.
    window.chim4MiniHudRender = function (json) {
        if (typeof json !== 'string' || json.length > MAX_RENDER_JSON) {
            return false;
        }
        var data;
        try {
            data = JSON.parse(json);
        } catch (e) {
            return false;
        }
        var snap = normalize(data);
        if (!snap || snap.revision <= lastRevision) {
            return false;
        }
        lastRevision = snap.revision;
        apply(snap);
        return true;
    };

    apply({ visible: false, state: '' });
}());
