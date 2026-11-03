/*
 * CHIM 4 Master Menu view.
 *
 * Native -> web: window.chim4MenuRender(json) with a complete snapshot
 *   { revision, session, visible, version, message, canOpenChat,
 *     recent: [{ role: "npc" | "player", speaker, text }], recentTruncated,
 *     recentDeferred (optional, only true: this session's Recent was left out so
 *                     a ready History page fits; keep the Recent already shown),
 *     npc: { target: { status, name, plugin, localFormId },
 *            state, reason, request, details | null },
 *     settings: { state, reason, request, scope: "global" | "npc",
 *                 settings | null },
 *     history: { state, reason, request, page,
 *                answer: { target, status, hasMore,
 *                          turns: [{ player, npcLabel, npcText, delivery }] } | null },
 *     statusBar: { available, enabled },
 *     miniHud: { available, enabled } }
 * Resolved settings may include narration {mode, source: "global"} and nativeSpeechMode.
 * These display fields stay read-only. Additive narrationEdit enables explicit global Save; omission is unknown.
 * Web -> native: window.chim4MenuCommand(json) with
 *   { action: "open_chat" | "close" | "npc_details" | "settings" |
 *             "history_newest" | "history_older" | "history_retry" |
 *             "status_bar" | "minihud" | "minihud_refresh", session }
 *
 * Native state is authoritative: it decides visibility, whether chat can be
 * opened, which recent conversation lines exist, which person the menu was
 * opened on and what the server answered for them. This view only shows that
 * state and asks native to act. It never talks to the network, stores data,
 * names a target. Explicit npc_custom_save adds only Custom text and the current detailsRequest token.
 * Additive npc.customEdit.scope (an opaque key of a ready view's exact server scope) and uncertainRevision
 * (an earlier save of that scope whose outcome is unknown) stay native-owned; the page uses scope only to
 * keep the latest local Custom draft while this page exists.
 * Identity and saved profile revision stay native-owned. The subpages are
 * local navigation: a new menu session always starts on the main page.
 * NPC Details are requested each time the subpage opens or Try again is
 * pressed; an answer is shown only when it belongs to a request made after
 * the subpage was opened, so Back and reopening never flash older details.
 * Settings work the same way. Native fills at most one of npc.details and
 * settings.settings: asking for one clears the other, which is why each
 * subpage always asks again when it opens.
 * Conversation History follows the same rules and shares that single answer.
 * Native holds the target and the paging cursor: this view only asks for the
 * newest page, the next older page (which replaces the one shown) or the same
 * page again, and shows one page of at most ten exchanges, oldest first.
 * The Status Bar button only asks native to switch the status bar; native
 * reports whether it is available and on, and this view shows exactly that.
 * The MiniHUD button works the same way. Refresh MiniHUD is shown only while
 * the MiniHUD is on and asks native to take a new snapshot; the snapshot
 * itself is shown by the MiniHUD view, not here.
 */
