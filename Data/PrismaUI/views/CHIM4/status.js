/*
 * CHIM 4 Status Bar view.
 *
 * Native -> web: window.chim4StatusRender(json) with a complete snapshot
 *   { revision, visible, connection: "online" | "offline" | "",
 *     activity: "none" | "ready" | "sending" | "waiting" | "voice" |
 *               "speaking" | "cancelling" | "cancelled" | "error" | "",
 *     target }
 * A hidden snapshot has empty connection, activity and target.
 *
 * Native state is authoritative and is only sent when it changed. This view
 * only shows it: it sends nothing back, never talks to the network, uses no
 * timers and never takes focus or pointer input. Text is set with
 * textContent only.
 */
(function () {
    'use strict';

    var MAX_RENDER_JSON = 4096;
    var MAX_TARGET_CHARS = 40;

    // Badge text, badge colour and which icons light up for each activity.
    var ACTIVITIES = {
        none: { label: 'No chat', tone: '', reply: '', voice: '' },
        ready: { label: 'Chat ready', tone: 'ready', reply: '', voice: '' },
        sending: { label: 'Sending', tone: 'busy', reply: 'active', voice: '' },
        waiting: { label: 'Awaiting reply', tone: 'busy', reply: 'active', voice: '' },
        voice: { label: 'Preparing voice', tone: 'busy', reply: 'on', voice: 'pending' },
        speaking: { label: 'Speaking', tone: 'speaking', reply: 'on', voice: 'active' },
        cancelling: { label: 'Cancelling', tone: 'busy', reply: 'pending', voice: '' },
        cancelled: { label: 'Cancelled', tone: '', reply: '', voice: '' },
        error: { label: 'Request failed', tone: 'fault', reply: 'fault', voice: '' }
    };

    var el = {
        root: document.getElementById('status'),
        link: document.getElementById('icon-link'),
        reply: document.getElementById('icon-reply'),
        voice: document.getElementById('icon-voice'),
        connection: document.getElementById('badge-connection'),
        activity: document.getElementById('badge-activity'),
        targetRow: document.getElementById('target-row'),
        target: document.getElementById('target-name')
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

    // Checks a parsed snapshot and returns a clean copy, or null when anything
    // is missing, mistyped or contradictory.
    function normalize(data) {
        if (!data || typeof data !== 'object' || Array.isArray(data)) {
            return null;
        }
        if (typeof data.revision !== 'number' || !Number.isSafeInteger(data.revision) || data.revision < 0) {
            return null;
        }
        if (typeof data.visible !== 'boolean' || typeof data.connection !== 'string' ||
            typeof data.activity !== 'string' || typeof data.target !== 'string' || data.target.length > 512) {
            return null;
        }
        if (!data.visible) {
            return { revision: data.revision, visible: false, connection: '', activity: '', target: '' };
        }
        if ((data.connection !== 'online' && data.connection !== 'offline') ||
            !Object.prototype.hasOwnProperty.call(ACTIVITIES, data.activity)) {
            return null;
        }
        return {
            revision: data.revision,
            visible: true,
            connection: data.connection,
            activity: data.activity,
            target: data.activity === 'none' ? '' : cleanLine(data.target, MAX_TARGET_CHARS)
        };
    }

    // Sets an icon's single state class (on, active, pending, fault or none).
    function setIcon(icon, stateClass) {
        var name = 'status-icon' + (stateClass ? ' ' + stateClass : '');
        if (icon.className !== name) {
            icon.className = name;
        }
    }

    function setText(node, text) {
        // Avoids touching the DOM when nothing changed.
        if (node.textContent !== text) {
            node.textContent = text;
        }
    }

    // Shows one snapshot. A hidden snapshot also clears every text, so a later
    // showing can never flash an older person or state.
    function apply(snap) {
        if (!snap.visible) {
            el.root.hidden = true;
            setText(el.connection, '');
            setText(el.activity, '');
            setText(el.target, '');
            el.targetRow.hidden = true;
            setIcon(el.link, '');
            setIcon(el.reply, '');
            setIcon(el.voice, '');
            el.root.setAttribute('data-connection', 'offline');
            el.root.setAttribute('data-activity', 'none');
            return;
        }
        var activity = ACTIVITIES[snap.activity];
        var online = snap.connection === 'online';
        setIcon(el.link, online ? 'on' : 'fault');
        setIcon(el.reply, activity.reply);
        setIcon(el.voice, activity.voice);
        setText(el.connection, online ? 'Online' : 'Offline');
        el.connection.className = 'badge connection-badge ' + snap.connection;
        setText(el.activity, activity.label);
        el.activity.className = 'badge activity-badge' + (activity.tone ? ' ' + activity.tone : '');
        setText(el.target, snap.target);
        el.target.title = snap.target;
        el.targetRow.hidden = snap.target === '';
        el.root.setAttribute('data-connection', snap.connection);
        el.root.setAttribute('data-activity', snap.activity);
        el.root.hidden = false;
    }

    // Entry point for native snapshots. Returns true only when the snapshot was
    // valid and newer than the one on screen.
    window.chim4StatusRender = function (json) {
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

    apply({ visible: false });
}());
