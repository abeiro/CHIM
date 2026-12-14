/** World State (Oghma Infinium → World State tab): where the active playthrough stands, read from Quest Oghma's milestones.
    - a summary strip: how the Civil War stands, which side holds how many holds, main quest progress and events reached;
    - the Civil War hold map: each hold's side, and whether it changed hands;
    - one card per story (Civil War, Main Quest, DLC, guilds, notable deaths) listing its events, filterable by
      All / Happened / Not yet. Each event shows the text NPCs learn when it happens.
    Read only. Every value enters the page as a text node or an attribute value, never as markup. */
ChimUi.page('oghma-world-state', ctx => {
    'use strict';
    const root = ctx.root;
    const h = ctx.h;
    const GAME_DAY = 10000000;
    const $ = selector => root.querySelector(selector);
    const alertBox = $('[data-ws-alert]');
    const summaryBox = $('[data-ws-summary]');
    const holdsBox = $('[data-ws-holds]');
    const sectionsBox = $('[data-ws-sections]');
    const SIDES = {imperial: 'Imperial', sons: 'Stormcloak'};
    const WAR = {imperial: ['is-imperial', 'Imperial victory'], sons: ['is-sons', 'Stormcloak victory'], truce: ['is-truce', 'Truce after the peace council'],
        war: ['is-war', 'Civil War ongoing']};
    const SHOW = {'': 'All', reached: 'Happened', waiting: 'Not yet'};
    const params = new URLSearchParams(window.location.search);
    const asked = params.get('show') ?? '';
    let show = Object.hasOwn(SHOW, asked) ? asked : '';
    let controller = null;
    let data = null;
    const str = value => typeof value === 'string' || typeof value === 'number' ? String(value) : '';
    const day = gamets => Number.isSafeInteger(gamets) ? `Day ${Math.floor(gamets / GAME_DAY).toLocaleString()}` : '';
    const playerText = text => {
        const parts = str(text).split('{{player}}');
        return parts.flatMap((part, index) => index === 0 ? [part] : [h('em', {class: 'oghma-ws-player', text: 'you'}), part]);
    };

    const selected = document.querySelector('.config-navigation [data-entity="oghma-custom"]');
    selected?.classList.add('active'); selected?.closest('.tab-group')?.classList.add('active'); selected?.setAttribute('aria-current', 'page');

    // Summary strip: the war's state badge, the latest main quest step and four counts.
    const renderSummary = () => {
        const s = data.summary ?? {};
        const war = WAR[s.civil_war] ?? WAR.war;
        const main = s.main_quest ?? {};
        const tile = (value, label, cls = '') => h('div', {class: `oghma-ws-tile ${cls}`},
            h('span', {class: 'oghma-ws-tile-value', text: str(value)}), h('span', {class: 'oghma-ws-tile-label', text: label}));
        summaryBox.replaceChildren(
            h('div', {class: 'oghma-ws-state'},
                h('span', {class: `oghma-ws-badge ${war[0]}`, text: war[1]}),
                h('span', {class: 'oghma-ws-main', text: main.latest ? `Main quest: ${main.latest}` : 'Main quest not started'}),
                data.playthrough_active ? null : h('span', {class: 'oghma-muted', text: 'No playthrough is active. Load a save in the game first.'})),
            h('div', {class: 'oghma-ws-tiles'},
                tile(Number(s.holds?.imperial) || 0, 'Imperial Holds', 'is-imperial'),
                tile(Number(s.holds?.sons) || 0, 'Stormcloak Holds', 'is-sons'),
                tile(`${Number(main.reached) || 0}/${Number(main.total) || 0}`, 'Main Quest'),
                tile(`${Number(s.reached) || 0}/${Number(s.total) || 0}`, 'Events Reached')));
    };

    // Hold map: one tile per Civil War hold, coloured by the side that holds it; the tooltip is what NPCs learned.
    const renderHolds = () => {
        const holds = Array.isArray(data.holds) ? data.holds : [];
        holdsBox.replaceChildren(...(holds.length ? [
            h('h2', {class: 'oghma-ws-heading', text: 'Civil War Holds'}),
            h('ul', {class: 'oghma-ws-hold-grid'}, holds.map(hold => {
                const side = SIDES[hold.side] ? hold.side : '';
                let note = 'Since the war began';
                if (hold.changed) note = `Taken ${day(hold.gamets) ? 'on ' + day(hold.gamets) : ''}`.trim();
                else if (Number.isSafeInteger(hold.gamets)) note = `Retaken on ${day(hold.gamets)}`;
                return h('li', {class: `oghma-ws-hold ${side ? 'is-' + side : ''}${hold.changed ? ' is-changed' : ''}`, title: str(hold.text) || null},
                    h('span', {class: 'oghma-ws-hold-name', text: str(hold.name)}),
                    h('span', {class: 'oghma-ws-hold-side', text: SIDES[side] || 'Unknown'}),
                    h('span', {class: 'oghma-ws-hold-note', text: note}));
            })),
        ] : []));
    };

    // All / Happened / Not yet buttons; the choice is kept in the address (?show=) without reloading.
    const filterBar = () => h('div', {class: 'oghma-ws-filter', role: 'group', 'aria-label': 'Show events'},
        Object.entries(SHOW).map(([value, label]) => {
            const button = h('button', {type: 'button', class: `btn-base oghma-ws-filter-button${show === value ? ' is-active' : ''}`,
                'aria-pressed': show === value ? 'true' : 'false', text: label});
            button.addEventListener('click', () => {
                show = value;
                const next = new URL(window.location.href);
                if (value) next.searchParams.set('show', value); else next.searchParams.delete('show');
                window.history.replaceState(null, '', next);
                renderSections();
                sectionsBox.querySelector('.oghma-ws-filter-button.is-active')?.focus();
            });
            return button;
        }));

    // One card per story; each event shows whether it happened, when, and the text NPCs learn from it.
    const renderSections = () => {
        const sections = Array.isArray(data.sections) ? data.sections : [];
        const cards = sections.map(section => {
            const states = Array.isArray(section.states) ? section.states : [];
            const shown = states.filter(state => show === '' || (show === 'reached') === (state.reached === true));
            if (!shown.length) return null;
            return h('section', {class: 'oghma-ws-card', 'aria-label': str(section.title)},
                h('h3', {}, h('span', {text: str(section.title)}),
                    h('span', {class: 'oghma-ws-count', text: `${states.filter(state => state.reached === true).length}/${states.length}`})),
                h('ul', {class: 'oghma-ws-states'}, shown.map(state => h('li', {class: `oghma-ws-event${state.reached ? ' is-reached' : ''}`},
                    h('div', {class: 'oghma-ws-event-head'},
                        h('span', {class: `oghma-ws-mark${state.reached ? ' is-reached' : ''}`, text: state.reached ? 'Happened' : 'Not yet'}),
                        h('span', {class: 'oghma-ws-label', text: str(state.label)}),
                        state.reached ? h('span', {class: 'oghma-ws-when', text: day(state.gamets)}) : null),
                    state.text ? h('p', {class: 'oghma-ws-text'}, playerText(state.text)) : null))));
        }).filter(Boolean);
        sectionsBox.replaceChildren(filterBar(), cards.length ? h('div', {class: 'oghma-ws-cards'}, cards)
            : h('p', {class: 'oghma-ws-empty', text: show === 'reached' ? 'Nothing tracked has happened in this playthrough yet.' : 'Every tracked event has happened.'}),
        h('p', {class: 'oghma-muted', text: 'Read from the quest stages, deaths and hold changes the game reports to Quest Oghma. Loading an earlier save rolls them back.'}));
    };

    // Loads the world state once and renders it, or shows the error with a Retry link.
    const start = async () => {
        controller = new AbortController();
        try {
            const response = await ctx.api.send(ctx.url.edit('/oghma-updates/world-state'), {signal: controller.signal}).catch(error => { throw error.cause || error; });
            if (response.status === 403) throw new Error('Open this page from this server or sign in to view it.');
            if (!response.ok || response.data === null || typeof response.data !== 'object') {
                throw new Error(typeof response.data?.error === 'string' && response.data.error ? response.data.error : 'The world state could not be loaded.');
            }
            data = response.data;
            alertBox.hidden = true;
            renderSummary();
            renderHolds();
            renderSections();
        } catch (error) {
            if (error?.name === 'AbortError') return;
            alertBox.textContent = error?.message || 'The world state could not be loaded.';
            alertBox.hidden = false;
            summaryBox.replaceChildren();
            sectionsBox.replaceChildren(h('div', {class: 'button-group'}, h('a', {class: 'action-button', href: window.location.href, text: 'Retry'})));
        }
    };
    start();
    return () => controller?.abort();
}, {root: '.oghma-world-page'});