(function () {
    'use strict';

    var MAX_RENDER_JSON = 131072;
    var MAX_RAW_STRING_CHARS = 1024;
    var MAX_VERSION_CHARS = 32;
    var MAX_STATUS_CHARS = 200;
    var MAX_RECENT_LINES = 50;
    var MAX_RAW_SPEAKER_CHARS = 256;
    var MAX_RAW_LINE_CHARS = 4096;
    var MAX_SPEAKER_CHARS = 80;
    var MAX_LINE_CHARS = 2048;
    var COMMAND_GUARD_MS = 2500;
    var DETAILS_GUARD_MS = 2500;
    var MAX_NPC_NAME_CHARS = 1024;
    var MAX_NPC_PLUGIN_CHARS = 256;
    var MAX_NPC_GOALS = 20;
    var MAX_NPC_TRUNCATED = 64;
    var NPC_TARGETS = ['none', 'not_allowed', 'dynamic', 'unsupported', 'ok'];
    var NPC_STATES = ['idle', 'loading', 'ready', 'unavailable', 'stale', 'offline', 'unknown'];
    // Custom Save or Clear reasons for an attempt native refused before sending, with its recovery.
    var CUSTOM_NOT_SENT = {
        not_submitted: 'The save could not start. Reload, then try again.',
        not_sent_no_worker: 'Custom saving is unavailable in this game session.',
        not_sent_read_only: 'This Custom is read-only now. Reload to read the current saved text.',
        not_sent_target: 'This NPC is no longer the menu target. Reopen the menu on them to try again.'
    };
    var GOAL_STATUSES = ['active', 'completed', 'abandoned'];
    var VOICE_TEXT = {
        assigned: 'Own voice assigned',
        automatic: 'Automatic: game voice type or male/female fallback',
        speech_disabled: 'Speech is turned off',
        speech_connection_unassigned: 'No speech connection is assigned',
        speech_connection_unavailable: 'The speech connection is unavailable',
        engine_mismatch: 'Own voice belongs to another speech engine; spoken replies are refused until it is changed',
        automatic_unavailable: 'No own voice and no voice map or fallback is set',
        settings_unavailable: 'Voice settings are not available'
    };
    // The saved roleplay fields in server order, with labels and character caps.
    var PROFILE_FIELDS = [
        ['short_description', 'Short description', 3072],
        ['occupation', 'Occupation', 4096],
        ['race', 'Race', 512],
        ['gender', 'Gender', 512],
        ['appearance', 'Appearance', 4096],
        ['personality', 'Personality', 10240],
        ['speech_style', 'Speech style', 4096],
        ['background', 'Background', 10240]
    ];
    var MAX_CUSTOM_CHARS = 10240;

    // Settings caps follow the native validator (bytes there, UTF-16 units here, except the
    // connection label, which both count in Unicode code points).
    var SETTINGS_GUARD_MS = 2500;
    var narrationDraft = null;
    var narrationView = 0;
    var narrationPending = false;
    var narrationBlocked = false;
    var narrationTimer = 0;
    var narrationSentAfter = 0;
    var MAX_SETTINGS_ROLES = 8;
    var MAX_SETTINGS_TASKS = 16;
    var MAX_SETTINGS_KEY = 64;
    var MAX_CONNECTION_LABEL_CODE_POINTS = 64;
    var MAX_TASK_LABEL = 64;
    var MAX_CONNECTION_MODEL = 128;
    var MAX_TASK_NOTE = 512;
    var MAX_PRESET_LABEL = 1024;
    var SETTINGS_SLOTS = [['standard', 'Standard'], ['fast', 'Fast'], ['powerful', 'Powerful'], ['experimental', 'Experimental']];
    var NARRATION_LABELS = { off: 'Off', text_only: 'Show as text only', character_voice: 'Read dialogue and narration in character voice',
        default_narrator_voice: 'Narration in the default narrator’s voice' };
    var SETTINGS_SOURCES = { global: 'Global', profile: 'Preset', character: 'NPC override' };
    var CONNECTION_STATES = ['assigned', 'unassigned', 'unavailable'];
    var CONNECTION_REASONS = {
        unassigned: 'no connection is assigned',
        connection_missing: 'the connection no longer exists',
        connection_kind: 'the connection is of the wrong kind',
        connection_disabled: 'the connection is turned off',
        connection_invalid: 'the connection is not valid',
        credential_binding: 'the connection\'s credential is not usable'
    };
    var TASK_SELECTIONS = ['inherit', 'override', 'unassigned'];

    // Conversation History caps follow the server's limits in Unicode code points.
    var HISTORY_GUARD_MS = 2500;
    var MAX_HISTORY_TURNS = 10;
    var MAX_HISTORY_PLAYER_CODE_POINTS = 500;
    var MAX_HISTORY_NPC_CODE_POINTS = 400;
    var MAX_HISTORY_LABEL_CODE_POINTS = 256;
    var HISTORY_STATUSES = ['has_turns', 'empty', 'unknown_character'];
    var MAX_GOAL_CHARS = 512;

    var el = {
        menu: document.getElementById('menu'),
        close: document.getElementById('menu-close'),
        chat: document.getElementById('menu-chat'),
        narrators: document.getElementById('menu-narrators'),
        recent: document.getElementById('menu-recent'),
        main: document.getElementById('menu-main'),
        recentPage: document.getElementById('recent-page'),
        recentList: document.getElementById('recent-list'),
        recentEmpty: document.getElementById('recent-empty'),
        recentTruncated: document.getElementById('recent-truncated'),
        back: document.getElementById('recent-back'),
        learned: document.getElementById('npc-learned'),
        learnedPage: document.getElementById('learned-page'),
        learnedTarget: document.getElementById('learned-target'),
        learnedStatus: document.getElementById('learned-status'),
        learnedBody: document.getElementById('learned-body'),
        learnedText: document.getElementById('learned-text'),
        learnedSourceLabel: document.getElementById('learned-source-label'),
        learnedSource: document.getElementById('learned-source'),
        learnedNewest: document.getElementById('learned-newest'),
        learnedOlder: document.getElementById('learned-older'),
        learnedRefresh: document.getElementById('learned-refresh'),
        learnedBack: document.getElementById('learned-back'),
        browser: document.getElementById('menu-browser'),
        browserHelp: document.getElementById('browser-help'),
        diary: document.getElementById('menu-diary'),
        diaryPage: document.getElementById('diary-page'),
        diaryStatus: document.getElementById('diary-status'),
        diaryTarget: document.getElementById('diary-target'),
        diaryEntry: document.getElementById('diary-entry'),
        diaryNewest: document.getElementById('diary-newest'),
        diaryOlder: document.getElementById('diary-older'),
        diaryRefresh: document.getElementById('diary-refresh'),
        diaryBack: document.getElementById('diary-back'),
        npc: document.getElementById('menu-npc'),
        npcPage: document.getElementById('npc-page'),
        npcMessage: document.getElementById('npc-message'),
        npcBody: document.getElementById('npc-body'),
        npcName: document.getElementById('npc-name'),
        npcRef: document.getElementById('npc-ref'),
        npcProfile: document.getElementById('npc-profile'),
        npcTruncated: document.getElementById('npc-truncated'),
        npcGoals: document.getElementById('npc-goals'),
        npcCustom: document.getElementById('npc-custom'),
        customEdit: document.getElementById('npc-custom-edit'),
        customSave: document.getElementById('npc-custom-save'),
        customClear: document.getElementById('npc-custom-clear'),
        customReload: document.getElementById('npc-custom-reload'),
        customStatus: document.getElementById('npc-custom-status'),
        customSaved: document.getElementById('npc-custom-saved'),
        customDiscard: document.getElementById('npc-custom-discard'),
        draft: document.getElementById('npc-draft'),
        draftText: document.getElementById('npc-draft-text'),
        draftHelp: document.getElementById('npc-draft-help'),
        draftDiscard: document.getElementById('npc-draft-discard'),
        npcPreset: document.getElementById('npc-preset'),
        npcVoice: document.getElementById('npc-voice'),
        npcRetry: document.getElementById('npc-retry'),
        npcBack: document.getElementById('npc-back'),
        activation: document.getElementById('npc-activation'),
        activationTarget: document.getElementById('npc-activation-target'),
        activationPreference: document.getElementById('npc-activation-preference'),
        activationSave: document.getElementById('npc-activation-save'),
        activationRefresh: document.getElementById('npc-activation-refresh'),
        activationStatus: document.getElementById('npc-activation-status'),
        controls: document.getElementById('menu-controls'),
        controlsPage: document.getElementById('controls-page'),
        controlsList: document.getElementById('controls-list'),
        controlsBack: document.getElementById('controls-back'),
        settings: document.getElementById('menu-settings'),
        settingsPage: document.getElementById('settings-page'),
        settingsScope: document.getElementById('settings-scope'),
        settingsMessage: document.getElementById('settings-message'),
        settingsBody: document.getElementById('settings-body'),
        settingsConversation: document.getElementById('settings-conversation'),
        settingsSlots: document.getElementById('settings-slots'),
        settingsRoles: document.getElementById('settings-roles'),
        settingsTasks: document.getElementById('settings-tasks'),
        settingsSpeech: document.getElementById('settings-speech'),
        settingsRetry: document.getElementById('settings-retry'),
        settingsScroll: document.getElementById('settings-scroll'),
        settingsBack: document.getElementById('settings-back'),
        narrationEdit: document.getElementById('narration-edit'),
        narrationMode: document.getElementById('narration-mode'),
        narrationUnavailable: document.getElementById('narration-unavailable'),
        narrationStatus: document.getElementById('narration-status'),
        narrationSave: document.getElementById('narration-save'),
        narrationRefresh: document.getElementById('narration-refresh'),
        history: document.getElementById('menu-history'),
        historyPage: document.getElementById('history-page'),
        historyPosition: document.getElementById('history-position'),
        historyMessage: document.getElementById('history-message'),
        historyList: document.getElementById('history-list'),
        historyOlder: document.getElementById('history-older'),
        historyNewest: document.getElementById('history-newest'),
        historyRetry: document.getElementById('history-retry'),
        historyBack: document.getElementById('history-back'),
        statusBar: document.getElementById('menu-status-bar'),
        miniHud: document.getElementById('menu-minihud'),
        miniHudRefresh: document.getElementById('menu-minihud-refresh'),
        status: document.getElementById('menu-status'),
        version: document.getElementById('menu-version')
    };

    var state = {
        rendered: false,
        revision: -1,
        session: 0,
        highestSession: 0,
        visible: true,
        version: '',
        message: '',
        canOpenChat: false,
        browser: 'unsupported',
        controls: null,
        recent: [],
        recentTruncated: false,
        npc: emptyNpc(),
        settings: emptySettings(),
        history: emptyHistory(),
        diary: {state: 'idle', reason: '', request: 0, page: 1, answer: null},
        learned: {state: 'idle', reason: '', request: 0, page: 1, answer: null},
        statusBar: { available: false, enabled: false },
        miniHud: { available: false, enabled: false }
    };

    var learnedShownAfter = -1;
    var learnedPending = false;
    var learnedParent = 0;
    var learnedTimer = 0;
    var learnedNotice = '';
    var diaryShownAfter = -1;
    var diaryPending = false;
    var diaryTimer = 0;
    var diaryNotice = '';
    // The Learned or Diaries paging button pressed while it had focus. As historyHeld, it stays
    // focusable but inert (aria-disabled) while its read runs, and still when that read leaves it
    // unavailable, until focus moves elsewhere; a second Enter then cannot fall through to Back.
    var learnedHeld = null;
    var diaryHeld = null;
    var page = 'main';           // 'main', 'recent', 'npc', 'settings' or 'history'; local navigation only
    var recentKey = null;        // the recent lines the list was built from
    // The visible session whose full Recent was last accepted (0 for none). A recentDeferred
    // snapshot keeps state.recent only for that session; otherwise Recent is shown as missing.
    var recentSession = 0;
    var recentMissing = false;
    var recentEmptyText = null;  // the page's own empty Recent text, restored after a missing state

    var pendingAction = '';      // action sent and not yet answered by native
    var pendingTimer = 0;
    var localNotice = '';        // shown until the next accepted native snapshot

    // NPC Details. npcShownAfter is the native request generation seen when
    // the subpage was opened (or -1 while it is closed): only an answer with a
    // newer generation is shown. detailsPending is the command guard for the
    // request itself; it never blocks Back or Close.
    var npcShownAfter = -1;
    var detailsPending = false;
    var detailsTimer = 0;
    var npcNotice = '';
    var customKey = '';
    var customBaseline = '';
    var customPending = false;
    var customBlocked = false;
    var customNotice = '';
    var customTimer = 0;
    var customSentAfter = 0;
    var customLastResult = 0;
    // The latest local Custom draft, kept across Reload, failed reads and menu close/reopen while this page
    // exists: {bind, plugin, localFormId, text}. bind is native's scope with the persistent reference, so
    // the draft returns to the editor only in exactly that scope; any other view leaves it dormant.
    var customStash = null;
    var customRestored = false;    // the editor shows the kept draft, not the saved text
    var customAwaiting = false;    // the page stopped waiting, but the last send's result may still arrive
    var customDoubt = null;        // {bind, revision}: the latest unknown save native reported for a ready view
    var customSettled = false;     // this view ended that report at a higher saved revision
    var customReloadFocus = false; // Reload was pressed; focus follows its answer
    var customDropped = false;     // a confirmed discard during a sent Save or Clear: the editor text is no draft
    var customUnsent = false;      // native refused the last Save or Clear before sending it
    // Back, Esc or Close that would lose a Custom draft first only warns. discardAction is the
    // warned action; discardReleased is false until a key held at the warning is let go.
    var discardAction = '';
    var discardReleased = false;
    var heldKey = '';
    var activationDraft = null;
    var activationDraftKey = '';
    var activationShownAfter = -1;
    var activationPending = false;
    var activationSentAfter = 0;
    var activationTimer = 0;
    var activationNotice = '';
    var activationNeedsRefresh = false;
    var npcKey = null;

    // Settings, with the same rules as NPC Details above.
    var settingsShownAfter = -1;
    var settingsPending = false;
    var settingsTimer = 0;
    var settingsNotice = '';
    var settingsKey = null;

    // Conversation History, with the same rules as NPC Details above.
    // historyHeld names the paging button that was pressed: it stays focusable
    // (but inert) while its request runs, so the keyboard focus is not lost.
    var historyShownAfter = -1;
    var historyPending = false;
    var historyTimer = 0;
    var historyNotice = '';
    var historyKey = null;
    var historyHeld = '';

    // The History part of a closed or initial menu.
    function emptyHistory() {
        return { state: 'idle', reason: '', request: 0, page: 1, answer: null };
    }

    // The Settings part of a closed or initial menu.
    function emptySettings() {
        return { state: 'idle', reason: '', request: 0, scope: 'global', settings: null };
    }

    // The NPC Details part of a closed or initial menu.
    function emptyNpc() {
        return {
            target: { status: 'none', name: '', plugin: '', localFormId: '' },
            state: 'idle', reason: '', request: 0, details: null,
            activation: { state: 'unavailable', reason: 'unsupported', request: 0, value: null }
        };
    }

    // The bridge function is injected by native and may arrive after load.
    function hasBridge() {
        return typeof window.chim4MenuCommand === 'function';
    }

    // Returns a single-line display string: control characters become spaces
    // and the result is cut to max characters (whole code points).
    function cleanLine(value, max) {
        var text = value.replace(/[\u0000-\u001F\u007F]+/g, ' ').trim();
        var chars = Array.from(text);
        if (chars.length <= max) {
            return text;
        }
        return chars.slice(0, max).join('') + '…';
    }

    function isCount(value) {
        // Revisions and sessions are non-negative safe integers.
        return typeof value === 'number' && Number.isSafeInteger(value) && value >= 0;
    }

    function isBoundedString(value) {
        // Strings longer than this are rejected rather than trusted and cut.
        return typeof value === 'string' && value.length <= MAX_RAW_STRING_CHARS;
    }

    // Accepts only validated startup codes and closed native reasons; omission is an older build.
    // Reject contradictory metadata so unavailable state cannot look like a working shortcut.
    function normalizeControls(value, voiceValue, manualValue) {
        if (value === undefined) { return null; }
        if (!isObject(value) || Object.keys(value).length !== 2) { return false; }
        if (Object.keys(value).some(function (key) { return ['chat', 'menu'].indexOf(key) === -1; })) { return false; }
        var result = {};
        var names = voiceValue === undefined ? ['chat', 'menu'] : ['chat', 'menu', 'voice'];
        if (manualValue !== undefined) { names.push('manual'); }
        for (var i = 0; i < names.length; i++) {
            var b = value[names[i]];
            if (names[i] === 'voice') { b = voiceValue; }
            else if (names[i] === 'manual') { b = manualValue; }
            if (!isObject(b) || Object.keys(b).length !== 4 || ['ini', 'mcm', 'default'].indexOf(b.source) === -1
                || ['bound', 'unbound', 'invalid', 'collision'].indexOf(b.reason) === -1
                || !Number.isInteger(b.effective) || b.effective < 0 || b.effective > 255
                || (b.configured !== null && (!Number.isInteger(b.configured) || b.configured < -1 || b.configured > 255))) { return false; }
            if ((b.reason === 'invalid') !== (b.configured === null)
                || (b.reason === 'bound' ? b.effective < 1 || b.effective !== b.configured : b.effective !== 0)
                || (b.reason === 'unbound' && b.configured !== 0 && b.configured !== -1)
                || (b.reason === 'collision' && (names[i] === 'chat' || b.configured < 1))
                || (b.source === 'default' && b.configured !== ({chat: 66, menu: 0, voice: 0, manual: 0}[names[i]]))) { return false; }
            result[names[i]] = {configured: b.configured, effective: b.effective, source: b.source, reason: b.reason};
        }
        if (result.menu.reason === 'collision' && (result.chat.effective === 0 || result.chat.effective !== result.menu.configured)) { return false; }
        if (result.chat.effective !== 0 && result.chat.effective === result.menu.effective) { return false; }
        if (result.voice && ((result.voice.reason === 'collision' && result.voice.configured !== result.chat.effective && result.voice.configured !== result.menu.effective)
            || (result.voice.effective !== 0 && (result.voice.effective === result.chat.effective || result.voice.effective === result.menu.effective)))) { return false; }
        if (result.manual) {
            var higher = [result.chat.effective, result.menu.effective, result.voice ? result.voice.effective : 0];
            if ((result.manual.reason === 'collision' && higher.indexOf(result.manual.configured) === -1)
                || (result.manual.effective !== 0 && higher.indexOf(result.manual.effective) !== -1)) { return false; }
        }
        return result;
    }

    // Checks every snapshot field before replacing the visible state. A visible menu needs a real session.
    // Keeps old native snapshots usable without inventing binding defaults.
    function normalizeSnapshot(data) {
        if (!data || typeof data !== 'object' || Array.isArray(data)) {
            return null;
        }
        if (!isCount(data.revision) || !isCount(data.session)) {
            return null;
        }
        if (typeof data.visible !== 'boolean' || typeof data.canOpenChat !== 'boolean') {
            return null;
        }
        if (data.visible && data.session === 0) {
            return null;
        }
        if (!isBoundedString(data.version) || !isBoundedString(data.message)) {
            return null;
        }
        var browser = data.browser === undefined ? 'unsupported' : data.browser;
        if (['unsupported', 'not_configured', 'invalid_url', 'worker_unavailable', 'ready', 'opening', 'opened', 'open_failed'].indexOf(browser) === -1) {
            return null;
        }
        var controls = normalizeControls(data.controls, data.voiceControl, data.manualActivationControl);
        if (controls === false) { return null; }
        if (data.activationEntry !== undefined && typeof data.activationEntry !== 'boolean') { return null; }
        var recent = normalizeRecent(data.recent);
        if (!recent) {
            return null;
        }
        if (data.recentTruncated !== undefined && typeof data.recentTruncated !== 'boolean') {
            return null;
        }
        var npc = normalizeNpc(data.npc);
        if (!npc) {
            return null;
        }
        var settings = normalizeSettingsPage(data.settings);
        if (!settings) {
            return null;
        }
        var learned = normalizeLearned(data.learned);
        if (!learned) { return null; }
        var diary = normalizeDiary(data.diary);
        if (!diary) { return null; }
        var history = normalizeHistoryPage(data.history);
        if (!history) {
            return null;
        }
        // Native defers Recent only for a visible session showing a ready History page, and then
        // sends no lines; any other use of the marker is malformed. Absent keeps full snapshots.
        if (data.recentDeferred !== undefined && (data.recentDeferred !== true || !data.visible || recent.length !== 0
                || data.recentTruncated === true || history.state !== 'ready')) {
            return null;
        }
        // An older native without the field has no status bar.
        var statusBar = { available: false, enabled: false };
        if (data.statusBar !== undefined) {
            if (!isObject(data.statusBar) || typeof data.statusBar.available !== 'boolean' || typeof data.statusBar.enabled !== 'boolean') {
                return null;
            }
            statusBar = { available: data.statusBar.available, enabled: data.statusBar.available && data.statusBar.enabled };
        }
        // An older native without the field has no MiniHUD.
        var miniHud = { available: false, enabled: false };
        if (data.miniHud !== undefined) {
            if (!isObject(data.miniHud) || typeof data.miniHud.available !== 'boolean' || typeof data.miniHud.enabled !== 'boolean') {
                return null;
            }
            miniHud = { available: data.miniHud.available, enabled: data.miniHud.available && data.miniHud.enabled };
        }
        return {
            revision: data.revision,
            session: data.session,
            visible: data.visible,
            version: cleanLine(data.version, MAX_VERSION_CHARS),
            message: cleanLine(data.message, MAX_STATUS_CHARS),
            canOpenChat: data.canOpenChat,
            browser: browser,
            controls: controls,
            activationEntry: data.activationEntry === true,
            recent: recent,
            recentTruncated: data.recentTruncated === true,
            recentDeferred: data.recentDeferred === true,
            npc: npc,
            settings: settings,
            history: history,
            diary: diary,
            learned: learned,
            statusBar: statusBar,
            miniHud: miniHud
        };
    }

    // Checks the recent conversation lines and returns clean copies, or null
    // when the list is too long or any line is mistyped or oversized. A
    // snapshot without the field has no recent lines.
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

    function normalizeRecent(lines) {
        if (lines === undefined) {
            return [];
        }
        if (!Array.isArray(lines) || lines.length > MAX_RECENT_LINES) {
            return null;
        }
        var clean = [];
        for (var i = 0; i < lines.length; i++) {
            var line = lines[i];
            if (!line || typeof line !== 'object' || Array.isArray(line)) {
                return null;
            }
            if (line.role !== 'npc' && line.role !== 'player') {
                return null;
            }
            if (typeof line.speaker !== 'string' || line.speaker.length > MAX_RAW_SPEAKER_CHARS ||
                    typeof line.text !== 'string' || line.text.length > MAX_RAW_LINE_CHARS) {
                return null;
            }
            var segments = normalizeNarration(line.segments, line.text);
            if (segments === null || (line.role !== 'npc' && segments.length > 0)) { return null; }
            clean.push({
                role: line.role,
                speaker: cleanLine(line.speaker, MAX_SPEAKER_CHARS),
                segments: segments,
                text: cleanLine(line.text, MAX_LINE_CHARS)
            });
        }
        return clean;
    }

    function isText(value, max) {
        // A string no longer than max UTF-16 units (server caps are bytes, so this is looser).
        return typeof value === 'string' && value.length <= max;
    }

    function isTextOrNull(value, max) {
        return value === null || isText(value, max);
    }

    function isLabelOrNull(value) {
        // A connection label: null, or at most 64 Unicode code points (not UTF-16 units) and
        // no control characters, as the server and the native validator require.
        if (value === null) {
            return true;
        }
        if (typeof value !== 'string' || /[\u0000-\u001F\u007F]/.test(value)) {
            return false;
        }
        var count = 0;
        for (var i = 0; i < value.length; i++) {
            var unit = value.charCodeAt(i);
            if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < value.length) {
                var next = value.charCodeAt(i + 1);
                if (next >= 0xDC00 && next <= 0xDFFF) {
                    i++;
                }
            }
            count++;
        }
        return count <= MAX_CONNECTION_LABEL_CODE_POINTS;
    }

    function isObject(value) {
        return !!value && typeof value === 'object' && !Array.isArray(value);
    }

    // Checks the NPC Details part of a snapshot and returns a copy, or null
    // when anything is missing, mistyped, oversized or unknown. Text is kept
    // as sent (blank stays blank) and later shown with textContent only.
    // Older native snapshots have no diary capability; no hidden fetch or mutation is attempted.
    function normalizeDiary(d) {
        if (d === undefined) { return {state: 'unavailable', reason: 'unsupported', request: 0, page: 1, answer: null}; }
        if (!isObject(d) || NPC_STATES.indexOf(d.state) === -1 || !isText(d.reason, 64) || !isCount(d.request) || !isCount(d.page) || d.page < 1) { return null; }
        var a = d.answer;
        if (d.state === 'ready') {
            if (!isObject(a) || ['no_diary', 'empty', 'ready'].indexOf(a.status) === -1 || !isText(a.text, 8000)
                || Array.from(a.text).length > 4000 || /[\x00-\x09\x0B-\x1F\x7F-\x9F\u2028\u2029\uFEFF]/.test(a.text)
                || typeof a.edited !== 'boolean' || typeof a.hasMore !== 'boolean'
                || (a.status === 'no_diary' ? a.enabled !== null : typeof a.enabled !== 'boolean')
                || (a.status === 'ready' ? a.text.length === 0 : a.text !== '' || a.hasMore)) { return null; }
        } else if (a !== null) { return null; }
        return {state: d.state, reason: d.reason, request: d.request, page: d.page, answer: a};
    }

    // Older native snapshots have no learned capability; no hidden fetch or mutation is attempted.
    function normalizeLearned(d) {
        if (d === undefined) { return {state: 'unavailable', reason: 'unsupported', request: 0, page: 1, answer: null}; }
        if (!isObject(d) || NPC_STATES.indexOf(d.state) === -1 || !isText(d.reason, 64) || !isCount(d.request) || !isCount(d.page) || d.page < 1) { return null; }
        var a = d.answer;
        if (d.state === 'ready') {
            if (!isObject(a) || ['no_scope', 'empty', 'ready'].indexOf(a.status) === -1 || !isText(a.text, 1000)
                || Array.from(a.text).length > 500 || /[\x00-\x09\x0B-\x1F\x7F-\x9F\u2028\u2029\uFEFF]/.test(a.text)
                || typeof a.edited !== 'boolean' || typeof a.hasMore !== 'boolean'
                || (a.status === 'ready' && (['player', 'npc'].indexOf(a.sourceRole) === -1 || (a.sourceQuote !== null && (!isText(a.sourceQuote, 1000) || Array.from(a.sourceQuote).length < 1 || Array.from(a.sourceQuote).length > 500 || a.sourceQuote.indexOf('\0') !== -1))))
                || (a.status === 'no_scope' ? a.enabled !== null : typeof a.enabled !== 'boolean')
                || (a.status === 'ready' ? a.text.length === 0 : a.text !== '' || a.hasMore)) { return null; }
        } else if (a !== null) { return null; }
        return {state: d.state, reason: d.reason, request: d.request, page: d.page, answer: a};
    }

    function normalizeNpc(npc) {
        if (npc === undefined) {
            return emptyNpc();
        }
        if (!isObject(npc) || !isObject(npc.target) || !isCount(npc.request)) {
            return null;
        }
        var t = npc.target;
        if (NPC_TARGETS.indexOf(t.status) === -1 || !isText(t.name, MAX_NPC_NAME_CHARS) ||
                !isText(t.plugin, MAX_NPC_PLUGIN_CHARS) || !isText(t.localFormId, 6)) {
            return null;
        }
        if (NPC_STATES.indexOf(npc.state) === -1 || !isText(npc.reason, 64)) {
            return null;
        }
        var details = null;
        if (npc.details !== null && npc.details !== undefined) {
            details = normalizeDetails(npc.details);
            if (!details) {
                return null;
            }
        }
        if ((npc.state === 'ready') !== (details !== null)) {
            return null;
        }
        var customEdit = npc.customEdit;
        if (customEdit === undefined) { customEdit = { state: 'unavailable', reason: 'unsupported', request: 0 }; }
        if (!isObject(customEdit) || NPC_STATES.indexOf(customEdit.state) === -1 || !isText(customEdit.reason, 64) || !isCount(customEdit.request)) { return null; }
        // An older native sends neither additive field; a newer one sends both. Scope is '' or 32 lower-case
        // hex characters, and only a ready, scoped view can report an unknown save. A scope is used only
        // with ready details.
        if ((customEdit.scope === undefined) !== (customEdit.uncertainRevision === undefined)) { return null; }
        var customScope = customEdit.scope === undefined ? '' : customEdit.scope;
        var uncertainRevision = customEdit.uncertainRevision === undefined ? 0 : customEdit.uncertainRevision;
        if (typeof customScope !== 'string' || (customScope !== '' && !/^[0-9a-f]{32}$/.test(customScope)) || !isCount(uncertainRevision) ||
                (uncertainRevision > 0 && (customScope === '' || npc.state !== 'ready'))) { return null; }
        customEdit = { state: customEdit.state, reason: customEdit.reason, request: customEdit.request,
            scope: npc.state === 'ready' ? customScope : '', uncertainRevision: uncertainRevision };
        var activation = npc.activation;
        if (activation === undefined) {
            activation = { state: 'unavailable', reason: 'unsupported', request: 0, value: null };
        }
        if (!isObject(activation) || NPC_STATES.indexOf(activation.state) === -1 || !isText(activation.reason, 64) || !isCount(activation.request)) {
            return null;
        }
        var a = activation.value;
        if (a !== null && (!isObject(a) || ['automatic', 'always_enabled', 'excluded'].indexOf(a.preference) === -1 ||
                !isCount(a.revision) || typeof a.approved !== 'boolean' ||
                a.reason !== (a.approved ? 'approved' : (a.preference === 'excluded' ? 'excluded' : 'awaiting_discovery')) ||
                (a.preference === 'excluded' && a.approved))) {
            return null;
        }
        if (activation.state === 'ready' && a === null) { return null; }
        return {
            target: { status: t.status, name: cleanLine(t.name, 80), plugin: t.plugin, localFormId: t.localFormId },
            state: npc.state, reason: npc.reason, request: npc.request, details: details,
            customEdit: customEdit,
            activation: { state: activation.state, reason: activation.reason, request: activation.request, value: a }
        };
    }

    // Checks the saved details; see normalizeNpc().
    function normalizeDetails(d) {
        if (!isObject(d) || !isTextOrNull(d.displayName, MAX_NPC_NAME_CHARS) || !isText(d.plugin, MAX_NPC_PLUGIN_CHARS) ||
                !isText(d.localFormId, 6) || !isObject(d.profile) || !isObject(d.voice) || !Array.isArray(d.truncated) ||
                d.truncated.length > MAX_NPC_TRUNCATED) {
            return null;
        }
        var p = d.profile;
        var profile = {};
        for (var i = 0; i < PROFILE_FIELDS.length; i++) {
            if (!isText(p[PROFILE_FIELDS[i][0]], PROFILE_FIELDS[i][2])) {
                return null;
            }
            profile[PROFILE_FIELDS[i][0]] = p[PROFILE_FIELDS[i][0]];
        }
        if (!isCount(p.revision)) { return null; }
        if (!isText(p.custom, MAX_CUSTOM_CHARS) || !Array.isArray(p.goals) || p.goals.length > MAX_NPC_GOALS) {
            return null;
        }
        var goals = [];
        for (var g = 0; g < p.goals.length; g++) {
            var goal = p.goals[g];
            if (!isObject(goal) || !isText(goal.text, MAX_GOAL_CHARS) || GOAL_STATUSES.indexOf(goal.status) === -1) {
                return null;
            }
            goals.push({ text: goal.text, status: goal.status });
        }
        var preset = null;
        if (d.preset !== null) {
            if (!isObject(d.preset) || !isCount(d.preset.id) || !isTextOrNull(d.preset.label, 1024) ||
                    (d.preset.status !== 'active' && d.preset.status !== 'archived')) {
                return null;
            }
            preset = { id: d.preset.id, label: d.preset.label, status: d.preset.status };
        }
        if (!VOICE_TEXT.hasOwnProperty(d.voice.state) || !isTextOrNull(d.voice.engine, 256) || !isTextOrNull(d.voice.voiceId, 256)) {
            return null;
        }
        for (var k = 0; k < d.truncated.length; k++) {
            if (!isText(d.truncated[k], 64)) {
                return null;
            }
        }
        return {
            displayName: d.displayName, plugin: d.plugin, localFormId: d.localFormId,
            profileRevision: p.revision, profile: profile, goals: goals, custom: p.custom, preset: preset,
            voice: { state: d.voice.state, engine: d.voice.engine, voiceId: d.voice.voiceId },
            truncated: d.truncated.slice()
        };
    }

    function isKey(value) {
        // A registry key: lower-case letters, digits and underscores.
        return typeof value === 'string' && value.length > 0 && value.length <= MAX_SETTINGS_KEY && /^[a-z0-9_]+$/.test(value);
    }

    function isSource(value) {
        // Where a value comes from: global, profile or character.
        return SETTINGS_SOURCES.hasOwnProperty(value);
    }

    function isSpeechNumber(value) {
        // Speech speed and temperature: unset, or a finite number in the native range.
        return value === null || (typeof value === 'number' && isFinite(value) && value >= 0 && value <= 100);
    }

    // Checks one connection and returns a copy, or null.
    function normalizeConnection(c) {
        if (!isObject(c) || CONNECTION_STATES.indexOf(c.state) === -1 || !isLabelOrNull(c.label) ||
                !isTextOrNull(c.model, MAX_CONNECTION_MODEL) || (c.reason !== null && !CONNECTION_REASONS.hasOwnProperty(c.reason))) {
            return null;
        }
        return { state: c.state, label: c.label, model: c.model, reason: c.reason };
    }

    // Checks a slot or role row and returns a copy, or null.
    function normalizeAssignment(row) {
        if (!isObject(row) || !isKey(row.name) || !isSource(row.source)) {
            return null;
        }
        var connection = normalizeConnection(row.connection);
        return connection ? { name: row.name, source: row.source, connection: connection } : null;
    }

    // Checks the Settings part of a snapshot and returns a copy, or null.
    // A snapshot without the field (an older native build) has no settings.
    function normalizeSettingsPage(s) {
        if (s === undefined) {
            return emptySettings();
        }
        if (!isObject(s) || NPC_STATES.indexOf(s.state) === -1 || s.state === 'unknown' || !isText(s.reason, 64) ||
                !isCount(s.request) || (s.scope !== 'global' && s.scope !== 'npc')) {
            return null;
        }
        var settings = null;
        if (s.settings !== null && s.settings !== undefined) {
            settings = normalizeSettings(s.settings, s.scope);
            if (!settings) {
                return null;
            }
        }
        if ((s.state === 'ready') !== (settings !== null)) {
            return null;
        }
        var save = s.narrationSave === undefined ? 'idle' : s.narrationSave;
        if (['idle', 'pending', 'saved', 'refresh_required'].indexOf(save) === -1) { return null; }
        var saveRequest = s.narrationSaveRequest === undefined ? 0 : s.narrationSaveRequest;
        if (!isCount(saveRequest)) { return null; }
        return { state: s.state, reason: s.reason, request: s.request, scope: s.scope, settings: settings, narrationSave: save, narrationSaveRequest: saveRequest };
    }

    // Checks the settings answer; see normalizeSettingsPage().
    function normalizeSettings(d, scope) {
        if (!isObject(d) || !Array.isArray(d.dialogueSlots) || !Array.isArray(d.roles) || !Array.isArray(d.tasks)) {
            return null;
        }
        if (scope === 'global' ? d.target !== 'none' : (d.target !== 'unknown' && d.target !== 'known')) {
            return null;
        }
        var preset = null;
        if (d.preset !== null) {
            if (!isObject(d.preset) || !isCount(d.preset.id) || !isTextOrNull(d.preset.label, MAX_PRESET_LABEL) ||
                    (d.preset.status !== 'active' && d.preset.status !== 'archived')) {
                return null;
            }
            preset = { id: d.preset.id, label: d.preset.label, status: d.preset.status };
        }
        if (['resolved', 'not_initialized', 'invalid_state'].indexOf(d.status) === -1 || (d.scope !== null && !isSource(d.scope))) {
            return null;
        }
        var resolved = d.status === 'resolved';
        if (!resolved) {
            if (d.dialogueSlots.length || d.roles.length || d.tasks.length || d.speech !== null) {
                return null;
            }
        } else if (d.dialogueSlots.length !== SETTINGS_SLOTS.length || d.roles.length > MAX_SETTINGS_ROLES ||
                d.tasks.length > MAX_SETTINGS_TASKS || !isObject(d.speech)) {
            return null;
        }
        var slots = [];
        for (var i = 0; i < d.dialogueSlots.length; i++) {
            var slot = normalizeAssignment(d.dialogueSlots[i]);
            if (!slot || slot.name !== SETTINGS_SLOTS[i][0]) {
                return null;
            }
            slots.push(slot);
        }
        var roles = [];
        for (var r = 0; r < d.roles.length; r++) {
            var role = normalizeAssignment(d.roles[r]);
            if (!role) {
                return null;
            }
            roles.push(role);
        }
        var tasks = [];
        for (var t = 0; t < d.tasks.length; t++) {
            var task = d.tasks[t];
            if (!isObject(task) || !isKey(task.task) || !isText(task.label, MAX_TASK_LABEL) || !isKey(task.category) ||
                    (task.status !== 'live' && task.status !== 'planned') || !isTextOrNull(task.note, MAX_TASK_NOTE) ||
                    TASK_SELECTIONS.indexOf(task.selection) === -1 || !isSource(task.source)) {
                return null;
            }
            var taskConnection = normalizeConnection(task.connection);
            if (!taskConnection) {
                return null;
            }
            tasks.push({
                task: task.task, label: task.label, category: task.category, status: task.status, note: task.note,
                selection: task.selection, source: task.source, connection: taskConnection
            });
        }
        var speech = null;
        if (resolved) {
            var sp = d.speech;
            if (!isObject(sp.enabled) || typeof sp.enabled.value !== 'boolean' || !isSource(sp.enabled.source) ||
                    !isObject(sp.connection) || !isSource(sp.connection.source) ||
                    !isObject(sp.language) || !isTextOrNull(sp.language.value, 35) || !isSource(sp.language.source) ||
                    !isObject(sp.speed) || !isSpeechNumber(sp.speed.value) || !isSource(sp.speed.source) ||
                    !isObject(sp.temperature) || !isSpeechNumber(sp.temperature.value) || !isSource(sp.temperature.source) ||
                    !VOICE_TEXT.hasOwnProperty(sp.voiceState) || sp.voiceState === 'settings_unavailable') {
                return null;
            }
            var speechConnection = normalizeConnection(sp.connection.connection);
            if (!speechConnection) {
                return null;
            }
            speech = {
                enabled: { value: sp.enabled.value, source: sp.enabled.source },
                connection: { source: sp.connection.source, connection: speechConnection },
                language: { value: sp.language.value, source: sp.language.source },
                speed: { value: sp.speed.value, source: sp.speed.source },
                temperature: { value: sp.temperature.value, source: sp.temperature.source },
                voiceState: sp.voiceState
            };
        }
        var narration = null;
        if (d.narration !== undefined && d.narration !== null) {
            if (!resolved || !isObject(d.narration) || Object.keys(d.narration).length !== 2 || typeof d.narration.mode !== 'string' || d.narration.source !== 'global'
                    || !Object.prototype.hasOwnProperty.call(NARRATION_LABELS, d.narration.mode)) {
                return null;
            }
            narration = { mode: d.narration.mode, source: 'global' };
        }
        var narrationEdit = null;
        if (d.narrationEdit !== undefined && d.narrationEdit !== null) {
            if (!isObject(d.narrationEdit) || Object.keys(d.narrationEdit).length !== 1 ||
                    !Object.prototype.hasOwnProperty.call(NARRATION_LABELS, d.narrationEdit.mode)) { return null; }
            narrationEdit = { mode: d.narrationEdit.mode };
        }
        var nativeSpeechMode = d.nativeSpeechMode === undefined ? null : d.nativeSpeechMode;
        if (nativeSpeechMode !== null && ['single', 'segments_v1'].indexOf(nativeSpeechMode) === -1) {
            return null;
        }
        return {
            target: d.target, preset: preset, status: d.status, scope: d.scope,
            dialogueSlots: slots, roles: roles, tasks: tasks, speech: speech, narration: narration, narrationEdit: narrationEdit, nativeSpeechMode: nativeSpeechMode
        };
    }

    // A string of 1..max Unicode code points with no C0 control character and no
    // DEL, the server's rule (C1 is allowed); the UTF-16 length is checked first
    // so oversized input costs little.
    function isHistoryText(value, max) {
        if (typeof value !== 'string' || value.length === 0 || value.length > max * 2) {
            return false;
        }
        if (/[\u0000-\u001F\u007F]/.test(value)) {
            return false;
        }
        return Array.from(value).length <= max;
    }

    // Checks the History part of a snapshot and returns a copy, or null. A
    // snapshot without the field (an older native build) has no history.
    function normalizeHistoryPage(h) {
        if (h === undefined) {
            return emptyHistory();
        }
        if (!isObject(h) || NPC_STATES.indexOf(h.state) === -1 || h.state === 'unknown' || !isText(h.reason, 64) ||
                !isCount(h.request) || !isCount(h.page) || h.page < 1) {
            return null;
        }
        var answer = null;
        if (h.answer !== null && h.answer !== undefined) {
            answer = normalizeHistoryAnswer(h.answer);
            if (!answer) {
                return null;
            }
        }
        if ((h.state === 'ready') !== (answer !== null)) {
            return null;
        }
        return { state: h.state, reason: h.reason, request: h.request, page: h.page, answer: answer };
    }

    // Checks one History page; see normalizeHistoryPage(). An unknown target has
    // no history. has_turns always lists turns and empty never does; an empty page
    // can still have an older page when this page's rows could not be shown.
    function normalizeHistoryAnswer(a) {
        if (!isObject(a) || (a.target !== 'known' && a.target !== 'unknown') || HISTORY_STATUSES.indexOf(a.status) === -1 ||
                typeof a.hasMore !== 'boolean' || !Array.isArray(a.turns) || a.turns.length > MAX_HISTORY_TURNS) {
            return null;
        }
        if ((a.target === 'unknown') !== (a.status === 'unknown_character')) {
            return null;
        }
        if ((a.status === 'has_turns') !== (a.turns.length > 0) || (a.status === 'unknown_character' && a.hasMore)) {
            return null;
        }
        var turns = [];
        for (var i = 0; i < a.turns.length; i++) {
            var t = a.turns[i];
            if (!isObject(t) || !isHistoryText(t.player, MAX_HISTORY_PLAYER_CODE_POINTS) ||
                    !isHistoryText(t.npcLabel, MAX_HISTORY_LABEL_CODE_POINTS) || !isHistoryText(t.npcText, MAX_HISTORY_NPC_CODE_POINTS) ||
                    (t.delivery !== 'spoken' && t.delivery !== 'presented')) {
                return null;
            }
            var segments = normalizeNarration(t.segments, t.npcText);
            if (segments === null) { return null; }
            turns.push({ player: t.player, npcLabel: t.npcLabel, npcText: t.npcText, delivery: t.delivery, segments: segments });
        }
        return { target: a.target, status: a.status, hasMore: a.hasMore, turns: turns };
    }

    function clearHistoryPending() {
        // Releases the History request guard, its timeout and the held paging button.
        historyPending = false;
        historyHeld = '';
        if (historyTimer) {
            clearTimeout(historyTimer);
            historyTimer = 0;
        }
    }

    function clearSettingsPending() {
        // Releases the Settings request guard and its timeout.
        settingsPending = false;
        if (settingsTimer) {
            clearTimeout(settingsTimer);
            settingsTimer = 0;
        }
    }

    function clearDetailsPending() {
        // Releases the NPC Details request guard and its timeout.
        detailsPending = false;
        if (detailsTimer) {
            clearTimeout(detailsTimer);
            detailsTimer = 0;
        }
    }

    function clearPending() {
        // Releases the duplicate-command guard and its timeout.
        pendingAction = '';
        if (pendingTimer) {
            clearTimeout(pendingTimer);
            pendingTimer = 0;
        }
    }

    function isShown() {
        // The menu is on screen when native has not hidden it.
        return !el.menu.hidden;
    }

    // Commands are allowed only for a visible menu with an active session,
    // a connected bridge and no earlier command still waiting for native.
    function canCommand() {
        return state.rendered && state.visible && state.session > 0 && hasBridge() && pendingAction === '';
    }

    // Local navigation needs only a visible session and no command in flight;
    // it works without a server connection or the game bridge.
    function canNavigate() {
        return state.rendered && state.visible && state.session > 0 && pendingAction === '';
    }

    // Rebuilds the line list only when its lines changed, so a repeated
    // snapshot keeps the scroll position. Text is set with textContent only.
    function renderRecent() {
        var key = JSON.stringify([state.recent, state.recentTruncated, recentMissing]);
        if (key === recentKey) {
            return;
        }
        recentKey = key;
        var scroll = el.recentList.scrollTop;
        while (el.recentList.firstChild) {
            el.recentList.removeChild(el.recentList.firstChild);
        }
        for (var i = 0; i < state.recent.length; i++) {
            var line = state.recent[i];
            var item = document.createElement('li');
            item.className = 'recent-line';
            item.setAttribute('data-role', line.role);
            var speaker = document.createElement('span');
            speaker.className = 'recent-speaker';
            speaker.textContent = (line.speaker || (line.role === 'npc' ? 'NPC' : 'You')) + ': ';
            var text = document.createElement('span');
            text.className = 'recent-text';
            renderNarration(text, line.segments, line.text);
            item.appendChild(speaker);
            item.appendChild(text);
            el.recentList.appendChild(item);
        }
        var empty = state.recent.length === 0;
        el.recentList.hidden = empty;
        el.recentEmpty.hidden = !empty;
        // Deferred Recent this page never received is not the same as no recent conversation.
        if (recentEmptyText === null) {
            recentEmptyText = el.recentEmpty.textContent;
        }
        el.recentEmpty.textContent = recentMissing
            ? 'Recent conversation could not be shown with this History page. Close and reopen the menu to see it.'
            : recentEmptyText;
        el.recentTruncated.hidden = empty || !state.recentTruncated;
        el.recentList.scrollTop = scroll;
    }

    // Builds one field value: the text, or an "Not set" placeholder for blank.
    function setField(node, text) {
        var blank = typeof text !== 'string' || text.trim() === '';
        node.textContent = blank ? 'Not set' : text;
        node.classList.toggle('npc-unset', blank);
    }

    // The message for a target that cannot be looked up, or a state that is not ready.
    function npcStateText() {
        var npc = state.npc;
        var t = npc.target.status;
        if (t === 'none') {
            return 'No person was under your crosshair when you opened the menu. Close it, look at a person and open it again.';
        }
        if (t === 'not_allowed') {
            return 'That person is too far away or not loaded.';
        }
        if (t === 'dynamic') {
            return 'This person was created during play and has no fixed reference, so CHIM cannot look up saved details.';
        }
        if (t === 'unsupported') {
            return 'CHIM cannot identify this person reliably.';
        }
        if (npcNotice) {
            return npcNotice;
        }
        if (npcShownAfter < 0 || npc.request <= npcShownAfter) {
            return detailsPending ? 'Requesting NPC details...' : 'NPC details were not requested. Press Try again.';
        }
        if (npc.state === 'loading') {
            return 'Loading NPC details from the CHIM server...';
        }
        if (npc.state === 'offline') {
            return 'CHIM is not connected to the server.';
        }
        if (npc.state === 'stale') {
            return 'The game changed while the details were loading. Try again.';
        }
        if (npc.state === 'unknown') {
            return 'CHIM has no saved details for this person yet.';
        }
        if (npc.state === 'unavailable') {
            if (npc.reason === 'route_missing') {
                return 'This CHIM server does not provide NPC details. Update the server to see them.';
            }
            if (npc.reason === 'no_worker') {
                return 'NPC details are unavailable: check the server address in chim.ini.';
            }
            return 'NPC details are unavailable right now.';
        }
        return '';
    }

    // Whether this subpage's answer says a retry cannot help: the server has no
    // NPC Details route, or the native worker never started.
    function npcRetryUseless() {
        var npc = state.npc;
        return !npcNotice && npcShownAfter >= 0 && npc.request > npcShownAfter && npc.state === 'unavailable' &&
            (npc.reason === 'route_missing' || npc.reason === 'no_worker');
    }

    // Whether the details on screen are the answer to this subpage's request.
    function npcReady() {
        return state.npc.target.status === 'ok' && npcShownAfter >= 0 && state.npc.request > npcShownAfter &&
            state.npc.state === 'ready' && !!state.npc.details && !npcNotice;
    }

    // Keeps the saved preference distinct from approval, and retains a draft across pending/conflict responses.
    function renderActivation() {
        var a = state.npc.activation;
        var key = JSON.stringify([state.session, state.npc.target.plugin, state.npc.target.localFormId]);
        if (key !== activationDraftKey) {
            activationDraftKey = key;
            activationDraft = null;
            activationPending = false;
            activationNeedsRefresh = false;
            activationNotice = '';
            clearTimeout(activationTimer);
        }
        el.activation.hidden = state.npc.target.status !== 'ok';
        var fresh = a.request > activationShownAfter && a.state === 'ready' && a.value !== null;
        if (activationPending && a.request > activationSentAfter && a.state !== 'loading' && a.state !== 'idle') {
            activationPending = false;
            clearTimeout(activationTimer);
            activationNeedsRefresh = !fresh;
            activationNotice = fresh ? '' : 'Your selection is not saved. Refresh status before saving again.';
        }
        if (activationDraft === null && fresh) { activationDraft = a.value.preference; }
        if (activationDraft !== null) { el.activationPreference.value = activationDraft; }
        var usable = page === 'npc' && state.visible && state.session > 0 && hasBridge();
        var supported = a.reason !== 'unsupported';
        el.activationPreference.disabled = !usable || !fresh || activationPending || activationNeedsRefresh;
        el.activationSave.disabled = el.activationPreference.disabled || activationDraft === a.value.preference;
        el.activationRefresh.disabled = !usable || !supported || activationPending || a.state === 'loading';
        el.activationTarget.textContent = (state.npc.target.name || 'Selected NPC') + ' · ' + state.npc.target.plugin + ' · ' + state.npc.target.localFormId;
        var text = 'Reading current-load status…';
        if (!supported) {
            text = 'Activation controls are unavailable.';
        } else if (activationPending || a.state === 'loading') {
            text = 'Waiting for CHIM. Your selection has not been confirmed.';
        } else if (fresh) {
            var labels = { automatic: 'Automatic', always_enabled: 'Always enabled', excluded: 'Excluded' };
            text = 'Saved: ' + labels[a.value.preference] + '. ';
            text += a.value.approved ? 'Currently approved.' : (a.value.preference === 'excluded' ? 'Discovery cannot re-enable this NPC.' : 'Awaiting a fresh game observation.');
            if (activationDraft !== a.value.preference) { text += ' Your selection is not saved.'; }
        } else if (a.state === 'stale') {
            text = a.reason === 'refresh_required' ? 'Status changed. Your selection is not saved; refresh before saving.' : 'This selection is stale. Reopen the menu for the current NPC.';
        } else if (a.state === 'offline' || a.state === 'unavailable') {
            text = 'Status is unavailable. Refresh before saving.';
        }
        el.activationStatus.textContent = activationNotice || text;
    }

    // Sends only a preference and session; native supplies identity, fences and the latest validated revision.
    function activationCommand(save) {
        var a = state.npc.activation;
        if (page !== 'npc' || !state.visible || state.session <= 0 || !hasBridge() || activationPending ||
                (save ? el.activationSave.disabled : el.activationRefresh.disabled)) { return; }
        var payload = { action: save ? 'npc_activation_set' : 'npc_activation_refresh', session: state.session };
        if (save) { payload.preference = activationDraft; }
        activationSentAfter = a.request;
        activationPending = true;
        activationNotice = '';
        clearTimeout(activationTimer);
        activationTimer = setTimeout(function () {
            activationPending = false;
            activationNeedsRefresh = true;
            activationNotice = 'No update received. Refresh status before saving.';
            renderActivation();
        }, 5000);
        try {
            window.chim4MenuCommand(JSON.stringify(payload));
        } catch (e) {
            clearTimeout(activationTimer);
            activationPending = false;
            activationNeedsRefresh = true;
            activationNotice = 'Could not reach CHIM. Refresh status before saving.';
        }
        renderActivation();
    }

    // Rebuilds the NPC Details subpage only when what it shows changed, so a
    // repeated snapshot keeps the scroll position. Text uses textContent only.
    // Native's scope of this ready view with the captured persistent reference, or '' when there is none
    // (no ready details, or an older native that sends no scope).
    function customBind() {
        var d = state.npc.details, result = state.npc.customEdit, t = state.npc.target;
        return state.visible && d && result && result.scope ? JSON.stringify([result.scope, t.plugin, t.localFormId]) : '';
    }

    // Keeps a draft only for the exact session and details view. Failed saves never advance its revision.
    // The latest local draft is also kept for native's exact scope: a later view of that scope (Reload,
    // reopening the menu) puts it back in the editor beside the current saved text, and other views never
    // receive it. An unknown earlier save is native's report; equal text or revision never ends it here.
    function renderCustom() {
        var d = state.npc.details;
        var result = state.npc.customEdit;
        var t = state.npc.target;
        var key = state.visible && d ? JSON.stringify([state.session, state.npc.request, d.plugin, d.localFormId]) : '';
        var bind = customBind();
        if (key !== customKey) {
            customKey = key;
            discardAction = '';
            if (customTimer) { clearTimeout(customTimer); customTimer = 0; }
            customPending = false; customBlocked = false; customNotice = ''; customLastResult = 0;
            customAwaiting = false; customSettled = false; customDropped = false; customUnsent = false;
            el.customEdit.value = d && key ? d.custom : '';
            customBaseline = el.customEdit.value;
            var kept = bind !== '' && !!customStash && customStash.bind === bind;
            customRestored = kept && customStash.text !== customBaseline;
            if (kept && !customRestored) { customStash = null; }
            if (customRestored) { el.customEdit.value = customStash.text; }
        }
        // Only a ready view of the same scope at a higher saved revision shows that the reported save ended.
        if (bind) {
            if (result.uncertainRevision > 0) {
                customDoubt = { bind: bind, revision: result.uncertainRevision };
            } else if (customDoubt && customDoubt.bind === bind) {
                if (d.profileRevision > customDoubt.revision) { customSettled = true; }
                customDoubt = null;
            }
        }
        var doubt = bind !== '' && result.uncertainRevision > 0;
        if (result && result.request > customLastResult && result.state !== 'loading') {
            customLastResult = result.request;
            // A result that arrives after the page stopped waiting still answers that one send.
            if ((customPending || customAwaiting) && result.request > customSentAfter) {
                if (customTimer) { clearTimeout(customTimer); customTimer = 0; }
                var late = customAwaiting;
                customPending = false; customAwaiting = false;
                if (result.state === 'ready' && d) {
                    el.customEdit.value = d.custom; customBaseline = el.customEdit.value; discardAction = '';
                    customBlocked = false; customRestored = false; customDropped = false;
                    customNotice = (d.custom === '' ? 'Custom cleared' : 'Custom saved') + (late ? ' after a delay.' : '.');
                } else if (CUSTOM_NOT_SENT.hasOwnProperty(result.reason)) {
                    // Nothing reached the server, so this attempt leaves no unknown save and the editor stays open.
                    // A draft discarded while it was sent stays discarded; new typing is a draft again.
                    // Only editor text that still differs from the saved text is reported as a kept draft.
                    customBlocked = false; customUnsent = true;
                    var unsentNote = dropCustomText() && el.customEdit.value !== customBaseline ? ' Your draft is kept.' : '';
                    customNotice = 'Not sent: this attempt was not saved.' + unsentNote + ' ' + CUSTOM_NOT_SENT[result.reason];
                    customDropped = false;
                } else {
                    customBlocked = true;
                    var keptNote = dropCustomText();
                    if (result.reason === 'revision_conflict') {
                        customNotice = bind ? 'Not saved: the saved text changed first.' + keptNote + ' Reload to read the current saved text.'
                            : keptNote ? 'Changed elsewhere. Your draft is kept. Copy it before reloading and reconciling.'
                                : 'Changed elsewhere. Reload and reconcile before saving again.';
                    } else {
                        customNotice = bind ? 'Save not confirmed and may still finish.' + keptNote + ' Reload to compare before saving again.'
                            : 'Save not confirmed.' + keptNote + ' Reload and reconcile before saving again.';
                    }
                }
            }
        }
        var absent = !d || d.profileRevision === 0;
        var truncated = !!d && d.truncated.indexOf('profile.custom') !== -1;
        var supported = result && result.reason !== 'unsupported';
        var enabled = page === 'npc' && !pendingAction && npcReady() && !absent && !truncated && supported && hasBridge() && state.visible;
        el.customEdit.readOnly = !enabled || customPending || customBlocked;
        var text = el.customEdit.value;
        var dirty = key !== '' && text !== customBaseline;
        var valid = Array.from(text).length <= 4000 && text.indexOf('\0') === -1 && !/[\uD800-\uDBFF](?![\uDC00-\uDFFF])|(^|[^\uD800-\uDBFF])[\uDC00-\uDFFF]/.test(text);
        // After a refusal before sending, this view's saved state is stale, so Save and Clear wait for Reload or a new view.
        el.customSave.disabled = !enabled || customPending || customBlocked || customUnsent || !valid || text === customBaseline;
        el.customClear.disabled = !enabled || customPending || customBlocked || customUnsent || !d || d.custom === '';
        el.customReload.disabled = !state.visible || !hasBridge() || detailsPending || customPending || (result && result.state === 'loading');
        el.customDiscard.hidden = !(dirty && !customPending && state.visible);
        el.customDiscard.disabled = el.customDiscard.hidden;
        // The saved text is shown apart from a kept draft only while this view's read is the latest.
        el.customSaved.hidden = !(dirty && !customPending && !customBlocked && (customRestored || doubt || customSettled));
        var message = !valid ? 'Use at most 4000 characters, without NUL or invalid Unicode.'
            : doubt ? (dirty ? 'An earlier save may still finish and change the saved text. Compare it with your draft; saving now may conflict with that save.'
                : 'An earlier save may still finish and change this saved text. Reload later to compare.')
            : customSettled ? (dirty ? 'The earlier save is no longer pending. Compare the current saved text with your draft.'
                : 'The earlier save is no longer pending. This is the current saved text.')
            : dirty ? (customRestored ? 'Your kept draft is not saved. The current saved text is shown above it.' : 'Draft — not saved.') : '';
        el.customStatus.textContent = absent ? 'Read-only: this NPC has no saved authored profile.'
            : truncated ? 'Read-only: these notes were shortened for display. Edit the full text in the web editor.'
            : !supported ? 'Custom editing is unavailable with this client.'
            : customPending ? 'Saving Custom…' : customNotice ? customNotice + (doubt && !customBlocked ? ' An earlier save may still finish.' : '') : message;
        // An unconfirmed or conflicting save is a warning; draft, validation and read-only notes stay plain.
        el.customStatus.setAttribute('data-kind', !absent && !truncated && supported && !customPending && (customBlocked || customUnsent || doubt) ? 'warning' : 'info');
        // The latest draft of this scope replaces the kept one; returning to the saved text drops it.
        if (bind) {
            if (dirty && !customDropped) {
                customStash = { bind: bind, plugin: t.plugin, localFormId: t.localFormId, text: text };
            } else if (customStash && customStash.bind === bind) {
                customStash = null; customRestored = false;
            }
        }
        renderCustomCopy(bind);
    }

    // A kept draft that is not in the editor (details still loading or unreadable, or kept from another
    // scope of this NPC) stays copyable as read-only text and is never shown as saved details.
    function renderCustomCopy(bind) {
        var t = state.npc.target;
        var here = !!customStash && t.status === 'ok' && customStash.plugin === t.plugin && customStash.localFormId === t.localFormId;
        var ready = npcReady();
        var shown = page === 'npc' && state.visible && here && (!ready || customStash.bind !== bind);
        el.draft.hidden = !shown;
        el.draftDiscard.disabled = !shown;
        if (!shown) {
            el.draftText.value = '';
            el.draftHelp.textContent = '';
            return;
        }
        if (el.draftText.value !== customStash.text) { el.draftText.value = customStash.text; }
        var unsure = !!customDoubt && customDoubt.bind === customStash.bind;
        el.draftHelp.textContent = ready ? 'Kept from an earlier game state, so it is not in the editor below. Select the text to copy it.'
            : (unsure ? 'An earlier save may still finish. ' : '') + 'Kept on this page while saved details cannot be shown. Select the text to copy it.';
    }

    // An explicit discard drops only the local draft and shows the saved text again; native keeps any
    // unknown earlier save. During a sent Save or Clear the editor keeps the sent text until its answer,
    // but that text is never kept as a draft again in this view.
    function discardCustomDraft() {
        customStash = null;
        customRestored = false;
        if (customKey !== '' && customPending) { customDropped = true; }
        if (customKey !== '' && !customPending) { el.customEdit.value = customBaseline; }
    }

    // Ends a sent Save or Clear without confirmation. Returns the notice's kept-draft sentence, or '' when
    // the draft was discarded while it was sent; then the editor shows the saved text again.
    function dropCustomText() {
        if (!customDropped) { return ' Your draft is kept.'; }
        el.customEdit.value = customBaseline;
        return '';
    }

    // Explicit Save/Clear only. A lost response blocks retries until a fresh view is reconciled.
    function saveCustom(clear) {
        renderCustom();
        if (clear ? el.customClear.disabled : el.customSave.disabled) { return; }
        var payload = JSON.stringify({action: 'npc_custom_save', session: state.session, detailsRequest: state.npc.request,
            custom: clear ? '' : el.customEdit.value});
        customPending = true; customSentAfter = state.npc.customEdit ? state.npc.customEdit.request : 0;
        customNotice = ''; customAwaiting = false; customUnsent = false;
        customTimer = setTimeout(function () {
            customTimer = 0; customPending = false; customBlocked = true; customAwaiting = true;
            var keptNote = dropCustomText();
            customNotice = customBind() ? 'Save outcome unknown; it may still finish.' + keptNote + ' Reload to compare before saving again.'
                : 'Save outcome unknown.' + keptNote + ' Reload and reconcile before saving again.';
            renderCustom();
        }, 6500);
        try { window.chim4MenuCommand(payload); } catch (e) {
            clearTimeout(customTimer); customTimer = 0; customPending = false; customBlocked = true;
            customNotice = customBind() ? 'Save not confirmed. Your draft is kept. Reload to compare before saving again.'
                : 'Save not confirmed. Reload and reconcile before saving again.';
        }
        renderCustom();
    }

    // Returns true when an intentional Back, Esc or Close must stay to protect the exact-session
    // Custom draft, as Reload does. The first press warns; only a separate later press of the same
    // action discards the local draft. Repeats, double clicks and a still-held key never count as that press.
    function keepCustomDraft(action, repeat) {
        var draft = customKey !== '' && !customDropped && (customBlocked || el.customEdit.value !== customBaseline);
        if ((page !== 'npc' && page !== 'learned') || !draft) {
            discardAction = '';
            return false;
        }
        if (discardAction === action && discardReleased && !repeat) {
            discardAction = '';
            discardCustomDraft();
            return false;
        }
        if (discardAction !== action) {
            discardAction = action;
            discardReleased = heldKey === '';
        }
        updateControls();
        return true;
    }

    // Edits and explicit Save, Clear or Reload end the warning, so a later Back, Esc or Close warns again.
    function endDiscardWarning() {
        if (discardAction) { discardAction = ''; updateControls(); }
    }

    // Only a newer answer to this explicit view request is shown; personal prose stays inert text.
    function renderDiary() {
        var d = state.diary;
        var target = state.npc.target;
        el.diaryTarget.textContent = target.status === 'ok' ? target.name + ' · ' + target.plugin + ' · ' + target.localFormId : 'Selected NPC unavailable';
        var ready = page === 'diary' && state.visible && d.state === 'ready' && d.request > diaryShownAfter && !diaryPending;
        var a = ready ? d.answer : null;
        el.diaryEntry.hidden = !a || a.status !== 'ready';
        el.diaryEntry.textContent = a && a.status === 'ready' ? a.text : '';
        var message = diaryNotice || (diaryPending || d.state === 'loading' ? 'Reading saved diary…'
            : d.reason === 'unsupported' ? 'Diaries are unavailable with this client or server.'
            : diaryCapturedTargetMissing() ? 'Close the menu and reopen it while pointing at an available NPC to read a diary.'
            : d.state === 'stale' && d.reason === 'target_unavailable' ? 'This NPC is unavailable right now. Use Refresh to try again.'
            : d.state === 'stale' ? 'This diary view changed. Refresh to read it again.'
            : d.state === 'unknown' ? 'No saved character exists for this NPC.'
            : d.state === 'offline' || d.state === 'unavailable' ? 'Saved diary could not be read. Use Refresh to try again.'
            : !a ? 'No saved diary is shown.' : a.status === 'no_diary' ? 'No diary exists for this NPC in this load.'
            : a.status === 'empty' ? 'No saved entries in this load.' : 'Entry ' + d.page + (a.edited ? ' · Manually edited' : ''));
        if (a && a.enabled === false) { message += ' Diary writing is Off.'; }
        el.diaryStatus.textContent = message;
        var allowed = page === 'diary' && state.visible && state.session > 0 && hasBridge() && !pendingAction && !diaryPending
            && (d.state !== 'loading' || diaryNotice !== '') && !diaryCapturedTargetMissing();
        setPagerButton(el.diaryNewest, allowed, diaryHeld);setPagerButton(el.diaryRefresh, allowed, diaryHeld);
        setPagerButton(el.diaryOlder, !!(allowed && a && a.hasMore), diaryHeld);
        el.diaryBack.disabled = !state.visible || !hasBridge();
    }

    // The menu opened without a valid captured target. Native requests in this menu session cannot
    // capture one, so paging waits until the menu is reopened on an available NPC. A captured target
    // that is only unavailable now is rechecked by every explicit request and may still return.
    function diaryCapturedTargetMissing() {
        return state.diary.state === 'stale' && state.diary.reason === 'target_unavailable' && state.npc.target.status !== 'ok';
    }

    // Applies one Learned or Diaries paging button. An unavailable button is disabled, except the
    // held one, which stays focusable and is marked unavailable through aria-disabled only.
    function setPagerButton(button, available, held) {
        button.disabled = !available && button !== held;
        button.setAttribute('aria-disabled', available ? 'false' : 'true');
    }

    // A Diaries paging button press. An inert (aria-disabled) button still dispatches clicks, so
    // its current eligibility is checked again here; the button keeps the focus it was pressed with.
    function pressDiary(button, action) {
        renderDiary();
        if (button.disabled || button.getAttribute('aria-disabled') !== 'false') { return; }
        diaryHeld = document.activeElement === button ? button : null;
        requestDiary(action);
    }

    // Manual read navigation only; no per-render polling, generation or settings action.
    // Only the page entry request may follow a missing captured target; paging cannot recover it.
    function requestDiary(action, entry) {
        if (diaryPending || !state.visible || !hasBridge() || page !== 'diary') { return; }
        if (!entry && diaryCapturedTargetMissing()) { return; }
        if (action === 'diary_older' && (el.diaryOlder.disabled || el.diaryOlder.getAttribute('aria-disabled') === 'true')) { return; }
        diaryShownAfter = state.diary.request;diaryPending = true;diaryNotice = '';
        diaryTimer = setTimeout(function () {
            diaryTimer = 0;diaryPending = false;diaryNotice = 'No response. Use Refresh to read the current diary.';renderDiary();
        }, 6500);
        try { window.chim4MenuCommand(JSON.stringify({action: action, session: state.session})); }
        catch (e) { diaryPending = false;diaryNotice = 'Diaries are unavailable.';clearTimeout(diaryTimer);diaryTimer = 0; }
        renderDiary();
    }

    // Stored learned entries and independently authorized original quotes are inert display text.
    function renderLearned() {
        var d = state.learned;
        var ready = page === 'learned' && state.visible && state.npc.request === learnedParent && d.state === 'ready' && d.request > learnedShownAfter && !learnedPending;
        var a = ready ? d.answer : null;
        var target = state.npc.target;
        el.learnedTarget.textContent = target.status === 'ok' ? target.name + ' · ' + target.plugin + ' · ' + target.localFormId : 'Selected NPC unavailable';
        el.learnedBody.hidden = !a || a.status !== 'ready';
        el.learnedText.textContent = a && a.status === 'ready' ? a.text : '';
        el.learnedSourceLabel.textContent = a && a.status === 'ready' ? 'Recorded source: ' + (a.sourceRole === 'npc' ? 'NPC reply' : 'player line') : '';
        el.learnedSource.textContent = a && a.status === 'ready' ? (a.sourceQuote === null ? 'Original source excerpt unavailable.' : a.sourceQuote) : '';
        var message = learnedNotice || (learnedPending || d.state === 'loading' ? 'Reading saved learned notes…'
            : d.reason === 'unsupported' ? 'Learned notes are unavailable with this client or server.'
            : d.state === 'stale' && d.reason === 'target_unavailable' ? 'This NPC is unavailable right now. Use Refresh to try again.'
            : d.state === 'stale' ? 'This learned view changed. Refresh to read it again.'
            : d.state === 'unknown' ? 'No saved character exists for this NPC.'
            : d.state === 'offline' || d.state === 'unavailable' ? 'Saved learned notes could not be read. Use Refresh to try again.'
            : !a ? 'No learned note is shown.' : a.status === 'no_scope' ? 'No learned scope exists for this NPC in this load.'
            : a.status === 'empty' ? 'No saved learned notes in this load.' : 'Note ' + d.page + (a.edited ? ' · Manually corrected' : ''));
        if (a && a.enabled === false) { message += ' Learning and learned recall off.'; }
        el.learnedStatus.textContent = message;
        var allowed = page === 'learned' && state.visible && state.session > 0 && hasBridge() && state.npc.request === learnedParent
            && !pendingAction && !learnedPending && (d.state !== 'loading' || learnedNotice !== '');
        setPagerButton(el.learnedNewest, allowed, learnedHeld);setPagerButton(el.learnedRefresh, allowed, learnedHeld);
        setPagerButton(el.learnedOlder, !!(allowed && a && a.hasMore), learnedHeld);
        el.learnedBack.disabled = !state.visible || !hasBridge();
    }

    // A Learned paging button press, guarded and holding focus as pressDiary().
    function pressLearned(button, action) {
        renderLearned();
        if (button.disabled || button.getAttribute('aria-disabled') !== 'false') { return; }
        learnedHeld = document.activeElement === button ? button : null;
        requestLearned(action);
    }

    // Manual read navigation; the page holds only a parent-view token, never a source or paging identity.
    function requestLearned(action) {
        if (learnedPending || !state.visible || !hasBridge() || page !== 'learned' || state.npc.request !== learnedParent) { return; }
        if (action === 'learned_older' && (el.learnedOlder.disabled || el.learnedOlder.getAttribute('aria-disabled') === 'true')) { return; }
        learnedShownAfter = state.learned.request;learnedPending = true;learnedNotice = '';
        learnedTimer = setTimeout(function () {
            learnedTimer = 0;learnedPending = false;learnedNotice = 'No response. Use Refresh to read the current notes.';renderLearned();
        }, 6500);
        try { window.chim4MenuCommand(JSON.stringify({action: action, session: state.session, detailsRequest: learnedParent})); }
        catch (e) { learnedPending = false;learnedNotice = 'Learned notes are unavailable.';clearTimeout(learnedTimer);learnedTimer = 0; }
        renderLearned();
    }

    function renderNpc() {
        renderCustom();
        renderActivation();
        var ready = npcReady();
        var activationOnly = state.activationEntry && state.npc.target.status === 'ok' && state.npc.request === 0 && state.npc.state === 'idle';
        el.npcRetry.textContent = activationOnly ? 'View saved details' : 'Try again';
        var text = ready ? '' : npcStateText();
        if (!ready && !el.draft.hidden) {
            text = (text ? text + ' ' : '') + 'Your unsaved Custom draft is kept below.';
        }
        var key = JSON.stringify([ready ? state.npc.details : null, ready ? state.npc.request : 0, text]);
        if (key === npcKey) {
            return;
        }
        npcKey = key;
        el.npcMessage.textContent = text;
        el.npcMessage.hidden = ready || activationOnly;
        var failed = ['unavailable', 'stale', 'offline', 'unknown'].indexOf(state.npc.state) !== -1 && state.npc.request > npcShownAfter;
        el.npcMessage.setAttribute('data-kind', !ready && (failed || npcNotice) ? 'error' : 'info');
        el.npcBody.hidden = !ready;
        if (!ready) {
            return;
        }
        var d = state.npc.details;
        setField(el.npcName, d.displayName !== null ? d.displayName : state.npc.target.name);
        setField(el.npcRef, d.plugin + ' \u00b7 ' + d.localFormId);
        while (el.npcProfile.firstChild) {
            el.npcProfile.removeChild(el.npcProfile.firstChild);
        }
        for (var i = 0; i < PROFILE_FIELDS.length; i++) {
            var term = document.createElement('dt');
            term.textContent = PROFILE_FIELDS[i][1];
            var value = document.createElement('dd');
            setField(value, d.profile[PROFILE_FIELDS[i][0]]);
            if (d.truncated.indexOf('profile.' + PROFILE_FIELDS[i][0]) !== -1) {
                value.textContent += ' (shortened)';
            }
            el.npcProfile.appendChild(term);
            el.npcProfile.appendChild(value);
        }
        while (el.npcGoals.firstChild) {
            el.npcGoals.removeChild(el.npcGoals.firstChild);
        }
        if (d.goals.length === 0) {
            var none = document.createElement('li');
            setField(none, '');
            el.npcGoals.appendChild(none);
        }
        for (var g = 0; g < d.goals.length; g++) {
            var item = document.createElement('li');
            var goalText = document.createElement('span');
            setField(goalText, d.goals[g].text);
            var status = document.createElement('span');
            status.className = 'npc-goal-status';
            status.textContent = ' (' + d.goals[g].status + ')';
            item.appendChild(goalText);
            item.appendChild(status);
            el.npcGoals.appendChild(item);
        }
        // Blank Custom stays blank data; only the placeholder is shown.
        setField(el.npcCustom, d.custom);
        el.npcTruncated.hidden = d.truncated.length === 0;
        if (d.preset === null) {
            setField(el.npcPreset, '');
        } else {
            var label = d.preset.label !== null && d.preset.label.trim() !== '' ? d.preset.label : 'Preset ' + d.preset.id;
            setField(el.npcPreset, label + (d.preset.status === 'archived' ? ' (archived)' : ''));
        }
        var voice = VOICE_TEXT[d.voice.state];
        if (d.voice.engine !== null || d.voice.voiceId !== null) {
            voice += ' \u2014 ' + (d.voice.engine || 'unknown engine') + ': ' + (d.voice.voiceId || 'unknown voice');
        }
        setField(el.npcVoice, voice);
        el.npcBody.scrollTop = 0;
    }

    // A registry key as words: "background_roleplay" -> "Background roleplay".
    function keyText(key) {
        var text = key.replace(/_/g, ' ');
        return text.charAt(0).toUpperCase() + text.slice(1);
    }

    // What one connection is configured as. It names the configuration only.
    function connectionText(c) {
        if (c.state === 'assigned') {
            var label = c.label !== null && c.label.trim() !== '' ? c.label : 'Unnamed connection';
            return label + ' \u2014 ' + (c.model !== null && c.model.trim() !== '' ? c.model : 'model not shown');
        }
        if (c.state === 'unassigned') {
            return 'No model assigned';
        }
        return 'Unavailable: ' + (c.reason !== null ? CONNECTION_REASONS[c.reason] : 'the connection cannot be used');
    }

    // The profile wording for a source, naming the preset when there is one.
    function sourceText(source) {
        var p = state.settings.settings ? state.settings.settings.preset : null;
        if (source === 'profile' && p) {
            var label = p.label !== null && p.label.trim() !== '' ? p.label : 'Preset ' + p.id;
            return 'Preset: ' + label + (p.status === 'archived' ? ' (archived)' : '');
        }
        return SETTINGS_SOURCES[source];
    }

    // Appends one term/value pair; source and note are optional muted parts.
    function addSetting(list, term, value, source, note) {
        var dt = document.createElement('dt');
        dt.textContent = term;
        var dd = document.createElement('dd');
        var text = document.createElement('span');
        text.textContent = value;
        dd.appendChild(text);
        if (source) {
            var from = document.createElement('span');
            from.className = 'settings-source';
            from.textContent = ' (' + sourceText(source) + ')';
            dd.appendChild(from);
        }
        if (note) {
            var small = document.createElement('span');
            small.className = 'settings-note';
            small.textContent = note;
            dd.appendChild(small);
        }
        list.appendChild(dt);
        list.appendChild(dd);
    }

    function clearList(list) {
        // Removes every row of one settings list.
        while (list.firstChild) {
            list.removeChild(list.firstChild);
        }
    }

    // The person part of the scope line: the in-game name and reference.
    function targetLabel() {
        var t = state.npc.target;
        var name = t.name ? t.name : 'this person';
        return t.status === 'ok' ? name + ' (' + t.plugin + ' \u00b7 ' + t.localFormId + ')' : name;
    }

    // Says whose settings are shown, or why only global settings are.
    function settingsScopeText() {
        var t = state.npc.target.status;
        var s = state.settings.settings;
        if (t === 'none') {
            return 'No person was under your crosshair when you opened the menu, so global settings are shown.';
        }
        if (t === 'not_allowed') {
            return 'That person is too far away or not loaded, so global settings are shown.';
        }
        if (t === 'dynamic') {
            return 'That person was created during play and has no fixed reference, so global settings are shown.';
        }
        if (t === 'unsupported') {
            return 'CHIM cannot identify that person reliably, so global settings are shown.';
        }
        if (s && s.target === 'unknown') {
            return 'CHIM has no saved character for ' + targetLabel() + ', so global settings are shown.';
        }
        if (s && s.target === 'known') {
            return 'Effective settings for ' + targetLabel() + '. Each value says whether it comes from the global settings, the assigned preset or an NPC override.';
        }
        return 'Settings for ' + targetLabel() + ' when CHIM knows this person, otherwise global settings.';
    }

    // The message for a state that is not ready, or a settings answer with no values.
    function settingsStateText() {
        var s = state.settings;
        if (settingsNotice) {
            return settingsNotice;
        }
        if (settingsShownAfter < 0 || s.request <= settingsShownAfter) {
            return settingsPending ? 'Requesting settings...' : 'Settings were not requested. Press Try again.';
        }
        if (s.state === 'loading') {
            return 'Loading settings from the CHIM server...';
        }
        if (s.state === 'offline') {
            return 'CHIM is not connected to the server.';
        }
        if (s.state === 'stale') {
            return 'The game changed while the settings were loading. Try again.';
        }
        if (s.state === 'unavailable') {
            if (s.reason === 'route_missing') {
                return 'This CHIM server does not provide settings. Update the server to see them.';
            }
            if (s.reason === 'no_worker') {
                return 'Settings are unavailable: check the server address in chim.ini.';
            }
            if (s.reason === 'identity_rejected') {
                return 'The CHIM server refused this person\'s reference.';
            }
            return 'Settings are unavailable right now.';
        }
        if (s.state === 'ready' && s.settings.status === 'not_initialized') {
            return 'Settings have not been set up on the CHIM server yet.';
        }
        if (s.state === 'ready' && s.settings.status === 'invalid_state') {
            var where = s.settings.scope === 'character' ? 'this NPC override\'s' : (s.settings.scope === 'profile' ? 'the preset\'s' : 'the global');
            return 'The CHIM server could not read ' + where + ' saved settings.';
        }
        return '';
    }

    // Whether this subpage's answer says a retry cannot help.
    function settingsRetryUseless() {
        var s = state.settings;
        return !settingsNotice && settingsShownAfter >= 0 && s.request > settingsShownAfter && s.state === 'unavailable' &&
            (s.reason === 'route_missing' || s.reason === 'no_worker');
    }

    // Whether the answer on screen belongs to this subpage's request.
    function settingsAnswered() {
        return settingsShownAfter >= 0 && state.settings.request > settingsShownAfter && state.settings.state === 'ready' &&
            !!state.settings.settings && !settingsNotice;
    }

    // Local draft is replaced only by a new read or a confirmed save for this same view.
    function renderNarrationEdit(s) {
        var capability = s && s.narrationEdit;
        el.narrationEdit.hidden = !capability;
        if (!capability) { return; }
        if (narrationView !== state.settings.request) {
            narrationView = state.settings.request;
            narrationDraft = capability.mode;
            narrationPending = false;
            narrationBlocked = false;
            if (narrationTimer) { clearTimeout(narrationTimer);narrationTimer = 0; }
        }
        var save = state.settings.narrationSave;
        if (save === 'refresh_required') { narrationBlocked = true; }
        if (narrationPending && state.settings.narrationSaveRequest > narrationSentAfter && (save === 'saved' || save === 'refresh_required')) {
            narrationPending = false;
            if (narrationTimer) { clearTimeout(narrationTimer);narrationTimer = 0; }
            if (save === 'saved' && !narrationBlocked) { narrationDraft = capability.mode; }
        }
        var pending = narrationPending || save === 'pending';
        el.narrationUnavailable.hidden = capability.mode !== 'default_narrator_voice';
        el.narrationMode.value = narrationDraft;
        el.narrationMode.disabled = pending;
        el.narrationSave.disabled = pending || narrationBlocked || !hasBridge() ||
            ['off', 'text_only', 'character_voice'].indexOf(narrationDraft) === -1 || narrationDraft === capability.mode;
        el.narrationRefresh.disabled = pending || settingsPending || state.settings.state === 'loading' || !hasBridge();
        var text = 'Choose a mode, then Save.';
        if (narrationBlocked) { text = 'Save was not confirmed or the setting changed. Draft retained. Refresh before saving again; Refresh discards this draft.'; }
        else if (pending) { text = 'Saving… Leaving this page cannot undo a save already sent.'; }
        else if (save === 'saved' && narrationDraft === capability.mode) { text = 'Saved globally. Other displayed settings have not been refreshed.'; }
        else if (capability.mode === 'default_narrator_voice') { text = 'Default narrator voice is unavailable. The saved mode stays unchanged until you explicitly choose and save a supported replacement.'; }
        el.narrationStatus.textContent = text;
    }

    // One closed command, never replayed after a timeout or an uncertain server response.
    function saveNarration() {
        if (page !== 'settings' || el.narrationSave.disabled || !settingsAnswered()) { return; }
        narrationPending = true;
        narrationSentAfter = state.settings.narrationSaveRequest || 0;
        narrationTimer = setTimeout(function () {
            narrationTimer = 0;
            narrationPending = false;
            narrationBlocked = true;
            renderSettings();updateControls();
        }, 6000);
        try {
            window.chim4MenuCommand(JSON.stringify({ action: 'narration_save', session: state.session,
                settingsRequest: state.settings.request, mode: narrationDraft }));
        } catch (e) {
            clearTimeout(narrationTimer);narrationTimer = 0;
            narrationPending = false;narrationBlocked = true;
        }
        renderSettings();updateControls();
    }

    // Rebuilds the Settings subpage only when what it shows changed, so a
    // repeated snapshot keeps the scroll position. Text uses textContent only.
    function renderSettings() {
        var answered = settingsAnswered();
        var s = answered ? state.settings.settings : null;
        el.settingsScroll.hidden = !answered;
        if (page === 'settings') { renderNarrationEdit(s); }
        var ready = !!s && s.status === 'resolved';
        var text = ready ? '' : settingsStateText();
        var scope = settingsScopeText();
        var key = JSON.stringify([s, answered ? state.settings.request : 0, text, scope]);
        if (key === settingsKey) {
            return;
        }
        settingsKey = key;
        el.settingsScope.textContent = scope;
        el.settingsMessage.textContent = text;
        el.settingsMessage.hidden = ready;
        var failed = ['unavailable', 'stale', 'offline'].indexOf(state.settings.state) !== -1 && state.settings.request > settingsShownAfter;
        el.settingsMessage.setAttribute('data-kind', !ready && (failed || settingsNotice || (answered && !ready)) ? 'error' : 'info');
        el.settingsBody.hidden = !ready;
        if (!ready) {
            return;
        }
        clearList(el.settingsConversation);
        var narration = s.narration;
        addSetting(el.settingsConversation, 'Saved inline narration', narration ? NARRATION_LABELS[narration.mode] : 'Unavailable',
            narration ? 'global' : '', narration ? 'Saved on the server; the global control above changes this mode.' : 'The server did not provide this setting.');
        var availability = 'Unknown';
        var narrationNote = 'The local speech mode was not supplied.';
        if (!narration) {
            narrationNote = 'Native availability cannot be determined without the saved setting.';
        } else if (narration.mode === 'off') {
            availability = 'Off';
            narrationNote = 'The saved global setting disables inline narration.';
        } else if (narration.mode === 'default_narrator_voice') {
            availability = 'Unavailable';
            narrationNote = 'Default narrator voice is not available. The saved value has not changed.';
        } else if (s.nativeSpeechMode === 'segments_v1') {
            availability = 'Unavailable with progressive voice';
            narrationNote = 'Native progressive narration is not available. The saved value has not changed.';
        } else if (s.nativeSpeechMode === 'single') {
            if (narration.mode === 'text_only') {
                availability = 'Text display only';
                narrationNote = 'Asides are unvoiced. A supported structured provider is required.';
            } else if (s.speech && !s.speech.enabled.value) {
                availability = 'Text-only narration fallback';
                narrationNote = 'Speech is off, so asides stay unvoiced. The saved character-voice mode has not changed.';
            } else if (s.target !== 'known' && s.speech && ['automatic', 'automatic_unavailable'].indexOf(s.speech.voiceState) !== -1) {
                availability = 'Supported in single mode';
                narrationNote = 'Select a known NPC to check its assigned voice. Dialogue and narration use one character-voice audio clip; '
                    + 'without an assigned voice, asides stay unvoiced and the saved mode stays unchanged. A supported structured provider is required.';
            } else if (s.speech && ['automatic', 'automatic_unavailable'].indexOf(s.speech.voiceState) !== -1) {
                availability = 'Text-only narration fallback';
                narrationNote = 'No character voice is assigned. Asides stay unvoiced; dialogue follows the existing speech settings. '
                    + 'The saved character-voice mode has not changed.';
            } else if (s.speech && s.speech.voiceState === 'assigned') {
                availability = 'Character voice';
                narrationNote = 'Dialogue and narration are read in the assigned character voice, in one audio clip. '
                    + 'A supported structured provider and working speech connection are required.';
            } else {
                availability = 'Unavailable with current speech settings';
                narrationNote = 'Check the speech settings. No substitute narrator is selected; the saved mode has not changed.';
            }
        }
        addSetting(el.settingsConversation, 'Native availability', availability, '', narrationNote);
        clearList(el.settingsSlots);
        for (var i = 0; i < s.dialogueSlots.length; i++) {
            addSetting(el.settingsSlots, SETTINGS_SLOTS[i][1], connectionText(s.dialogueSlots[i].connection), s.dialogueSlots[i].source, '');
        }
        clearList(el.settingsRoles);
        if (s.roles.length === 0) {
            addSetting(el.settingsRoles, 'Roles', 'None configured', '', '');
        }
        for (var r = 0; r < s.roles.length; r++) {
            addSetting(el.settingsRoles, keyText(s.roles[r].name), connectionText(s.roles[r].connection), s.roles[r].source, '');
        }
        clearList(el.settingsTasks);
        if (s.tasks.length === 0) {
            addSetting(el.settingsTasks, 'Tasks', 'None configured', '', '');
        }
        for (var t = 0; t < s.tasks.length; t++) {
            var task = s.tasks[t];
            var how;
            if (task.selection === 'inherit') {
                how = 'Follows ' + keyText(task.category) + ': ' + connectionText(task.connection);
            } else if (task.selection === 'override') {
                how = 'Own model: ' + connectionText(task.connection);
            } else {
                how = 'No model (turned off for this task)';
            }
            var status = task.status === 'live' ? 'Live' : 'Planned \u2014 stored only, does not run yet';
            var note = status + (task.note !== null && task.note.trim() !== '' ? '. ' + task.note : '');
            addSetting(el.settingsTasks, task.label.trim() !== '' ? task.label : keyText(task.task), how, task.source, note);
        }
        clearList(el.settingsSpeech);
        var sp = s.speech;
        addSetting(el.settingsSpeech, 'Speech', sp.enabled.value ? 'On' : 'Off', sp.enabled.source, '');
        addSetting(el.settingsSpeech, 'Speech model', connectionText(sp.connection.connection), sp.connection.source, '');
        addSetting(el.settingsSpeech, 'Language', sp.language.value !== null ? sp.language.value : 'Not set', sp.language.source, '');
        addSetting(el.settingsSpeech, 'Speed', sp.speed.value !== null ? String(sp.speed.value) : 'Not set', sp.speed.source, '');
        addSetting(el.settingsSpeech, 'Temperature', sp.temperature.value !== null ? String(sp.temperature.value) : 'Not set', sp.temperature.source, '');
        addSetting(el.settingsSpeech, 'Voice', VOICE_TEXT[sp.voiceState], '', '');
        el.settingsBody.scrollTop = 0;
    }

    // Whether the History page on screen is the answer to this subpage's request.
    function historyAnswered() {
        return historyShownAfter >= 0 && state.history.request > historyShownAfter && state.history.state === 'ready' &&
            !!state.history.answer && !historyNotice;
    }

    // Whether a History request of this subpage is still running.
    function historyBusy() {
        return historyPending || (historyShownAfter >= 0 && state.history.request > historyShownAfter && state.history.state === 'loading');
    }

    // Whether this subpage's answer says a retry cannot help: the same request
    // would be refused again. A refused cursor recovers with Newest instead.
    function historyRetryUseless() {
        var h = state.history;
        return !historyNotice && historyShownAfter >= 0 && h.request > historyShownAfter && h.state === 'unavailable' &&
            ['route_missing', 'no_worker', 'invalid_cursor', 'bad_request', 'identity_rejected'].indexOf(h.reason) !== -1;
    }

    // The message for a target that cannot be looked up, a state that is not
    // ready, or a ready page with nothing to list.
    function historyStateText() {
        var h = state.history;
        var t = state.npc.target.status;
        if (t === 'none') {
            return 'No person was under your crosshair when you opened the menu. Close it, look at a person and open it again.';
        }
        if (t === 'not_allowed') {
            return 'That person is too far away or not loaded.';
        }
        if (t === 'dynamic') {
            return 'This person was created during play and has no fixed reference, so CHIM cannot look up their history.';
        }
        if (t === 'unsupported') {
            return 'CHIM cannot identify this person reliably.';
        }
        if (historyNotice) {
            return historyNotice;
        }
        if (historyShownAfter < 0 || h.request <= historyShownAfter) {
            return historyPending ? 'Requesting conversation history...' : 'Conversation history was not requested. Press Newest.';
        }
        if (h.state === 'loading') {
            return 'Loading conversation history from the CHIM server...';
        }
        if (h.state === 'offline') {
            return 'CHIM is not connected to the server.';
        }
        if (h.state === 'stale') {
            return 'The game changed while the history was loading. Press Newest.';
        }
        if (h.state === 'unavailable') {
            if (h.reason === 'route_missing') {
                return 'This CHIM server does not provide conversation history. Update the server to see it.';
            }
            if (h.reason === 'no_worker') {
                return 'Conversation history is unavailable: check the server address in chim.ini.';
            }
            if (h.reason === 'invalid_cursor') {
                return 'That page of history could not be found. Press Newest.';
            }
            if (h.reason === 'identity_rejected') {
                return 'The CHIM server refused this person\'s reference, so it cannot show their history.';
            }
            if (h.reason === 'bad_request') {
                return 'The CHIM server refused the history request. Update CHIM so the server and the game agree.';
            }
            if (h.reason === 'too_large') {
                return 'This page of history was too large to show.';
            }
            return 'Conversation history is unavailable right now.';
        }
        if (h.state === 'ready' && h.answer) {
            if (h.answer.status === 'unknown_character') {
                return 'CHIM has no saved character for ' + targetLabel() + ' yet, so there is no conversation history.';
            }
            if (h.answer.status === 'empty' && h.answer.hasMore) {
                return 'This page has no exchanges that can be shown. Press Older to keep reading.';
            }
            if (h.answer.status === 'empty') {
                return state.history.page <= 1 ? 'No confirmed exchanges with ' + targetLabel() + ' since this game was loaded.' :
                    'There are no older exchanges with ' + targetLabel() + '.';
            }
        }
        return '';
    }

    // Says which page is shown; the newest page is page 1.
    function historyPositionText(answered) {
        if (!answered || state.history.answer.turns.length === 0) {
            return '';
        }
        var n = state.history.answer.turns.length;
        var what = n === 1 ? '1 exchange' : n + ' exchanges';
        if (state.history.page <= 1) {
            return 'Newest ' + what + ' with ' + targetLabel() + '.';
        }
        return 'Older page ' + state.history.page + ': ' + what + ' with ' + targetLabel() + '.';
    }

    // Builds one line of an exchange: the speaker label, the text and, for the
    // reply, whether it was spoken aloud or only shown. textContent only.
    function historyLine(role, label, text, delivery, segments) {
        var line = document.createElement('p');
        line.className = 'history-line';
        line.setAttribute('data-role', role);
        var speaker = document.createElement('span');
        speaker.className = 'recent-speaker';
        speaker.textContent = label + ': ';
        var body = document.createElement('span');
        body.className = 'recent-text';
        renderNarration(body, segments, text);
        line.appendChild(speaker);
        line.appendChild(body);
        if (delivery) {
            var tag = document.createElement('span');
            tag.className = 'history-delivery';
            tag.setAttribute('data-delivery', delivery);
            tag.textContent = segments && segments.length ? (delivery === 'spoken' ? 'Dialogue spoken' : 'Dialogue shown as text')
                : (delivery === 'spoken' ? 'Spoken' : 'Shown as text');
            line.appendChild(tag);
        }
        return line;
    }

    // Rebuilds the History subpage only when what it shows changed, so a
    // repeated snapshot keeps the scroll position. A new page replaces the old
    // one and opens at its newest exchange, at the bottom.
    function renderHistory() {
        var answered = historyAnswered();
        var a = answered ? state.history.answer : null;
        var listed = !!a && a.turns.length > 0;
        var text = historyStateText();
        var position = historyPositionText(answered);
        var key = JSON.stringify([a, answered ? state.history.request : 0, answered ? state.history.page : 0, text, position]);
        if (key === historyKey) {
            return;
        }
        historyKey = key;
        el.historyPosition.textContent = position;
        el.historyMessage.textContent = text;
        el.historyMessage.hidden = text === '';
        var failed = ['unavailable', 'stale', 'offline'].indexOf(state.history.state) !== -1 && state.history.request > historyShownAfter;
        el.historyMessage.setAttribute('data-kind', text !== '' && (failed || historyNotice) ? 'error' : 'info');
        while (el.historyList.firstChild) {
            el.historyList.removeChild(el.historyList.firstChild);
        }
        el.historyList.hidden = !listed;
        if (!listed) {
            return;
        }
        for (var i = 0; i < a.turns.length; i++) {
            var turn = a.turns[i];
            var item = document.createElement('li');
            item.className = 'history-turn';
            item.appendChild(historyLine('player', 'You', turn.player, ''));
            item.appendChild(historyLine('npc', turn.npcLabel, turn.npcText, turn.delivery, turn.segments));
            el.historyList.appendChild(item);
        }
        el.historyList.scrollTop = el.historyList.scrollHeight;
    }

    // Shows fixed action names with startup metadata only; raw INI text never reaches the DOM.
    function renderBindings() {
        clearList(el.controlsList);
        var rows = [['Prisma Chat', 'chat'], ['Voice Chat', 'voice'], ['Halt AI Actions'], ['Master Menu', 'menu'],
            ['Manual AI Activate', 'manual'], ['Soulgaze'], ['Legacy Text Chat']];
        var reasons = {bound: 'Bound', unbound: 'Unbound', invalid: 'Invalid value; action disabled',
            collision: 'Disabled: same key as a higher-priority control'};
        var sources = {ini: 'chim.ini', mcm: 'CHIM MCM', default: 'Default'};
        for (var i = 0; i < rows.length; i++) {
            var label = document.createElement('dt');label.textContent = rows[i][0];
            var value = document.createElement('dd');
            var binding = state.controls && rows[i][1] ? state.controls[rows[i][1]] : null;
            value.textContent = !rows[i][1] ? 'Unavailable in this client'
                : !binding ? 'Unavailable: native binding details were not supplied'
                : 'Configured: ' + (binding.configured === null ? 'Invalid' : binding.configured)
                    + ' · Effective: ' + (binding.effective === 0 ? 'None' : binding.effective)
                    + ' · ' + sources[binding.source] + ' · ' + reasons[binding.reason];
            el.controlsList.appendChild(label);el.controlsList.appendChild(value);
        }
    }

    // Returns focus to the local route without requesting server settings.
    function controlsBack() {
        if (!state.visible || state.session === 0) { return; }
        showPage('main');updateControls();el.controls.focus();
    }

    // Shows one page. Opening the recent subpage starts at the newest line.
    function showPage(name) {
        page = name;
        discardAction = '';
        el.controlsPage.hidden = page !== 'controls';
        el.main.hidden = page !== 'main';
        el.recentPage.hidden = page !== 'recent';
        el.npcPage.hidden = page !== 'npc';
        el.settingsPage.hidden = page !== 'settings';
        el.historyPage.hidden = page !== 'history';
        el.learnedPage.hidden = page !== 'learned';
        if (page !== 'learned') {
            learnedShownAfter = -1; learnedPending = false; learnedNotice = ''; learnedHeld = null;
            if (learnedTimer) { clearTimeout(learnedTimer); learnedTimer = 0; }
        }
        el.diaryPage.hidden = page !== 'diary';
        if (page !== 'diary') {
            diaryShownAfter = -1; diaryPending = false; diaryNotice = ''; diaryHeld = null;
            if (diaryTimer) { clearTimeout(diaryTimer); diaryTimer = 0; }
        }
        // Learned notes retain the exact parent Details answer and its draft.
        if (page !== 'npc' && page !== 'learned') {
            npcShownAfter = -1;
            npcNotice = '';
            customReloadFocus = false;
            clearDetailsPending();
        }
        if (page !== 'settings') {
            settingsShownAfter = -1;
            settingsNotice = '';
            clearSettingsPending();
        }
        if (page !== 'history') {
            historyShownAfter = -1;
            historyNotice = '';
            clearHistoryPending();
        }
        if (page === 'recent') {
            el.recentList.scrollTop = el.recentList.scrollHeight;
        }
    }

    function openRecent() {
        // Shows the recent conversation and focuses Back.
        if (!canNavigate()) {
            updateControls();
            return;
        }
        showPage('recent');
        updateControls();
        el.back.focus();
    }

    // Opens NPC Details and asks native for the target captured at opening.
    // Older answers stay hidden until the new request's answer arrives.
    function openNpc() {
        if (!canNavigate()) {
            updateControls();
            return;
        }
        showPage('npc');
        npcShownAfter = state.npc.request;
        activationShownAfter = state.npc.activation.request;
        requestDetails();
        renderNpc();
        updateControls();
        el.npcBack.focus();
    }

    // Sends npc_details for the current session. Its own guard keeps a second
    // click from sending again but never blocks Back, Close or Escape.
    function requestDetails() {
        if (page !== 'npc' || state.npc.target.status !== 'ok' || detailsPending || !hasBridge() ||
                !(state.rendered && state.visible && state.session > 0)) {
            renderNpc();
            updateControls();
            return;
        }
        npcNotice = '';
        npcShownAfter = state.npc.request;
        detailsPending = true;
        detailsTimer = setTimeout(function () {
            detailsTimer = 0;
            if (detailsPending && state.npc.request <= npcShownAfter) {
                npcNotice = 'CHIM did not answer. Try again or press Back.';
            }
            detailsPending = false;
            renderNpc();
            updateControls();
            focusAfterReload();
        }, DETAILS_GUARD_MS);
        try {
            window.chim4MenuCommand(JSON.stringify({ action: 'npc_details', session: state.session }));
        } catch (e) {
            clearDetailsPending();
            npcNotice = 'Could not reach CHIM. Try again or press Back.';
        }
        renderNpc();
        updateControls();
    }

    // After Reload is answered or fails, focus returns to Reload, else to Try again or the kept draft,
    // unless the user has already moved it.
    function focusAfterReload() {
        if (!customReloadFocus || page !== 'npc' || (state.npc.request > npcShownAfter && state.npc.state === 'loading') ||
                (state.npc.request <= npcShownAfter && !npcNotice)) { return; }
        customReloadFocus = false;
        var active = document.activeElement;
        if (active && active !== document.body && active !== el.npcBack && isReachable(active)) { return; }
        var order = [el.customReload, el.npcRetry, el.draftText];
        for (var i = 0; i < order.length; i++) {
            if (isReachable(order[i])) { order[i].focus(); return; }
        }
    }

    // Leaves NPC Details for the main page without waiting for its request.
    // Back only hides the result: it sends no command, so native neither cancels
    // nor aborts the request, which ends within its own timeout. Its later answer
    // is not shown because the subpage is closed; reopening the subpage or closing
    // the menu is what cancels it natively.
    function npcBack() {
        if (!(state.rendered && state.visible && state.session > 0)) {
            return;
        }
        showPage('main');
        renderNpc();
        updateControls();
        if (!el.npc.disabled) {
            el.npc.focus();
        } else {
            focusDefault();
        }
    }

    // Opens Settings and asks native for them; global settings need no person.
    function openSettings() {
        if (!canNavigate()) {
            updateControls();
            return;
        }
        showPage('settings');
        settingsShownAfter = state.settings.request;
        requestSettings();
        renderSettings();
        updateControls();
        el.settingsBack.focus();
    }

    // Sends settings for the current session, guarded like requestDetails().
    function requestSettings() {
        if (page !== 'settings' || narrationPending || (state.settings.narrationSave === 'pending' && narrationView === state.settings.request) || settingsPending || !hasBridge() || !(state.rendered && state.visible && state.session > 0)) {
            renderSettings();
            updateControls();
            return;
        }
        settingsNotice = '';
        settingsShownAfter = state.settings.request;
        settingsPending = true;
        settingsTimer = setTimeout(function () {
            settingsTimer = 0;
            if (settingsPending && state.settings.request <= settingsShownAfter) {
                settingsNotice = 'CHIM did not answer. Try again or press Back.';
            }
            settingsPending = false;
            renderSettings();
            updateControls();
        }, SETTINGS_GUARD_MS);
        try {
            window.chim4MenuCommand(JSON.stringify({ action: 'settings', session: state.session }));
        } catch (e) {
            clearSettingsPending();
            settingsNotice = 'Could not reach CHIM. Try again or press Back.';
        }
        renderSettings();
        updateControls();
    }

    // Leaves Settings without waiting for its request, as npcBack().
    function settingsBack() {
        if (!(state.rendered && state.visible && state.session > 0)) {
            return;
        }
        // Invalidate the native Settings view too; a late completion cannot publish into a hidden view.
        if (hasBridge()) {
            try { window.chim4MenuCommand(JSON.stringify({ action: 'settings_back', session: state.session, settingsRequest: state.settings.request })); } catch (e) { /* Close/context still fences results. */ }
        }
        narrationPending = false;narrationView = 0;narrationBlocked = false;
        if (narrationTimer) { clearTimeout(narrationTimer);narrationTimer = 0; }
        showPage('main');
        renderSettings();
        updateControls();
        if (!el.settings.disabled) {
            el.settings.focus();
        } else {
            focusDefault();
        }
    }

    // Opens Conversation History and asks native for the newest page of the
    // target captured at opening.
    function openHistory() {
        if (!canNavigate()) {
            updateControls();
            return;
        }
        showPage('history');
        historyShownAfter = state.history.request;
        requestHistory('history_newest', '');
        renderHistory();
        updateControls();
        el.historyBack.focus();
    }

    // Sends one History action for the current session, guarded like
    // requestDetails(). held names the paging button that keeps focus while the
    // request runs. Native picks the cursor; Older is refused there unless the
    // page on screen offers one.
    function requestHistory(action, held) {
        if (page !== 'history' || state.npc.target.status !== 'ok' || historyBusy() || !hasBridge() ||
                !(state.rendered && state.visible && state.session > 0)) {
            renderHistory();
            updateControls();
            return;
        }
        historyNotice = '';
        historyShownAfter = state.history.request;
        historyPending = true;
        historyHeld = held;
        historyTimer = setTimeout(function () {
            historyTimer = 0;
            if (historyPending && state.history.request <= historyShownAfter) {
                historyNotice = 'CHIM did not answer. Try again or press Back.';
            }
            historyPending = false;
            historyHeld = '';
            renderHistory();
            updateControls();
        }, HISTORY_GUARD_MS);
        try {
            window.chim4MenuCommand(JSON.stringify({ action: action, session: state.session }));
        } catch (e) {
            clearHistoryPending();
            historyNotice = 'Could not reach CHIM. Try again or press Back.';
        }
        renderHistory();
        updateControls();
    }

    // Leaves History without waiting for its request, as npcBack().
    function historyBack() {
        if (!(state.rendered && state.visible && state.session > 0)) {
            return;
        }
        showPage('main');
        renderHistory();
        updateControls();
        if (!el.history.disabled) {
            el.history.focus();
        } else {
            focusDefault();
        }
    }

    function goBack() {
        // Returns to the main page and focuses the Recent Conversation button.
        // Like the Back button, it waits while a command is pending.
        if (!canNavigate()) {
            updateControls();
            return;
        }
        showPage('main');
        updateControls();
        if (!el.recent.disabled) {
            el.recent.focus();
        } else {
            focusDefault();
        }
    }

    // Chooses the short footer message, from the most to the least urgent.
    function statusText() {
        // Save is offered only while it is enabled; a sent save cannot be undone by leaving.
        // Kept to two footer lines at the narrowest supported width.
        if (discardAction) {
            var press = { back: 'Back', escape: 'Esc', close: 'Close' }[discardAction] + ' again to discard it.';
            var warning;
            if (page === 'learned') {
                warning = 'Unsaved Custom in NPC Details. Press ' + press;
            } else if (!el.customSave.disabled) {
                warning = 'Unsaved Custom draft. Save it, or press ' + press;
            } else {
                warning = 'Unsaved Custom draft. Press ' + press;
            }
            if (customPending || customBlocked) {
                warning += ' A sent save may still finish.';
            }
            return warning;
        }
        if (localNotice) {
            return localNotice;
        }
        if (!hasBridge()) {
            return 'CHIM menu is unavailable: the game bridge is not connected.';
        }
        if (!state.rendered) {
            return 'Waiting for CHIM...';
        }
        if (pendingAction === 'open_chat') {
            return 'Opening chat...';
        }
        if (pendingAction === 'close') {
            return 'Closing...';
        }
        if (state.message) {
            return state.message;
        }
        if (!state.canOpenChat) {
            return 'Chat is not available right now.';
        }
        return 'Select an option.';
    }

    function menuStatus() {
        // Drives the footer colour: offline, error, busy or ready.
        if (!hasBridge() || !state.rendered) {
            return 'offline';
        }
        if (localNotice || discardAction) {
            return 'error';
        }
        if (pendingAction) {
            return 'busy';
        }
        return 'ready';
    }

    // Enabled controls of the current page in document order, skipping any
    // inside a hidden section; used for Tab cycling. The line list is
    // focusable for scrolling.
    function focusableButtons() {
        var controls;
        if (page === 'controls') {
            controls = [el.close, el.controlsList, el.controlsBack];
        } else if (page === 'recent') {
            controls = [el.close, el.recentList, el.back];
        } else if (page === 'npc') {
            controls = [el.close, el.activationPreference, el.activationSave, el.activationRefresh, el.draftText, el.draftDiscard, el.npcBody,
                el.customEdit, el.customSave, el.customClear, el.customReload, el.customDiscard, el.npcRetry, el.learned, el.npcBack];
        } else if (page === 'settings') {
            controls = [el.close, el.settingsScroll, el.narrationMode, el.narrationSave, el.narrationRefresh, el.settingsRetry, el.settingsBack];
        } else if (page === 'learned') {
            controls = [el.close, el.learnedBody, el.learnedNewest, el.learnedOlder, el.learnedRefresh, el.learnedBack];
        } else if (page === 'diary') {
            controls = [el.close, el.diaryEntry, el.diaryNewest, el.diaryOlder, el.diaryRefresh, el.diaryBack];
        } else if (page === 'history') {
            controls = [el.close, el.historyList, el.historyOlder, el.historyNewest, el.historyRetry, el.historyBack];
        } else {
            controls = [el.close, el.chat, el.narrators, el.recent, el.npc, el.controls, el.settings, el.browser, el.diary, el.history, el.statusBar, el.miniHud, el.miniHudRefresh];
        }
        return controls.filter(isReachable);
    }

    function isReachable(element) {
        // True for an enabled element that is not inside a hidden page.
        return !!element && element.disabled !== true && !element.closest('[hidden]');
    }

    function focusDefault() {
        // Prefers Chat, then Recent Conversation, then Close; Back on the subpage.
        if (!isShown()) {
            return;
        }
        var order;
        if (page === 'controls') {
            order = [el.controlsBack, el.close];
        } else if (page === 'recent') {
            order = [el.back, el.close];
        } else if (page === 'npc') {
            order = state.activationEntry ? [el.activationPreference, el.activationRefresh, el.npcBack, el.close] : [el.npcBack, el.close];
        } else if (page === 'settings') {
            order = [el.settingsBack, el.close];
        } else if (page === 'learned') {
            order = [el.learnedBack, el.close];
        } else if (page === 'diary') {
            order = [el.diaryBack, el.close];
        } else if (page === 'history') {
            // The paging button pressed for a running request keeps the focus.
            var held = historyHeld === 'older' ? el.historyOlder : (historyHeld === 'newest' ? el.historyNewest : (historyHeld === 'retry' ? el.historyRetry : null));
            order = (held ? [held] : []).concat([el.historyNewest, el.historyBack, el.close]);
        } else {
            order = [el.chat, el.narrators, el.recent, el.npc, el.settings, el.browser, el.history, el.diary, el.statusBar, el.miniHud, el.close];
        }
        for (var i = 0; i < order.length; i++) {
            if (!order[i].disabled) {
                order[i].focus();
                return;
            }
        }
    }

    // Applies History state to its buttons. While a request runs every paging
    // button is inert (aria-disabled) and only the pressed one stays focusable.
    // Older needs a page on screen that has an older page; Newest always reloads
    // the newest page; Try again repeats the failed request's page.
    function updateHistoryControls(session) {
        el.history.disabled = !canNavigate();
        el.historyBack.disabled = !session;
        var onPage = page === 'history' && session && hasBridge() && state.npc.target.status === 'ok';
        var busy = historyBusy();
        var older = onPage && !busy && historyAnswered() && state.history.answer.hasMore;
        var newest = onPage && !busy;
        var retry = onPage && !busy && !historyAnswered() && !historyRetryUseless() &&
            (!!historyNotice || (state.history.request > historyShownAfter && ['unavailable', 'stale', 'offline'].indexOf(state.history.state) !== -1));
        el.historyOlder.disabled = !(older || (onPage && busy && historyHeld === 'older'));
        el.historyNewest.disabled = !(newest || (onPage && busy && historyHeld === 'newest'));
        el.historyRetry.hidden = !(retry || (onPage && busy && historyHeld === 'retry'));
        el.historyRetry.disabled = el.historyRetry.hidden;
        var inert = busy ? 'true' : 'false';
        el.historyOlder.setAttribute('aria-disabled', inert);
        el.historyNewest.setAttribute('aria-disabled', inert);
        el.historyRetry.setAttribute('aria-disabled', inert);
        el.historyPage.setAttribute('aria-busy', busy ? 'true' : 'false');
    }

    // Applies state to the buttons and footer, then moves focus off a button
    // that has just become disabled so the keyboard never gets stranded.
    function updateControls() {
        renderLearned();
        el.learned.disabled = !(npcReady() && hasBridge() && state.visible && !customPending && !activationPending);
        renderDiary();
        el.diary.disabled = !canNavigate();
        renderCustom();
        var allowed = canCommand();
        el.close.disabled = !allowed;
        el.chat.disabled = !(allowed && state.canOpenChat);
        el.narrators.disabled = !allowed;
        el.browser.disabled = !(allowed && state.browser === 'ready');
        var browserMessages = {
            unsupported: 'Browser shortcut is unavailable with this client.',
            not_configured: 'Browser shortcut is not configured.',
            invalid_url: 'Server address is not usable. Check Url in chim.ini.',
            worker_unavailable: 'Browser shortcut could not start. Restart the game to try again.',
            ready: 'Opens the character editor in your desktop browser.',
            opening: 'Browser open request is in progress. Windows may take time to respond.',
            opened: 'Browser open request sent. Page loading and sign-in are unverified. Reopen this menu to try again.',
            open_failed: 'Windows could not open the browser. Reopen this menu to retry.'
        };
        el.browserHelp.textContent = browserMessages[state.browser];
        el.recent.disabled = !canNavigate();
        el.back.disabled = !canNavigate();
        el.npc.disabled = !canNavigate();
        var session = state.rendered && state.visible && state.session > 0;
        el.npcBack.disabled = !session;
        var retry = page === 'npc' && state.npc.target.status === 'ok' && !detailsPending && state.npc.state !== 'loading' &&
            !npcReady() && !npcRetryUseless() && hasBridge();
        el.npcRetry.hidden = !retry;
        el.npcRetry.disabled = !(retry && session);
        el.controls.disabled = !canNavigate();
        el.controlsBack.disabled = !session;
        el.settings.disabled = !canNavigate();
        el.settingsBack.disabled = !session;
        var settingsRetry = page === 'settings' && !settingsPending && state.settings.state !== 'loading' &&
            !(settingsAnswered() && state.settings.settings.status === 'resolved') && !settingsRetryUseless() && hasBridge();
        el.settingsRetry.hidden = !settingsRetry;
        el.settingsRetry.disabled = !(settingsRetry && session);
        updateHistoryControls(session);
        // Kept focusable while its own command runs (inert through aria-disabled and the
        // command guard), so the keyboard focus stays on the button that was pressed.
        el.statusBar.disabled = !(session && hasBridge() && state.statusBar.available);
        el.statusBar.setAttribute('aria-disabled', allowed ? 'false' : 'true');
        var barText = !state.statusBar.available ? 'Status Bar: Unavailable' : (state.statusBar.enabled ? 'Status Bar: On' : 'Status Bar: Off');
        if (el.statusBar.textContent !== barText) {
            el.statusBar.textContent = barText;
        }
        el.statusBar.setAttribute('aria-pressed', state.statusBar.enabled ? 'true' : 'false');
        // The MiniHUD switch and its Refresh follow the same rules; Refresh exists only while it is on.
        el.miniHud.disabled = !(session && hasBridge() && state.miniHud.available);
        el.miniHud.setAttribute('aria-disabled', allowed ? 'false' : 'true');
        var hudText = 'MiniHUD: Off';
        if (!state.miniHud.available) {
            hudText = 'MiniHUD: Unavailable';
        } else if (state.miniHud.enabled) {
            hudText = 'MiniHUD: On';
        }
        if (el.miniHud.textContent !== hudText) {
            el.miniHud.textContent = hudText;
        }
        el.miniHud.setAttribute('aria-pressed', state.miniHud.enabled ? 'true' : 'false');
        el.miniHudRefresh.hidden = !state.miniHud.enabled;
        el.miniHudRefresh.disabled = !(session && hasBridge() && state.miniHud.enabled);
        el.miniHudRefresh.setAttribute('aria-disabled', allowed ? 'false' : 'true');

        var text = statusText();
        if (el.status.textContent !== text) {
            el.status.textContent = text;
        }
        el.menu.setAttribute('data-status', menuStatus());

        var version = '';
        if (state.version) {
            version = /^[0-9]/.test(state.version) ? 'v' + state.version : state.version;
        }
        el.version.textContent = version;

        if (isShown()) {
            var active = document.activeElement;
            if (!active || active === document.body || !isReachable(active)) {
                focusDefault();
            }
        }
    }

    // Accepts only snapshots newer than the last one, and never one from an
    // older session. Returns true when the snapshot was applied.
    function applySnapshot(snap) {
        if (snap.revision <= state.revision) {
            return false;
        }
        if (snap.session !== 0 && snap.session < state.highestSession) {
            return false;
        }
        var wasShown = isShown();
        var newSession = snap.session !== state.session;
        // Recent is fixed for a menu session, so the copy accepted earlier in this same visible
        // session is exact; a reload, new session or closed menu has no copy to keep.
        var keepRecent = snap.recentDeferred && state.visible && !newSession && recentSession === snap.session;
        if (newSession) {
            narrationView = 0;narrationDraft = null;narrationPending = false;narrationBlocked = false;
            if (narrationTimer) { clearTimeout(narrationTimer);narrationTimer = 0; }
        }
        var hadNpcAnswer = snap.npc.request > Math.max(npcShownAfter, state.npc.request);
        var hadSettingsAnswer = snap.settings.request > Math.max(settingsShownAfter, state.settings.request);
        var hadHistoryAnswer = snap.history.request > Math.max(historyShownAfter, state.history.request);

        // Any newer snapshot is native's answer to the last command.
        clearPending();
        localNotice = '';

        state.rendered = true;
        state.revision = snap.revision;
        state.session = snap.session;
        state.highestSession = Math.max(state.highestSession, snap.session);
        state.visible = snap.visible;
        state.version = snap.version;
        state.message = snap.message;
        state.canOpenChat = snap.canOpenChat;
        state.browser = snap.browser;
        state.controls = snap.controls;
        state.activationEntry = snap.activationEntry;
        if (!snap.recentDeferred) {
            state.recent = snap.recent;
            state.recentTruncated = snap.recentTruncated;
            recentSession = snap.visible ? snap.session : 0;
            recentMissing = false;
        } else if (!keepRecent) {
            state.recent = [];
            state.recentTruncated = false;
            recentSession = 0;
            recentMissing = true;
        }
        state.npc = snap.npc;
        state.settings = snap.settings;
        state.history = snap.history;
        state.diary = snap.diary;
        state.learned = snap.learned;
        if (page === 'learned' && (snap.npc.request !== learnedParent || newSession || !snap.visible)) {
            showPage('main');
        } else if (page === 'learned' && snap.learned.request > learnedShownAfter && snap.learned.state !== 'loading') {
            learnedPending = false;learnedNotice = '';
            if (learnedTimer) { clearTimeout(learnedTimer);learnedTimer = 0; }
        }
        if (page === 'diary' && snap.diary.request > diaryShownAfter && snap.diary.state !== 'loading') {
            diaryPending = false;diaryNotice = '';
            if (diaryTimer) { clearTimeout(diaryTimer);diaryTimer = 0; }
        }
        state.statusBar = snap.statusBar;
        state.miniHud = snap.miniHud;
        // A newer native request generation answers the NPC Details command.
        if (page === 'npc' && hadNpcAnswer) {
            clearDetailsPending();
            npcNotice = '';
        }
        if (page === 'settings' && hadSettingsAnswer) {
            clearSettingsPending();
            settingsNotice = '';
        }
        // The request generation answers the History command; the held button is
        // released once its page (or failure) arrives, not while it loads.
        if (page === 'history' && hadHistoryAnswer) {
            historyPending = false;
            if (historyTimer) {
                clearTimeout(historyTimer);
                historyTimer = 0;
            }
            historyNotice = '';
        }
        if (page === 'history' && historyHeld && !historyBusy()) {
            historyHeld = '';
        }

        if (!state.visible && el.menu.contains(document.activeElement)) {
            document.activeElement.blur();
        }
        // Only the native opening route selects activation; later snapshots never change navigation.
        if (!state.visible || newSession) {
            showPage(state.visible && snap.activationEntry ? 'npc' : 'main');
        }
        renderBindings();
        renderRecent();
        renderNpc();
        renderSettings();
        renderHistory();
        el.menu.hidden = !state.visible;

        updateControls();
        if ((!wasShown || newSession) && isShown()) {
            focusDefault();
        }
        focusAfterReload();
        return true;
    }

    // Sends one action for the current session. The guard is armed before the
    // call so a render made from inside the call is not overwritten, and it
    // expires on its own if native never answers.
    function sendCommand(action) {
        if (!canCommand()) {
            updateControls();
            return;
        }
        if (action === 'open_chat' && !state.canOpenChat) {
            updateControls();
            return;
        }
        if (action === 'open_browser' && state.browser !== 'ready') {
            updateControls();
            return;
        }
        var payload = JSON.stringify({ action: action, session: state.session });
        pendingAction = action;
        localNotice = '';
        pendingTimer = setTimeout(function () {
            pendingTimer = 0;
            pendingAction = '';
            updateControls();
        }, COMMAND_GUARD_MS);
        try {
            window.chim4MenuCommand(payload);
        } catch (e) {
            clearPending();
            localNotice = 'Could not reach CHIM. Try again or press Esc.';
        }
        updateControls();
    }

    function isComposing(event) {
        // Ignores keys that belong to an input method editor.
        return event.isComposing === true || event.keyCode === 229;
    }

    // Keeps Tab and Shift+Tab inside the menu, cycling the enabled buttons.
    function cycleFocus(event) {
        event.preventDefault();
        var buttons = focusableButtons();
        if (buttons.length === 0) {
            return;
        }
        var index = buttons.indexOf(document.activeElement);
        var next;
        if (index === -1) {
            next = event.shiftKey ? buttons.length - 1 : 0;
        } else if (event.shiftKey) {
            next = (index - 1 + buttons.length) % buttons.length;
        } else {
            next = (index + 1) % buttons.length;
        }
        buttons[next].focus();
    }

    el.narrators.addEventListener('click', function () { sendCommand('open_narrators'); });
    el.chat.addEventListener('click', function () {
        sendCommand('open_chat');
    });
    el.close.addEventListener('click', function (event) {
        if (keepCustomDraft('close', event.detail > 1)) { return; }
        sendCommand('close');
    });
    el.recent.addEventListener('click', openRecent);
    el.back.addEventListener('click', goBack);
    el.npc.addEventListener('click', openNpc);
    el.npcRetry.addEventListener('click', requestDetails);
    el.npcBack.addEventListener('click', function (event) {
        if (!keepCustomDraft('back', event.detail > 1)) { npcBack(); }
    });
    el.activationPreference.addEventListener('change', function () {
        activationDraft = el.activationPreference.value;
        activationNotice = '';
        renderActivation();
    });
    el.browser.addEventListener('click', function () { sendCommand('open_browser'); });
    el.learned.addEventListener('click', function () {
        if (el.learned.disabled) { return; }learnedParent = state.npc.request;showPage('learned');
        if (state.learned.reason !== 'unsupported' || state.learned.request !== 0) { requestLearned('learned_newest'); }
        renderLearned();updateControls();el.learnedBack.focus();
    });
    el.learnedNewest.addEventListener('click', function () { pressLearned(el.learnedNewest, 'learned_newest'); });
    el.learnedOlder.addEventListener('click', function () { pressLearned(el.learnedOlder, 'learned_older'); });
    el.learnedRefresh.addEventListener('click', function () { pressLearned(el.learnedRefresh, 'learned_refresh'); });
    // Retained parent Details needs no extra read or model/settings request on Back.
    function learnedBack() {
        if (hasBridge() && state.visible) { window.chim4MenuCommand(JSON.stringify({action: 'learned_back', session: state.session, detailsRequest: learnedParent})); }
        showPage('npc');updateControls();el.learned.focus();
    }
    el.learnedBack.addEventListener('click', learnedBack);
    el.diary.addEventListener('click', function () {
        if (!canNavigate()) { return; }showPage('diary');
        if (state.diary.reason !== 'unsupported' || state.diary.request !== 0) { requestDiary('diary_newest', true); }
        renderDiary();updateControls();el.diaryBack.focus();
    });
    el.diaryNewest.addEventListener('click', function () { pressDiary(el.diaryNewest, 'diary_newest'); });
    el.diaryOlder.addEventListener('click', function () { pressDiary(el.diaryOlder, 'diary_older'); });
    el.diaryRefresh.addEventListener('click', function () { pressDiary(el.diaryRefresh, 'diary_refresh'); });
    // Back cancels the native result slot as well as hiding local prose.
    function diaryBack() {
        if (hasBridge() && state.visible) { window.chim4MenuCommand(JSON.stringify({action: 'diary_back', session: state.session})); }
        showPage('main');el.diaryEntry.textContent = '';updateControls();el.diary.focus();
    }
    el.diaryBack.addEventListener('click', diaryBack);
    el.customEdit.addEventListener('input', function () { endDiscardWarning(); renderCustom(); });
    el.customSave.addEventListener('click', function () { endDiscardWarning(); saveCustom(false); });
    el.customClear.addEventListener('click', function () { endDiscardWarning(); saveCustom(true); });
    // Reload waits while a sent Save or Clear is pending. After an unconfirmed send it warns that the
    // save may still finish; Reload does not cancel it. With a native scope the draft is kept, so there
    // is nothing to confirm; an older native without one keeps the original discard prompt.
    el.customReload.addEventListener('click', function () {
        if (el.customReload.disabled || customPending) { return; }
        endDiscardWarning();
        if (customBind()) {
            customReloadFocus = true;
            requestDetails();
            focusAfterReload();
            return;
        }
        var prompt = customBlocked
            ? 'The save was not confirmed and may still finish. Reload the saved text and discard this local draft? Copy anything you want to keep first.'
            : 'Reload saved Custom and discard this draft? Copy any text you want to keep first.';
        if ((customBlocked || el.customEdit.value !== customBaseline) && !window.confirm(prompt)) { return; }
        requestDetails();
    });
    // Explicit discard of the local draft only; the editor shows the saved text of this view again.
    el.customDiscard.addEventListener('click', function () {
        if (el.customDiscard.disabled || customPending) { return; }
        endDiscardWarning();
        if (!window.confirm('Discard your Custom draft and show the saved text? Copy anything you want to keep first.')) { return; }
        discardCustomDraft();
        renderCustom();
        updateControls();
        if (isReachable(el.customEdit)) { el.customEdit.focus(); }
    });
    el.draftDiscard.addEventListener('click', function () {
        if (el.draftDiscard.disabled || customPending) { return; }
        endDiscardWarning();
        if (!window.confirm('Discard your kept Custom draft? Copy anything you want to keep first.')) { return; }
        discardCustomDraft();
        renderNpc();
        updateControls();
    });
    el.activationSave.addEventListener('click', function () { activationCommand(true); });
    el.activationRefresh.addEventListener('click', function () { activationCommand(false); });
    // Local navigation only: no native command, request, timer or write.
    el.controls.addEventListener('click', function () {
        if (!canNavigate()) { return; }
        showPage('controls');renderBindings();updateControls();el.controlsBack.focus();
    });
    el.controlsBack.addEventListener('click', controlsBack);
    el.settings.addEventListener('click', openSettings);
    el.narrationMode.addEventListener('change', function () {
        if (!el.narrationMode.disabled && ['off', 'text_only', 'character_voice'].indexOf(el.narrationMode.value) !== -1) {
            narrationDraft = el.narrationMode.value;renderSettings();updateControls();
        }
    });
    el.narrationSave.addEventListener('click', saveNarration);
    el.narrationRefresh.addEventListener('click', function () {
        if (!el.narrationRefresh.disabled) { requestSettings(); }
    });
    el.settingsRetry.addEventListener('click', requestSettings);
    el.settingsBack.addEventListener('click', settingsBack);
    el.history.addEventListener('click', openHistory);
    el.historyOlder.addEventListener('click', function () {
        requestHistory('history_older', 'older');
    });
    el.historyNewest.addEventListener('click', function () {
        requestHistory('history_newest', 'newest');
    });
    el.historyRetry.addEventListener('click', function () {
        requestHistory('history_retry', 'retry');
    });
    el.historyBack.addEventListener('click', historyBack);
    el.statusBar.addEventListener('click', function () {
        sendCommand('status_bar');
    });
    el.miniHud.addEventListener('click', function () {
        sendCommand('minihud');
    });
    el.miniHudRefresh.addEventListener('click', function () {
        sendCommand('minihud_refresh');
    });

    // Escape goes Back from the subpage and closes the main page, Tab stays
    // inside the menu, and a held Enter does not repeat. A single Enter
    // activates the focused button as normal.
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Enter' || event.key === 'Escape') {
            heldKey = event.key;
        }
        if (!isShown() || isComposing(event)) {
            return;
        }
        if (event.key === 'Escape') {
            event.preventDefault();
            if (page === 'controls') {
                controlsBack();
            } else if (page === 'recent') {
                goBack();
            } else if (page === 'npc') {
                if (!keepCustomDraft('escape', event.repeat)) { npcBack(); }
            } else if (page === 'settings') {
                settingsBack();
            } else if (page === 'learned') {
                learnedBack();
            } else if (page === 'diary') {
                diaryBack();
            } else if (page === 'history') {
                historyBack();
            } else if (state.rendered) {
                sendCommand('close');
            }
        } else if (event.key === 'Tab') {
            cycleFocus(event);
        } else if (event.key === 'Enter' && event.repeat) {
            event.preventDefault();
        }
    });

    // A key held when a Custom draft warning appeared counts again only after it is released.
    document.addEventListener('keyup', function (event) {
        if (event.key === heldKey) { heldKey = ''; discardReleased = true; }
    });

    // Focus the player moves elsewhere (Tab, a click) releases a held paging button, which may then
    // become disabled. The held button itself is never focused again by script.
    document.addEventListener('focusin', function (event) {
        if (learnedHeld && event.target !== learnedHeld) { learnedHeld = null; renderLearned(); }
        if (diaryHeld && event.target !== diaryHeld) { diaryHeld = null; renderDiary(); }
    });

    // The native bridge may be injected after load; re-check when the view
    // regains attention instead of polling. Losing focus also ends any held key.
    window.addEventListener('focus', updateControls);
    window.addEventListener('blur', function () { heldKey = ''; discardReleased = true; });
    document.addEventListener('visibilitychange', function () {
        if (!document.hidden) {
            updateControls();
        }
    });

    // Entry point for native snapshots. Returns true only when the snapshot
    // was valid and newer than the one on screen.
    window.chim4MenuRender = function (json) {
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

    showPage('main');
    renderRecent();
    renderNpc();
    renderSettings();
    renderHistory();
    updateControls();
}());
