/**
 * Settings > Narrators (narration.twig): a directory of narrator and talking-object cards, and a full page for each one.
 *
 * Routes come only from the query string, so every page has a link that survives reload and a new tab:
 *   ?tab=narration[&playthrough=<uuid>]   directory (without playthrough: the first listed one, added by replaceState)
 *   ...&entity=<uuid>                      a narrator's editor, or a talking object's read-only page
 *   ...&entity=new                         a new narrator; nothing exists until Save succeeds
 *   ?tab=narration&entity=default          the shipped The Narrator: a read-only preview while no playthrough exists,
 *                                          otherwise the first playthrough's built-in record (added by replaceState)
 * A malformed or unknown playthrough or entity shows "not found" and never falls back to another record.
 *
 * Reads GET {api}/narrators[?playthrough_id] => {playthroughs: [{id, name}], items: [{id, revision, settings, origin?,
 * observed_revision?, built_in?}], objects?: [{id, name, voice, profile_id, personality?, background?, style?}], observed?,
 * default_narrator?: {id, revision, settings, built_in: true}}. The unscoped answer's default_narrator is only previewed;
 * in a playthrough the built-in narrator is an ordinary item (built_in: true) edited and saved like any other, and the
 * page never makes one up: a list without it, from an older server, simply has none.
 * Saves with POST {api}/narrators {playthrough_id, narrator_id, expected_revision, settings[, request_id]}; a create
 * sends null id and revision plus a request_id UUID that an exact retry repeats. A 409 keeps the draft; an unknown
 * outcome locks Save until the user checks again. A saved edit is "Saved in chevo": only a narrator the game reported
 * (observed: true) at exactly its current revision, or one whose row mirrors the last reported checkpoint (branch_synced),
 * is shown as "Confirmed by Skyrim". Nothing here selects a narrator, and talking objects are read-only: no transcript and
 * no game record IDs are read or shown. selected_id (optional) names the narrator the last reported checkpoint had
 * selected; it is shown read-only, as selection is saved per save and changed in CHIM Chat. connectors_global_only says
 * the profile does not choose connectors.
 *
 * Every ordinary setting is edited here: the base fields and read_all_history, plus the optional welcome, random, bored,
 * quest, book and books-only settings and the seven prompt texts. An optional setting the narrator does not store yet is
 * sent only once it differs from its default, so an untouched one stays as Skyrim has it. Retire posts
 * {playthrough_id, narrator_id, expected_revision, action: 'retire'} after a confirm; a retired narrator (retired: true) is
 * hidden unless "Show retired" is on, and is read-only. The built-in narrator cannot be retired.
 *
 * Branch targets (only when the scoped list carries a target_id key; older servers omit it and nothing here changes):
 * target_id is an opaque id for the last checkpoint Skyrim reported for the playthrough, or null when none was
 * reported. It is never shown. "Send to the last checkpoint Skyrim reported" is ticked when the editor opens, so a save
 * reaches Skyrim by default; unticking it keeps the save a chevo draft. With no checkpoint reported yet, a save applies the
 * next time a save of this playthrough loads (draft_status next_load). items[].draft_status (untargeted, next_load,
 * pending, awaiting_ack, applied, other_branch) is shown as a chip and one sentence. other_branch offers Reapply, which re-sends the current settings
 * with target_id and reapply: true after a confirm. 409 stale_target, different_target, awaiting_ack and no_draft keep
 * the edits, re-read the target, and never tick the box on the user's behalf.
 */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const root = document.getElementById('narrators-app');
    if (!root) return;
    // Inline narration moved to Global Settings (Prompt & Rechat > Inline narration). A link to the card that used to
    // follow this directory (#narration-inline) or to one of its rows (#setting-global-...) opens it there instead.
    // Global Settings never links back here, so this cannot loop.
    if (location.hash === '#narration-inline' || /^#setting-global-[A-Za-z0-9-]{1,96}$/.test(location.hash)) {
        window.ChimEditorRedirecting = true;
        location.replace(root.dataset.uiBase + '/configuration?tab=settings&settings_tab=prompt-rechat' + location.hash);
        return;
    }
    const live = document.getElementById('narrators-live');
    const API = root.dataset.apiBase;
    // The v1 root, for the voice preview route outside edit/ (older templates only carry the edit base).
    const API_ROOT = root.dataset.apiRoot || API.replace(/\/edit\/?$/, '');
    const UI = root.dataset.uiBase;
    const MARKER = 'narrators';
    const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
    const PROFILE_MAX = 2147483647;
    // The server's UTF-8 byte limits.
    const LIMITS = {name: 120, voice: 256, background: 8000, personality: 4000, style: 4000,
        prompt_head: 2000, goals: 1000, oghma_knowledge_tags: 500, welcome_prompt: 600, random_prompt: 600, bored_prompt: 600, quest_comment_prompt: 600};
    const TEXTS = {
        name: {label: 'Name', tab: 'general'},
        voice: {label: 'Voice ID', tab: 'general', hint: 'This narrator’s own TTS voice, for example malecommoner. Blank uses the voice connector’s default voice.'},
        personality: {label: 'Personality', tab: 'roleplay', rows: 5, hint: 'Who the narrator is and how it reacts.'},
        background: {label: 'Background', tab: 'roleplay', rows: 9, hint: 'What the narrator knows and where it comes from.'},
        style: {label: 'Speech style', tab: 'roleplay', rows: 4, hint: 'How it talks: length, tone, wording.'},
        prompt_head: {label: 'Author direction', tab: 'prompts', rows: 4, optional: true, hint: 'Added to this narrator’s own turns. Blank adds nothing.'},
        goals: {label: 'Goals', tab: 'prompts', rows: 3, optional: true, hint: 'What this narrator wants. Left out when its profile leaves out character goals.'},
        oghma_knowledge_tags: {label: 'Skyrim knowledge tags', tab: 'prompts', rows: 2, optional: true, hint: 'Oghma knowledge this narrator may use in replies, for example lore, places.'},
        welcome_prompt: {label: 'Welcome prompt', tab: 'prompts', rows: 2, optional: true, hint: 'Leads the welcome request; its own rules still follow.'},
        random_prompt: {label: 'Random line prompt', tab: 'prompts', rows: 2, optional: true, hint: 'Leads the random scene request; its own rules still follow.'},
        bored_prompt: {label: 'Bored line prompt', tab: 'prompts', rows: 2, optional: true, hint: 'Leads the bored remark request; its own rules still follow.'},
        quest_comment_prompt: {label: 'Quest comment prompt', tab: 'prompts', rows: 2, optional: true, hint: 'Replaces the middle of the quest comment request; the quest facts rules stay.'},
    };
    // The optional switches and whole numbers, with the server's ranges and the defaults Skyrim uses when one is not stored.
    const SWITCHES = {
        welcome_enabled: {label: 'Welcome back on load', tab: 'automatic'},
        random_enabled: {label: 'Random scene lines', tab: 'automatic'},
        bored_enabled: {label: 'Bored remarks when idle', tab: 'automatic'},
        quest_comment_enabled: {label: 'Quest comments', tab: 'automatic'},
        books_only_narrator: {label: 'Summarize books instead of NPCs', tab: 'books'},
    };
    const NUMBERS = {
        welcome_cooldown: {label: 'Welcome cooldown (minutes)', tab: 'automatic', min: 1, max: 1440, hint: 'At most one welcome per load, and none within this many minutes of the last.'},
        random_chance: {label: 'Random chance (%)', tab: 'automatic', min: 1, max: 100, hint: 'Rolled by the game after a conversation turn.'},
        random_cooldown: {label: 'Random cooldown (turns)', tab: 'automatic', min: 0, max: 10, hint: 'Conversation turns between random lines.'},
        bored_chance: {label: 'Bored chance (%)', tab: 'automatic', min: 1, max: 100, hint: 'Rolled by the game once it has been quiet; the NPC idle speech chance does not apply.'},
        quest_comment_chance: {label: 'Quest fallback chance (%)', tab: 'automatic', min: 0, max: 100, hint: 'Chance this narrator comments when no NPC does. 0 never comments.'},
        quest_comment_cooldown: {label: 'Shared quest comment cooldown (minutes)', tab: 'automatic', min: 1, max: 60, hint: 'One cooldown for NPC and narrator quest comments. The selected narrator’s value is the one used.'},
        book_lines_per_batch: {label: 'Lines per batch', tab: 'books', min: 1, max: Number.MAX_SAFE_INTEGER, hint: 'Lines read aloud before each short comment.'},
    };
    const BOOK_MODES = [['auto', 'Keep reading'], ['stop', 'Stop after each batch']];
    const DEFAULTS = {welcome_enabled: false, welcome_cooldown: 10, random_enabled: false, random_chance: 15, random_cooldown: 2, bored_enabled: false,
        bored_chance: 25, quest_comment_enabled: false, quest_comment_chance: 10, quest_comment_cooldown: 3, book_mode: 'auto', book_lines_per_batch: 8,
        books_only_narrator: false, prompt_head: '', goals: '', oghma_knowledge_tags: '', welcome_prompt: '', random_prompt: '', bored_prompt: '', quest_comment_prompt: ''};
    const OPTIONAL = Object.keys(DEFAULTS);
    const tabOf = (key) => TEXTS[key]?.tab ?? SWITCHES[key]?.tab ?? NUMBERS[key]?.tab ?? (key === 'book_mode' ? 'books' : 'general');
    const TABS = [['general', '🧭', 'General'], ['roleplay', '📖', 'Roleplay'], ['automatic', '⏱️', 'Automatic'], ['books', '📚', 'Books'], ['prompts', '✍️', 'Prompts']];
    const DRAFT_STATES = ['untargeted', 'next_load', 'pending', 'awaiting_ack', 'applied', 'other_branch'];
    // applied has no chip of its own: "Confirmed by Skyrim" already says it.
    const DRAFT_CHIPS = {
        untargeted: ['is-draft', 'Draft, not sent', 'Saved in chevo only. Skyrim gets it after you send it to a checkpoint.'],
        next_load: ['is-pending', 'Next load', 'Skyrim gets it the next time a save of this playthrough loads.'],
        pending: ['is-pending', 'Waiting for checkpoint', 'Skyrim gets it when it continues from the checkpoint it was sent to.'],
        awaiting_ack: ['is-pending', 'Awaiting Skyrim', 'Sent to Skyrim, which has not confirmed it yet.'],
        other_branch: ['is-warn', 'Other branch', 'Applied on another branch of this playthrough, not the one Skyrim last reported.'],
    };
    const DRAFT_TEXT = {
        untargeted: 'Draft in chevo. Skyrim does not get it until you send it to a checkpoint.',
        next_load: 'Saved. Skyrim applies it the next time a save of this playthrough loads.',
        pending: 'Sent to a checkpoint. Skyrim gets it when it continues from there.',
        awaiting_ack: 'Skyrim was sent this change and has not confirmed it yet. New edits can be saved after it confirms.',
        applied: 'Skyrim confirmed this change at the checkpoint it was sent to.',
        other_branch: 'Applied on another branch of this playthrough. The checkpoint Skyrim last reported does not have it.',
    };
    const BRANCH_CODES = ['stale_target', 'different_target', 'awaiting_ack', 'no_draft'];
    const encoder = new TextEncoder();
    const bytes = (text) => encoder.encode(text).length;

    const state = {gen: 0, controller: null, data: null, profiles: null, profileError: '', saving: false, showRetired: false};
    let page = null; // {kind, url, dirty(), title}

    // ---- DOM helpers
    const el = (tag, attrs = {}, ...children) => {
        const node = document.createElement(tag);
        for (const [key, value] of Object.entries(attrs)) {
            if (value === null || value === undefined || value === false) continue;
            if (key === 'text') node.textContent = value;
            else if (key.startsWith('on')) node.addEventListener(key.slice(2).toLowerCase(), value);
            else node.setAttribute(key, value === true ? '' : value);
        }
        for (const child of children.flat()) if (child !== null && child !== undefined && child !== false) node.append(child);
        return node;
    };
    const chip = (kind, text, title) => el('span', {class: 'narration-tag ' + kind, title}, el('span', {class: 'narration-dot', 'aria-hidden': 'true'}), text);
    const announce = (message) => { live.textContent = ''; window.setTimeout(() => { live.textContent = message; }, 30); };
    const href = ({playthrough = null, entity = null, view = null} = {}) => {
        const query = new URLSearchParams({tab: 'narration'});
        if (playthrough) query.set('playthrough', playthrough);
        if (entity) query.set('entity', entity);
        if (view) query.set('view', view);
        return UI + '/configuration?' + query;
    };
    const navLink = (url, text, attrs = {}) => el('a', {href: url, 'data-nav': '', ...attrs}, text);
    const uuid = () => {
        if (typeof crypto.randomUUID === 'function') return crypto.randomUUID();
        const b = crypto.getRandomValues(new Uint8Array(16));
        b[6] = (b[6] & 15) | 64; b[8] = (b[8] & 63) | 128;
        const h = [...b].map((x) => x.toString(16).padStart(2, '0')).join('');
        return h.slice(0, 8) + '-' + h.slice(8, 12) + '-' + h.slice(12, 16) + '-' + h.slice(16, 20) + '-' + h.slice(20);
    };

    // ---- API
    const api = async (path, options = {}) => {
        const write = options.body !== undefined;
        let reply;
        try {
            reply = await fetch(API + path, {
                cache: 'no-store', signal: options.signal, method: write ? 'POST' : 'GET', credentials: 'same-origin',
                headers: {Accept: 'application/json', ...(write ? {'Content-Type': 'application/json', 'X-Chevo-Request': MARKER} : {})},
                ...(write ? {body: JSON.stringify(options.body)} : {}),
            });
        } catch (error) {
            if (error.name === 'AbortError') throw error;
            throw Object.assign(new Error('The server could not be reached.'), {unknown: true});
        }
        const value = await reply.json().catch(() => null);
        if (!reply.ok) {
            const code = value && typeof value === 'object' && typeof value.error === 'string' ? value.error : '';
            throw Object.assign(new Error(code), {status: reply.status, code, unknown: reply.status >= 500 || value === null});
        }
        if (!value || typeof value !== 'object' || Array.isArray(value)) throw Object.assign(new Error('The server sent an answer this page cannot read.'), {unknown: true});
        return value;
    };
    // Server codes are never shown raw; a 400 carries a readable sentence of its own.
    const explain = (error) => {
        if (error.status === 409 && error.code === 'narrator_limit') return 'This playthrough already has 32 narrators, the most it can hold.';
        if (error.status === 409 && error.code === 'request_conflict') return 'This create request was already used. Try again to start a new request.';
        if (error.status === 409 && error.code === 'stale_target') return 'The checkpoint Skyrim reported changed while this page was open.';
        if (error.status === 409 && error.code === 'different_target') return 'This narrator already has a change waiting for a different checkpoint.';
        if (error.status === 409 && error.code === 'awaiting_ack') return 'Skyrim has not confirmed the last change to this narrator yet.';
        if (error.status === 409 && error.code === 'no_draft') return 'This narrator has no change to reapply.';
        if (error.status === 409 && error.code === 'retired') return 'This narrator is retired, so it cannot be edited.';
        if (error.status === 409 && error.code === 'built_in') return 'The built-in narrator cannot be retired.';
        if (error.status === 409) return 'This narrator changed somewhere else after you opened it.';
        if (error.status === 404) return 'This narrator or playthrough no longer exists.';
        // forbidden: neither a web server login nor this machine. invalid_origin: the request did not come from this page's address.
        if (error.status === 403 && error.code === 'invalid_origin') return 'The server refused this request because it did not come from this page’s own address. Reload the page from the address bar, then try again.';
        if (error.status === 403) return 'This browser is not signed in. Sign in through the web server, or open Chevo at localhost on the computer that runs the server.';
        if (error.status === 400 && error.code && !/^[a-z_]+$/.test(error.code)) return error.code;
        if (error.status) return 'The server refused the request (HTTP ' + error.status + ').';
        return error.message || 'Something went wrong.';
    };

    // ---- Reading answers
    const isId = (value) => typeof value === 'string' && value !== '';
    const isProfileId = (value) => value === null || (Number.isSafeInteger(value) && value >= 1 && value <= PROFILE_MAX);
    const isText = (value) => value === undefined || typeof value === 'string';
    const readItem = (item) => {
        if (!item || typeof item !== 'object' || !isId(item.id) || !Number.isSafeInteger(item.revision)
            || !item.settings || typeof item.settings !== 'object' || Array.isArray(item.settings)) return null;
        const s = item.settings;
        if (!Object.keys(TEXTS).every((key) => isText(s[key])) || (s.profile_id !== undefined && !isProfileId(s.profile_id))) return null;
        const observed = Number.isSafeInteger(item.observed_revision) ? item.observed_revision : null;
        return {id: item.id, revision: item.revision, settings: s, origin: ['created', 'discovered'].includes(item.origin) ? item.origin : null, observedRevision: observed, builtIn: item.built_in === true, pendingSeed: item.pending_seed === true,
            draftStatus: DRAFT_STATES.includes(item.draft_status) ? item.draft_status : null, branchSynced: item.branch_synced === true, retired: item.retired === true};
    };
    const readObject = (item) => {
        if (!item || typeof item !== 'object' || !isId(item.id) || typeof item.name !== 'string' || !isText(item.voice)
            || !isProfileId(item.profile_id ?? null) || !isText(item.personality) || !isText(item.background) || !isText(item.style)) return null;
        // Only the allowlisted fields are kept; anything else in the projection is never read.
        return {id: item.id, name: item.name, voice: item.voice ?? '', profile_id: item.profile_id ?? null,
            personality: item.personality ?? '', background: item.background ?? '', style: item.style ?? ''};
    };
    const readList = (data, playthrough) => {
        if (!Array.isArray(data.playthroughs) || !Array.isArray(data.items)
            || !data.playthroughs.every((p) => p && isId(p.id) && (p.name === undefined || p.name === null || typeof p.name === 'string'))
            || (data.objects !== undefined && !Array.isArray(data.objects))) throw new Error('The server sent a narrator list this page cannot read.');
        const items = data.items.map(readItem);
        const objects = (data.objects ?? []).map(readObject);
        if (items.includes(null) || objects.includes(null)) throw new Error('The server sent a narrator this page cannot read.');
        // The shipped narrator's preview: optional, and an unreadable one is left out rather than failing the page.
        const shipped = data.default_narrator == null ? null : readItem(data.default_narrator);
        // The built-in narrator leads the list; everything else keeps the server's order.
        items.sort((a, b) => Number(b.builtIn) - Number(a.builtIn));
        // Branch targets exist only when a scoped list carries the key. The id is opaque: sent back, never shown.
        const targetSupported = playthrough !== null && Object.prototype.hasOwnProperty.call(data, 'target_id');
        const targetId = targetSupported && typeof data.target_id === 'string' && data.target_id !== '' && data.target_id.length <= 128 ? data.target_id : null;
        return {
            playthroughId: playthrough, observed: data.observed === true, items, objects, shipped: shipped ? {...shipped, builtIn: true} : null, targetSupported, targetId,
            selectedId: typeof data.selected_id === 'string' && UUID.test(data.selected_id) ? data.selected_id : null, globalOnly: data.connectors_global_only === true,
            playthroughs: data.playthroughs.map((p) => ({id: p.id, name: p.name || 'Playthrough'})),
        };
    };
    const values = (settings = {}) => {
        const out = {
            name: settings.name ?? '', voice: settings.voice ?? '', background: settings.background ?? '',
            personality: settings.personality ?? '', style: settings.style ?? '',
            profile_id: settings.profile_id ?? null, read_all_history: settings.read_all_history === true,
        };
        // An optional setting shows what is stored, else the default Skyrim uses without it.
        for (const key of OPTIONAL) out[key] = typeof settings[key] === typeof DEFAULTS[key] ? settings[key] : DEFAULTS[key];
        return out;
    };
    const playthroughName = (data = state.data) => data?.playthroughs.find((p) => p.id === data.playthroughId)?.name || 'this playthrough';
    const statusChip = (item) => {
        // A branch-aware server says where an unapplied change is; "Confirmed" or "ready for the next sync" would contradict it.
        if (DRAFT_CHIPS[item.draftStatus]) return null;
        if (state.data?.observed && (item.observedRevision === item.revision || item.branchSynced)) {
            return chip('is-active', 'Confirmed by Skyrim', 'The last checkpoint Skyrim reported holds exactly these settings.');
        }
        if (item.pendingSeed || (item.origin === 'discovered' && item.revision === 1)) return null;
        return chip('is-muted', 'Saved in chevo', item.draftStatus ? 'Stored on this server.' : 'Stored on this server and ready for the next sync.');
    };
    const draftChip = (item) => {
        const spec = DRAFT_CHIPS[item.draftStatus];
        return spec ? chip(spec[0], spec[1], spec[2]) : null;
    };
    const originChip = (item) => item.builtIn ? null : item.origin === 'created' ? chip('is-muted', 'Created here') : item.origin === 'discovered' ? chip('is-muted', 'Found in save') : null;
    const builtInChip = (item) => item.builtIn ? chip('is-builtin', 'Built-in', 'Ships with CHIM.') : null;
    // Who narrates is read from the last checkpoint Skyrim reported; before any, the built-in narrator is the one a new game starts with.
    const defaultChip = (item) => {
        if (state.data?.selectedId) {
            return item.id === state.data.selectedId ? chip('is-active', 'Selected in last load', 'The last save Skyrim reported had this narrator selected. Selection is saved with each save and changed in CHIM Chat.') : null;
        }
        return item.builtIn && !state.data?.observed ? chip('is-muted', 'Starting narrator', 'A new game starts with this narrator selected. Choose another in CHIM Chat.') : null;
    };
    const retiredChip = (item) => item.retired ? chip('is-warn', 'Retired', 'Hidden from Skyrim from the next load on. Older saves keep it.') : null;
    const profileLabel = (id) => {
        if (id === null) return 'Default profile';
        if (state.profiles === null) return state.profileError ? 'Profile ' + id : 'Loading…';
        return state.profiles.find((p) => p.id === id)?.label ?? 'Missing profile';
    };

    // ---- Profiles: the existing catalog, page by page; a stored profile outside it stays selectable.
    const loadProfiles = async () => {
        const found = [];
        try {
            for (let offset = 0, guard = 0; guard < 40; guard++) {
                const pageData = await api('/profile?' + new URLSearchParams({limit: '50', offset: String(offset), order: 'id'}));
                if (!Array.isArray(pageData.items) || !Number.isSafeInteger(pageData.total)) throw new Error('The profile list could not be read.');
                for (const profile of pageData.items) {
                    if (!profile || !Number.isSafeInteger(profile.id)) continue;
                    const label = typeof profile.label === 'string' && profile.label !== '' ? profile.label : typeof profile.name === 'string' && profile.name !== '' ? profile.name : 'Profile ' + profile.id;
                    found.push({id: profile.id, label});
                }
                offset += pageData.items.length;
                if (pageData.items.length === 0 || offset >= pageData.total) break;
            }
            state.profiles = found;
            state.profileError = '';
        } catch (error) {
            state.profiles = null;
            state.profileError = error.message || 'unavailable';
        }
        page?.profilesChanged?.();
    };

    // ---- Navigation: every in-page link is guarded, then routed without reloading.
    const leaveOk = () => {
        if (state.saving && !window.confirm('A save is still running. Leave this page anyway? Its result will not be shown here.')) return false;
        if (page?.dirty?.() && !window.confirm('Discard your unsaved changes to ' + page.title + '?')) return false;
        return true;
    };
    const navigate = (url) => {
        if (url === location.href) return;
        if (!leaveOk()) return;
        page?.release?.();
        page?.cleanup?.();
        history.pushState(null, '', url);
        route({focus: true});
    };
    root.addEventListener('click', (event) => {
        const link = event.target.closest('a[data-nav]');
        if (!link || event.defaultPrevented || event.button !== 0 || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
        event.preventDefault();
        navigate(link.href);
    });
    window.addEventListener('popstate', () => {
        if (!leaveOk()) { history.pushState(null, '', page.url); return; }
        page?.release?.();
        page?.cleanup?.();
        route({focus: true});
    });
    window.addEventListener('beforeunload', (event) => {
        if (!state.saving && !page?.dirty?.()) return;
        event.preventDefault();
        event.returnValue = '';
    });

    const show = (kind, title, nodes, {focus = false, dirty, profilesChanged, release, cleanup} = {}) => {
        // The page being replaced stops anything it still runs (a voice preview's request, audio and blob URL).
        page?.cleanup?.();
        page = {kind, title, url: location.href, dirty, profilesChanged, release, cleanup};
        root.replaceChildren(...nodes);
        root.removeAttribute('aria-busy');
        document.title = (kind === 'directory' || kind === 'first-use' ? 'Narrators' : title + ' · Narrators') + ' · CHIM';
        if (focus) root.querySelector('h1')?.focus();
    };
    const crumbs = (current) => el('nav', {class: 'narrators-crumbs', 'aria-label': 'Breadcrumb'},
        el('ol', {}, el('li', {}, navLink(href({playthrough: state.data?.playthroughId}), 'Narrators')),
            state.data ? el('li', {class: 'narrators-crumb-playthrough'}, navLink(href({playthrough: state.data.playthroughId}), playthroughName())) : null,
            el('li', {'aria-current': 'page', text: current})));
    const pairingLink = (text) => el('a', {href: href({view: 'pairing'}), class: 'narrators-pairing-link'}, text, el('span', {'aria-hidden': 'true', text: ' →'}));
    // The optional live game pairing, kept apart from ordinary editing. It is a full page load, never an in-page route.
    const advancedSection = () => el('section', {class: 'narrators-section narrators-advanced', 'aria-labelledby': 'narrators-advanced-title'},
        el('h2', {class: 'narrators-section-title', id: 'narrators-advanced-title', text: 'Advanced'}),
        el('div', {class: 'connector-card narrators-advanced-card'},
            el('h3', {class: 'narrators-advanced-title', text: 'Live game pairing (optional)'}),
            el('p', {text: 'Pair with a running game to review in-game settings (welcome, book reading, random, bored and quest comments, prompt texts) and approve each edit in CHIM Chat. Nothing above needs it.'}),
            el('p', {class: 'hint', text: 'Works only in a browser on the computer that runs the server, opened at localhost. A web server sign-in is not enough.'}),
            pairingLink('Open live game pairing')));

    // ---- Route
    const route = async ({focus = false} = {}) => {
        const gen = ++state.gen;
        state.controller?.abort();
        const controller = state.controller = new AbortController();
        const query = new URLSearchParams(location.search);
        const playthrough = query.has('playthrough') ? query.get('playthrough') : null;
        const entity = query.has('entity') ? query.get('entity') : null;
        root.setAttribute('aria-busy', 'true');
        if ((playthrough !== null && !UUID.test(playthrough)) || (playthrough === null && entity !== null && entity !== 'default')) {
            state.data = null;
            return notFound('playthrough', focus);
        }
        try {
            let id = playthrough;
            if (id === null) {
                const all = readList(await api('/narrators', {signal: controller.signal}), null);
                if (gen !== state.gen) return;
                if (all.playthroughs.length === 0) {
                    state.data = null;
                    if (entity === 'default') return all.shipped ? preview(all.shipped, focus) : notFound('default', focus);
                    return firstUse(all.shipped, focus);
                }
                id = all.playthroughs[0].id;
                // The address keeps its #fragment.
                if (entity !== 'default') history.replaceState(null, '', href({playthrough: id}) + location.hash);
            }
            let data;
            try {
                data = readList(await api('/narrators?' + new URLSearchParams({playthrough_id: id}), {signal: controller.signal}), id);
            } catch (error) {
                if (error.status === 404) { if (gen === state.gen) { state.data = null; notFound('playthrough', focus); } return; }
                throw error;
            }
            if (gen !== state.gen) return;
            state.data = data;
            if (entity === null) return directory(focus);
            if (entity === 'new') return editor(null, focus);
            if (entity === 'default') {
                // The preview link, once a playthrough exists, opens that playthrough's own built-in record.
                const builtIn = data.items.find((n) => n.builtIn);
                if (!builtIn) return notFound('default', focus);
                history.replaceState(null, '', href({playthrough: id, entity: builtIn.id}) + location.hash);
                return editor(builtIn, focus);
            }
            const item = UUID.test(entity) ? data.items.find((n) => n.id === entity) : null;
            if (item) return editor(item, focus);
            const object = data.objects.find((o) => o.id === entity);
            if (object) return objectPage(object, focus);
            return notFound('entity', focus);
        } catch (error) {
            if (error.name === 'AbortError' || gen !== state.gen) return;
            show('error', 'Narrators', [
                el('header', {class: 'page-header chim-page-head narration-head narrators-head'}, el('h1', {class: 'chim-page-head-title narration-head-title', tabindex: '-1', text: 'Narrators'})),
                el('section', {class: 'connector-card narrators-empty is-error', role: 'alert'},
                    el('h2', {class: 'connector-title', text: 'Narrators could not be loaded'}),
                    el('p', {text: explain(error)}),
                    el('button', {type: 'button', onClick: () => route({focus: true}), text: 'Try again'})),
            ], {focus});
        }
    };

    const refreshProfileLabels = () => {
        for (const node of root.querySelectorAll('[data-profile-id]')) node.textContent = profileLabel(node.dataset.profileId === '' ? null : Number(node.dataset.profileId));
    };
    // One narrator card: the directory's, and the shipped preview's on a fresh install.
    const narratorCard = (item, url, chips) => {
        const s = values(item.settings);
        const excerpt = s.personality.trim() || s.style.trim();
        return el('div', {class: 'npc-card-wrap'}, el('a', {class: 'npc-card narrators-card', href: url, 'data-nav': '', 'data-entity-id': item.id},
            el('div', {class: 'npc-title'}, el('span', {class: 'npc-title-left'}, el('span', {class: 'npc-name', text: s.name || 'Unnamed narrator'}))),
            el('div', {class: 'npc-divider'}),
            el('div', {class: 'npc-fields'},
                el('p', {class: 'npc-line'}, el('span', {class: 'npc-muted', text: 'Profile: '}), el('span', {'data-profile-id': s.profile_id ?? '', text: profileLabel(s.profile_id)})),
                el('p', {class: 'npc-line'}, el('span', {class: 'npc-muted', text: 'Voice: '}), s.voice || 'Not set'),
                excerpt ? el('p', {class: 'npc-line narrators-excerpt', text: excerpt}) : null),
            el('div', {class: 'narrators-chips'}, chips)));
    };

    const firstUse = (shipped, focus) => {
        const head = el('header', {class: 'page-header chim-page-head narration-head narrators-head'}, el('h1', {class: 'chim-page-head-title narration-head-title', tabindex: '-1', text: 'Narrators'}),
            shipped ? el('p', {class: 'chim-page-head-note narration-head-note', text: 'No playthroughs yet. Load a save in Skyrim with CHIM running once: its playthrough then appears here with this narrator, ready to edit, and you can add more.'}) : null);
        if (!shipped) {
            return show('first-use', 'Narrators', [head,
                el('section', {class: 'connector-card narrators-empty', 'aria-labelledby': 'narrators-empty-title'},
                    el('span', {class: 'narrators-empty-icon', 'aria-hidden': 'true', text: '🗣️'}),
                    el('h2', {class: 'connector-title', id: 'narrators-empty-title', text: 'No playthroughs yet'}),
                    el('p', {text: 'Load a save in Skyrim with CHIM running once. Its playthrough then appears here, and you can create narrators for it.'}))], {focus});
        }
        show('first-use', 'Narrators', [head,
            el('section', {class: 'narrators-section', 'aria-labelledby': 'narrators-list-title'},
                el('h2', {class: 'narrators-section-title visually-hidden', id: 'narrators-list-title', text: 'Shipped narrator'}),
                el('div', {class: 'npc-grid narrators-grid'}, narratorCard(shipped, href({entity: 'default'}), [builtInChip(shipped), chip('is-muted', 'Preview')]))),
        ], {focus, profilesChanged: refreshProfileLabels});
    };

    // ---- Shipped narrator preview (no playthrough yet): read-only, with nothing to save.
    const preview = (item, focus) => {
        const s = values(item.settings);
        const name = s.name || 'The Narrator';
        const row = (label, value) => [el('dt', {text: label}), el('dd', {}, value.trim() ? value : el('span', {class: 'narrators-unset', text: 'Not set'}))];
        show('preview', name, [
            crumbs(name),
            el('header', {class: 'page-heading narrators-editor-head'},
                el('div', {class: 'narrators-editor-title'},
                    el('h1', {tabindex: '-1', text: name}),
                    el('div', {class: 'narrators-chips'}, builtInChip(item), chip('is-muted', 'Preview')))),
            el('section', {class: 'connector-card narrators-guide', 'aria-labelledby': 'narrators-guide-title'},
                el('h2', {class: 'connector-title', id: 'narrators-guide-title', text: 'Ships with CHIM'}),
                el('p', {text: 'Every new playthrough starts with this narrator. Nothing can be changed here yet: once Skyrim loads a save with CHIM running, that playthrough gets its own copy, which you edit and save like any other narrator.'})),
            el('section', {class: 'connector-card narrators-readonly', 'aria-labelledby': 'narrators-ro-title'},
                el('h2', {class: 'connector-title', id: 'narrators-ro-title', text: 'Character'}),
                el('dl', {class: 'narration-dl'},
                    el('dt', {text: 'Profile'}), el('dd', {'data-profile-id': s.profile_id ?? ''}, profileLabel(s.profile_id)),
                    row('Voice ID', s.voice),
                    el('dt', {text: 'Shared history'}), el('dd', {text: s.read_all_history ? 'Reads other narrators’ conversations' : 'Off'}),
                    row('Personality', s.personality), row('Background', s.background), row('Speech style', s.style))),
        ], {focus, profilesChanged: refreshProfileLabels});
    };

    const notFound = (what, focus) => {
        const back = state.data && what !== 'playthrough' ? href({playthrough: state.data.playthroughId}) : href();
        const title = what === 'playthrough' ? 'Playthrough not found' : 'Narrator not found';
        show('not-found', title, [
            what !== 'playthrough' ? crumbs('Not found') : null,
            el('section', {class: 'connector-card narrators-empty is-error', 'aria-labelledby': 'narrators-nf-title'},
                el('h1', {class: 'connector-title', id: 'narrators-nf-title', tabindex: '-1', text: title}),
                el('p', {text: what === 'default'
                    ? (state.data ? playthroughName() + ' has no built-in narrator.' : 'This server did not send a built-in narrator.')
                    : what === 'entity'
                    ? 'This link names no narrator or talking object in ' + playthroughName() + '. It may belong to another playthrough.'
                    : 'This link names no playthrough on this server.'}),
                navLink(back, 'Back to Narrators', {class: 'button'})),
        ].filter(Boolean), {focus});
    };

    // ---- Directory
    const directory = (focus) => {
        const data = state.data;
        const tools = el('div', {class: 'chim-page-head-actions narrators-head-tools'});
        if (data.playthroughs.length > 1) {
            const select = el('select', {id: 'narrators-playthrough', 'aria-label': 'Playthrough'},
                data.playthroughs.map((p) => el('option', {value: p.id, text: p.name})));
            select.value = data.playthroughId;
            select.addEventListener('change', () => navigate(new URL(href({playthrough: select.value}), location.href).href));
            tools.append(el('label', {for: 'narrators-playthrough', text: 'Playthrough'}), select);
        } else {
            tools.append(el('span', {class: 'narrators-playthrough-name'}, el('span', {class: 'narrators-label', text: 'Playthrough'}), ' ', playthroughName()));
        }
        const newLink = () => navLink(href({playthrough: data.playthroughId, entity: 'new'}), '+ New narrator', {class: 'button btn-primary narrators-new'});
        if (data.items.length) tools.append(newLink());
        const head = el('header', {class: 'page-header chim-page-head narration-head narrators-head'},
            el('h1', {class: 'chim-page-head-title narration-head-title', tabindex: '-1', text: 'Narrators'}),
            el('p', {class: 'chim-page-head-note narration-head-note', text: data.targetSupported
                ? 'Saved edits go to the last checkpoint Skyrim reported, or to the next load when none was reported yet. Choose who narrates in CHIM Chat.'
                : 'Edits sync when Skyrim next connects with a save from this playthrough. Choose who narrates in CHIM Chat.'}),
            tools);
        const card = (item) => narratorCard(item, href({playthrough: data.playthroughId, entity: item.id}),
            [builtInChip(item), retiredChip(item), defaultChip(item), item.retired ? null : statusChip(item), draftChip(item), originChip(item),
                item.settings.read_all_history === true ? chip('is-draft', 'Reads other narrators') : null]);
        const active = data.items.filter((n) => !n.retired);
        const retiredCount = data.items.length - active.length;
        const listed = state.showRetired ? data.items : active;
        const objectCard = (object) => el('div', {class: 'npc-card-wrap'}, el('a', {class: 'npc-card narrators-card is-object', href: href({playthrough: data.playthroughId, entity: object.id}), 'data-nav': '', 'data-entity-id': object.id},
            el('div', {class: 'npc-title'}, el('span', {class: 'npc-title-left'}, el('span', {class: 'npc-name', text: object.name || 'Unnamed object'}))),
            el('div', {class: 'npc-divider'}),
            el('div', {class: 'npc-fields'},
                el('p', {class: 'npc-line'}, el('span', {class: 'npc-muted', text: 'Profile: '}), el('span', {'data-profile-id': object.profile_id ?? '', text: profileLabel(object.profile_id)})),
                el('p', {class: 'npc-line'}, el('span', {class: 'npc-muted', text: 'Voice: '}), object.voice || 'Not set')),
            el('div', {class: 'narrators-chips'}, chip('is-muted', 'Talking object'), chip('is-muted', 'Read-only'))));
        // The three everyday tasks, each answered on this page or one click away.
        const builtIn = data.items.find((n) => n.builtIn) ?? null;
        const selected = data.selectedId ? data.items.find((n) => n.id === data.selectedId) ?? null : null;
        const task = (label, ...body) => el('li', {}, el('strong', {class: 'narrators-task-label', text: label}), ' ', ...body);
        let who;
        if (selected) {
            who = [navLink(href({playthrough: data.playthroughId, entity: selected.id}), selected.settings.name || 'A narrator'),
                ' is selected in the last save Skyrim reported. The selection is saved with each save; choose another in CHIM Chat.'];
        } else if (data.selectedId) {
            who = ['The last save Skyrim reported had a narrator selected that is not listed here. Choose another in CHIM Chat.'];
        } else if (builtIn && !data.observed) {
            who = [navLink(href({playthrough: data.playthroughId, entity: builtIn.id}), builtIn.settings.name || 'The built-in narrator'), ' is the narrator a new game starts with. Choose another in CHIM Chat.'];
        } else {
            who = ['Choose a narrator in CHIM Chat in Skyrim. The selection is saved with each save.'];
        }
        const tasks = el('section', {class: 'connector-card narrators-tasks', 'aria-label': 'What you can do here'},
            el('ul', {class: 'narrators-tasks-list'},
                task('Create', 'New narrator saves one for ' + playthroughName() + '. Name, profile and voice ID are enough to start.'),
                task('Hear its voice', 'Open a saved narrator: Voice preview on its General tab plays the saved voice through its profile.'),
                task('Choose who narrates', ...who)));
        const sections = [head, tasks];
        if (active.length === 0 && retiredCount === 0) {
            sections.push(el('section', {class: 'connector-card narrators-empty', 'aria-labelledby': 'narrators-empty-title'},
                el('span', {class: 'narrators-empty-icon', 'aria-hidden': 'true', text: '🗣️'}),
                el('h2', {class: 'connector-title', id: 'narrators-empty-title', text: 'No narrators yet'}),
                el('p', {text: data.observed ? 'Create the first narrator for ' + playthroughName() + '.'
                    : 'Create one now. Narrators already in your saves appear after the next load.'}),
                newLink()));
        } else {
            sections.push(el('section', {class: 'narrators-section', 'aria-labelledby': 'narrators-list-title'},
                // Without talking objects the page title already names this list, so its heading is for assistive technology only.
                el('h2', {class: 'narrators-section-title' + (data.objects.length ? '' : ' visually-hidden'), id: 'narrators-list-title'}, 'Narrators ', el('span', {class: 'narrators-count', text: String(active.length)})),
                retiredCount ? el('label', {class: 'narrators-switch narrators-show-retired'},
                    el('input', {type: 'checkbox', id: 'narrators-show-retired', checked: state.showRetired, onChange: (event) => { state.showRetired = event.target.checked; directory(false); root.querySelector('#narrators-show-retired')?.focus(); }}),
                    ' Show retired (' + retiredCount + ')') : null,
                el('div', {class: 'npc-grid narrators-grid'}, listed.map(card))));
        }
        if (data.objects.length) {
            sections.push(el('section', {class: 'narrators-section', 'aria-labelledby': 'narrators-objects-title'},
                el('h2', {class: 'narrators-section-title', id: 'narrators-objects-title'}, 'Talking objects ', el('span', {class: 'narrators-count', text: String(data.objects.length)})),
                el('p', {class: 'hint', text: 'Bound to an object in Skyrim through CHIM Chat. Shown here read-only.'}),
                el('div', {class: 'npc-grid narrators-grid'}, data.objects.map(objectCard))));
        }
        sections.push(advancedSection());
        show('directory', 'Narrators', sections, {
            focus,
            profilesChanged: refreshProfileLabels,
        });
    };

    // ---- Talking object (read-only)
    const objectPage = (object, focus) => {
        const row = (label, value, {profile = false} = {}) => [el('dt', {text: label}),
            el('dd', profile ? {'data-profile-id': value ?? ''} : {}, profile ? profileLabel(value) : (value.trim() ? value : el('span', {class: 'narrators-unset', text: 'Not set'})))];
        show('object', object.name || 'Talking object', [
            crumbs(object.name || 'Talking object'),
            el('header', {class: 'page-heading narrators-editor-head'},
                el('div', {class: 'narrators-editor-title'},
                    el('h1', {tabindex: '-1', text: object.name || 'Unnamed object'}),
                    el('div', {class: 'narrators-chips'}, chip('is-muted', 'Talking object'), chip('is-muted', 'Read-only')))),
            el('section', {class: 'connector-card narrators-guide', 'aria-labelledby': 'narrators-guide-title'},
                el('h2', {class: 'connector-title', id: 'narrators-guide-title', text: 'Talk to it in Skyrim'}),
                el('ol', {},
                    el('li', {text: 'Aim at the object, or hold it.'}),
                    el('li', {text: 'Open CHIM Chat and choose Talk to this object. Typed chat and push-to-talk then go to it.'}),
                    el('li', {text: 'Choose Talk to NPCs to stop. Your selected narrator stays selected.'})),
                el('p', {class: 'hint', text: 'Its binding and settings are made in CHIM Chat. This page only shows them, and never shows its conversation.'})),
            el('section', {class: 'connector-card narrators-readonly', 'aria-labelledby': 'narrators-ro-title'},
                el('h2', {class: 'connector-title', id: 'narrators-ro-title', text: 'Character'}),
                el('dl', {class: 'narration-dl'},
                    row('Profile', object.profile_id, {profile: true}), row('Voice ID', object.voice),
                    row('Personality', object.personality), row('Background', object.background), row('Speech style', object.style))),
        ], {
            focus,
            profilesChanged: () => {
                for (const dd of root.querySelectorAll('dd[data-profile-id]')) dd.textContent = profileLabel(dd.dataset.profileId === '' ? null : Number(dd.dataset.profileId));
            },
        });
    };

    // ---- Voice preview (General tab of a saved narrator; never part of the narrator form or its save)
    //
    // Contract (voice-contract.md; only readReadiness, VOICE_CODES and voiceError read the answers):
    //   GET  {root}/tts/narrator-preview?playthrough_id&narrator_id => {previewable, code?, connector: {label, status} | null,
    //        voice: {id, source: 'saved' | 'provider_default', mapped: bool | null}, voice_filter_presets?: [{id, label, description}]}.
    //        Reads saved settings only; no provider call.
    //   POST {root}/tts/narrator-preview {playthrough_id, narrator_id, text[, voice_filter_preset]} with the same-origin
    //        header => audio/wav. The filter is only auditioned: it is sent only when one other than "none" is chosen.
    // Voice and profile always come from the saved narrator on the server: the body never names a voice, connector,
    // character, checkpoint or branch. The GET runs once per opened narrator, when General is shown; the POST only on Preview.
    const VOICE_MAX = 300;
    const VOICE_MARKER = 'voice-preview';
    const VOICE_BYTES_MAX = 8 * 1024 * 1024;
    const VOICE_TIMEOUT_MS = 45000;
    const VOICE_SAMPLE = 'This is the narrator’s voice. Only you can hear me.';
    const VOICE_CODES = {
        no_connector: 'This narrator’s profile has no voice connector. Choose a profile with one, or set a default NPC voice connector.',
        connector_unusable: 'The voice connector of this narrator’s profile is not ready, for example its API key is missing. Fix it in Connectors.',
        connector_missing: 'This narrator’s voice connector could not be found. Check its profile in Connectors.',
        provider_failed: 'The voice service could not make this preview.',
        filter_failed: 'The server could not apply the preview filter.',
        unknown_voice_filter: 'This preview filter is no longer available.',
        length_required: 'The sample could not be read. Try again.',
        unknown_narrator: 'This narrator is not saved on the server, so it has no voice to preview yet.',
        unknown_playthrough: 'This playthrough is no longer on the server.',
        busy: 'Another voice preview is running. Try again in a moment.',
        invalid_input: 'The sample line could not be used. Use 1 to 300 characters on one line.',
        too_large: 'The sample line is too long.',
        invalid_origin: 'The server refused this preview because it did not come from this page’s own address. Reload the page from the address bar, then try again.',
        forbidden: 'This browser is not signed in. Sign in through the web server, or open Chevo at localhost on the computer that runs the server, to preview this voice.',
    };
    const VOICE_STATUS = {
        400: VOICE_CODES.invalid_input, 403: VOICE_CODES.forbidden, 404: 'This narrator or playthrough is no longer on the server.',
        409: VOICE_CODES.busy, 413: VOICE_CODES.too_large, 429: 'Voice previews are busy or rate limited. Try again in a moment.',
        502: 'The voice service could not make this preview.', 503: 'Voice preview is not available right now. Check this narrator’s voice connector.',
        504: 'The voice service took too long to answer.',
    };
    const voiceError = (status, code) => VOICE_CODES[code] ?? VOICE_STATUS[status] ?? 'Voice preview failed (HTTP ' + status + ').';
    const readReadiness = (value) => {
        if (!value || typeof value !== 'object' || typeof value.previewable !== 'boolean') return null;
        const connector = value.connector && typeof value.connector === 'object' ? value.connector : null;
        const voice = value.voice && typeof value.voice === 'object' ? value.voice : {};
        const voiceId = typeof voice.id === 'string' ? voice.id.trim() : '';
        // The filter catalogue is optional; one that cannot be read is left out, and then no filter is offered or sent.
        const list = value.voice_filter_presets;
        const presets = Array.isArray(list) && list.length <= 64 && list.every((f) => f && typeof f === 'object' && typeof f.id === 'string' && /^[a-z0-9_]{1,64}$/.test(f.id))
            ? list.map((f) => ({id: f.id, label: typeof f.label === 'string' && f.label.trim() !== '' ? f.label.trim() : f.id, description: typeof f.description === 'string' ? f.description : ''}))
            : null;
        return {presets,
            previewable: value.previewable, code: typeof value.code === 'string' ? value.code : '',
            // A label only: connector record IDs are never shown.
            connectorLabel: connector && typeof connector.label === 'string' && connector.label.trim() !== '' ? connector.label.trim() : null,
            connectorStatus: connector ? (typeof connector.status === 'string' ? connector.status : 'ready') : 'missing',
            voiceId, providerDefault: voice.source === 'provider_default' || voiceId === '', mapped: typeof voice.mapped === 'boolean' ? voice.mapped : null,
        };
    };
    const trimLine = (text) => text.replace(/^[\s\p{Z}]+|[\s\p{Z}]+$/gu, '');
    const isWav = (buffer) => {
        if (buffer.byteLength < 12) return false;
        const b = new Uint8Array(buffer, 0, 12);
        const tag = (at) => String.fromCharCode(b[at], b[at + 1], b[at + 2], b[at + 3]);
        return tag(0) === 'RIFF' && tag(8) === 'WAVE';
    };

    const voicePanel = (playthroughId, narratorId) => {
        const v = {gen: 0, loaded: false, ready: null, readyState: 'idle', readyError: '', readyController: null, controller: null, timer: 0,
            busy: false, url: null, clipText: null, block: '', gone: false};
        const preview = el('button', {type: 'button', id: 'narrators-voice-play', class: 'save-button', 'aria-describedby': 'narrators-voice-block', text: 'Preview voice'});
        const stop = el('button', {type: 'button', id: 'narrators-voice-stop', text: 'Stop', disabled: true});
        const sample = el('textarea', {id: 'narrators-voice-sample', rows: '2', spellcheck: 'true', autocomplete: 'off', 'aria-describedby': 'narrators-voice-count narrators-voice-cost'});
        sample.value = VOICE_SAMPLE;
        const count = el('span', {class: 'narration-count', id: 'narrators-voice-count'});
        const connectorDd = el('dd', {id: 'narrators-voice-connector'});
        const voiceDd = el('dd', {id: 'narrators-voice-voice'});
        const info = el('dl', {class: 'narration-dl narrators-voice-info', id: 'narrators-voice-info', 'aria-busy': 'false'},
            el('dt', {text: 'Voice connector'}), connectorDd, el('dt', {text: 'Voice'}), voiceDd);
        const readyNote = el('p', {class: 'hint narrators-voice-ready', id: 'narrators-voice-ready', hidden: true});
        const retry = el('button', {type: 'button', id: 'narrators-voice-retry', text: 'Check again', hidden: true, onClick: () => loadReady()});
        const block = el('p', {class: 'hint narrators-voice-block', id: 'narrators-voice-block'});
        const status = el('p', {class: 'narrators-voice-status', id: 'narrators-voice-status', role: 'status', 'aria-live': 'polite'});
        const alert = el('p', {class: 'narrators-voice-alert', id: 'narrators-voice-alert', role: 'alert', tabindex: '-1', hidden: true});
        const filter = el('select', {id: 'narrators-voice-filter', 'aria-describedby': 'narrators-voice-filter-hint'});
        const filterHint = el('p', {class: 'hint', id: 'narrators-voice-filter-hint'});
        const filterRow = el('div', {class: 'narrators-field narrators-voice-filter', hidden: true},
            el('label', {for: 'narrators-voice-filter', text: 'Voice filter (preview only; narrators play unfiltered in game)'}), filter, filterHint);
        const audio = el('audio', {id: 'narrators-voice-audio', controls: true, preload: 'none', hidden: true, 'aria-label': 'Voice preview audio'});
        const section = el('section', {class: 'connector-card narrators-voice', id: 'narrators-voice', 'aria-labelledby': 'narrators-voice-title'},
            el('h2', {class: 'narrators-voice-title', id: 'narrators-voice-title', text: 'Voice preview'}),
            el('p', {class: 'hint', id: 'narrators-voice-cost', text: 'Hear this narrator’s saved voice. Preview sends only the sample line to the voice service of its profile, which may charge once generation starts, even if you press Stop. Nothing is saved, and Skyrim does not hear it.'}),
            el('div', {class: 'narrators-voice-grid'},
                el('div', {class: 'narrators-voice-details'}, info, readyNote, retry),
                el('div', {class: 'narrators-voice-try'},
                    el('div', {class: 'narrators-field'}, el('label', {for: 'narrators-voice-sample', text: 'Sample line'}), sample,
                        el('div', {class: 'narrators-field-foot'}, el('span'), count)),
                    filterRow,
                    el('div', {class: 'narrators-voice-actions'}, preview, stop),
                    block, status, alert, audio)));

        const sampleText = () => trimLine(sample.value);
        const chosenFilter = () => (filterRow.hidden || filter.value === 'none' || filter.value === '' ? null : filter.value);
        const takeAsked = () => JSON.stringify([sampleText(), chosenFilter()]);
        const describeFilter = () => {
            const f = (v.ready?.presets ?? []).find((p) => p.id === filter.value);
            filterHint.textContent = (filter.value === 'none' ? 'In game this narrator speaks without a filter.' : 'Only for this preview: in game this narrator speaks without a filter, and nothing is saved.')
                + (f?.description ? ' ' + f.description : '');
        };
        const fillFilters = (presets) => {
            filterRow.hidden = presets === null;
            if (presets === null) { filter.replaceChildren(); return; }
            const options = presets.some((f) => f.id === 'none') ? presets : [{id: 'none', label: 'None', description: ''}, ...presets];
            filter.replaceChildren(...options.map((f) => el('option', {value: f.id, text: f.label})));
            filter.value = 'none';
            describeFilter();
        };
        const sampleProblem = () => {
            const length = [...sampleText()].length;
            if (length === 0) return 'Type a sample line to preview.';
            if (length > VOICE_MAX) return 'Shorten the sample line to ' + VOICE_MAX + ' characters.';
            if (/[^\P{Cc}\t\n]/u.test(sampleText())) return 'The sample line contains a character that cannot be spoken.';
            return '';
        };
        // Stop is the only control that disables itself under the user: focus then moves to Preview, or the sample line.
        const keepFocus = (wasOnStop) => {
            if (!wasOnStop || !stop.disabled || v.gone) return;
            (preview.disabled ? sample : preview).focus();
        };
        const render = () => {
            const length = [...sampleText()].length;
            count.textContent = length + ' / ' + VOICE_MAX + ' characters';
            count.classList.toggle('is-over', length > VOICE_MAX);
            sample.setAttribute('aria-invalid', length > VOICE_MAX ? 'true' : 'false');
            info.setAttribute('aria-busy', v.readyState === 'loading' ? 'true' : 'false');
            const r = v.ready;
            if (v.readyState === 'loading') { connectorDd.textContent = 'Checking…'; voiceDd.textContent = 'Checking…'; }
            else if (r && r.connectorStatus === 'unknown') { connectorDd.textContent = '—'; voiceDd.textContent = '—'; }
            else if (r) {
                // replaceChildren would print a null child as text, so the optional chips are filtered out.
                connectorDd.replaceChildren(...[r.connectorLabel ?? el('span', {class: 'narrators-unset', text: r.connectorStatus === 'missing' ? 'None' : 'Unnamed connector'}),
                    r.connectorStatus === 'ready' ? null : el('span', {class: 'narration-tag is-warn narrators-voice-chip'}, el('span', {class: 'narration-dot', 'aria-hidden': 'true'}), r.connectorStatus === 'missing' ? 'Missing' : 'Not ready')].filter(Boolean));
                voiceDd.replaceChildren(...[r.providerDefault ? el('span', {class: 'narrators-unset', text: 'Provider default'}) : r.voiceId,
                    r.mapped === false && !r.providerDefault ? el('span', {class: 'narration-tag is-warn narrators-voice-chip'}, el('span', {class: 'narration-dot', 'aria-hidden': 'true'}), 'Not in voice list') : null].filter(Boolean));
            } else { connectorDd.textContent = '—'; voiceDd.textContent = '—'; }
            let note = '';
            if (v.readyState === 'error') note = v.readyError;
            else if (r && !r.previewable) note = VOICE_CODES[r.code] ?? (r.connectorStatus === 'missing' ? VOICE_CODES.no_connector : r.connectorStatus !== 'ready' ? VOICE_CODES.connector_unusable : 'Voice preview is not available for this narrator.');
            else if (r && r.providerDefault) note = 'No voice ID is saved, so the connector’s default voice is used.';
            else if (r && r.mapped === false) note = 'This voice ID is not in the connector’s voice list. The provider may refuse it or use another voice.';
            readyNote.textContent = note;
            readyNote.hidden = note === '';
            readyNote.classList.toggle('is-error', v.readyState === 'error' || (r !== null && !r.previewable));
            retry.hidden = v.readyState !== 'error';
            const why = v.block || (v.readyState === 'loading' || v.readyState === 'idle' ? 'Checking the voice connector…' : '')
                || (v.readyState === 'error' || (r && !r.previewable) ? 'Preview is not available for this narrator now.' : '') || sampleProblem();
            block.textContent = why;
            block.hidden = why === '';
            preview.disabled = v.busy || why !== '';
            preview.textContent = v.busy ? 'Generating…' : 'Preview voice';
            stop.disabled = !v.busy && v.url === null;
            section.setAttribute('aria-busy', v.busy ? 'true' : 'false');
        };
        const say = (text) => { status.textContent = text; };
        const warn = (text) => { alert.textContent = text; alert.hidden = text === ''; };
        const clearClip = () => {
            audio.pause();
            audio.removeAttribute('src');
            audio.load();
            audio.hidden = true;
            if (v.url) URL.revokeObjectURL(v.url);
            v.url = null;
            v.clipText = null;
        };
        // Ends whatever runs: the request is aborted and any answer still on its way is ignored.
        const halt = () => {
            v.gen++;
            v.controller?.abort();
            v.controller = null;
            window.clearTimeout(v.timer);
            v.busy = false;
            clearClip();
        };

        const loadReady = async () => {
            v.readyController?.abort();
            const controller = v.readyController = new AbortController();
            v.readyState = 'loading';
            v.ready = null;
            render();
            try {
                const reply = await fetch(API_ROOT + '/tts/narrator-preview?' + new URLSearchParams({playthrough_id: playthroughId, narrator_id: narratorId}),
                    {cache: 'no-store', credentials: 'same-origin', signal: controller.signal, headers: {Accept: 'application/json'}});
                const value = await reply.json().catch(() => null);
                if (controller.signal.aborted || v.gone) return;
                if (!reply.ok) {
                    const code = value && typeof value === 'object' && typeof value.code === 'string' ? value.code : '';
                    // An unknown narrator is an answer, not a failure: there is nothing saved to preview.
                    if (reply.status === 404) { v.ready = {previewable: false, code: code || 'unknown_narrator', connectorLabel: null, connectorStatus: 'unknown', voiceId: '', providerDefault: false, mapped: null}; v.readyState = 'ok'; }
                    else { v.readyState = 'error'; v.readyError = 'Voice details could not be loaded: ' + voiceError(reply.status, code); }
                } else {
                    const ready = readReadiness(value);
                    if (ready) { v.ready = ready; v.readyState = 'ok'; fillFilters(ready.presets); }
                    else { v.readyState = 'error'; v.readyError = 'The server sent voice details this page cannot read.'; }
                }
            } catch (error) {
                if (error.name === 'AbortError' || v.gone) return;
                v.readyState = 'error';
                v.readyError = 'Voice details could not be loaded: the server could not be reached.';
            }
            if (v.readyController === controller) v.readyController = null;
            render();
        };

        const play = async () => {
            if (preview.disabled || v.busy) return;
            const text = sampleText();
            const preset = chosenFilter();
            const asked = takeAsked();
            halt();
            const gen = v.gen;
            const controller = v.controller = new AbortController();
            const wasOnPreview = document.activeElement === preview;
            v.busy = true;
            warn('');
            // Stop is enabled and focused before Preview is disabled, so keyboard focus is never dropped.
            stop.disabled = false;
            if (wasOnPreview) stop.focus();
            render();
            say('Generating… this can take up to 30 seconds.');
            let timedOut = false;
            v.timer = window.setTimeout(() => { timedOut = true; controller.abort(); }, VOICE_TIMEOUT_MS);
            const fail = (message) => {
                if (gen !== v.gen || v.gone) return;
                const wasOnStop = document.activeElement === stop;
                halt();
                say('');
                warn(message);
                render();
                keepFocus(wasOnStop);
            };
            try {
                const reply = await fetch(API_ROOT + '/tts/narrator-preview', {
                    method: 'POST', cache: 'no-store', credentials: 'same-origin', signal: controller.signal,
                    headers: {'Content-Type': 'application/json', Accept: 'audio/wav, application/json', 'X-Chevo-Request': VOICE_MARKER},
                    body: JSON.stringify({playthrough_id: playthroughId, narrator_id: narratorId, text, ...(preset === null ? {} : {voice_filter_preset: preset})}),
                });
                if (gen !== v.gen) return;
                if (!reply.ok) {
                    const value = await reply.json().catch(() => null);
                    return fail(voiceError(reply.status, value && typeof value === 'object' && typeof value.code === 'string' ? value.code : ''));
                }
                const type = (reply.headers.get('Content-Type') || '').split(';')[0].trim().toLowerCase();
                if (!['audio/wav', 'audio/x-wav', 'audio/wave'].includes(type)) return fail('The server did not answer with audio this page can play.');
                const buffer = await reply.arrayBuffer();
                if (gen !== v.gen || v.gone) return;
                if (buffer.byteLength > VOICE_BYTES_MAX || !isWav(buffer)) return fail('The server did not answer with audio this page can play.');
                // A line or filter changed while it was being made is not the one that would play.
                if (takeAsked() !== asked) return fail('The sample line or filter changed while it was being made. Press Preview to hear it.');
                window.clearTimeout(v.timer);
                v.controller = null;
                v.busy = false;
                v.url = URL.createObjectURL(new Blob([buffer], {type: 'audio/wav'}));
                v.clipText = asked;
                audio.src = v.url;
                audio.hidden = false;
                render();
                say('Playing the preview. Replaying it sends nothing to the provider.');
                audio.play().catch(() => { if (gen === v.gen && v.url) say('Ready. Press play to listen.'); });
            } catch (error) {
                if (gen !== v.gen) return;
                fail(timedOut ? VOICE_STATUS[504] : error.name === 'AbortError' ? 'Stopped.' : 'The server could not be reached.');
            }
        };
        preview.addEventListener('click', () => play());
        stop.addEventListener('click', () => {
            if (stop.disabled) return;
            const wasOnStop = document.activeElement === stop;
            halt();
            warn('');
            render();
            say('Stopped.');
            keepFocus(wasOnStop);
        });
        audio.addEventListener('ended', () => { if (v.url) say('Finished. Replaying it sends nothing to the provider.'); });
        // Audio that will not decode is removed with its URL, and said so.
        audio.addEventListener('error', () => {
            if (!v.url) return;
            const wasOnStop = document.activeElement === stop;
            clearClip();
            say('');
            warn('This audio could not be played.');
            render();
            keepFocus(wasOnStop);
        });
        // The sample is not a narrator setting: its events never reach the narrator form, and Enter adds no line break.
        sample.addEventListener('keydown', (event) => { if (event.key === 'Enter' && !event.isComposing) event.preventDefault(); });
        // A different line or filter makes the clip (or the answer on its way) stale: it is removed, never played.
        const changed = (what) => {
            if (v.busy) { halt(); say('The ' + what + ' changed. Press Preview to hear it.'); }
            else if (v.url !== null && takeAsked() !== v.clipText) { clearClip(); say('The ' + what + ' changed. Press Preview to hear it.'); }
            render();
        };
        sample.addEventListener('input', () => changed('sample line'));
        filter.addEventListener('change', () => { describeFilter(); changed('voice filter'); });
        render();
        return {
            section,
            // Readiness is read once, the first time General is shown; it never calls the voice provider.
            activate: () => { if (v.loaded || v.gone) return; v.loaded = true; loadReady(); },
            sync: (reason) => {
                if (reason === v.block) return;
                v.block = reason;
                const wasOnStop = document.activeElement === stop;
                if (reason && (v.busy || v.url !== null)) { halt(); say(''); }
                render();
                keepFocus(wasOnStop);
            },
            cleanup: () => {
                if (v.gone) return;
                halt();
                v.gone = true;
                v.readyController?.abort();
            },
        };
    };

    // ---- Narrator editor (full page)
    const editor = (item, focus) => {
        const data = state.data;
        const playthroughId = data.playthroughId;
        const base0 = values(item?.settings);
        const ed = {item, conflict: false, uncertain: false, exact: null, requestId: null, requestKey: null, gen: state.gen,
            status: item?.draftStatus ?? null, targetSupported: data.targetSupported, targetId: data.targetId, checking: false};
        const fields = {}, counts = {}, tabButtons = new Map(), panels = new Map(), dots = new Map();
        const formId = 'narrators-form';
        // Only a saved, ordinary narrator has a voice to preview; a new one gets the panel after it is created.
        const voice = item ? voicePanel(playthroughId, item.id) : null;

        const text = (key) => {
            const spec = TEXTS[key];
            const id = 'narrators-f-' + key;
            counts[key] = el('span', {class: 'narration-count', id: id + '-count'});
            fields[key] = spec.rows
                ? el('textarea', {id, name: key, rows: spec.rows, 'aria-describedby': (spec.hint ? id + '-hint ' : '') + id + '-count'})
                : el('input', {id, name: key, type: 'text', autocomplete: 'off', spellcheck: key === 'voice' ? 'false' : null, required: key === 'name', 'aria-describedby': (spec.hint ? id + '-hint ' : '') + id + '-count'});
            fields[key].value = base0[key];
            return el('div', {class: 'narrators-field', 'data-field': key},
                el('label', {for: id, text: spec.label}), fields[key],
                el('div', {class: 'narrators-field-foot'}, spec.hint ? el('span', {class: 'hint', id: id + '-hint', text: spec.hint}) : el('span'), counts[key]));
        };
        const profile = {
            select: el('select', {id: 'narrators-f-profile', name: 'profile_id', 'aria-describedby': 'narrators-f-profile-hint'}),
            number: el('input', {id: 'narrators-f-profile-number', type: 'text', inputmode: 'numeric', autocomplete: 'off', spellcheck: 'false', maxlength: '10', 'aria-label': 'Profile number', 'aria-describedby': 'narrators-f-profile-hint', hidden: true}),
            hint: el('span', {class: 'hint', id: 'narrators-f-profile-hint'}),
        };
        const fillProfiles = (selected) => {
            if (state.profiles === null) {
                profile.select.hidden = true;
                profile.number.hidden = false;
                profile.number.value = selected === null ? '' : String(selected);
                profile.hint.textContent = state.profileError ? 'Profile names could not be loaded. Enter a profile number, or leave blank for the default profile.' : 'Loading profiles…';
                return;
            }
            profile.select.hidden = false;
            profile.number.hidden = true;
            const options = [el('option', {value: '', text: 'Default profile'})];
            if (selected !== null && !state.profiles.some((p) => p.id === selected)) options.push(el('option', {value: String(selected), text: 'Missing profile (' + selected + ')'}));
            for (const p of state.profiles) options.push(el('option', {value: String(p.id), text: p.label}));
            profile.select.replaceChildren(...options);
            profile.select.value = selected === null ? '' : String(selected);
            profile.hint.textContent = data.globalOnly
                ? 'Global connectors only is on, so this narrator uses the Global AI and voice connectors whatever profile is chosen here. The profile still sets its other settings.'
                : 'The AI and voice connectors this narrator uses, and its other settings.';
        };
        const switchField = (key) => {
            const id = 'narrators-f-' + key;
            fields[key] = el('input', {id, name: key, type: 'checkbox', role: 'switch'});
            fields[key].checked = base0[key] === true;
            return el('div', {class: 'narrators-switch', 'data-field': key}, fields[key], el('label', {for: id, text: SWITCHES[key].label}));
        };
        const numberField = (key) => {
            const spec = NUMBERS[key];
            const id = 'narrators-f-' + key;
            fields[key] = el('input', {id, name: key, type: 'text', inputmode: 'numeric', autocomplete: 'off', spellcheck: 'false', maxlength: '16', 'aria-describedby': id + '-hint'});
            fields[key].value = String(base0[key]);
            return el('div', {class: 'narrators-field', 'data-field': key}, el('label', {for: id, text: spec.label}), fields[key],
                el('div', {class: 'narrators-field-foot'}, el('span', {class: 'hint', id: id + '-hint', text: spec.hint + ' ' + spec.min + ' to ' + (spec.max === Number.MAX_SAFE_INTEGER ? 'any' : spec.max) + '; default ' + DEFAULTS[key] + '.'}), el('span')));
        };
        fields.book_mode = el('select', {id: 'narrators-f-book_mode', name: 'book_mode'}, BOOK_MODES.map(([value, label]) => el('option', {value, text: label})));
        fields.book_mode.value = base0.book_mode;
        fields.history = el('input', {id: 'narrators-f-history', name: 'read_all_history', type: 'checkbox', role: 'switch', 'aria-describedby': 'narrators-f-history-hint'});
        fields.history.checked = base0.read_all_history;
        const historyState = el('span', {class: 'narrators-switch-state', 'aria-hidden': 'true'});

        const readForm = () => {
            const out = {};
            for (const key of Object.keys(TEXTS)) out[key] = fields[key].value;
            if (!profile.number.hidden) {
                const raw = profile.number.value.trim();
                out.profile_id = raw === '' ? null : (/^[1-9][0-9]{0,9}$/.test(raw) && Number(raw) <= PROFILE_MAX ? Number(raw) : NaN);
            } else out.profile_id = profile.select.value === '' ? null : Number(profile.select.value);
            out.read_all_history = fields.history.checked;
            for (const key of Object.keys(SWITCHES)) out[key] = fields[key].checked;
            for (const key of Object.keys(NUMBERS)) {
                const raw = fields[key].value.trim();
                out[key] = /^[0-9]{1,16}$/.test(raw) && Number.isSafeInteger(Number(raw)) ? Number(raw) : NaN;
            }
            out.book_mode = fields.book_mode.value;
            return out;
        };
        // What a save sends: every base field, and an optional setting only when the narrator stores it, the user
        // touched it (even back to its default, which may differ from what Skyrim has), or it differs from its default,
        // so one never touched stays exactly as Skyrim has it.
        const touched = new Set();
        const payload = (v) => {
            const stored = item?.settings ?? {};
            const out = {...v};
            for (const key of OPTIONAL) {
                if (!Object.prototype.hasOwnProperty.call(stored, key) && !touched.has(key) && Object.is(out[key], DEFAULTS[key])) delete out[key];
            }
            return out;
        };
        const changedKeys = () => {
            const now = readForm();
            return Object.keys(ed.base).filter((k) => !Object.is(now[k], ed.base[k]));
        };
        const dirty = () => changedKeys().length > 0 || (item === null && ed.exact !== null);
        const errorsOf = (v) => {
            const list = [];
            if (v.name.trim() === '') list.push(['name', 'Name is required.']);
            for (const [key, spec] of Object.entries(TEXTS)) {
                if (bytes(v[key]) > LIMITS[key]) list.push([key, spec.label + ' is longer than ' + LIMITS[key] + ' bytes.']);
                if (v[key].includes('\0')) list.push([key, spec.label + ' contains a character that cannot be saved.']);
            }
            if (Number.isNaN(v.profile_id)) list.push(['profile', 'Profile must be a whole number from 1 to ' + PROFILE_MAX + ', or blank.']);
            for (const [key, spec] of Object.entries(NUMBERS)) {
                if (Number.isNaN(v[key]) || v[key] < spec.min || v[key] > spec.max) list.push([key, spec.label + ' must be a whole number from ' + spec.min + ' to ' + spec.max + '.']);
            }
            return list;
        };

        // Header, notices and tabs
        const title = el('h1', {tabindex: '-1', text: item ? (base0.name || 'Unnamed narrator') : 'New narrator'});
        const chips = el('div', {class: 'narrators-chips'});
        const save = el('button', {type: 'submit', form: formId, class: 'save-button', text: item ? 'Save' : 'Create narrator'});
        const discard = el('button', {type: 'button', text: 'Discard changes', onClick: () => discardDraft()});
        // Retire: a saved ordinary narrator only, never the built-in one; asked first, and never with unsaved edits.
        const retire = item && !item.builtIn && !item.retired
            ? el('button', {type: 'button', class: 'narrators-retire', text: 'Retire…', onClick: () => retireNarrator()}) : null;
        const notice = el('div', {class: 'narrators-notice', role: 'status', 'aria-live': 'polite', hidden: true});
        const errors = el('div', {class: 'narrators-errors', role: 'alert', tabindex: '-1', hidden: true});
        const setNotice = (kind, message, ...extra) => {
            notice.className = 'narrators-notice is-' + kind;
            notice.replaceChildren(el('span', {text: message}), ...extra.filter(Boolean));
            notice.hidden = false;
        };
        const tablist = el('div', {class: 'npc-editor-tabs narrators-tabs', role: 'tablist', 'aria-label': 'Narrator settings'});
        const selectTab = (key, {focusTab = false} = {}) => {
            for (const [k, button] of tabButtons) {
                const on = k === key;
                button.setAttribute('aria-selected', String(on));
                button.tabIndex = on ? 0 : -1;
                panels.get(k).hidden = !on;
            }
            if (voice) {
                voice.section.hidden = key !== 'general';
                if (key === 'general') voice.activate();
            }
            if (voiceLater) voiceLater.hidden = key !== 'general';
            if (focusTab) tabButtons.get(key).focus();
        };
        for (const [key, glyph, label] of TABS) {
            const dot = el('span', {class: 'npc-tab-dirty', hidden: true}, el('span', {'aria-hidden': 'true', text: ' •'}), el('span', {class: 'visually-hidden', text: ' (unsaved changes)'}));
            const button = el('button', {type: 'button', role: 'tab', id: 'narrators-tab-' + key, 'aria-controls': 'narrators-panel-' + key + (voice && key === 'general' ? ' narrators-voice' : ''), class: 'npc-editor-tab', onClick: () => selectTab(key)},
                el('span', {class: 'npc-editor-tab-icon', 'aria-hidden': 'true', text: glyph}), label, dot);
            tabButtons.set(key, button);
            dots.set(key, dot);
            tablist.append(button);
        }
        tablist.addEventListener('keydown', (event) => {
            const keys = TABS.map(([k]) => k);
            const at = keys.indexOf(document.activeElement?.id?.replace('narrators-tab-', ''));
            if (at < 0) return;
            const next = event.key === 'ArrowRight' ? (at + 1) % keys.length : event.key === 'ArrowLeft' ? (at - 1 + keys.length) % keys.length
                : event.key === 'Home' ? 0 : event.key === 'End' ? keys.length - 1 : -1;
            if (next < 0) return;
            event.preventDefault();
            selectTab(keys[next], {focusTab: true});
        });

        const general = el('section', {id: 'narrators-panel-general', role: 'tabpanel', 'aria-labelledby': 'narrators-tab-general', class: 'narrators-panel'},
            el('div', {class: 'narrators-field-grid'},
                text('name'),
                el('div', {class: 'narrators-field', 'data-field': 'profile'}, el('label', {for: 'narrators-f-profile', text: 'Profile'}), profile.select, profile.number, el('div', {class: 'narrators-field-foot'}, profile.hint)),
                text('voice')),
            el('fieldset', {class: 'narrators-history'},
                el('legend', {text: 'Shared history'}),
                el('div', {class: 'narrators-switch'}, fields.history,
                    el('label', {for: 'narrators-f-history'}, 'Read other narrators’ conversations'), historyState),
                el('p', {class: 'hint', id: 'narrators-f-history-hint', text: 'Off by default. When on, recent lines of every other narrator’s conversation in the loaded save are added to this narrator’s replies, and so are sent to the AI provider of its profile.'}),
                el('details', {class: 'narrators-disclosure'},
                    el('summary', {text: 'Exactly what is shared'}),
                    el('ul', {},
                        el('li', {text: 'Used only for replies to you and for scene comments you ask for.'}),
                        el('li', {text: 'Up to the last 32 lines of each other ordinary narrator’s conversation, from the save that is loaded.'}),
                        el('li', {text: 'Sent to the AI service of this narrator’s profile (Default profile: the server default).'}),
                        el('li', {text: 'Talking objects, welcomes, book reading and random, bored or quest comments never include it.'})))));
        const roleplay = el('section', {id: 'narrators-panel-roleplay', role: 'tabpanel', 'aria-labelledby': 'narrators-tab-roleplay', class: 'narrators-panel', hidden: true},
            text('personality'), text('background'), text('style'));
        const group = (legend, ...children) => el('fieldset', {class: 'narrators-history narrators-group'}, el('legend', {text: legend}), ...children);
        const automatic = el('section', {id: 'narrators-panel-automatic', role: 'tabpanel', 'aria-labelledby': 'narrators-tab-automatic', class: 'narrators-panel', hidden: true},
            el('p', {class: 'hint', text: 'Lines this narrator may speak without being asked. Skyrim rolls each chance; nothing here plays on its own.'}),
            group('Welcome', switchField('welcome_enabled'), numberField('welcome_cooldown')),
            group('Random scene lines', switchField('random_enabled'), el('div', {class: 'narrators-field-grid'}, numberField('random_chance'), numberField('random_cooldown'))),
            group('Bored remarks', switchField('bored_enabled'), numberField('bored_chance')),
            group('Quest comments', el('p', {class: 'hint', text: 'An eligible nearby NPC comments first; this narrator is considered only when it is selected and no NPC comments.'}),
                switchField('quest_comment_enabled'), el('div', {class: 'narrators-field-grid'}, numberField('quest_comment_chance'), numberField('quest_comment_cooldown'))));
        const books = el('section', {id: 'narrators-panel-books', role: 'tabpanel', 'aria-labelledby': 'narrators-tab-books', class: 'narrators-panel', hidden: true},
            group('Reading books aloud',
                el('div', {class: 'narrators-field', 'data-field': 'book_mode'}, el('label', {for: 'narrators-f-book_mode', text: 'After each batch'}), fields.book_mode),
                numberField('book_lines_per_batch')),
            group('Book summaries', switchField('books_only_narrator'),
                el('p', {class: 'hint', text: 'When on, the Chat key in an open book asks this narrator, not an NPC, for a private summary.'})));
        const prompts = el('section', {id: 'narrators-panel-prompts', role: 'tabpanel', 'aria-labelledby': 'narrators-tab-prompts', class: 'narrators-panel', hidden: true},
            el('p', {class: 'hint', text: 'Optional texts for this narrator’s own turns only. NPCs, talking objects and book lines never use them. A blank text adds nothing.'}),
            ...['prompt_head', 'goals', 'oghma_knowledge_tags', 'welcome_prompt', 'random_prompt', 'bored_prompt', 'quest_comment_prompt'].map(text));
        panels.set('general', general);
        panels.set('roleplay', roleplay);
        panels.set('automatic', automatic);
        panels.set('books', books);
        panels.set('prompts', prompts);
        const fieldset = el('fieldset', {class: 'narrators-fields'}, el('legend', {class: 'visually-hidden', text: 'Narrator'}), general, roleplay, automatic, books, prompts);
        const form = el('form', {id: formId, class: 'narrators-editor', novalidate: true, 'aria-labelledby': 'narrators-editor-h1'}, fieldset);
        // Outside the form, so the voice preview is never submitted, saved or counted as an unsaved change.
        // A new narrator has no saved voice yet, so it says where the preview appears instead of showing a dead panel.
        const voiceLater = voice ? null : el('p', {class: 'hint narrators-voice-later', text: 'Voice preview appears here once this narrator is created: it plays the saved voice through its profile.'});
        const foot = el('p', {class: 'narrators-foot'}, 'Optional: ', pairingLink('Live game pairing'), ' reviews these settings in a running game and approves each edit in CHIM Chat (localhost only).');
        title.id = 'narrators-editor-h1';

        // Skyrim checkpoint: ticked when the editor opens, so a save reaches the last checkpoint Skyrim reported by default.
        // Unticking keeps the save a draft. A checkpoint that changes while the page is open unticks it, so nothing is sent
        // to a checkpoint the user did not see.
        const target = {
            box: el('input', {id: 'narrators-target-use', type: 'checkbox', 'aria-describedby': 'narrators-target-hint'}),
            status: el('p', {class: 'narrators-target-status', id: 'narrators-target-status'}),
            hint: el('p', {class: 'hint', id: 'narrators-target-hint'}),
            reapply: el('button', {type: 'button', id: 'narrators-target-reapply', 'aria-describedby': 'narrators-target-status', text: 'Reapply to last checkpoint…', onClick: () => reapplyHere()}),
            reapplyNote: el('span', {class: 'hint narrators-target-note', text: 'Save or discard your edits first.'}),
        };
        target.choice = el('div', {class: 'narrators-switch narrators-target-choice'}, target.box,
            el('label', {for: 'narrators-target-use', text: 'Send to the last checkpoint Skyrim reported'}));
        target.card = el('section', {class: 'connector-card narrators-target', 'aria-labelledby': 'narrators-target-title', hidden: true},
            el('h2', {class: 'narrators-target-title', id: 'narrators-target-title', text: 'Skyrim checkpoint'}),
            target.status, target.choice, target.hint,
            el('div', {class: 'narrators-target-actions'}, target.reapply, target.reapplyNote));
        target.box.checked = ed.targetSupported && ed.targetId !== null && !(item?.retired);
        target.box.addEventListener('change', () => update());
        const sendsTarget = () => ed.targetSupported && ed.targetId !== null && target.box.checked;
        const renderTarget = (isDirty) => {
            target.card.hidden = !ed.targetSupported;
            if (!ed.targetSupported) return;
            target.status.textContent = DRAFT_TEXT[ed.status] ?? (item ? 'No change is waiting for Skyrim.' : 'Not created yet.');
            const none = ed.targetId === null;
            if (none) target.box.checked = false;
            target.choice.hidden = none;
            target.hint.textContent = none
                ? 'Skyrim has not reported a checkpoint for this playthrough yet. Saving applies the change the next time a save of this playthrough loads.'
                : 'Checked: the edit applies when Skyrim resumes from the last checkpoint it reported. Uncheck to keep it as a draft in chevo.';
            target.box.disabled = state.saving || ed.checking || ed.uncertain || ed.conflict || ed.exact !== null;
            const canReapply = item !== null && ['untargeted', 'other_branch'].includes(ed.status) && !none;
            target.reapply.textContent = ed.status === 'untargeted' ? 'Send draft to last checkpoint…' : 'Reapply to last checkpoint…';
            target.reapply.hidden = !canReapply;
            target.reapply.disabled = !canReapply || isDirty || state.saving || ed.checking || ed.uncertain || ed.conflict;
            target.reapplyNote.hidden = !canReapply || !isDirty;
        };
        const reapplyHere = () => {
            if (target.reapply.disabled) return;
            if (!window.confirm('Reapply ' + (ed.base.name || 'this narrator') + ' to the last checkpoint Skyrim reported? The saved changes apply only when Skyrim resumes from that checkpoint.')) return;
            submit({reapply: true});
        };
        fillProfiles(base0.profile_id);
        ed.base = readForm(); // as the controls read, so an untouched page is not dirty

        const update = () => {
            const changed = changedKeys();
            const isDirty = dirty();
            for (const key of Object.keys(TEXTS)) {
                const used = bytes(fields[key].value);
                counts[key].textContent = used + ' / ' + LIMITS[key];
                counts[key].classList.toggle('is-over', used > LIMITS[key]);
            }
            historyState.textContent = fields.history.checked ? 'On' : 'Off';
            for (const [key] of TABS) {
                dots.get(key).hidden = !changed.some((k) => tabOf(k) === key);
            }
            chips.replaceChildren(...[
                item ? builtInChip(item) : null,
                item ? retiredChip(item) : null,
                item ? defaultChip(item) : null,
                item && !item.retired ? statusChip({...item, draftStatus: ed.status}) : null,
                item ? null : chip('is-draft', 'Not created yet'),
                item ? draftChip({draftStatus: ed.status}) : null,
                item ? originChip(item) : null,
                item && isDirty ? chip('is-draft', 'Unsaved changes') : null,
            ].filter(Boolean));
            const locked = ed.uncertain || ed.conflict || ed.checking;
            fieldset.disabled = state.saving || ed.uncertain || ed.exact !== null || item?.retired === true;
            if (retire) retire.disabled = state.saving || isDirty || ed.checking || ed.uncertain || ed.conflict;
            renderTarget(isDirty);
            // An untouched draft can still be sent: ticking the box and saving targets it without other changes.
            const sendable = isDirty || (item !== null && ed.status === 'untargeted' && sendsTarget());
            save.disabled = state.saving || locked || (item !== null && !sendable) || item?.retired === true;
            save.textContent = ed.exact !== null ? 'Try again' : item ? 'Save' : 'Create narrator';
            discard.hidden = item !== null && !isDirty && !ed.conflict;
            discard.disabled = state.saving;
            discard.textContent = item ? 'Discard changes' : 'Cancel';
            form.setAttribute('aria-busy', state.saving ? 'true' : 'false');
            // The preview speaks the saved narrator, so it waits while the form says something else about its voice.
            voice?.sync(state.saving ? 'Wait for the save to finish.'
                : ed.uncertain || ed.exact !== null ? 'Check whether your last save went through first.'
                : ed.conflict ? 'This narrator changed somewhere else. Load the saved version to preview it.'
                : changed.includes('voice') || changed.includes('profile_id') ? 'Save to preview voice or profile changes.' : '');
        };
        const touch = (event) => { if (OPTIONAL.includes(event.target?.name)) touched.add(event.target.name); };
        form.addEventListener('input', (event) => { touch(event); update(); });
        form.addEventListener('change', (event) => { touch(event); update(); });
        form.addEventListener('submit', (event) => { event.preventDefault(); submit(); });

        const showErrors = (list) => {
            for (const control of form.querySelectorAll('[aria-invalid]')) control.removeAttribute('aria-invalid');
            if (list.length === 0) { errors.hidden = true; errors.replaceChildren(); return; }
            errors.replaceChildren(el('strong', {text: 'Not saved. Fix the following:'}), el('ul', {}, list.map(([, message]) => el('li', {text: message}))));
            errors.hidden = false;
            for (const [key] of list) (key === 'profile' ? (profile.number.hidden ? profile.select : profile.number) : fields[key]).setAttribute('aria-invalid', 'true');
            selectTab(tabOf(list[0][0]));
            errors.focus();
        };
        const discardDraft = () => {
            if (item === null) { navigate(href({playthrough: playthroughId})); return; }
            if (dirty() && !window.confirm('Discard your unsaved changes to ' + (ed.base.name || 'this narrator') + '?')) return;
            page.release?.();
            route({focus: true});
        };
        // Checks what the server holds after an unknown outcome, without losing the draft.
        const checkAgain = async () => {
            const gen = state.gen;
            setNotice('info', 'Checking what was saved…');
            try {
                const fresh = readList(await api('/narrators?' + new URLSearchParams({playthrough_id: playthroughId})), playthroughId);
                if (gen !== state.gen || page?.kind !== 'editor') return;
                state.data = fresh;
                ed.uncertain = false;
                takeTarget(fresh);
                if (item === null) {
                    // A create is retried exactly, with the same request ID, so the server makes at most one narrator.
                    setNotice('info', 'Choose Try again to finish creating this narrator. It is sent exactly as before, so it cannot be created twice.');
                } else {
                    const now = fresh.items.find((n) => n.id === item.id);
                    const sent = ed.lastSent;
                    if (!now) { ed.conflict = true; setNotice('error', 'This narrator no longer exists. Your edits are still shown, but cannot be saved.'); }
                    else if (now.revision === item.revision) { ed.status = now.draftStatus; setNotice('info', 'Not saved. Your edits are still here; choose Save again.'); }
                    else if (sent && Object.keys(sent).every((k) => Object.is(values(now.settings)[k], typeof sent[k] === 'string' ? sent[k].replace(/^[ \x09-\x0B\x0D]+|[ \x09-\x0B\x0D]+$/g, '') : sent[k]))) {
                        // The save went through: show the stored narrator at its new revision.
                        editor(now, false);
                        page.flash('ok', 'Saved in chevo.');
                        return;
                    } else {
                        ed.conflict = true;
                        setNotice('error', 'This narrator changed somewhere else. Your edits are still here. ', reloadButton());
                    }
                }
            } catch (error) {
                if (gen !== state.gen) return;
                setNotice('error', 'Still could not check: ' + explain(error) + ' ', el('button', {type: 'button', text: 'Check again', onClick: checkAgain}));
            }
            update();
        };
        // A different reported checkpoint is never inherited by a ticked box: the user chooses again.
        const takeTarget = (fresh) => {
            if (fresh.targetId !== ed.targetId || !fresh.targetSupported) target.box.checked = false;
            ed.targetSupported = fresh.targetSupported;
            ed.targetId = fresh.targetId;
        };
        // Re-reads the target and this narrator's draft status after a branch refusal, keeping the edits.
        const refreshTarget = async (kind, message, ...extra) => {
            const gen = state.gen;
            ed.checking = true;
            setNotice(kind, message);
            update();
            try {
                const fresh = readList(await api('/narrators?' + new URLSearchParams({playthrough_id: playthroughId})), playthroughId);
                if (gen !== state.gen || page?.kind !== 'editor') return;
                state.data = fresh;
                takeTarget(fresh);
                const now = item ? fresh.items.find((n) => n.id === item.id) : null;
                if (item && !now) { ed.conflict = true; setNotice('error', 'This narrator no longer exists. Your edits are still shown, but cannot be saved.'); }
                else if (item && now.revision !== item.revision) { ed.conflict = true; setNotice('error', 'This narrator changed somewhere else. Your edits are still here. ', reloadButton()); }
                else {
                    if (now) ed.status = now.draftStatus;
                    setNotice(kind, message, ...extra.map((make) => make()));
                }
            } catch (error) {
                if (gen !== state.gen) return;
                setNotice('error', message + ' The checkpoint could not be checked: ' + explain(error) + ' ',
                    el('button', {type: 'button', text: 'Check again', onClick: () => refreshTarget(kind, message, ...extra)}));
            } finally {
                ed.checking = false;
                if (gen === state.gen && page?.kind === 'editor') update();
            }
        };
        const checkStatusButton = () => el('button', {type: 'button', text: 'Check status', onClick: () => refreshTarget('info', 'Status checked. Your edits are still here.', checkStatusButton)});
        const moveButton = () => (item !== null && ed.targetId !== null && ed.status !== 'awaiting_ack')
            ? el('button', {type: 'button', text: 'Send to last checkpoint instead…', onClick: () => {
                if (ed.conflict || ed.checking || state.saving) return;
                if (!window.confirm('Send ' + (readForm().name.trim() || 'this narrator') + ', with your edits, to the last checkpoint Skyrim reported instead? The other checkpoint no longer gets this change.')) return;
                submit({reapply: true});
            }})
            : null;
        const reloadButton = () => el('button', {type: 'button', text: 'Load saved version', onClick: () => {
            if (!window.confirm('Load the saved version and discard your edits?')) return;
            page.release?.();
            ed.base = readForm();
            route({focus: true});
        }});
        // reapply: only for an existing narrator and an observed target, always after a confirm in the caller.
        const submit = async ({reapply = false} = {}) => {
            if (state.saving || ed.uncertain || ed.conflict || ed.checking) return;
            if (reapply && (item === null || ed.targetId === null || !ed.targetSupported)) return;
            let body;
            if (ed.exact !== null) body = ed.exact;
            else {
                const v = readForm();
                const problems = errorsOf(v);
                showErrors(problems);
                if (problems.length) return;
                if (item === null) {
                    // One request ID per exact draft: an identical retry repeats it, any change makes a new one.
                    const key = JSON.stringify(payload(v));
                    if (ed.requestKey !== key) { ed.requestId = uuid(); ed.requestKey = key; }
                    body = {playthrough_id: playthroughId, narrator_id: null, expected_revision: null, settings: payload(v), request_id: ed.requestId};
                } else body = {playthrough_id: playthroughId, narrator_id: item.id, expected_revision: item.revision, settings: payload(v)};
                if (reapply) { body.target_id = ed.targetId; body.reapply = true; }
                else if (sendsTarget()) body.target_id = ed.targetId;
            }
            const targeted = typeof body.target_id === 'string';
            ed.lastSent = body.settings;
            const gen = state.gen;
            state.saving = true;
            update();
            setNotice('info', reapply ? 'Reapplying…' : item ? 'Saving…' : 'Creating…');
            try {
                const answer = await api('/narrators', {body});
                const saved = readItem(answer.item);
                if (!saved) throw Object.assign(new Error('The server sent an answer this page cannot read.'), {unknown: true});
                saved.origin ??= item?.origin ?? (item === null ? 'created' : null);
                saved.builtIn ||= item?.builtIn === true;
                // The POST answer has no draft status; a branch-aware server just staged this one.
                if (ed.targetSupported && targeted) saved.draftStatus = 'pending';
                else if (ed.targetSupported) saved.draftStatus = ed.targetId === null ? 'next_load' : 'untargeted';
                state.saving = false;
                if (state.data?.playthroughId === playthroughId) {
                    const at = state.data.items.findIndex((n) => n.id === saved.id);
                    if (at >= 0) state.data.items[at] = saved; else state.data.items.push(saved);
                }
                // The page was left while saving: the result is kept for the list but not shown on another page.
                if (gen !== state.gen) { announce('Saved ' + (values(saved.settings).name || 'narrator') + ' in chevo.'); return; }
                const url = href({playthrough: playthroughId, entity: saved.id});
                if (item === null) history.replaceState(null, '', url);
                editor(saved, false);
                const verb = reapply ? 'Reapplied' : item ? 'Saved' : 'Created';
                let message = verb + ' in chevo as a draft. Skyrim does not get it until you send it to a checkpoint.';
                if (!ed.targetSupported || saved.draftStatus === 'next_load') message = verb + '. Skyrim applies it the next time a save of this playthrough loads.';
                else if (targeted) message = verb + ' in chevo and sent to the last checkpoint Skyrim reported. Skyrim gets it when it continues from there.';
                page.flash?.('ok', message);
            } catch (error) {
                state.saving = false;
                if (gen !== state.gen) return;
                if (error.unknown) {
                    ed.uncertain = true;
                    if (item === null) ed.exact = body;
                    setNotice('error', 'Not sure whether this was saved: ' + explain(error) + ' Check before saving again. ', el('button', {type: 'button', text: 'Check again', onClick: checkAgain}));
                } else if (error.status === 409 && BRANCH_CODES.includes(error.code)) {
                    // A branch refusal is not a stale edit: the draft stays editable, and the target is re-read.
                    ed.exact = null;
                    const sentence = 'Not saved: ' + explain(error) + ' Your edits are still here.';
                    if (error.code === 'stale_target') refreshTarget('error', sentence + ' Check the checkpoint, then save again.');
                    else if (error.code === 'different_target') refreshTarget('error', sentence + ' ', moveButton);
                    else if (error.code === 'awaiting_ack') refreshTarget('error', sentence + ' Save again after Skyrim confirms it. ', checkStatusButton);
                    else refreshTarget('error', sentence);
                } else if (error.status === 409 && error.code !== 'narrator_limit' && item) {
                    ed.conflict = true;
                    setNotice('error', 'Not saved: ' + explain(error) + ' Your edits are still here. ', reloadButton());
                } else if (error.status === 404) {
                    ed.conflict = true;
                    setNotice('error', 'Not saved: ' + explain(error));
                } else {
                    ed.exact = null;
                    if (error.code === 'request_conflict') ed.requestKey = null;
                    setNotice('error', 'Not saved: ' + explain(error) + ' Your edits are still here.');
                }
                notice.setAttribute('tabindex', '-1');
                notice.focus();
            } finally {
                if (gen === state.gen && page?.kind === 'editor') update();
            }
        };

        const retireNarrator = async () => {
            if (!retire || retire.disabled || state.saving) return;
            if (!window.confirm('Retire ' + (ed.base.name || 'this narrator') + '? It is hidden here, and the next load of this playthrough leaves it out. Older saves keep it, and its conversation stays stored.')) return;
            const gen = state.gen;
            state.saving = true;
            update();
            setNotice('info', 'Retiring…');
            try {
                await api('/narrators', {body: {playthrough_id: playthroughId, narrator_id: item.id, expected_revision: item.revision, action: 'retire'}});
                state.saving = false;
                if (gen !== state.gen) return;
                announce('Retired ' + (ed.base.name || 'the narrator') + '.');
                page.release?.();
                navigate(href({playthrough: playthroughId}));
            } catch (error) {
                state.saving = false;
                if (gen !== state.gen) return;
                setNotice('error', 'Not retired: ' + explain(error));
                update();
            }
        };
        const head = el('header', {class: 'page-heading narrators-editor-head'},
            el('div', {class: 'narrators-editor-title'}, title, chips),
            el('div', {class: 'narrators-editor-actions'}, retire, discard, save));
        show('editor', item ? (base0.name || 'Unnamed narrator') : 'New narrator', [
            crumbs(item ? (base0.name || 'Unnamed narrator') : 'New narrator'), head, notice, errors, target.card, tablist, form, voice?.section, voiceLater, foot,
        ].filter(Boolean), {
            focus,
            dirty,
            profilesChanged: () => {
                const chosen = readForm().profile_id;
                fillProfiles(Number.isNaN(chosen) ? ed.base.profile_id : chosen);
                if (!dirty()) ed.base = readForm();
                update();
            },
            release: () => { ed.base = readForm(); ed.exact = null; },
            cleanup: () => voice?.cleanup(),
        });
        page.flash = (kind, message) => { setNotice(kind, message); notice.setAttribute('tabindex', '-1'); notice.focus(); };
        if (item?.retired) setNotice('info', 'This narrator is retired: Skyrim leaves it out from the next load on, and it is shown here read-only. Loading an older save that still has it shows it again.');
        selectTab('general');
        update();
        if (focus && item === null) fields.name.focus();
    };

    route();
    loadProfiles();
})();
