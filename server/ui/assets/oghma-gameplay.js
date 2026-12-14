/** Dynamic Oghma (Oghma Infinium → Dynamic Oghma tab), laid out like its sibling tabs:
    - a summary strip: whether it runs and reaches prompts, the entry counts and the worker's last pass;
    - the Settings card: every oghma.gameplay.* value, grouped, each linked to its row in Settings;
    - the entries table with the library toolbar (kind and status filters, search), count line and pager. Each entry
      shows its article, what was learned, who knows it, why it was written and when, with Suppress / Restore.
    Entries are never edited here. Every value enters the page as a text node or an attribute value, never as markup. */
ChimUi.page('oghma-gameplay', ctx => {
    'use strict';
    const root = ctx.root;
    const h = ctx.h;
    const BASE = '/oghma-updates';
    const MARK = 'oghma-updates';
    const PAGE = 50;
    const GAME_DAY = 10000000;
    const $ = selector => root.querySelector(selector);
    const alertBox = $('[data-gp-alert]');
    const summaryBox = $('[data-gp-summary]');
    const settingsBox = $('[data-gp-settings]');
    const rowsBox = $('[data-gp-rows]');
    // "All" lists who knows whom and facts; each fact shows its rumor steps, which Rumor Steps lists one by one.
    const KINDS = {knows: 'Who Knows Whom', fact: 'Facts', spread: 'Rumor Steps'};
    const KIND_BADGE = {knows: 'Knows', fact: 'Fact', spread: 'Rumor'};
    const STATUSES = {active: 'Active', suppressed: 'Suppressed'};
    const RULES = {talk: 'Talked together', party: 'Travelled together', relationship: 'Strong relationship', heard_of: 'Heard of in a line',
        death: 'Death', crime: 'Witnessed crime', spread: 'Rumor spread', lore_heard: 'Heard about in a line', book: 'Heard a book read',
        follower: 'Party change', found: 'Place found', fight: 'Background Life fight', letter: 'Background Life letter'};
    // How a basic knows edge reads for each reason; meeting is the default.
    const KNOWS_VERBS = {heard_of: 'has heard of', lore_heard: 'has heard about', book: 'has read about', letter: 'has exchanged letters with',
        fight: 'has fought'};
    const DEATHS = {killed: 'killed', died: 'died', murder: 'murdered by you', plain: 'reported by the game'};
    const CRIMES = {murder: 'murder', assault: 'assault', theft: 'theft', pickpocket: 'pickpocketing'};
    const STEPS = {witness: 'the witnesses', hold: 'the hold', faction: 'their factions', neighbour: 'the neighbouring holds', common: 'all of Skyrim'};
    const HOLDS = {haafingar: 'Haafingar', hjaalmarch: 'Hjaalmarch', pale: 'The Pale', winterhold: 'Winterhold', eastmarch: 'Eastmarch',
        rift: 'The Rift', falkreath: 'Falkreath', reach: 'The Reach', whiterun: 'Whiterun', solstheim: 'Solstheim', common: 'All of Skyrim'};
    // Settings, grouped and named as in Settings → Context → Dynamic Oghma; a key not listed still shows under Other.
    const SETTING_GROUPS = [
        ['Switches', {'oghma.gameplay.enabled': 'Dynamic Oghma', 'oghma.gameplay.shadow': 'Shadow mode (record only)'}],
        ['Who Knows Whom', {'oghma.gameplay.knows.enabled': 'Who knows whom', 'oghma.gameplay.knows.talk_days': 'Talk days to know well',
            'oghma.gameplay.knows.party_days': 'Party days to know well', 'oghma.gameplay.knows.relationship_affinity': 'Relationship affinity (±)',
            'oghma.gameplay.knows.bgl_counts': 'Background Life talks count', 'oghma.gameplay.knows.heard_of': 'Hear of named NPCs',
            'oghma.gameplay.knows.heard_of_per_line': 'Names heard per line', 'oghma.gameplay.knows.max_names_per_level': 'Names per article level'}],
        ['Facts', {'oghma.gameplay.facts.deaths': 'Deaths', 'oghma.gameplay.facts.crime_murder': 'Murder', 'oghma.gameplay.facts.crime_assault': 'Assault',
            'oghma.gameplay.facts.crime_theft': 'Theft', 'oghma.gameplay.facts.crime_pickpocket': 'Pickpocketing',
            'oghma.gameplay.facts.place_articles': 'Also on the place article', 'oghma.gameplay.facts.max_per_article_day': 'Facts per article per day'}],
        ['Rumors', {'oghma.gameplay.rumors.enabled': 'Rumors spread', 'oghma.gameplay.rumors.hold_days': 'Days to the hold',
            'oghma.gameplay.rumors.faction_days': 'Days to the factions', 'oghma.gameplay.rumors.neighbour_days': 'Big news: days to neighbours',
            'oghma.gameplay.rumors.common_days': 'Big news: days to all of Skyrim', 'oghma.gameplay.rumors.in_prompt': 'Rumors in dialogue',
            'oghma.gameplay.rumors.max_age_days': 'Oldest rumor told (days)'}],
        ['Lore, Books & Places', {'oghma.gameplay.lore.enabled': 'Learn places and lore from lines', 'oghma.gameplay.lore.per_line': 'Topics learned per line',
            'oghma.gameplay.books.enabled': 'Followers learn from books', 'oghma.gameplay.books.topics_per_book': 'Topics per book',
            'oghma.gameplay.places.discovered': 'Places you find', 'oghma.gameplay.followers.enabled': 'Followers joining or leaving'}],
        ['Background Life', {'oghma.gameplay.bgl.enabled': 'Fights and letters count as meeting', 'oghma.gameplay.bgl.facts': 'Fight facts',
            'oghma.gameplay.bgl.letters': 'Letter facts'}],
        ['Per NPC & Worker', {'oghma.gameplay.npc.learns': 'NPCs learn from play', 'oghma.gameplay.npc.tracked': 'Others learn about NPCs',
            'oghma.gameplay.worker.batch': 'Events per worker batch'}],
    ];
    const params = new URLSearchParams(window.location.search);
    const filters = {
        kind: Object.hasOwn(KINDS, params.get('kind') ?? '') ? params.get('kind') : '',
        status: Object.hasOwn(STATUSES, params.get('status') ?? '') ? params.get('status') : '',
        q: (params.get('q') ?? '').slice(0, 200),
    };
    const number = Number(params.get('offset'));
    const offset = Number.isSafeInteger(number) && number >= 0 && number <= 100000 ? number : 0;
    const str = value => typeof value === 'string' || typeof value === 'number' ? String(value) : '';
    const url = (values = {}) => ctx.url.ui('/configuration', {tab: 'oghma', view: 'gameplay', ...filters, ...values}) + '#entries';
    const settingUrl = key => ctx.url.ui('/configuration', {tab: 'settings', settings_tab: 'context-knowledge'}) + '#setting-global-' + key.replace(/[^a-z0-9]+/gi, '-');
    const showError = message => { alertBox.textContent = message; alertBox.hidden = !message; };
    const nodes = list => list.filter(node => node !== null && node !== undefined && node !== false);
    let controller = null;

    const selected = document.querySelector('.config-navigation [data-entity="oghma-custom"]');
    selected?.classList.add('active'); selected?.closest('.tab-group')?.classList.add('active'); selected?.setAttribute('aria-current', 'page');

    const get = async path => {
        const response = await ctx.api.send(ctx.url.edit(BASE + path), {signal: controller.signal}).catch(error => { throw error.cause || error; });
        if (response.status === 403) throw new Error('Open this page from this server or sign in to view it.');
        if (!response.ok || response.data === null || typeof response.data !== 'object') {
            throw new Error(typeof response.data?.error === 'string' && response.data.error ? response.data.error : 'Dynamic Oghma could not be loaded.');
        }
        return response.data;
    };

    // A knowledge tag as people read it: a hold by its name, an NPC name tag ("brand_shei") as "Brand Shei".
    const tagName = tag => HOLDS[tag] || tag.split('_').filter(Boolean).map(word => word[0].toUpperCase() + word.slice(1)).join(' ');
    const tagChips = (value, cls = 'oghma-class') => String(value ?? '').split(',').map(tag => tag.trim()).filter(Boolean)
        .map(tag => h('span', {class: cls, title: tag, text: tagName(tag)}));
    const playerText = text => {
        const parts = String(text ?? '').split('{{player}}');
        // "the player", capitalised at the start of a sentence, so third-person facts read correctly.
        const label = before => /(^|[.!?])\s*$/.test(before) ? 'The player' : 'the player';
        return parts.flatMap((part, index) => index === 0 ? [part]
            : [h('em', {class: 'oghma-gp-player', text: label(parts[index - 1])}), part]);
    };
    const dayOf = gamets => Math.floor(Number(gamets) / GAME_DAY);
    let nowGamets = null;
    // How long before the playthrough's newest event something happened, in game days.
    const ago = gamets => {
        if (nowGamets === null) return `Day ${dayOf(gamets).toLocaleString()}`;
        const days = dayOf(nowGamets) - dayOf(gamets);
        if (days <= 0) return 'Today';
        return days === 1 ? 'Yesterday' : `${days.toLocaleString()} days ago`;
    };
    const clock = value => {
        const date = typeof value === 'string' ? new Date(value) : null;
        return date && !Number.isNaN(date.getTime()) ? date.toLocaleTimeString([], {hour: 'numeric', minute: '2-digit'}) : null;
    };

    // Summary strip: state badges, four counts and the worker's last pass.
    const renderSummary = data => {
        const p = data.playthrough && typeof data.playthrough === 'object' ? data.playthrough : null;
        const rows = p?.rows ?? {};
        const total = name => Object.values(rows[name] ?? {}).reduce((sum, n) => sum + (Number(n) || 0), 0);
        const suppressed = Object.values(rows).reduce((sum, byStatus) => sum + (Number(byStatus?.suppressed) || 0), 0);
        let state = ['is-off', 'Off'];
        if (data.enabled === true) state = data.reaches_prompts === true ? ['is-on', 'Running'] : ['is-shadow', 'Shadow mode'];
        const w = data.worker && typeof data.worker === 'object' ? data.worker : null;
        const last = clock(w?.finished_at);
        const next = clock(w?.next_run_at);
        const workerText = w ? `Last checked ${last ?? '—'}${next ? ` · next ${next}` : ''}${w.failed ? ` · ${w.failed} failed` : ''}` : 'Not run by the background worker yet';
        const tile = (value, label, kind) => h('a', {class: 'oghma-gp-tile', href: url({kind, status: '', q: '', offset: ''})},
            h('span', {class: 'oghma-gp-tile-value', text: Number(value).toLocaleString()}), h('span', {class: 'oghma-gp-tile-label', text: label}));
        summaryBox.replaceChildren(
            h('div', {class: 'oghma-gp-state'},
                h('span', {class: `oghma-gp-badge ${state[0]}`, text: state[1]}),
                h('span', {class: `oghma-gp-badge ${data.reaches_prompts === true ? 'is-on' : 'is-off'}`, text: data.reaches_prompts === true ? 'Used in NPC prompts' : 'Not used in prompts'}),
                h('span', {class: 'oghma-muted oghma-gp-worker', text: p ? `${workerText} · ${Number(p.last_event_id).toLocaleString()} of ${Number(p.latest_event_id).toLocaleString()} game events read` : 'No playthrough is active. Load a save in the game first.'})),
            h('div', {class: 'oghma-gp-tiles'},
                tile(total('knows'), 'Names Known', 'knows'),
                tile(total('fact'), 'Facts', 'fact'),
                tile(total('spread'), 'Rumor Steps', 'spread'),
                h('a', {class: 'oghma-gp-tile', href: url({kind: '', status: 'suppressed', q: '', offset: ''})},
                    h('span', {class: 'oghma-gp-tile-value', text: suppressed.toLocaleString()}), h('span', {class: 'oghma-gp-tile-label', text: 'Suppressed'}))));
    };

    const settingValue = (item, value) => item.type === 'bool' ? (value === true ? 'On' : 'Off') : (str(value) || '—');
    const renderSettings = settings => {
        const byKey = new Map(settings.map(item => [item.key, item]));
        const listed = new Set();
        const groups = SETTING_GROUPS.map(([title, labels]) => [title, Object.entries(labels).filter(([key]) => byKey.has(key))
            .map(([key, label]) => { listed.add(key); return [byKey.get(key), label]; })]);
        const rest = settings.filter(item => !listed.has(item.key)).map(item => [item, item.key]);
        if (rest.length) groups.push(['Other', rest]);
        settingsBox.replaceChildren(
            h('div', {class: 'oghma-gp-settings'}, groups.filter(([, rows]) => rows.length).map(([title, rows]) => h('div', {class: 'oghma-gp-settings-group'},
                h('h3', {text: title}),
                h('dl', {}, rows.flatMap(([item, label]) => {
                    const changed = JSON.stringify(item.value) !== JSON.stringify(item.default);
                    return [
                        h('dt', {}, h('a', {href: settingUrl(item.key), title: str(item.description), text: label})),
                        h('dd', {class: changed ? 'is-changed' : null, title: changed ? `Default: ${settingValue(item, item.default)}` : null, text: settingValue(item, item.value)}),
                    ];
                }))))),
            h('p', {class: 'oghma-muted', text: 'Values that differ from the default are highlighted. Talk, party and rumor numbers count game days.'}),
            h('div', {class: 'button-group'}, h('a', {class: 'action-button', href: settingUrl('oghma.gameplay.enabled'), text: 'Edit in Settings'})));
    };

    // What was learned, as a sentence: "Saadia knows Hulda well", the fact itself, or where a rumor reached.
    const readerTag = item => str(item.advanced_tags) || str(item.basic_tags);
    const entryCell = item => {
        const g = item.gameplay ?? {};
        const subject = tagName(str(item.topic));
        if (g.kind === 'knows') {
            const reader = h('strong', {text: tagName(readerTag(item))});
            if (str(item.advanced_tags)) return h('td', {}, reader, ` knows ${subject} well`);
            return h('td', {}, reader, ` ${KNOWS_VERBS[g.reason?.rule] || 'has met'} ${subject}`);
        }
        if (g.kind === 'spread') {
            return h('td', {}, `The rumor about ${subject} reached `, h('strong', {text: str(g.audience).split(',').filter(Boolean).map(tag => tagName(tag.trim())).join(', ')}));
        }
        return h('td', {class: 'oghma-gp-fact'}, playerText(item.basic_text));
    };
    // Who knows it: the reader of a knows edge; a fact's first audience, then each rumor step and when it arrived.
    const knownCell = item => {
        const g = item.gameplay ?? {};
        if (g.kind === 'knows') return h('td', {}, tagChips(readerTag(item), 'oghma-class oghma-class-basic'));
        if (g.kind === 'spread') return h('td', {}, tagChips(g.audience, 'oghma-class oghma-class-basic'));
        const first = tagChips(g.audience, 'oghma-class oghma-class-basic');
        const steps = (Array.isArray(g.spread) ? g.spread : []).filter(step => step && step.status === 'active').map(step => {
            const later = dayOf(step.gamets) - dayOf(item.gamets);
            return h('div', {class: 'oghma-gp-step', title: `Rumor step: ${STEPS[step.step] || str(step.step)}`},
                h('span', {class: 'oghma-gp-step-when', text: later <= 0 ? 'then' : `+${later}d`}), tagChips(step.tags, 'oghma-class oghma-gp-rumor'));
        });
        return h('td', {}, first.length ? h('div', {}, first) : h('div', {class: 'oghma-muted', text: 'no named witnesses'}), steps);
    };
    const whyCell = item => {
        const r = item.gameplay?.reason && typeof item.gameplay.reason === 'object' ? item.gameplay.reason : {};
        const detail = [];
        if (r.days !== undefined) detail.push(`${str(r.days)} game ${Number(r.days) === 1 ? 'day' : 'days'}`);
        if (r.death) detail.push(DEATHS[r.death] || str(r.death));
        if (r.crime) detail.push(CRIMES[r.crime] || str(r.crime));
        if (r.step) detail.push(`to ${STEPS[r.step] || str(r.step)}`);
        return h('td', {}, h('div', {text: RULES[r.rule] || str(r.rule) || '—'}), detail.length ? h('div', {class: 'oghma-gp-sub', text: detail.join(' · ')}) : null);
    };
    const setStatus = async (item, button) => {
        const next = item.status === 'suppressed' ? 'restore' : 'suppress';
        button.disabled = true;
        try {
            const result = await ctx.api.json(ctx.url.edit(`${BASE}/${encodeURIComponent(str(item.update_id))}/${next}`), {method: 'POST', body: {}, purpose: MARK});
            item.status = str(result.status) || (next === 'suppress' ? 'suppressed' : 'active');
            button.closest('tr').replaceWith(row(item));
            showError('');
        } catch (error) {
            button.disabled = false;
            showError(error?.message || 'The change was not saved.');
        }
    };
    const row = item => {
        const kind = str(item.gameplay?.kind);
        const off = item.status === 'suppressed';
        const button = h('button', {type: 'button', class: off ? 'action-button edit' : 'action-button', text: off ? 'Restore' : 'Suppress',
            'aria-label': `${off ? 'Restore' : 'Suppress'} the ${KIND_BADGE[kind] || 'entry'} on ${str(item.topic)}`});
        button.addEventListener('click', () => setStatus(item, button));
        return h('tr', {class: off ? 'is-off' : null},
            h('td', {}, h('div', {class: 'oghma-gp-article', text: tagName(str(item.topic))}), h('div', {class: 'oghma-gp-topic', text: str(item.topic)}),
                h('div', {class: 'oghma-gp-badges'}, h('span', {class: `oghma-gp-kind is-${kind}`, text: KIND_BADGE[kind] || kind}),
                    off ? h('span', {class: 'oghma-gp-kind is-off', text: 'Suppressed'}) : null)),
            entryCell(item),
            knownCell(item),
            whyCell(item),
            h('td', {class: 'oghma-gp-when', title: `Game day ${dayOf(item.gamets).toLocaleString()}`, text: ago(item.gamets)}),
            h('td', {}, button));
    };

    const filterLinks = (key, options, labelId) => h('div', {class: 'filter-buttons', role: 'group', 'aria-labelledby': labelId},
        h('a', {class: 'alphabet-button', href: url({[key]: '', offset: ''}), 'aria-current': filters[key] ? null : 'page', text: 'All'}),
        Object.entries(options).map(([value, text]) => h('a', {class: 'alphabet-button', href: url({[key]: value, offset: ''}), 'aria-current': filters[key] === value ? 'page' : null, text})));
    const emptyState = (filtered, playthrough) => {
        if (!playthrough) return h('div', {class: 'oghma-gp-empty'}, h('strong', {text: 'No playthrough is active.'}), h('p', {text: 'Load a save in the game and this list fills in as you play.'}));
        if (filtered) {
            return h('div', {class: 'oghma-gp-empty'}, h('strong', {text: 'No entries match.'}),
                h('p', {}, h('a', {href: ctx.url.ui('/configuration', {tab: 'oghma', view: 'gameplay'}) + '#entries', text: 'Clear search and filters'})));
        }
        return h('div', {class: 'oghma-gp-empty'},
            h('strong', {text: 'Nothing learned from play yet.'}),
            h('p', {text: 'Entries appear here within a minute of these happening in game:'}),
            h('ul', {},
                h('li', {text: 'Two named NPCs talk to each other, or travel together in your party.'}),
                h('li', {text: 'Someone names an NPC in a line, such as "Have you seen Balgruuf?"'}),
                h('li', {text: 'A named NPC dies, or someone sees you steal, pickpocket or attack.'}),
                h('li', {text: 'A game day passes after a fact: the rumor spreads.'})));
    };
    const renderRows = reply => {
        const items = Array.isArray(reply.items) ? reply.items : [];
        const total = Number.isSafeInteger(reply.total) ? reply.total : items.length;
        const filtered = Boolean(filters.kind || filters.status || filters.q);
        const search = h('form', {class: 'search-container', role: 'search'},
            h('input', {type: 'text', name: 'q', value: filters.q, placeholder: 'Search articles, names or text...', 'aria-label': 'Search entries', maxlength: '200'}),
            h('button', {type: 'submit', class: 'action-button edit', text: 'Search'}));
        search.addEventListener('submit', event => { event.preventDefault(); window.location.assign(url({q: event.currentTarget.elements.namedItem('q').value.trim(), offset: ''})); });
        const toolbar = h('div', {class: 'chim-library-toolbar'},
            h('div', {class: 'chim-library-filters'},
                h('div', {class: 'chim-library-filter'}, h('strong', {class: 'chim-library-filter-label', id: 'oghma-gp-kind-label', text: 'Kind:'}), filterLinks('kind', KINDS, 'oghma-gp-kind-label')),
                h('div', {class: 'chim-library-filter'}, h('strong', {class: 'chim-library-filter-label', id: 'oghma-gp-status-label', text: 'Status:'}), filterLinks('status', STATUSES, 'oghma-gp-status-label'))),
            h('div', {class: 'action-container'}, search));
        const holder = h('div');
        const pager = ChimLibraryList.pagerHtml({offset, size: PAGE, total, hrefFor: value => url({offset: value ? String(value) : ''}), label: 'Dynamic Oghma pagination'});
        if (items.length) {
            holder.innerHTML = ChimLibraryList.countHtml({first: offset + 1, last: offset + items.length, total, noun: total === 1 ? 'entry' : 'entries', size: PAGE, offset});
        }
        const pagerHolder = h('div');
        pagerHolder.innerHTML = pager;
        rowsBox.replaceChildren(...nodes([
            toolbar,
            items.length ? holder.firstElementChild : null,
            items.length ? h('div', {class: 'table-container', tabindex: '0', role: 'region', 'aria-label': 'Dynamic Oghma entries'},
                h('table', {class: 'oghma-entries oghma-entries--gameplay'},
                    h('thead', {}, h('tr', {}, ['Article', 'Learned', 'Known To', 'Why', 'When', 'Action'].map(text => h('th', {scope: 'col', text})))),
                    h('tbody', {}, items.map(row)))) : emptyState(filtered, str(reply.playthrough_id) !== ''),
            pagerHolder.firstElementChild,
        ]));
    };

    const start = async () => {
        controller = new AbortController();
        const query = new URLSearchParams({limit: String(PAGE), offset: String(offset), 'filter[source]': 'gameplay', 'filter[kind]': filters.kind || 'learned'});
        if (filters.status) query.set('filter[status]', filters.status);
        if (filters.q) query.set('q', filters.q);
        const [statusResult, rowsResult] = await Promise.allSettled([get('/gameplay'), get('?' + query)]);
        if (statusResult.status === 'fulfilled') {
            const latest = statusResult.value.playthrough?.latest_gamets;
            nowGamets = Number.isSafeInteger(latest) ? latest : null;
            renderSummary(statusResult.value);
            renderSettings(Array.isArray(statusResult.value.settings) ? statusResult.value.settings : []);
        } else if (statusResult.reason?.name !== 'AbortError') {
            summaryBox.replaceChildren(h('p', {class: 'oghma-alert', role: 'alert', text: statusResult.reason?.message || 'The summary could not be loaded.'}));
            settingsBox.replaceChildren();
        }
        if (rowsResult.status === 'fulfilled' && Array.isArray(rowsResult.value.items)) {
            renderRows(rowsResult.value);
        } else if (rowsResult.reason?.name !== 'AbortError') {
            rowsBox.replaceChildren(h('p', {class: 'oghma-alert', role: 'alert', text: rowsResult.reason?.message || 'The entries could not be loaded.'}),
                h('div', {class: 'button-group'}, h('a', {class: 'action-button', href: url({}), text: 'Retry'})));
        }
    };
    start();
    return () => controller?.abort();
}, {root: '.oghma-gameplay-page'});
