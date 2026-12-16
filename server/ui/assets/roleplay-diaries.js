/**
 * CHIM Diaries: one NPC's entries at a time, from three sources (asked for by the player, automatic after a wait or
 * sleep when enabled, and read-only Background Life entries). The diarist and source filter are toolbar selects, as on
 * Background Life History. The diary shows as a book (oldest entry first, opened at the newest spread, with animated
 * page turns) or as a list (newest first). Export PDF prints the open diary through the browser's print dialog.
 * The page only reads (api/v1/diary book and diarists); entry text is always set as text, never as HTML.
 */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const mount = document.querySelector('[data-requested-diary]');
    if (!mount) return;
    const find = name => mount.querySelector(`[data-rd-${name}]`);
    const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
    const validCharacter = value => /^[1-9][0-9]{0,9}$/.test(value) && Number(value) <= 2147483647;
    const positive = value => Number.isSafeInteger(value) && value > 0;
    const {apiRoot, authorSource, playthroughId, sessionId} = mount.dataset;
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
    // The book and the export read the whole diary, up to the server's highest page offset (RequestedDiaryDAO::MAX_BOOK_OFFSET).
    const MAX_OFFSET = 1000;
    // Below this width the book shows one page at a time.
    const SPREAD_MIN_WIDTH = 760;
    const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)');

    const status = find('status'), alertBox = find('alert');
    const book = find('book'), pickButton = find('pick'), title = find('title');
    const sub = find('sub'), filterSelect = find('filter');
    const entriesBody = find('entries'), refreshButton = find('refresh'), exportButton = find('export'), bglLink = find('bgl-link');
    const viewButtons = [...mount.querySelectorAll('[data-rd-view]')];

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
    const localTime = iso => {
        const date = iso ? new Date(iso) : null;
        return date && !Number.isNaN(date.getTime())
            ? el('time', {datetime: iso, title: 'Local time'}, date.toLocaleString(undefined, {dateStyle: 'medium', timeStyle: 'short'})) : 'time unknown';
    };
    const entryCount = count => `${count} ${count === 1 ? 'entry' : 'entries'}`;

    const state = {
        character: null, name: '',
        view: new URLSearchParams(window.location.search).get('view') === 'list' ? 'list' : 'book',
        // True once the loaded game changed: nothing more is read until the page reloads.
        stale: false,
        entriesLoaded: false, entriesRead: 0,
        // The chosen NPC's diary: the entries read so far (newest first), whether older ones exist, and the source filter.
        book: {entries: [], more: false, filter: 'all'},
        diarists: [], diaristsLoaded: false, diaristsRead: 0,
        // The book view: its pages, the first page on show, whether two pages show side by side, and the width they fit.
        pages: [], at: 0, wide: false, width: 0, height: 0, turning: false, bookRender: 0,
    };

    if (!UUID.test(playthroughId || '') || !UUID.test(sessionId || '')) {
        showAlert('The page did not receive the active playthrough. Reload the page.');
        return;
    }

    // ---- Diary API ----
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
    const loadScope = () => (includeAutomatic ? {playthrough_id: playthroughId, session_id: sessionId, include_automatic: true}
        : {playthrough_id: playthroughId, session_id: sessionId});
    const validBookEntry = entry => entry && typeof entry === 'object' && positive(entry.id) && typeof entry.text === 'string'
        && Object.hasOwn(SOURCES, entry.provenance) && typeof entry.game_date === 'string';
    const validDiarist = item => item && positive(item.character_id) && typeof item.name === 'string' && positive(item.entries)
        && typeof item.latest_date === 'string';
    // A load that is no longer current stops the page; the player reloads it for the game now loaded.
    const stop = message => {
        state.stale = true;
        showAlert(message);
        entriesBody.replaceChildren(el('a', {href: window.location.href, class: 'button'}, 'Reload the page'));
        setControls();
    };

    // ---- The head: the diarist, its count and the toolbar ----
    const shownEntries = () => state.book.entries.filter(entry => state.book.filter === 'all' || SOURCES[entry.provenance].filter === state.book.filter);
    const setControls = () => {
        pickButton.disabled = state.stale || !state.diaristsLoaded;
        refreshButton.disabled = state.stale || state.character === null;
        exportButton.disabled = state.stale || !state.entriesLoaded || shownEntries().length === 0;
        for (const button of viewButtons) button.setAttribute('aria-pressed', String(button.dataset.rdView === state.view));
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
        } catch { /* The name is cosmetic; the title falls back to the NPC number. */ }
    };

    const displayName = () => state.name || `NPC #${state.character}`;
    // The author's name in already rendered text; renderCurrent refreshes it when the name arrives later.
    const authorName = () => el('span', {'data-rd-name': ''}, displayName());
    const renderCurrent = () => {
        if (state.character === null) {
            title.textContent = 'Diaries';
        } else {
            title.textContent = state.name ? `${state.name}’s diary` : `Diary of NPC #${state.character}`;
            for (const node of mount.querySelectorAll('[data-rd-name]')) node.textContent = displayName();
        }
        const link = new URL(bglLink.getAttribute('href'), window.location.href);
        if (state.character === null) link.searchParams.delete('character');
        else link.searchParams.set('character', String(state.character));
        bglLink.setAttribute('href', link.pathname + link.search);
        renderDiaristSelect();
        setControls();
    };
    // The diarist select: everyone who has written, most recent first, plus an NPC named in the address that has not.
    const renderDiaristSelect = () => {
        const options = state.diarists.map(item => el('option', {value: String(item.character_id)}, `${item.name} (${item.entries})`));
        if (state.character !== null && !state.diarists.some(item => item.character_id === state.character)) {
            options.unshift(el('option', {value: String(state.character)}, displayName()));
        }
        if (state.character === null) options.unshift(el('option', {value: ''}, state.diaristsLoaded ? 'No diaries yet' : 'Loading diarists…'));
        pickButton.replaceChildren(...options);
        pickButton.value = state.character === null ? '' : String(state.character);
    };
    const setUrl = (key, value) => {
        const url = new URL(window.location.href);
        if (value === null) url.searchParams.delete(key);
        else url.searchParams.set(key, value);
        window.history.replaceState(window.history.state, '', url.pathname + url.search + url.hash);
    };

    const chooseAuthor = (character, name = '', {updateUrl = true} = {}) => {
        if (state.stale) return;
        state.character = character;
        state.name = name || state.diarists.find(item => item.character_id === character)?.name || '';
        state.entriesLoaded = false;
        state.book = {entries: [], more: false, filter: 'all'};
        state.pages = [];
        showAlert('');
        if (updateUrl) setUrl('character', String(character));
        renderCurrent();
        loadEntries();
        if (!state.name) lookupName(character);
        announce(`Showing the diary of ${displayName()}.`);
    };

    // ---- Entry pieces shared by the list, the book and the export ----
    // An entry splits into paragraphs at blank lines.
    const paragraphs = text => text.split(/\n\s*\n/).map(part => part.trim()).filter(Boolean);
    const entryMeta = entry => el('div', {class: 'rd-meta'},
        typeof entry.game_time === 'string' ? el('span', {class: 'rd-time'}, entry.game_time) : null,
        el('span', {class: 'rd-src', 'data-source': entry.provenance}, SOURCES[entry.provenance].label));
    // The first and last game dates of entries listed oldest first, for the title page.
    const dateSpan = entries => {
        const first = entries[0].game_date, last = entries[entries.length - 1].game_date;
        return first === last ? first : `${first} to ${last}`;
    };
    const titlePage = entries => el('div', {class: 'rd-page rd-title-page'},
        el('div', {class: 'rd-page-body'},
            el('p', {class: 'rd-title-kicker'}, 'The diary of'),
            el('h2', {class: 'rd-title-name'}, displayName()),
            flourish(),
            el('p', {class: 'rd-title-span'}, dateSpan(entries)),
            el('p', {class: 'rd-title-count'}, entryCount(entries.length))));

    // ---- List view: newest first, grouped under game dates ----
    const renderList = shown => {
        const nodes = [];
        const list = el('div', {class: 'rd-list', role: 'region', 'aria-label': 'Diary entries'});
        let day = null;
        for (const entry of shown) {
            if (!day || day.date !== entry.game_date) {
                day = {date: entry.game_date, node: el('section', {class: 'rd-day'}, el('h3', {}, entry.game_date))};
                list.append(day.node);
            }
            const meta = entryMeta(entry);
            meta.append(el('span', {}, 'Written ', localTime(entry.written_at)));
            day.node.append(el('div', {class: 'rd-entry', 'data-source': entry.provenance}, meta,
                el('div', {class: 'rd-text'}, paragraphs(entry.text).map(part => el('p', {text: part})))));
        }
        nodes.push(list);
        if (state.book.more) nodes.push(el('button', {type: 'button', class: 'secondary-button rd-older', onclick: () => loadEntries({older: true})}, 'Older entries'));
        entriesBody.replaceChildren(...nodes);
    };

    // ---- Book view: handwritten parchment pages, two side by side on wide screens ----
    // Pages are laid out only once the diary fonts have loaded, or a later swap would overflow them.
    const fontsReady = Promise.all([document.fonts.load('1em DiaryHand'), document.fonts.load('1em DiaryTitle')]).catch(() => null);
    const blankPage = () => el('div', {class: 'rd-page rd-page-blank'}, el('div', {class: 'rd-page-body'}));
    const pageAt = index => (state.pages[index] ? state.pages[index].node.cloneNode(true) : blankPage());
    // A short ink flourish between entries.
    const flourish = () => el('div', {class: 'rd-page-rule', 'aria-hidden': 'true'});

    // Lays the entries (oldest first) out on pages of the stage's size; a paragraph that does not fit splits between
    // words. Each page records the entries on it (ids) and the entries that begin on it (starts).
    const paginate = (entries, stage) => {
        const pages = [{node: titlePage(entries), ids: [], starts: []}];
        let page = null;
        const body = () => page.node.firstChild;
        const fits = () => body().scrollHeight <= body().clientHeight + 1;
        const fresh = () => {
            page = {node: el('div', {class: 'rd-page'}, el('div', {class: 'rd-page-body'}), el('div', {class: 'rd-page-no'}, String(pages.length))), ids: [], starts: []};
            pages.push(page);
            stage.replaceChildren(page.node);
        };
        const mark = id => { if (!page.ids.includes(id)) page.ids.push(id); };
        // Places nodes that must stay together, on a new page when they do not fit on this one.
        const place = (nodes, id) => {
            if (!page) fresh();
            body().append(...nodes);
            if (!fits() && body().childElementCount > nodes.length) {
                nodes.forEach(node => node.remove());
                fresh();
                body().append(...nodes);
            }
            mark(id);
            page.starts.push(id);
        };
        // The date and time of the entry being placed, moved along when not even its first words fit under them.
        let head = null;
        const placeText = (text, id) => {
            if (!page) fresh();
            let words = text.split(/\s+/);
            while (words.length) {
                const p = el('p', {text: words.join(' ')});
                body().append(p);
                mark(id);
                if (fits()) { head = null; return; }
                // The most words that fit here, found by halving.
                let low = 0, high = words.length;
                while (low < high) {
                    const mid = Math.ceil((low + high) / 2);
                    p.textContent = words.slice(0, mid).join(' ');
                    if (fits()) low = mid; else high = mid - 1;
                }
                if (low === 0 && head && head.every(node => node.parentNode === body()) && body().childElementCount > head.length + 1) {
                    p.remove();
                    head.forEach(node => node.remove());
                    page.starts = page.starts.filter(start => start !== id);
                    fresh();
                    body().append(...head);
                    mark(id);
                    page.starts.push(id);
                    head = null;
                    continue;
                }
                head = null;
                if (low === 0) p.remove();
                else p.textContent = words.slice(0, low).join(' ');
                words = words.slice(low);
                if (low === 0 && body().childElementCount === 0) {
                    // Not even one word fits an empty page; keep it anyway rather than loop.
                    body().append(el('p', {text: words.shift()}));
                }
                fresh();
            }
        };
        let date = null;
        for (const entry of entries) {
            const nodes = [];
            if (entry.game_date !== date) {
                date = entry.game_date;
                nodes.push(el('h3', {class: 'rd-page-date'}, date));
            }
            if (typeof entry.game_time === 'string') nodes.push(el('p', {class: 'rd-page-time'}, entry.game_time));
            place(nodes, entry.id);
            head = nodes;
            for (const part of paragraphs(entry.text)) placeText(part, entry.id);
            if (page) body().append(flourish());
            if (page && !fits()) body().lastChild.remove();
        }
        return pages;
    };

    const step = () => (state.wide ? 2 : 1);
    const lastStart = () => (state.wide ? Math.floor((state.pages.length - 1) / 2) * 2 : state.pages.length - 1);
    // Where the reader is: the title page, or the numbered pages on show, out of the numbered pages.
    const spreadLabel = () => {
        const total = state.pages.length - 1;
        const first = state.at;
        const last = state.wide ? Math.min(state.at + 1, total) : state.at;
        if (first === 0 && last === 0) return 'Title page';
        if (first === 0) return `Title page and page 1 of ${total}`;
        return first === last ? `Page ${first} of ${total}` : `Pages ${first}–${last} of ${total}`;
    };

    // Shows the pages from state.at, without animation, with the page-edge turn zones on top.
    const showSpread = () => {
        const view = entriesBody.querySelector('.rd-bookview');
        if (!view) return;
        const spread = view.querySelector('.rd-spread');
        const slots = state.wide ? [pageAt(state.at), pageAt(state.at + 1)] : [pageAt(state.at)];
        slots[0].classList.add('rd-left');
        if (slots[1]) slots[1].classList.add('rd-right');
        const edges = [];
        if (state.at > 0) edges.push(el('div', {class: 'rd-edge is-prev', title: 'Previous page', 'aria-hidden': 'true', onclick: () => turn(-1)}));
        if (state.at < lastStart()) edges.push(el('div', {class: 'rd-edge is-next', title: 'Next page', 'aria-hidden': 'true', onclick: () => turn(1)}));
        spread.replaceChildren(...slots, ...edges);
        view.querySelector('[data-rd-counter]').textContent = spreadLabel();
        view.querySelector('[data-rd-prev]').disabled = state.at <= 0;
        view.querySelector('[data-rd-next]').disabled = state.at >= lastStart();
        view.querySelector('.rd-book-nav').hidden = lastStart() === 0;
    };

    // Turns the page forward (1) or back (-1): a leaf with the old page on its front and the new one on its back folds over.
    const turn = direction => {
        const target = state.at + direction * step();
        if (state.turning || target < 0 || target > lastStart()) return;
        const view = entriesBody.querySelector('.rd-bookview');
        const spread = view?.querySelector('.rd-spread');
        if (!spread || reducedMotion.matches) {
            state.at = target;
            showSpread();
            announce(`${spreadLabel()}.`);
            return;
        }
        state.turning = true;
        spread.querySelectorAll('.rd-edge').forEach(edge => edge.remove());
        const forward = direction > 0;
        let front, back;
        if (state.wide) {
            // The page under the turning leaf already shows what will be there when it has turned.
            const under = forward ? spread.querySelector('.rd-right') : spread.querySelector('.rd-left');
            const next = pageAt(forward ? target + 1 : target);
            next.classList.add(forward ? 'rd-right' : 'rd-left');
            under.replaceWith(next);
            front = pageAt(forward ? state.at + 1 : state.at);
            back = pageAt(forward ? target : target + 1);
        } else {
            const next = pageAt(target);
            next.classList.add('rd-left');
            spread.querySelector('.rd-left').replaceWith(next);
            front = pageAt(state.at);
            back = blankPage();
        }
        back.classList.add('rd-leaf-back');
        const leaf = el('div', {class: `rd-leaf ${forward ? 'is-forward' : 'is-back'}${state.wide ? '' : ' is-single'}`, 'aria-hidden': 'true'}, front, back);
        spread.append(leaf);
        leaf.getBoundingClientRect();
        leaf.classList.add('is-turning');
        let finished = false;
        const finish = () => {
            if (finished) return;
            finished = true;
            state.turning = false;
            state.at = target;
            showSpread();
            announce(`${spreadLabel()}.`);
        };
        leaf.addEventListener('transitionend', finish, {once: true});
        setTimeout(finish, 900);
    };

    // Lays out the book for the current width and window height. It opens where the newest entry begins, or, when laid
    // out again, where the reader was.
    const renderBookView = async (shown, {keepPlace = false} = {}) => {
        const anchor = keepPlace && state.pages[state.at] ? state.pages[state.at].starts[0] ?? state.pages[state.at].ids[0] ?? null : shown[0].id;
        const render = ++state.bookRender;
        await fontsReady;
        if (render !== state.bookRender) return;
        const width = entriesBody.clientWidth;
        state.wide = width >= SPREAD_MIN_WIDTH;
        state.width = width;
        state.height = window.innerHeight;
        const spread = el('div', {class: `rd-spread${state.wide ? ' is-wide' : ''}`});
        const view = el('div', {class: 'rd-bookview', tabindex: '0', role: 'region', 'aria-label': `Diary of ${displayName()}. Use the arrow keys to turn the pages.`},
            spread,
            el('div', {class: 'rd-book-nav'},
                el('button', {type: 'button', class: 'secondary-button', 'data-rd-prev': '', 'aria-label': 'Previous page', onclick: () => turn(-1)}, '‹'),
                el('span', {class: 'rd-counter', 'data-rd-counter': ''}),
                el('button', {type: 'button', class: 'secondary-button', 'data-rd-next': '', 'aria-label': 'Next page', onclick: () => turn(1)}, '›')));
        entriesBody.replaceChildren(view);
        // The spread and its page buttons fit the window below the toolbar when there is room; a page stays taller than wide.
        const top = view.getBoundingClientRect().top + window.scrollY;
        const room = Math.max(380, window.innerHeight - top - 76);
        let pageWidth = state.wide ? Math.min(440, Math.floor((width - 24) / 2)) : Math.min(460, width - 28);
        let pageHeight = Math.min(Math.round(pageWidth * 1.4), room);
        if (state.wide && pageHeight < pageWidth * 1.25) pageWidth = Math.round(pageHeight / 1.25);
        if (!state.wide) pageHeight = Math.round(pageWidth * 1.4);
        view.style.setProperty('--rd-page-w', `${pageWidth}px`);
        view.style.setProperty('--rd-page-h', `${pageHeight}px`);
        // Pages are measured in a hidden copy of one page slot, then shown as copies.
        const stage = el('div', {class: 'rd-spread rd-measure', 'aria-hidden': 'true'});
        view.append(stage);
        state.pages = paginate([...shown].reverse(), stage);
        stage.remove();
        let index = anchor === null ? -1 : state.pages.findIndex(page => page.starts.includes(anchor));
        if (index < 0 && anchor !== null) index = state.pages.findIndex(page => page.ids.includes(anchor));
        if (index < 0) index = state.pages.length - 1;
        state.at = state.wide ? Math.floor(index / 2) * 2 : index;
        state.turning = false;
        showSpread();
        // A horizontal swipe turns the page on touch screens.
        let swipe = null;
        spread.addEventListener('pointerdown', event => { if (event.pointerType !== 'mouse') swipe = {x: event.clientX, y: event.clientY}; });
        spread.addEventListener('pointerup', event => {
            if (!swipe) return;
            const dx = event.clientX - swipe.x, dy = event.clientY - swipe.y;
            swipe = null;
            if (Math.abs(dx) > 40 && Math.abs(dx) > Math.abs(dy) * 1.5) turn(dx < 0 ? 1 : -1);
        });
        spread.addEventListener('pointercancel', () => { swipe = null; });
        view.addEventListener('keydown', event => {
            if (event.key === 'ArrowRight' || event.key === 'PageDown') { event.preventDefault(); turn(1); }
            else if (event.key === 'ArrowLeft' || event.key === 'PageUp') { event.preventDefault(); turn(-1); }
            else if (event.key === 'Home') { event.preventDefault(); state.at = 0; showSpread(); }
            else if (event.key === 'End') { event.preventDefault(); state.at = lastStart(); showSpread(); }
        });
    };

    const renderEntries = ({keepPlace = false} = {}) => {
        const {entries, more, filter} = state.book;
        const present = new Set(entries.map(entry => SOURCES[entry.provenance].filter));
        // The source filter keeps its place in the toolbar; it lists only the sources this diary has.
        filterSelect.hidden = entries.length === 0;
        filterSelect.replaceChildren(...FILTERS.filter(([key]) => key === 'all' || present.has(key)).map(([key, label]) => el('option', {value: key}, label)));
        filterSelect.value = filter;
        filterSelect.disabled = present.size < 2;
        const shown = shownEntries();
        const known = state.diarists.find(item => item.character_id === state.character);
        if (entries.length === 0) sub.textContent = '';
        else if (known) sub.textContent = `${entryCount(known.entries)} · latest ${known.latest_date}`;
        else sub.textContent = `${entries.length}${more ? '+' : ''} ${entries.length === 1 ? 'entry' : 'entries'}`;
        setControls();
        if (entries.length === 0) {
            entriesBody.replaceChildren(el('p', {class: 'activity-empty'}, authorName(), ' has not written anything in this playthrough yet.'));
        } else if (shown.length === 0) {
            entriesBody.replaceChildren(el('p', {class: 'activity-empty'}, 'No loaded entry matches this filter.'));
        } else if (state.view === 'book') {
            renderBookView(shown, {keepPlace});
        } else {
            state.bookRender++;
            renderList(shown);
        }
    };

    // Reads the chosen NPC's entries, newest first: one page for the list, the whole diary for the book or the export.
    const loadEntries = async ({older = false, all = state.view === 'book'} = {}) => {
        if (state.character === null || state.stale) return false;
        const read = ++state.entriesRead;
        const character = state.character;
        book.setAttribute('aria-busy', 'true');
        refreshButton.disabled = true;
        if (!older) entriesBody.replaceChildren(el('p', {class: 'activity-empty', role: 'status'}, 'Loading entries…'));
        announce('Loading entries…');
        try {
            let entries = older ? state.book.entries : [];
            let more = false;
            do {
                const offset = entries.length;
                const data = await call('book', {...loadScope(), character_id: character, offset});
                if (read !== state.entriesRead || character !== state.character) return false;
                if (data.type !== 'diary.book' || data.character_id !== character || data.offset !== offset || typeof data.more !== 'boolean'
                    || !Array.isArray(data.entries) || !data.entries.every(validBookEntry)) {
                    throw Object.assign(new Error('The server returned an invalid diary page.'), {code: 'unknown_answer'});
                }
                entries = [...entries, ...data.entries];
                more = data.more;
            } while (all && more && entries.length <= MAX_OFFSET);
            state.entriesLoaded = true;
            state.book.entries = entries;
            state.book.more = more;
            if (!older) state.book.filter = 'all';
            renderEntries({keepPlace: older});
            announce(`Entries loaded: ${entries.length}.`);
            return true;
        } catch (error) {
            if (read !== state.entriesRead || character !== state.character) return false;
            if (error.code === 'no_loaded_game') { stop(error.message); return false; }
            const message = error.code === 'network' ? 'No answer from the server; the entries could not be loaded.' : error.message;
            const failure = [el('p', {class: 'error', role: 'alert'}, message),
                el('button', {type: 'button', class: 'secondary-button', onclick: () => loadEntries({older, all})}, 'Try again')];
            if (older) entriesBody.append(...failure);
            else entriesBody.replaceChildren(...failure);
            announce('');
            return false;
        } finally {
            if (read === state.entriesRead) {
                book.setAttribute('aria-busy', 'false');
                setControls();
            }
        }
    };

    // ---- Export: the open diary as A5 parchment pages, saved as a PDF from the browser's print dialog ----
    const exportPdf = async () => {
        if (state.character === null || state.stale) return;
        exportButton.disabled = true;
        if (state.book.more && !(await loadEntries({older: true, all: true}))) return;
        const entries = [...shownEntries()].reverse();
        if (!entries.length) { setControls(); return; }
        await fontsReady;
        // The print copy uses the book's own pages at A5 size, laid out off screen and printed one page per sheet.
        const stage = el('div', {class: 'rd-spread rd-measure', 'aria-hidden': 'true'});
        const root = el('div', {class: 'rd-print', style: '--rd-page-w: 148mm; --rd-page-h: 210mm'}, stage);
        document.body.append(root);
        const pages = paginate(entries, stage);
        stage.remove();
        root.append(...pages.map(page => page.node));
        const previousTitle = document.title;
        const cleanUp = () => {
            root.remove();
            document.documentElement.classList.remove('rd-printing');
            document.title = previousTitle;
            window.removeEventListener('afterprint', cleanUp);
            setControls();
        };
        document.documentElement.classList.add('rd-printing');
        // The browser offers the document title as the PDF's file name.
        document.title = `Diary of ${displayName()}`;
        window.addEventListener('afterprint', cleanUp);
        announce('The print dialog is open; choose Save as PDF.');
        window.print();
    };

    // ---- Diarists: the NPCs who have written, most recent first ----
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
            if (error.code === 'no_loaded_game') { stop(error.message); return; }
            state.diarists = [];
            showAlert(`The list of diarists could not be read: ${error.code === 'network' ? 'no answer from the server' : error.message}`);
        }
        state.diaristsLoaded = true;
        if (state.character === null && state.diarists.length) {
            chooseAuthor(state.diarists[0].character_id, state.diarists[0].name, {updateUrl: false});
        } else if (state.character === null) {
            sub.textContent = '';
            filterSelect.hidden = true;
            entriesBody.replaceChildren(el('p', {class: 'activity-empty'}, 'No NPC has written a diary entry in this playthrough yet.'));
            renderCurrent();
        } else {
            if (!state.name) state.name = state.diarists.find(item => item.character_id === state.character)?.name ?? '';
            renderCurrent();
            if (state.entriesLoaded) renderEntries({keepPlace: true});
        }
    };

    // ---- Wiring ----
    pickButton.addEventListener('change', () => {
        const value = pickButton.value;
        if (validCharacter(value) && Number(value) !== state.character) chooseAuthor(Number(value));
    });
    filterSelect.addEventListener('change', () => { state.book.filter = filterSelect.value; renderEntries(); });
    for (const button of viewButtons) {
        button.addEventListener('click', () => {
            const view = button.dataset.rdView;
            if (view === state.view) return;
            state.view = view;
            setUrl('view', view === 'list' ? 'list' : null);
            // The book reads the whole diary; the list already holds the newest page.
            if (view === 'book' && state.book.more) loadEntries({older: true});
            else if (state.entriesLoaded) renderEntries();
            setControls();
        });
    }
    refreshButton.addEventListener('click', () => { loadEntries(); loadDiarists(); });
    exportButton.addEventListener('click', exportPdf);
    // The book is laid out again when its width or the window height changes enough to change the page size.
    let resizeTimer = 0;
    const relayout = () => {
        clearTimeout(resizeTimer);
        resizeTimer = setTimeout(() => {
            if (state.view !== 'book' || !state.pages.length) return;
            if (Math.abs(entriesBody.clientWidth - state.width) > 8 || Math.abs(window.innerHeight - state.height) > 24) renderEntries({keepPlace: true});
        }, 150);
    };
    new ResizeObserver(relayout).observe(entriesBody);
    window.addEventListener('resize', relayout);

    const initial = new URLSearchParams(window.location.search).get('character');
    if (initial !== null && validCharacter(initial)) chooseAuthor(Number(initial), '', {updateUrl: false});
    else if (initial !== null) showAlert('The NPC in the address is not a valid character ID. Choose a diarist instead.');
    renderCurrent();
    loadDiarists();
})();
