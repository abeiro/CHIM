/**
 * Relationship Logs: read-only list of the relationship changes CHIM learned in the loaded save, from GET /relationship-logs.
 * The layout follows HerikaServer's ui/relationship_logs.php (stats, type filter, Time / Type / NPC / Changes & Context),
 * filtered in the browser because the route returns at most 50 changes and accepts no query options.
 */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const root = document.querySelector('.control-page');
    const content = document.querySelector('#control-content');
    if (!root || !content) return;
    const LIMIT = 50;
    const HOUR_MS = 3600000;
    const SOURCES = {dialogue_evaluation: 'Dialogue evaluation', plugin: 'Plugin'};
    const HISTORY_ENDS = ['start', 'earlier_unrecorded', 'limit'];
    const STATUSES = ['current', 'no_active_load'];
    const FAILED = 'Relationship history could not be loaded.';
    const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
    // Donor type filter: evaluations toward the player and NPC-to-NPC. Authored "Build with AI" edits are not save history.
    const TYPE_FILTERS = [['', 'All Types'], ['player', 'Evaluations'], ['npc', 'NPC-to-NPC']];
    const CHANGE_FILTERS = [['', 'All Changes'], ['up', 'Affinity increased'], ['down', 'Affinity decreased'], ['type', 'Relationship type changed']];

    const el = (tag, props = {}, ...children) => {
        const node = document.createElement(tag);
        Object.entries(props).forEach(([key, value]) => {
            if (value === null || value === undefined || value === false) return;
            if (key === 'text') node.textContent = String(value);
            else if (key === 'className') node.className = value;
            else node.setAttribute(key, value === true ? '' : String(value));
        });
        children.flat().forEach(child => { if (child !== null && child !== undefined && child !== false) node.append(child); });
        return node;
    };
    const isInt = value => Number.isSafeInteger(value);
    const isPositiveInt = value => isInt(value) && value > 0;
    const optionalText = value => value === null || typeof value === 'string';
    const named = value => typeof value === 'string' && value.trim() !== '' ? value.trim() : null;

    // Recorded UTC time split as the donor shows it: the clock in bold, the date below. Unknown shapes are shown as sent.
    const UTC_TIME = /^(\d{4})-(\d{2})-(\d{2})[T ](\d{2}:\d{2}:\d{2})(?:\.\d+)?(?:Z|\+00:00)$/;
    const timeParts = value => {
        const match = UTC_TIME.exec(value);
        if (!match || Number(match[2]) < 1 || Number(match[2]) > 12) return {clock: value, date: ''};
        return {clock: match[4], date: `${Number(match[3])} ${MONTHS[Number(match[2]) - 1]} ${match[1]}`};
    };

    const validItem = item => item !== null && typeof item === 'object'
        && typeof item.source === 'string' && isPositiveInt(item.source_character_id) && optionalText(item.source_name)
        && (item.target_kind === 'npc' || item.target_kind === 'player')
        && (item.target_character_id === null || isPositiveInt(item.target_character_id)) && optionalText(item.target_name)
        && isInt(item.before_affinity) && isInt(item.after_affinity)
        && typeof item.before_type === 'string' && typeof item.after_type === 'string'
        && (item.recorded_at === undefined || optionalText(item.recorded_at));
    const validList = data => data !== null && typeof data === 'object' && STATUSES.includes(data.status)
        && HISTORY_ENDS.includes(data.history_end) && optionalText(data.playthrough_id)
        && Array.isArray(data.items) && data.items.length <= LIMIT && data.items.every(validItem);

    const load = async () => {
        const response = await fetch(root.dataset.apiBase + '/relationship-logs', {cache: 'no-store', headers: {Accept: 'application/json'}});
        const data = await response.json().catch(() => null);
        if (!response.ok || !validList(data)) throw new Error(FAILED);
        return data;
    };

    const sourceName = item => named(item.source_name) ?? `NPC #${item.source_character_id}`;
    const targetName = item => {
        if (item.target_kind === 'player') return named(item.target_name) ?? 'Player';
        if (named(item.target_name)) return named(item.target_name);
        return item.target_character_id === null ? 'Unknown NPC' : `NPC #${item.target_character_id}`;
    };
    // Names with their catalog IDs, for the context panel where two NPCs may share a name.
    const sourceLabel = item => named(item.source_name) ? `${named(item.source_name)} (NPC #${item.source_character_id})` : `NPC #${item.source_character_id}`;
    const targetLabel = item => {
        if (item.target_kind === 'player' || item.target_character_id === null || !named(item.target_name)) return targetName(item);
        return `${named(item.target_name)} (NPC #${item.target_character_id})`;
    };
    const signed = number => {
        if (number > 0) return '+' + number;
        if (number < 0) return '−' + Math.abs(number);
        return '0';
    };
    const deltaOf = item => item.after_affinity - item.before_affinity;
    const recordedMs = item => {
        const recorded = named(item.recorded_at);
        return recorded && UTC_TIME.test(recorded) ? Date.parse(recorded.replace(' ', 'T').replace('+00:00', 'Z')) : NaN;
    };

    // Filters live in the address so a reload keeps them; unknown values fall back to All.
    const allowed = (list, value) => list.some(([key]) => key === value) ? value : '';
    const params = new URLSearchParams(window.location.search);
    const filters = {type: allowed(TYPE_FILTERS, params.get('type') ?? ''), change: allowed(CHANGE_FILTERS, params.get('change') ?? '')};
    const matches = item => {
        if (filters.type && item.target_kind !== filters.type) return false;
        if (filters.change === 'up') return deltaOf(item) > 0;
        if (filters.change === 'down') return deltaOf(item) < 0;
        if (filters.change === 'type') return item.before_type !== item.after_type;
        return true;
    };

    // One donor change line: target, signed affinity badge, type change, then the recorded values in place of a reason.
    const changeItem = item => {
        const delta = deltaOf(item);
        let tone = 'zero';
        if (delta > 0) tone = 'pos';
        else if (delta < 0) tone = 'neg';
        const typeChanged = item.before_type !== item.after_type;
        const values = `Affinity ${item.before_affinity} → ${item.after_affinity}` + (typeChanged ? '' : ` · Type ${item.after_type} (unchanged)`);
        return el('div', {className: 'rel-log-change'},
            el('strong', {text: targetName(item)}), ': ',
            el('span', {className: `rel-log-delta rel-log-delta-${tone}`, 'aria-label': `Affinity change ${signed(delta)}`, text: signed(delta)}),
            typeChanged ? el('span', {className: 'rel-log-type-change', 'aria-label': `Type ${item.before_type} to ${item.after_type}`},
                el('span', {'aria-hidden': 'true', text: '📋 '}), `${item.before_type} → ${item.after_type}`) : null,
            el('div', {className: 'rel-log-values', text: values}));
    };

    // Context is only what the change record holds; dialogue and model replies are never stored with it.
    const expanded = new Set();
    const contextPanel = (item, index) => {
        const id = `rel-log-context-${index}`;
        const open = expanded.has(index);
        const recorded = named(item.recorded_at);
        const typeText = item.before_type === item.after_type ? `${item.after_type} (unchanged)` : `${item.before_type} → ${item.after_type}`;
        const facts = [
            ['Source', SOURCES[item.source] ?? item.source],
            ['From', sourceLabel(item)],
            ['Toward', targetLabel(item)],
            ['Affinity', `${item.before_affinity} → ${item.after_affinity} (${signed(deltaOf(item))})`],
            ['Type', typeText],
            ['Recorded (UTC)', recorded ?? 'Not recorded'],
        ];
        const toggle = el('button', {type: 'button', className: 'rel-log-context-toggle', 'aria-expanded': open ? 'true' : 'false', 'aria-controls': id},
            el('span', {'aria-hidden': 'true', text: '📋 '}), open ? 'Hide Context' : 'Show Context');
        const panel = el('div', {className: 'rel-log-context', id, hidden: !open},
            el('dl', {}, facts.map(([label, value]) => el('div', {}, el('dt', {text: label}), el('dd', {text: value})))),
            el('p', {className: 'rel-log-context-note', text: 'Dialogue and evaluator replies are not stored with relationship changes.'}));
        toggle.addEventListener('click', () => {
            const show = panel.hidden;
            panel.hidden = !show;
            if (show) expanded.add(index);
            else expanded.delete(index);
            toggle.setAttribute('aria-expanded', show ? 'true' : 'false');
            toggle.lastChild.textContent = show ? 'Hide Context' : 'Show Context';
        });
        return el('div', {className: 'rel-log-context-wrapper'}, toggle, panel);
    };

    const row = (item, index) => {
        const recorded = named(item.recorded_at);
        const parts = recorded ? timeParts(recorded) : {clock: '—', date: ''};
        const toPlayer = item.target_kind === 'player';
        const npc = toPlayer ? sourceName(item) : `${sourceName(item)} → ${targetName(item)}`;
        return el('tr', {},
            el('td', {title: recorded},
                el('div', {className: 'rel-log-clock mono', text: parts.clock}),
                parts.date ? el('div', {className: 'rel-log-date', text: parts.date}) : null),
            el('td', {}, el('span', {
                className: `rel-log-type ${toPlayer ? 'rel-log-type-eval' : 'rel-log-type-npc2npc'}`,
                title: `${SOURCES[item.source] ?? item.source} ${toPlayer ? 'toward the player' : 'between NPCs'}`,
                text: toPlayer ? 'Evaluation' : 'NPC-to-NPC',
            })),
            el('td', {text: npc}),
            el('td', {className: 'rel-log-changes'}, changeItem(item), contextPanel(item, index)));
    };
    const COLUMNS = [['Time (UTC)', 'col-time'], ['Type', 'col-type'], ['NPC', 'col-npc'], ['Changes & Context', 'col-changes']];
    const table = rows => el('div', {className: 'table-container', role: 'region', tabindex: '0', 'aria-label': 'Relationship changes'},
        el('table', {className: 'rel-log-table'},
            el('colgroup', {}, COLUMNS.map(([, name]) => el('col', {className: name}))),
            el('thead', {}, el('tr', {}, COLUMNS.map(([label]) => el('th', {scope: 'col', text: label})))),
            el('tbody', {}, rows)));

    // Donor stat boxes; with a capped list, counts that may continue past it carry a "+".
    const stats = data => {
        const capped = data.history_end === 'limit';
        const since = Date.now() - HOUR_MS;
        const recent = data.items.filter(item => recordedMs(item) > since).length;
        const stat = (label, value) => el('div', {className: 'rel-log-stat'},
            el('span', {className: 'rel-log-stat-label', text: label}),
            el('div', {className: 'rel-log-stat-value', text: value}));
        return el('div', {className: 'rel-log-stats', role: 'group', 'aria-label': 'Relationship change counts'},
            stat('Recorded Changes', data.items.length + (capped ? '+' : '')),
            stat('Last Hour', recent + (capped && recent === data.items.length && recent > 0 ? '+' : '')));
    };
    const scopeLine = data => el('p', {className: 'meta-line'}, 'Playthrough: ', el('span', {className: 'mono', text: data.playthrough_id}));
    const endNote = (data, count) => {
        if (data.history_end === 'limit') return `Showing the latest ${count} changes. Older changes in this save are not listed here.`;
        if (data.history_end === 'earlier_unrecorded') return 'Changes made in this save before history recording began were not recorded.';
        return null;
    };
    const countText = (shown, total) => {
        const noun = total === 1 ? 'change' : 'changes';
        return shown === total ? `${total} recorded ${noun}.` : `Showing ${shown} of ${total} recorded ${noun}.`;
    };
    const render = data => {
        if (data.status === 'no_active_load') {
            return [el('div', {className: 'empty-state', text: 'Relationship history is unavailable for the current load. Load a save with relationship support, then refresh.'})];
        }
        const nodes = [stats(data), scopeLine(data)];
        const note = endNote(data, data.items.length);
        if (!data.items.length) {
            nodes.push(el('div', {className: 'empty-state', text: 'No relationship changes have been recorded for this save yet.'}));
            if (note) nodes.push(el('p', {className: 'meta-line', text: note}));
            return nodes;
        }
        const rows = [];
        data.items.forEach((item, index) => { if (matches(item)) rows.push(row(item, index)); });
        nodes.push(el('p', {className: 'meta-line', text: countText(rows.length, data.items.length) + (note ? ' ' + note : '')}));
        if (!rows.length) {
            nodes.push(el('div', {className: 'empty-state', text: 'No recorded changes match these filters.'}));
            return nodes;
        }
        nodes.push(el('p', {className: 'control-scroll-hint meta-line', text: 'Scroll the table sideways to see every column.'}));
        nodes.push(table(rows));
        return nodes;
    };

    const select = (name, label, options) => {
        const field = el('select', {name}, options.map(([value, text]) => el('option', {value, selected: value === filters[name], text})));
        return [el('label', {}, label, field), field];
    };
    const [typeLabel, typeSelect] = select('type', 'Type', TYPE_FILTERS);
    const [changeLabel, changeSelect] = select('change', 'Change', CHANGE_FILTERS);
    const filterForm = el('form', {className: 'control-filters', role: 'search', 'aria-label': 'Filter relationship changes'}, typeLabel, changeLabel);

    // Refresh is a link to this tab, so it still reloads without the script; with it, the list is re-read in place.
    const refresh = el('a', {className: 'btn-base btn-secondary', href: root.dataset.uiBase + '/?section=control&tab=rellogs', text: 'Refresh'});
    const status = el('p', {className: 'visually-hidden', role: 'status'});
    const results = el('div', {className: 'control-results'});
    content.replaceChildren(
        el('p', {className: 'meta-line', text: 'Relationship changes CHIM learned from dialogue on the current save timeline.'}),
        // The retention setting decides whether loading an older save returns to that save's history.
        el('p', {className: 'meta-line'}, 'Loading an older save shows the history up to that save, unless ',
            el('a', {href: root.dataset.uiBase + '/configuration?tab=settings&settings_tab=ai-memory', text: 'Never clear relationship data'}),
            ' keeps the newer changes.'),
        el('div', {className: 'control-toolbar'}, filterForm, el('div', {className: 'btn-row'}, refresh)),
        status,
        results);

    let latest = null;
    // Filtering re-renders the last loaded list in place and keeps the choice in the address bar.
    const applyFilters = () => {
        filters.type = allowed(TYPE_FILTERS, typeSelect.value);
        filters.change = allowed(CHANGE_FILTERS, changeSelect.value);
        const url = new URL(window.location.href);
        Object.entries(filters).forEach(([key, value]) => { if (value) url.searchParams.set(key, value); else url.searchParams.delete(key); });
        window.history.replaceState(window.history.state, '', url);
        refresh.href = url.pathname + url.search;
        if (!latest || latest.status !== 'current') return;
        results.replaceChildren(...render(latest));
        status.textContent = latest.items.length ? countText(latest.items.filter(matches).length, latest.items.length) : '';
    };
    filterForm.addEventListener('change', applyFilters);
    filterForm.addEventListener('submit', event => event.preventDefault());
    applyFilters();

    let sequence = 0;
    let disposed = false;
    window.addEventListener('pagehide', event => { if (!event.persisted) disposed = true; });
    const start = async () => {
        const read = ++sequence;
        latest = null;
        refresh.setAttribute('aria-disabled', 'true');
        results.setAttribute('aria-busy', 'true');
        results.replaceChildren(el('p', {className: 'meta-line', text: 'Loading relationship history…'}));
        status.textContent = 'Loading relationship history…';
        try {
            const data = await load();
            if (disposed || read !== sequence) return;
            latest = data;
            expanded.clear();
            results.replaceChildren(...render(data));
            status.textContent = data.status === 'no_active_load' ? 'Relationship history is unavailable for the current load.' : `Relationship history loaded: ${data.items.length} ${data.items.length === 1 ? 'change' : 'changes'}.`;
        } catch {
            if (disposed || read !== sequence) return;
            latest = null;
            status.textContent = '';
            results.replaceChildren(el('p', {className: 'error', role: 'alert', text: FAILED + ' Use Refresh to try again.'}));
        } finally {
            if (!disposed && read === sequence) {
                refresh.removeAttribute('aria-disabled');
                results.removeAttribute('aria-busy');
            }
        }
    };
    refresh.addEventListener('click', event => {
        event.preventDefault();
        if (refresh.getAttribute('aria-disabled') === 'true') return;
        start();
    });
    start();
})();
