/**
 * CHIM Diaries: one NPC's entries at a time, newest first under their Tamrielic date, from three sources (asked for by
 * the player, automatic after a wait or sleep when enabled, and read-only Background Life entries), laid out like
 * Background Life History. The diarist is a toolbar select of the NPCs who have written; "Find another NPC…" opens a
 * search popup for NPCs who have not written yet. Asking for an entry keeps
 * the same preview, explicit consent, send and cancel-by-operation-ID steps (api/v1/diary, RequestedDiaries), in a second
 * popup. Entry and line text is always set as text, never as HTML.
 */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const mount = document.querySelector('[data-requested-diary]');
    if (!mount) return;
    const find = name => mount.querySelector(`[data-rd-${name}]`);
    const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
    const FINGERPRINT = /^[0-9a-f]{64}$/;
    const validCharacter = value => /^[1-9][0-9]{0,9}$/.test(value) && Number(value) <= 2147483647;
    const positive = value => Number.isSafeInteger(value) && value > 0;
    const {uiBase, apiRoot, authorSource, playthroughId, sessionId} = mount.dataset;
    // Automatic after_wait/after_sleep entries are asked for only when the shell grants them (ServerBuild::TIME_SKIP_NEARBY).
    const includeAutomatic = mount.dataset.includeAutomatic === '1';
    // Where an entry came from: the tag it shows and the filter it belongs to.
    const SOURCES = {
        requested: {label: 'Asked by you', filter: 'requested'},
        after_wait: {label: 'After a wait', filter: 'automatic'},
        after_sleep: {label: 'After sleep', filter: 'automatic'},
        background_life: {label: 'Background Life', filter: 'background_life'},
    };
    const FILTERS = [['all', 'All entries'], ['requested', 'Asked by you'], ['automatic', 'Waits and sleep'], ['background_life', 'Background Life']];
    // The diarist select's option that opens the NPC search popup instead of choosing a diarist.
    const FIND_OTHER = 'find';
    const SEARCH_PAGE = 20;

    const status = find('status'), alertBox = find('alert');
    const book = find('book'), askButton = find('ask'), pickButton = find('pick'), title = find('title');
    const sub = find('sub'), filterSelect = find('filter');
    const entriesBody = find('entries'), refreshButton = find('refresh'), bglLink = find('bgl-link');
    const picker = find('picker'), searchForm = find('search'), query = find('query'), pickerList = find('picker-list');
    const asker = find('asker'), askTitle = find('ask-title');
    const requestPanel = find('request-panel'), requestBody = find('request');

    /** Builds an element; string and number children become text nodes, so no value is ever parsed as HTML. */
    const el = (tag, attributes = {}, ...children) => {
        const node = document.createElement(tag);
        for (const [key, value] of Object.entries(attributes)) {
            if (value === false || value === null || value === undefined) continue;
            if (key === 'text') node.textContent = String(value);
            else if (key.startsWith('on')) node.addEventListener(key.slice(2), value);
            else node.setAttribute(key, value === true ? '' : String(value));
        }
        for (const child of children.flat()) {
            if (child === null || child === undefined || child === false) continue;
            node.append(child instanceof Node ? child : document.createTextNode(String(child)));
        }
        return node;
    };
    const announce = message => { status.textContent = message; };
    const showAlert = message => { alertBox.replaceChildren(...(message ? [el('p', {class: 'error', text: message})] : [])); };
    const focus = node => { if (node) node.focus({preventScroll: false}); };
    const localTime = iso => {
        const date = iso ? new Date(iso) : null;
        return date && !Number.isNaN(date.getTime())
            ? el('time', {datetime: iso, title: 'Local time'}, date.toLocaleString(undefined, {dateStyle: 'medium', timeStyle: 'short'})) : 'time unknown';
    };
    // crypto.randomUUID needs a secure context; localhost is one, the fallback covers other local names.
    const operationId = () => {
        if (typeof crypto.randomUUID === 'function') return crypto.randomUUID();
        const bytes = crypto.getRandomValues(new Uint8Array(16));
        bytes[6] = (bytes[6] & 0x0f) | 0x40;
        bytes[8] = (bytes[8] & 0x3f) | 0x80;
        const hex = [...bytes].map(byte => byte.toString(16).padStart(2, '0')).join('');
        return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20)}`;
    };

    const state = {
        character: null, name: '', preview: null,
        // idle | ready | previewing | preview | sending | done | failed | unknown | reload
        phase: 'idle',
        operation: null, cancelState: null, failure: null, result: null,
        entriesLoaded: false, previewRead: 0, entriesRead: 0,
        // The chosen NPC's book: the entries read so far, whether older ones exist, and the source filter.
        book: {entries: [], more: false, filter: 'all'},
        diarists: [], diaristsLoaded: false, diaristsRead: 0, searchRead: 0,
    };
    const locked = () => ['sending', 'unknown', 'reload'].includes(state.phase);

    if (!UUID.test(playthroughId || '') || !UUID.test(sessionId || '')) {
        showAlert('The page did not receive the active playthrough. Reload the page.');
        return;
    }

    // ---- Diary API ----
    const UNKNOWN_CODES = new Set(['network', 'unknown_answer', 'unavailable']);
    const call = async (route, body) => {
        let response;
        try {
            response = await fetch(`${apiRoot}/diary/${route}`, {
                method: 'POST', cache: 'no-store', credentials: 'same-origin',
                headers: {'Content-Type': 'application/json', Accept: 'application/json', 'X-Chim-Request': 'requested-diary'},
                body: JSON.stringify(body),
            });
        } catch {
            throw Object.assign(new Error('No answer from the server.'), {code: 'network'});
        }
        const data = await response.json().catch(() => null);
        if (response.ok && data && typeof data === 'object' && !Array.isArray(data)) return data;
        const code = data && typeof data.code === 'string' ? data.code : 'unknown_answer';
        const message = data && typeof data.error === 'string' ? data.error : `The server answered ${response.status} without a diary answer.`;
        throw Object.assign(new Error(message), {code, status: response.status});
    };
    const scope = () => ({playthrough_id: playthroughId, session_id: sessionId, character_id: state.character});
    const loadScope = () => (includeAutomatic ? {playthrough_id: playthroughId, session_id: sessionId, include_automatic: true}
        : {playthrough_id: playthroughId, session_id: sessionId});
    const validEntry = entry => entry && typeof entry === 'object' && positive(entry.id) && typeof entry.text === 'string';
    const validBookEntry = entry => validEntry(entry) && Object.hasOwn(SOURCES, entry.provenance) && typeof entry.game_date === 'string';
    const validDiarist = item => item && positive(item.character_id) && typeof item.name === 'string' && positive(item.entries)
        && typeof item.latest_date === 'string';

    // ---- The book's head: the diarist, ‹ ›, the Ask button, and the controls a running request locks ----
    const firstName = () => (state.name || '').split(/\s+/)[0] || 'this NPC';
    const setAuthorControls = () => {
        pickButton.disabled = locked() || !state.diaristsLoaded;
        askButton.hidden = state.character === null;
        refreshButton.disabled = state.character === null || state.phase === 'reload';
    };
    const lookupName = async character => {
        try {
            const response = await fetch(`${authorSource}/${character}`, {cache: 'no-store', credentials: 'same-origin', headers: {Accept: 'application/json'}});
            const data = await response.json().catch(() => null);
            const npc = data && (data.item ?? data);
            if (response.ok && npc && npc.character_id === character && typeof npc.canonical_name === 'string' && state.character === character && !state.name) {
                state.name = npc.canonical_name;
                renderCurrent();
            }
        } catch { /* The name is cosmetic; the preview names the author. */ }
    };

    const authorLabel = () => state.name ? `${state.name} (#${state.character})` : `NPC #${state.character}`;
    // The author's name in already rendered text; renderCurrent refreshes it when the name arrives later.
    const authorName = () => el('span', {'data-rd-name': ''}, state.name || `NPC #${state.character}`);
    const renderCurrent = () => {
        if (state.character === null) {
            title.textContent = 'Diaries';
        } else {
            title.textContent = state.name ? `${state.name}’s diary` : `Diary of NPC #${state.character}`;
            for (const node of mount.querySelectorAll('[data-rd-name]')) node.textContent = state.name || `NPC #${state.character}`;
        }
        askButton.textContent = state.character === null ? 'Ask for an entry' : `Ask ${firstName()} to write`;
        askTitle.textContent = state.character === null ? 'Ask for an entry' : `Ask ${firstName()} to write an entry`;
        const link = new URL(bglLink.getAttribute('href'), window.location.href);
        if (state.character === null) link.searchParams.delete('character');
        else link.searchParams.set('character', String(state.character));
        bglLink.setAttribute('href', link.pathname + link.search);
        renderDiaristSelect();
        setAuthorControls();
    };
    // The diarist select: everyone who has written, most recent first, plus the chosen NPC when it has not written yet.
    const renderDiaristSelect = () => {
        const options = state.diarists.map(item => el('option', {value: String(item.character_id)}, `${item.name} (${item.entries})`));
        if (state.character !== null && !state.diarists.some(item => item.character_id === state.character)) {
            options.unshift(el('option', {value: String(state.character)}, state.name || `NPC #${state.character}`));
        }
        if (state.character === null) options.unshift(el('option', {value: ''}, state.diaristsLoaded ? 'Choose an NPC' : 'Loading diarists…'));
        options.push(el('option', {value: FIND_OTHER}, 'Find another NPC…'));
        pickButton.replaceChildren(...options);
        pickButton.value = state.character === null ? '' : String(state.character);
    };

    const chooseAuthor = (character, name = '', {updateUrl = true} = {}) => {
        if (locked()) return;
        state.character = character;
        state.name = name || state.diarists.find(item => item.character_id === character)?.name || '';
        state.preview = null;
        state.failure = null;
        state.result = null;
        state.phase = 'ready';
        state.entriesLoaded = false;
        state.book = {entries: [], more: false, filter: 'all'};
        state.previewRead++;
        showAlert('');
        if (updateUrl) {
            const url = new URL(window.location.href);
            url.searchParams.set('character', String(character));
            window.history.replaceState(window.history.state, '', url.pathname + url.search + url.hash);
        }
        renderCurrent();
        renderRequest();
        loadEntries();
        if (!state.name) lookupName(character);
        announce(`Showing the diary of ${authorLabel()}.`);
    };

    // ---- Preview and send ----
    const button = (label, onclick, kind = 'secondary-button', extra = {}) => el('button', {type: 'button', class: kind, onclick, ...extra}, label);
    const previewButton = (label = 'Preview what will be sent') => button(label, () => runPreview(), 'btn-secondary');
    // The connector named by the preview: its connector_label (or "the chosen connector" when blank), followed by the optional
    // sanitized connector_host so consent names the destination even when a label outlives an endpoint move. Text only.
    const nonBlank = value => typeof value === 'string' && value.trim() !== '' ? value.trim() : null;
    const connectorName = preview => {
        const name = nonBlank(preview.connector_label) ?? 'the chosen connector';
        const host = nonBlank(preview.connector_host);
        return host ? `${name} (${host})` : name;
    };
    const lines = count => `${count} line${count === 1 ? '' : 's'}`;

    const renderSources = preview => {
        const sources = preview.sources;
        const profile = el('details', {class: 'rd-profile', open: true},
            el('summary', {}, 'Character profile sent to the provider'),
            el('pre', {class: 'rd-profile-context bgl-text', text: preview.profile_context}));
        const facts = el('dl', {class: 'rd-facts'},
            el('dt', {}, 'Diary connector'), el('dd', {}, connectorName(preview)),
            el('dt', {}, 'Lines'), el('dd', {}, String(sources.length)));
        const list = el('ol', {class: 'rd-sources'}, sources.map(source => el('li', {class: 'bgl-text', text: source.context_line})));
        const region = el('div', {class: 'rd-sources-region', tabindex: '0', role: 'region', 'aria-label': `The ${lines(sources.length)} that would be sent`}, list);
        return [facts, profile, sources.length ? region : null];
    };

    const renderRequest = () => {
        requestPanel.setAttribute('aria-busy', String(['previewing', 'sending'].includes(state.phase)));
        const nodes = [];
        const preview = state.preview;
        switch (state.phase) {
            case 'idle':
                nodes.push(el('p', {class: 'activity-empty'}, 'Choose an NPC first.'));
                break;
            case 'ready':
                nodes.push(el('p', {}, 'See the exact character profile, lines and Diary Connector first. Previewing contacts no provider.'), previewButton());
                break;
            case 'previewing':
                nodes.push(el('p', {}, 'Reading the lines…'));
                break;
            case 'preview': {
                nodes.push(el('h4', {tabindex: '-1', 'data-rd-focus': ''}, `Preview for ${preview.name}`), ...renderSources(preview));
                if (validEntry(preview.entry)) {
                    nodes.push(el('p', {}, 'An entry already exists for exactly these lines. New dialogue is needed before another one.'),
                        entryCard(preview.entry, 'h5'), button('Preview again', () => runPreview()));
                } else if (preview.sources.length === 0) {
                    nodes.push(el('p', {class: 'activity-empty'}, `${preview.name} has not been part of any played dialogue that a diary may use yet.`),
                        button('Preview again', () => runPreview()));
                } else {
                    const count = preview.sources.length;
                    const send = el('button', {type: 'button', class: 'save-button', disabled: true}, `Send profile and ${lines(count)} to ${connectorName(preview)}`);
                    const consent = el('input', {type: 'checkbox', id: 'rd-consent'});
                    consent.addEventListener('change', () => { send.disabled = !consent.checked; });
                    send.addEventListener('click', () => { if (consent.checked) runSend(); });
                    nodes.push(el('div', {class: 'rd-consent'}, consent,
                        el('label', {for: 'rd-consent'}, `Send this character profile and these ${lines(count)}, exactly as shown, to ${connectorName(preview)} so that ${preview.name} writes one diary entry. Its provider receives them.`)),
                        el('div', {class: 'bgl-history-toolbar'}, send, button('Preview again', () => runPreview())));
                }
                break;
            }
            case 'sending': {
                // A disabled Cancel cannot hold focus, so the waiting message takes it instead.
                const cancelling = state.cancelState === 'pending';
                const cancelOff = cancelling || ['cancelled', 'already_written'].includes(state.cancelState);
                const message = {
                    pending: 'Cancelling…',
                    cancelled: 'Cancel recorded. Waiting for the request to stop; nothing will be kept.',
                    already_written: 'The entry was written before the cancel arrived.',
                    unknown: 'The cancel got no answer. Still waiting for the request.',
                }[state.cancelState] ?? `Waiting for ${connectorName(preview)} to write the entry of ${preview.name}. Leaving the page does not stop it; use Cancel.`;
                nodes.push(el('p', {tabindex: '-1', class: state.cancelState === 'unknown' ? 'error' : null, 'data-rd-focus': cancelOff}, message),
                    button(cancelling ? 'Cancelling…' : 'Cancel request', () => runCancel(), 'delete-button', {disabled: cancelOff, 'data-rd-focus': !cancelOff}));
                break;
            }
            case 'done': {
                const {entry, created} = state.result;
                nodes.push(entryCard(entry, 'h4', created ? `New entry of ${preview.name}` : `Entry already written for these lines`),
                    button('Preview again', () => runPreview()));
                break;
            }
            case 'failed': {
                // The failure is announced here only, next to the way forward.
                const {code, message, action} = state.failure;
                nodes.push(el('p', {class: 'error', role: 'alert'}, message));
                if (action === 'retry') nodes.push(button(code === 'provider_failed' ? 'Try again (preview first)' : 'Preview again', () => runPreview(), 'btn-secondary', {'data-rd-focus': ''}));
                else if (action === 'profiles') nodes.push(el('div', {class: 'bgl-history-toolbar'},
                    el('a', {href: `${uiBase}/entity/profile`, class: 'button', 'data-rd-focus': ''}, 'Open profiles'),
                    button('Preview again', () => runPreview())));
                else if (action === 'author') nodes.push(el('p', {tabindex: '-1', 'data-rd-focus': ''}, 'Choose another NPC.'));
                break;
            }
            case 'unknown': {
                const cancelOff = state.cancelState === 'pending' || ['cancelled', 'already_written'].includes(state.cancelState);
                nodes.push(el('p', {class: 'error', role: 'alert'}, {
                    cancelled: 'Cancelled; nothing is kept. Refresh the entries to continue.',
                    already_written: 'The entry was written. Refresh the entries to see it.',
                }[state.cancelState] ?? 'No answer came back, so the request may still be running or may have written an entry. Refresh the entries before asking again, or cancel it.'),
                    el('div', {class: 'bgl-history-toolbar'},
                        button('Refresh entries', () => loadEntries({unlock: true}), 'btn-secondary', {'data-rd-focus': ''}),
                        button(state.cancelState === 'pending' ? 'Cancelling…' : 'Cancel request', () => runCancel(), 'delete-button', {disabled: cancelOff})));
                break;
            }
            case 'reload':
                nodes.push(el('p', {class: 'error', role: 'alert'}, state.failure?.message ?? 'This game is no longer the one loaded.'),
                    el('a', {href: window.location.href, class: 'button', 'data-rd-focus': ''}, 'Reload the page'));
                break;
        }
        requestBody.replaceChildren(...nodes.flat().filter(Boolean));
        // A failure, an unknown outcome or a lost load needs the player's attention, so the popup reopens to show it.
        if (['failed', 'unknown', 'reload'].includes(state.phase) && !asker.open) asker.showModal();
        setAuthorControls();
        renderWriting();
    };
    const focusRequest = () => focus(requestBody.querySelector('[data-rd-focus]:not(:disabled)'));

    // Next step after a refusal; the message itself is the server's fixed text.
    const NEXT = {
        consent_required: 'retry', stale_source: 'retry', operation_reused: 'retry', stale_load: 'retry', busy: 'retry',
        cancelled: 'retry', provider_failed: 'retry', no_sources: 'retry', invalid_input: 'retry',
        no_diary_connector: 'profiles', connector_unusable: 'profiles', unknown_character: 'author',
    };
    const fail = (error, during) => {
        if (error.code === 'no_loaded_game') {
            state.phase = 'reload';
            state.failure = {code: error.code, message: error.message, action: 'reload'};
        } else if (during === 'send' && UNKNOWN_CODES.has(error.code)) {
            state.phase = 'unknown';
        } else {
            state.phase = 'failed';
            state.failure = {code: error.code, message: error.code === 'network' ? 'No answer from the server. Check that CHIM is running, then preview again.' : error.message, action: NEXT[error.code] ?? 'retry'};
        }
        renderRequest();
        focusRequest();
    };

    const runPreview = async () => {
        if (locked() || state.character === null) return;
        const read = ++state.previewRead;
        state.phase = 'previewing';
        state.preview = null;
        state.failure = null;
        state.result = null;
        state.operation = null;
        state.cancelState = null;
        showAlert('');
        announce('Reading the lines that would be sent…');
        renderRequest();
        try {
            const data = await call('preview', scope());
            if (read !== state.previewRead) return;
            if (data.type !== 'diary.preview' || data.character_id !== state.character || data.playthrough_id !== playthroughId
                || !FINGERPRINT.test(data.source_fingerprint) || !positive(data.connector_id) || typeof data.name !== 'string'
                || typeof data.profile_context !== 'string'
                || !Array.isArray(data.sources) || data.sources.some(source => !source || !positive(source.event_id)
                    || typeof source.text !== 'string' || typeof source.context_line !== 'string')) {
                throw Object.assign(new Error('The server returned an invalid preview.'), {code: 'unknown_answer'});
            }
            state.preview = data;
            state.name = data.name;
            state.phase = 'preview';
            renderCurrent();
            renderRequest();
            announce(validEntry(data.entry) ? 'An entry already exists for these lines.'
                : data.sources.length === 0 ? 'Nothing to send yet.' : `Preview ready: ${lines(data.sources.length)} for ${connectorName(data)}.`);
            focusRequest();
        } catch (error) {
            if (read !== state.previewRead) return;
            announce('');
            fail(error, 'preview');
        }
    };

    const runSend = async () => {
        const preview = state.preview;
        if (locked() || state.phase !== 'preview' || !preview) return;
        state.operation = operationId();
        state.cancelState = null;
        state.phase = 'sending';
        showAlert('');
        announce(`Sending the character profile and ${lines(preview.sources.length)} to ${connectorName(preview)}…`);
        renderRequest();
        focusRequest();
        try {
            const data = await call('request', {...scope(), source_fingerprint: preview.source_fingerprint, operation_id: state.operation, consent: true});
            if (data.type !== 'diary.entry' || typeof data.created !== 'boolean' || !validEntry(data.entry)) {
                throw Object.assign(new Error('The server returned an invalid answer.'), {code: 'unknown_answer'});
            }
            state.result = {entry: data.entry, created: data.created};
            state.phase = 'done';
            announce(data.created ? `${preview.name} wrote a new diary entry.` : 'An entry was already written for these lines; no provider call was made.');
            renderRequest();
            // The new entry appears at the top of the book, so the popup closes when it is still open.
            if (asker.open) asker.close();
            loadEntries({quiet: true});
            if (data.created) loadDiarists();
        } catch (error) {
            fail(error, 'send');
        }
    };

    const runCancel = async () => {
        const operation = state.operation;
        if (!operation || state.cancelState === 'pending') return;
        state.cancelState = 'pending';
        announce('Cancelling the diary request…');
        renderRequest();
        focusRequest();
        try {
            const data = await call('cancel', {operation_id: operation});
            if (operation !== state.operation) return;
            state.cancelState = data.state === 'already_written' ? 'already_written' : data.state === 'cancelled' ? 'cancelled' : 'unknown';
            announce(state.cancelState === 'cancelled' ? 'Cancelled. Nothing will be kept.'
                : state.cancelState === 'already_written' ? 'The entry was written before the cancel arrived.' : 'The cancel answer was not understood.');
        } catch (error) {
            if (operation !== state.operation) return;
            state.cancelState = 'unknown';
            announce(`The cancel failed: ${error.message}`);
        }
        if (['sending', 'unknown'].includes(state.phase)) {
            renderRequest();
            focusRequest();
        }
    };

    // ---- The diary book ----
    // A running request shows as the newest entry being written, with Cancel; the popup holds the full detail.
    const renderWriting = () => {
        mount.querySelector('[data-rd-writing]')?.remove();
        if (!['sending', 'unknown'].includes(state.phase) || !state.preview) return;
        const cancelOff = state.cancelState === 'pending' || ['cancelled', 'already_written'].includes(state.cancelState);
        const text = state.phase === 'sending' ? `${firstName()} is writing…` : 'No answer came back for the last request.';
        const writing = el('section', {class: 'rd-day rd-writing', 'data-rd-writing': ''},
            el('div', {class: 'rd-entry'},
                el('div', {class: 'rd-meta'}, el('span', {class: 'rd-src', 'data-source': 'requested'}, 'Asked by you')),
                el('p', {class: 'rd-writing-text'}, el('span', {class: 'rd-quill', 'aria-hidden': 'true'}, '✒'), ' ', text, ' ',
                    el('button', {type: 'button', class: 'rd-link', onclick: () => openAsker()}, 'Details'), ' ',
                    el('button', {type: 'button', class: 'rd-link', disabled: cancelOff, onclick: () => runCancel()},
                        state.cancelState === 'pending' ? 'Cancelling…' : 'Cancel'))));
        const list = entriesBody.querySelector('.rd-list');
        if (list) list.prepend(writing);
        else entriesBody.prepend(el('div', {class: 'rd-list', 'data-rd-writing': ''}, writing));
    };
    // An entry splits into paragraphs at blank lines; each paragraph is set as text.
    const entryText = text => text.split(/\n\s*\n/).map(part => part.trim()).filter(Boolean).map(part => el('p', {text: part}));
    const entryNode = entry => el('div', {class: 'rd-entry', 'data-source': entry.provenance},
        el('div', {class: 'rd-meta'},
            typeof entry.game_time === 'string' ? el('span', {class: 'rd-time'}, entry.game_time) : null,
            el('span', {class: 'rd-src', 'data-source': entry.provenance}, SOURCES[entry.provenance].label),
            el('span', {}, 'Written ', localTime(entry.written_at))),
        el('div', {class: 'rd-text'}, entryText(entry.text)));
    // The request popup's card for an entry it shows (an existing or a new one), which carries no game date.
    const entryCard = (entry, headingLevel = 'h4', headingText = null) => el('article', {class: 'rd-entry'},
        el(headingLevel, {tabindex: '-1', class: 'rd-entry-title'}, headingText ?? localTime(entry.written_at)),
        headingText ? el('small', {class: 'bgl-meta'}, 'Written ', localTime(entry.written_at)) : null,
        el('div', {class: 'rd-text'}, entryText(entry.text)));

    const renderBook = () => {
        const {entries, more, filter} = state.book;
        const present = new Set(entries.map(entry => SOURCES[entry.provenance].filter));
        const choices = FILTERS.filter(([key]) => key === 'all' || present.has(key));
        // The source filter appears only when the loaded entries come from more than one place.
        filterSelect.hidden = choices.length < 3;
        filterSelect.replaceChildren(...choices.map(([key, label]) => el('option', {value: key}, label)));
        filterSelect.value = filter;
        const shown = entries.filter(entry => filter === 'all' || SOURCES[entry.provenance].filter === filter);
        const known = state.diarists.find(item => item.character_id === state.character);
        if (entries.length === 0) sub.textContent = '';
        else if (known) sub.textContent = `${known.entries} ${known.entries === 1 ? 'entry' : 'entries'} · latest ${known.latest_date}`;
        else sub.textContent = `${entries.length}${more ? '+' : ''} ${entries.length === 1 ? 'entry' : 'entries'}`;
        const nodes = [];
        if (entries.length === 0) {
            nodes.push(el('p', {class: 'activity-empty'}, authorName(), ' has not written anything in this playthrough yet.'));
        } else {
            // Entries are grouped under their game date, newest first, in one bordered list.
            const list = el('div', {class: 'rd-list', role: 'region', 'aria-label': 'Diary entries'});
            let day = null;
            for (const entry of shown) {
                if (!day || day.date !== entry.game_date) {
                    day = {date: entry.game_date, node: el('section', {class: 'rd-day'}, el('h3', {}, entry.game_date))};
                    list.append(day.node);
                }
                day.node.append(entryNode(entry));
            }
            nodes.push(shown.length ? list : el('p', {class: 'activity-empty'}, 'No loaded entry matches this filter.'));
            if (more) nodes.push(el('button', {type: 'button', class: 'secondary-button rd-older', onclick: () => loadEntries({older: true})}, 'Older entries'));
        }
        entriesBody.replaceChildren(...nodes);
        renderWriting();
    };

    const loadEntries = async ({unlock = false, quiet = false, older = false} = {}) => {
        if (state.character === null || state.phase === 'reload') return;
        const read = ++state.entriesRead;
        const character = state.character;
        const offset = older ? state.book.entries.length : 0;
        book.setAttribute('aria-busy', 'true');
        refreshButton.disabled = true;
        if (!older && (!state.entriesLoaded || !quiet)) entriesBody.replaceChildren(el('p', {class: 'activity-empty', role: 'status'}, 'Loading entries…'));
        if (!quiet) announce('Loading entries…');
        try {
            const body = {...scope(), offset};
            if (includeAutomatic) body.include_automatic = true;
            const data = await call('book', body);
            if (read !== state.entriesRead || character !== state.character) return;
            if (data.type !== 'diary.book' || data.character_id !== character || data.offset !== offset || typeof data.more !== 'boolean'
                || !Array.isArray(data.entries) || !data.entries.every(validBookEntry)) {
                throw Object.assign(new Error('The server returned an invalid diary page.'), {code: 'unknown_answer'});
            }
            state.entriesLoaded = true;
            state.book.entries = older ? [...state.book.entries, ...data.entries] : data.entries;
            state.book.more = data.more;
            if (!older) state.book.filter = 'all';
            renderBook();
            if (unlock && state.phase === 'unknown') {
                state.phase = 'ready';
                state.operation = null;
                state.cancelState = null;
                state.preview = null;
                showAlert('');
                renderRequest();
                announce('Entries refreshed. Preview again before asking for another entry.');
            } else if (!quiet) {
                announce(`Entries loaded: ${state.book.entries.length}.`);
            }
        } catch (error) {
            if (read !== state.entriesRead || character !== state.character) return;
            if (error.code === 'no_loaded_game') {
                entriesBody.replaceChildren(el('p', {class: 'error'}, error.message));
                if (!['sending'].includes(state.phase)) fail(error, 'entries');
                return;
            }
            const message = error.code === 'network' ? 'No answer from the server; the entries could not be loaded.' : error.message;
            const retry = el('button', {type: 'button', class: 'secondary-button', onclick: () => loadEntries({unlock, older})}, 'Try again');
            const failure = [el('p', {class: 'error', role: 'alert'}, message), retry];
            if (older) entriesBody.append(...failure);
            else entriesBody.replaceChildren(...failure);
            announce('');
            if (unlock) focus(retry);
        } finally {
            if (read === state.entriesRead) {
                book.setAttribute('aria-busy', 'false');
                setAuthorControls();
            }
        }
    };

    // ---- Diarists: the NPCs who have written, most recent first ----
    const renderNobody = () => {
        sub.textContent = '';
        filterSelect.hidden = true;
        entriesBody.replaceChildren(el('p', {class: 'activity-empty'}, 'No NPC has written a diary entry in this playthrough yet. ',
            el('button', {type: 'button', class: 'rd-link', onclick: () => openPicker()}, 'Find an NPC'), ' to ask for the first one.'));
        renderDiaristSelect();
        setAuthorControls();
    };
    const loadDiarists = async () => {
        const read = ++state.diaristsRead;
        try {
            const data = await call('diarists', loadScope());
            if (read !== state.diaristsRead) return;
            if (data.type !== 'diary.diarists' || !Array.isArray(data.diarists) || !data.diarists.every(validDiarist)) {
                throw Object.assign(new Error('The server returned an invalid diarist list.'), {code: 'unknown_answer'});
            }
            state.diarists = data.diarists;
        } catch (error) {
            if (read !== state.diaristsRead) return;
            if (error.code === 'no_loaded_game') { fail(error, 'entries'); return; }
            state.diarists = [];
            showAlert(`The list of diarists could not be read: ${error.code === 'network' ? 'no answer from the server' : error.message}`);
        }
        state.diaristsLoaded = true;
        if (state.character === null && state.diarists.length) {
            chooseAuthor(state.diarists[0].character_id, state.diarists[0].name, {updateUrl: false});
        } else if (state.character === null) {
            renderNobody();
        } else {
            if (!state.name) state.name = state.diarists.find(item => item.character_id === state.character)?.name ?? '';
            renderCurrent();
            if (state.entriesLoaded) renderBook();
        }
        if (picker.open) renderPicker(lastSearch);
    };

    // ---- Popups ----
    // Each closes on Esc, its close button or a press and release on the backdrop, and gives focus back to its opener.
    const popup = (dialog, opener) => {
        let downOutside = false;
        dialog.addEventListener('pointerdown', event => { downOutside = event.target === dialog; });
        dialog.addEventListener('click', event => { if (downOutside && event.target === dialog) dialog.close(); });
        dialog.querySelectorAll('[data-rd-close]').forEach(button => button.addEventListener('click', () => dialog.close()));
        dialog.addEventListener('close', () => focus(opener()));
    };
    popup(picker, () => pickButton);
    popup(asker, () => (askButton.hidden ? pickButton : askButton));

    // The diarist popup: who has written (filtered as you type) and, for a search, NPCs who have not written yet.
    let searchTimer = 0;
    let lastSearch = null;
    const renderPicker = (others = null) => {
        const text = query.value.trim().toLowerCase();
        const wrote = state.diarists.filter(item => !text || item.name.toLowerCase().includes(text));
        const row = (character, name, detail) => el('li', {}, el('button', {type: 'button', class: 'rd-pick-row', 'aria-current': character === state.character ? 'true' : null,
            onclick: () => { picker.close(); if (character !== state.character) chooseAuthor(character, name); }},
            el('span', {class: 'rd-pick-name'}, name), detail ? el('span', {class: 'rd-pick-detail'}, detail) : null));
        // Diarists are already in the toolbar select, so they are listed here only when they match a search.
        const nodes = [];
        if (text && wrote.length) nodes.push(el('h3', {}, 'Have written'), el('ul', {}, wrote.map(item => row(item.character_id, item.name,
            `${item.entries} ${item.entries === 1 ? 'entry' : 'entries'} · latest ${item.latest_date}`))));
        nodes.push(el('h3', {}, 'No entries yet'));
        if (!text) {
            nodes.push(el('p', {class: 'rd-pick-none'}, 'Type a name to find an NPC who has not written yet.'));
        } else if (others === null) {
            nodes.push(el('p', {class: 'rd-pick-none'}, 'Searching…'));
        } else if (others.error) {
            nodes.push(el('p', {class: 'rd-pick-none'}, `NPCs could not be listed (${others.error}).`));
        } else {
            const known = new Set(state.diarists.map(item => item.character_id));
            const quiet = others.items.filter(npc => !known.has(npc.character_id));
            nodes.push(quiet.length ? el('ul', {class: 'rd-pick-quiet'}, quiet.map(npc => row(npc.character_id, npc.canonical_name, null)))
                : el('p', {class: 'rd-pick-none'}, 'No one else matches.'));
        }
        pickerList.replaceChildren(...nodes);
    };
    const searchOthers = async () => {
        const read = ++state.searchRead;
        const text = query.value.trim();
        lastSearch = null;
        renderPicker(null);
        if (!text) return;
        try {
            const params = new URLSearchParams({limit: String(SEARCH_PAGE), offset: '0', q: text});
            const response = await fetch(`${authorSource}?${params}`, {cache: 'no-store', credentials: 'same-origin', headers: {Accept: 'application/json'}});
            const data = await response.json().catch(() => null);
            if (read !== state.searchRead) return;
            if (!response.ok || !data || !Array.isArray(data.items)) throw new Error(`the server answered ${response.status}`);
            lastSearch = {items: data.items.filter(npc => npc && positive(npc.character_id) && typeof npc.canonical_name === 'string')};
        } catch (error) {
            if (read !== state.searchRead) return;
            lastSearch = {error: error.message};
        }
        renderPicker(lastSearch);
    };
    const openPicker = () => {
        if (locked()) return;
        query.value = '';
        lastSearch = null;
        renderPicker();
        picker.showModal();
        query.focus();
    };
    // The ask popup starts a fresh preview unless a request is already shown or running there.
    const openAsker = () => {
        if (state.character === null) return;
        if (!asker.open) asker.showModal();
        if (['ready', 'done', 'failed'].includes(state.phase)) runPreview();
        else focusRequest();
    };

    // ---- Wiring ----
    pickButton.addEventListener('change', () => {
        const value = pickButton.value;
        // The select keeps showing the current diarist; a choice takes effect through chooseAuthor or the search popup.
        pickButton.value = state.character === null ? '' : String(state.character);
        if (value === FIND_OTHER) openPicker();
        else if (validCharacter(value) && Number(value) !== state.character) chooseAuthor(Number(value));
    });
    filterSelect.addEventListener('change', () => { state.book.filter = filterSelect.value; renderBook(); });
    askButton.addEventListener('click', openAsker);
    searchForm.addEventListener('submit', event => { event.preventDefault(); clearTimeout(searchTimer); searchOthers(); });
    query.addEventListener('input', () => {
        clearTimeout(searchTimer);
        state.searchRead++;
        lastSearch = null;
        renderPicker(null);
        searchTimer = setTimeout(searchOthers, 250);
    });
    refreshButton.addEventListener('click', () => { loadEntries({unlock: state.phase === 'unknown'}); loadDiarists(); });
    // A page about to unload while a request is waiting: the server keeps running it, so say how to stop it.
    window.addEventListener('beforeunload', event => {
        if (state.phase === 'sending') { event.preventDefault(); event.returnValue = ''; }
    });

    const initial = new URLSearchParams(window.location.search).get('character');
    if (initial !== null && validCharacter(initial)) chooseAuthor(Number(initial), '', {updateUrl: false});
    else if (initial !== null) showAlert('The NPC in the address is not a valid character ID. Choose a diarist instead.');
    renderCurrent();
    loadDiarists();
})();
