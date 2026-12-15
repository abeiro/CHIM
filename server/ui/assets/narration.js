/**
 * Narration page: browse narrators and keep page-only drafts.
 *
 * Server mode (data-narration-state="confirmed") reads only the server-rendered snapshot, makes no
 * requests, stores nothing, and cannot apply an edit or change the narrator selected in game.
 *
 * Bridge mode (data-narration-state="bridge") is used only when the server passed an explicit
 * bridge URL, and only when that URL is this page's own origin, on a loopback host, ending in
 * /api/v1/narrator/web. Every request is a same-origin JSON POST made by a button press: open,
 * code, probe, snapshot, stage, status or close. Nothing polls, retries, re-sends or selects a
 * narrator. The session secret lives only in the bridge's HttpOnly cookie; the pairing code, the
 * snapshot guard and staged operations live only in this page's memory and are never stored,
 * logged or put in a URL. A draft is kept through every error, timeout, stale snapshot,
 * disconnect or new pairing, and is never rebased or re-sent without an explicit choice. A draft
 * is marked applied only by a status answer for that same operation carrying a new, well-formed
 * receipt while the request generation and pairing it was staged under are still current.
 */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const root = document.querySelector('.narration-panel[data-narration-state="confirmed"], .narration-panel[data-narration-state="bridge"]');
    const view = root?.querySelector('#narration-view');
    const dialog = root?.querySelector('#narration-editor');
    if (!root || !view || !dialog) return;
    const bridgeMode = root.dataset.narrationState === 'bridge';

    // Donor narrator_management.php order: Core Settings, Profile & Voice, Character Description.
    const LIMITS = {name: 120, voice: 256, background: 8000, personality: 4000, style: 4000};
    const TEXT_KEYS = Object.keys(LIMITS);
    const LABELS = {name: 'Narrator name', personality: 'Personality', background: 'Background', style: 'Speech style', voice: 'Voice ID', profile_id: 'Profile',
        welcome_enabled: 'Welcome narration', welcome_cooldown: 'Welcome cooldown', book_mode: 'Book reading', book_lines_per_batch: 'Lines per batch', books_only_narrator: 'Book Menu summaries',
        random_enabled: 'Random comments', random_chance: 'Random chance', random_cooldown: 'Random cooldown', bored_enabled: 'Bored comments', bored_chance: 'Bored chance',
        quest_comment_enabled: 'Quest comments', quest_comment_chance: 'Quest comment chance', quest_comment_cooldown: 'Shared quest comment cooldown',
        read_all_history: 'Read other narrators’ history', prompt_head: 'Author direction', goals: 'Goals', oghma_knowledge_tags: 'Oghma knowledge tags', welcome_prompt: 'Welcome request',
        random_prompt: 'Random comment request', bored_prompt: 'Bored comment request', quest_comment_prompt: 'Quest comment request'};
    // v24 private prompt texts of an ordinary narrator (UTF-8 byte limits of the string as sent). Each key is its own
    // presence group: absent (undefined here) means not set and is never filled; "" is an explicit clear; both mean no override.
    const PROMPT_LIMITS = {prompt_head: 2000, goals: 1000, oghma_knowledge_tags: 500, welcome_prompt: 600, random_prompt: 600, bored_prompt: 600, quest_comment_prompt: 600};
    const PROMPT_KEYS = Object.keys(PROMPT_LIMITS);
    const PROMPT_FIELDS = {prompt_head: 'prompt-head', goals: 'goals', oghma_knowledge_tags: 'oghma-tags', welcome_prompt: 'welcome-prompt',
        random_prompt: 'random-prompt', bored_prompt: 'bored-prompt', quest_comment_prompt: 'quest-prompt'};
    // The game and server trim with PHP trim (space, tab, CR, LF, vertical tab) only, so drafts are trimmed the same way.
    const phpTrim = (value) => value.replace(/^[ \t\r\n\v]+|[ \t\r\n\v]+$/g, '');
    const isPromptText = (key, value) => typeof value === 'string' && bytes(value) <= PROMPT_LIMITS[key] && !value.includes('\0');
    const readPrompts = (item) => Object.fromEntries(PROMPT_KEYS.map((key) => [key, item && Object.hasOwn(item, key) && isPromptText(key, item[key]) ? item[key] : undefined]));
    const DIFF_KEYS = ['name', 'profile_id', 'voice', 'background', 'personality', 'style', 'welcome_enabled', 'welcome_cooldown', 'book_mode', 'book_lines_per_batch', 'books_only_narrator',
        'random_enabled', 'random_chance', 'random_cooldown', 'bored_enabled', 'bored_chance', 'quest_comment_enabled', 'quest_comment_chance', 'quest_comment_cooldown', 'read_all_history', ...PROMPT_KEYS];
    const PROFILE_MAX = 2147483647;
    // Optional welcome settings. Checkpoints and snapshots from before they existed carry neither key:
    // those read as off and 10 minutes, so drafts and conflict checks always compare complete values.
    const WELCOME_KEYS = ['welcome_cooldown', 'welcome_enabled'];
    const WELCOME_DEFAULTS = {welcome_enabled: false, welcome_cooldown: 10};
    const COOLDOWN_MIN = 1;
    const COOLDOWN_MAX = 1440;
    const isCooldown = (value) => Number.isInteger(value) && value >= COOLDOWN_MIN && value <= COOLDOWN_MAX;
    const readWelcome = (item) => ({
        welcome_enabled: item.welcome_enabled === true,
        welcome_cooldown: isCooldown(item.welcome_cooldown) ? item.welcome_cooldown : WELCOME_DEFAULTS.welcome_cooldown,
    });
    // Optional book reading settings of an ordinary narrator, kept the same way: absent reads as auto and 8 lines per batch.
    const BOOK_KEYS = ['book_lines_per_batch', 'book_mode'];
    const BOOK_DEFAULTS = {book_mode: 'auto', book_lines_per_batch: 8};
    const BOOK_MODES = ['auto', 'stop'];
    const isBookMode = (value) => BOOK_MODES.includes(value);
    const BATCH_MAX = Number.MAX_SAFE_INTEGER;
    const isBatch = (value) => Number.isSafeInteger(value) && value >= 1;
    // Typed batch sizes: digits only, compared exactly (as BigInt) against the largest safe integer, so every
    // safe 16-digit value is kept and any larger value is rejected instead of being rounded into range. The field's
    // maxlength is looser than 16 so an over-long paste is shown and rejected, never silently cut to a different number.
    const parseBatch = (raw) => {
        if (!/^[0-9]{1,16}$/.test(raw)) return NaN;
        return BigInt(raw) <= BigInt(BATCH_MAX) ? Number(raw) : NaN;
    };
    const readBook = (item) => ({
        book_mode: isBookMode(item.book_mode) ? item.book_mode : BOOK_DEFAULTS.book_mode,
        book_lines_per_batch: isBatch(item.book_lines_per_batch) ? item.book_lines_per_batch : BOOK_DEFAULTS.book_lines_per_batch,
    });
    // Optional Book Menu summary switch of an ordinary narrator, its own group so a game that does not report it never
    // receives it unless the draft changes it: absent or malformed reads as off.
    const SUMMARY_KEYS = ['books_only_narrator'];
    const readSummary = (item) => ({books_only_narrator: item.books_only_narrator === true});
    // Optional random and bored settings of an ordinary narrator, kept the same way: absent reads as off, 15%, 2 turns, off and 25%.
    const RANDOM_KEYS = ['random_chance', 'random_cooldown', 'random_enabled'];
    const BORED_KEYS = ['bored_chance', 'bored_enabled'];
    const TRIGGER_DEFAULTS = {random_chance: 15, random_cooldown: 2, bored_chance: 25};
    const CHANCE_MIN = 1;
    const CHANCE_MAX = 100;
    const TURNS_MIN = 0;
    const TURNS_MAX = 10;
    const isChance = (value) => Number.isInteger(value) && value >= CHANCE_MIN && value <= CHANCE_MAX;
    const isTurns = (value) => Number.isInteger(value) && value >= TURNS_MIN && value <= TURNS_MAX;
    const readTriggers = (item) => ({
        random_enabled: item.random_enabled === true,
        random_chance: isChance(item.random_chance) ? item.random_chance : TRIGGER_DEFAULTS.random_chance,
        random_cooldown: isTurns(item.random_cooldown) ? item.random_cooldown : TRIGGER_DEFAULTS.random_cooldown,
        bored_enabled: item.bored_enabled === true,
        bored_chance: isChance(item.bored_chance) ? item.bored_chance : TRIGGER_DEFAULTS.bored_chance,
    });
    // Optional quest comment settings of an ordinary narrator, kept the same way: absent reads as off, 10% and 3 minutes.
    const QUEST_KEYS = ['quest_comment_chance', 'quest_comment_cooldown', 'quest_comment_enabled'];
    const QUEST_DEFAULTS = {quest_comment_chance: 10, quest_comment_cooldown: 3};
    const QUEST_CHANCE_MIN = 0;
    const QUEST_MINUTES_MIN = 1;
    const QUEST_MINUTES_MAX = 60;
    const isQuestChance = (value) => Number.isInteger(value) && value >= QUEST_CHANCE_MIN && value <= CHANCE_MAX;
    const isQuestMinutes = (value) => Number.isInteger(value) && value >= QUEST_MINUTES_MIN && value <= QUEST_MINUTES_MAX;
    const readQuest = (item) => ({
        quest_comment_enabled: item.quest_comment_enabled === true,
        quest_comment_chance: isQuestChance(item.quest_comment_chance) ? item.quest_comment_chance : QUEST_DEFAULTS.quest_comment_chance,
        quest_comment_cooldown: isQuestMinutes(item.quest_comment_cooldown) ? item.quest_comment_cooldown : QUEST_DEFAULTS.quest_comment_cooldown,
    });
    // Optional history switch of an ordinary narrator, its own group: when on, this narrator reads the loaded history of
    // every other ordinary narrator, whatever their own opt-in. Absent or malformed reads as off. Only a game whose
    // snapshot says read_all_history_supported: true may report it, and only then is it shown, edited or sent.
    const HISTORY_KEYS = ['read_all_history'];
    const readHistory = (item) => ({read_all_history: item.read_all_history === true});
    const encoder = new TextEncoder();
    const form = dialog.querySelector('#narration-editor-form');
    const live = root.querySelector('#narration-live');
    const field = (key) => dialog.querySelector('#narration-f-' + key);
    const bytes = (value) => encoder.encode(value).length;
    const isProfileId = (value) => value === null || Number.isSafeInteger(value);
    const isLabel = (value) => value === null || typeof value === 'string';
    const copyValues = (item) => Object.fromEntries(DIFF_KEYS.map((key) => [key, item[key]]));
    const differs = (a, b) => DIFF_KEYS.some((key) => a[key] !== b[key]);

    const el = (tag, attrs = {}, ...children) => {
        const node = document.createElement(tag);
        for (const [key, value] of Object.entries(attrs)) {
            if (value === null || value === undefined || value === false) continue;
            if (key === 'text') node.textContent = value;
            else if (key === 'onClick') node.addEventListener('click', value);
            else node.setAttribute(key, value === true ? '' : value);
        }
        for (const child of children) {
            if (child === null || child === undefined || child === false) continue;
            node.append(child);
        }
        return node;
    };
    const tag = (variant, text, dot = false) => el('span', {class: 'narration-tag ' + variant},
        dot ? el('span', {class: 'narration-dot', 'aria-hidden': 'true'}) : null, text);
    const clock = (date) => date.toLocaleTimeString([], {hour: '2-digit', minute: '2-digit', second: '2-digit'});

    /* Data sources */

    // Server mode: only well-formed snapshots are shown; anything else falls back to unavailable.
    const readServerSnapshot = () => {
        let data;
        try {
            data = JSON.parse(view.dataset.narrationSnapshot || '');
        } catch {
            return null;
        }
        // The server renders the empty state itself, so a snapshot here always lists narrators.
        if (!data || typeof data !== 'object' || !Array.isArray(data.narrators) || data.narrators.length === 0 || !Array.isArray(data.profiles)) return null;
        if (!(data.active_id === null || typeof data.active_id === 'string') || !isProfileId(data.default_profile_id)) return null;
        const ids = new Set();
        const narrators = [];
        for (const item of data.narrators) {
            if (!item || typeof item !== 'object' || typeof item.id !== 'string' || item.id === '' || ids.has(item.id)) return null;
            if (!TEXT_KEYS.every((key) => typeof item[key] === 'string') || !isProfileId(item.profile_id)) return null;
            ids.add(item.id);
            narrators.push({id: item.id, name: item.name, personality: item.personality, background: item.background, style: item.style, voice: item.voice, profile_id: item.profile_id, ...readWelcome(item), ...readBook(item), ...readSummary(item), ...readTriggers(item), ...readQuest(item), ...readHistory({}), ...readPrompts(item)});
        }
        const profiles = readProfiles(data.profiles);
        if (!profiles) return null;
        return {activeId: data.active_id, defaultProfileId: data.default_profile_id, narrators, profiles};
    };

    function readProfiles(list) {
        const profiles = [];
        for (const item of list) {
            if (!item || typeof item !== 'object' || !Number.isSafeInteger(item.id) || typeof item.name !== 'string') return null;
            if (!isLabel(item.llm) || !isLabel(item.tts)) return null;
            profiles.push({id: item.id, name: item.name, llm: item.llm, tts: item.tts});
        }
        return profiles;
    }

    // Bridge mode: profile names only from metadata the server rendered; null means "not supplied".
    const readProfileMeta = () => {
        let data;
        try {
            data = JSON.parse(view.dataset.narrationProfiles || '');
        } catch {
            return {profiles: null, defaultProfileId: null};
        }
        if (!data || typeof data !== 'object' || data.supplied !== true || !Array.isArray(data.profiles) || !isProfileId(data.default_profile_id)) {
            return {profiles: null, defaultProfileId: null};
        }
        // A bridge edit can only carry 1..2147483647, so other ids are never offered.
        const profiles = readProfiles(data.profiles)?.filter((item) => item.id >= 1 && item.id <= PROFILE_MAX) ?? null;
        return {profiles, defaultProfileId: profiles ? data.default_profile_id : null};
    };

    // The bridge URL must be this page's own origin on a loopback host, with the bridge's exact path ending.
    const readBridgeUrl = () => {
        const host = window.location.hostname.toLowerCase();
        const loopback = host === 'localhost' || host === '[::1]' || /^127(\.\d{1,3}){3}$/.test(host);
        let url;
        try {
            url = new URL(root.dataset.narrationBridge || '', window.location.href);
        } catch {
            return null;
        }
        if (!loopback || url.origin !== window.location.origin || url.username !== '' || url.password !== ''
            || url.search !== '' || url.hash !== '' || !/\/api\/v1\/narrator\/web$/.test(url.pathname)) return null;
        return url.pathname;
    };

    const unavailable = (title, text) => el('section', {class: 'connector-card narration-state is-unavailable'},
        el('h2', {class: 'connector-title', text: title}),
        el('p', {class: 'hint', text}));

    let snapshot = null;
    let meta = {profiles: null, defaultProfileId: null};
    let bridgeUrl = null;
    const bridgeCard = bridgeMode ? root.querySelector('#narration-bridge') : null;
    if (bridgeMode) {
        bridgeUrl = readBridgeUrl();
        if (!bridgeUrl || !bridgeCard) {
            // Inert: no request is ever made with an address this page will not trust.
            root.dataset.narrationState = 'unavailable';
            bridgeCard?.replaceWith(unavailable('Live bridge unavailable', 'The server passed a bridge address this page will not use. The bridge works only from this computer, at this page’s own address. Nothing was sent. Use CHIM Chat in Skyrim to view or edit narrators.'));
            view.remove();
            live?.remove();
            dialog.remove();
            return;
        }
        meta = readProfileMeta();
    } else {
        snapshot = readServerSnapshot();
        if (!snapshot) {
            root.dataset.narrationState = 'unavailable';
            view.replaceChildren(unavailable('Narrators unavailable', 'The narrator snapshot for this page could not be read, so nothing is shown. Use CHIM Chat in Skyrim to view or edit narrators.'));
            // Drop the confirmed scope card, status region and editor so only the unavailable view remains.
            root.querySelector('.narration-scope')?.remove();
            live?.remove();
            dialog.remove();
            return;
        }
        meta = {profiles: snapshot.profiles, defaultProfileId: snapshot.defaultProfileId};
    }

    /*
     * Volatile page state: drafts survive browsing, errors and new pairings, not reloads.
     * A draft is {values, base, baseGuard, basePairGen, status, note, operation, requestGen, opPairGen, expiresAt}.
     * status: draft | sending | awaiting | uncertain | applied. Only "draft" can be edited or sent.
     */
    const state = {
        viewingId: null, editingId: null, drafts: new Map(),
        // Bridge only. session: unknown | none | open | paired. pairGen changes whenever the pairing may have changed.
        session: 'unknown', pairGen: 0, requestGen: 0, busy: false, notice: null, confirm: null, code: null, codeExpires: null,
    };
    let codeTimer = 0;
    const seenOperations = new Set();
    const usedReceipts = new Set();

    const narrator = (id) => snapshot?.narrators.find((item) => item.id === id) || null;
    // Whether the game said it stores the private prompt texts; only then are they shown, edited or sent.
    const promptCapable = () => bridgeMode && snapshot?.promptTexts === true;
    // Whether the game said it supports Read other narrators' history; only then is it shown, edited or sent.
    const historyCapable = () => bridgeMode && snapshot?.historySupported === true;
    const profile = (id) => meta.profiles?.find((item) => item.id === id) || null;
    const announce = (message) => {
        live.textContent = '';
        window.setTimeout(() => { live.textContent = message; }, 30);
    };

    // Stored assignment beside what the current server profiles would resolve.
    const routing = (profileId) => {
        if (meta.profiles === null) {
            // No safe profile metadata: keep the number, never invent a name or connector.
            if (profileId === null) return {label: 'None assigned', note: 'Follows the default profile.', effective: null, missing: false, unknown: true};
            return {label: 'Selected profile', note: 'Profile names are not available on this page.', effective: null, missing: false, unknown: true};
        }
        if (profileId === null) {
            const fallback = meta.defaultProfileId === null ? null : profile(meta.defaultProfileId);
            const note = fallback ? 'Follows the default profile, ' + fallback.name + '.' : 'Follows the default profile.';
            return {label: 'None assigned', note, effective: fallback, missing: false, unknown: false};
        }
        const stored = profile(profileId);
        if (!stored) return {label: 'Saved profile (no longer exists)', note: 'Choose an existing profile before this narrator can reply.', effective: null, missing: true, unknown: false};
        return {label: stored.name, note: null, effective: stored, missing: false, unknown: false};
    };
    const effectiveText = (route, key) => {
        if (route.unknown) return 'Not shown on this page';
        if (route.missing) return 'Unavailable';
        if (!route.effective) return 'Resolved when the narrator speaks';
        return route.effective[key] || 'Not configured';
    };
    const shown = (key, value) => {
        if (key === 'profile_id') return routing(value).label;
        if (key === 'welcome_enabled') return value ? 'On' : 'Off';
        if (key === 'welcome_cooldown') return value + (value === 1 ? ' minute' : ' minutes');
        if (key === 'book_mode') return value === 'stop' ? 'Stop: wait after each comment' : 'Auto: continue after each comment';
        if (key === 'book_lines_per_batch') return value + (value === 1 ? ' line' : ' lines');
        if (key === 'books_only_narrator') return value ? 'On: the Chat key in the Book Menu asks for a summary' : 'Off';
        if (key === 'random_enabled' || key === 'bored_enabled' || key === 'quest_comment_enabled') return value ? 'On' : 'Off';
        if (key === 'read_all_history') return value ? 'On: reads every other narrator’s loaded history' : 'Off';
        if (key === 'random_chance' || key === 'bored_chance' || key === 'quest_comment_chance') return value + '%';
        if (key === 'quest_comment_cooldown') return value + (value === 1 ? ' minute' : ' minutes');
        if (key === 'random_cooldown') return value + (value === 1 ? ' turn' : ' turns');
        if (PROMPT_KEYS.includes(key)) {
            if (value === undefined) return 'Not set (default used)';
            if (value === '') return 'Cleared (default used)';
            return value;
        }
        return value === '' ? '(empty)' : value;
    };

    const focusById = (selector, id) => {
        for (const node of view.querySelectorAll(selector)) {
            if (node.dataset.id === id) {
                node.focus();
                return;
            }
        }
    };

    /* Bridge requests */

    const NAME = /^[A-Za-z0-9._:-]{1,128}$/;
    const CODE = /^[0-9A-HJKMNP-TV-Z]{4}(-[0-9A-HJKMNP-TV-Z]{4}){7}$/;
    const GAME_REFUSALS = ['session_changed', 'not_ready', 'stale_snapshot', 'unknown_entry', 'bad_request', 'busy'];
    const isName = (value) => typeof value === 'string' && NAME.test(value);
    const exact = (value, names) => !!value && typeof value === 'object' && !Array.isArray(value)
        && Object.keys(value).sort().join('\n') === names.join('\n');
    const REQUEST_TIMEOUT_MS = 10000;
    const CODE_LIFETIME_MS = 120000;
    const MAX_STAGE_BYTES = 32768;

    // One same-origin JSON POST. Nothing about the request or answer is logged or kept beyond the caller.
    const call = async (action, fields = {}) => {
        const controller = new AbortController();
        const timer = window.setTimeout(() => controller.abort(), REQUEST_TIMEOUT_MS);
        try {
            const response = await fetch(bridgeUrl, {
                method: 'POST', mode: 'same-origin', credentials: 'same-origin', cache: 'no-store', redirect: 'error',
                headers: {'Content-Type': 'application/json'}, body: JSON.stringify({action, ...fields}), signal: controller.signal,
            });
            let body = null;
            try {
                body = JSON.parse(await response.text());
            } catch {
                body = null;
            }
            if (!body || typeof body !== 'object' || Array.isArray(body)) body = null;
            const error = body && typeof body.error === 'string' && /^[a-z_]{1,40}$/.test(body.error) ? body.error : null;
            return {status: response.status, body, error};
        } catch {
            return {status: 0, body: null, error: controller.signal.aborted ? 'local_timeout' : 'network'};
        } finally {
            window.clearTimeout(timer);
        }
    };

    const ERRORS = {
        network: 'The bridge could not be reached. Check that the CHIM server is running on this computer.',
        local_timeout: 'The bridge did not answer in time.',
        timeout: 'The game did not answer in time.',
        busy: 'The bridge is busy with another request. Try again in a moment.',
        not_paired: 'This page is not paired with the game.',
        no_session: 'This browser has no bridge session yet.',
        unknown_session: 'The bridge session ended.',
        too_many_sessions: 'Too many editor sessions are open on this computer. End one and try again.',
        already_paired: 'This browser session is already paired with the game.',
        relay_unavailable: 'The CHIM server relay is not running or did not answer.',
        relay_not_local: 'The CHIM server relay is not set up on this computer.',
        local_only: 'The bridge accepts requests only from this computer.',
        same_origin_only: 'The bridge accepts requests only from this page’s own address.',
        bad_reply: 'The game sent an answer the bridge could not accept.',
        bad_request: 'The request was refused as malformed.',
        too_large: 'The request was too large.',
        stale_snapshot: 'The game changed since these values were read.',
        unknown_operation: 'The bridge no longer knows this staged edit.',
        not_ready: 'The game is not ready. Load a save in Skyrim, then try again.',
        session_changed: 'The game loaded another save or session since pairing.',
        unknown_entry: 'The game no longer has this narrator.',
    };
    const describe = (result) => ERRORS[result.error] || ('The bridge refused the request' + (result.status ? ' (HTTP ' + result.status + ').' : '.'));
    const isSessionGone = (result) => result.error === 'no_session' || result.error === 'unknown_session';

    const setNotice = (kind, text) => {
        state.notice = {kind, text};
        announce(text);
    };

    const clearCode = () => {
        state.code = null;
        state.codeExpires = null;
        window.clearTimeout(codeTimer);
    };

    // The pairing may be different now: pending edits cannot be checked from here any more, and the
    // last snapshot's guard no longer counts. Drafts themselves are never changed.
    const pairingChanged = (reason) => {
        state.pairGen += 1;
        state.confirm = null;
        clearCode();
        for (const draft of state.drafts.values()) {
            if (draft.status !== 'awaiting' && draft.status !== 'sending') continue;
            draft.status = 'uncertain';
            draft.note = reason + ' This page can no longer check whether the staged edit was approved. Check CHIM Chat in Skyrim. The draft is kept until you discard it or reload.';
        }
    };
    const sessionGone = (result) => {
        state.session = 'none';
        pairingChanged('The bridge session ended.');
        setNotice('error', describe(result) + ' Drafts are kept. Choose Open editor pairing to pair again.');
    };
    const disconnected = (reason) => {
        const wasPaired = state.session === 'paired';
        state.session = 'open';
        if (wasPaired) pairingChanged('The game is no longer paired.');
        setNotice('error', reason + ' Drafts are kept. Get a new code to pair again.');
    };

    // Rebuilds a live snapshot from the bridge's answer; anything unexpected keeps the previous one.
    const parseLiveSnapshot = (body) => {
        if (!exact(body, ['ok', 'snapshot']) || body.ok !== true) return null;
        const data = body.snapshot;
        // prompt_texts is optional and only ever true: the game stores the private prompt texts. Without it no entry may report one.
        const promptTexts = data && typeof data === 'object' && Object.hasOwn(data, 'prompt_texts');
        // read_all_history_supported is optional the same way and only ever true. Without it no entry may report read_all_history.
        const historySupported = data && typeof data === 'object' && Object.hasOwn(data, 'read_all_history_supported');
        const topKeys = ['guard', 'narrators', ...(promptTexts ? ['prompt_texts'] : []), ...(historySupported ? ['read_all_history_supported'] : []), 'selected'];
        if (!exact(data, topKeys) || (promptTexts && data.prompt_texts !== true) || (historySupported && data.read_all_history_supported !== true)
            || !isName(data.guard) || !(data.selected === null || isName(data.selected))
            || !Array.isArray(data.narrators) || data.narrators.length > 64) return null;
        const ids = new Set();
        const marked = [];
        const narrators = [];
        for (const entry of data.narrators) {
            if (!exact(entry, ['id', 'name', 'selected', 'settings']) || !isName(entry.id) || ids.has(entry.id) || typeof entry.selected !== 'boolean') return null;
            const settings = entry.settings;
            // The six settings always; the welcome, book, book summary, random, bored and quest comment settings, and each private prompt text, only when the game reports them, and then well-formed.
            const reported = (keys) => keys.filter((key) => settings && typeof settings === 'object' && Object.hasOwn(settings, key));
            const welcomeKeys = reported(WELCOME_KEYS);
            const bookKeys = reported(BOOK_KEYS);
            const summaryKeys = reported(SUMMARY_KEYS);
            const randomKeys = reported(RANDOM_KEYS);
            const boredKeys = reported(BORED_KEYS);
            const questKeys = reported(QUEST_KEYS);
            const promptKeys = reported(PROMPT_KEYS);
            const historyKeys = reported(HISTORY_KEYS);
            if (!exact(settings, ['background', 'name', 'personality', 'profile_id', 'style', 'voice', ...welcomeKeys, ...bookKeys, ...summaryKeys, ...randomKeys, ...boredKeys, ...questKeys, ...historyKeys, ...promptKeys].sort())) return null;
            if (historyKeys.length && (!historySupported || typeof settings.read_all_history !== 'boolean')) return null;
            if ((!promptTexts && promptKeys.length) || !promptKeys.every((key) => isPromptText(key, settings[key]))) return null;
            if (welcomeKeys.includes('welcome_enabled') && typeof settings.welcome_enabled !== 'boolean') return null;
            if (welcomeKeys.includes('welcome_cooldown') && !isCooldown(settings.welcome_cooldown)) return null;
            if (bookKeys.includes('book_mode') && !isBookMode(settings.book_mode)) return null;
            if (bookKeys.includes('book_lines_per_batch') && !isBatch(settings.book_lines_per_batch)) return null;
            if (summaryKeys.includes('books_only_narrator') && typeof settings.books_only_narrator !== 'boolean') return null;
            if (randomKeys.includes('random_enabled') && typeof settings.random_enabled !== 'boolean') return null;
            if (randomKeys.includes('random_chance') && !isChance(settings.random_chance)) return null;
            if (randomKeys.includes('random_cooldown') && !isTurns(settings.random_cooldown)) return null;
            if (boredKeys.includes('bored_enabled') && typeof settings.bored_enabled !== 'boolean') return null;
            if (boredKeys.includes('bored_chance') && !isChance(settings.bored_chance)) return null;
            if (questKeys.includes('quest_comment_enabled') && typeof settings.quest_comment_enabled !== 'boolean') return null;
            if (questKeys.includes('quest_comment_chance') && !isQuestChance(settings.quest_comment_chance)) return null;
            if (questKeys.includes('quest_comment_cooldown') && !isQuestMinutes(settings.quest_comment_cooldown)) return null;
            if (!TEXT_KEYS.every((key) => typeof settings[key] === 'string' && bytes(settings[key]) <= LIMITS[key] && !settings[key].includes('\0'))) return null;
            if (!(settings.profile_id === null || (Number.isInteger(settings.profile_id) && settings.profile_id >= 1 && settings.profile_id <= PROFILE_MAX))) return null;
            if (entry.name === '' || entry.name !== settings.name) return null;
            ids.add(entry.id);
            if (entry.selected) marked.push(entry.id);
            narrators.push({id: entry.id, ...copyValues({...settings, ...readWelcome(settings), ...readBook(settings), ...readSummary(settings), ...readTriggers(settings), ...readQuest(settings), ...readHistory(settings), ...readPrompts(settings)}),
                welcomeReported: welcomeKeys.length > 0, bookReported: bookKeys.length > 0, summaryReported: summaryKeys.length > 0,
                randomReported: randomKeys.length > 0, boredReported: boredKeys.length > 0, questReported: questKeys.length > 0, historyReported: historyKeys.length > 0});
        }
        if (marked.join('\n') !== (data.selected === null ? '' : data.selected)) return null;
        return {guard: data.guard, activeId: data.selected, narrators, promptTexts, historySupported, pairGen: state.pairGen, readAt: new Date()};
    };

    const pendingCount = () => [...state.drafts.values()].filter((draft) => draft.status === 'awaiting').length;

    const actions = {
        async open() {
            const result = await call('open');
            if (result.status === 200 && exact(result.body, ['ok']) && result.body.ok === true) {
                state.session = 'open';
                pairingChanged('A new pairing was opened.');
                setNotice('ok', 'Editor pairing opened. Choose Get pairing code next.');
                return 'code';
            }
            // The bridge ends any earlier session before it opens one, so the old pairing may be gone.
            state.session = 'unknown';
            pairingChanged('The earlier pairing may have ended.');
            setNotice('error', 'Editor pairing did not open. ' + describe(result));
            return 'open';
        },
        async code() {
            const result = await call('code');
            if (result.status === 200 && exact(result.body, ['code']) && typeof result.body.code === 'string' && CODE.test(result.body.code)) {
                state.session = 'open';
                state.code = result.body.code;
                state.codeExpires = new Date(Date.now() + CODE_LIFETIME_MS);
                window.clearTimeout(codeTimer);
                codeTimer = window.setTimeout(() => {
                    if (!state.code) return;
                    clearCode();
                    setNotice('info', 'The pairing code expired and was removed from the page. If you have not paired yet, get a new code.');
                    renderBridge(null);
                }, CODE_LIFETIME_MS);
                setNotice('ok', 'Pairing code ready. Paste it in CHIM Chat in Skyrim, then choose Check connection.');
                return 'copy';
            }
            if (result.error === 'already_paired') {
                state.session = 'paired';
                setNotice('ok', 'This browser session is already paired with the game.');
                return 'probe';
            }
            if (isSessionGone(result)) {
                sessionGone(result);
                return 'open';
            }
            setNotice('error', 'No code was issued. ' + describe(result));
            return 'code';
        },
        async probe() {
            const result = await call('probe');
            if (result.status === 200 && exact(result.body, ['ok']) && result.body.ok === true) {
                const wasPaired = state.session === 'paired';
                state.session = 'paired';
                clearCode();
                setNotice('ok', wasPaired ? 'Still connected to the game.' : 'Connected to the game. Choose Refresh from game to read its narrators.');
                return wasPaired ? 'probe' : 'snapshot';
            }
            if (result.error === 'not_paired') {
                if (state.session === 'paired') disconnected('The game is no longer paired. It may have closed or reconnected.');
                else {
                    state.session = 'open';
                    setNotice('info', 'Not paired yet. Paste the code in CHIM Chat and press Pair there, then check again.');
                }
                return state.code ? 'probe' : 'code';
            }
            if (isSessionGone(result)) {
                sessionGone(result);
                return 'open';
            }
            setNotice('error', 'Connection not confirmed. ' + describe(result));
            return 'probe';
        },
        async snapshot() {
            const result = await call('snapshot');
            if (result.status === 200) {
                const next = parseLiveSnapshot(result.body);
                if (!next) {
                    setNotice('error', 'The game’s answer could not be read, so the previous values are kept.');
                    return 'snapshot';
                }
                snapshot = next;
                state.session = 'paired';
                const kept = state.drafts.size ? ' Drafts were not changed.' : '';
                setNotice('ok', 'Read ' + next.narrators.length + (next.narrators.length === 1 ? ' narrator' : ' narrators') + ' from the game at ' + clock(next.readAt) + '.' + kept);
                return 'snapshot';
            }
            if (result.error === 'not_paired') {
                disconnected('The game is not paired with this page.');
                return 'code';
            }
            if (isSessionGone(result)) {
                sessionGone(result);
                return 'open';
            }
            if (result.error === 'session_changed') {
                pairingChanged('The game loaded another save or session.');
                setNotice('error', describe(result) + ' Drafts are kept. Choose Pair again to pair with the loaded game.');
                return 'repair';
            }
            setNotice('error', 'Narrators were not refreshed. ' + describe(result) + ' The previous values are kept.');
            return 'snapshot';
        },
        async stage(id) {
            const draft = state.drafts.get(id);
            if (!draft || !canSend(id, draft).ok) return 'send';
            const settings = copyValues(draft.values);
            // Welcome, book, book summary, random, bored and quest comment settings are optional on the wire. Each group goes to the game for approval when
            // the game reported it or the draft changes it; otherwise it is left out so the game keeps what it has
            // (welcome off and 10 minutes; book reading auto and 8 lines per batch; Book Menu summaries off; random off, 15% and 2 turns; bored off and 25%;
            // quest comments off, 10% and 3 minutes).
            const current = narrator(id);
            for (const [keys, wasReported] of [[WELCOME_KEYS, current?.welcomeReported], [BOOK_KEYS, current?.bookReported], [SUMMARY_KEYS, current?.summaryReported],
                [RANDOM_KEYS, current?.randomReported], [BORED_KEYS, current?.boredReported], [QUEST_KEYS, current?.questReported]]) {
                const changed = keys.some((key) => draft.values[key] !== draft.base[key]);
                if (!wasReported && !changed) for (const key of keys) delete settings[key];
            }
            // Each private prompt text is its own group: sent only to a game that stores them, and then only when the game
            // reported it or the draft changed it, never as null. An empty text clears it; a left-out one is kept as it is.
            const promptDraft = PROMPT_KEYS.filter((key) => draft.values[key] !== undefined);
            if (!promptCapable() && promptDraft.length) {
                draft.note = 'Not sent. The game does not support private prompt settings, so this draft cannot change '
                    + promptDraft.map((key) => LABELS[key]).join(', ') + '. Discard the draft and edit again.';
                setNotice('error', draft.note);
                return 'send';
            }
            // Read other narrators' history goes only to a game whose latest snapshot supports it, and then only when the game
            // reported it or the draft changes it; otherwise it is left out so the game keeps what it has (off).
            const historyChanged = draft.values.read_all_history !== draft.base.read_all_history;
            if (!historyCapable() && historyChanged) {
                draft.note = 'Not sent. The game does not support ' + LABELS.read_all_history + ', so this draft cannot change it. Discard the draft and edit again.';
                setNotice('error', draft.note);
                return 'send';
            }
            if (!historyCapable() || (!current?.historyReported && !historyChanged)) delete settings.read_all_history;
            for (const key of PROMPT_KEYS) {
                const wasReported = current?.[key] !== undefined;
                if (draft.values[key] === undefined || (!wasReported && draft.values[key] === draft.base[key])) delete settings[key];
            }
            const body = {guard: draft.baseGuard, narrator_id: id, settings};
            if (bytes(JSON.stringify({action: 'stage', ...body})) > MAX_STAGE_BYTES) {
                draft.note = 'This draft is too large to send in one edit. Shorten a long field and try again.';
                setNotice('error', draft.note);
                return 'send';
            }
            state.requestGen += 1;
            const requestGen = state.requestGen;
            const pairGen = state.pairGen;
            draft.status = 'sending';
            draft.requestGen = requestGen;
            draft.note = null;
            const result = await call('stage', body);
            if (state.drafts.get(id) !== draft || draft.requestGen !== requestGen || draft.status !== 'sending') return 'send';
            const answer = result.body;
            if (result.status === 200) {
                const valid = exact(answer, ['expires_ms', 'ok', 'operation', 'state']) && answer.ok === true && isName(answer.operation)
                    && answer.state === 'awaiting_consent' && Number.isInteger(answer.expires_ms) && answer.expires_ms >= 1 && answer.expires_ms <= 120000
                    && !seenOperations.has(answer.operation) && state.pairGen === pairGen;
                if (!valid) {
                    draft.status = 'uncertain';
                    draft.note = 'The bridge’s answer could not be checked, so it is not known whether the game received this edit. Check CHIM Chat in Skyrim. This draft is kept until you discard it or reload, and it is not sent again.';
                    setNotice('error', 'Edit outcome unknown. ' + draft.note);
                    return 'discard';
                }
                seenOperations.add(answer.operation);
                draft.status = 'awaiting';
                draft.operation = answer.operation;
                draft.opPairGen = pairGen;
                draft.expiresAt = new Date(Date.now() + answer.expires_ms);
                setNotice('ok', 'Sent for review. In Skyrim, open CHIM Chat and approve or decline the staged edit, then choose Check review status.');
                return 'status';
            }
            // Refused before anything reached the game, or refused by the game itself: nothing was staged.
            const refusedByGame = result.status === 409 && exact(answer, ['error', 'ok']) && answer.ok === false && GAME_REFUSALS.includes(answer.error);
            const refusedBeforeSend = result.status === 400 || result.status === 401 || result.status === 411 || result.status === 413
                || (result.status === 403 && ['stale_snapshot', 'unknown_session', 'same_origin_only', 'local_only'].includes(result.error))
                || (result.status === 503 && ['busy', 'relay_not_local'].includes(result.error));
            if (refusedByGame || refusedBeforeSend) {
                draft.status = 'draft';
                const stale = result.error === 'stale_snapshot';
                draft.note = 'Not sent. ' + describe(result) + (stale ? ' Refresh from game, compare the new values, then choose Use latest values as base before sending.' : ' The draft is unchanged; you can send it again when ready.');
                setNotice('error', draft.note);
                if (isSessionGone(result)) sessionGone(result);
                else if (result.error === 'session_changed') pairingChanged('The game loaded another save or session.');
                return stale ? 'snapshot' : 'send';
            }
            // Anything else may have reached the game: never assume either way, never send again.
            draft.status = 'uncertain';
            draft.note = 'It is not known whether the game received this edit (' + describe(result) + ') Check CHIM Chat in Skyrim. This draft is kept until you discard it or reload, and it is not sent again.';
            setNotice('error', 'Edit outcome unknown. ' + draft.note);
            if (result.error === 'not_paired') disconnected('The game is not paired with this page.');
            return 'discard';
        },
        async status(id) {
            const draft = state.drafts.get(id);
            if (!draft || draft.status !== 'awaiting') return 'status';
            const operation = draft.operation;
            const requestGen = draft.requestGen;
            const pairGen = state.pairGen;
            const result = await call('status', {operation});
            // Only an answer for this exact draft, request and pairing counts.
            if (state.drafts.get(id) !== draft || draft.status !== 'awaiting' || draft.operation !== operation || draft.requestGen !== requestGen
                || state.pairGen !== pairGen || draft.opPairGen !== pairGen) {
                setNotice('info', 'That answer was for an earlier request and was ignored.');
                return 'status';
            }
            const answer = result.body;
            if (result.status === 200 && answer && answer.ok === true && answer.operation === operation) {
                const withReceipt = exact(answer, ['ok', 'operation', 'receipt', 'state']);
                if (withReceipt && answer.state === 'applied' && isName(answer.receipt) && answer.receipt !== operation && !usedReceipts.has(answer.receipt)) {
                    usedReceipts.add(answer.receipt);
                    draft.status = 'applied';
                    draft.note = null;
                    setNotice('ok', 'Applied in game. The game confirmed this edit. Choose Refresh from game to read the current values.');
                    return 'dismiss';
                }
                if (!withReceipt && exact(answer, ['ok', 'operation', 'state'])) {
                    switch (answer.state) {
                        case 'awaiting_consent':
                        case 'applying':
                            draft.note = answer.state === 'applying' ? 'Approved in game and being applied. Check again in a moment.' : 'Still waiting for approval in CHIM Chat.';
                            setNotice('info', draft.note);
                            return 'status';
                        case 'declined':
                        case 'expired':
                        case 'failed': {
                            const why = {declined: 'The edit was declined in game.', expired: 'The edit expired before it was approved in game.', failed: 'The game could not apply the edit.'}[answer.state];
                            draft.status = 'draft';
                            draft.operation = null;
                            draft.note = why + ' Nothing changed in the game. The draft is kept; you can send it again when ready.';
                            setNotice('error', draft.note);
                            return 'send';
                        }
                        case 'receipt_unavailable':
                            draft.status = 'uncertain';
                            draft.note = 'The game reported this edit as applied, but its one-time receipt never reached this page, so it cannot be confirmed here. Check CHIM Chat in Skyrim. This draft is kept until you discard it or reload.';
                            setNotice('error', 'Edit outcome unknown. ' + draft.note);
                            return 'discard';
                        case 'unknown':
                            draft.status = 'uncertain';
                            draft.note = 'The game no longer knows this staged edit, so its outcome is unknown. Check CHIM Chat in Skyrim. This draft is kept until you discard it or reload.';
                            setNotice('error', 'Edit outcome unknown. ' + draft.note);
                            return 'discard';
                    }
                }
                draft.status = 'uncertain';
                draft.note = 'The status answer could not be checked, so this edit is not confirmed. Check CHIM Chat in Skyrim. This draft is kept until you discard it or reload.';
                setNotice('error', 'Edit outcome unknown. ' + draft.note);
                return 'discard';
            }
            if (result.error === 'unknown_operation' || result.error === 'session_changed') {
                draft.status = 'uncertain';
                draft.note = describe(result) + ' Its outcome cannot be checked from here. Check CHIM Chat in Skyrim. This draft is kept until you discard it or reload.';
                setNotice('error', 'Edit outcome unknown. ' + draft.note);
                if (result.error === 'session_changed') pairingChanged('The game loaded another save or session.');
                return 'discard';
            }
            if (result.error === 'not_paired') {
                disconnected('The game is no longer paired.');
                return 'discard';
            }
            if (isSessionGone(result)) {
                sessionGone(result);
                return 'discard';
            }
            // No answer, or a refusal that says nothing about the edit: it is still waiting as far as this page knows.
            draft.note = 'Status not read. ' + describe(result) + ' The edit may still be waiting in game; check again when ready.';
            setNotice('error', draft.note);
            return 'status';
        },
        async close() {
            const result = await call('close');
            if (result.status === 200 && exact(result.body, ['ok']) && result.body.ok === true) {
                state.session = 'none';
                pairingChanged('The pairing was ended.');
                setNotice('ok', 'Pairing ended. Drafts are kept on this page.');
                return 'open';
            }
            if (isSessionGone(result)) {
                sessionGone(result);
                return 'open';
            }
            setNotice('error', 'The pairing was not ended. ' + describe(result));
            return 'close';
        },
    };

    // Runs one bridge action at a time. Buttons stay focusable while it runs, so focus is not lost.
    const run = async (name, arg) => {
        if (state.busy) return;
        state.busy = true;
        state.confirm = null;
        for (const button of root.querySelectorAll('[data-bridge-action]')) button.setAttribute('aria-disabled', 'true');
        bridgeCard.setAttribute('aria-busy', 'true');
        const pressed = document.activeElement;
        if (pressed?.dataset?.bridgeAction) pressed.textContent = 'Working…';
        let focusKey = null;
        try {
            focusKey = await actions[name](arg);
        } finally {
            state.busy = false;
            bridgeCard.removeAttribute('aria-busy');
            render();
            renderBridge(focusKey);
        }
    };

    const canSend = (id, draft) => {
        const item = narrator(id);
        if (draft.status !== 'draft') return {ok: false, why: null};
        if (state.session !== 'paired') return {ok: false, why: 'Pair with the game and check the connection before sending.'};
        if (!snapshot || snapshot.pairGen !== state.pairGen) return {ok: false, why: 'Choose Refresh from game to read values from the current pairing before sending.'};
        if (!item) return {ok: false, why: 'This narrator is not in the latest snapshot, so the draft cannot be sent.'};
        if (draft.baseGuard !== snapshot.guard) return {ok: false, why: 'This draft was made from earlier values. Compare it with the latest values, then choose Use latest values as base.'};
        if (!differs(draft.values, draft.base)) return {ok: false, why: 'The draft has no differences from the values it is based on.'};
        return {ok: true, why: null};
    };

    /* Bridge card */

    const actionButton = (key, text, name, arg, extra = {}) => el('button', {
        type: 'button', 'data-bridge-action': name, 'data-focus': key, ...extra,
        onClick: () => run(name, arg),
    }, text);
    const plainButton = (key, text, onClick, extra = {}) => el('button', {type: 'button', 'data-focus': key, ...extra, onClick: () => {
        if (!state.busy) onClick();
    }}, text);

    const SESSION_TAGS = {
        unknown: ['is-muted', 'Not checked'],
        none: ['is-muted', 'Not paired'],
        open: ['is-draft', 'Waiting for pairing'],
        paired: ['is-active', 'Paired'],
    };

    const renderConfirm = () => {
        const kind = state.confirm?.kind;
        if (kind !== 'repair' && kind !== 'close') return null;
        const waiting = pendingCount();
        const pendingText = waiting
            ? ' ' + waiting + (waiting === 1 ? ' edit is' : ' edits are') + ' waiting for approval in game; this page will no longer be able to check ' + (waiting === 1 ? 'it' : 'them') + ' and will mark ' + (waiting === 1 ? 'it' : 'them') + ' Outcome unknown.'
            : '';
        const text = (kind === 'repair' ? 'Pairing again ends the current pairing and starts a new one.' : 'Ending the pairing disconnects this page from the game.')
            + ' Drafts stay on this page.' + pendingText;
        return el('div', {class: 'narration-confirm', role: 'group', 'aria-labelledby': 'narration-confirm-text'},
            el('p', {id: 'narration-confirm-text', text}),
            el('div', {class: 'narration-actions'},
                actionButton('confirm', kind === 'repair' ? 'End pairing and start again' : 'End pairing', kind === 'repair' ? 'open' : 'close', undefined, {class: 'danger'}),
                plainButton('keep', kind === 'repair' ? 'Keep current pairing' : 'Stay paired', () => {
                    state.confirm = null;
                    renderBridge(kind === 'repair' ? 'repair' : 'close');
                })));
    };

    const renderCode = () => {
        if (!state.code) return null;
        const code = state.code;
        return el('div', {class: 'narration-code-box'},
            el('span', {class: 'narration-label', id: 'narration-code-label', text: 'Pairing code'}),
            el('code', {class: 'narration-code', id: 'narration-code', 'aria-labelledby': 'narration-code-label'}, code),
            el('ol', {class: 'narration-steps'},
                el('li', {text: 'In Skyrim, open CHIM Chat and open the Private narrator panel.'}),
                el('li', {text: 'Under Local web editor, paste this code into Pairing code and press Pair.'}),
                el('li', {text: 'Come back here and choose Check connection.'})),
            el('p', {class: 'hint', text: 'The code works once and expires at about ' + clock(state.codeExpires) + '. It is never saved by this page.'}),
            el('div', {class: 'narration-actions'},
                plainButton('copy', 'Copy code', async () => {
                    try {
                        await navigator.clipboard.writeText(code);
                        announce('Code copied. Paste it in CHIM Chat.');
                    } catch {
                        announce('Copy did not work. Select the code and copy it.');
                    }
                })));
    };

    const renderBridge = (focusKey) => {
        // Keep keyboard focus on the same control, or the given one, across a redraw.
        const before = document.activeElement;
        const hadFocus = bridgeCard.contains(before);
        const key = focusKey || (hadFocus ? before?.dataset?.focus : null);
        const [variant, label] = SESSION_TAGS[state.session];
        const notice = state.notice
            ? el('p', {class: 'narration-notice is-' + state.notice.kind, text: state.notice.text})
            : null;
        const buttons = [];
        let intro = '';
        if (state.session === 'unknown' || state.session === 'none') {
            intro = state.session === 'unknown'
                ? 'This page has not talked to the bridge yet. If this browser was already paired earlier in this browser session, choose Check connection. Otherwise choose Open editor pairing; that ends any earlier pairing of this browser.'
                : 'This page is not paired with the game. Choose Open editor pairing to start.';
            intro += ' Next choose Get pairing code. In Skyrim, open CHIM Chat and open the Private narrator panel; under Local web editor, paste the code into Pairing code and press Pair. Then choose Check connection here.';
            buttons.push(actionButton('open', 'Open editor pairing', 'open', undefined, {class: 'btn-primary'}));
            if (state.session === 'unknown') buttons.push(actionButton('probe', 'Check connection', 'probe'));
        } else if (state.session === 'open') {
            intro = state.code
                ? 'Pair the game with this page using the code below.'
                : 'Pairing is open. Get a short-lived code, then paste it in CHIM Chat in Skyrim.';
            buttons.push(actionButton('code', state.code ? 'Get a new code' : 'Get pairing code', 'code', undefined, state.code ? {} : {class: 'btn-primary'}));
            buttons.push(actionButton('probe', 'Check connection', 'probe', undefined, state.code ? {class: 'btn-primary'} : {}));
            buttons.push(plainButton('close', 'End pairing…', () => { state.confirm = {kind: 'close'}; renderBridge('confirm'); }));
        } else {
            intro = 'Paired with the game for this browser session. Reading narrators never changes the game. An edit changes it only after you approve it in CHIM Chat.';
            buttons.push(actionButton('snapshot', 'Refresh from game', 'snapshot', undefined, {class: 'btn-primary'}));
            buttons.push(actionButton('probe', 'Check connection', 'probe'));
            buttons.push(plainButton('repair', 'Pair again…', () => { state.confirm = {kind: 'repair'}; renderBridge('confirm'); }));
            buttons.push(plainButton('close', 'End pairing…', () => { state.confirm = {kind: 'close'}; renderBridge('confirm'); }));
        }
        let read = null;
        if (snapshot) {
            const current = snapshot.pairGen === state.pairGen && state.session === 'paired';
            read = el('p', {class: 'hint'}, 'Narrators last read at ' + clock(snapshot.readAt) + '. ',
                current ? 'Refresh from game to see later changes.' : 'They were read under an earlier pairing and may be out of date.');
        }
        // Native replaceChildren would print null as text, so drop absent parts.
        bridgeCard.replaceChildren(...[
            el('div', {class: 'narration-card-head'},
                el('h2', {id: 'narration-bridge-title', class: 'connector-title', tabindex: '-1', text: 'Live game bridge'}),
                tag(variant + ' narration-push', label, state.session === 'paired')),
            el('p', {class: 'hint', text: intro}),
            notice,
            renderCode(),
            el('div', {class: 'narration-actions'}, ...buttons),
            renderConfirm(),
            read].filter(Boolean));
        if (key) {
            const selector = '[data-focus="' + key + '"]:not([disabled])';
            const target = bridgeCard.querySelector(selector) || view.querySelector(selector);
            if (target) target.focus();
            else if (hadFocus || focusKey) bridgeCard.querySelector('#narration-bridge-title').focus();
        } else if (hadFocus) {
            bridgeCard.querySelector('#narration-bridge-title').focus();
        }
    };

    /* Narrator list and detail */

    const DRAFT_TAGS = {
        draft: ['is-draft', 'Draft, not applied'],
        sending: ['is-draft', 'Sending for review'],
        awaiting: ['is-pending', 'Awaiting approval in game'],
        uncertain: ['is-warn', 'Outcome unknown'],
        applied: ['is-active', 'Applied in game'],
    };

    // Rows: the latest snapshot, then drafts for narrators it no longer lists, so no draft is hidden.
    const listItems = () => {
        const items = (snapshot?.narrators || []).map((item) => ({item, orphan: false}));
        for (const [id, draft] of state.drafts) {
            if (!narrator(id)) items.push({item: {id, ...draft.base}, orphan: true});
        }
        return items;
    };

    const renderList = (items) => {
        const list = el('ul', {class: 'conn-list narration-list'});
        for (const {item, orphan} of items) {
            const viewing = item.id === state.viewingId;
            const draft = state.drafts.get(item.id);
            const row = el('button', {
                type: 'button', class: 'conn-li narration-row' + (viewing ? ' active' : ''), 'data-id': item.id,
                'aria-current': viewing ? 'true' : null,
                onClick: () => {
                    state.viewingId = item.id;
                    render();
                    focusById('.narration-row', item.id);
                },
            },
            el('span', {class: 'narration-row-name', text: item.name || '(unnamed)'}),
            el('span', {class: 'narration-row-sub', text: item.voice ? 'Voice ' + item.voice : 'No voice ID'}),
            el('span', {class: 'narration-row-tags'},
                !orphan && item.id === snapshot.activeId ? tag('is-active', 'Active in game', true) : null,
                orphan ? tag('is-warn', 'Not in latest snapshot') : null,
                viewing ? tag('is-muted', 'Viewing') : null,
                draft ? tag(...DRAFT_TAGS[draft.status]) : null));
            list.append(el('li', {}, row));
        }
        const activeKnown = narrator(snapshot.activeId) !== null;
        const count = snapshot.narrators.length + (bridgeMode ? ' in the latest snapshot' : ' in this session');
        return el('section', {class: 'llm-left narration-list-card', 'aria-labelledby': 'narration-list-title'},
            el('div', {class: 'narration-card-head'},
                el('h2', {id: 'narration-list-title', class: 'connector-title', text: 'Narrators'}),
                tag('is-muted narration-push', count)),
            list,
            el('p', {class: 'hint', text: activeKnown
                ? 'Choosing a row only shows its definition here. The active narrator is chosen in CHIM Chat.'
                : 'No narrator in this list is active in game. The active narrator is chosen in CHIM Chat.'}));
    };

    // The applied definition in the donor's Core Settings, Profile & Voice and Character Description groups.
    const definitionList = (item, route) => el('div', {class: 'narration-def'},
        el('h3', {class: 'narration-group-title', text: 'Core settings'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'Narrator name'}), el('dd', {text: item.name}),
            el('dt', {text: 'Stable ID'}), el('dd', {}, el('code', {class: 'narration-id', text: item.id}), el('small', {text: 'Stays the same when the narrator is renamed.'}))),
        el('h3', {class: 'narration-group-title', text: 'Profile & voice'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'Profile'}), el('dd', {}, route.missing ? tag('is-warn', route.label) : route.label, route.note ? el('small', {text: route.note}) : null),
            el('dt', {text: 'Voice ID'}), el('dd', {}, item.voice ? el('code', {text: item.voice}) : '(empty)'),
            el('dt', {text: 'Effective LLM'}), el('dd', {}, effectiveText(route, 'llm'), route.effective ? el('small', {text: 'From the current server profile.'}) : null),
            el('dt', {text: 'Effective TTS'}), el('dd', {}, effectiveText(route, 'tts'), route.effective ? el('small', {text: 'This speech connector resolves the voice ID.'}) : null)),
        el('h3', {class: 'narration-group-title', text: 'Character description'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'Background'}), el('dd', {text: shown('background', item.background)}),
            el('dt', {text: 'Personality'}), el('dd', {text: shown('personality', item.personality)}),
            el('dt', {text: 'Speech Style'}), el('dd', {text: shown('style', item.style)})),
        // Only a game that supports it has the history switch to show; the history itself is never shown here.
        // A live game without that support says so here instead, so the missing setting is explained, not hidden.
        ...(historyCapable() ? [el('h3', {class: 'narration-group-title', text: 'History'}),
            el('dl', {class: 'narration-dl'},
                el('dt', {text: LABELS.read_all_history}), el('dd', {text: shown('read_all_history', item.read_all_history)}))]
            : bridgeMode ? [el('h3', {class: 'narration-group-title', text: 'History'}),
                el('p', {class: 'hint', text: 'The loaded game does not report support for ' + LABELS.read_all_history + ', so this page cannot show or change it. Drafting an edit leaves it as the game has it.'})] : []),
        el('h3', {class: 'narration-group-title', text: 'Welcome'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'Welcome narration'}), el('dd', {text: shown('welcome_enabled', item.welcome_enabled)}),
            el('dt', {text: 'Welcome cooldown'}), el('dd', {text: shown('welcome_cooldown', item.welcome_cooldown)})),
        el('h3', {class: 'narration-group-title', text: 'Book reading'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'After each comment'}), el('dd', {text: shown('book_mode', item.book_mode)}),
            el('dt', {text: 'Lines per batch'}), el('dd', {text: shown('book_lines_per_batch', item.book_lines_per_batch)}),
            el('dt', {text: 'Book Menu summaries'}), el('dd', {text: shown('books_only_narrator', item.books_only_narrator)})),
        el('h3', {class: 'narration-group-title', text: 'Unprompted comments'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'Random comments'}), el('dd', {text: shown('random_enabled', item.random_enabled)}),
            el('dt', {text: 'Random chance'}), el('dd', {text: shown('random_chance', item.random_chance)}),
            el('dt', {text: 'Random cooldown'}), el('dd', {text: shown('random_cooldown', item.random_cooldown)}),
            el('dt', {text: 'Bored comments'}), el('dd', {text: shown('bored_enabled', item.bored_enabled)}),
            el('dt', {text: 'Bored chance'}), el('dd', {text: shown('bored_chance', item.bored_chance)})),
        el('h3', {class: 'narration-group-title', text: 'Quest comments'}),
        el('dl', {class: 'narration-dl'},
            el('dt', {text: 'Quest comments'}), el('dd', {text: shown('quest_comment_enabled', item.quest_comment_enabled)}),
            el('dt', {text: 'Fallback chance'}), el('dd', {text: shown('quest_comment_chance', item.quest_comment_chance)}),
            el('dt', {text: 'Shared quest comment cooldown', title: 'One cooldown for NPC and narrator quest comments, read from the selected narrator.'}), el('dd', {text: shown('quest_comment_cooldown', item.quest_comment_cooldown)})),
        // Only a game that stores the private prompt texts has them to show; an older one keeps the earlier view.
        ...(promptCapable() ? [el('h3', {class: 'narration-group-title', text: 'Private narrator prompt'}),
            el('p', {class: 'hint', text: 'Used only on this narrator’s own turns.'}),
            el('dl', {class: 'narration-dl narration-private-dl'},
                ...PROMPT_KEYS.flatMap((key) => [el('dt', {text: LABELS[key]}),
                    el('dd', {class: item[key] ? 'narration-private-text' : 'is-muted', text: shown(key, item[key])})]))] : []));

    const discardDraft = (id) => {
        const applied = state.drafts.get(id)?.status === 'applied';
        state.drafts.delete(id);
        state.confirm = null;
        render();
        announce(applied ? 'Applied edit dismissed from this page.' : 'Draft discarded. This page did not change the game.');
        (view.querySelector('#narration-edit:not([disabled])') || view.querySelector('#narration-detail-title'))?.focus();
    };

    // Bridge-only status, base check and actions for one draft.
    const renderBridgeDraft = (item, draft, orphan) => {
        const parts = [];
        const current = narrator(item.id);
        if (draft.status === 'draft' && snapshot && (orphan || draft.baseGuard !== snapshot.guard)) {
            if (!current) {
                parts.push(el('p', {class: 'narration-notice is-error', text: 'This narrator is not in the latest snapshot, so this draft cannot be sent. It is kept until you discard it or reload.'}));
            } else {
                const changed = DIFF_KEYS.filter((key) => current[key] !== draft.base[key]).map((key) => LABELS[key]);
                parts.push(el('p', {class: 'narration-notice is-info', text: changed.length
                    ? 'The latest values differ from the ones this draft was made from (' + changed.join(', ') + '). The draft is not rebased on its own.'
                    : 'This draft was made from an earlier read. The latest values match it, but it is not rebased on its own.'}));
                parts.push(el('div', {class: 'narration-actions'}, plainButton('rebase', 'Use latest values as base', () => {
                    draft.base = copyValues(current);
                    draft.baseGuard = snapshot.guard;
                    draft.basePairGen = snapshot.pairGen;
                    draft.note = null;
                    render();
                    announce('Draft now compared with the latest values. Its contents did not change.');
                    view.querySelector('[data-focus="send"]')?.focus();
                })));
            }
        }
        const statusText = {
            sending: 'Sending for review…',
            awaiting: 'Waiting for approval in game. In Skyrim, open CHIM Chat, then under Private narrator, Local web editor, review the staged edit and choose Approve edit or Decline edit. It expires at about ' + (draft.expiresAt ? clock(draft.expiresAt) : '?') + '. Then choose Check review status here.',
            applied: 'Applied in game: the game confirmed this edit with its one-time receipt. The values above were read before the edit; choose Refresh from game to read them again.',
        }[draft.status];
        if (statusText) parts.push(el('p', {class: 'narration-notice is-' + (draft.status === 'applied' ? 'ok' : 'info'), text: statusText}));
        if (draft.note) parts.push(el('p', {class: 'narration-notice is-' + (draft.status === 'uncertain' || draft.status === 'draft' ? 'error' : 'info'), text: draft.note}));

        const buttons = [];
        if (draft.status === 'draft') {
            const send = canSend(item.id, draft);
            buttons.push(actionButton('send', 'Send for review in game', 'stage', item.id, {class: 'btn-primary', disabled: !send.ok, 'aria-describedby': send.why ? 'narration-send-why' : null}));
            if (send.why) parts.push(el('p', {class: 'hint', id: 'narration-send-why', text: send.why}));
        }
        if (draft.status === 'awaiting') buttons.push(actionButton('status', 'Check review status', 'status', item.id, {class: 'btn-primary'}));
        const confirming = state.confirm?.kind === 'discard' && state.confirm.id === item.id;
        if (draft.status === 'applied') {
            buttons.push(plainButton('dismiss', 'Dismiss', () => discardDraft(item.id)));
        } else if (draft.status !== 'sending' && !confirming) {
            const risky = draft.status === 'awaiting' || draft.status === 'uncertain';
            buttons.push(plainButton('discard', 'Discard draft' + (risky ? '…' : ''), () => {
                if (!risky) return discardDraft(item.id);
                state.confirm = {kind: 'discard', id: item.id};
                render();
                view.querySelector('[data-focus="discard-confirm"]')?.focus();
            }));
        }
        parts.push(el('div', {class: 'narration-actions'}, ...buttons));
        if (confirming) {
            parts.push(el('div', {class: 'narration-confirm', role: 'group', 'aria-labelledby': 'narration-discard-text'},
                el('p', {id: 'narration-discard-text', text: draft.status === 'awaiting'
                    ? 'The edit stays staged in game until it is approved, declined or expires; discarding only stops this page from tracking it.'
                    : 'This page cannot tell whether the game applied this edit. Discarding removes the only copy of the draft on this page.'}),
                el('div', {class: 'narration-actions'},
                    plainButton('discard-confirm', 'Discard draft', () => discardDraft(item.id), {class: 'danger'}),
                    plainButton('discard-keep', 'Keep draft', () => {
                        state.confirm = null;
                        render();
                        view.querySelector('[data-focus="discard"]')?.focus();
                    }))));
        }
        return parts;
    };

    const renderDraft = (item, draft, orphan) => {
        const changes = el('ul', {class: 'narration-change'});
        const was = bridgeMode ? 'When drafted' : 'Applied in game';
        for (const key of DIFF_KEYS) {
            if (draft.values[key] === draft.base[key]) continue;
            changes.append(el('li', {},
                el('strong', {text: LABELS[key]}),
                el('span', {class: 'was'}, el('b', {text: was}), shown(key, draft.base[key])),
                el('span', {}, el('b', {text: 'Draft'}), PROMPT_KEYS.includes(key) && draft.values[key] === ''
                    ? 'Cleared: sends an empty text, so the default is used' : shown(key, draft.values[key]))));
        }
        if (!changes.children.length) changes.append(el('li', {class: 'is-empty', text: 'No differences from the values this draft is based on.'}));
        let routeNote = null;
        if (draft.values.profile_id !== draft.base.profile_id && meta.profiles !== null) {
            const route = routing(draft.values.profile_id);
            routeNote = el('p', {class: 'hint', text: 'With this draft the narrator would use ' + effectiveText(route, 'llm') + ' and ' + effectiveText(route, 'tts') + '.'});
        }
        const [variant, label] = bridgeMode ? DRAFT_TAGS[draft.status] : ['is-draft', 'Not applied'];
        const intro = bridgeMode
            ? 'Kept on this page only and lost on reload. Nothing is sent until you choose Send for review, and the game changes only after you approve the edit in CHIM Chat.'
            : 'Kept on this page only and lost on reload. Nothing here is sent to the game. To change the game, edit the narrator in CHIM Chat.';
        return el('section', {class: 'connector-card narration-draft' + (draft.status === 'uncertain' ? ' is-uncertain' : ''), 'aria-labelledby': 'narration-draft-title'},
            el('div', {class: 'narration-card-head'},
                el('h2', {id: 'narration-draft-title', class: 'connector-title', text: 'Draft changes'}),
                tag(variant, bridgeMode ? label : 'Not applied')),
            el('p', {class: 'hint', text: intro}),
            changes,
            routeNote,
            ...(bridgeMode ? renderBridgeDraft(item, draft, orphan) : [el('div', {class: 'narration-actions'},
                el('button', {type: 'button', onClick: () => {
                    state.drafts.delete(item.id);
                    render();
                    announce('Draft discarded. The applied definition is unchanged.');
                    view.querySelector('#narration-edit')?.focus();
                }}, 'Discard draft'))]));
    };

    const renderDetail = (item, orphan) => {
        const draft = state.drafts.get(item.id) || null;
        const route = routing(item.profile_id);
        const editable = !orphan && (!draft || draft.status === 'draft');
        const stale = bridgeMode && (snapshot.pairGen !== state.pairGen || state.session !== 'paired');
        const head = el('div', {class: 'narration-card-head'},
            el('h2', {id: 'narration-detail-title', class: 'connector-title', tabindex: '-1', text: item.name || '(unnamed)'}),
            orphan ? tag('is-warn', 'Not in latest snapshot') : (item.id === snapshot.activeId ? tag('is-active', 'Active in game', true) : tag('is-muted', 'Not active')),
            stale && !orphan ? tag('is-warn', 'May be out of date') : null,
            orphan ? null : el('button', {
                type: 'button', id: 'narration-edit', class: 'narration-push', 'aria-haspopup': 'dialog', disabled: !editable,
                'aria-describedby': editable ? null : 'narration-edit-why', onClick: () => openEditor(item.id),
            }, draft ? 'Edit draft' : 'Draft an edit'));
        const lead = bridgeMode
            ? (orphan ? 'The latest snapshot no longer lists this narrator. Only the draft is shown.' : 'Definition in the game when narrators were last read.')
            : 'Definition applied in the current game session.';
        return el('div', {class: 'llm-right'},
            el('section', {class: 'connector-card', 'aria-labelledby': 'narration-detail-title'},
                head,
                el('p', {class: 'hint', text: lead}),
                !orphan && !editable ? el('p', {class: 'hint', id: 'narration-edit-why', text: 'This draft cannot be edited while it is being sent, waiting for approval, of unknown outcome or applied.'}) : null,
                orphan ? null : definitionList(item, route)),
            draft ? renderDraft(item, draft, orphan) : null,
            el('section', {class: 'connector-card', 'aria-labelledby': 'narration-scope-title'},
                el('h3', {id: 'narration-scope-title', text: 'What a save restores'}),
                el('p', {class: 'hint', text: 'Loading a save restores its narrator definitions, which narrator is active, and each narrator’s private history, together. Private history is not shown on this page.'}),
                el('p', {class: 'hint', text: 'Server profiles and connector settings are not stored in the save. They stay live, so the effective LLM and TTS shown here follow the current server configuration.'})));
    };

    const render = () => {
        if (bridgeMode && !snapshot) {
            view.replaceChildren(el('section', {class: 'connector-card narration-state', 'aria-labelledby': 'narration-empty-title'},
                el('h2', {id: 'narration-empty-title', class: 'connector-title', text: 'No narrators read yet'}),
                el('p', {class: 'hint', text: 'Pair with the game, then choose Refresh from game. Reading narrators never changes the game or the narrator selected in it.'})));
            return;
        }
        const items = listItems();
        if (items.length === 0) {
            view.replaceChildren(el('section', {class: 'connector-card narration-state', 'aria-labelledby': 'narration-empty-title'},
                el('h2', {id: 'narration-empty-title', class: 'connector-title', text: 'No narrators in this save yet'}),
                el('p', {class: 'hint', text: 'The loaded game lists no narrators. Narrators are created in CHIM Chat inside the game; choose Refresh from game afterwards. ' + LABELS.read_all_history + ' is set per narrator, so it appears once a narrator exists.'})));
            return;
        }
        const found = items.find((entry) => entry.item.id === state.viewingId);
        const fallback = narrator(snapshot.activeId) ? snapshot.activeId : items[0].item.id;
        if (!found) state.viewingId = fallback;
        const current = items.find((entry) => entry.item.id === state.viewingId);
        view.replaceChildren(el('div', {class: 'llm-layout narration-layout'}, renderList(items), renderDetail(current.item, current.orphan)));
    };

    /* Editor */

    const numberInput = bridgeMode && meta.profiles === null ? field('profile-number') : null;
    const welcomeBox = field('welcome-enabled');
    const cooldownInput = field('welcome-cooldown');
    const bookModeSelect = field('book-mode');
    const batchInput = field('book-lines');
    const summaryBox = field('books-only');
    const randomBox = field('random-enabled');
    const boredBox = field('bored-enabled');
    const questBox = field('quest-enabled');
    const historyBox = field('read-all-history');
    const historyGroup = dialog.querySelector('.narration-history');
    // Typed chances and cooldowns: digits only, at most three, then checked against each field's range.
    const TRIGGER_INPUTS = [
        {key: 'random_chance', input: field('random-chance'), valid: isChance, message: 'Random chance must be a whole percent from ' + CHANCE_MIN + ' to ' + CHANCE_MAX + '.'},
        {key: 'random_cooldown', input: field('random-cooldown'), valid: isTurns, message: 'Random cooldown must be a whole number of turns from ' + TURNS_MIN + ' to ' + TURNS_MAX + '.'},
        {key: 'bored_chance', input: field('bored-chance'), valid: isChance, message: 'Bored chance must be a whole percent from ' + CHANCE_MIN + ' to ' + CHANCE_MAX + '.'},
        {key: 'quest_comment_chance', input: field('quest-chance'), valid: isQuestChance, message: 'Quest comment chance must be a whole percent from ' + QUEST_CHANCE_MIN + ' to ' + CHANCE_MAX + '.'},
        {key: 'quest_comment_cooldown', input: field('quest-cooldown'), valid: isQuestMinutes, message: 'Quest comment cooldown must be a whole number of minutes from ' + QUEST_MINUTES_MIN + ' to ' + QUEST_MINUTES_MAX + '.'},
    ];
    // The paired editor keeps its text inputs and exact digit checks for game-supplied values.
    const defaults = {...WELCOME_DEFAULTS, ...BOOK_DEFAULTS, ...TRIGGER_DEFAULTS, ...QUEST_DEFAULTS};
    const bounds = {
        book_lines_per_batch:[1, BATCH_MAX, 'lines'],
        welcome_cooldown:[COOLDOWN_MIN, COOLDOWN_MAX, 'minutes'], random_cooldown:[TURNS_MIN, TURNS_MAX, 'turns'],
        random_chance:[CHANCE_MIN, CHANCE_MAX, 'percent'], bored_chance:[CHANCE_MIN, CHANCE_MAX, 'percent'],
        quest_comment_chance:[QUEST_CHANCE_MIN, CHANCE_MAX, 'percent'],
        quest_comment_cooldown:[QUEST_MINUTES_MIN, QUEST_MINUTES_MAX, 'minutes'],
    };
    const refreshOptions = [welcomeBox, cooldownInput, bookModeSelect, batchInput, summaryBox, randomBox, boredBox,
        questBox, historyBox, ...TRIGGER_INPUTS.map(item => item.input)].map(input => {
        const key = input.name, label = LABELS[key], value = defaults[key] ?? false;
        const [min, max, unit] = bounds[key] || [];
        if (unit) Object.assign(input, {min, max});
        const refresh = ChimSettingControls.enhance(input, {key, label, unit, numeric:Boolean(unit), choice:key === 'book_mode'});
        const property = input.type === 'checkbox' ? 'checked' : 'value';
        input.closest('.narration-field').append(ChimSettingControls.reset(input,label,value,() => String(input[property]) !== String(value)));
        return refresh;
    });
    const PROFILE_NUMBER = /^[1-9][0-9]{0,9}$/;

    const updateCount = (key) => {
        const used = bytes(field(key).value.trim());
        const out = dialog.querySelector('#narration-c-' + key);
        out.textContent = used + ' of ' + LIMITS[key] + ' bytes';
        out.classList.toggle('is-over', used > LIMITS[key]);
    };

    const promptField = (key) => field(PROMPT_FIELDS[key]);
    // The draft value of one private prompt text. Untouched keeps the exact value the editor was filled with (or its
    // absence). Emptied, it clears with "" when the game has the key, and is left out (undefined) when the game never
    // reported it, so nothing is sent to a game that may not support it.
    const promptValue = (key, ctx) => {
        const input = promptField(key);
        if (input.value === ctx.filled[key]) return ctx.source[key];
        const trimmed = phpTrim(input.value);
        return trimmed === '' && ctx.base[key] === undefined ? undefined : trimmed;
    };
    // Byte count and plain presence state of one private prompt field, against what the editor was filled from.
    const updatePrompt = (key) => {
        const input = promptField(key);
        const used = bytes(phpTrim(input.value));
        const count = dialog.querySelector('#narration-c-' + PROMPT_FIELDS[key]);
        count.textContent = used + ' of ' + PROMPT_LIMITS[key] + ' bytes';
        count.classList.toggle('is-over', used > PROMPT_LIMITS[key]);
        if (!editor) return;
        // Compared with the game's values the draft is based on, not with an earlier draft.
        const stored = editor.base[key];
        const value = promptValue(key, editor);
        let text;
        if (value === undefined) text = 'Not set. The default is used. Left out of the edit.';
        else if (value === '') text = stored === '' ? 'Cleared earlier. The default is used.' : 'Will be cleared: the edit sends an empty text, so the default is used.';
        else if (value === stored) text = 'Set. Kept as it is.';
        else text = stored === undefined || stored === '' ? 'New text in this draft.' : 'Changed in this draft.';
        const state = dialog.querySelector('#narration-s-' + PROMPT_FIELDS[key]);
        state.textContent = text;
        state.classList.toggle('is-clearing', value === '' && stored !== '');
        dialog.querySelector('[data-prompt-clear="' + key + '"]').disabled = phpTrim(input.value) === '';
    };
    // Whether the game reported any private prompt text; without one it may not support them.
    // Shows and enables the private prompt fields only when the game said it stores them, even with none set yet.
    const updatePromptSupport = (item) => {
        const capable = promptCapable();
        const group = dialog.querySelector('.narration-private');
        group.hidden = !capable;
        group.disabled = !capable;
        const note = dialog.querySelector('#narration-private-support');
        const reported = PROMPT_KEYS.filter((key) => item[key] !== undefined).length;
        note.hidden = !capable;
        note.textContent = !capable ? '' : reported
            ? 'The game supports these settings. ' + reported + ' of them ' + (reported === 1 ? 'is' : 'are') + ' set for this narrator; the others are not set.'
            : 'The game supports these settings. None is set for this narrator yet.';
    };

    // The draft's profile: null for none, a number, or undefined when the number field is not valid.
    const selectedProfileId = () => {
        if (numberInput) {
            const raw = numberInput.value.trim();
            if (raw === '') return null;
            return PROFILE_NUMBER.test(raw) && Number(raw) <= PROFILE_MAX ? Number(raw) : undefined;
        }
        const value = field('profile').value;
        return value === '' ? null : Number(value);
    };

    const updateProfileHint = () => {
        const hint = dialog.querySelector('#narration-f-profile-hint');
        if (numberInput) {
            hint.textContent = 'Profile names are not available here. Enter a profile ID from 1 to ' + PROFILE_MAX + ', or leave it empty to follow the default profile. The stored ID is kept unless you change it.';
            return;
        }
        const id = selectedProfileId();
        const route = routing(id);
        const base = editor?.base || null;
        if (route.missing && bridgeMode && base && id === base.profile_id) hint.textContent = 'This stored profile is not in the server’s list. It is kept as it is unless you choose another.';
        else if (route.missing) hint.textContent = 'This profile no longer exists. Choose another before keeping the draft.';
        else hint.textContent = 'Effective now: ' + effectiveText(route, 'llm') + ' · ' + effectiveText(route, 'tts') + '.';
    };

    // What the open editor was filled from. Kept for the whole dialog so a Refresh that finishes
    // meanwhile cannot change the draft's base or guard, or drop what was typed.
    let editor = null;

    const openEditor = (id) => {
        const item = narrator(id);
        const draft = state.drafts.get(id);
        if (!item || (draft && draft.status !== 'draft')) return;
        const source = draft ? draft.values : item;
        state.editingId = id;
        editor = {id, draft: draft || null, source: copyValues(source), base: draft ? draft.base : copyValues(item),
            baseGuard: draft ? draft.baseGuard : (snapshot.guard ?? null), basePairGen: draft ? draft.basePairGen : (snapshot.pairGen ?? null), filled: {}};
        dialog.querySelector('#narration-editor-title').textContent = 'Edit draft: ' + (item.name || '(unnamed)');
        dialog.querySelector('#narration-f-id').textContent = item.id;
        for (const key of TEXT_KEYS) {
            field(key).value = source[key];
            field(key).removeAttribute('aria-invalid');
            updateCount(key);
            // The browser may normalise line endings or newlines on assignment; remember what it shows.
            editor.filled[key] = field(key).value;
        }
        const select = field('profile');
        if (numberInput) {
            select.hidden = true;
            numberInput.hidden = false;
            dialog.querySelector('#narration-f-profile-label').htmlFor = numberInput.id;
            dialog.querySelector('#narration-f-profile-label').textContent = 'Profile ID';
            numberInput.value = source.profile_id === null ? '' : String(source.profile_id);
            numberInput.removeAttribute('aria-invalid');
        } else {
            const options = [el('option', {value: '', text: 'None (follow default profile)'})];
            for (const entry of meta.profiles) options.push(el('option', {value: String(entry.id), text: entry.name}));
            // Keep stored ids the list does not know, so opening the editor never changes them.
            const extra = new Set([item.profile_id, source.profile_id, draft?.base.profile_id].filter((value) => value !== null && value !== undefined && !profile(value)));
            for (const value of extra) options.push(el('option', {value: String(value), text: 'Saved profile (no longer exists)'}));
            select.replaceChildren(...options);
            select.value = source.profile_id === null ? '' : String(source.profile_id);
            select.removeAttribute('aria-invalid');
        }
        editor.filled.profile = (numberInput || select).value;
        welcomeBox.checked = source.welcome_enabled;
        cooldownInput.value = String(source.welcome_cooldown);
        cooldownInput.removeAttribute('aria-invalid');
        editor.filled.welcome_cooldown = cooldownInput.value;
        bookModeSelect.value = source.book_mode;
        batchInput.value = String(source.book_lines_per_batch);
        batchInput.removeAttribute('aria-invalid');
        editor.filled.book_lines_per_batch = batchInput.value;
        summaryBox.checked = source.books_only_narrator;
        randomBox.checked = source.random_enabled;
        boredBox.checked = source.bored_enabled;
        questBox.checked = source.quest_comment_enabled;
        // Shown and enabled only when the latest snapshot says the game supports it.
        const historyShown = historyCapable();
        historyGroup.hidden = !historyShown;
        historyGroup.disabled = !historyShown;
        historyBox.checked = historyShown && source.read_all_history === true;
        for (const {key, input} of TRIGGER_INPUTS) {
            input.value = String(source[key]);
            input.removeAttribute('aria-invalid');
            editor.filled[key] = input.value;
        }
        for (const key of PROMPT_KEYS) {
            const input = promptField(key);
            input.value = source[key] ?? '';
            input.removeAttribute('aria-invalid');
            editor.filled[key] = input.value;
            updatePrompt(key);
        }
        updatePromptSupport(item);
        updateProfileHint();
        const errors = dialog.querySelector('#narration-editor-errors');
        errors.hidden = true;
        errors.replaceChildren();
        for (const refresh of refreshOptions) refresh();
        dialog.showModal();
        field('name').focus({preventScroll: true});
        dialog.scrollTop = 0;
    };

    const keepDraft = (event) => {
        event.preventDefault();
        const ctx = editor;
        if (!ctx) {
            dialog.close();
            return;
        }
        const existing = state.drafts.get(ctx.id) || null;
        const errors = dialog.querySelector('#narration-editor-errors');
        if (existing !== ctx.draft || (existing && existing.status !== 'draft')) {
            errors.replaceChildren(el('strong', {text: 'The draft was not kept.'}),
                el('p', {text: 'This narrator’s draft changed while the editor was open. Copy anything you typed, then cancel and open the editor again.'}));
            errors.hidden = false;
            field('name').focus();
            return;
        }
        const base = ctx.base;
        const problems = [];
        let firstInvalid = null;
        const values = {};
        for (const key of TEXT_KEYS) {
            const input = field(key);
            // Untouched fields keep the exact original value; only edited ones are trimmed.
            values[key] = input.value === ctx.filled[key] ? ctx.source[key] : input.value.trim();
            let message = null;
            if (key === 'name' && values[key] === '') message = 'Name is required.';
            else if (bytes(values[key]) > LIMITS[key]) message = LABELS[key] + ' is over the ' + LIMITS[key] + ' byte limit.';
            else if (bridgeMode && values[key].includes('\0')) message = LABELS[key] + ' contains a character the game cannot store.';
            if (message) {
                problems.push(message);
                input.setAttribute('aria-invalid', 'true');
                firstInvalid = firstInvalid || input;
            } else {
                input.removeAttribute('aria-invalid');
            }
        }
        const profileControl = numberInput || field('profile');
        values.profile_id = profileControl.value === ctx.filled.profile ? ctx.source.profile_id : selectedProfileId();
        let profileProblem = null;
        if (values.profile_id === undefined) profileProblem = 'Profile ID must be a whole number from 1 to ' + PROFILE_MAX + ', or empty for none.';
        else if (!numberInput && values.profile_id !== null && !profile(values.profile_id) && !(bridgeMode && values.profile_id === base.profile_id)) {
            profileProblem = 'The assigned profile no longer exists. Choose an existing profile or None.';
        }
        if (profileProblem) {
            problems.push(profileProblem);
            profileControl.setAttribute('aria-invalid', 'true');
            firstInvalid = firstInvalid || profileControl;
        } else {
            profileControl.removeAttribute('aria-invalid');
        }
        values.welcome_enabled = welcomeBox.checked;
        const rawCooldown = cooldownInput.value.trim();
        values.welcome_cooldown = cooldownInput.value === ctx.filled.welcome_cooldown ? ctx.source.welcome_cooldown
            : (/^[0-9]{1,4}$/.test(rawCooldown) ? Number(rawCooldown) : NaN);
        if (!isCooldown(values.welcome_cooldown)) {
            problems.push('Welcome cooldown must be a whole number of minutes from ' + COOLDOWN_MIN + ' to ' + COOLDOWN_MAX + '.');
            cooldownInput.setAttribute('aria-invalid', 'true');
            firstInvalid = firstInvalid || cooldownInput;
        } else {
            cooldownInput.removeAttribute('aria-invalid');
        }
        values.book_mode = isBookMode(bookModeSelect.value) ? bookModeSelect.value : ctx.source.book_mode;
        const rawBatch = batchInput.value.trim();
        values.book_lines_per_batch = batchInput.value === ctx.filled.book_lines_per_batch ? ctx.source.book_lines_per_batch
            : parseBatch(rawBatch);
        if (!isBatch(values.book_lines_per_batch)) {
            problems.push('Lines per batch must be a whole number from 1 to ' + BATCH_MAX + '.');
            batchInput.setAttribute('aria-invalid', 'true');
            firstInvalid = firstInvalid || batchInput;
        } else {
            batchInput.removeAttribute('aria-invalid');
        }
        values.books_only_narrator = summaryBox.checked;
        values.random_enabled = randomBox.checked;
        values.bored_enabled = boredBox.checked;
        values.quest_comment_enabled = questBox.checked;
        // A game that does not support it gets no change: the hidden checkbox never reaches the draft.
        values.read_all_history = historyCapable() ? historyBox.checked : base.read_all_history;
        for (const {key, input, valid, message} of TRIGGER_INPUTS) {
            const raw = input.value.trim();
            values[key] = input.value === ctx.filled[key] ? ctx.source[key] : (/^[0-9]{1,3}$/.test(raw) ? Number(raw) : NaN);
            if (!valid(values[key])) {
                problems.push(message);
                input.setAttribute('aria-invalid', 'true');
                firstInvalid = firstInvalid || input;
            } else {
                input.removeAttribute('aria-invalid');
            }
        }
        for (const key of PROMPT_KEYS) {
            const input = promptField(key);
            // A game that does not store them gets none: the hidden fields never reach the draft.
            values[key] = promptCapable() ? promptValue(key, ctx) : undefined;
            let message = null;
            if (typeof values[key] === 'string' && bytes(values[key]) > PROMPT_LIMITS[key]) message = LABELS[key] + ' is over the ' + PROMPT_LIMITS[key] + ' byte limit.';
            else if (typeof values[key] === 'string' && values[key].includes('\0')) message = LABELS[key] + ' contains a character the game cannot store.';
            if (message) {
                problems.push(message);
                input.setAttribute('aria-invalid', 'true');
                firstInvalid = firstInvalid || input;
            } else {
                input.removeAttribute('aria-invalid');
            }
        }

        if (problems.length > 0) {
            errors.replaceChildren(el('strong', {text: 'The draft was not kept.'}),
                el('ul', {}, ...problems.map((message) => el('li', {text: message}))));
            errors.hidden = false;
            // Focus the first invalid control in the grouped form's reading order (Profile precedes Voice ID).
            (form.querySelector('[aria-invalid="true"]:not([hidden])') || firstInvalid).focus();
            return;
        }

        if (differs(values, base)) {
            const draft = existing || {base, baseGuard: ctx.baseGuard, basePairGen: ctx.basePairGen, status: 'draft', note: null, operation: null, requestGen: 0, opPairGen: null, expiresAt: null};
            draft.values = values;
            draft.note = null;
            state.drafts.set(ctx.id, draft);
            state.viewingId = ctx.id;
            const reread = bridgeMode && (!narrator(ctx.id) || snapshot.guard !== draft.baseGuard)
                ? ' The game values were read again while you edited; compare them before sending.' : '';
            announce((bridgeMode ? 'Draft kept on this page. Nothing was sent to the game.' : 'Draft kept on this page. Not applied to the game.') + reread);
        } else {
            state.drafts.delete(ctx.id);
            announce(bridgeMode ? 'No differences from the values this draft is based on. No draft kept.' : 'No differences from the applied definition. No draft kept.');
        }
        dialog.close();
        render();
    };

    for (const key of TEXT_KEYS) field(key).addEventListener('input', () => updateCount(key));
    field('profile').addEventListener('change', updateProfileHint);
    for (const key of PROMPT_KEYS) {
        promptField(key).addEventListener('input', () => updatePrompt(key));
        // Clear empties the field (an explicit clear when a text is stored) and keeps focus in the field.
        dialog.querySelector('[data-prompt-clear="' + key + '"]').addEventListener('click', () => {
            const input = promptField(key);
            input.value = '';
            updatePrompt(key);
            input.focus();
        });
    }
    dialog.querySelector('#narration-editor-cancel').addEventListener('click', () => dialog.close());
    // Wrap Tab at either end so keyboard focus stays in the modal.
    dialog.addEventListener('keydown', (event) => {
        if (event.key !== 'Tab') return;
        const first = field('name');
        const last = form.querySelector('button[type="submit"]');
        if (event.shiftKey && document.activeElement === first) {
            event.preventDefault();
            last.focus();
        } else if (!event.shiftKey && document.activeElement === last) {
            event.preventDefault();
            first.focus();
        }
    });
    // Escape, Cancel and Keep all return focus to the editor button.
    dialog.addEventListener('close', () => {
        state.editingId = null;
        editor = null;
        (view.querySelector('#narration-edit') || view.querySelector('#narration-detail-title'))?.focus();
    });
    form.addEventListener('submit', keepDraft);
    // Drafts are page-only; warn before a reload or navigation drops them (an applied one is already in the game).
    window.addEventListener('beforeunload', (event) => {
        if (![...state.drafts.values()].some((draft) => draft.status !== 'applied')) return;
        event.preventDefault();
        event.returnValue = '';
    });

    render();
    if (bridgeMode) renderBridge(null);
})();
