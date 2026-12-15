/**
 * The Oghma map tab of the NPC editor: a spider web of every Oghma article one NPC can read in the active
 * playthrough, read from GET /edit/npc/{character_id}/oghma-map (managers/OghmaManager/NpcOghmaMap.php).
 * The NPC sits in the middle with the groups of what opened each article around it; a group opens into its
 * categories and a category into its articles. What the NPC learned in play is marked, brighter when recent.
 * Read-only: nothing here writes, and nothing is read until the tab is first shown.
 */
(() => {
    'use strict';
    const SIZE = 760, MID = SIZE / 2;
    // Rings for many nodes: the first radius, the step between rings and the room each node needs on a ring.
    const RING_START = 150, RING_STEP = 66, MAX_RINGS = 4;
    const HUB_RING = 230, HUB_SPACING = 78, ITEM_SPACING = 26;
    // Up to this many articles keep their labels on screen; past it only learned ones do, the rest on hover or focus.
    const LABEL_ALL = 28, SEARCH_LIMIT = 120;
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
    // Makes an SVG element with its attributes.
    const svg = (tag, attrs = {}) => {
        const node = document.createElementNS(SVG, tag);
        for (const [key, value] of Object.entries(attrs)) node.setAttribute(key, String(value));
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

    /** Places $count nodes on as few rings as fit, inner ring first, and returns each node's point and its ring radius. */
    const ringPoints = (count, spacing, start) => {
        const points = [], radii = [];
        let placed = 0;
        for (let ring = 0; ring < MAX_RINGS && placed < count; ring++) {
            const radius = start + ring * RING_STEP;
            const room = Math.max(1, Math.floor(2 * Math.PI * radius / spacing));
            const here = Math.min(room, count - placed);
            radii.push(radius);
            // Each ring starts half a step round from the one inside it, so spokes do not overlap.
            const offset = -Math.PI / 2 + (ring % 2) * Math.PI / here;
            for (let index = 0; index < here; index++) {
                const angle = offset + 2 * Math.PI * index / here;
                points.push({x: MID + radius * Math.cos(angle), y: MID + radius * Math.sin(angle)});
            }
            placed += here;
        }
        return {points, radii};
    };

    /**
     * Draws the map's controls into the host and returns {show}; the map is read the first time show() is called.
     * Every later redraw works on the data already read, until Refresh or common knowledge reads it again.
     */
    function mount(host, {characterId, apiBase}) {
        const base = apiBase + '/npc/' + characterId + '/oghma-map';
        const status = el('p', {class: 'oghma-map-status', role: 'status', 'aria-live': 'polite'});
        const summary = el('p', {class: 'oghma-map-summary'});
        const notices = el('ul', {class: 'oghma-map-notices', hidden: true});
        const search = el('input', {type: 'search', class: 'oghma-map-search', placeholder: 'Search articles', 'aria-label': 'Search the articles this NPC knows', autocomplete: 'off', spellcheck: 'false'});
        const onlyPlay = el('input', {type: 'checkbox'});
        const onlyAdvanced = el('input', {type: 'checkbox'});
        const refresh = el('button', {type: 'button', class: 'secondary', text: 'Refresh'});
        const trail = el('nav', {class: 'oghma-map-trail', 'aria-label': 'Oghma map level'});
        const web = svg('svg', {viewBox: `0 0 ${SIZE} ${SIZE}`, class: 'oghma-map-web', role: 'group', 'aria-label': 'Oghma map'});
        const more = el('p', {class: 'oghma-map-more', hidden: true});
        const details = el('section', {class: 'oghma-map-details', 'aria-live': 'polite', 'aria-label': 'Article details'});
        const listTitle = el('h4', {class: 'oghma-map-list-title'});
        const list = el('ul', {class: 'oghma-map-list'});
        host.append(
            el('section', {class: 'npc-tab-section oghma-map', 'aria-labelledby': 'npc-oghma-map-title'},
                el('div', {class: 'npc-tab-section-head'},
                    el('div', {}, el('h3', {id: 'npc-oghma-map-title', text: 'Oghma map'}),
                        el('p', {text: 'Every Oghma article this NPC can read in the active playthrough, grouped by why. Learned in play is marked.'})),
                    refresh),
                notices,
                el('div', {class: 'oghma-map-tools'}, search,
                    el('label', {class: 'oghma-map-toggle'}, onlyPlay, ' Learned in play only'),
                    el('label', {class: 'oghma-map-toggle'}, onlyAdvanced, ' Advanced only'),
                    el('span', {class: 'oghma-map-legend', 'aria-hidden': 'true'},
                        el('span', {class: 'oghma-map-key is-recent', text: 'Recent'}),
                        el('span', {class: 'oghma-map-key is-gain', text: 'Learned in play'}),
                        el('span', {class: 'oghma-map-key is-advanced', text: 'Advanced'}))),
                summary, status,
                el('div', {class: 'oghma-map-body'},
                    el('div', {class: 'oghma-map-stage'}, trail, web, more),
                    el('aside', {class: 'oghma-map-side'}, details, listTitle, list))));

        let data = null, commonLoaded = false, generation = 0, articleGeneration = 0;
        // Where the web is: [] the NPC, [group] a group's categories, [group, category] its articles.
        let path = [];
        let selected = null;

        // Whether an article passes the Learned in play only and Advanced only filters.
        const visible = item => (!onlyPlay.checked || item.gain) && (!onlyAdvanced.checked || item.access === 'advanced');
        // The number of articles, and how many of them were learned in play and recently.
        const tally = items => ({count: items.length, gain: items.filter(item => item.gain).length, recent: items.filter(item => item.gain?.recent).length});
        // The group with this key, from the map last read.
        const groupOf = key => data.groups.find(group => group.key === key);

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
                if (mine !== generation) return;
                status.textContent = 'The Oghma map could not be read. Try Refresh.';
                refresh.disabled = false;
                return;
            }
            if (mine !== generation) return;
            refresh.disabled = false;
            if (!response.ok || !body || !Array.isArray(body.items) || !Array.isArray(body.groups)) {
                status.textContent = typeof body?.error === 'string' ? body.error : 'The Oghma map could not be read. Try Refresh.';
                return;
            }
            data = body;
            commonLoaded = withCommon;
            status.textContent = '';
            if (path.length && !groupOf(path[0])) path = [];
            showNotices();
            draw();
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

        // The nodes of the current level, each with its label, counts and what choosing it does.
        const levelNodes = () => {
            const query = search.value.trim().toLowerCase();
            const items = data.items.filter(visible);
            if (query) {
                const found = items.filter(item => title(item.topic).toLowerCase().includes(query) || item.topic.includes(query));
                return {centre: 'Search', items: found, nodes: found.map(articleNode)};
            }
            if (path.length === 0) {
                const nodes = [];
                for (const group of data.groups) {
                    const mine = items.filter(item => item.group === group.key);
                    if (group.kind === 'common' && !commonLoaded) {
                        if (onlyPlay.checked || onlyAdvanced.checked) continue;
                        nodes.push({kind: 'hub', key: group.key, label: group.label, count: group.count, gain: 0, recent: 0, open: () => load(true).then(() => go([group.key]))});
                        continue;
                    }
                    if (mine.length === 0) continue;
                    nodes.push({kind: 'hub', key: group.key, label: group.label, ...tally(mine), open: () => go([group.key])});
                }
                return {centre: data.name, items, nodes};
            }
            const inGroup = items.filter(item => item.group === path[0]);
            if (path.length === 1) {
                const byCategory = new Map();
                for (const item of inGroup) {
                    if (!byCategory.has(item.category)) byCategory.set(item.category, []);
                    byCategory.get(item.category).push(item);
                }
                // One category needs no extra level: its articles are shown at once.
                if (byCategory.size === 1) return {centre: groupOf(path[0])?.label ?? '', items: inGroup, nodes: inGroup.map(articleNode)};
                const nodes = [...byCategory].map(([category, mine]) => ({kind: 'hub', key: category, label: categoryName(category), ...tally(mine), open: () => go([path[0], category])}));
                nodes.sort((left, right) => right.gain - left.gain || right.count - left.count || left.label.localeCompare(right.label));
                return {centre: groupOf(path[0])?.label ?? '', items: inGroup, nodes};
            }
            const inCategory = inGroup.filter(item => item.category === path[1]);
            return {centre: categoryName(path[1]), items: inCategory, nodes: inCategory.map(articleNode)};
        };
        // One article as a node that opens its details.
        const articleNode = item => ({kind: 'article', key: item.topic, label: title(item.topic), item, open: () => showArticle(item)});

        // Moves the web to another level.
        const go = next => { path = next; draw(); };

        // Redraws the summary, the level trail, the web and the list for the current level, filters and search.
        const draw = () => {
            const level = levelNodes();
            const nodes = level.nodes.slice();
            if (nodes[0]?.kind === 'article') {
                nodes.sort((left, right) => Number(Boolean(right.item.gain?.recent)) - Number(Boolean(left.item.gain?.recent))
                    || Number(Boolean(right.item.gain)) - Number(Boolean(left.item.gain)) || left.label.localeCompare(right.label));
            }
            const all = tally(data.items.filter(visible));
            const common = groupOf('common');
            summary.textContent = `${number(data.total)} articles · ${number(all.gain)} learned in play (${number(all.recent)} in the last ${data.recent_days} game days)`
                + (common && !commonLoaded ? ` · ${number(common.count)} common knowledge` : '');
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
                const step = last || target === null
                    ? el('span', {class: 'oghma-map-step', 'aria-current': last ? 'location' : null, text: label})
                    : el('button', {type: 'button', class: 'oghma-map-step', text: label});
                if (!last && target !== null) step.addEventListener('click', () => { search.value = ''; go(target); });
                return index ? [el('span', {class: 'oghma-map-sep', 'aria-hidden': 'true', text: '›'}), step] : [step];
            }));
        };

        // Draws the spider web: rings of nodes round the middle, a spoke to each, learned ones marked and recent ones
        // haloed. Labels stay on for groups, small levels and learned articles; the rest show on hover or focus.
        const drawWeb = (centreLabel, nodes) => {
            const hubs = nodes[0]?.kind === 'hub';
            const shown = nodes.slice(0, Math.min(nodes.length, 250));
            const {points, radii} = hubs ? ringPoints(shown.length, HUB_SPACING, HUB_RING) : ringPoints(shown.length, ITEM_SPACING, RING_START);
            const placed = shown.slice(0, points.length);
            more.hidden = placed.length === nodes.length;
            more.textContent = `${number(nodes.length - placed.length)} more are in the list. Search to narrow the web.`;
            const layer = svg('g');
            for (const radius of radii) layer.append(svg('circle', {cx: MID, cy: MID, r: radius, class: 'oghma-map-ring'}));
            const maxCount = Math.max(1, ...placed.map(node => node.count ?? 1));
            placed.forEach((node, index) => {
                const {x, y} = points[index];
                const gain = node.kind === 'article' ? Boolean(node.item.gain) : node.gain > 0;
                const recent = node.kind === 'article' ? Boolean(node.item.gain?.recent) : node.recent > 0;
                layer.append(svg('line', {x1: MID, y1: MID, x2: x, y2: y, class: 'oghma-map-spoke' + (gain ? ' is-gain' : '')}));
                const radius = node.kind === 'hub' ? 12 + 16 * Math.sqrt(node.count / maxCount) : (node.item.access === 'advanced' ? 7 : 5.5);
                const classes = ['oghma-map-node', node.kind === 'hub' ? 'is-hub' : 'is-article'];
                if (gain) classes.push('is-gain');
                if (recent) classes.push('is-recent');
                if (node.kind === 'article' && node.item.access === 'advanced') classes.push('is-advanced');
                if (node.kind === 'article' && selected === node.key) classes.push('is-selected');
                if (node.kind === 'hub' || placed.length <= LABEL_ALL || gain) classes.push('is-labelled');
                const describe = node.kind === 'hub'
                    ? `${node.label}: ${number(node.count)} articles${node.gain ? `, ${number(node.gain)} learned in play` : ''}`
                    : `${node.label}: ${node.item.access}${gain ? ', learned in play' : ''}${recent ? ', recent' : ''}`;
                const group = svg('g', {class: classes.join(' '), tabindex: 0, role: 'button', 'aria-label': describe});
                const tip = svg('title'); tip.textContent = describe; group.append(tip);
                if (recent) group.append(svg('circle', {cx: x, cy: y, r: radius + 5, class: 'oghma-map-halo'}));
                group.append(svg('circle', {cx: x, cy: y, r: radius, class: 'oghma-map-dot'}));
                // A hub is named under its dot; an article beside it, on the side away from the middle.
                let labelAt = {x, y: y + radius + 14, 'text-anchor': 'middle'};
                if (node.kind === 'article') {
                    const right = x >= MID;
                    labelAt = {x: right ? x + radius + 5 : x - radius - 5, y: y + 4, 'text-anchor': right ? 'start' : 'end'};
                }
                const text = svg('text', {...labelAt, class: 'oghma-map-label'});
                text.textContent = (gain ? '✦ ' : '') + node.label + (node.kind === 'hub' ? ` · ${number(node.count)}` : '');
                group.append(text);
                group.addEventListener('click', node.open);
                group.addEventListener('keydown', event => { if (event.key === 'Enter' || event.key === ' ') { event.preventDefault(); node.open(); } });
                layer.append(group);
            });
            // The middle goes back up one level.
            const centre = svg('g', {class: 'oghma-map-centre', tabindex: path.length || search.value.trim() ? 0 : -1, role: path.length || search.value.trim() ? 'button' : 'img',
                'aria-label': path.length || search.value.trim() ? `${centreLabel}: back` : centreLabel});
            centre.append(svg('circle', {cx: MID, cy: MID, r: 52, class: 'oghma-map-centre-dot'}));
            centre.append(centreText(centreLabel));
            const up = () => { if (search.value.trim()) { search.value = ''; draw(); } else if (path.length) go(path.slice(0, -1)); };
            centre.addEventListener('click', up);
            centre.addEventListener('keydown', event => { if (event.key === 'Enter' || event.key === ' ') { event.preventDefault(); up(); } });
            web.replaceChildren(layer, centre);
        };

        // The middle's name on up to two lines of about 14 characters, the second shortened with "…" when longer.
        const centreText = text => {
            const words = text.split(' '), lines = [''];
            for (const word of words) {
                const line = lines[lines.length - 1];
                if (line && (line + ' ' + word).length > 14 && lines.length < 2) lines.push(word);
                else lines[lines.length - 1] = line ? line + ' ' + word : word;
            }
            const node = svg('text', {x: MID, y: MID + (lines.length === 1 ? 5 : -3), 'text-anchor': 'middle', class: 'oghma-map-centre-label'});
            lines.forEach((line, index) => {
                const span = svg('tspan', {x: MID, dy: index ? 16 : 0});
                span.textContent = line.length > 16 ? line.slice(0, 15) + '…' : line;
                node.append(span);
            });
            return node;
        };

        // The same nodes as a list beside the web, for reading and for keyboard and screen reader use.
        const drawList = (centreLabel, nodes) => {
            listTitle.textContent = nodes.length ? `${centreLabel} · ${number(nodes.length)}` : '';
            list.replaceChildren(...nodes.map(node => {
                const gain = node.kind === 'article' ? Boolean(node.item.gain) : node.gain > 0;
                const recent = node.kind === 'article' ? Boolean(node.item.gain?.recent) : node.recent > 0;
                const button = el('button', {type: 'button', class: 'oghma-map-row' + (gain ? ' is-gain' : '') + (recent ? ' is-recent' : '') + (selected === node.key && node.kind === 'article' ? ' is-selected' : '')},
                    el('span', {class: 'oghma-map-row-name', text: (gain ? '✦ ' : '') + node.label}),
                    el('span', {class: 'oghma-map-row-meta', text: node.kind === 'hub' ? number(node.count) : node.item.access}));
                button.addEventListener('click', node.open);
                return el('li', {}, button);
            }));
            if (!nodes.length) list.append(el('li', {class: 'muted', text: search.value.trim() ? 'No article matches.' : 'Nothing to show with these filters.'}));
        };

        // Shows one article as the NPC reads it, read from the server; a slower earlier answer is ignored.
        const showArticle = async item => {
            selected = item.topic;
            draw();
            const mine = ++articleGeneration;
            const heading = el('h4', {text: title(item.topic)});
            const facts = [categoryName(item.category), item.access === 'advanced' ? 'Advanced level' : 'Basic level'];
            if (item.gain) facts.push(item.gain.kind === 'knows' ? 'Learned in play: knows them' : 'Learned in play: heard a fact');
            const factLine = el('p', {class: 'oghma-map-facts', text: facts.join(' · ')});
            details.replaceChildren(heading, factLine, el('p', {class: 'muted', text: 'Loading…'}));
            let response, body;
            try {
                response = await fetch(base + '?topic=' + encodeURIComponent(item.topic), {cache: 'no-store', headers: {Accept: 'application/json'}, signal: AbortSignal.timeout(10000)});
                body = await response.json();
            } catch {
                body = null;
            }
            if (mine !== articleGeneration) return;
            const content = response?.ok && typeof body?.item?.content === 'string'
                ? el('p', {class: 'oghma-map-content', text: body.item.content})
                : el('p', {class: 'muted', text: typeof body?.error === 'string' ? body.error : 'This article could not be read.'});
            details.replaceChildren(heading, factLine, content);
        };

        refresh.addEventListener('click', () => load(commonLoaded));
        search.addEventListener('input', () => { if (data) draw(); });
        for (const box of [onlyPlay, onlyAdvanced]) box.addEventListener('change', () => { if (data) draw(); });
        details.append(el('p', {class: 'muted', text: 'Choose an article to read it as this NPC does.'}));

        let started = false;
        return {show: () => { if (!started) { started = true; load(false); } }};
    }

    window.ChimNpcOghmaMap = {mount};
})();
