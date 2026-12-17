/**
 * The Oghma map tab of the NPC editor: a spider web of every Oghma article one NPC can read in the active
 * playthrough, read from GET /edit/npc/{character_id}/oghma-map (managers/OghmaManager/NpcOghmaMap.php).
 * The NPC sits in the middle with the groups of what opened each article around it; a group opens into its
 * categories and a category into its articles. Each group kind has its own colour; orange is kept for what the
 * NPC learned in play, which pulses while recent. Read-only: nothing here writes, and nothing is read until the
 * tab is first shown.
 */
(() => {
    'use strict';
    // The canvas is wider than tall, and rings are ellipses stretched to fill it.
    const W = 1000, H = 680, MX = W / 2, MY = H / 2, STRETCH = 1.35;
    // Rings for articles: the first radius, the step between rings, how many rings and the room each node needs.
    const RING_START = 120, RING_STEP = 58, MAX_RINGS = 4, ITEM_SPACING = 26;
    // Up to this many articles keep their labels and spokes; past it only learned ones do, the rest on hover or focus.
    const LABEL_ALL = 28, MAX_NODES = 250, SEARCH_DELAY_MS = 120;
    const HOLDS = new Set(['haafingar', 'hjaalmarch', 'pale', 'winterhold', 'eastmarch', 'rift', 'falkreath', 'reach', 'whiterun', 'solstheim']);
    const CATEGORY_NAMES = {npcs: 'People', locationother: 'Other places', '': 'Uncategorised'};
    const SVG = 'http://www.w3.org/2000/svg';

    // Makes an HTML element with its attributes and children; text is set as text, never as markup.
    const el = (tag, attrs = {}, ...children) => {
        const node = document.createElement(tag);
        for (const [key, value] of Object.entries(attrs)) {
            if (value === null || value === undefined || value === false) continue;
            if (key === 'class') node.className = value;
            else if (key === 'text') node.textContent = value;
            else node.setAttribute(key, value === true ? '' : value);
        }
        node.append(...children.filter(child => child !== null && child !== undefined && child !== false));
        return node;
    };
    // Makes an SVG element with its attributes and children.
    const svg = (tag, attrs = {}, ...children) => {
        const node = document.createElementNS(SVG, tag);
        for (const [key, value] of Object.entries(attrs)) node.setAttribute(key, String(value));
        node.append(...children);
        return node;
    };
    // A topic as a reader sees it: "maven_black-briar" is "Maven Black-briar".
    const title = topic => topic.split('_').filter(Boolean).map(word => word.charAt(0).toUpperCase() + word.slice(1)).join(' ');
    // A category as a reader sees it; a hold's category holds its places.
    const categoryName = category => {
        if (category in CATEGORY_NAMES) return CATEGORY_NAMES[category];
        return HOLDS.has(category) ? title(category) + ' places' : title(category);
    };
    // A count with the reader's thousands separator.
    const number = value => value.toLocaleString();

    /**
     * Places $count nodes on as few elliptical rings as fit, inner ring first, and returns each node's point, the
     * radii used and how many nodes the first ring holds. Each ring starts half a step round from the one inside it, so spokes do not overlap.
     */
    const ringPoints = (count, spacing, start) => {
        const points = [], radii = [];
        let placed = 0, first = 0;
        for (let ring = 0; ring < MAX_RINGS && placed < count; ring++) {
            const radius = start + ring * RING_STEP;
            // About the length of the stretched ring.
            const room = Math.max(1, Math.floor(2 * Math.PI * radius * (1 + STRETCH) / 2 / spacing));
            const here = Math.min(room, count - placed);
            if (ring === 0) first = here;
            radii.push(radius);
            const offset = -Math.PI / 2 + (ring % 2) * Math.PI / here;
            for (let index = 0; index < here; index++) {
                const angle = offset + 2 * Math.PI * index / here;
                points.push({x: MX + radius * STRETCH * Math.cos(angle), y: MY + radius * Math.sin(angle)});
            }
            placed += here;
        }
        return {points, radii, first};
    };

    /**
     * Draws the map's controls into the host and returns {show}; the map is read the first time show() is called.
     * Later redraws use the data already read, until Refresh or opening common knowledge reads it again.
     */
    function mount(host, {characterId, apiBase}) {
        const base = apiBase + '/npc/' + characterId + '/oghma-map';
        const status = el('p', {class: 'oghma-map-status', role: 'status', 'aria-live': 'polite'});
        const summary = el('p', {class: 'oghma-map-summary'});
        const notices = el('ul', {class: 'oghma-map-notices', hidden: true});
        const search = el('input', {type: 'search', class: 'oghma-map-search', placeholder: 'Search articles', 'aria-label': 'Search the articles this NPC knows', autocomplete: 'off', spellcheck: 'false'});
        const onlyPlay = el('input', {type: 'checkbox'});
        const onlyAdvanced = el('input', {type: 'checkbox'});
        const refresh = el('button', {type: 'button', class: 'secondary chim-btn-sm', text: 'Refresh'});
        const trail = el('nav', {class: 'oghma-map-trail', 'aria-label': 'Oghma map level'});
        const web = svg('svg', {viewBox: `0 0 ${W} ${H}`, class: 'oghma-map-web', role: 'group', 'aria-label': 'Oghma map'});
        // The fixed backdrop: a soft orange glow in the middle and the centre's fill.
        web.append(svg('defs', {},
            svg('radialGradient', {id: 'oghma-map-glow'},
                svg('stop', {offset: '0%', 'stop-color': 'rgba(242,124,17,.12)'}),
                svg('stop', {offset: '45%', 'stop-color': 'rgba(242,124,17,.035)'}),
                svg('stop', {offset: '70%', 'stop-color': 'rgba(242,124,17,0)'})),
            svg('radialGradient', {id: 'oghma-map-core'},
                svg('stop', {offset: '0%', 'stop-color': '#3a2614'}),
                svg('stop', {offset: '100%', 'stop-color': '#201a14'}))),
        svg('rect', {width: W, height: H, fill: 'url(#oghma-map-glow)'}));
        const stage = svg('g');
        web.append(stage);
        // Apocrypha behind the web, from Skyrim's own textures (assets/oghma-map/SOURCES.md): the sky and book stacks,
        // the Oghma Infinium faint in the middle and black ink creeping in from the top and bottom edges.
        const backdrop = el('div', {class: 'oghma-map-backdrop', 'aria-hidden': 'true'},
            el('div', {class: 'oghma-map-plate'}), el('div', {class: 'oghma-map-tome'}),
            el('div', {class: 'oghma-map-ooze is-top'}), el('div', {class: 'oghma-map-ooze is-bottom'}));
        const empty = el('p', {class: 'oghma-map-void', hidden: true});
        const more = el('p', {class: 'oghma-map-more', hidden: true});
        const details = el('section', {class: 'oghma-map-details', 'aria-live': 'polite', 'aria-label': 'Article details'});
        const listTitle = el('h4', {class: 'oghma-map-list-title'});
        const list = el('ul', {class: 'oghma-map-list'});
        // The legend draws each mark as the web draws it.
        const key = (label, ...marks) => el('span', {class: 'oghma-map-key'}, svg('svg', {viewBox: '0 0 20 20', width: 18, height: 18, 'aria-hidden': 'true'}, ...marks), label);
        const legend = el('span', {class: 'oghma-map-legend'},
            key('Learned in play', svg('circle', {cx: 10, cy: 10, r: 6, class: 'oghma-map-key-gain'})),
            key('Recent', svg('circle', {cx: 10, cy: 10, r: 5, class: 'oghma-map-key-gain'}), svg('circle', {cx: 10, cy: 10, r: 8.5, class: 'oghma-map-key-halo'})),
            key('Advanced', svg('circle', {cx: 10, cy: 10, r: 5.5, class: 'oghma-map-key-advanced'})),
            key('Has learned items', svg('circle', {cx: 10, cy: 10, r: 5.5, class: 'oghma-map-key-hub'}), svg('circle', {cx: 10, cy: 10, r: 8.5, class: 'oghma-map-key-ring'})));
        // One toolbar above the web; the level trail and the legend sit on the web itself. The tab names the map, so
        // its heading is for assistive technology only.
        host.append(
            el('section', {class: 'npc-tab-section oghma-map', 'aria-labelledby': 'npc-oghma-map-title'},
                el('h3', {id: 'npc-oghma-map-title', class: 'visually-hidden', text: 'Oghma map'}),
                notices,
                el('div', {class: 'oghma-map-tools', title: 'Every Oghma article this NPC can read in the active playthrough, grouped by why.'},
                    search,
                    el('span', {class: 'oghma-map-filters'},
                        el('label', {class: 'oghma-map-toggle'}, onlyPlay, ' Learned in play only'),
                        el('label', {class: 'oghma-map-toggle'}, onlyAdvanced, ' Advanced only')),
                    el('span', {class: 'oghma-map-meta'}, summary, refresh)),
                status,
                el('div', {class: 'oghma-map-body'},
                    el('div', {class: 'oghma-map-stage'}, backdrop, web, trail, empty, legend, more),
                    el('aside', {class: 'oghma-map-side'}, details, listTitle, list))));

        let data = null, commonLoaded = false, generation = 0, articleGeneration = 0;
        // Where the web is: [] the NPC, [group] a group's categories, [group, category] its articles.
        let path = [];
        let selected = null, lastLevel = null;

        // Whether an article passes the Learned in play only and Advanced only filters.
        const visible = item => (!onlyPlay.checked || item.gain) && (!onlyAdvanced.checked || item.access === 'advanced');
        // The number of articles, and how many of them were learned in play and recently.
        const tally = items => ({count: items.length, gain: items.filter(item => item.gain).length, recent: items.filter(item => item.gain?.recent).length});
        // The group with this key, from the map last read.
        const groupOf = key => data.groups.find(group => group.key === key);
        // The colour kind of a group: hold, faction, name, tag, knowall, common or play.
        const kindOf = groupKey => groupOf(groupKey)?.kind ?? 'tag';

        // Reads the map, with common knowledge listed when asked, and redraws it. A slower earlier read that
        // answers after a newer one is ignored.
        const load = async withCommon => {
            const mine = ++generation;
            status.textContent = withCommon ? 'Loading common knowledge…' : 'Reading what this NPC knows…';
            refresh.disabled = true;
            let response, body;
            try {
                response = await fetch(base + (withCommon ? '?common=1' : ''), {cache: 'no-store', headers: {Accept: 'application/json'}, signal: AbortSignal.timeout(20000)});
                body = await response.json();
            } catch {
                if (mine !== generation) return false;
                status.textContent = 'The Oghma map could not be read. Try Refresh.';
                refresh.disabled = false;
                return false;
            }
            if (mine !== generation) return false;
            refresh.disabled = false;
            if (!response.ok || !body || !Array.isArray(body.items) || !Array.isArray(body.groups)) {
                status.textContent = typeof body?.error === 'string' ? body.error : 'The Oghma map could not be read. Try Refresh.';
                return false;
            }
            data = body;
            commonLoaded = withCommon;
            status.textContent = '';
            if (path.length && !groupOf(path[0])) path = [];
            showNotices();
            draw();
            return true;
        };

        // Says why parts of the map may be missing: Oghma off, no own article, or no learning from play.
        const showNotices = () => {
            const lines = [];
            if (!data.oghma_enabled) lines.push('Oghma is off for this NPC, so none of this reaches its prompts.');
            if (!data.own_topics.length) lines.push('This NPC has no Oghma article of its own, so it has no name tag: it is not listed among the people who know someone, and learns no names in play.');
            if (!data.gameplay) lines.push('Gameplay Dynamic Oghma is off or in shadow mode, so nothing learned in play is shown.');
            else if (!data.learns) lines.push('This NPC does not learn from play, so gameplay facts are left out.');
            notices.replaceChildren(...lines.map(text => el('li', {text})));
            notices.hidden = lines.length === 0;
        };

        // The nodes of the current level, each with its label, colour kind, counts and what choosing it does.
        const levelNodes = items => {
            const query = search.value.trim().toLowerCase();
            if (query) {
                const found = items.filter(item => title(item.topic).toLowerCase().includes(query) || item.topic.includes(query));
                return {centre: 'Search', nodes: found.map(articleNode)};
            }
            if (path.length === 0) {
                const nodes = [];
                for (const group of data.groups) {
                    const mine = items.filter(item => item.group === group.key);
                    if (group.kind === 'common' && !commonLoaded) {
                        if (onlyPlay.checked || onlyAdvanced.checked) continue;
                        nodes.push({kind: 'hub', key: group.key, tint: group.kind, label: group.label, count: group.count, gain: 0, recent: 0,
                            open: async () => { if (await load(true)) go([group.key]); }});
                        continue;
                    }
                    if (mine.length === 0) continue;
                    nodes.push({kind: 'hub', key: group.key, tint: group.kind, label: group.label, ...tally(mine), open: () => go([group.key])});
                }
                return {centre: data.name, nodes};
            }
            const inGroup = items.filter(item => item.group === path[0]);
            const tint = kindOf(path[0]);
            if (path.length === 1) {
                const byCategory = new Map();
                for (const item of inGroup) {
                    if (!byCategory.has(item.category)) byCategory.set(item.category, []);
                    byCategory.get(item.category).push(item);
                }
                // One category needs no extra level: its articles are shown at once.
                if (byCategory.size === 1) return {centre: groupOf(path[0])?.label ?? '', nodes: inGroup.map(articleNode)};
                const nodes = [...byCategory].map(([category, mine]) => ({kind: 'hub', key: category, tint, label: categoryName(category), ...tally(mine), open: () => go([path[0], category])}));
                nodes.sort((left, right) => right.gain - left.gain || right.count - left.count || left.label.localeCompare(right.label));
                return {centre: groupOf(path[0])?.label ?? '', nodes};
            }
            const inCategory = inGroup.filter(item => item.category === path[1]);
            return {centre: categoryName(path[1]), nodes: inCategory.map(articleNode)};
        };
        // One article as a node that opens its details, coloured by the group it is in.
        const articleNode = item => ({kind: 'article', key: item.topic, tint: kindOf(item.group), label: title(item.topic), item,
            gain: item.gain ? 1 : 0, recent: item.gain?.recent ? 1 : 0, open: () => showArticle(item)});

        // Moves the web to another level.
        const go = next => { path = next; draw(); };

        // Redraws the summary, the level trail, the web and the list for the current level, filters and search.
        // The web flies out from the middle only when the level changed, not when a filter or the search did.
        const draw = () => {
            const items = data.items.filter(visible);
            const level = levelNodes(items);
            const nodes = level.nodes;
            if (nodes[0]?.kind === 'article') {
                nodes.sort((left, right) => right.recent - left.recent || right.gain - left.gain || left.label.localeCompare(right.label));
            }
            const all = tally(items);
            const common = groupOf('common');
            summary.textContent = `${number(data.total)} articles · ${number(all.gain)} learned in play`;
            summary.title = `${number(all.recent)} learned in the last ${data.recent_days} game days`
                + (common && !commonLoaded ? `; ${number(common.count)} are common knowledge` : '');
            const levelKey = search.value.trim() ? 'search' : path.join('/');
            web.classList.toggle('is-entering', levelKey !== lastLevel);
            lastLevel = levelKey;
            drawTrail();
            drawWeb(level.centre, nodes);
            drawList(level.centre, nodes);
        };

        // The path from the NPC to the current level; every earlier step goes back to it.
        const drawTrail = () => {
            const steps = [[data.name, []]];
            if (search.value.trim()) steps.push(['Search', null]);
            else {
                if (path[0]) steps.push([groupOf(path[0])?.label ?? path[0], [path[0]]]);
                if (path[1] !== undefined) steps.push([categoryName(path[1]), path.slice(0, 2)]);
            }
            trail.replaceChildren(...steps.flatMap(([label, target], index) => {
                const last = index === steps.length - 1;
                let step;
                if (last || target === null) step = el('span', {class: 'oghma-map-step', 'aria-current': last ? 'location' : null, text: label});
                else {
                    step = el('button', {type: 'button', class: 'oghma-map-step chim-btn-ghost chim-btn-sm', text: label});
                    step.addEventListener('click', () => { search.value = ''; go(target); });
                }
                return index ? [el('span', {class: 'oghma-map-sep', 'aria-hidden': 'true', text: '›'}), step] : [step];
            }));
        };

        // Draws one node: its spoke, a halo when recent, its dot, the count inside a hub and its label. Hubs are sized
        // by their share of the level; articles are small, larger when learned.
        const nodeGroup = (node, point, index, total, levelTotal) => {
            const {x, y} = point;
            const article = node.kind === 'article';
            const classes = ['oghma-map-node', article ? 'is-article' : 'is-hub', 'kind-' + node.tint];
            if (node.gain) classes.push('is-gain');
            if (node.recent) classes.push('is-recent');
            if (article && node.item.access === 'advanced') classes.push('is-advanced');
            if (article && selected === node.key) classes.push('is-selected');
            if (!article || total <= LABEL_ALL || node.gain) classes.push('is-labelled');
            let describe = `${node.label}: ${number(node.count ?? 0)} articles${node.gain ? `, ${number(node.gain)} learned in play` : ''}`;
            if (article) describe = `${node.label}: ${node.item.access}${node.gain ? ', learned in play' : ''}${node.recent ? ', recent' : ''}`;
            const group = svg('g', {class: classes.join(' '), tabindex: 0, role: 'button', 'aria-label': describe, 'data-key': node.key, style: `--i:${Math.min(index, 60)}`},
                svg('title', {}));
            group.firstChild.textContent = describe;
            group.append(svg('line', {x1: MX, y1: MY, x2: x, y2: y, class: 'oghma-map-spoke'}));
            let radius = 4.5;
            if (!article) radius = 22 + 26 * Math.sqrt(node.count / levelTotal);
            else if (node.recent) radius = 9;
            else if (node.gain) radius = 8;
            if (node.recent) group.append(svg('circle', {cx: x, cy: y, r: radius + 3, class: 'oghma-map-halo'}));
            if (!article && node.gain) group.append(svg('circle', {cx: x, cy: y, r: radius + 5, class: 'oghma-map-gain-ring'}));
            group.append(svg('circle', {cx: x, cy: y, r: radius, class: 'oghma-map-dot'}));
            if (!article) {
                const count = svg('text', {x, y: y + 4.5, 'text-anchor': 'middle', class: 'oghma-map-count'});
                count.textContent = number(node.count);
                group.append(count);
            }
            // A hub is named under its dot; an article beside it, on the side away from the middle.
            let labelAt = {x, y: y + radius + (node.gain ? 24 : 19), 'text-anchor': 'middle'};
            if (article) {
                const right = x >= MX;
                labelAt = {x: right ? x + radius + 6 : x - radius - 6, y: y + 4, 'text-anchor': right ? 'start' : 'end'};
            }
            const text = svg('text', {...labelAt, class: 'oghma-map-label'});
            text.textContent = (node.gain && article ? '✦ ' : '') + node.label;
            group.append(text);
            group.addEventListener('click', node.open);
            group.addEventListener('keydown', event => { if (event.key === 'Enter' || event.key === ' ') { event.preventDefault(); node.open(); } });
            group.addEventListener('mouseenter', () => hot(node.key, true));
            group.addEventListener('mouseleave', () => hot(node.key, false));
            return group;
        };

        // Draws the web: rings of nodes round the middle, a spoke to each. A dense level hides plain spokes and labels
        // until hovered; the middle goes back up one level.
        const drawWeb = (centreLabel, nodes) => {
            const hubs = nodes[0]?.kind === 'hub';
            const shown = nodes.slice(0, MAX_NODES);
            let layout;
            if (hubs) {
                let radius = 230;
                if (shown.length <= 4) radius = 190;
                layout = ringPoints(shown.length, 1, radius);
            } else layout = ringPoints(shown.length, ITEM_SPACING, RING_START);
            const placed = hubs ? shown.slice(0, layout.points.length) : spread(shown.slice(0, layout.points.length), layout.first);
            more.hidden = placed.length === nodes.length;
            empty.hidden = nodes.length > 0;
            empty.textContent = nothingShown();
            more.textContent = `${number(nodes.length - placed.length)} more are in the list. Search to narrow the web.`;
            web.classList.toggle('is-dense', !hubs && placed.length > LABEL_ALL);
            const levelTotal = Math.max(1, placed.reduce((sum, node) => sum + (node.count ?? 0), 0));
            const rings = layout.radii.map(radius => svg('ellipse', {cx: MX, cy: MY, rx: radius * STRETCH, ry: radius, class: 'oghma-map-ring'}));
            const groups = placed.map((node, index) => nodeGroup(node, layout.points[index], index, placed.length, levelTotal));
            const back = path.length > 0 || search.value.trim() !== '';
            const centre = svg('g', {class: 'oghma-map-centre', tabindex: back ? 0 : -1, role: back ? 'button' : 'img', 'aria-label': back ? `${centreLabel}: back` : centreLabel},
                svg('circle', {cx: MX, cy: MY, r: 56, class: 'oghma-map-centre-dot'}), centreText(centreLabel, back));
            const up = () => {
                if (search.value.trim()) { search.value = ''; draw(); }
                else if (path.length) go(path.slice(0, -1));
            };
            centre.addEventListener('click', up);
            centre.addEventListener('keydown', event => { if (event.key === 'Enter' || event.key === ' ') { event.preventDefault(); up(); } });
            // Learned nodes are drawn last, so no plain dot covers their labels.
            const plain = groups.filter(group => !group.classList.contains('is-gain'));
            const learned = groups.filter(group => group.classList.contains('is-gain'));
            stage.replaceChildren(...rings, ...plain, ...learned, centre);
        };

        // Orders articles so the learned ones (sorted first) sit evenly round the first ring instead of side by side,
        // where their labels would cover each other; the rest keep their order in the free places.
        const spread = (nodes, first) => {
            const learned = nodes.filter(node => node.gain), rest = nodes.filter(node => !node.gain);
            if (learned.length < 2 || learned.length > first) return nodes;
            const order = new Array(nodes.length).fill(null);
            learned.forEach((node, index) => { order[Math.floor(index * first / learned.length)] = node; });
            let next = 0;
            return order.map(node => node ?? rest[next++]);
        };

        // The middle's name on up to two lines of about 14 characters, the second shortened with "…" when longer,
        // and "‹ back" under it when the middle goes back up.
        const centreText = (text, back) => {
            const lines = [''];
            for (const word of text.split(' ')) {
                const line = lines[lines.length - 1];
                if (line && (line + ' ' + word).length > 14 && lines.length < 2) lines.push(word);
                else lines[lines.length - 1] = line ? line + ' ' + word : word;
            }
            const rows = lines.length + (back ? 1 : 0);
            const node = svg('text', {x: MX, y: MY + 5 - (rows - 1) * 8, 'text-anchor': 'middle', class: 'oghma-map-centre-label'});
            lines.forEach((line, index) => {
                const span = svg('tspan', {x: MX, dy: index ? 16 : 0});
                span.textContent = line.length > 16 ? line.slice(0, 15) + '…' : line;
                node.append(span);
            });
            if (back) {
                const hint = svg('tspan', {x: MX, dy: 16, class: 'oghma-map-back'});
                hint.textContent = '‹ back';
                node.append(hint);
            }
            return node;
        };

        // What the web and the list say when a level shows nothing.
        const nothingShown = () => search.value.trim() ? 'No article matches.' : 'Nothing to show with these filters.';

        // The same nodes as a list beside the web, for reading and for keyboard and screen reader use.
        const drawList = (centreLabel, nodes) => {
            listTitle.textContent = nodes.length ? `${centreLabel} · ${number(nodes.length)}` : '';
            list.replaceChildren(...nodes.map(node => {
                const classes = ['oghma-map-row', 'kind-' + node.tint, node.kind === 'hub' ? 'is-hub' : 'is-article'];
                if (node.gain) classes.push('is-gain');
                if (node.recent) classes.push('is-recent');
                if (node.kind === 'article' && selected === node.key) classes.push('is-selected');
                const button = el('button', {type: 'button', class: 'oghma-map-row-button chim-btn-ghost chim-btn-sm'},
                    el('span', {class: 'oghma-map-row-name', text: (node.gain && node.kind === 'article' ? '✦ ' : '') + node.label}),
                    el('span', {class: 'oghma-map-row-meta', text: node.kind === 'hub' ? number(node.count) : node.item.access}));
                button.addEventListener('click', node.open);
                const row = el('li', {class: classes.join(' '), 'data-key': node.key}, button);
                row.addEventListener('mouseenter', () => hot(node.key, true, false));
                row.addEventListener('mouseleave', () => hot(node.key, false, false));
                return row;
            }));
            if (!nodes.length) list.append(el('li', {class: 'oghma-map-empty', text: nothingShown()}));
        };

        // Lights a node in the web and its row in the list together; from the web, the row is scrolled into the list's view.
        const hot = (nodeKey, on, scroll = true) => {
            const selector = `[data-key="${CSS.escape(nodeKey)}"]`;
            stage.querySelector(selector)?.classList.toggle('is-hot', on);
            const row = list.querySelector(selector);
            row?.classList.toggle('is-hot', on);
            if (on && scroll && row) {
                if (row.offsetTop < list.scrollTop) list.scrollTop = row.offsetTop;
                else if (row.offsetTop + row.offsetHeight > list.scrollTop + list.clientHeight) list.scrollTop = row.offsetTop + row.offsetHeight - list.clientHeight;
            }
        };

        // Marks the chosen article in the web and the list without redrawing, so focus stays where it was.
        const select = topic => {
            selected = topic;
            for (const node of host.querySelectorAll('.is-selected')) node.classList.remove('is-selected');
            for (const node of host.querySelectorAll(`[data-key="${CSS.escape(topic)}"]`)) node.classList.add('is-selected');
        };

        // Shows one article as the NPC reads it, read from the server; a slower earlier answer is ignored.
        const showArticle = async item => {
            select(item.topic);
            const mine = ++articleGeneration;
            const heading = el('h4', {class: 'kind-' + kindOf(item.group), text: title(item.topic)});
            const facts = [categoryName(item.category), item.access === 'advanced' ? 'Advanced level' : 'Basic level'];
            if (item.gain) facts.push(item.gain.kind === 'knows' ? '✦ Learned in play: knows them' : '✦ Learned in play: heard a fact');
            const factLine = el('p', {class: 'oghma-map-facts' + (item.gain ? ' is-gain' : ''), text: facts.join(' · ')});
            details.replaceChildren(heading, factLine, el('p', {class: 'oghma-map-loading', text: 'Loading…'}));
            let response, body;
            try {
                response = await fetch(base + '?topic=' + encodeURIComponent(item.topic), {cache: 'no-store', headers: {Accept: 'application/json'}, signal: AbortSignal.timeout(10000)});
                body = await response.json();
            } catch {
                body = null;
            }
            if (mine !== articleGeneration) return;
            let content = el('p', {class: 'oghma-map-loading', text: typeof body?.error === 'string' ? body.error : 'This article could not be read.'});
            if (response?.ok && typeof body?.item?.content === 'string') content = el('p', {class: 'oghma-map-content', text: body.item.content});
            details.replaceChildren(heading, factLine, content);
        };

        let searchTimer = 0;
        refresh.addEventListener('click', () => load(commonLoaded));
        search.addEventListener('input', () => {
            clearTimeout(searchTimer);
            searchTimer = setTimeout(() => { if (data) draw(); }, SEARCH_DELAY_MS);
        });
        for (const box of [onlyPlay, onlyAdvanced]) box.addEventListener('change', () => { if (data) draw(); });
        details.append(el('p', {class: 'oghma-map-loading', text: 'Choose an article to read it as this NPC does.'}));

        let started = false;
        return {show: () => { if (!started) { started = true; load(false); } }};
    }

    // The backdrop's ink stops moving while the browser tab is hidden.
    document.addEventListener('visibilitychange', () => {
        for (const map of document.querySelectorAll('.oghma-map')) map.classList.toggle('is-paused', document.hidden);
    });

    window.ChimNpcOghmaMap = {mount};
})();
