/** World State panel at the top of World Oghma (Oghma Infinium → World Oghma tab): where the active playthrough
    stands, read from the milestones World Oghma's rules match.
    - one header line: how the Civil War stands, the furthest main quest step and holds per side;
    - a strip of the nine Civil War holds, coloured by the side that holds them, each with its sitting Jarl once the
      game has reported one;
    - a collapsed World Events list of what has happened, one card per story, each event with its day and the text
      NPCs learn from it, and a Dragon Attacks card for the towns dragons have attacked.
    Read only. Every value enters the page as a text node or an attribute value, never as markup. */
ChimUi.page('oghma-world-state', ctx => {
    'use strict';
    const root = ctx.root;
    const h = ctx.h;
    const GAME_DAY = 10000000;
    const $ = selector => root.querySelector(selector);
    const statusBox = $('[data-ws-status]');
    const holdsBox = $('[data-ws-holds]');
    const eventsBox = $('[data-ws-events]');
    const eventsSummary = $('[data-ws-events-summary]');
    const sectionsBox = $('[data-ws-sections]');
    const SIDES = {imperial: 'Imperial', sons: 'Stormcloak'};
    const WAR = {imperial: ['is-imperial', 'Imperial victory'], sons: ['is-sons', 'Stormcloak victory'], truce: ['is-truce', 'Truce'],
        war: ['is-war', 'Civil War ongoing']};
    let controller = null;
    let data = null;
    const str = value => typeof value === 'string' || typeof value === 'number' ? String(value) : '';
    const day = gamets => Number.isSafeInteger(gamets) ? `Day ${Math.floor(gamets / GAME_DAY).toLocaleString()}` : '';
    const plain = text => str(text).replaceAll('{{player}}', 'you');
    const playerText = text => {
        const parts = str(text).split('{{player}}');
        return parts.flatMap((part, index) => index === 0 ? [part] : [h('em', {class: 'oghma-ws-player', text: 'you'}), part]);
    };

    // Header line: the war's state badge, the furthest main quest step and holds per side.
    const renderStatus = () => {
        const s = data.summary ?? {};
        const war = WAR[s.civil_war] ?? WAR.war;
        statusBox.replaceChildren(...[
            h('span', {class: `oghma-ws-badge ${war[0]}`, text: war[1]}),
            h('span', {class: 'oghma-ws-fact'}, h('span', {class: 'oghma-ws-fact-label', text: 'Main quest'}),
                str(s.main_quest) || 'Not started'),
            h('span', {class: 'oghma-ws-fact'}, h('span', {class: 'oghma-ws-fact-label', text: 'Holds'}),
                h('span', {class: 'oghma-ws-side is-imperial', text: `${Number(s.holds?.imperial) || 0} Imperial`}), ' · ',
                h('span', {class: 'oghma-ws-side is-sons', text: `${Number(s.holds?.sons) || 0} Stormcloak`})),
            data.playthrough_active ? null : h('span', {class: 'oghma-muted', text: 'No active playthrough. Load a save in the game first.'}),
        ].filter(Boolean));
    };

    // Hold strip: one chip per Civil War hold; a hold that changed hands is tinted and shows the day; the tooltip is what NPCs learned.
    // The Jarl line appears once the game has reported the hold's Jarl.
    const renderHolds = () => {
        const holds = Array.isArray(data.holds) ? data.holds : [];
        holdsBox.replaceChildren(...holds.map(hold => {
            const side = SIDES[hold.side] ? hold.side : '';
            let when = '';
            if (Number.isSafeInteger(hold.gamets)) when = `${hold.changed ? 'Taken' : 'Retaken'} ${day(hold.gamets)}`;
            return h('li', {class: `oghma-ws-hold ${side ? 'is-' + side : ''}${hold.changed ? ' is-changed' : ''}`,
                title: plain(hold.text) || `${str(hold.name)}: ${SIDES[side] || 'unknown'} since the war began`},
            h('span', {class: 'oghma-ws-hold-name', text: str(hold.name)}),
            h('span', {class: 'oghma-ws-hold-side', text: when || SIDES[side] || 'Unknown'}),
            hold.jarl ? h('span', {class: 'oghma-ws-hold-jarl', text: hold.jarl.name ? `Jarl ${str(hold.jarl.name)}` : 'No Jarl'}) : null);
        }));
    };

    // Events: one card per story that has any, one line per event with its day and the text NPCs learn from it, then
    // the dragon attacks on towns, newest first.
    const renderSections = () => {
        const sections = Array.isArray(data.sections) ? data.sections : [];
        const attacks = Array.isArray(data.attacks) ? data.attacks : [];
        const cards = sections.map(section => {
            const states = Array.isArray(section.states) ? section.states : [];
            return h('section', {class: 'oghma-ws-card', 'aria-label': str(section.title)},
                h('h3', {}, h('span', {text: str(section.title)}), h('span', {class: 'oghma-ws-count', text: String(states.length)})),
                h('ul', {}, states.map(state => h('li', {class: 'oghma-ws-event'},
                    h('span', {class: 'oghma-ws-dot', 'aria-hidden': 'true'}),
                    h('span', {class: 'oghma-ws-label', text: str(state.label)}),
                    h('span', {class: 'oghma-ws-when', text: day(state.gamets)}),
                    state.text ? h('p', {class: 'oghma-ws-text'}, playerText(state.text)) : null))));
        });
        if (attacks.length) {
            cards.push(h('section', {class: 'oghma-ws-card', 'aria-label': 'Dragon Attacks'},
                h('h3', {}, h('span', {text: 'Dragon Attacks'}), h('span', {class: 'oghma-ws-count', text: String(attacks.length)})),
                h('ul', {}, attacks.map(attack => h('li', {class: 'oghma-ws-event'},
                    h('span', {class: 'oghma-ws-dot is-attack', 'aria-hidden': 'true'}),
                    h('span', {class: 'oghma-ws-label', text: `Dragon attack on ${str(attack.name)}`}),
                    h('span', {class: 'oghma-ws-when', text: day(attack.gamets)}))))));
        }
        sectionsBox.replaceChildren(cards.length ? h('div', {class: 'oghma-ws-cards'}, cards)
            : h('p', {class: 'oghma-ws-empty', text: 'Nothing tracked has happened in this playthrough yet.'}));
    };

    // Loads the world state once and renders the panel, or shows the error in the header line.
    const start = async () => {
        controller = new AbortController();
        try {
            const response = await ctx.api.send(ctx.url.edit('/oghma-updates/world-state'), {signal: controller.signal}).catch(error => { throw error.cause || error; });
            if (response.status === 403) throw new Error('Open this page from this server or sign in to view it.');
            if (!response.ok || response.data === null || typeof response.data !== 'object') {
                throw new Error(typeof response.data?.error === 'string' && response.data.error ? response.data.error : 'The world state could not be loaded.');
            }
            data = response.data;
            renderStatus();
            renderHolds();
            const reached = (Number(data.summary?.reached) || 0) + (Array.isArray(data.attacks) ? data.attacks.length : 0);
            eventsSummary.textContent = `World events · ${reached.toLocaleString()} happened`;
            eventsBox.hidden = false;
            renderSections();
        } catch (error) {
            if (error?.name === 'AbortError') return;
            statusBox.replaceChildren(h('span', {class: 'oghma-ws-error', role: 'alert', text: error?.message || 'The world state could not be loaded.'}));
        }
    };
    start();
    return () => controller?.abort();
}, {root: '.oghma-dynamic-rules-page'});
