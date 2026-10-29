/*
 * CHIM 4 chat view.
 *
 * Native -> web: window.chim4ChatRender(json) with a complete snapshot
 *   { revision, session, visible, target: null | { rid, name }, status,
 *     message, messages: [{ id, role, speaker, text }], canSend, canCancel,
 *     canOpenMenu (omitted by older builds, which hides the Menu button) }
 * Web -> native: window.chim4ChatCommand(json) with
 *   { action: "send" | "cancel" | "close" | "open_menu", session, text (send only) }
 *
 * Native state is authoritative. This view never fabricates replies and never
 * talks to the network.
 */
(function () {
    'use strict';

    var MAX_CHARS = 500;
    var MAX_LINES = 50;
    var MAX_INPUT_ENTRIES = 500;
    var MAX_RENDER_JSON = 262144;
    var MAX_SESSION_LEN = 128;
    var MAX_ID_LEN = 128;
    var MAX_NAME_CHARS = 80;
    var MAX_STATUS_CHARS = 300;
    var MAX_TEXT_CHARS = 4000;
    var SUBMIT_GUARD_MS = 2500;
    var CONTROL_RE = /[\u0000-\u001F\u007F]/;
    var STATUSES = ['idle', 'sending', 'cancelling', 'cancelled', 'error'];

    var el = {
        panel: document.getElementById('chat'),
        targetName: document.getElementById('chat-target-name'),
        close: document.getElementById('chat-close'),
        menu: document.getElementById('chat-menu'), // null with an older chat.html
        log: document.getElementById('chat-log'),
        empty: document.getElementById('chat-empty'),
        status: document.getElementById('chat-status'),
        voice: document.getElementById('chat-voice'),
        cancel: document.getElementById('chat-cancel'),
        input: document.getElementById('chat-input'),
        send: document.getElementById('chat-send'),
        hint: document.getElementById('chat-hint'),
        count: document.getElementById('chat-count')
    };
    el.narratorSelector = document.getElementById('narrator-selector');
    el.narratorList = document.getElementById('narrator-list');
    el.narratorRefresh = document.getElementById('narrator-refresh');
    var narratorListKey = '';
    el.openMic = document.getElementById('open-mic');
    el.autoStatus = document.getElementById('open-mic-status');
    el.autoSetup = document.getElementById('open-mic-setup');
    el.autoArm = document.getElementById('open-mic-arm');
    el.autoMute = document.getElementById('open-mic-mute');
    el.autoDisarm = document.getElementById('open-mic-disarm');

    var state = {
        rendered: false,
        revision: -1,
        session: '',
        visible: true,
        target: null,
        status: 'idle',
        message: '',
        messages: [],
        canSend: false,
        canCancel: false,
        canOpenMenu: null,       // null: native did not report it (older build)
        voiceInput: {busy: false, state: 'idle', reason: ''}
    };

    var pending = null;          // { session, text } of the last submitted draft
    var seenPlayerIds = {};      // player message ids already shown this session
    var nodesById = new Map();   // message id -> transcript element
    var submitting = false;      // short local guard against double submission
    var submitTimer = 0;
    var localNotice = '';        // shown until the next accepted native snapshot
    var autoPending = null;
    var autoTimer = 0;
    var autoNotice = '';
    var autoBlocked = false;
    var menuPending = false;     // one open_menu was sent; typing and Menu wait for native
    var menuTimer = 0;

    // Display tags are checked independently; they never replace the dialogue projection.
    function normalizeNarration(segments, dialogue) {
        if (segments === undefined) { return []; }
        if (!Array.isArray(segments) || segments.length < 1 || segments.length > 8) { return null; }
        var count = 0;
        var spoken = [];
        var clean = [];
        for (var i = 0; i < segments.length; i++) {
            var s = segments[i];
            if (!s || Object.keys(s).sort().join(',') !== 'kind,text' || ['dialogue', 'narration'].indexOf(s.kind) === -1
                || typeof s.text !== 'string' || s.text.trim() === '' || /[\u0000-\u001F\u007F]/.test(s.text)) { return null; }
            count += Array.from(s.text).length + (i === 0 ? 0 : 1);
            if (count > 400) { return null; }
            if (s.kind === 'dialogue') { spoken.push(s.text); }
            clean.push({kind: s.kind, text: s.text});
        }
        return spoken.length > 0 && spoken.join(' ') === dialogue ? clean : null;
    }

    // Each segment is textContent; even fictional markup remains inert display text.
    function renderNarration(body, segments, dialogue) {
        body.textContent = '';
        if (!segments || segments.length === 0) { body.textContent = dialogue; return; }
        segments.forEach(function (segment, index) {
            if (index > 0) { body.appendChild(document.createTextNode(' ')); }
            var part = document.createElement(segment.kind === 'narration' ? 'em' : 'span');
            part.textContent = (segment.kind === 'narration' ? 'Narration: ' : '') + segment.text;
            body.appendChild(part);
        });
    }

    function hasBridge() {
        return typeof window.chim4ChatCommand === 'function';
    }

    function codePointInfo(text) {
        var count = 0;
        var loneSurrogate = false;
        for (var i = 0; i < text.length; i++) {
            var c = text.charCodeAt(i);
            if (c >= 0xD800 && c <= 0xDBFF) {
                var next = i + 1 < text.length ? text.charCodeAt(i + 1) : 0;
                if (next >= 0xDC00 && next <= 0xDFFF) {
                    i++;
                } else {
                    loneSurrogate = true;
                }
            } else if (c >= 0xDC00 && c <= 0xDFFF) {
                loneSurrogate = true;
            }
            count++;
        }
        return { count: count, loneSurrogate: loneSurrogate };
    }

    function truncateChars(text, max) {
        if (text.length <= max) {
            return text;
        }
        var chars = Array.from(text);
        if (chars.length <= max) {
            return text;
        }
        return chars.slice(0, max).join('') + '…';
    }

    // Single-line display string: control characters become spaces.
    function cleanLine(value, max) {
        if (typeof value !== 'string') {
            return '';
        }
        return truncateChars(value.replace(/[\u0000-\u001F\u007F]+/g, ' ').trim(), max);
    }

    // Multi-line display string: keeps line feeds, drops other controls.
    function cleanText(value, max) {
        if (typeof value !== 'string') {
            return '';
        }
        var text = value.replace(/\r\n?/g, '\n').replace(/[\u0000-\u0009\u000B-\u001F\u007F]/g, '');
        return truncateChars(text, max);
    }

    function normalizeId(value) {
        if (typeof value === 'string' && value.length > 0 && value.length <= MAX_ID_LEN) {
            return value;
        }
        if (typeof value === 'number' && Number.isSafeInteger(value)) {
            return String(value);
        }
        return null;
    }

    function normalizeMessages(list) {
        if (!Array.isArray(list)) {
            return [];
        }
        var start = Math.max(0, list.length - MAX_INPUT_ENTRIES);
        var result = [];
        var ids = {};
        for (var i = start; i < list.length; i++) {
            var m = list[i];
            if (!m || typeof m !== 'object') {
                continue;
            }
            var id = normalizeId(m.id);
            if (id === null || ids[id] === true) {
                continue;
            }
            if (m.role !== 'player' && m.role !== 'npc') {
                continue;
            }
            if (typeof m.text !== 'string') {
                continue;
            }
            ids[id] = true;
            var segments = normalizeNarration(m.segments, m.text);
            if (segments === null || (m.role !== 'npc' && segments.length > 0)) { return null; }
            result.push({
                segments: segments,
                fromVoice: m.input === 'voice',
                id: id,
                role: m.role,
                speaker: cleanLine(m.speaker, MAX_NAME_CHARS),
                text: cleanText(m.text, MAX_TEXT_CHARS)
            });
        }
        if (result.length > MAX_LINES) {
            result = result.slice(result.length - MAX_LINES);
        }
        return result;
    }

    // Session is a positive safe integer from native, or a bounded string
    // ('' is the inactive sentinel). Native sends session 0 for its closed /
    // initial snapshot, so 0 is accepted only when visible is strictly false.
    // The type is kept as-is for commands.
    function isValidSession(value, visible) {
        if (typeof value === 'number') {
            if (value === 0) {
                return visible === false;
            }
            return Number.isSafeInteger(value) && value > 0;
        }
        return typeof value === 'string' && value.length <= MAX_SESSION_LEN;
    }

    function isInactiveSession(value) {
        return value === '' || value === 0;
    }

    // Native alone owns capture and device/HTTP work; the page accepts only closed status data.
    // Unknown status metadata is rejected rather than presented as an active recording.
    function normalizeVoiceInput(value) {
        if (value === undefined) return {busy: false, state: 'idle', reason: ''};
        var states = ['idle', 'starting', 'listening', 'recording', 'transcribing', 'cancelling', 'error'];
        var reasons = ['', 'cancelled', 'not_ready', 'short_capture', 'silent_capture', 'recording_limit',
            'device_unavailable', 'device_cleanup_failed', 'transcription_failed', 'voice_failed',
            'automatic_capture_unavailable', 'no_activity', 'arm_expired', 'upload_limit', 'invalid_audio', 'narrator_text_only'];
        if (!value || typeof value !== 'object' || Array.isArray(value) || Object.keys(value).length !== 3
            || typeof value.busy !== 'boolean' || states.indexOf(value.state) === -1 || reasons.indexOf(value.reason) === -1
            || (!value.busy && ['starting', 'listening', 'recording', 'transcribing', 'cancelling'].indexOf(value.state) !== -1)) return null;
        return {busy: value.busy, state: value.state, reason: value.reason};
    }

    // Display uses fixed copy only; transcript text never becomes a status or a command.
    function voiceText() {
        if (state.narratorSelector) { return 'Narrator input is text only. Microphone and Open Mic are unavailable.'; }
        var voice = state.voiceInput;
        if (state.openMic && state.openMic.captureAutomatic) { return ''; }
        var states = {starting: 'Preparing voice input for this target... Release to stop; Cancel discards.',
            recording: 'Recording for this target... Release to transcribe; Cancel discards.',
            transcribing: 'Transcribing for this target... Cancel discards.', cancelling: 'Cancelling voice input...'};
        var reasons = {cancelled: 'Voice input cancelled.', not_ready: 'Voice input is unavailable. Check the recognition connection and worker.',
            short_capture: 'Recording was too short. Hold the configured Voice key and try again.',
            silent_capture: 'The recording contained no nonzero audio. Check the device and try again.',
            recording_limit: 'Recording limit reached. Press again to record a new message.',
            device_unavailable: 'The recording device could not capture this format. Check Windows microphone access.',
            device_cleanup_failed: 'The recording device did not close safely. Restart Skyrim before recording again.',
            transcription_failed: 'Transcription failed or expired. Press again for a new recording.',
            voice_failed: 'Voice input failed. Press again for a new recording.'};
        return states[voice.state] || reasons[voice.reason] || (voice.busy ? 'Finishing voice input...' : '');
    }

    // Only native state can arm capture; omission from an older DLL leaves these controls hidden.
    function normalizeOpenMic(value) {
        if (value === undefined) { return null; }
        var states = ['off', 'unavailable', 'armed', 'muted', 'paused', 'handoff', 'starting', 'listening', 'recording', 'transcribing', 'cleanup', 'error'];
        var reasons = ['', 'disabled', 'setup', 'not_ready', 'output_cleanup', 'cancelled', 'manual_text', 'interrupted',
            'automatic_capture_unavailable', 'device_cleanup_failed', 'device_unavailable', 'recording_limit', 'no_activity',
            'arm_expired', 'upload_limit', 'transcription_failed', 'voice_failed', 'invalid_audio', 'short_capture', 'silent_capture', 'manual_handoff_timeout', 'narrator_text_only'];
        if (!value || typeof value !== 'object' || Array.isArray(value) || Object.keys(value).length !== 12
            || ['permitted', 'configured', 'armed', 'muted', 'canArm', 'captureAutomatic'].some(function (key) { return typeof value[key] !== 'boolean'; })
            || !Number.isSafeInteger(value.generation) || value.generation < 1
            || typeof value.threshold !== 'number' || !Number.isFinite(value.threshold)
            || (value.threshold !== 0 && (value.threshold < 0.01 || value.threshold > 0.25))
            || !Number.isInteger(value.endDelayMs) || (value.endDelayMs !== 0 && (value.endDelayMs < 500 || value.endDelayMs > 2000))
            || !Number.isInteger(value.muteKey) || value.muteKey < 0 || value.muteKey > 255
            || states.indexOf(value.state) === -1 || reasons.indexOf(value.reason) === -1
            || (value.configured && (!value.permitted || value.threshold === 0 || value.endDelayMs === 0))
            || (value.armed && (!value.configured || value.state === 'off'))
            || (!value.armed && !value.muted) || (value.canArm && (!value.configured || value.armed))) { return false; }
        return value;
    }

    // Local fixed copy never treats a mute request or ticket completion as hardware silence.
    function renderOpenMic() {
        var auto = state.openMic;
        el.openMic.hidden = !auto || state.narratorSelector;
        if (!auto) { return; }
        var labels = {off: 'Automatic mode off.', unavailable: 'Open Mic is unavailable.', armed: 'Armed for this target. Waiting for a safe listen window.',
            muted: 'Open Mic muted. Push-to-talk is still available.', paused: 'Open Mic paused for manual input or CHIM reply.',
            handoff: 'Waiting for AUTO cleanup before fresh push-to-talk. Releasing the key drops this request.',
            starting: 'Preparing Open Mic...', listening: 'Listening: microphone open for this target.', recording: 'Open Mic recording for this target.',
            transcribing: 'Transcribing one automatic segment.', cleanup: 'Stopping AUTO input; device cleanup is pending.', error: 'Automatic input stopped.'};
        var reasons = {disabled: 'Enable permission and set sensitivity/end delay in chim.ini while Skyrim is stopped, then restart.',
            setup: 'Sensitivity or end delay is unset or invalid. Configure both before arming.', not_ready: 'Check the connection, recognition worker and current idle target.',
            output_cleanup: 'Native output cleanup is uncertain. Restart Skyrim before arming.',
            device_cleanup_failed: 'Input cleanup is uncertain. Restart Skyrim before recording again.', device_unavailable: 'Check Windows microphone access and format.',
            no_activity: 'No activity detected before the listen limit. Arm again deliberately.', arm_expired: 'The two-minute arm expired.',
            upload_limit: 'Automatic upload limit reached. Wait before a new deliberate arm.', recording_limit: 'The recording limit was reached; the segment was discarded.',
            transcription_failed: 'Recognition failed or expired. No automatic retry.', voice_failed: 'Voice input failed. Arm again deliberately.',
            invalid_audio: 'Invalid audio was discarded.', short_capture: 'The short segment was discarded.', silent_capture: 'Silent audio was discarded.',
            interrupted: 'Arm again after selecting the current target.', manual_text: 'Automatic mode stopped for typed chat.',
            manual_handoff_timeout: 'Push-to-talk did not start during cleanup. Release and press again.', automatic_capture_unavailable: 'Automatic capture is unavailable in this adapter.'};
        var text = labels[auto.state];
        if (reasons[auto.reason]) { text += ' ' + reasons[auto.reason]; }
        if (auto.captureAutomatic && state.voiceInput.busy && ['cleanup', 'muted', 'unavailable', 'off', 'error'].indexOf(auto.state) !== -1) {
            text += ' AUTO cleanup is pending; the microphone may still be open.';
        }
        el.autoStatus.textContent = autoNotice || text;
        el.autoSetup.textContent = 'Windows mapped input · Threshold ' + (auto.threshold || 'unset') + ' · End delay '
            + (auto.endDelayMs ? auto.endDelayMs + ' ms' : 'unset') + ' · Mute key ' + (auto.muteKey || 'none');
        var usable = hasSession() && hasBridge() && !autoPending;
        el.autoArm.disabled = !usable || !auto.canArm || autoBlocked;
        el.autoMute.disabled = !usable || !auto.armed;
        el.autoDisarm.disabled = !usable || !auto.armed;
        el.autoMute.textContent = auto.armed && auto.muted ? 'Unmute Open Mic' : 'Mute Open Mic';
    }

    // Each click sends one session/state-token intent; snapshot replay and timeout never retry or arm.
    function automaticCommand(action) {
        var auto = state.openMic;
        var button = action === 'open_mic_arm' ? el.autoArm : action === 'open_mic_mute' ? el.autoMute : el.autoDisarm;
        if (!auto || button.disabled || !hasSession() || !hasBridge()) { return; }
        autoPending = {session: state.session, generation: auto.generation};
        autoNotice = '';
        clearTimeout(autoTimer);
        autoTimer = setTimeout(function () {
            autoPending = null;autoBlocked = true;autoNotice = 'No update received. Close chat before arming again.';renderOpenMic();
        }, SUBMIT_GUARD_MS);
        renderOpenMic();
        try { window.chim4ChatCommand(JSON.stringify({action: action, session: state.session, stateGeneration: auto.generation})); }
        catch (e) { clearTimeout(autoTimer);autoPending = null;autoBlocked = true;autoNotice = 'CHIM did not confirm the command. Close chat before arming again.';renderOpenMic(); }
    }

    function normalizeSnapshot(data) {
        if (!data || typeof data !== 'object' || Array.isArray(data)) {
            return null;
        }
        if (typeof data.revision !== 'number' || !Number.isSafeInteger(data.revision) || data.revision < 0) {
            return null;
        }
        if (!isValidSession(data.session, data.visible)) {
            return null;
        }

        var target = null;
        var t = data.target;
        if (t && typeof t === 'object' && !Array.isArray(t) && t.rid !== undefined && t.rid !== null) {
            target = { name: cleanLine(t.name, MAX_NAME_CHARS) || 'Unknown NPC' };
        }

        var narratorSelector = data.narratorSelector === true;
        var narrators = [];
        var uuid = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/;
        if (t && t.kind === 'narrator') {
            if (!narratorSelector || t.rid !== undefined || typeof t.narratorId !== 'string' || !uuid.test(t.narratorId)
                || !Number.isSafeInteger(t.controlRevision) || t.controlRevision < 1) { return null; }
            target = {name: cleanLine(t.name, MAX_NAME_CHARS) || 'Narrator', narratorId: t.narratorId};
        }
        if (narratorSelector) {
            if (t && t.kind !== 'narrator') { return null; }
            if (!Array.isArray(data.narrators) || data.narrators.length > 128) { return null; }
            var seenNarrators = {};
            for (var n = 0; n < data.narrators.length; n++) {
                var option = data.narrators[n];
                if (!option || option.rid !== undefined || typeof option.narratorId !== 'string' || !uuid.test(option.narratorId) || seenNarrators[option.narratorId]
                    || !Number.isSafeInteger(option.revision) || option.revision < 1 || typeof option.name !== 'string') { return null; }
                seenNarrators[option.narratorId] = true;
                narrators.push({id: option.narratorId, name: cleanLine(option.name, MAX_NAME_CHARS) || 'Narrator'});
            }
        }

        var supported = STATUSES.indexOf(data.status) !== -1;
        var message = cleanLine(data.message, MAX_STATUS_CHARS);
        if (!supported) {
            message = 'Chat state was not recognised. Close the chat and try again.';
        }

        var messages = normalizeMessages(data.messages);
        var voiceInput = normalizeVoiceInput(data.voiceInput);
        var openMic = normalizeOpenMic(data.openMic);
        if (messages === null || voiceInput === null || openMic === false || (openMic && openMic.captureAutomatic && !voiceInput.busy)) { return null; }
        if (data.canOpenMenu !== undefined && typeof data.canOpenMenu !== 'boolean') { return null; }
        return {
            revision: data.revision,
            session: data.session,
            visible: data.visible === true,
            target: target,
            narratorSelector: narratorSelector,
            narrators: narrators,
            status: supported ? data.status : 'error',
            message: message,
            messages: messages,
            canSend: supported && data.canSend === true,
            voiceInput: voiceInput,
            openMic: openMic,
            canCancel: supported && data.canCancel === true,
            canOpenMenu: data.canOpenMenu === undefined ? null : supported && data.canOpenMenu
        };
    }

    function validateDraft(text) {
        var info = codePointInfo(text);
        var result = { count: info.count, ok: true, empty: text.trim() === '', error: '' };
        if (CONTROL_RE.test(text)) {
            result.ok = false;
            result.error = 'Line breaks and control characters are not allowed.';
        } else if (info.loneSurrogate) {
            result.ok = false;
            result.error = 'Message contains an invalid character.';
        } else if (info.count > MAX_CHARS) {
            result.ok = false;
            result.error = 'Message is too long.';
        }
        return result;
    }

    function clearSubmitting() {
        submitting = false;
        if (submitTimer) {
            clearTimeout(submitTimer);
            submitTimer = 0;
        }
    }

    function isShown() {
        return !el.panel.hidden;
    }

    // Commands are only authorised for a visible panel with an active session.
    function hasSession() {
        return state.rendered && state.visible && !isInactiveSession(state.session);
    }

    function canClose() {
        return hasSession() && hasBridge();
    }

    function canCancel() {
        return hasSession() && hasBridge() && state.canCancel;
    }

    function canType() {
        return hasSession() && hasBridge() && state.target !== null && !menuPending
            && (!state.voiceInput.busy || (state.openMic && state.openMic.captureAutomatic));
    }

    // Native reports whether the panel is idle and a menu exists; the draft check happens on click.
    function canOpenMenu() {
        return el.menu !== null && hasSession() && hasBridge() && state.canOpenMenu === true && !menuPending && !submitting;
    }

    function clearMenuPending() {
        menuPending = false;
        if (menuTimer) {
            clearTimeout(menuTimer);
            menuTimer = 0;
        }
    }

    function canSubmit(validation) {
        return canType() && state.canSend && !submitting && validation.ok && !validation.empty;
    }

    function statusText() {
        if (localNotice) {
            return localNotice;
        }
        if (!hasBridge()) {
            return 'Chat is unavailable: the CHIM game bridge is not connected.';
        }
        if (menuPending) {
            return 'Opening the menu...';
        }
        if (!state.rendered) {
            return 'Waiting for CHIM...';
        }
        if (state.message) {
            return state.message;
        }
        if (isInactiveSession(state.session)) {
            return 'Chat is not active.';
        }
        if (state.target === null) {
            // Narrator mode offers its own list; ordinary chat needs the player to retarget an NPC.
            if (state.narratorSelector && state.narrators.length > 0) {
                return 'No narrator selected. Select a narrator from the list.';
            }
            if (state.narratorSelector) {
                return 'No narrators are listed. Use Refresh narrators to check again.';
            }
            return 'No NPC selected. Close this panel, look at a nearby NPC, and open Prisma Chat again.';
        }
        if (state.status === 'sending') {
            return 'Waiting for reply...';
        }
        if (state.status === 'cancelling') {
            return 'Cancelling reply...';
        }
        if (state.status === 'cancelled') {
            return 'Reply cancelled.';
        }
        if (state.status === 'error') {
            return 'Something went wrong. Your message was kept.';
        }
        return '';
    }

    function panelStatus() {
        if (!hasBridge() || !state.rendered) {
            return 'offline';
        }
        if (localNotice) {
            return 'error';
        }
        return state.status;
    }

    function focusDefault() {
        if (!isShown()) {
            return;
        }
        if (!el.input.disabled) {
            el.input.focus();
        } else if (!el.close.disabled) {
            el.close.focus();
        }
    }

    function repairFocus() {
        if (!isShown()) {
            return;
        }
        var active = document.activeElement;
        if (!active || active === document.body || active.disabled === true) {
            focusDefault();
        }
    }

    function updateControls() {
        renderOpenMic();
        var validation = validateDraft(el.input.value);

        el.input.disabled = !canType();
        el.send.disabled = !canSubmit(validation);
        el.cancel.disabled = !canCancel();
        el.close.disabled = !canClose();
        if (el.menu) {
            // Hidden for an older native build; disabled while busy or while one request is pending.
            el.menu.hidden = state.canOpenMenu === null;
            el.menu.disabled = !canOpenMenu();
            el.menu.title = state.canOpenMenu === false ? 'Menu opens when no reply or voice input is in progress'
                : 'Open the CHIM menu';
        }

        el.count.textContent = validation.count + '/' + MAX_CHARS;
        el.count.className = validation.count > MAX_CHARS ? 'chat-count over' : 'chat-count';
        el.hint.textContent = validation.error;
        el.input.setAttribute('aria-invalid', validation.ok ? 'false' : 'true');

        var text = statusText();
        if (el.status.textContent !== text) {
            el.status.textContent = text;
        }
        el.panel.setAttribute('data-status', panelStatus());

        repairFocus();
    }

    function createMessageNode(id) {
        var node = document.createElement('div');
        var speaker = document.createElement('span');
        var text = document.createElement('span');
        speaker.className = 'msg-speaker';
        text.className = 'msg-text';
        node.appendChild(speaker);
        node.appendChild(text);
        node.setAttribute('data-id', id);
        return node;
    }

    function renderMessages() {
        var log = el.log;
        var nearBottom = log.scrollHeight - log.scrollTop - log.clientHeight < 24;
        var keep = new Map();
        var appended = false;

        // Drop evicted lines first so retained nodes stay in place instead of
        // being moved (and re-announced by the log region) on every new line.
        var wanted = {};
        for (var w = 0; w < state.messages.length; w++) {
            wanted[state.messages[w].id] = true;
        }
        nodesById.forEach(function (oldNode, oldId) {
            if (wanted[oldId] !== true && oldNode.parentNode === log) {
                log.removeChild(oldNode);
            }
        });

        for (var i = 0; i < state.messages.length; i++) {
            var m = state.messages[i];
            var node = nodesById.get(m.id);
            if (!node) {
                node = createMessageNode(m.id);
                appended = true;
            }
            var speaker = m.speaker;
            if (!speaker) {
                if (m.role === 'player') {
                    speaker = 'You';
                } else if (state.target) {
                    speaker = state.target.name;
                } else {
                    speaker = 'NPC';
                }
            }
            node.className = 'msg msg-' + m.role;
            if (node.firstChild.textContent !== speaker) {
                node.firstChild.textContent = speaker;
            }
            renderNarration(node.lastChild, m.segments, m.text);
            var current = log.children[i] || null;
            if (current !== node) {
                log.insertBefore(node, current);
            }
            keep.set(m.id, node);
        }
        while (log.children.length > state.messages.length) {
            log.removeChild(log.lastChild);
        }
        nodesById = keep;
        el.empty.hidden = state.messages.length > 0;

        if (nearBottom || appended) {
            log.scrollTop = log.scrollHeight;
        }
    }

    function resetSession() {
        el.input.value = '';
        pending = null;
        seenPlayerIds = {};
        nodesById = new Map();
        while (el.log.firstChild) {
            el.log.removeChild(el.log.firstChild);
        }
        clearSubmitting();
        clearMenuPending();
    }

    // Clears the draft only when native reports a newly accepted player
    // message that matches what this view submitted. Returns true when the
    // matching line was accepted.
    function reconcileDraft(snap) {
        var nextSeen = {};
        var accepted = false;
        for (var i = 0; i < snap.messages.length; i++) {
            var m = snap.messages[i];
            if (m.role !== 'player' || m.fromVoice) {
                continue;
            }
            if (pending && !seenPlayerIds[m.id] && m.text === pending.text) {
                accepted = true;
            }
            nextSeen[m.id] = true;
        }
        seenPlayerIds = nextSeen;

        if (accepted) {
            if (el.input.value.trim() === pending.text) {
                el.input.value = '';
            }
            pending = null;
        } else if (pending && snap.status === 'error') {
            pending = null;
        }
        return accepted;
    }

    // The double-submit guard is released only once native visibly reacts to
    // the send (acceptance, refusal, busy or closed). An unrelated idle
    // snapshot leaves it in place; the guard timeout still bounds it.
    function settlesSubmit(snap, accepted) {
        return accepted || !snap.visible || !snap.canSend ||
            snap.status === 'sending' || snap.status === 'cancelling' || snap.status === 'error';
    }

    function applySnapshot(snap) {
        if (snap.revision <= state.revision) {
            return false;
        }
        var wasShown = isShown();
        if (!snap.visible || snap.session !== state.session || !snap.openMic
            || (state.openMic && snap.openMic.generation !== state.openMic.generation)) {
            clearTimeout(autoTimer);autoPending = null;autoNotice = '';autoBlocked = false;
        }
        if (state.rendered && snap.session !== state.session) {
            resetSession();
        }

        if (settlesSubmit(snap, reconcileDraft(snap))) {
            clearSubmitting();
        }
        // A pending Menu request settles when native closes the panel or refuses with an error.
        var menuRefused = menuPending && snap.visible && snap.session === state.session && snap.status === 'error';
        if (menuPending && (!snap.visible || snap.session !== state.session || snap.status === 'error')) {
            clearMenuPending();
        }
        localNotice = '';

        state.rendered = true;
        state.revision = snap.revision;
        state.session = snap.session;
        state.visible = snap.visible;
        state.target = snap.target;
        state.status = snap.status;
        state.message = snap.message;
        state.messages = snap.messages;
        state.canSend = snap.canSend;
        state.canCancel = snap.canCancel;
        state.canOpenMenu = snap.canOpenMenu;
        state.voiceInput = snap.voiceInput;
        state.openMic = snap.openMic;
        state.narratorSelector = snap.narratorSelector;state.narrators = snap.narrators;
        if (el.voice) el.voice.textContent = voiceText();
        el.cancel.textContent = state.voiceInput.busy ? 'Cancel voice input' : 'Cancel reply';

        if (!state.visible && el.panel.contains(document.activeElement)) {
            document.activeElement.blur();
        }
        el.panel.hidden = !state.visible;

        el.panel.setAttribute('data-target', state.target ? 'set' : 'none');
        el.targetName.textContent = state.target ? state.target.name + (state.target.narratorId ? ' · ' + state.target.narratorId : '')
            : state.narratorSelector ? 'Select a narrator' : 'No NPC selected';
        el.narratorSelector.hidden = !state.narratorSelector;
        var listKey = JSON.stringify([state.session, state.narrators]);
        if (listKey !== narratorListKey) {
            narratorListKey = listKey;
            while (el.narratorList.firstChild) { el.narratorList.removeChild(el.narratorList.firstChild); }
            (state.narrators || []).forEach(function (option) {
                var item = document.createElement('li');
                var button = document.createElement('button');button.type = 'button';button.className = 'btn';
                button.textContent = option.name + ' · ' + option.id;button.dataset.narratorId = option.id;
                item.appendChild(button);el.narratorList.appendChild(item);
            });
        }
        el.narratorRefresh.disabled = !hasSession() || !hasBridge() || !!pending;
        Array.prototype.forEach.call(el.narratorList.querySelectorAll('button'), function (button) {
            button.disabled = !hasSession() || !hasBridge();
            button.setAttribute('aria-pressed', String(!!state.target && state.target.narratorId === button.dataset.narratorId));
        });

        renderMessages();
        updateControls();

        if ((!wasShown && isShown()) || (menuRefused && isShown())) {
            focusDefault();
        }
        return true;
    }

    function sendCommand(payload) {
        if (!hasBridge()) {
            updateControls();
            return false;
        }
        try {
            window.chim4ChatCommand(JSON.stringify(payload));
            return true;
        } catch (e) {
            return false;
        }
    }

    function submitDraft() {
        var validation = validateDraft(el.input.value);
        if (!canSubmit(validation)) {
            updateControls();
            return;
        }
        var text = el.input.value.trim();
        // Arm pending and the guard before calling native, so a render made
        // from inside the command call is reconciled against this send and
        // nothing below overwrites what that render decided.
        var sent = { session: state.session, text: text };
        pending = sent;
        localNotice = '';
        submitting = true;
        submitTimer = setTimeout(function () {
            submitTimer = 0;
            submitting = false;
            updateControls();
        }, SUBMIT_GUARD_MS);
        if (!sendCommand({ action: 'send', session: state.session, text: text })) {
            if (pending === sent) {
                pending = null;
            }
            clearSubmitting();
            localNotice = 'Could not reach CHIM. Your message was kept.';
        }
        updateControls();
    }

    function cancelReply() {
        if (!canCancel()) {
            return;
        }
        if (!sendCommand({ action: 'cancel', session: state.session })) {
            localNotice = 'Could not reach CHIM to cancel the reply.';
        }
        updateControls();
    }

    function closeChat() {
        if (!canClose()) {
            return;
        }
        if (!sendCommand({ action: 'close', session: state.session })) {
            localNotice = 'Could not reach CHIM to close the chat.';
            updateControls();
        }
    }

    // An unsent draft is never discarded: the panel stays open with an instruction and the input
    // keeps focus. Otherwise one open_menu is sent and typing waits until native closes the panel
    // or refuses; a missing answer releases the lock after the guard without sending again.
    function openMenu() {
        if (!canOpenMenu()) {
            updateControls();
            return;
        }
        if (el.input.value !== '') {
            localNotice = 'Send or clear your message before opening the menu.';
            updateControls();
            if (!el.input.disabled) {
                el.input.focus();
            }
            return;
        }
        localNotice = '';
        menuPending = true;
        menuTimer = setTimeout(function () {
            menuTimer = 0;
            menuPending = false;
            localNotice = 'CHIM did not open the menu. Try Menu again.';
            updateControls();
            focusDefault();
        }, SUBMIT_GUARD_MS);
        updateControls();
        if (!sendCommand({ action: 'open_menu', session: state.session })) {
            clearMenuPending();
            localNotice = 'Could not reach CHIM to open the menu.';
            updateControls();
            focusDefault();
        }
    }

    function isComposing(event) {
        return event.isComposing === true || event.keyCode === 229;
    }

    el.input.addEventListener('keydown', function (event) {
        if (event.key !== 'Enter' || isComposing(event)) {
            return;
        }
        event.preventDefault();
        submitDraft();
    });

    el.input.addEventListener('input', updateControls);
    el.send.addEventListener('click', submitDraft);
    el.cancel.addEventListener('click', cancelReply);
    el.narratorRefresh.addEventListener('click', function () {
        if (state.narratorSelector && hasSession()) { sendCommand({action: 'refresh_narrators', session: state.session}); }
    });
    el.narratorList.addEventListener('click', function (event) {
        var button = event.target.closest('button[data-narrator-id]');
        if (button && !button.disabled && state.narratorSelector && hasSession()) {
            sendCommand({action: 'select_narrator', session: state.session, narratorId: button.dataset.narratorId});
        }
    });

    el.close.addEventListener('click', closeChat);
    if (el.menu) {
        el.menu.addEventListener('click', openMenu);
    }
    el.autoArm.addEventListener('click', function () { automaticCommand('open_mic_arm'); });
    el.autoMute.addEventListener('click', function () { automaticCommand('open_mic_mute'); });
    el.autoDisarm.addEventListener('click', function () { automaticCommand('open_mic_disarm'); });

    document.addEventListener('keydown', function (event) {
        if (event.key !== 'Escape' || !isShown() || !state.rendered || isComposing(event)) {
            return;
        }
        event.preventDefault();
        closeChat();
    });

    // The native bridge may be injected after load; re-check when the view
    // regains attention instead of polling.
    window.addEventListener('focus', updateControls);
    document.addEventListener('visibilitychange', function () {
        if (!document.hidden) {
            updateControls();
        }
    });

    window.chim4ChatRender = function (json) {
        if (typeof json !== 'string' || json.length > MAX_RENDER_JSON) {
            return false;
        }
        var data;
        try {
            data = JSON.parse(json);
        } catch (e) {
            return false;
        }
        var snap = normalizeSnapshot(data);
        if (!snap) {
            return false;
        }
        return applySnapshot(snap);
    };

    updateControls();
}());
