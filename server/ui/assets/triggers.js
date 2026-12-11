/**
 * The Triggers page: the trigger rules with an editor dialog, and the latest rule fires and automatic director moments.
 * Every change sends the whole rule; the server checks it and answers with a message the dialog shows.
 */
ChimUi.page('triggers', ctx => {
    'use strict';
    const root = ctx.root;
    const MARKER = 'trigger-rules-edit';
    const escape = ctx.escape;
    const find = selector => root.querySelector(selector);
    const LABEL = {
        idle: 'A quiet moment', dialogue: 'Someone speaks', ambient_dialogue: 'NPCs talk among themselves', menu_dialogue: 'A dialogue menu line',
        location: 'The player arrives somewhere', 'npc.action': 'An NPC acts', 'player.action': 'The player acts', 'book.read': 'A book is read',
        'time.skip': 'Time passes (wait or sleep)',
        narrator_line: 'Narrator line', npc_comment: 'NPC comment', scene: 'Scene', npc_task: 'NPC task',
        rule: 'Rule', npc: 'NPC', location_scope: 'Location',
        eq: 'is', ne: 'is not', contains: 'contains', in: 'is one of', gt: 'is more than', lt: 'is less than', exists: 'is present',
    };
    const HINT = {
        narrator_line: 'What the narrator should remark on. It steers the narrator\'s next random or bored line.',
        npc_comment: 'What the NPC should remark on, at the next quiet moment.',
        scene: 'The scene\'s direction, played by the NPCs nearby at the next quiet moment.',
        npc_task: 'The reminder the NPC keeps, at most 500 characters. Tasks are given at once.',
    };
    const label = (value, kind = '') => LABEL[kind === 'scope' && value === 'location' ? 'location_scope' : value] || value;
    const el = {
        director: find('[data-trigger-director]'), status: find('[data-trigger-status]'), list: find('[data-trigger-list]'),
        activity: find('[data-trigger-activity]'), refresh: find('[data-trigger-refresh]'), add: find('[data-trigger-new]'),
        npcs: find('[data-trigger-npcs]'), dialog: find('[data-trigger-dialog]'), form: find('[data-trigger-form]'),
        title: find('[data-trigger-title]'), hint: find('[data-trigger-text-hint]'), conditions: find('[data-trigger-conditions]'),
        addCondition: find('[data-trigger-add-condition]'), formStatus: find('[data-trigger-form-status]'), close: find('[data-trigger-close]'),
    };
    const state = {rules: [], choices: null, limits: {rules: 200, conditions: 8}, npcs: new Map(), open: null, busy: false};

    const describe = error => ({
        forbidden: 'Rules can be changed only from a browser on the server machine (localhost) or by a user the web server has logged in.',
        invalid_origin: 'The server refused a request it could not confirm came from this page.',
        unknown_rule: 'This rule is no longer stored.',
    }[error.code] || error.message);
    const npcLabel = id => {
        const name = state.npcs.get(id);
        return name ? `${name} (#${id})` : `#${id}`;
    };
    const npcId = text => {
        const value = text.trim();
        if (value === '') return null;
        const match = value.match(/#(\d+)\)?$/) || value.match(/^(\d+)$/);
        if (match) return Number(match[1]);
        for (const [id, name] of state.npcs) if (name.toLowerCase() === value.toLowerCase()) return id;
        throw new Error('Pick the NPC from the list.');
    };
    const when = rule => {
        const parts = [escape(label(rule.trigger))];
        if (rule.npc_character_id) parts.push('NPC ' + escape(npcLabel(rule.npc_character_id)));
        if (rule.location_text) parts.push('at “' + escape(rule.location_text) + '”');
        if (rule.hour_from !== null) parts.push(`${rule.hour_from}:00–${rule.hour_to}:59`);
        if (rule.conditions.length) parts.push(rule.conditions.length + ' condition' + (rule.conditions.length === 1 ? '' : 's'));
        return parts[0] + parts.slice(1).map(part => `<small>${part}</small>`).join('');
    };
    const row = rule => `<tr class="${rule.enabled ? '' : 'triggers-off'}"><td><strong>${escape(rule.name)}</strong>`
        + (rule.enabled ? '' : ' <span class="triggers-badge">Off</span>')
        + `<small>${rule.chance}% · cooldown ${rule.cooldown_seconds}s per ${escape(label(rule.cooldown_scope, 'scope').toLowerCase())} · priority ${rule.priority}</small></td>`
        + `<td>${when(rule)}</td><td>${escape(label(rule.action))}<small>${escape(rule.action_text)}</small></td>`
        + `<td>${rule.last_fired_at ? escape(new Date(rule.last_fired_at).toLocaleString()) : '<span class="triggers-muted">Never</span>'}</td>`
        + `<td class="triggers-buttons"><button type="button" data-trigger-edit="${rule.id}">Edit</button><button type="button" data-trigger-delete="${rule.id}">Delete</button></td></tr>`;

    const fillChoices = () => {
        for (const select of root.querySelectorAll('[data-trigger-choices]')) {
            const kind = select.dataset.triggerChoices;
            select.innerHTML = (state.choices[kind] || []).map(value => `<option value="${escape(value)}">${escape(label(value, kind === 'cooldown_scopes' ? 'scope' : ''))}</option>`).join('');
        }
        el.npcs.innerHTML = [...state.npcs].map(([id, name]) => `<option value="${escape(name)} (#${id})"></option>`).join('');
    };
    const paintDirector = director => {
        if (!director.enabled) {
            el.director.textContent = 'Director Mode is off, so rules can queue narrator lines and tasks but no comments or scenes. Turn it on in Settings › Models.';
        } else if (!director.auto_enabled) {
            el.director.textContent = 'The automatic director is off: comment and scene rules wait for quiet moments only while it is on (Settings › Models › Director Mode).';
        } else {
            el.director.textContent = 'The automatic director is on: at quiet moments the game asks the server whether a rule or the director starts a scene.';
        }
    };
    const load = async (note = '') => {
        state.busy = true;
        try {
            const value = await ctx.api.json(ctx.url.edit(''), {signal: ctx.signal});
            if (!Array.isArray(value.rules) || !value.choices || !Array.isArray(value.npcs)) throw new Error('The rules could not be read.');
            state.rules = value.rules;
            state.limits = value.limits || state.limits;
            if (!state.choices) {
                state.choices = value.choices;
                state.npcs = new Map(value.npcs.map(npc => [npc.character_id, npc.name]));
                fillChoices();
            }
            paintDirector(value.director || {});
            el.list.innerHTML = state.rules.length ? state.rules.map(row).join('') : '<tr><td colspan="5" class="triggers-muted">No rules yet.</td></tr>';
            el.status.textContent = (note ? note + ' ' : '') + `${state.rules.length} of ${state.limits.rules} rules.`;
            el.add.disabled = state.rules.length >= state.limits.rules;
        } catch (error) {
            if (error.name === 'AbortError') return;
            el.status.textContent = describe(error);
        } finally {
            state.busy = false;
        }
    };
    const activityRow = (time, source, what, outcome) => `<tr><td>${escape(time ? new Date(time).toLocaleString() : '')}</td><td>${source}</td><td>${what}</td><td>${outcome}</td></tr>`;
    const loadActivity = async () => {
        try {
            const value = await ctx.api.json(ctx.url.edit('/activity'), {signal: ctx.signal});
            const rows = [
                ...(value.fires || []).map(fire => ({at: fire.created_at, html: activityRow(fire.created_at, 'Rule: ' + escape(fire.rule_name),
                    escape(label(fire.action)) + `<small>${escape(fire.text || '')}</small>`, escape(fire.status) + (fire.reason ? `<small>${escape(fire.reason)}</small>` : ''))})),
                ...(value.moments || []).map(moment => ({at: moment.created_at, html: activityRow(moment.created_at,
                    moment.source === 'rule' ? 'Director (rule)' : 'Director (judgement)',
                    `Scene<small>${escape(moment.direction || '')}</small>`, escape(moment.status) + (moment.reason ? `<small>${escape(moment.reason)}</small>` : ''))})),
            ].sort((a, b) => String(b.at).localeCompare(String(a.at)));
            el.activity.innerHTML = rows.length ? rows.map(item => item.html).join('') : '<tr><td colspan="4" class="triggers-muted">Nothing has fired yet.</td></tr>';
        } catch (error) {
            if (error.name === 'AbortError') return;
            el.activity.innerHTML = `<tr><td colspan="4">${escape(describe(error))}</td></tr>`;
        }
    };

    const conditionRow = (condition = {path: '', op: 'eq', value: ''}) => {
        const line = document.createElement('div');
        line.className = 'triggers-condition';
        const value = Array.isArray(condition.value) ? condition.value.join(', ') : (condition.value ?? '');
        line.innerHTML = `<input type="text" data-field="path" maxlength="80" placeholder="action" aria-label="Event field" value="${escape(condition.path)}">`
            + `<select data-field="op" aria-label="Operator">${(state.choices.operators || []).map(op => `<option value="${op}"${op === condition.op ? ' selected' : ''}>${escape(label(op))}</option>`).join('')}</select>`
            + `<input type="text" data-field="value" maxlength="200" placeholder="value" aria-label="Value" value="${escape(String(value))}">`
            + '<button type="button" data-remove-condition aria-label="Remove condition">✕</button>';
        el.conditions.append(line);
        el.addCondition.disabled = el.conditions.children.length >= state.limits.conditions;
    };
    const readConditions = () => [...el.conditions.children].map(line => {
        const path = line.querySelector('[data-field="path"]').value.trim();
        const op = line.querySelector('[data-field="op"]').value;
        const text = line.querySelector('[data-field="value"]').value.trim();
        if (op === 'exists') return {path, op};
        if (op === 'in') return {path, op, value: text.split(',').map(part => part.trim()).filter(Boolean)};
        if (op === 'gt' || op === 'lt') return {path, op, value: Number(text)};
        return {path, op, value: text};
    });
    const showHint = () => { el.hint.textContent = HINT[el.form.elements.action.value] || ''; };
    const open = rule => {
        state.open = rule;
        const form = el.form.elements;
        const values = rule || {name: '', enabled: true, trigger: 'location', action: 'narrator_line', action_text: '', npc_character_id: null, location_text: null,
            hour_from: null, hour_to: null, chance: 100, priority: 0, cooldown_seconds: 600, cooldown_scope: 'rule', wait_seconds: 120, conditions: []};
        el.title.textContent = rule ? 'Edit rule' : 'New rule';
        for (const key of ['name', 'trigger', 'action', 'action_text', 'chance', 'priority', 'cooldown_seconds', 'cooldown_scope', 'wait_seconds']) form[key].value = values[key];
        form.enabled.checked = values.enabled;
        form.npc.value = values.npc_character_id ? npcLabel(values.npc_character_id) : '';
        form.location_text.value = values.location_text || '';
        form.hour_from.value = values.hour_from ?? '';
        form.hour_to.value = values.hour_to ?? '';
        el.conditions.innerHTML = '';
        for (const condition of values.conditions) conditionRow(condition);
        el.addCondition.disabled = el.conditions.children.length >= state.limits.conditions;
        el.formStatus.textContent = '';
        showHint();
        el.dialog.showModal();
    };
    const optionalHour = value => value === '' ? null : Number(value);
    const readForm = () => {
        const form = el.form.elements;
        return {
            name: form.name.value.trim(), enabled: form.enabled.checked, trigger: form.trigger.value, action: form.action.value,
            action_text: form.action_text.value.trim(), npc_character_id: npcId(form.npc.value), location_text: form.location_text.value.trim() || null,
            hour_from: optionalHour(form.hour_from.value), hour_to: optionalHour(form.hour_to.value), chance: Number(form.chance.value),
            priority: Number(form.priority.value), cooldown_seconds: Number(form.cooldown_seconds.value), cooldown_scope: form.cooldown_scope.value,
            wait_seconds: Number(form.wait_seconds.value), conditions: readConditions(),
        };
    };

    el.add.addEventListener('click', () => { if (state.choices) open(null); });
    el.refresh.addEventListener('click', loadActivity);
    el.close.addEventListener('click', () => el.dialog.close());
    el.form.elements.action.addEventListener('change', showHint);
    el.addCondition.addEventListener('click', () => conditionRow());
    el.conditions.addEventListener('click', event => {
        if (!event.target.closest('[data-remove-condition]')) return;
        event.target.closest('.triggers-condition').remove();
        el.addCondition.disabled = false;
    });
    el.list.addEventListener('click', async event => {
        const edit = Number(event.target.closest('[data-trigger-edit]')?.dataset.triggerEdit);
        const remove = Number(event.target.closest('[data-trigger-delete]')?.dataset.triggerDelete);
        const rule = state.rules.find(candidate => candidate.id === (edit || remove));
        if (!rule || state.busy) return;
        if (edit) { open(rule); return; }
        if (!window.confirm(`Delete the rule “${rule.name}” and its fires?`)) return;
        const reply = await ctx.api.send(ctx.url.edit('/' + rule.id), {method: 'DELETE', body: {}, purpose: MARKER, signal: ctx.signal});
        await load(reply.ok ? 'Deleted.' : describe({code: reply.data?.error || '', message: 'The rule could not be deleted.'}));
    });
    el.form.addEventListener('submit', async event => {
        event.preventDefault();
        if (state.busy) return;
        let body;
        try { body = readForm(); } catch (error) { el.formStatus.textContent = error.message; return; }
        el.formStatus.textContent = 'Saving…';
        state.busy = true;
        try {
            const path = state.open ? '/' + state.open.id : '';
            await ctx.api.json(ctx.url.edit(path), {method: state.open ? 'PATCH' : 'POST', body, purpose: MARKER, signal: ctx.signal});
            el.dialog.close();
            state.busy = false;
            await load('Saved.');
        } catch (error) {
            state.busy = false;
            if (error.name !== 'AbortError') el.formStatus.textContent = describe(error);
        }
    });

    load();
    loadActivity();
});
