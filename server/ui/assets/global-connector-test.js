/**
 * Test Global Connectors dialog: saved readiness of every fixed global route and one explicit live test.
 *
 * window.ChimGlobalConnectorTest.bind(button, apiRoot) opens the dialog from `button`; apiRoot is the
 * prefix-aware /api/v1 base. It returns a disposer. GET {apiRoot}/connectors/test runs only on open or
 * Refresh; POST {route, revision} runs only on Run live test. Saved values only: drafts are never read
 * or changed. One request at a time and no automatic retries. Server strings are set as textContent.
 */
window.ChimGlobalConnectorTest = (() => {
    'use strict';
    const MARKER = 'connector-test';
    const READ_TIMEOUT_MS = 15000;
    // The server bounds a test to 20 seconds; past this the outcome is unknown, never retried.
    const TEST_TIMEOUT_MS = 30000;
    const ROUTE_ID = /^[a-z0-9._]{1,64}$/;
    const REVISION = /^[0-9a-f]{64}$/;
    const TYPES = {llm: 'Chat model', stt: 'Speech input', tts: 'Voice', itt: 'Vision'};
    const STATES = {configured: 'Configured (provider not tested)', disabled: 'Off', missing: 'Connector missing', incomplete: 'Incomplete'};
    const SHORT = {configured: 'configured', disabled: 'off', missing: 'connector missing', incomplete: 'incomplete'};
    // Where the saved assignment comes from; "inherited" ones are not the route's own setting.
    const SOURCES = {
        global: ['Global setting', false], category: ['Own assignment', false], selected: ['Own assignment', false],
        profile: ['Profile override', false], npc_profile: ['Assigned profile', true], default_profile: ['Default profile', true],
        llm_global: ['Default background model', true], npc_fast_model: ["Each NPC's fast dialogue model", true],
        default: ['Built-in default', true], fallback: ['Built-in fallback connector', true],
        unset: ['Not selected', false], disabled: ['Disabled', false], invalid_mode: ['Invalid conversation mode', false],
    };
    const OUTCOMES = {
        success: 'Passed', rejected: 'Rejected by provider', timeout: 'Timed out', failure: 'Failed',
        not_ready: 'Not ready', unsupported: 'Unsupported',
    };

    // The saved assignment a route really resolves to at runtime, where the service reports it.
    const RESOLVED = {player_respeech: 'Player respeech', characters: 'Characters & World', default_background: 'Default background model'};
    const OWN = {'background.player_respeech': 'player_respeech', 'background.characters': 'characters', 'background.default': 'default_background'};
    // A route whose saved source names itself is its own assignment, not an inheritance.
    const OWN_SOURCE = {'background.default': 'llm_global'};
    const HIDDEN_ROUTES = new Set(['background.default', 'background.characters']);
    const LIVE_FREE = ['not_ready', 'unsupported'];   // Outcomes the service reports before any request is sent.
    let instances = 0;

    const text = (value, fallback = '') => (typeof value === 'string' && value.trim() !== '' ? value : fallback);
    const title = (word) => word.charAt(0).toUpperCase() + word.slice(1);
    // A chat mode route ("dialogue.<mode_key>", e.g. "dialogue.powerful") asks for its own mode; the active route asks for whichever mode is on.
    const requestedMode = (route) => text(route.requested_mode)
        || (route.id.startsWith('dialogue.') && route.id !== 'dialogue.active' ? route.id.slice('dialogue.'.length) : '');
    const modeFallback = (route) => {
        const requested = requestedMode(route), effective = text(route.effective_mode);
        return requested !== '' && effective !== '' && requested !== effective ? effective : '';
    };
    const sourceText = (route) => {
        let base;
        if (Object.hasOwn(RESOLVED, route.resolved_from)) {
            base = route.resolved_from === OWN[route.id] ? 'Own assignment' : 'Falls back to ' + RESOLVED[route.resolved_from];
        } else {
            const [name, inherited] = SOURCES[route.source] || [text(route.source, 'Unknown'), false];
            base = OWN_SOURCE[route.id] === route.source ? 'Own assignment' : inherited ? 'Inherited from ' + name : name;
        }
        const fallback = modeFallback(route), effective = text(route.effective_mode);
        // Rotate is not a fallback: the saved route is the one used outside rotating exchanges.
        if (requestedMode(route) === 'rotate') return base + ' · Rotate mode: an exchange where Rotate chat models is on picks one configured chat model'
            + (effective ? '; this test uses the ' + title(effective) + ' model' : '');
        if (fallback) return base + ' · Falls back to ' + title(fallback) + ' mode (' + title(requestedMode(route)) + ' requested)';
        return base + (effective && !requestedMode(route) ? ' · ' + title(effective) + ' mode' : '');
    };
    const validRoute = (route) => route && typeof route === 'object' && typeof route.id === 'string' && ROUTE_ID.test(route.id)
        && typeof route.revision === 'string' && REVISION.test(route.revision) && typeof route.label === 'string'
        && route.live && typeof route.live === 'object';

    // One same-origin JSON request; status 0 means no answer arrived (network, timeout or abort).
    const request = async (url, signal, body) => {
        try {
            const response = await fetch(url, {
                method: body ? 'POST' : 'GET', mode: 'same-origin', credentials: 'same-origin', cache: 'no-store', redirect: 'error', signal,
                headers: body ? {Accept: 'application/json', 'Content-Type': 'application/json', 'X-Chim-Request': MARKER} : {Accept: 'application/json'},
                ...(body ? {body: JSON.stringify(body)} : {}),
            });
            let data = null;
            try { data = JSON.parse(await response.text()); } catch { data = null; }
            return {status: response.status, data: data && typeof data === 'object' && !Array.isArray(data) ? data : null};
        } catch {
            return {status: 0, data: null};
        }
    };
    const fixedError = (data) => typeof data?.error === 'string' && typeof data?.code === 'string' && /^[a-z_]{1,40}$/.test(data.code)
        ? data.error.slice(0, 300) : '';

    function bind(button, apiRoot) {
        if (!(button instanceof HTMLElement)) throw new TypeError('ChimGlobalConnectorTest.bind needs a launcher button.');
        if (typeof apiRoot !== 'string' || apiRoot === '') throw new TypeError('ChimGlobalConnectorTest.bind needs the /api/v1 base.');
        const url = new URL(apiRoot.replace(/\/+$/, '') + '/connectors/test', window.location.href);
        if (url.origin !== window.location.origin) throw new TypeError('The connector test API must be on this server.');
        const id = 'chim-connector-test-' + (++instances);
        let dialog = null;
        let disposed = false;

        const open = () => {
            if (disposed || dialog) return;
            dialog = document.createElement('dialog');
            const current = dialog;
            current.className = 'chim-settings transfer-dialog global-connector-test-dialog';
            current.setAttribute('aria-labelledby', id + '-title');
            current.setAttribute('aria-describedby', id + '-desc');
            // Long route, connector and model names wrap in a narrow dialog instead of overflowing it.
            current.style.overflowWrap = 'anywhere';
            current.innerHTML = `<h2 id="${id}-title">Test global connectors</h2>
<p id="${id}-desc" class="setting-desc">Uses saved settings.</p>
<label>Route<select data-route><option value="" selected disabled>Choose a route</option></select></label>
<div class="pf-lines" data-details hidden></div>
<p class="hint" data-cost>Run live test sends one short request with this route's saved connector. The provider may charge for it.</p>
<p role="alert" class="error" data-error hidden></p>
<p role="status" aria-atomic="true" tabindex="-1" data-status></p>
<div class="transfer-actions"><button type="button" data-refresh>Refresh</button><button type="button" class="btn-secondary" data-run>Run live test</button><button type="button" data-close>Close</button></div>`;
            const $ = (name) => current.querySelector('[data-' + name + ']');
            const select = $('route'), details = $('details'), error = $('error'), status = $('status');
            const refresh = $('refresh'), run = $('run'), close = $('close');
            let routes = [];
            let controller = null;   // The one request in flight.
            let testing = false;
            let stale = false;       // The routes shown no longer match the server; Refresh first.
            let unknown = false;     // A test may have reached the provider without an answer; Refresh first.
            let parked = null;       // The control whose focus waits on the status line while it is disabled.

            const selected = () => routes.find((route) => route.id === select.value) || null;
            const canRun = () => {
                const route = selected();
                return controller === null && !stale && !unknown && route !== null && route.live.available === true;
            };
            // Unhide before writing so the alert is announced; an empty alert takes no room.
            const showError = (message) => { error.hidden = message === ''; error.textContent = message; };
            // The one status line: progress, or a test outcome shown as a callout with its heading.
            const say = (message, kind = '', heading = '') => {
                status.className = kind;
                status.replaceChildren();
                if (heading) {
                    const strong = document.createElement('strong');
                    strong.textContent = heading;
                    status.append(strong, ' ' + message);
                } else {
                    status.textContent = message;
                }
            };
            const controls = () => {
                // The select stays usable while routes load, so opening keeps focus on it.
                const off = new Map([[select, testing], [refresh, controller !== null], [close, testing], [run, !canRun()]]);
                // Disabling the focused control would drop focus to the page, so it waits on the status line.
                if (off.get(document.activeElement)) { parked = document.activeElement; status.focus(); }
                for (const [element, value] of off) element.disabled = value;
                if (parked && controller === null) {
                    // Return only focus still parked; a user who moved keeps their place.
                    if (document.activeElement === status) (!parked.disabled ? parked : canRun() ? run : refresh).focus();
                    parked = null;
                }
            };
            const line = (key, value) => {
                const row = document.createElement('div');
                row.className = 'pf-line';
                const name = document.createElement('span');
                name.className = 'pf-key';
                name.textContent = key;
                const content = document.createElement('span');
                content.className = 'pf-val';
                content.textContent = value;
                row.append(name, content);
                details.append(row);
            };
            const renderDetails = () => {
                const route = selected();
                details.replaceChildren();
                details.hidden = !route;
                if (!route) return;
                line('Type', TYPES[route.type] || text(route.type, 'Unknown'));
                line('Connector', text(route.connector_label, Number.isSafeInteger(route.connector_id) ? 'Unnamed connector' : 'None assigned'));
                line('Model', text(route.model, '—'));
                if (text(route.provider)) line('Provider', route.provider);
                line('Source', sourceText(route));
                if (route.badge && typeof route.badge === 'object') {
                    line('API key', text(route.badge.label, 'Unnamed shared key') + (route.badge.configured ? ' · populated' : ' · empty or unavailable')
                        + (route.badge.source === 'global' ? ' · linked global key' : ''));
                }
                // The state already says "configured"; other reasons are shown once, here or under Live test.
                const reason = text(route.readiness?.message), liveMessage = text(route.live.message);
                line('Status', (STATES[route.state] || text(route.state, 'Unknown'))
                    + (route.state !== 'configured' && reason && reason !== liveMessage ? ' · ' + reason : ''));
                line('Live test', route.live.available === true ? 'Available'
                    : liveMessage || (route.live.supported === false ? 'Unsupported' : 'Not available'));
                // Read from the requests the connector already served (ConnectorHealth); no provider is contacted.
                const health = route.type === 'llm' ? window.ChimConnectorHealth?.describe(route.health) : '';
                if (health) line('Recent health', health);
                if (text(route.note)) line('Note', route.note);
            };

            const load = async () => {
                if (controller || disposed) return;
                controller = new AbortController();
                const timer = window.setTimeout(() => controller?.abort(), READ_TIMEOUT_MS);
                showError('');
                say('Loading saved routes…');
                controls();
                const answer = await request(url, controller.signal);
                window.clearTimeout(timer);
                if (dialog !== current) return;
                controller = null;
                const list = answer.status === 200 && Array.isArray(answer.data?.routes) ? answer.data.routes : null;
                const previous = select.value;
                if (!list || !list.every(validRoute)) {
                    routes = [];
                    stale = true;
                    say('');
                    // A 401 or a 403 without chim's fixed message comes from the web server's own access check.
                    if (answer.status === 401 && !fixedError(answer.data)) showError('Sign in to the web server, then reload this page.');
                    else if (answer.status === 403) showError(fixedError(answer.data) || 'The server refused the request (HTTP 403).');
                    else showError((fixedError(answer.data) || (answer.status === 0 ? 'The saved routes could not be loaded.' : 'The server sent an unreadable route list.')) + ' Use Refresh to try again.');
                } else {
                    // The legacy fallback connectors (default background, Characters & World) are not offered in any UI.
                    routes = list.filter((route) => !HIDDEN_ROUTES.has(route.id));
                    stale = unknown = false;
                }
                select.replaceChildren(select.options[0]);
                for (const route of routes) {
                    const fallback = modeFallback(route);
                    const word = (SHORT[route.state] || 'unknown') + (fallback ? ' · uses ' + title(fallback) : '')
                        + (route.live.supported === false ? ' · no live test' : '');
                    select.add(new Option(route.label + ' — ' + word, route.id));
                }
                select.value = routes.some((route) => route.id === previous) ? previous : '';
                if (!stale) say(routes.length + ' saved routes loaded.' + (select.value ? '' : ' Choose a route.'));
                renderDetails();
                controls();
                // Only recover focus that was lost; a user who moved within the dialog keeps their place.
                if (!current.contains(document.activeElement)) (select.value ? select : refresh).focus();
            };

            const test = async () => {
                const route = selected();
                if (!route || !canRun()) return;
                controller = new AbortController();
                testing = true;
                const timer = window.setTimeout(() => controller?.abort(), TEST_TIMEOUT_MS);
                showError('');
                say('Live test running for ' + route.label + '… Close is available when it finishes.');
                controls();
                const answer = await request(url, controller.signal, {route: route.id, revision: route.revision});
                window.clearTimeout(timer);
                if (dialog !== current) return;
                controller = null;
                testing = false;
                const data = answer.data;
                // Only an answer naming this route confirms an outcome; anything else leaves it unknown.
                if (answer.status === 200 && Object.hasOwn(OUTCOMES, data?.outcome) && typeof data.message === 'string'
                    && data.route === route.id) {
                    // provider_tested means a request was attempted, not that it arrived, so no reach is claimed.
                    const sent = LIVE_FREE.includes(data.outcome) && data.provider_tested !== true ? ' No test request was sent.' : '';
                    say(data.message + sent, data.outcome === 'success' ? 'success' : 'error', OUTCOMES[data.outcome] + ' — ' + route.label + ':');
                } else if ((answer.status >= 400 && answer.status < 500)
                    || (answer.status === 503 && data?.code === 'unavailable' && fixedError(data))) {
                    // Refused before sending. 409 stale, 400 or 404: the list shown is not the server's;
                    // 429 busy, 401 or 403 access and 503 unavailable leave it valid.
                    stale = ![401, 403, 429, 503].includes(answer.status);
                    say('');
                    showError('Live test not run. ' + (fixedError(data) || (answer.status === 401 ? 'Sign in to the web server, then reload this page.' : 'The live test was refused.')) + ' No test request was sent.'
                        + (stale ? ' Use Refresh before testing again.' : ''));
                } else {
                    unknown = true;
                    say('');
                    showError(['Live test outcome unknown.', fixedError(data), 'The request may have been sent. Use Refresh before testing again.'].filter(Boolean).join(' '));
                }
                controls();
                // Only recover focus that was lost; a user who moved within the dialog keeps their place.
                if (!current.contains(document.activeElement)) (canRun() ? run : refresh).focus();
            };

            // While a test runs, the status already says Close returns when it finishes; Escape changes nothing.
            const requestClose = () => { if (!testing) current.close(); };
            select.addEventListener('change', () => {
                if (testing) return;
                say(''); showError(''); renderDetails(); controls();
            });
            refresh.addEventListener('click', load);
            run.addEventListener('click', test);
            close.addEventListener('click', requestClose);
            current.addEventListener('cancel', (event) => { event.preventDefault(); requestClose(); });
            // A cancel the browser does not let the page block would close mid-test, so Escape stops there.
            current.addEventListener('keydown', (event) => { if (event.key === 'Escape' && testing) event.preventDefault(); });
            current.addEventListener('close', () => {
                controller?.abort();
                controller = null;
                current.remove();
                if (dialog === current) dialog = null;
                if (!disposed && button.isConnected) button.focus();
            }, {once: true});
            (button.closest('.chim-settings') || document.body).append(current);
            current.showModal();
            select.focus();
            load();
        };

        button.addEventListener('click', open);
        return () => {
            if (disposed) return;
            disposed = true;
            button.removeEventListener('click', open);
            if (dialog?.open) dialog.close(); else dialog?.remove();
            dialog = null;
        };
    }

    return Object.freeze({bind});
})();
