/** Automations (Control Panel): NPC plans and scripts running now, triggers and saved scripts of the active playthrough, through /api/v1/automations. */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const root = document.querySelector('.control-page');
    const content = document.querySelector('#control-content');
    if (!root || !content) return;
    const api = root.dataset.apiRoot + '/automations';
    const VIEWS = {running: 'Running now', triggers: 'Triggers', scripts: 'Saved scripts'};
    const params = new URLSearchParams(window.location.search);
    let view = Object.hasOwn(VIEWS, params.get('view') ?? '') ? params.get('view') : 'running';
    let data = null;
    let busy = false;
    const escape = value => String(value ?? '').replace(/[&<>"']/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]));
    // Postgres timestamps ("2026-12-16 10:00:00.12+00") in the browser's time zone.
    const time = value => {
        const date = new Date(String(value ?? '').replace(' ', 'T').replace(/([+-]\d{2})$/, '$1:00'));
        return Number.isNaN(date.getTime()) ? String(value ?? '') : date.toLocaleString([], {dateStyle: 'short', timeStyle: 'short'});
    };
    const owner = name => name === 'assistant' ? '<span class="auto-owner">Assistant</span>' : `<span class="auto-owner auto-owner-plugin" title="Plugin">${escape(name)}</span>`;
    const pill = status => `<span class="status-pill ${status === 'active' ? 'status-ok' : status === 'off' ? 'status-error' : 'status-unknown'}">${escape(status)}</span>`;
    // Any event's filter as key: value pairs, so events added later show without changes here.
    const filterText = filter => {
        const entries = Object.entries(filter && typeof filter === 'object' ? filter : {});
        return entries.length ? entries.map(([key, value]) => `${key}: ${typeof value === 'object' ? JSON.stringify(value) : value}`).join(', ') : '—';
    };
    // The content sits in one div, so the narrow layout's label and value stay two grid columns.
    const cell = (label, html, extra = '') => `<td data-label="${escape(label)}"${extra}><div>${html}</div></td>`;

    const read = async path => {
        const response = await fetch(api + path, {cache: 'no-store', headers: {Accept: 'application/json'}});
        const body = await response.json().catch(() => null);
        if (!response.ok || body === null || typeof body !== 'object') throw new Error(body?.error || 'Automations could not be loaded.');
        return body;
    };
    const post = async (path, body) => {
        const response = await fetch(api + path, {method: 'POST', cache: 'no-store', headers: {'Content-Type': 'application/json', Accept: 'application/json', 'X-Chim-Request': 'automations'}, body: JSON.stringify(body)});
        const answer = await response.json().catch(() => null);
        if (!response.ok) throw new Error(answer?.error === 'invalid_origin' ? 'Open this page at the server\'s own address and try again.' : answer?.error || 'The change failed.');
        return answer;
    };

    content.innerHTML = `<div class="auto-bar"><div class="control-toggle auto-tabs" role="group" aria-label="Automations views">${Object.entries(VIEWS).map(([key, label]) => `<button type="button" class="btn-base btn-secondary" data-view="${key}">${label} <span class="auto-count" data-count="${key}"></span></button>`).join('')}</div>
        <button type="button" class="btn-base btn-secondary" data-refresh>Refresh</button><span class="auto-status" role="status" aria-live="polite"></span></div><div class="auto-results"><p class="empty-state" role="status">Loading automations…</p></div>`;
    const results = content.querySelector('.auto-results');
    const status = content.querySelector('.auto-status');
    const say = (text, error = false) => { status.textContent = text; status.classList.toggle('log-error', error); };

    const running = list => list.length ? `<div class="table-container" role="region" tabindex="0" aria-label="Running now"><table class="auto-table auto-running"><thead><tr><th scope="col">NPC</th><th scope="col">Name</th><th scope="col">Current step</th><th scope="col">Started</th><th scope="col">Owner</th><th scope="col"><span class="visually-hidden">Stop</span></th></tr></thead><tbody>${list.map(item => `<tr>
            ${cell('NPC', escape(item.npcs.filter(Boolean).join(', ') || '—'))}
            ${cell('Name', `${escape(item.name ?? (item.kind === 'plan' ? `Plan (${item.steps} steps)` : 'Script'))} <span class="auto-kind">${escape(item.kind)}</span>${item.trigger ? ` <span class="auto-kind" title="Started by trigger ${escape(item.trigger)}">trigger</span>` : ''}`)}
            ${cell('Current step', `<span class="mono">${escape(item.current || '—')}</span>`)}
            ${cell('Started', escape(time(item.started_at)), ` title="${escape(item.started_at)}"`)}
            ${cell('Owner', owner(item.owner))}
            ${cell('', `<button type="button" class="btn-base btn-secondary" data-stop="${escape(item.id)}" data-kind="${escape(item.kind)}">Stop</button>`)}</tr>`).join('')}</tbody></table></div>`
        : '<p class="empty-state">No NPC plan or script is running in this playthrough.</p>';

    const triggers = list => list.length ? `<div class="table-container" role="region" tabindex="0" aria-label="Triggers"><table class="auto-table auto-triggers"><thead><tr><th scope="col">Event</th><th scope="col">Filter</th><th scope="col">Script</th><th scope="col">Rules</th><th scope="col">Last fired</th><th scope="col">Last result</th><th scope="col">Owner</th><th scope="col">Status</th><th scope="col"><span class="visually-hidden">Actions</span></th></tr></thead><tbody>${list.map(item => `<tr>
            ${cell('Event', `<span class="mono">${escape(item.event)}</span>`)}
            ${cell('Filter', `<span class="mono">${escape(filterText(item.filter))}</span>`, ` title="${escape(JSON.stringify(item.filter))}"`)}
            ${cell('Script', `${escape(item.script)}${item.args && Object.keys(item.args).length ? `<br><span class="mono auto-dim">${escape(JSON.stringify(item.args))}</span>` : ''}`)}
            ${cell('Rules', escape([item.once ? 'once' : 'repeats', item.cooldown_minutes ? `${item.cooldown_minutes} min cooldown` : 'no cooldown'].join(', ')))}
            ${cell('Last fired', item.last_fired ? `${escape(item.last_fired.time)}<br><span class="auto-dim">${escape(item.last_fired.date)}</span><br><span class="auto-dim">${item.fired}×</span>` : 'Never')}
            ${cell('Last result', escape(item.last_result ?? '—'), ' class="log-error-wrap"')}
            ${cell('Owner', owner(item.owner))}
            ${cell('Status', pill(item.status))}
            ${cell('', `<div class="auto-actions">${item.status === 'active'
                ? `<button type="button" class="btn-base btn-secondary" data-trigger="${escape(item.trigger_id)}" data-action="off">Switch off</button>`
                : `<button type="button" class="btn-base btn-secondary" data-trigger="${escape(item.trigger_id)}" data-action="on">Switch on</button>`}${item.owner === 'assistant'
                ? `<button type="button" class="btn-base btn-danger" data-trigger="${escape(item.trigger_id)}" data-action="remove">Remove</button>` : ''}</div>`)}</tr>`).join('')}</tbody></table></div>`
        : '<p class="empty-state">This playthrough has no triggers. The assistant adds them with npc_trigger_add, and plugins can ship them.</p>';

    const scripts = list => list.length ? `<div class="table-container" role="region" tabindex="0" aria-label="Saved scripts"><table class="auto-table auto-scripts"><thead><tr><th scope="col">Name</th><th scope="col">Description</th><th scope="col">Parameters</th><th scope="col">Owner</th><th scope="col"><span class="visually-hidden">Actions</span></th></tr></thead><tbody>${list.map(item => `<tr>
            ${cell('Name', escape(item.name))}
            ${cell('Description', escape(item.description || '—'))}
            ${cell('Parameters', `<span class="mono">${escape(item.params || 'none')}</span>`)}
            ${cell('Owner', owner(item.plugin ?? 'assistant'))}
            ${cell('', `<div class="auto-actions"><button type="button" class="btn-base btn-secondary" data-view-script="${escape(item.name)}">View program</button>${item.plugin === null
                ? `<button type="button" class="btn-base btn-danger" data-delete-script="${escape(item.name)}">Delete</button>` : ''}</div>`)}</tr>`).join('')}</tbody></table></div>`
        : '<p class="empty-state">No saved scripts yet. The assistant saves them with npc_script_save, and plugins can ship them.</p>';

    const render = () => {
        content.querySelectorAll('[data-view]').forEach(button => button.setAttribute('aria-pressed', String(button.dataset.view === view)));
        if (!data) return;
        for (const key of Object.keys(VIEWS)) content.querySelector(`[data-count="${key}"]`).textContent = `(${data[key].length})`;
        const note = data.playthrough_id === null && view !== 'scripts' ? '<p class="empty-state">No playthrough is active. Load a save to see what runs in it.</p>' : null;
        results.innerHTML = note ?? (view === 'running' ? running(data.running) : view === 'triggers' ? triggers(data.triggers) : scripts(data.scripts));
    };
    const load = async () => {
        say('');
        try {
            data = await read('');
            render();
        } catch (error) {
            data = null;
            results.innerHTML = `<p class="log-error" role="alert">${escape(error.message)}</p>`;
        }
    };
    // One change at a time; the lists are read again after it, so the page shows what the server now holds.
    const act = async (button, path, body, done) => {
        if (busy) return;
        busy = true;
        button.disabled = true;
        say('Working…');
        try {
            await post(path, body);
            await load();
            say(done);
        } catch (error) {
            button.disabled = false;
            say(error.message, true);
        } finally {
            busy = false;
        }
    };

    const showProgram = async (name, opener) => {
        const dialog = document.createElement('dialog');
        dialog.className = 'control-payload-dialog';
        dialog.setAttribute('aria-labelledby', 'auto-program-title');
        dialog.innerHTML = `<div class="modal-head"><h2 id="auto-program-title" class="modal-title">${escape(name)}</h2><div class="control-dialog-actions"><button type="button" class="btn-base btn-secondary" data-close>Close</button></div></div><div class="modal-body"><p role="status">Loading program…</p><dl class="control-record-summary" hidden></dl><pre class="modal-pre"></pre></div>`;
        root.append(dialog);
        const close = () => { dialog.close(); dialog.remove(); (opener?.isConnected ? opener : root).focus(); };
        dialog.querySelector('[data-close]').addEventListener('click', close);
        dialog.addEventListener('cancel', event => { event.preventDefault(); close(); });
        dialog.addEventListener('click', event => { if (event.target === dialog) close(); });
        dialog.showModal();
        try {
            const script = (await read('/script?' + new URLSearchParams({name}))).script;
            const summary = dialog.querySelector('.control-record-summary');
            summary.innerHTML = [['Owner', script.plugin ?? 'Assistant'], ['Description', script.description || '—'],
                ['Parameters', script.params.map(param => `${param.name} (${param.type}) = ${JSON.stringify(param.default)}${param.description ? ` — ${param.description}` : ''}`).join('; ') || 'none']]
                .map(([label, text]) => `<div><dt>${label}</dt><dd>${escape(text)}</dd></div>`).join('');
            summary.hidden = false;
            dialog.querySelector('pre').textContent = JSON.stringify(script.program, null, 2);
            dialog.querySelector('[role="status"]').hidden = true;
        } catch (error) { dialog.querySelector('[role="status"]').textContent = error.message; }
    };

    content.addEventListener('click', event => {
        const button = event.target.closest('button');
        if (!button || button.disabled) return;
        if (button.dataset.view) {
            view = button.dataset.view;
            const query = new URLSearchParams(window.location.search);
            query.set('view', view);
            history.replaceState(null, '', '?' + query);
            render();
        } else if (button.hasAttribute('data-refresh')) {
            load();
        } else if (button.dataset.stop) {
            if (window.confirm(`Stop this ${button.dataset.kind}? The NPCs it holds are let go.`)) act(button, '/stop', {kind: button.dataset.kind, id: button.dataset.stop}, 'Stopped.');
        } else if (button.dataset.trigger) {
            const action = button.dataset.action;
            if (action === 'remove' && !window.confirm('Remove this trigger? Switch it off instead to keep it for later.')) return;
            act(button, '/trigger', {trigger_id: button.dataset.trigger, action}, action === 'on' ? 'Switched on.' : action === 'off' ? 'Switched off.' : 'Removed.');
        } else if (button.dataset.viewScript) {
            showProgram(button.dataset.viewScript, button);
        } else if (button.dataset.deleteScript) {
            if (window.confirm(`Delete the saved script "${button.dataset.deleteScript}"? Its triggers in every playthrough are removed with it.`)) act(button, '/script/delete', {name: button.dataset.deleteScript}, 'Deleted.');
        }
    });
    render();
    load();
})();
