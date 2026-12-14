/**
 * Action Catalog: filters the server-rendered table and shows one action's details in a modal, the way the
 * donor Action Editor's live filters and Advanced Options modal work.
 *
 * A built-in entry whose details carry a metadata projection (data-ac-meta, from ActionCatalog::read) gets a
 * bounded editor for the fields it declares, from those this page supports: enabled, label, description, summary
 * and, for a sale, max_price, for take_gold_from_player, max_amount, for rent_room, cost_gold, or for hire_carriage
 * and hire_ferry, cost_gold and the allowed_npc_names driver roster. Its fixed scopes are shown read-only. It writes only through
 * /edit/action-metadata/{owner}/{id} with expected_revision and
 * X-Chim-Request: action-metadata, never applies an edit before the server answers, and keeps the draft on any refusal.
 *
 * A plugin declaration's Details carry no projection: the page never starts the plugin host. Opening one
 * reads GET /edit/action-metadata once per page (a failed read is not cached, so Try again reads it again) and
 * matches that exact owner (the manifest id) and case-sensitive action ID. The result is one of three states:
 * - an accepted provider's projection: the same editor, with enabled, label, description, summary and the typed
 *   values that provider declares, each typed by the server;
 * - a saved row reported under `unowned` (missing_owner): a read-only notice with its revision, since nothing in
 *   this server process applies, edits or resets it;
 * - neither: a read-only notice that no accepted provider published metadata for this ID.
 * Offer Preview reads one NPC's latest captured turn (or, given a request ID, that turn) with the reason each
 * built-in action was or was not offered, from GET /edit/action-offer-preview/{character_id}[/{request_id}]; it lists
 * NPCs from GET /edit/npc. Neither is read until the user asks.
 * Every built-in's Details carry its offer policy (data-ac-policy, from ActionEligibility::project): allow and deny
 * lists of NPC names and faction tags, the server role check where the action has a role, and its cooldown where it
 * has a hold. It writes the whole policy through PUT /edit/action-policy/core/{id} with expected_revision and
 * X-Chim-Request: action-policy; the row revision is shared with Edit metadata.
 * Interact Recipes lists the stock Interact recipes from GET /edit/interact-compositions when Load recipes is pressed,
 * and edits one at a time: enabled, label, failure narration and a typed list of registered steps. It writes through
 * PUT /edit/interact-compositions/{id} and POST .../{id}/reset with expected_revision and
 * X-Chim-Request: interact-compositions, and treats a stale revision, a refused merge and an unknown outcome as
 * the metadata editor does. No custom recipe or free-text plan is offered.
 * Every built-in also takes a return message, a category and, where it has no confirmation of its own, Ask first;
 * the policy section adds the context rules (who, NPC state, indoors or outdoors, places, game hours, Rechat).
 * Imported actions (CSV files and plugin content.actions) carry the same two projections. The Imported actions card
 * previews a CSV file through POST /edit/action-import/preview, imports the reviewed preview with its digest, and
 * exports or deletes a source; the Category filter can switch every shown action on or off in one batch.
 * Every server or user value is placed with textContent or a form value, never as markup.
 */
(() => {
    'use strict';
    const root = document.querySelector('.action-catalog-page');
    if (!root) return;
    const search = root.querySelector('#ac-search-input');
    const summary = root.querySelector('#ac-summary');
    const empty = root.querySelector('[data-ac-empty]');
    const emptyText = root.querySelector('[data-ac-empty-text]');
    const rows = Array.from(root.querySelectorAll('tr[data-ac-row]'));
    const dialog = root.querySelector('#ac-detail-dialog');
    const dialogTitle = root.querySelector('#ac-detail-title');
    const dialogSubtitle = root.querySelector('#ac-detail-subtitle');
    const dialogBody = root.querySelector('#ac-detail-body');
    const guard = root.querySelector('[data-ac-guard]');
    const totals = { builtin: Number(root.dataset.builtinTotal) || 0, plugin: Number(root.dataset.pluginTotal) || 0, imported: Number(root.dataset.importedTotal) || 0 };
    const pluginsReadable = root.dataset.pluginStatus === 'ok';
    const state = { query: '', source: 'all', category: 'all' };
    const categorySelect = root.querySelector('#ac-category');
    let opener = null;

    // Mark the shell's Action Catalog tab when the shell offers one.
    const tab = document.querySelector('.config-navigation [data-entity="actions"]');
    tab?.classList.add('active'); tab?.closest('.tab-group')?.classList.add('active'); tab?.setAttribute('aria-current', 'page');

    const plural = (count, one, many) => count + ' ' + (count === 1 ? one : many);
    const visibleRows = () => rows.filter((row) => !row.hidden);

    /** Applies the search and source filter and keeps an honest count, as the donor's "N of M shown". */
    function applyFilters() {
        const query = state.query.trim().toLowerCase();
        const shown = { builtin: 0, plugin: 0, imported: 0 };
        rows.forEach((row) => {
            const match = (state.source === 'all' || state.source === row.dataset.source)
                && (state.category === 'all' || state.category === row.dataset.category)
                && (query === '' || row.dataset.search.includes(query));
            row.hidden = !match;
            if (match) shown[row.dataset.source] += 1;
        });
        const builtinOn = state.source === 'all' || state.source === 'builtin';
        const pluginOn = state.source === 'all' || state.source === 'plugin';
        const importedOn = state.source === 'all' || state.source === 'imported';
        const total = shown.builtin + shown.plugin + shown.imported;
        root.querySelectorAll('[data-ac-bulk]').forEach((control) => { control.disabled = state.category === 'all' || total === 0; });

        const parts = [];
        if (builtinOn) parts.push(shown.builtin + ' of ' + plural(totals.builtin, 'built-in action', 'built-in actions'));
        if (pluginOn && pluginsReadable) parts.push(shown.plugin + ' of ' + plural(totals.plugin, 'plugin declaration', 'plugin declarations'));
        if (importedOn) parts.push(shown.imported + ' of ' + plural(totals.imported, 'imported action', 'imported actions'));
        summary.textContent = (parts.length ? parts.join(', ') + ' shown' : 'Nothing shown')
            + (pluginOn && !pluginsReadable ? '; plugin declarations unavailable' : '');

        // An empty result explains itself; an empty plugin inventory is not a search miss.
        const filtered = query !== '' || state.source !== 'all' || state.category !== 'all';
        const noMatch = total === 0 && filtered;
        empty.hidden = !noMatch;
        if (noMatch) {
            let text;
            if (query === '' && state.source === 'plugin') {
                text = pluginsReadable ? 'No plugin declares an action.' : 'Plugin declarations could not be read, so none are listed.';
            } else {
                text = (query === '' ? 'No actions match the filters' : 'No actions match "' + state.query.trim() + '"')
                    + (state.source === 'all' ? '' : ' in ' + (state.source === 'builtin' ? 'built-in actions' : state.source === 'imported' ? 'imported actions' : 'plugin declarations'))
                    + '. Search looks at the label, the protocol ID and the owner.'
                    + (pluginOn && !pluginsReadable ? ' Plugin declarations could not be read, so they were not searched.' : '');
            }
            emptyText.textContent = text;
        }
        root.querySelector('.table-container table').hidden = noMatch;
    }

    function resetFilters() {
        state.query = '';
        state.source = 'all';
        state.category = 'all';
        search.value = '';
        if (categorySelect) categorySelect.value = 'all';
        root.querySelector('#ac-source-all').checked = true;
        applyFilters();
        search.focus();
    }

    // ---- Action metadata editor -------------------------------------------------------------------------

    const MARKER = 'action-metadata';
    // The fields this page edits, in the server's order. Anything else in a projection is not shown.
    const FIELDS = [
        { name: 'enabled', label: 'Enabled', type: 'boolean' },
        { name: 'label', label: 'Display label', type: 'string', note: 'Display only: shown in this catalog. The model and the game still use the protocol ID.' },
        { name: 'description', label: 'Description', type: 'string', rows: 5 },
        { name: 'summary', label: 'Summary', type: 'string', rows: 2 },
        { name: 'max_price', label: 'Price cap', type: 'integer', unit: 'gold', valueLabel: 'Highest price (gold)', note: 'The highest price, in gold, a sale may ask. A cap of 0 disables sales.' },
        // take_gold_from_player's bound; its limits and default come from the projection.
        { name: 'max_amount', label: 'Maximum gold', type: 'integer', unit: 'gold', valueLabel: 'Maximum gold' },
        // rent_room's fee; its limits and default come from the projection. It is neither a cap nor a sale price.
        { name: 'cost_gold', label: 'Room fee', type: 'integer', unit: 'gold', valueLabel: 'Room fee (gold)', note: 'Each rental uses the saved fee.' },
        // hire_carriage's and hire_ferry's driver roster: one exact name per line. The only field whose text keeps line breaks.
        { name: 'allowed_npc_names', label: 'Allowed drivers', type: 'string', rows: 6, multiline: true, valueLabel: 'Driver names', note: 'One exact driver name per line.' },
        { name: 'return_message', label: 'Return message', type: 'string', rows: 2, optional: true, note: 'Written into the NPC\'s next prompt when the action happened, instead of the standard wording. Tokens: {npc} {player} {target} {item} {amount} {result}. Empty uses the standard wording.' },
        { name: 'confirmation', label: 'Ask before doing this', type: 'string', valueLabel: 'When the NPC chooses it', note: 'Ask shows Allow and Cancel in game before the action runs. Cancel stops it, and the NPC is told it did not happen.' },
        { name: 'category', label: 'Category', type: 'string', valueLabel: 'Category' },
    ];
    // Labels of the option values the server sends for confirmation and category.
    const OPTION_LABELS = {
        none: 'Do it without asking', ask: 'Ask Allow or Cancel first',
        movement: 'Movement', companion: 'Companion', combat: 'Combat', trade: 'Trade', items: 'Items', social: 'Social',
        services: 'Services', crime: 'Crime', books_music: 'Books & Music', narrator: 'Narrator', custom: 'Custom',
    };
    // An imported action's owner: import_<source> for a CSV file. A plugin's content.actions use the plugin id.
    const IMPORT_OWNER_PATTERN = /^import_[a-z0-9]{1,24}$/;
    const CORE = 'core';
    const ID_PATTERN = /^[a-z][a-z0-9_]{0,63}$/;
    // A plugin owner is its manifest id and its action ID is the wire name, kept case-sensitive
    // (ActionMetadata::acceptsOwner / acceptsActionId).
    const PLUGIN_OWNER_PATTERN = /^[a-z][a-z0-9]*(?:-[a-z0-9]+)*$/;
    const PLUGIN_OWNER_MAX = 64;
    const PLUGIN_ID_PATTERN = /^[A-Za-z][A-Za-z0-9_]{0,63}$/;
    // A typed value a plugin declares; its name is never one of the text fields above.
    const VALUE_NAME_PATTERN = /^[a-z][a-z0-9_]{0,63}$/;
    const TEXT_FIELDS = FIELDS.slice(0, 4);
    const isCore = (saved) => saved.owner === CORE;
    // An imported action is edited with the same fields as a built-in; its projection says so.
    const isImported = (saved) => saved.imported === true;
    const pluginKeyOk = (owner, id) => typeof owner === 'string' && owner.length <= PLUGIN_OWNER_MAX && PLUGIN_OWNER_PATTERN.test(owner)
        && typeof id === 'string' && PLUGIN_ID_PATTERN.test(id);
    const CONTROL = /\p{C}/u;
    // A multiline field keeps its line breaks as LF, whether they arrive as CRLF, CR or LF; other text is left as is.
    const normalized = (spec, value) => (spec.multiline && typeof value === 'string' ? value.replace(/\r\n?/g, '\n') : value);
    // One editor per action key, kept while the page is open so closing the dialog never loses a draft.
    const editors = new Map();
    let current = null;
    // The key of the action whose Details are open, set before its editor exists.
    let openKey = null;

    const isObject = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
    const isInt = (value) => Number.isInteger(value) && value >= 0;
    const typed = (type, value) => (type === 'boolean' ? typeof value === 'boolean'
        : type === 'integer' ? Number.isInteger(value) : typeof value === 'string');

    /** Whether one field of a projection has every value this page needs; a missing or odd field stays read-only. */
    function usableField(spec, field) {
        if (!isObject(field) || field.type !== spec.type || !typed(spec.type, field.default) || !typed(spec.type, field.effective)
            || (field.supplied !== null && !typed(spec.type, field.supplied))) return false;
        if (spec.type === 'string' && Array.isArray(field.options)) return field.options.every((option) => typeof option === 'string');
        if (spec.type === 'string') return isInt(field.min_length) && isInt(field.max_length) && field.min_length <= field.max_length;
        if (spec.type === 'integer') return Number.isInteger(field.minimum) && Number.isInteger(field.maximum) && field.minimum <= field.maximum;
        return true;
    }

    /** Whether a projection names a declared action this page may address. */
    function validProjection(action) {
        if (!isObject(action) || !isInt(action.revision) || !isObject(action.fields) || !Array.isArray(action.problems)) return false;
        return action.owner === CORE || IMPORT_OWNER_PATTERN.test(action.owner)
            ? typeof action.id === 'string' && ID_PATTERN.test(action.id)
            : pluginKeyOk(action.owner, action.id);
    }

    const humanize = (name) => name.charAt(0).toUpperCase() + name.slice(1).replace(/_/g, ' ');
    const TYPE_WORDS = { boolean: 'on or off', integer: 'whole number', string: 'text' };
    /**
     * The specs of a plugin projection: the four text fields, then each typed value it declares, in the
     * server's order and with the server's type. No core unit, cap or relabel applies to these.
     */
    function pluginSpecs(saved) {
        const specs = TEXT_FIELDS.filter((spec) => Object.hasOwn(saved.fields, spec.name));
        Object.keys(saved.fields).forEach((name) => {
            if (TEXT_FIELDS.some((spec) => spec.name === name) || !VALUE_NAME_PATTERN.test(name)) return;
            const field = saved.fields[name];
            const type = isObject(field) && Object.hasOwn(TYPE_WORDS, field.type) ? field.type : null;
            if (!type) return;
            const long = type === 'string' && isInt(field.max_length) && field.max_length > 120;
            specs.push({
                name, label: humanize(name), type, value: true, rows: long ? 3 : undefined,
                valueLabel: type === 'integer' ? 'Number' : 'Text', checkLabel: 'On',
                note: 'Declared by the provider as ' + name + ' (' + TYPE_WORDS[type] + '). It is passed to the action when it runs.',
            });
        });
        return specs;
    }

    // A sale projection carries sale_blocked_by_invalid_override; only a core sale declares the price cap.
    const isSale = (saved) => isCore(saved) && (typeof saved.sale_blocked_by_invalid_override === 'boolean' || Object.hasOwn(saved.fields, 'max_price'));
    // The fields this action declares. A sale always declares its price cap, so a sale without one shows it read-only;
    // any other field the projection does not name is not shown at all.
    const specsOf = (saved) => (!isCore(saved) && !isImported(saved) ? pluginSpecs(saved) : FIELDS.filter((spec) => Object.hasOwn(saved.fields, spec.name) || (spec.name === 'max_price' && isSale(saved))))
        .map((spec) => saved.owner === 'core' && saved.id === 'hire_carriage' && spec.name === 'cost_gold'
            ? { ...spec, label: 'Carriage fare', valueLabel: 'Fare (gold)', note: 'Each ride uses the saved fare.' }
            : saved.owner === 'core' && saved.id === 'hire_ferry' && spec.name === 'cost_gold'
                ? { ...spec, label: 'Ferry fare', valueLabel: 'Fare (gold)', note: 'Each ride uses the saved fare.' }
                : spec);
    const fieldOf = (saved, spec) => (Object.hasOwn(saved.fields, spec.name) && usableField(spec, saved.fields[spec.name]) ? saved.fields[spec.name] : null);
    const problemsFor = (saved, name) => saved.problems.filter((problem) => isObject(problem) && problem.field === name && typeof problem.reason === 'string');
    const actionProblems = (saved) => saved.problems.filter((problem) => isObject(problem) && typeof problem.reason === 'string'
        && (typeof problem.field !== 'string' || !specsOf(saved).some((spec) => spec.name === problem.field)));
    // Whether anything is stored: a valid override or a value the server skips. A revision above 0 alone is not.
    const hasOverrides = (saved) => (typeof saved.has_overrides === 'boolean' ? saved.has_overrides
        : saved.problems.length > 0 || specsOf(saved).some((spec) => (fieldOf(saved, spec)?.supplied ?? null) !== null));
    // The saved fields that decide whether the action is offered at all. A sale also stops on its price cap,
    // take_gold_from_player on its maximum, rent_room on its fee and hire_carriage and hire_ferry on their fee and driver roster,
    // when the projection declares them.
    // A plugin action stops on enabled and on each typed value it declares, as its server guards do.
    const gateFields = (saved) => (isImported(saved) ? ['enabled'] : !isCore(saved) ? ['enabled', ...pluginSpecs(saved).filter((spec) => spec.value).map((spec) => spec.name)]
        : isSale(saved) ? ['enabled', 'max_price']
            : ['enabled', ...['max_amount', 'cost_gold', 'allowed_npc_names'].filter((name) => Object.hasOwn(saved.fields, name))]);
    const gateProblem = (saved, problem) => isObject(problem) && typeof problem.reason === 'string'
        && (typeof problem.field !== 'string' || problem.field === '' || gateFields(saved).includes(problem.field));
    // A sale says so itself: a stored enabled or price cap the server cannot apply, or an unreadable override, stops
    // every sale. Another action has no flag; the server leaves it unoffered on an unreadable override or a stored
    // enabled it rejects (CompanionOrders::policyFor), so the same problems mark it here.
    const saleBlocked = (saved) => (isSale(saved) ? saved.sale_blocked_by_invalid_override === true
        : typeof saved.blocked_by_invalid_override === 'boolean' ? saved.blocked_by_invalid_override
            : saved.problems.some((problem) => gateProblem(saved, problem)));
    const blockReasons = (saved) => saved.problems.filter((problem) => gateProblem(saved, problem)).map((problem) => problem.reason);
    // The fixed scopes an action is offered in, when the projection names them. They are never written.
    const SCOPE_LABELS = { npc: 'NPC dialogue', director: 'Director' };
    const scopesOf = (saved) => (Array.isArray(saved.scopes) && saved.scopes.every((scope) => typeof scope === 'string' && /^[a-z][a-z0-9_]{0,31}$/.test(scope))
        ? saved.scopes : null);

    /**
     * Shows the effective instruction and summary in one copy of an action's Details, and says whether the
     * instruction is the supplied text or a saved override. A field the projection did not send is left as rendered.
     */
    function paintEffectiveText(scope, description, summaryField, plugin = false) {
        const instruction = scope.querySelector('[data-ac-effective-instruction]');
        const note = scope.querySelector('[data-ac-instruction-note]');
        const summaryText = scope.querySelector('[data-ac-effective-summary]');
        if (description) {
            if (instruction && instruction.textContent !== description.effective) instruction.textContent = description.effective;
            if (note) {
                note.textContent = plugin
                    ? (description.supplied === null
                        ? 'The description its accepted provider declares. When the provider offers this action on a turn, the model receives this text. Edit metadata above can override it.'
                        : 'Saved override from Edit metadata above. When the provider offers this action on a turn, the model receives this text. The provider\'s declared text is its default.')
                    : description.supplied === null
                        ? 'Supplied text from the source. Edit metadata above can override it.'
                        : 'Saved override from Edit metadata above. The supplied text is its default.';
            }
            // A plugin's Details start with the provider-written note; a projection replaces it with the text.
            if (plugin) {
                scope.querySelector('[data-ac-instruction-default]')?.setAttribute('hidden', '');
                instruction?.removeAttribute('hidden');
                note?.removeAttribute('hidden');
            }
        }
        if (summaryField && summaryText && summaryText.textContent !== summaryField.effective) summaryText.textContent = summaryField.effective;
    }

    /** Shows the saved state on the row, its Details and the dialog title, and keeps search matching the label. */
    function syncRow(key, saved) {
        const row = rows.find((candidate) => candidate.dataset.key === key);
        if (!row) return;
        const pill = row.querySelector('[data-ac-override-pill]');
        if (pill) pill.hidden = !hasOverrides(saved);
        const blockedPill = row.querySelector('[data-ac-blocked-pill]');
        if (blockedPill) blockedPill.hidden = !saleBlocked(saved);
        const source = Array.from(root.querySelectorAll('template[data-ac-detail]')).find((candidate) => candidate.dataset.acDetail === key);
        // The row, the stored Details and an open dialog all show the text the model now receives.
        const description = fieldOf(saved, FIELDS.find((candidate) => candidate.name === 'description'));
        const summaryField = fieldOf(saved, FIELDS.find((candidate) => candidate.name === 'summary'));
        const rowText = row.querySelector('[data-ac-row-text]');
        if (rowText && description && summaryField) {
            const text = summaryField.effective.trim() !== '' ? summaryField.effective : description.effective;
            if (rowText.textContent !== text) rowText.textContent = text;
        }
        const plugin = !isCore(saved);
        if (source) paintEffectiveText(source.content, description, summaryField, plugin);
        if (dialog.open && openKey === key) paintEffectiveText(dialogBody, description, summaryField, plugin);
        const field = fieldOf(saved, FIELDS.find((candidate) => candidate.name === 'label'));
        if (!field || field.effective.trim() === '') return;
        const label = field.effective;
        const name = row.querySelector('.action-name-text');
        if (name && name.textContent !== label) name.textContent = label;
        row.querySelector('[data-ac-open]')?.setAttribute('aria-label', 'Details: ' + label);
        if (source) source.dataset.title = label;
        if (dialog.open && openKey === key && dialogTitle.textContent !== label) dialogTitle.textContent = label;
        // Search keeps the ID, family and owner, and matches both the shown label and the default one.
        if (row.dataset.searchFixed !== undefined) {
            row.dataset.search = [row.dataset.searchFixed, label, field.default].join(' ').toLowerCase();
            if (state.query.trim() !== '') applyFilters();
        }
    }

    /** The draft of a saved projection: Override where an override is saved, otherwise Default. */
    function freshDraft(saved) {
        const draft = {};
        specsOf(saved).forEach((spec) => {
            const field = fieldOf(saved, spec);
            if (!field) return;
            const value = field.supplied !== null ? field.supplied : field.default;
            draft[spec.name] = { mode: field.supplied !== null ? 'override' : 'default', value: spec.type === 'integer' ? String(value) : normalized(spec, value), clear: false };
        });
        return draft;
    }

    function fieldDirty(saved, spec, entry) {
        const field = fieldOf(saved, spec);
        if (!field || !entry) return false;
        if (entry.mode === 'default') return field.supplied !== null || entry.clear;
        if (field.supplied === null) return true;
        return spec.type === 'integer' ? entry.value.trim() !== String(field.supplied) : entry.value !== normalized(spec, field.supplied);
    }
    const dirtyFields = (ed) => specsOf(ed.saved).filter((spec) => fieldDirty(ed.saved, spec, ed.draft[spec.name]));
    const isDirty = (ed) => ed.saved !== null && dirtyFields(ed).length > 0;

    /** Mirrors the server's bounds so a bad value is marked before any request; the server still decides. */
    function fieldError(spec, field, entry) {
        if (entry.mode !== 'override') return '';
        if (spec.type === 'integer') {
            const text = entry.value.trim();
            // A plugin may declare a negative minimum; core bounds start at 0, so they still refuse a sign.
            const number = /^-?\d+$/.test(text) ? Number(text) : NaN;
            return Number.isSafeInteger(number) && number >= field.minimum && number <= field.maximum
                ? '' : 'Enter a whole number from ' + field.minimum + ' to ' + field.maximum + '.';
        }
        if (spec.type === 'string' && Array.isArray(field.options)) {
            return field.options.includes(entry.value) ? '' : 'Choose one of the listed values.';
        }
        if (spec.type === 'string') {
            if (spec.optional && entry.value === '') return '';
            if (entry.value.trim() === '') return 'Enter text, or choose Default.';
            const value = normalized(spec, entry.value);
            if (spec.multiline) {
                if (CONTROL.test(value.replace(/\n/g, ''))) return 'Control characters other than line breaks are not allowed.';
            } else if (CONTROL.test(value)) {
                return 'Line breaks and control characters are not allowed.';
            }
            const length = Array.from(value).length;
            if (length < field.min_length || length > field.max_length) {
                return 'Use ' + field.min_length + ' to ' + field.max_length + ' characters; this has ' + length + '.';
            }
        }
        return '';
    }

    const display = (spec, value) => (spec.type === 'boolean' ? (value ? 'On' : 'Off')
        : typeof value === 'string' && Object.hasOwn(OPTION_LABELS, value) && (spec.name === 'confirmation' || spec.name === 'category') ? OPTION_LABELS[value]
            : value === '' ? '(empty)' : String(value));

    const make = (tag, attributes = {}, text) => {
        const node = document.createElement(tag);
        Object.entries(attributes).forEach(([name, value]) => {
            if (value === false || value === null || value === undefined) return;
            node.setAttribute(name, value === true ? '' : String(value));
        });
        if (text !== undefined) node.textContent = text;
        return node;
    };
    const button = (text, attributes, extra = '') => make('button', { type: 'button', class: ('action-button secondary ' + extra).trim(), ...attributes }, text);

    const actionPath = (ed, suffix = '') => root.dataset.apiBase + '/' + encodeURIComponent(ed.owner) + '/' + encodeURIComponent(ed.id) + suffix;

    // Only a refusal stated in readable JSON has a known outcome; a lost connection, a server failure or an
    // unreadable answer leaves a write's outcome unknown.
    async function api(url, method = 'GET', body, marker = MARKER) {
        const write = body !== undefined;
        let reply;
        try {
            reply = await fetch(url, {
                method, cache: 'no-store', credentials: 'same-origin',
                headers: { Accept: 'application/json', ...(write ? { 'Content-Type': 'application/json', 'X-Chim-Request': marker } : {}) },
                ...(write ? { body: JSON.stringify(body) } : {}),
            });
        } catch {
            throw Object.assign(new Error('The server could not be reached.'), { unknown: true });
        }
        const value = await reply.json().catch(() => null);
        if (!reply.ok) {
            const message = isObject(value) && typeof value.error === 'string' ? value.error : '';
            throw Object.assign(new Error(message || 'The server answered HTTP ' + reply.status + '.'), {
                status: reply.status, code: message, body: isObject(value) ? value : null, unknown: message === '' || reply.status >= 500,
            });
        }
        if (!isObject(value)) throw Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
        return value;
    }

    function describe(error) {
        if (error.code === 'invalid_origin') return 'The server refused a change it could not confirm came from this page. Reload the page and try again.';
        if (error.code === 'forbidden') return 'This server accepts metadata changes only from a browser on its own machine.';
        if (error.code === 'revision_exhausted') return 'This action has used every revision number, so this server cannot store another change to it.';
        if (error.status === 404) return 'This action is no longer editable on this server. Reload the page.';
        return error.message;
    }

    /** Takes a server projection as the saved state; with keepDraft, fields the user had changed keep their draft. */
    function adopt(ed, action, keepDraft) {
        const before = ed.saved;
        const draft = freshDraft(action);
        if (keepDraft && before) {
            specsOf(action).forEach((spec) => {
                const entry = ed.draft[spec.name];
                if (draft[spec.name] && fieldDirty(before, spec, entry)) {
                    draft[spec.name] = { ...entry, clear: entry.clear && problemsFor(action, spec.name).length > 0 };
                }
            });
        }
        ed.saved = action;
        ed.draft = draft;
        ed.errors = {};
        // A projection read from the server settles any earlier conflict or unknown outcome.
        ed.conflict = null;
        ed.conflictKnown = false;
        ed.unknown = false;
        syncRow(ed.key, action);
    }

    function editorFor(key, section) {
        if (editors.has(key)) return editors.get(key);
        let saved = null;
        try { saved = JSON.parse(section.dataset.acMeta || 'null'); } catch { saved = null; }
        return newEditor(key, validProjection(saved) ? saved : null);
    }

    /** Keeps one editor per action key; saved is a valid projection, or null for a read-only notice. */
    function newEditor(key, saved) {
        const ed = {
            key, saved, owner: saved?.owner, id: saved?.id, draft: saved ? freshDraft(saved) : {},
            errors: {}, message: null, busy: false, unknown: false, conflict: null, conflictKnown: false, confirmReset: false, ui: null,
        };
        editors.set(key, ed);
        return ed;
    }

    const mounted = (ed) => ed.ui !== null && ed.ui.host.isConnected;

    /** Builds the editor into its section. It is rebuilt after each server answer; typing only refreshes it. */
    function render(ed) {
        const host = ed.ui.host;
        host.replaceChildren();
        ed.ui.fields = {};
        if (ed.saved === null) {
            host.append(make('p', { class: 'ac-section-text' }, 'The saved metadata could not be read, so this action stays read-only here. Reload the page to try again.'));
            return;
        }
        const form = make('form', { class: 'ac-meta-form', novalidate: true });
        ed.ui.form = form;
        if (!isCore(ed.saved)) form.append(renderProvenance(ed.saved));
        const status = make('p', { class: 'ac-meta-status', id: 'ac-meta-status', role: 'status', tabindex: '-1' });
        ed.ui.status = status;
        form.append(status);

        const blocked = saleBlocked(ed.saved);
        if (blocked) {
            // The action fails closed here, so the defaults shown below are not what dialogue would use.
            const note = make('div', { class: 'ac-notice ac-notice-error ac-meta-blocked', 'data-ac-meta-blocked': true });
            const lead = make('p');
            if (isSale(ed.saved)) {
                lead.append(make('strong', {}, 'Sale unavailable.'),
                    ' NPCs cannot offer or complete a sale until this is repaired. A saved value that controls sales cannot be applied, and no default is used in its place.');
            } else {
                lead.append(make('strong', {}, 'Action not offered.'),
                    ' NPCs are not offered this action, and it is not sent to the game, until this is repaired. A saved value that controls this action cannot be applied, and no default is used in its place.');
            }
            note.append(lead);
            const reasons = blockReasons(ed.saved);
            if (reasons.length) {
                const list = make('ul');
                reasons.forEach((reason) => list.append(make('li', {}, reason)));
                note.append(list);
            }
            note.append(make('p', {}, 'To repair it, remove the invalid saved value below and save, or reset all to defaults.'));
            form.append(note);
        }

        const general = actionProblems(ed.saved);
        if (general.length) {
            const note = make('div', { class: 'ac-notice ac-notice-error' });
            note.append(make('p', {}, blocked
                ? 'Some saved values are not valid for this action. Reset all to defaults removes them.'
                : 'Some saved values are not valid for this action and are skipped. Reset all to defaults removes them.'));
            const list = make('ul');
            general.forEach((problem) => list.append(make('li', {}, problem.reason)));
            note.append(list);
            form.append(note);
        }

        if (isCore(ed.saved)) {
            const scopes = scopesOf(ed.saved);
            if (scopes) form.append(renderScopes(scopes));
        } else {
            form.append(renderProviderScopes());
        }

        specsOf(ed.saved).forEach((spec) => form.append(renderField(ed, spec)));

        const conflict = make('div', { class: 'ac-notice ac-notice-error ac-meta-review', 'data-ac-meta-review': true, tabindex: '-1', hidden: true });
        ed.ui.review = conflict;
        form.append(conflict);

        const confirm = make('div', { class: 'ac-notice ac-notice-error ac-meta-confirm', role: 'group', 'aria-labelledby': 'ac-meta-confirm-text', hidden: true });
        confirm.append(make('p', { id: 'ac-meta-confirm-text' }));
        const confirmButtons = make('div', { class: 'ac-meta-buttons' });
        const cancelReset = button('Cancel', { 'data-ac-meta-cancel-reset': true });
        const doReset = button('Reset all', { 'data-ac-meta-do-reset': true }, 'delete-button');
        confirmButtons.append(cancelReset, doReset);
        confirm.append(confirmButtons);
        ed.ui.confirm = confirm;
        form.append(confirm);

        const bar = make('div', { class: 'ac-meta-bar' });
        const count = make('span', { class: 'ac-meta-count', 'aria-live': 'polite' });
        const buttons = make('div', { class: 'ac-meta-buttons' });
        const saveButton = make('button', { type: 'submit', class: 'action-button save-button' }, 'Save changes');
        const discard = button('Discard changes', { 'data-ac-meta-discard': true });
        const resetAll = button('Reset all to defaults', { 'data-ac-meta-reset': true }, 'ac-danger-button');
        buttons.append(saveButton, discard, resetAll);
        bar.append(count, buttons);
        Object.assign(ed.ui, { count, saveButton, discard, resetAll });
        form.append(bar);

        form.addEventListener('submit', (event) => { event.preventDefault(); save(ed); });
        form.addEventListener('input', (event) => onInput(ed, event));
        form.addEventListener('change', (event) => onInput(ed, event));
        form.addEventListener('keydown', (event) => {
            // These fields cannot hold line breaks, so Enter in a text box neither adds one nor saves.
            // The driver roster is the one exception: Enter starts its next name, as in any textarea.
            if (event.key === 'Enter' && event.target.matches('textarea:not([data-ac-multiline])')) event.preventDefault();
        });
        form.addEventListener('click', (event) => onClick(ed, event));
        host.append(form);
        refresh(ed);
    }

    /** The scopes the action is offered in, read-only: the action fixes them, and no write names them. */
    function renderScopes(scopes) {
        const box = make('div', { class: 'ac-meta-scopes', 'data-ac-meta-scopes': true });
        const facts = make('dl', { class: 'ac-facts' });
        const value = make('dd');
        if (scopes.length === 0) value.textContent = 'None';
        scopes.forEach((scope, index) => {
            if (index) value.append(' ');
            value.append(make('span', { class: 'status-pill scope', 'data-scope': scope }, SCOPE_LABELS[scope] || scope));
        });
        facts.append(make('dt', {}, 'Offered in'), value);
        box.append(facts, make('p', { class: 'helper-text' }, 'Fixed by the action. Scopes cannot be edited here.'));
        return box;
    }

    /** A plugin action has no fixed scope list: its provider decides each turn, and no write names one. */
    function renderProviderScopes() {
        const box = make('div', { class: 'ac-meta-scopes', 'data-ac-meta-scopes': true });
        const facts = make('dl', { class: 'ac-facts' });
        facts.append(make('dt', {}, 'Offered in'), make('dd', {}, 'Wherever its provider offers it on a turn'));
        box.append(facts, make('p', { class: 'helper-text' }, 'The provider decides. Scopes cannot be edited here.'));
        return box;
    }

    /**
     * Which registration this projection came from. The manifest facts above are what is on disk; this is the
     * owner and wire name this server process accepted, matched exactly.
     */
    function renderProvenance(saved) {
        const box = make('div', { class: 'ac-meta-scopes', 'data-ac-meta-provenance': true });
        const facts = make('dl', { class: 'ac-facts' });
        const owner = make('dd');
        owner.append(make('code', {}, saved.owner));
        const id = make('dd');
        id.append(make('code', {}, saved.id));
        facts.append(make('dt', {}, 'Accepted owner'), owner, make('dt', {}, 'Action ID'), id);
        box.append(facts, make('p', { class: 'helper-text' },
            'Read from this server\'s accepted provider. Saved values apply only while that provider is registered and offers this action.'));
        return box;
    }

    function renderField(ed, spec) {
        const field = fieldOf(ed.saved, spec);
        const base = 'ac-meta-' + spec.name;
        const box = make('fieldset', { class: 'ac-meta-field', 'data-field': spec.name });
        const legend = make('legend', {}, spec.label + ' ');
        box.append(legend);
        if (!field) {
            box.disabled = true;
            box.append(make('p', { class: 'helper-text' }, 'The server did not send this field, so it cannot be edited here.'));
            return box;
        }
        const pill = make('span', { class: 'status-pill' });
        const dirtyMark = make('span', { class: 'status-pill scope', hidden: true }, 'Unsaved');
        legend.append(pill, ' ', dirtyMark);

        const controls = make('div', { class: 'ac-meta-controls' });
        const modeWrap = make('div', { class: 'ac-meta-mode' });
        modeWrap.append(make('label', { for: base + '-mode' }, 'Value'));
        const mode = make('select', { id: base + '-mode', 'data-ac-mode': spec.name });
        mode.append(make('option', { value: 'default' }, 'Default'), make('option', { value: 'override' }, 'Override'));
        modeWrap.append(mode);

        const valueWrap = make('div', { class: 'ac-meta-value' });
        const hintId = base + '-hint';
        const errorId = base + '-error';
        let input;
        if (spec.type === 'boolean') {
            input = make('input', { type: 'checkbox', id: base + '-value', 'data-ac-value': spec.name, 'aria-describedby': errorId });
            const check = make('label', { class: 'ac-meta-check', for: base + '-value' });
            check.append(input, ' ' + (spec.checkLabel || 'Offer this action'));
            valueWrap.append(check);
        } else {
            valueWrap.append(make('label', { for: base + '-value' }, spec.valueLabel || (spec.type === 'integer' ? 'Value' : 'Text')));
            input = Array.isArray(field.options)
                ? make('select', { id: base + '-value', 'data-ac-value': spec.name })
                : spec.rows
                ? make('textarea', { id: base + '-value', rows: spec.rows, 'data-ac-value': spec.name, spellcheck: spec.multiline ? 'false' : 'true', 'data-ac-multiline': spec.multiline || null })
                : make('input', spec.type === 'integer'
                    ? { type: 'number', inputmode: 'numeric', min: field.minimum, max: field.maximum, step: 1, id: base + '-value', 'data-ac-value': spec.name }
                    : { type: 'text', id: base + '-value', autocomplete: 'off', 'data-ac-value': spec.name });
            if (Array.isArray(field.options)) {
                field.options.forEach((option) => input.append(make('option', { value: option }, OPTION_LABELS[option] || humanize(option))));
            }
            input.setAttribute('aria-describedby', hintId + ' ' + errorId);
            valueWrap.append(input);
        }
        controls.append(modeWrap, valueWrap);
        box.append(controls);

        const hint = make('p', { class: 'helper-text ac-meta-hint', id: hintId });
        if (spec.type === 'boolean') hint.hidden = true;
        const error = make('p', { class: 'ac-meta-error', id: errorId, hidden: true });
        box.append(hint, error);
        if (spec.note) {
            const noteId = base + '-note';
            box.append(make('p', { class: 'helper-text ac-meta-note', id: noteId }, spec.note));
            input.setAttribute('aria-describedby', noteId + ' ' + input.getAttribute('aria-describedby'));
        }

        // Saved state, apart from the draft: the owner's default, the stored override, and what applies.
        const facts = make('dl', { class: 'ac-facts ac-meta-values' });
        const problems = problemsFor(ed.saved, spec.name);
        const sale = isSale(ed.saved);
        const blocked = saleBlocked(ed.saved) && gateFields(ed.saved).includes(spec.name);
        const shownValue = (value) => display(spec, value)
            + (spec.unit ? ' ' + spec.unit : '')
            + (spec.name === 'max_price' && value === 0 ? ' (sales disabled)' : '')
            + (spec.name === 'enabled' && value === false ? (sale ? ' (sales disabled)' : ' (not offered)') : '');
        facts.append(make('dt', {}, 'Default'), make('dd', { class: 'ac-meta-text' }, shownValue(normalized(spec, field.default))));
        facts.append(make('dt', {}, 'Saved override'), make('dd', { class: 'ac-meta-text' }, field.supplied === null
            ? (problems.length ? (blocked ? (sale ? 'Not valid; sales blocked' : 'Not valid; action not offered') : 'Not valid; skipped') : 'None') : shownValue(normalized(spec, field.supplied))));
        const effective = blocked
            ? (sale ? 'None: sales are unavailable until the invalid saved value is repaired.'
                : 'None: this action is not offered until the invalid saved value is repaired.')
            : (field.supplied === null ? 'The default' : 'The saved override') + (spec.type === 'string' ? '' : ': ' + shownValue(field.effective));
        facts.append(make('dt', {}, spec.name === 'max_price' ? 'Effective cap' : 'Effective'), make('dd', { 'data-ac-effective': spec.name }, effective));
        box.append(facts);

        let clear = null;
        if (problems.length) {
            const note = make('div', { class: 'ac-meta-problem' });
            problems.forEach((problem) => note.append(make('p', {}, problem.reason)));
            clear = button('Remove the invalid saved value', { 'data-ac-clear': spec.name });
            note.append(clear);
            box.append(note);
        }
        ed.ui.fields[spec.name] = { box, pill, dirtyMark, mode, input, hint, error, clear };
        return box;
    }

    /** Shows the draft in the controls: Default disables the value and shows the default without forgetting the draft. */
    function paintField(ed, spec) {
        const parts = ed.ui.fields[spec.name];
        const field = fieldOf(ed.saved, spec);
        const entry = ed.draft[spec.name];
        if (!parts || !field || !entry) return;
        const locked = ed.busy || ed.unknown;
        const overriding = entry.mode === 'override';
        parts.mode.value = entry.mode;
        parts.mode.disabled = locked;
        parts.input.disabled = locked || !overriding;
        const shown = overriding ? entry.value : (spec.type === 'integer' ? String(field.default) : normalized(spec, field.default));
        if (spec.type === 'boolean') parts.input.checked = shown;
        else if (parts.input.value !== shown) parts.input.value = shown;
        parts.pill.className = 'status-pill ' + (field.supplied !== null ? 'custom' : 'base');
        parts.pill.textContent = field.supplied !== null ? 'Overridden' : 'Default';
        parts.dirtyMark.hidden = !fieldDirty(ed.saved, spec, entry);
        if (spec.type === 'string') {
            const length = Array.from(shown).length;
            parts.hint.textContent = length + ' of ' + field.max_length + ' characters' + (overriding ? '' : ' (default)');
        } else if (spec.type === 'integer') {
            parts.hint.textContent = 'From ' + field.minimum + ' to ' + field.maximum + (spec.unit ? ' ' + spec.unit : '') + '.';
        }
        const message = ed.errors[spec.name] || '';
        parts.error.textContent = message;
        parts.error.hidden = message === '';
        if (message) parts.input.setAttribute('aria-invalid', 'true'); else parts.input.removeAttribute('aria-invalid');
        if (parts.clear) {
            parts.clear.disabled = locked || overriding;
            parts.clear.textContent = entry.clear ? 'Keep the invalid saved value' : 'Remove the invalid saved value';
            parts.clear.setAttribute('aria-pressed', entry.clear ? 'true' : 'false');
        }
    }

    /**
     * Paints the draft, the counts, the buttons and the status line without rebuilding the form.
     * Save and Reset all stay locked while a write is running, its outcome is unknown, or a stale revision
     * is waiting for the user's choice, so the same out-of-date revision is never sent twice.
     */
    function refresh(ed) {
        if (!mounted(ed) || ed.saved === null) return;
        const writeLocked = ed.busy || ed.unknown || ed.conflictKnown;
        specsOf(ed.saved).forEach((spec) => paintField(ed, spec));
        const changed = dirtyFields(ed).length;
        const countText = changed === 0 ? 'No unsaved changes' : plural(changed, 'unsaved change', 'unsaved changes');
        if (ed.ui.count.textContent !== countText) ed.ui.count.textContent = countText;
        ed.ui.form.setAttribute('aria-busy', ed.busy ? 'true' : 'false');
        ed.ui.saveButton.disabled = writeLocked || changed === 0;
        ed.ui.saveButton.textContent = ed.busy ? 'Saving…' : 'Save changes';
        ed.ui.discard.disabled = ed.busy || changed === 0;
        ed.ui.resetAll.hidden = !hasOverrides(ed.saved);
        ed.ui.resetAll.disabled = writeLocked;
        const message = ed.message;
        const statusText = message ? message.text : 'Revision ' + ed.saved.revision
            + (hasOverrides(ed.saved) ? '.' : ': nothing saved, every field uses its default.');
        if (ed.ui.status.textContent !== statusText) ed.ui.status.textContent = statusText;
        ed.ui.status.classList.toggle('is-error', Boolean(message && message.error));
        paintReview(ed);
        paintConfirm(ed);
    }

    /** The panel for a stale revision or an unknown outcome. The draft is never touched until the user chooses. */
    function paintReview(ed) {
        const panel = ed.ui.review;
        if (!ed.unknown && !ed.conflictKnown) { panel.hidden = true; panel.replaceChildren(); return; }
        panel.replaceChildren();
        const actions = make('div', { class: 'ac-meta-buttons' });
        if (ed.conflict) {
            const changed = specsOf(ed.saved).filter((spec) => {
                const before = fieldOf(ed.saved, spec);
                const after = fieldOf(ed.conflict, spec);
                return !before || !after || before.supplied !== after.supplied;
            }).map((spec) => spec.label);
            panel.append(make('p', {}, 'Not saved. This action was changed elsewhere and is now at revision ' + ed.conflict.revision + '. Your changes are kept below.'));
            panel.append(make('p', {}, changed.length ? 'Saved elsewhere: ' + changed.join(', ') + '.' : 'No supported field changed; only the revision moved.'));
            actions.append(
                button('Keep my changes on the new revision', { 'data-ac-review-keep': true }),
                button('Discard my changes and use the saved values', { 'data-ac-review-discard': true }),
            );
        } else {
            panel.append(make('p', {}, ed.unknown
                ? 'The server did not confirm whether this was saved. Your changes are kept. Read the saved values before saving again.'
                : 'Not saved. This action was changed elsewhere. Your changes are kept. Read the saved values to review them.'));
            actions.append(button(ed.busy ? 'Reading…' : 'Read saved values', { 'data-ac-review-read': true, disabled: ed.busy }));
        }
        panel.append(actions);
        panel.hidden = false;
    }

    function paintConfirm(ed) {
        const panel = ed.ui.confirm;
        panel.hidden = !ed.confirmReset;
        if (!ed.confirmReset) return;
        panel.querySelector('#ac-meta-confirm-text').textContent = 'Remove every saved override for this action? Each field goes back to its default.'
            + (isDirty(ed) ? ' Your unsaved changes are discarded too.' : '');
        panel.querySelectorAll('button').forEach((control) => { control.disabled = ed.busy; });
    }

    function onInput(ed, event) {
        const target = event.target;
        if (ed.busy || ed.unknown || ed.saved === null) return;
        if (target.dataset.acMode) {
            const entry = ed.draft[target.dataset.acMode];
            entry.mode = target.value === 'override' ? 'override' : 'default';
            if (entry.mode === 'override') entry.clear = false;
            delete ed.errors[target.dataset.acMode];
        } else if (target.dataset.acValue) {
            const name = target.dataset.acValue;
            const entry = ed.draft[name];
            if (!entry || entry.mode !== 'override') return;
            const spec = specsOf(ed.saved).find((candidate) => candidate.name === name);
            if (!spec) return;
            entry.value = target.type === 'checkbox' ? target.checked : normalized(spec, target.value);
            if (ed.errors[name]) {
                ed.errors[name] = fieldError(spec, fieldOf(ed.saved, spec), entry);
                if (!ed.errors[name]) delete ed.errors[name];
            }
        } else {
            return;
        }
        if (ed.message && !ed.message.keep) ed.message = null;
        refresh(ed);
    }

    /** Closes the Reset all confirmation without sending anything and returns focus to the button that opened it. */
    function cancelResetConfirm(ed) {
        ed.confirmReset = false;
        refresh(ed);
        ed.ui.resetAll.focus();
    }

    /** Handles every button in the editor: field repair, discard, the reset confirmation and the review panel. */
    function onClick(ed, event) {
        const target = event.target.closest('button');
        if (!target || target.disabled) return;
        if (target.dataset.acClear) {
            const entry = ed.draft[target.dataset.acClear];
            entry.clear = !entry.clear;
            refresh(ed);
        } else if (target.hasAttribute('data-ac-meta-discard')) {
            ed.draft = freshDraft(ed.saved);
            ed.errors = {};
            ed.message = { text: 'Changes discarded. Nothing was sent.' };
            refresh(ed);
            ed.ui.status.focus();
        } else if (target.hasAttribute('data-ac-meta-reset')) {
            ed.confirmReset = true;
            refresh(ed);
            ed.ui.confirm.querySelector('[data-ac-meta-cancel-reset]').focus();
        } else if (target.hasAttribute('data-ac-meta-cancel-reset')) {
            cancelResetConfirm(ed);
        } else if (target.hasAttribute('data-ac-meta-do-reset')) {
            write(ed, 'POST', actionPath(ed, '/reset'), { expected_revision: ed.saved.revision }, []);
        } else if (target.hasAttribute('data-ac-review-keep') || target.hasAttribute('data-ac-review-discard')) {
            const keep = target.hasAttribute('data-ac-review-keep');
            adopt(ed, ed.conflict, keep);
            ed.message = { text: keep ? 'Now at revision ' + ed.saved.revision + '. Your changes are kept; review them and save again.' : 'Showing the saved values. Your changes were discarded.' };
            render(ed);
            ed.ui.status.focus();
        } else if (target.hasAttribute('data-ac-review-read')) {
            reread(ed);
        }
    }

    /** Reads the saved values after a conflict without a body or an unknown outcome. */
    async function reread(ed) {
        ed.busy = true;
        refresh(ed);
        try {
            const value = await api(actionPath(ed));
            if (!validProjection(value.action) || value.action.owner !== ed.owner || value.action.id !== ed.id) throw new Error('The server sent an answer this page cannot read.');
            if (ed.unknown) {
                // Fields the lost write did save now match the draft, so they are no longer marked unsaved.
                adopt(ed, value.action, true);
                ed.message = { text: 'Read revision ' + ed.saved.revision + '. Changes still marked Unsaved were not stored.' };
            } else {
                ed.conflict = value.action;
            }
        } catch (error) {
            ed.message = { text: 'The saved values could not be read: ' + describe(error) + ' Your changes are kept.', error: true, keep: true };
        } finally {
            ed.busy = false;
        }
        if (!mounted(ed)) return;
        render(ed);
        (ed.conflictKnown ? ed.ui.review : ed.ui.status).focus();
    }

    /** Checks the draft and sends it; nothing is sent while a write is running, unknown or stale. */
    function save(ed) {
        // The lock is checked here as well as on the Save button, so no submit path can resend a stale revision.
        if (ed.busy || ed.unknown || ed.conflictKnown || ed.saved === null) return;
        ed.confirmReset = false;
        const errors = {};
        const set = {};
        const reset = [];
        dirtyFields(ed).forEach((spec) => {
            const field = fieldOf(ed.saved, spec);
            const entry = ed.draft[spec.name];
            if (entry.mode === 'default') { reset.push(spec.name); return; }
            const problem = fieldError(spec, field, entry);
            if (problem) { errors[spec.name] = problem; return; }
            set[spec.name] = spec.type === 'integer' ? Number(entry.value.trim()) : normalized(spec, entry.value);
        });
        ed.errors = errors;
        const invalid = specsOf(ed.saved).find((spec) => errors[spec.name]);
        if (invalid) {
            ed.message = { text: 'Nothing was saved. Fix the marked ' + (Object.keys(errors).length === 1 ? 'field' : 'fields') + ' first.', error: true, keep: true };
            refresh(ed);
            ed.ui.fields[invalid.name].input.focus();
            return;
        }
        if (Object.keys(set).length === 0 && reset.length === 0) return;
        write(ed, 'PUT', actionPath(ed), { expected_revision: ed.saved.revision, set, reset }, Object.keys(set));
    }

    /** Sends one revision-checked write; the editor shows only what the server answers. */
    async function write(ed, method, url, body, sentSet) {
        ed.busy = true;
        ed.message = { text: method === 'PUT' ? 'Saving…' : 'Resetting…', keep: true };
        refresh(ed);
        let focus = 'status';
        try {
            const value = await api(url, method, body);
            if (!validProjection(value.action) || value.action.owner !== ed.owner || value.action.id !== ed.id) {
                throw Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
            }
            adopt(ed, value.action, false);
            ed.confirmReset = false;
            const folded = sentSet.filter((name) => ed.saved.fields[name]?.supplied === null);
            ed.message = {
                text: (method === 'PUT' ? (value.changed === false ? 'Nothing changed; the saved values already matched.' : 'Saved.') : 'Every field is back to its default.')
                    + ' Revision ' + ed.saved.revision + '.'
                    + (folded.length ? ' A value equal to the default is kept as Default, not as an override.' : ''),
            };
        } catch (error) {
            ed.confirmReset = false;
            if (error.status === 409 && error.code === 'stale_revision') {
                ed.conflictKnown = true;
                ed.conflict = error.body && validProjection(error.body.action) && error.body.action.owner === ed.owner && error.body.action.id === ed.id ? error.body.action : null;
                ed.message = { text: 'Not saved: this action changed elsewhere.', error: true, keep: true };
                focus = 'review';
            } else if (error.unknown) {
                ed.unknown = true;
                ed.message = { text: 'Outcome unknown: ' + describe(error), error: true, keep: true };
                focus = 'review';
            } else {
                const name = specsOf(ed.saved).find((spec) => error.status === 400 && error.code.startsWith(spec.name + ' '))?.name;
                if (name) ed.errors[name] = error.code;
                ed.message = { text: 'Not saved: ' + describe(error) + ' Your changes are kept.', error: true, keep: true };
                focus = name || 'status';
            }
        } finally {
            ed.busy = false;
        }
        if (!mounted(ed)) return;
        render(ed);
        if (focus === 'review') ed.ui.review.focus();
        else if (ed.ui.fields[focus]) ed.ui.fields[focus].input.focus();
        else ed.ui.status.focus();
    }

    /** Builds the editor for the action whose Details just opened, keeping its draft from any earlier opening. */
    function mountEditor(key) {
        current = null;
        const section = dialogBody.querySelector('[data-ac-meta]');
        if (section) { attachEditor(editorFor(key, section), section.querySelector('[data-ac-meta-host]')); return; }
        const remote = dialogBody.querySelector('[data-ac-meta-remote]');
        if (!remote) return;
        // An editor read earlier on this page keeps its saved state and draft; the list is not read again.
        if (editors.has(key)) { attachEditor(editors.get(key), remote.querySelector('[data-ac-meta-host]')); return; }
        mountRemote(key, remote);
    }

    // ---- Plugin metadata, read on demand -------------------------------------------------------------

    // One list read per page. A failed read is forgotten so Try again reads again.
    let listRead = null;
    function readList() {
        if (!listRead) {
            listRead = api(root.dataset.apiBase).then((value) => {
                if (!Array.isArray(value.actions) || !Array.isArray(value.unowned)) {
                    throw Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
                }
                syncPluginRows(value.actions);
                return value;
            });
            listRead.catch(() => { listRead = null; });
        }
        return listRead;
    }

    /** The plugin declarations on this page, by exact owner and action ID. */
    const remoteKeys = () => Array.from(root.querySelectorAll('template[data-ac-detail]')).map((source) => {
        const section = source.content.querySelector('[data-ac-meta-remote]');
        return section ? { key: source.dataset.acDetail, owner: section.dataset.owner, id: section.dataset.id } : null;
    }).filter(Boolean);

    /** Shows each accepted projection's label and saved state on its row; an editor already open keeps its own. */
    function syncPluginRows(actions) {
        remoteKeys().forEach(({ key, owner, id }) => {
            if (editors.has(key)) return;
            const action = actions.find((candidate) => validProjection(candidate) && candidate.owner === owner && candidate.id === id);
            if (action) syncRow(key, action);
        });
    }

    /** One read-only state in the section: loading, a stored row with no owner, no provider, or a failed read. */
    function remoteNotice(host, kind, lead, text, retry) {
        let box = host.querySelector('[data-ac-meta-state]');
        if (!box) {
            box = make('div', { role: 'status', tabindex: '-1' });
            host.replaceChildren(box);
        }
        box.className = 'ac-notice' + (kind === 'error' || kind === 'unowned' ? ' ac-notice-error' : '');
        box.dataset.acMetaState = kind;
        box.replaceChildren();
        const line = make('p');
        if (lead) line.append(make('strong', {}, lead), ' ');
        line.append(text);
        box.append(line);
        if (retry) {
            const again = button('Try again', { 'data-ac-meta-retry': true });
            again.addEventListener('click', retry);
            const row = make('div', { class: 'ac-meta-buttons' });
            row.append(again);
            box.append(row);
        }
        return box;
    }

    /** Reads the accepted provider's projection for this declaration and shows the editor or a read-only state. */
    function mountRemote(key, section) {
        const host = section.querySelector('[data-ac-meta-host]');
        if (!host) return;
        const owner = section.dataset.owner;
        const id = section.dataset.id;
        if (!pluginKeyOk(owner, id)) {
            remoteNotice(host, 'error', 'Not editable.', 'This declaration\'s owner or action ID cannot hold saved metadata, so it stays read-only.');
            return;
        }
        const hadFocus = host.contains(document.activeElement);
        const loading = remoteNotice(host, 'loading', '', 'Reading saved metadata…');
        section.setAttribute('aria-busy', 'true');
        if (hadFocus) loading.focus();
        readList().then((list) => {
            // Closed, or reopened since: that opening shows its own result.
            if (!host.isConnected || openKey !== key) return;
            section.removeAttribute('aria-busy');
            const focusHere = host.contains(document.activeElement);
            const action = list.actions.find((candidate) => validProjection(candidate) && candidate.owner === owner && candidate.id === id);
            if (action) {
                const ed = editors.get(key) || newEditor(key, action);
                syncRow(key, ed.saved);
                attachEditor(ed, host);
                if (focusHere) ed.ui.status.focus();
                return;
            }
            const stored = list.unowned.find((row) => isObject(row) && row.owner === owner && row.id === id);
            let box;
            if (stored) {
                const revision = isInt(stored.revision) ? ' (revision ' + stored.revision + ')' : '';
                box = remoteNotice(host, 'unowned', 'Saved metadata not applied.',
                    'Saved metadata exists for this action ID' + revision + ', but no accepted provider owns it in this server process. '
                    + 'It is not applied, and it cannot be edited or reset here. Enable the plugin or fix its registration, then reload this page.');
            } else {
                box = remoteNotice(host, 'absent', 'No editable metadata.',
                    'The installed manifest declares this ID, but no accepted provider published editable metadata for it. '
                    + 'Its provider may not opt in, or the plugin may be disabled, refused because the ID is shared, or failed to register.');
            }
            if (focusHere) box.focus();
        }, (error) => {
            if (!host.isConnected || openKey !== key) return;
            section.removeAttribute('aria-busy');
            const focusHere = host.contains(document.activeElement);
            const text = error.code === 'forbidden'
                ? 'This server shows and edits action metadata only for a browser on its own machine.'
                : describe(error);
            const box = remoteNotice(host, 'error', 'Saved metadata could not be read.', text + ' This section stays read-only.', () => mountRemote(key, section));
            if (focusHere) box.focus();
        });
    }

    /** Shows one editor in its section, keeping its draft from any earlier opening. */
    function attachEditor(ed, host) {
        ed.ui = { host };
        current = ed;
        // A Reset all confirmation left open when the dialog closed has lost its context, so it starts closed.
        if (!ed.busy) ed.confirmReset = false;
        if (isDirty(ed) && !ed.busy) ed.message = { text: 'Your unsaved changes from earlier are still here.', keep: true };
        render(ed);
    }

    // ---- Offer policy: who is offered a built-in, and its cooldown -------------------------------------------

    const POLICY_MARKER = 'action-policy';
    const POLICY_LISTS = [
        { name: 'allow_npcs', label: 'Only these NPCs', note: 'One NPC name per line. When any name is listed, every other NPC loses this action.' },
        { name: 'deny_npcs', label: 'Never these NPCs', note: 'One NPC name per line. A name here always wins.' },
        { name: 'allow_factions', label: 'Only NPCs with these faction tags', note: 'One tag per line, matched against the NPC\'s Oghma knowledge tags on its NPC page.' },
        { name: 'deny_factions', label: 'Never NPCs with these faction tags', note: 'One tag per line. A matching tag always wins.' },
    ];
    const POLICY_NAME_MAX = 64;
    const POLICY_NAMES_MAX = 32;
    // Saved projections and drafts by action ID, kept while the page is open so closing Details never loses a draft.
    const policies = new Map();

    const policyLines = (text) => text.split(/\r\n?|\n/).map((line) => line.trim()).filter((line) => line !== '');
    const sameList = (left, right) => left.length === right.length && left.every((value, index) => value === right[index]);

    /** The policy a draft asks for, in the server's stored form, or an error naming the first bad field. */
    function policyFromDraft(entry) {
        const out = {};
        for (const spec of POLICY_LISTS) {
            if (!entry.saved.fields.includes(spec.name)) continue;
            const names = policyLines(entry.draft[spec.name]);
            if (names.length > POLICY_NAMES_MAX || names.some((name) => name.length > POLICY_NAME_MAX || CONTROL.test(name))) {
                return { error: spec.label + ': up to ' + POLICY_NAMES_MAX + ' names of at most ' + POLICY_NAME_MAX + ' characters.' };
            }
            if (names.length) out[spec.name] = names;
        }
        if (entry.saved.fields.includes('role_check') && entry.draft.role_check) out.role_check = true;
        if (entry.saved.fields.includes('role_names')) {
            const names = policyLines(entry.draft.role_names);
            if (names.length > POLICY_NAMES_MAX || names.some((name) => name.length > POLICY_NAME_MAX || CONTROL.test(name))) {
                return { error: 'Extra role names: up to ' + POLICY_NAMES_MAX + ' names of at most ' + POLICY_NAME_MAX + ' characters.' };
            }
            if (names.length) out.role_names = names;
        }
        if (entry.saved.fields.includes('available_to')) {
            const who = ['npc', 'follower'].filter((name) => entry.draft['who_' + name]);
            if (who.length === 0) return { error: 'Who: choose NPCs, followers or both.' };
            if (who.length === 1) out.available_to = who;
            const required = Object.keys(RULE_STATES).filter((name) => entry.draft['state_' + name] === 'require');
            const forbidden = Object.keys(RULE_STATES).filter((name) => entry.draft['state_' + name] === 'forbid');
            if (required.length) out.require_state = required;
            if (forbidden.length) out.forbid_state = forbidden;
            if (entry.draft.location_type !== 'any') out.location_type = entry.draft.location_type;
            for (const spec of RULE_LOCATIONS) {
                const names = policyLines(entry.draft[spec.name]);
                if (names.length > POLICY_NAMES_MAX || names.some((name) => name.length > POLICY_NAME_MAX || CONTROL.test(name))) {
                    return { error: spec.label + ': up to ' + POLICY_NAMES_MAX + ' names of at most ' + POLICY_NAME_MAX + ' characters.' };
                }
                if (names.length) out[spec.name] = names;
            }
            const from = entry.draft.hours_from.trim();
            const to = entry.draft.hours_to.trim();
            if ((from === '') !== (to === '')) return { error: 'Game hours: give both the first and the last hour, or neither.' };
            if (from !== '') {
                if (!/^([0-9]|1[0-9]|2[0-3])$/.test(from) || !/^([0-9]|1[0-9]|2[0-3])$/.test(to)) return { error: 'Game hours: whole hours from 0 to 23.' };
                out.hours_from = Number(from);
                out.hours_to = Number(to);
            }
            if (entry.draft.rechat !== 'allow') out.rechat = entry.draft.rechat;
        }
        if (entry.saved.cooldown && entry.saved.fields.includes('cooldown_seconds')) {
            const text = entry.draft.cooldown_seconds.trim();
            if (text !== '') {
                if (!/^(0|[1-9][0-9]{0,5})$/.test(text) || Number(text) > entry.saved.cooldown.maximum) {
                    return { error: 'Cooldown: a whole number of ' + (entry.saved.cooldown.unit === 'real' ? 'real' : 'in-game') + ' seconds from 0 to ' + entry.saved.cooldown.maximum + ', or empty for the default.' };
                }
                if (Number(text) !== entry.saved.cooldown.default) out.cooldown_seconds = Number(text);
            }
        }
        return { policy: out };
    }

    function policyDraftOf(saved) {
        const stored = isObject(saved.policy) ? saved.policy : {};
        const draft = { role_check: stored.role_check === true, cooldown_seconds: Number.isInteger(stored.cooldown_seconds) ? String(stored.cooldown_seconds) : '' };
        [...POLICY_LISTS.map((spec) => spec.name), 'role_names', ...RULE_LOCATIONS.map((spec) => spec.name)].forEach((name) => {
            draft[name] = Array.isArray(stored[name]) ? stored[name].join('\n') : '';
        });
        const who = Array.isArray(stored.available_to) ? stored.available_to : ['npc', 'follower'];
        draft.who_npc = who.includes('npc');
        draft.who_follower = who.includes('follower');
        Object.keys(RULE_STATES).forEach((name) => {
            draft['state_' + name] = (stored.require_state || []).includes(name) ? 'require' : (stored.forbid_state || []).includes(name) ? 'forbid' : 'any';
        });
        draft.location_type = stored.location_type === 'interior' || stored.location_type === 'exterior' ? stored.location_type : 'any';
        draft.hours_from = Number.isInteger(stored.hours_from) ? String(stored.hours_from) : '';
        draft.hours_to = Number.isInteger(stored.hours_to) ? String(stored.hours_to) : '';
        draft.rechat = stored.rechat === 'hide' || stored.rechat === 'only' ? stored.rechat : 'allow';
        return draft;
    }

    function policyDirty(entry) {
        const wanted = policyFromDraft(entry);
        if (wanted.error) return true;
        const stored = isObject(entry.saved.policy) ? entry.saved.policy : {};
        const keys = new Set([...Object.keys(stored), ...Object.keys(wanted.policy)]);
        for (const key of keys) {
            const a = stored[key];
            const b = wanted.policy[key];
            if (Array.isArray(a) || Array.isArray(b)) {
                if (!Array.isArray(a) || !Array.isArray(b) || !sameList(a, b)) return true;
            } else if (a !== b) return true;
        }
        return false;
    }

    const validPolicy = (value) => isObject(value) && (value.owner === CORE || IMPORT_OWNER_PATTERN.test(value.owner) || PLUGIN_OWNER_PATTERN.test(value.owner))
        && typeof value.id === 'string' && ID_PATTERN.test(value.id)
        && isInt(value.revision) && Array.isArray(value.fields) && Array.isArray(value.problems);
    // The NPC states a context rule may require or forbid (ActionEligibility::STATES), with their words.
    const RULE_STATES = { in_combat: 'In combat', weapon_drawn: 'Weapon drawn', sitting: 'Sitting', sleeping: 'Sleeping', sneaking: 'Sneaking' };
    const RULE_LOCATIONS = [{ name: 'allow_locations', label: 'Only in places named' }, { name: 'deny_locations', label: 'Never in places named' }];

    /** Shows the policy editor for the built-in whose Details just opened. */
    function mountPolicy(key) {
        const section = dialogBody.querySelector('[data-ac-policy]');
        if (!section) return;
        const host = section.querySelector('[data-ac-policy-host]');
        let saved = null;
        try { saved = JSON.parse(section.dataset.acPolicy); } catch { saved = null; }
        if (!validPolicy(saved)) {
            host.replaceChildren(make('p', { class: 'ac-section-text' }, 'The saved restrictions could not be read, so this section stays read-only.'));
            return;
        }
        if (section.hasAttribute('data-ac-policy-unreadable')) {
            host.replaceChildren(make('div', { class: 'ac-notice ac-notice-error' }, 'Saved restrictions could not be read from the database. Reload the page to edit them.'));
            return;
        }
        let entry = policies.get(saved.id);
        if (!entry) {
            entry = { key, saved, draft: policyDraftOf(saved), busy: false, message: null };
            policies.set(saved.id, entry);
        } else if (!policyDirty(entry) && saved.revision > entry.saved.revision) {
            entry.saved = saved;
            entry.draft = policyDraftOf(saved);
        }
        renderPolicy(entry, host);
    }

    function renderPolicy(entry, host) {
        const saved = entry.saved;
        const form = make('form', { class: 'ac-meta-form', novalidate: true });
        const status = make('p', { class: 'ac-meta-status', role: 'status', tabindex: '-1' });
        const field = (legendText, body, note) => {
            const box = make('fieldset', { class: 'ac-meta-field' });
            box.append(make('legend', {}, legendText), ...body);
            if (note) box.append(make('p', { class: 'ac-meta-note helper-text' }, note));
            return box;
        };
        const inputs = {};
        if (saved.cooldown && saved.fields.includes('cooldown_seconds')) {
            const id = 'ac-policy-cooldown';
            const wrap = make('div', { class: 'ac-meta-value' });
            const input = make('input', { type: 'number', id, min: 0, max: saved.cooldown.maximum, step: 1, inputmode: 'numeric', placeholder: String(saved.cooldown.default) });
            input.value = entry.draft.cooldown_seconds;
            input.addEventListener('input', () => { entry.draft.cooldown_seconds = input.value; refresh(); });
            const unit = saved.cooldown.unit === 'real' ? 'real' : 'in-game';
            wrap.append(make('label', { for: id }, unit === 'real' ? 'Real seconds' : 'In-game seconds'), input);
            inputs.cooldown_seconds = input;
            form.append(field('Cooldown', [wrap], 'How long this NPC waits, in ' + unit + ' seconds, before it can be offered this action again after it '
                + (unit === 'real' ? 'last happened' : 'was used') + '. Default ' + saved.cooldown.default + ' s. 0 removes the hold. Leave empty for the default.'));
        }
        if (saved.cooldown && typeof saved.cooldown.shared_with === 'string' && !saved.fields.includes('cooldown_seconds')) {
            form.append(field('Cooldown', [make('p', { class: 'ac-section-text' },
                'Shares the hold of ' + saved.cooldown.shared_with + ': ' + saved.cooldown.effective + ' in-game seconds now. Edit it in the Details of ' + saved.cooldown.shared_with + '.')]));
        }
        if (saved.fields.includes('available_to')) {
            // When offered: rules that only remove the action from a dialogue or Rechat line.
            const rules = make('div', { class: 'ac-rule-grid' });
            const check = (name, text) => {
                const box = make('input', { type: 'checkbox', id: 'ac-rule-' + name });
                box.checked = entry.draft[name];
                box.addEventListener('change', () => { entry.draft[name] = box.checked; refresh(); });
                inputs[name] = box;
                const label = make('label', { class: 'ac-meta-check', for: 'ac-rule-' + name });
                label.append(box, ' ' + text);
                return label;
            };
            const choose = (name, text, options) => {
                const wrap = make('div', { class: 'ac-meta-value' });
                const select = make('select', { id: 'ac-rule-' + name });
                Object.entries(options).forEach(([value, words]) => select.append(make('option', { value }, words)));
                select.value = entry.draft[name];
                select.addEventListener('change', () => { entry.draft[name] = select.value; refresh(); });
                inputs[name] = select;
                wrap.append(make('label', { for: 'ac-rule-' + name }, text), select);
                return wrap;
            };
            const whoBox = make('div', { class: 'ac-meta-value' });
            whoBox.append(make('span', { class: 'ac-rule-label' }, 'Offered to'), check('who_npc', 'NPCs outside the party'), check('who_follower', 'Followers'));
            rules.append(whoBox);
            Object.entries(RULE_STATES).forEach(([name, words]) => rules.append(choose('state_' + name, words,
                { any: 'Any', require: 'Only when ' + words.toLowerCase(), forbid: 'Hide when ' + words.toLowerCase() })));
            rules.append(choose('location_type', 'Indoors or outdoors', { any: 'Anywhere', interior: 'Only indoors', exterior: 'Only outdoors' }));
            // Imported actions are never offered on Rechat turns, so they have no Rechat rule.
            if (saved.fields.includes('rechat')) rules.append(choose('rechat', 'Rechat turns', { allow: 'Normal and Rechat', hide: 'Hide in Rechat', only: 'Only in Rechat' }));
            const hours = make('div', { class: 'ac-meta-value' });
            const hour = (name, text) => {
                const input = make('input', { type: 'number', id: 'ac-rule-' + name, min: 0, max: 23, step: 1, inputmode: 'numeric', class: 'ac-rule-hour' });
                input.value = entry.draft[name];
                input.addEventListener('input', () => { entry.draft[name] = input.value; refresh(); });
                inputs[name] = input;
                return [make('label', { for: 'ac-rule-' + name }, text), input];
            };
            hours.append(make('span', { class: 'ac-rule-label' }, 'Game hours'), ...hour('hours_from', 'From'), ...hour('hours_to', 'to'));
            rules.append(hours);
            form.append(field('When offered', [rules], 'Rules only remove the action from a dialogue or Rechat line. An NPC state the game did not report counts as not met for "Only when" and is ignored for "Hide when". Game hours may wrap past midnight, such as 20 to 5.'));
            RULE_LOCATIONS.forEach((spec) => {
                const id = 'ac-policy-' + spec.name;
                const wrap = make('div', { class: 'ac-meta-value' });
                const area = make('textarea', { id, rows: 2, spellcheck: 'false' });
                area.value = entry.draft[spec.name];
                area.addEventListener('input', () => { entry.draft[spec.name] = area.value; refresh(); });
                wrap.append(make('label', { for: id }, 'One per line; part of the location name is enough'), area);
                inputs[spec.name] = area;
                form.append(field(spec.label, [wrap]));
            });
        }
        POLICY_LISTS.filter((spec) => saved.fields.includes(spec.name)).forEach((spec) => {
            const id = 'ac-policy-' + spec.name;
            const wrap = make('div', { class: 'ac-meta-value' });
            const area = make('textarea', { id, rows: 3, spellcheck: 'false' });
            area.value = entry.draft[spec.name];
            area.addEventListener('input', () => { entry.draft[spec.name] = area.value; refresh(); });
            wrap.append(make('label', { for: id }, 'One per line'), area);
            inputs[spec.name] = area;
            form.append(field(spec.label, [wrap], spec.note));
        });
        if (saved.role && saved.fields.includes('role_check')) {
            const check = make('input', { type: 'checkbox', id: 'ac-policy-role-check' });
            check.checked = entry.draft.role_check;
            check.addEventListener('change', () => { entry.draft.role_check = check.checked; refresh(); });
            const label = make('label', { class: 'ac-meta-check', for: 'ac-policy-role-check' });
            const roleWords = (/^[aeiou]/.test(saved.role) ? 'an ' : 'a ') + saved.role.replace(/_/g, ' ');
            label.append(check, 'Also require the server to recognise ' + roleWords);
            const names = make('textarea', { id: 'ac-policy-role-names', rows: 2, spellcheck: 'false' });
            names.value = entry.draft.role_names;
            names.addEventListener('input', () => { entry.draft.role_names = names.value; refresh(); });
            const wrap = make('div', { class: 'ac-meta-value' });
            wrap.append(make('label', { for: 'ac-policy-role-names' }, 'Extra names that count as ' + roleWords + ', one per line'), names);
            inputs.role_check = check;
            inputs.role_names = names;
            form.append(field('Role check', [label, wrap], (saved.role_source || '') + ' The game\'s own check still applies first.'));
        } else if (saved.role && saved.role_source) {
            form.append(field('Role check', [make('p', { class: 'ac-section-text' }, saved.role_source)]));
        }
        if (saved.problems.length) {
            const problem = make('div', { class: 'ac-meta-problem' });
            problem.append(make('p', {}, 'Some saved values are not valid and are ignored:'));
            const list = make('ul', { class: 'ac-points' });
            saved.problems.filter((text) => typeof text === 'string').forEach((text) => list.append(make('li', {}, text)));
            problem.append(list);
            form.append(problem);
        }
        const save = make('button', { type: 'submit', class: 'action-button secondary advanced-options-button' }, 'Save');
        const clear = button('Reset to defaults');
        const buttons = make('div', { class: 'ac-meta-buttons' });
        buttons.append(save, clear);
        form.append(status, buttons);
        host.replaceChildren(form);

        function refresh() {
            const dirty = policyDirty(entry);
            const wanted = policyFromDraft(entry);
            const restricted = isObject(saved.policy) && Object.keys(saved.policy).length > 0;
            const what = saved.restricted === true ? 'Saved restrictions apply' : 'The saved cooldown applies';
            save.disabled = entry.busy || !dirty || Boolean(wanted.error);
            clear.disabled = entry.busy || (!restricted && !dirty);
            Object.values(inputs).forEach((input) => { input.disabled = entry.busy; });
            let text;
            let isError = false;
            if (entry.message && (entry.message.keep || !dirty)) { text = entry.message.text; isError = entry.message.error === true; }
            else if (wanted.error) { text = wanted.error; isError = true; }
            else if (dirty) text = 'Unsaved changes.';
            else text = restricted ? what + ' (revision ' + saved.revision + ').' : 'Nothing is saved: every NPC the game offers this action to may get it, with the default cooldown.';
            status.textContent = text;
            status.classList.toggle('is-error', isError);
        }

        async function send(policy) {
            entry.busy = true;
            entry.message = { text: 'Saving…', keep: true };
            refresh();
            try {
                const answer = await api(root.dataset.editBase + '/action-policy/' + encodeURIComponent(saved.owner) + '/' + encodeURIComponent(saved.id), 'PUT',
                    { expected_revision: entry.saved.revision, policy }, POLICY_MARKER);
                if (!validPolicy(answer.action)) throw Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
                entry.saved = answer.action;
                entry.draft = policyDraftOf(answer.action);
                entry.message = { text: answer.changed ? 'Saved (revision ' + answer.action.revision + ').' : 'Nothing changed.', keep: true };
                syncPolicyRow(entry);
            } catch (error) {
                if (error.status === 409 && error.body && validPolicy(error.body.action)) {
                    entry.saved = error.body.action;
                    entry.message = { text: 'Not saved: this action was changed elsewhere (now revision ' + entry.saved.revision + '). Your draft is kept; review it and save again.', error: true, keep: true };
                } else {
                    entry.message = { text: 'Not saved: ' + (error.unknown ? 'the outcome is unknown. ' : '') + describe(error) + ' Your changes are kept.', error: true, keep: true };
                }
            } finally {
                entry.busy = false;
            }
            if (host.isConnected) renderPolicy(entry, host);
            host.querySelector('.ac-meta-status')?.focus();
        }

        form.addEventListener('submit', (event) => {
            event.preventDefault();
            const wanted = policyFromDraft(entry);
            if (wanted.error || entry.busy) { refresh(); return; }
            send(wanted.policy);
        });
        clear.addEventListener('click', () => { if (!entry.busy) send({}); });
        refresh();
    }

    /** Shows or hides the row's Restricted pill after a save. */
    function syncPolicyRow(entry) {
        const row = rows.find((candidate) => candidate.dataset.key === entry.key);
        const pill = row?.querySelector('[data-ac-policy-pill]');
        if (pill) pill.hidden = entry.saved.restricted !== true;
        const cooldownPill = row?.querySelector('[data-ac-cooldown-pill]');
        if (cooldownPill) cooldownPill.hidden = entry.saved.custom_cooldown !== true;
        const source = Array.from(root.querySelectorAll('template[data-ac-detail]')).find((candidate) => candidate.dataset.acDetail === entry.key);
        const section = source?.content.querySelector('[data-ac-policy]');
        if (section) section.dataset.acPolicy = JSON.stringify(entry.saved);
    }

    // ---- Details dialog ---------------------------------------------------------------------------------

    /** Opens one action's details in the native modal; focus starts on its title and returns to the opener. */
    function openDetails(key, opening) {
        const source = Array.from(root.querySelectorAll('template[data-ac-detail]')).find((candidate) => candidate.dataset.acDetail === key);
        if (!source) return;
        opener = opening;
        dialogTitle.textContent = source.dataset.title || 'Action details';
        dialogSubtitle.textContent = source.dataset.subtitle || '';
        dialogBody.replaceChildren(source.content.cloneNode(true));
        dialogBody.scrollTop = 0;
        guard.hidden = true;
        openKey = key;
        mountEditor(key);
        mountPolicy(key);
        dialog.showModal();
        dialogTitle.focus();
    }

    /** Closes the dialog, first asking when the open action has unsaved metadata changes. */
    const guarded = () => current !== null && !current.busy && isDirty(current);
    // Escape first cancels an open Reset all confirmation, as its Cancel button does, before it may close the dialog.
    const resetConfirmOpen = () => current !== null && mounted(current) && current.confirmReset && !current.busy;
    let guardReturn = null;
    function hideGuard() {
        guard.hidden = true;
        const back = guardReturn;
        guardReturn = null;
        (back && back.isConnected && !back.disabled ? back : dialogTitle).focus();
    }
    function requestClose() {
        if (!guarded()) { dialog.close(); return; }
        if (guard.hidden) guardReturn = dialog.contains(document.activeElement) && !guard.contains(document.activeElement) ? document.activeElement : null;
        guard.hidden = false;
        guard.querySelector('[data-ac-guard-stay]').focus();
    }

    // Escape is handled on keydown: a browser may skip the cancel event for a repeated Escape and close at once.
    dialog.addEventListener('keydown', (event) => {
        if (event.key !== 'Escape' || event.defaultPrevented) return;
        if (!guard.hidden) { event.preventDefault(); hideGuard(); } else if (resetConfirmOpen()) { event.preventDefault(); cancelResetConfirm(current); } else if (guarded()) { event.preventDefault(); requestClose(); }
    });
    dialog.addEventListener('cancel', (event) => {
        if (!guard.hidden) { event.preventDefault(); hideGuard(); } else if (resetConfirmOpen()) { event.preventDefault(); cancelResetConfirm(current); } else if (guarded()) { event.preventDefault(); requestClose(); }
    });
    dialog.addEventListener('close', () => {
        // A draft that was not discarded stays in memory for this action, even when the browser closed the dialog itself.
        // An open Reset all confirmation does not: it would reappear without context on the next opening.
        if (current) {
            if (!current.busy) current.confirmReset = false;
            current.ui = null;
        }
        current = null;
        openKey = null;
        guard.hidden = true;
        guardReturn = null;
        dialogBody.replaceChildren();
        const target = opener;
        opener = null;
        // The row may be filtered away while the dialog is open only by script; fall back to search.
        (target && target.isConnected && !target.closest('tr')?.hidden ? target : search).focus();
    });
    // A click on the backdrop lands on the dialog element itself.
    dialog.addEventListener('click', (event) => { if (event.target === dialog) requestClose(); });
    guard.addEventListener('click', (event) => {
        if (event.target.closest('[data-ac-guard-stay]')) {
            hideGuard();
        } else if (event.target.closest('[data-ac-guard-discard]')) {
            if (current && current.saved) { current.draft = freshDraft(current.saved); current.errors = {}; current.message = null; }
            dialog.close();
        }
    });
    window.addEventListener('beforeunload', (event) => {
        if (Array.from(editors.values()).some((ed) => isDirty(ed) || ed.busy)
            || Array.from(policies.values()).some((entry) => entry.busy || policyDirty(entry))) { event.preventDefault(); event.returnValue = ''; }
    });

    root.addEventListener('click', (event) => {
        const open = event.target.closest('[data-ac-open]');
        if (open) { openDetails(open.dataset.acOpen, open); return; }
        if (event.target.closest('[data-ac-close]')) { requestClose(); return; }
        if (event.target.closest('[data-ac-reset]')) resetFilters();
    });

    search.addEventListener('input', () => {
        state.query = search.value;
        applyFilters();
    });
    search.addEventListener('keydown', (event) => {
        // Escape clears a non-empty search instead of leaving it applied out of sight.
        if (event.key === 'Escape' && search.value !== '') {
            event.preventDefault();
            state.query = '';
            search.value = '';
            applyFilters();
        }
    });

    root.querySelectorAll('input[name="ac-source"]').forEach((radio) => {
        radio.addEventListener('change', () => {
            state.source = radio.value;
            applyFilters();
        });
    });

    categorySelect?.addEventListener('change', () => {
        state.category = categorySelect.value;
        applyFilters();
    });

    // ---- Category switch: every shown action of one category on or off, in one batch --------------------

    const bulkStatus = root.querySelector('[data-ac-bulk-status]');
    root.querySelectorAll('[data-ac-bulk]').forEach((control) => control.addEventListener('click', async () => {
        const enabled = control.dataset.acBulk === 'on';
        const targets = visibleRows().filter((row) => row.dataset.owner && row.dataset.id).map((row) => ({ owner: row.dataset.owner, id: row.dataset.id }));
        if (state.category === 'all' || targets.length === 0) return;
        const words = (enabled ? 'Turn on ' : 'Turn off ') + plural(targets.length, 'shown action', 'shown actions')
            + ' in ' + (OPTION_LABELS[state.category] || state.category) + '?';
        if (!window.confirm(words)) return;
        root.querySelectorAll('[data-ac-bulk]').forEach((button) => { button.disabled = true; });
        bulkStatus.textContent = 'Saving…';
        try {
            // Fresh revisions, so the batch never overwrites a newer save; one stale row writes nothing.
            const list = await api(root.dataset.apiBase);
            const byKey = new Map((Array.isArray(list.actions) ? list.actions : []).filter(validProjection).map((action) => [action.owner + '\n' + action.id, action]));
            const changes = targets.map((target) => byKey.get(target.owner + '\n' + target.id)).filter((action) => action && Object.hasOwn(action.fields, 'enabled'))
                .map((action) => ({ owner: action.owner, id: action.id, expected_revision: action.revision, set: { enabled }, reset: [] }));
            if (changes.length === 0) { bulkStatus.textContent = 'Nothing to change: none of the shown actions has an Enabled switch.'; return; }
            await api(root.dataset.apiBase + '/batch', 'POST', { changes });
            bulkStatus.textContent = 'Saved ' + plural(changes.length, 'action', 'actions') + '. Reloading…';
            window.location.reload();
        } catch (error) {
            bulkStatus.textContent = 'Not saved: ' + describe(error) + (error.status === 409 ? ' Another change was saved first. Reload the page and try again.' : '');
        } finally {
            applyFilters();
        }
    }));

    // ---- Imported actions: preview a CSV file, import the reviewed preview, export or delete a source ---------

    (() => {
        const card = root.querySelector('[data-ac-import]');
        if (!card) return;
        const IMPORT_MARKER = 'action-import';
        const base = root.dataset.editBase + '/action-import';
        const sourceInput = card.querySelector('#ac-import-source');
        const fileInput = card.querySelector('#ac-import-file');
        const previewButton = card.querySelector('[data-ac-import-preview]');
        const applyButton = card.querySelector('[data-ac-import-apply]');
        const status = card.querySelector('[data-ac-import-status]');
        const output = card.querySelector('[data-ac-import-output]');
        let reviewed = null;
        const say = (text, isError = false) => { status.textContent = text; status.classList.toggle('is-error', isError); };
        const STATUS_WORDS = { new: 'New', update: 'Updated (higher import_version)', kept: 'Kept (same or lower import_version)' };

        fileInput.addEventListener('change', () => {
            reviewed = null;
            applyButton.disabled = true;
            output.replaceChildren();
            const chosen = fileInput.files?.[0];
            const match = chosen ? /^(.*?)(_actions)?\.csv$/i.exec(chosen.name) : null;
            if (match && sourceInput.value.trim() === '') sourceInput.value = match[1].toLowerCase().slice(0, 24);
        });
        sourceInput.addEventListener('input', () => { reviewed = null; applyButton.disabled = true; });

        previewButton.addEventListener('click', async () => {
            const chosen = fileInput.files?.[0];
            const source = sourceInput.value.trim();
            reviewed = null;
            applyButton.disabled = true;
            output.replaceChildren();
            if (!chosen || !/^[a-z][a-z0-9]{0,23}$/.test(source)) { say('Choose a CSV file and a source name of 1 to 24 lowercase letters or digits, starting with a letter.', true); return; }
            if (chosen.size > 262144) { say('The file is larger than 256 KiB.', true); return; }
            say('Checking…');
            try {
                const csv = await chosen.text();
                const preview = await api(base + '/preview', 'POST', { source, csv }, IMPORT_MARKER);
                const problems = Array.isArray(preview.problems) ? preview.problems.filter((text) => typeof text === 'string') : [];
                const actions = Array.isArray(preview.actions) ? preview.actions.filter(isObject) : [];
                const removed = Array.isArray(preview.removed) ? preview.removed.filter((text) => typeof text === 'string') : [];
                if (problems.length) {
                    const list = make('ul', { class: 'ac-points' });
                    problems.forEach((text) => list.append(make('li', {}, text)));
                    output.append(list);
                    say('Not imported: fix ' + plural(problems.length, 'problem', 'problems') + ' in the file and preview it again.', true);
                    return;
                }
                const table = make('table', { class: 'ac-preview-table' });
                const head = make('tr');
                ['Action', 'Label', 'Script', 'Version', 'What happens'].forEach((text) => head.append(make('th', { scope: 'col' }, text)));
                const thead = make('thead');
                thead.append(head);
                const tbody = make('tbody');
                actions.forEach((action) => {
                    const tr = make('tr');
                    const code = make('td', { 'data-label': 'Action' });
                    code.append(make('code', {}, String(action.id)));
                    tr.append(code, make('td', { 'data-label': 'Label' }, String(action.label ?? '')), make('td', { 'data-label': 'Script' }, String(action.script ?? '')),
                        make('td', { 'data-label': 'Version' }, String(action.import_version ?? '')), make('td', { 'data-label': 'What happens' }, STATUS_WORDS[action.status] || String(action.status)));
                    tbody.append(tr);
                });
                table.append(thead, tbody);
                const wrap = make('div', { class: 'ac-preview-table-wrap' });
                wrap.append(table);
                output.append(wrap);
                if (removed.length) output.append(make('p', { class: 'ac-section-text' }, 'Removed with their edits, because the file no longer lists them: ' + removed.join(', ') + '.'));
                reviewed = { source, csv, digest: preview.digest };
                applyButton.disabled = typeof preview.digest !== 'string';
                say('Review the list, then import it. Your edits to actions already imported are kept.');
            } catch (error) {
                say('Not checked: ' + describe(error), true);
            }
        });

        applyButton.addEventListener('click', async () => {
            if (!reviewed) return;
            applyButton.disabled = true;
            say('Importing…');
            try {
                const result = await api(base, 'POST', reviewed, IMPORT_MARKER);
                const count = (name) => (Array.isArray(result[name]) ? result[name].length : 0);
                say('Imported: ' + count('added') + ' new, ' + count('updated') + ' updated, ' + count('kept') + ' kept, ' + count('removed') + ' removed. Reloading…');
                window.location.reload();
            } catch (error) {
                say('Not imported: ' + describe(error), true);
                applyButton.disabled = false;
            }
        });

        card.addEventListener('click', async (event) => {
            const exporter = event.target.closest('[data-ac-import-export]');
            const remover = event.target.closest('[data-ac-import-delete]');
            if (!exporter && !remover) return;
            const owner = (exporter || remover).dataset.owner;
            if (!IMPORT_OWNER_PATTERN.test(owner)) return;
            try {
                if (exporter) {
                    const answer = await api(base + '/' + encodeURIComponent(owner) + '/export');
                    const blob = new Blob([String(answer.csv ?? '')], { type: 'text/csv' });
                    const link = make('a', { href: URL.createObjectURL(blob), download: String(answer.file_name || owner + '.csv') });
                    document.body.append(link);
                    link.click();
                    link.remove();
                    URL.revokeObjectURL(link.href);
                    say('Exported ' + owner.slice(7) + '.');
                    return;
                }
                if (!window.confirm('Delete every action of ' + owner.slice(7) + ' and your edits to them? The game imports a loose CSV file again on the next load.')) return;
                await api(base + '/' + encodeURIComponent(owner), 'DELETE', {}, IMPORT_MARKER);
                say('Deleted. Reloading…');
                window.location.reload();
            } catch (error) {
                say((exporter ? 'Not exported: ' : 'Not deleted: ') + describe(error), true);
            }
        });

        // Delete one imported action from its Details.
        dialogBody.addEventListener('click', async (event) => {
            const remover = event.target.closest('[data-ac-import-delete-action]');
            if (!remover || !IMPORT_OWNER_PATTERN.test(remover.dataset.owner) || !ID_PATTERN.test(remover.dataset.id)) return;
            if (!window.confirm('Delete ' + remover.dataset.id + ' and your edits to it?')) return;
            const note = remover.parentElement.querySelector('[data-ac-import-delete-status]');
            try {
                await api(base + '/' + encodeURIComponent(remover.dataset.owner) + '/' + encodeURIComponent(remover.dataset.id), 'DELETE', {}, IMPORT_MARKER);
                if (note) note.textContent = 'Deleted. Reloading…';
                window.location.reload();
            } catch (error) {
                if (note) note.textContent = 'Not deleted: ' + describe(error);
            }
        });
    })();

    // Up and Down move between the Details buttons of visible rows.
    root.querySelector('.table-container tbody').addEventListener('keydown', (event) => {
        const control = event.target.closest('[data-ac-open]');
        if (!control || (event.key !== 'ArrowDown' && event.key !== 'ArrowUp')) return;
        const visible = visibleRows();
        const next = visible[visible.indexOf(control.closest('tr')) + (event.key === 'ArrowDown' ? 1 : -1)];
        if (next) {
            event.preventDefault();
            next.querySelector('[data-ac-open]').focus();
        }
    });

    // ---- Offer Preview ----------------------------------------------------------------------------------

    /**
     * One NPC's current metadata gates and, with a request ID, the offer that turn recorded for it, from
     * GET /edit/action-offer-preview/{character_id}[/{request_id}]. NPCs are listed from GET /edit/npc only
     * when Find is pressed and the preview is read only when Show preview is pressed. Any change to the chosen
     * NPC or request ID hides the answer shown and drops any answer still on its way, so a result never
     * describes a selection other than the one in the form.
     */
    (() => {
        const section = root.querySelector('[data-ac-preview]');
        const editBase = root.dataset.editBase;
        if (!section || typeof editBase !== 'string') return;
        const form = section.querySelector('[data-ac-preview-form]');
        const query = section.querySelector('#ac-preview-q');
        const findButton = section.querySelector('[data-ac-preview-find]');
        const results = section.querySelector('[data-ac-preview-results]');
        const list = section.querySelector('#ac-preview-list');
        const range = section.querySelector('#ac-preview-range');
        const previous = section.querySelector('[data-ac-preview-previous]');
        const next = section.querySelector('[data-ac-preview-next]');
        const idInput = section.querySelector('#ac-preview-id');
        const requestInput = section.querySelector('#ac-preview-request');
        const error = section.querySelector('#ac-preview-error');
        const showButton = section.querySelector('[data-ac-preview-show]');
        const result = section.querySelector('[data-ac-preview-result]');
        const resultTitle = section.querySelector('#ac-preview-result-title');
        const status = section.querySelector('[data-ac-preview-status]');
        const body = section.querySelector('[data-ac-preview-body]');

        const CHARACTER_MAX = 2147483647;
        // MessageRequest::REQUEST_ID_PATTERN; the route lower-cases the ID before it checks it.
        const REQUEST_PATTERN = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/;
        const PAGE = 20;
        const GATES = {
            open: { text: 'Allowed', pill: 'custom', note: 'Saved metadata lets this action be offered. Each turn still decides.' },
            closed: { text: 'Stopped', pill: 'disabled', note: 'Saved metadata stops this action for every NPC until it is changed.' },
            none: { text: 'No metadata gate', pill: 'base', note: 'This action declares no metadata, so nothing saved here can stop it.' },
            unknown: { text: 'Unknown', pill: 'scope', note: 'Saved metadata could not be read, so its gate is not known.' },
        };
        const SURFACES = {
            dialogue_single: 'NPC dialogue', dialogue_two_step: 'NPC dialogue, two-step',
            director_single: 'Director, one NPC', director_multi: 'Director scene', rechat: 'Rechat',
        };
        const TURN_STATES = ['captured', 'uncaptured', 'mismatch', 'unknown_request', 'none_captured'];
        // ActionEligibility and ActionOfferPreview reason codes. Each is placed as text.
        const POLICY_GATES = {
            open: { text: 'Allowed', pill: 'custom' },
            closed: { text: 'Restricted', pill: 'disabled' },
            none: { text: 'No restriction', pill: 'base' },
            unknown: { text: 'Unknown', pill: 'scope' },
        };
        const OFFER_REASONS = {
            offered: { text: 'Offered', pill: 'custom', note: 'The game offered it on that line and nothing on the server removed it.' },
            denied_npc: { text: 'Restricted', pill: 'disabled', note: 'Removed by the saved deny list of NPCs.' },
            not_allowed_npc: { text: 'Restricted', pill: 'disabled', note: 'Removed: the NPC is not on the saved allow list.' },
            denied_faction: { text: 'Restricted', pill: 'disabled', note: 'Removed by a saved denied faction tag.' },
            not_allowed_faction: { text: 'Restricted', pill: 'disabled', note: 'Removed: the NPC has none of the saved allowed faction tags.' },
            role_missing: { text: 'Restricted', pill: 'disabled', note: 'Removed: the server role check did not recognise this NPC.' },
            npc_unknown: { text: 'Restricted', pill: 'disabled', note: 'Removed: the NPC was not stored, so saved restrictions could not pass.' },
            metadata_closed: { text: 'Stopped', pill: 'disabled', note: 'Saved metadata stops this action now. It may have been changed since that turn.' },
            cooldown: { text: 'Cooldown', pill: 'scope', note: 'Inside its hold at that line\'s time, with the cooldown saved now.' },
            rule_audience: { text: 'Hidden by a rule', pill: 'disabled', note: 'Removed by the saved "Offered to" rule.' },
            rule_state: { text: 'Hidden by a rule', pill: 'disabled', note: 'Removed by a saved NPC state rule.' },
            rule_location: { text: 'Hidden by a rule', pill: 'disabled', note: 'Removed by a saved place rule.' },
            rule_hours: { text: 'Hidden by a rule', pill: 'disabled', note: 'Removed by the saved game hours.' },
            rule_rechat: { text: 'Hidden by a rule', pill: 'disabled', note: 'Removed by the saved Rechat rule.' },
            not_flagged: { text: 'Not flagged', pill: 'base', note: 'The game did not offer it on that line: its flag, targets or state were absent.' },
        };
        const names = new Map();
        const picker = { offset: 0, total: 0, sequence: 0 };
        // shown: the selection the visible answer (or the one being read) belongs to.
        const preview = { sequence: 0, shown: null };

        const parseCharacter = (text) => {
            const value = text.trim();
            return /^[1-9][0-9]{0,9}$/.test(value) && Number(value) <= CHARACTER_MAX ? Number(value) : null;
        };
        const npcLabel = (id) => (names.get(id) ? names.get(id) + ' (#' + id + ')' : 'Character #' + id);
        const isText = (value) => typeof value === 'string' && value !== '';

        // ---- NPC list -------------------------------------------------------------------------------

        async function loadNpcs() {
            const sequence = ++picker.sequence;
            const params = new URLSearchParams({ limit: String(PAGE), offset: String(picker.offset) });
            const text = query.value.trim();
            if (text) params.set('q', text);
            results.hidden = false;
            list.setAttribute('aria-busy', 'true');
            range.textContent = 'Loading NPCs…';
            previous.disabled = true;
            next.disabled = true;
            try {
                const answer = await api(editBase + '/npc?' + params);
                if (sequence !== picker.sequence) return;
                const npcs = (Array.isArray(answer.items) ? answer.items : [])
                    .filter((npc) => isObject(npc) && Number.isSafeInteger(npc.character_id) && npc.character_id > 0 && npc.character_id <= CHARACTER_MAX);
                const chosen = parseCharacter(idInput.value);
                list.replaceChildren(...npcs.map((npc) => {
                    const name = typeof npc.canonical_name === 'string' ? npc.canonical_name : '';
                    if (name) names.set(npc.character_id, name);
                    const option = make('option', { value: npc.character_id },
                        (name || 'Unnamed') + ' (#' + npc.character_id + ')' + (isObject(npc.metadata) && npc.metadata.active === false ? ' – not active' : ''));
                    option.selected = npc.character_id === chosen;
                    return option;
                }));
                picker.total = Number.isSafeInteger(answer.total) ? answer.total : npcs.length;
                range.textContent = npcs.length
                    ? (picker.offset + 1) + '–' + (picker.offset + npcs.length) + ' of ' + picker.total
                    : (text ? 'No NPCs match "' + text + '".' : 'No NPCs are stored.');
                previous.disabled = picker.offset === 0;
                next.disabled = picker.offset + npcs.length >= picker.total;
            } catch (failure) {
                if (sequence !== picker.sequence) return;
                list.replaceChildren();
                range.textContent = failure.code === 'forbidden'
                    ? 'NPCs are listed only for a browser on this server\'s machine. Type a character ID instead.'
                    : 'NPCs could not be listed (' + failure.message + '). Press Find to try again, or type a character ID.';
                previous.disabled = picker.offset === 0;
            } finally {
                if (sequence === picker.sequence) list.removeAttribute('aria-busy');
            }
        }

        const find = () => { picker.offset = 0; loadNpcs(); };
        findButton.addEventListener('click', find);
        query.addEventListener('keydown', (event) => {
            if (event.key === 'Enter') { event.preventDefault(); find(); }
        });
        previous.addEventListener('click', () => { picker.offset = Math.max(0, picker.offset - PAGE); loadNpcs(); });
        next.addEventListener('click', () => { picker.offset += PAGE; loadNpcs(); });
        list.addEventListener('change', () => {
            idInput.value = list.value;
            selectionChanged();
        });
        // Enter on a listed NPC shows its preview, as the list is the usual way to choose one.
        list.addEventListener('keydown', (event) => {
            if (event.key === 'Enter' && list.value) { event.preventDefault(); form.requestSubmit(showButton); }
        });

        // ---- Selection and staleness ------------------------------------------------------------------

        const currentSelection = () => ({
            characterText: idInput.value.trim(),
            requestText: requestInput.value.trim().toLowerCase(),
        });

        /** Hides an answer, or drops a read in flight, that no longer belongs to the NPC and request ID in the form. */
        function selectionChanged() {
            showError('');
            [idInput, requestInput].forEach((input) => invalid(input, false));
            if (preview.shown === null) return;
            const now = currentSelection();
            if (now.characterText === String(preview.shown.characterId) && now.requestText === (preview.shown.requestId ?? '')) return;
            preview.sequence += 1;
            preview.shown = null;
            result.hidden = true;
            result.removeAttribute('aria-busy');
            body.replaceChildren();
        }
        idInput.addEventListener('input', selectionChanged);
        requestInput.addEventListener('input', selectionChanged);

        const invalid = (input, bad) => (bad ? input.setAttribute('aria-invalid', 'true') : input.removeAttribute('aria-invalid'));

        function showError(text) {
            error.textContent = text;
            error.hidden = text === '';
        }

        section.querySelector('[data-ac-preview-clear]').addEventListener('click', () => {
            picker.sequence += 1;
            preview.sequence += 1;
            preview.shown = null;
            query.value = '';
            idInput.value = '';
            requestInput.value = '';
            list.replaceChildren();
            range.textContent = '';
            results.hidden = true;
            result.hidden = true;
            result.removeAttribute('aria-busy');
            body.replaceChildren();
            [idInput, requestInput].forEach((input) => invalid(input, false));
            showError('');
            query.focus();
        });

        // ---- Reading the preview ----------------------------------------------------------------------

        form.addEventListener('submit', (event) => {
            event.preventDefault();
            const { characterText, requestText } = currentSelection();
            const characterId = parseCharacter(characterText);
            const requestOk = requestText === '' || REQUEST_PATTERN.test(requestText);
            invalid(idInput, characterId === null);
            invalid(requestInput, characterId !== null && !requestOk);
            if (characterId === null) {
                showError(characterText === ''
                    ? 'Choose an NPC in the list or type its character ID.'
                    : 'A character ID is a whole number from 1 to ' + CHARACTER_MAX + ', without a sign or leading zero.');
                error.focus();
                return;
            }
            if (!requestOk) {
                showError('A request ID looks like 0f8e5c2a-1b3d-4e6f-9a7b-2c4d6e8f0a1b. Leave it empty to use the NPC\'s latest recorded turn.');
                error.focus();
                return;
            }
            showError('');
            readPreview(characterId, requestText === '' ? null : requestText);
        });

        async function readPreview(characterId, requestId) {
            const sequence = ++preview.sequence;
            preview.shown = { characterId, requestId };
            const focusResult = section.contains(document.activeElement) || document.activeElement === document.body;
            resultTitle.textContent = npcLabel(characterId);
            setStatus(requestId ? 'Reading recorded turn ' + requestId + '…' : 'Reading the latest recorded turn…', false);
            body.replaceChildren();
            result.hidden = false;
            result.setAttribute('aria-busy', 'true');
            const url = editBase + '/action-offer-preview/' + encodeURIComponent(String(characterId))
                + (requestId ? '/' + encodeURIComponent(requestId) : '');
            let answer = null;
            let failure = null;
            try {
                answer = readable(await api(url), characterId, requestId);
                if (answer === null) failure = Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
            } catch (caught) {
                failure = caught;
            }
            if (sequence !== preview.sequence) return;
            result.removeAttribute('aria-busy');
            if (failure) renderFailure(failure, characterId, requestId); else renderAnswer(answer, requestId);
            if (focusResult) resultTitle.focus();
        }

        function setStatus(text, isError) {
            status.textContent = text;
            status.classList.toggle('is-error', isError);
        }

        /** The answer as this page shows it, or null when it is not the one asked for or is not in the documented shape. */
        function readable(value, characterId, requestId) {
            if (value.character_id !== characterId || !Array.isArray(value.actions)) return null;
            const actions = value.actions.filter((action) => isObject(action) && isText(action.id) && isText(action.owner)).map((action) => ({
                id: action.id, owner: action.owner,
                gate: Object.hasOwn(GATES, action.metadata_gate) ? action.metadata_gate : 'unknown',
                turn: typeof action.turn_conditions === 'string' ? action.turn_conditions : 'unknown',
                policy: Object.hasOwn(POLICY_GATES, action.policy_gate) ? action.policy_gate : 'unknown',
                policyDetail: isText(action.policy_detail) ? action.policy_detail : '',
                cooldown: isObject(action.cooldown) && Number.isInteger(action.cooldown.effective) && Number.isInteger(action.cooldown.default)
                    ? { effective: action.cooldown.effective, default: action.cooldown.default, holding: action.cooldown.holding === true,
                        shared: isText(action.cooldown.shared_with) ? action.cooldown.shared_with : null } : null,
                offer: Object.hasOwn(OFFER_REASONS, action.offer) ? action.offer : null,
                offerDetail: isText(action.offer_detail) ? action.offer_detail : '',
            }));
            const turn = value.turn;
            if (requestId === null && (turn === null || turn === undefined)) return { actions, turn: null };
            if (!isObject(turn) || !TURN_STATES.includes(turn.status)) return null;
            if (turn.status !== 'captured') return { actions, turn: { status: turn.status } };
            const latest = requestId === null;
            if ((latest ? (turn.latest !== true || !isText(turn.request_id)) : turn.request_id !== requestId) || turn.character_id !== characterId
                || !Array.isArray(turn.actions) || !Array.isArray(turn.modes)) return null;
            return {
                actions,
                turn: {
                    status: 'captured', requestId: latest ? turn.request_id : requestId, latest,
                    playthrough: isText(turn.playthrough_id) ? turn.playthrough_id : null,
                    session: isText(turn.session_id) ? turn.session_id : null,
                    rid: isText(turn.owner_rid) ? turn.owner_rid : null,
                    surface: isText(turn.surface) ? turn.surface : null,
                    actions: turn.actions.filter((action) => isObject(action) && isText(action.id)).map((action) => ({ id: action.id, owner: isText(action.owner) ? action.owner : '' })),
                    modes: turn.modes.filter((mode) => isObject(mode) && isText(mode.code) && isText(mode.selector) && isText(mode.mode)),
                },
            };
        }

        function renderFailure(failure, characterId, requestId) {
            let text;
            let retry = true;
            if (failure.status === 404 && failure.code === 'Unknown NPC.') {
                text = 'No NPC is stored with character ID ' + characterId + '. Choose another NPC.';
                retry = false;
            } else if (failure.status === 404) {
                text = 'This server has no offer preview for that character ID' + (requestId ? ' and request ID' : '') + '. It may be older than this page; reload it.';
                retry = false;
            } else if (failure.code === 'forbidden') {
                text = 'This server shows the offer preview only to a browser on its own machine.';
                retry = false;
            } else if (failure.status === 400) {
                text = 'The server refused the preview request: ' + failure.message;
                retry = false;
            } else {
                text = 'The offer preview could not be read. ' + failure.message + ' Nothing is shown in its place.';
            }
            setStatus(text, true);
            body.replaceChildren();
            if (retry) {
                const again = button('Try again', { 'data-ac-preview-retry': true });
                again.addEventListener('click', () => { if (preview.shown) readPreview(preview.shown.characterId, preview.shown.requestId); });
                const row = make('div', { class: 'ac-meta-buttons' });
                row.append(again);
                body.append(row);
            }
        }

        /**
         * The catalog row of an action, for its label and its Details. A built-in is keyed by its ID. A captured
         * plugin offer names its provider, not always its manifest, so it is matched by its exact manifest key or
         * else only when exactly one plugin declaration has that ID.
         */
        function catalogEntry(id, owner, builtin) {
            let row;
            if (builtin) {
                row = rows.find((candidate) => candidate.dataset.key === 'b-' + id);
            } else {
                row = rows.find((candidate) => candidate.dataset.key === 'e-' + owner + '--' + id);
                if (!row) {
                    const same = rows.filter((candidate) => candidate.dataset.source === 'plugin' && candidate.dataset.key.endsWith('--' + id));
                    row = same.length === 1 ? same[0] : null;
                }
            }
            if (!row) return null;
            return { key: row.dataset.key, label: row.querySelector('.action-name-text')?.textContent || id };
        }

        function actionCell(id, owner, builtin) {
            const cell = make('div', { class: 'ac-preview-action' });
            const entry = catalogEntry(id, owner, builtin);
            cell.append(make('span', { class: 'action-name-text' }, entry ? entry.label : id), make('code', { class: 'action-code-hint' }, id));
            if (owner) cell.append(make('code', { class: 'action-owner-hint' }, owner));
            return { cell, entry };
        }

        const offerKey = (action) => JSON.stringify([action.owner, action.id]);

        function renderAnswer(answer, requestId) {
            const { actions, turn } = answer;
            const captured = turn !== null && turn.status === 'captured';
            const offered = new Set(captured ? turn.actions.map(offerKey) : []);
            const counts = { open: 0, closed: 0, none: 0, unknown: 0 };
            actions.forEach((action) => { counts[action.gate] += 1; });
            const parts = [counts.open + ' allowed', counts.closed + ' stopped', counts.none + ' with no metadata gate'];
            if (counts.unknown) parts.push(counts.unknown + ' unknown');
            const turnWords = turn === null ? 'No recorded turn asked for.'
                : captured ? (turn.latest ? 'Its latest recorded turn offered ' : 'The recorded turn offered ') + plural(turn.actions.length, 'action', 'actions') + '.'
                    : turn.status === 'none_captured' ? 'No recorded turn has an offer captured for this NPC yet.'
                        : turn.status === 'uncaptured' ? 'The recorded turn has no captured offer for this NPC.'
                            : turn.status === 'mismatch' ? 'The recorded turn does not match this NPC.'
                                : 'No recorded turn has that request ID.';
            const restricted = actions.filter((action) => action.policy === 'closed').length;
            setStatus(turnWords + ' Metadata gates: ' + parts.join(', ') + '. ' + plural(restricted, 'action is', 'actions are') + ' restricted for this NPC now.', false);

            const nodes = [renderTurn(turn, requestId)];
            if (captured) {
                const known = new Set(actions.map(offerKey));
                const extra = turn.actions.filter((action) => !known.has(offerKey(action)));
                if (extra.length) nodes.push(renderExtra(extra));
            }
            nodes.push(renderGates(actions, captured, offered, counts));
            body.replaceChildren(...nodes);
        }

        /** The recorded turn: what it offered, or why no offer list is shown. */
        function renderTurn(turn, requestId) {
            const box = make('section', { class: 'advanced-section ac-preview-turn', 'aria-labelledby': 'ac-preview-turn-title' });
            box.append(make('h4', { id: 'ac-preview-turn-title' }, turn !== null && turn.latest ? 'Latest recorded turn' : 'Recorded turn'));
            const notice = (kind, lead, text) => {
                const note = make('div', { class: 'ac-notice' + (kind === 'error' ? ' ac-notice-error' : ''), 'data-ac-preview-turn': kind });
                const line = make('p');
                line.append(make('strong', {}, lead), ' ', text);
                note.append(line);
                return note;
            };
            if (turn === null) {
                box.append(notice('none', 'Not asked.', 'Add a request ID above to compare these gates with what one recorded turn offered this NPC.'));
                return box;
            }
            if (turn.status === 'none_captured') {
                box.append(notice('uncaptured', 'No recorded turn yet.',
                    'No offer has been captured for this NPC. Talk to it in game, then show the preview again. The gates below are the ones saved now.'));
                return box;
            }
            if (turn.status === 'unknown_request') {
                box.append(notice('error', 'Unknown request.', 'No recorded turn has request ID ' + requestId + '. It may be mistyped, or the request may have been removed.'));
                return box;
            }
            if (turn.status === 'mismatch') {
                box.append(notice('error', 'Does not match this NPC.',
                    'Turn ' + requestId + ' was recorded, but not for this NPC in this playthrough, session and runtime ID, or its capture is ambiguous. '
                    + 'Its offer list is not shown, so it cannot be mistaken for this NPC\'s.'));
                return box;
            }
            if (turn.status === 'uncaptured') {
                box.append(notice('uncaptured', 'No offer captured.',
                    'Turn ' + requestId + ' includes this NPC, but no offer list was stored for it. Turns from before offer capture, and turns '
                    + 'whose capture could not be written, have none. This does not mean nothing was offered.'));
                return box;
            }
            const facts = make('dl', { class: 'ac-facts' });
            const fact = (term, value, code = true) => {
                if (value === null) return;
                const dd = make('dd');
                dd.append(code ? make('code', {}, value) : value);
                facts.append(make('dt', {}, term), dd);
            };
            fact('Request ID', turn.requestId);
            fact('Surface', turn.surface === null ? null : (SURFACES[turn.surface] || turn.surface), false);
            fact('Runtime ID', turn.rid);
            fact('Playthrough', turn.playthrough);
            fact('Session', turn.session);
            const lead = make('p', { class: 'ac-section-text' });
            lead.append(make('span', { class: 'status-pill custom' }, 'Captured'), ' ',
                turn.actions.length ? 'The final offer this NPC was given on that turn. Names, prompts and targets are not stored.'
                    : 'That turn offered this NPC no actions.');
            box.append(lead, facts);
            if (turn.modes.length) {
                box.append(make('h5', {}, 'Selector modes offered'));
                const modes = make('ul', { class: 'ac-points' });
                turn.modes.forEach((mode) => {
                    const item = make('li');
                    item.append(make('code', {}, mode.selector), ' ' + mode.mode + ' ', make('span', { class: 'helper-text' }, '(' + mode.code + ')'));
                    modes.append(item);
                });
                box.append(modes);
            }
            return box;
        }

        /** Captured offers that are not built-in, such as plugin actions: the turn shows them, current gates do not. */
        function renderExtra(extra) {
            const box = make('section', { class: 'advanced-section', 'aria-labelledby': 'ac-preview-extra-title' });
            box.append(make('h4', { id: 'ac-preview-extra-title' }, 'Also offered on that turn'),
                make('p', { class: 'helper-text' }, 'These are not built-in actions, so no current metadata gate is listed for them.'));
            const items = make('ul', { class: 'ac-preview-extra' });
            extra.forEach((action) => {
                const item = make('li');
                const { cell, entry } = actionCell(action.id, action.owner, false);
                item.append(cell);
                if (entry) item.append(button('Details', { 'data-ac-open': entry.key, 'aria-haspopup': 'dialog', 'aria-label': 'Details: ' + entry.label }, 'advanced-options-button'));
                items.append(item);
            });
            box.append(items);
            return box;
        }

        /** Every built-in action with its current metadata gate and, for a captured turn, whether that turn offered it. */
        function renderGates(actions, captured, offered, counts) {
            const box = make('section', { class: 'advanced-section', 'aria-labelledby': 'ac-preview-gates-title' });
            box.append(make('h4', { id: 'ac-preview-gates-title' }, captured ? 'Why each action was or was not offered' : 'Current gates'));
            const turnKnown = actions.some((action) => action.turn !== 'unknown');
            box.append(make('p', { class: 'helper-text' },
                'From the metadata saved now, for built-in actions. '
                + (turnKnown ? '' : 'Turn conditions, such as the line, game flags and targets, are not known here for any action. ')
                + (captured ? 'On that turn shows the recorded offer and the reason for each other action. Saved restrictions are recorded with the turn; metadata and cooldowns are read as saved now.' : 'Allowed does not mean a turn will offer it.')));
            if (counts.unknown && counts.unknown === actions.length - counts.none) {
                const warn = make('div', { class: 'ac-notice ac-notice-error' });
                warn.append(make('p', {}, 'Saved metadata could not be read, so no metadata gate is known.'));
                box.append(warn);
            }
            if (!actions.length) {
                box.append(make('p', { class: 'ac-section-text' }, 'The server listed no built-in actions.'));
                return box;
            }
            const wrap = make('div', { class: 'ac-preview-table-wrap' });
            const table = make('table', { class: 'ac-preview-table' });
            table.append(make('caption', { class: 'sr-only' }, 'Current metadata gates' + (captured ? ' and the recorded turn\'s offer' : '')));
            const head = make('tr');
            ['Action', ...(captured ? ['On that turn'] : []), 'Metadata gate', 'Saved restriction', 'Cooldown', ...(turnKnown ? ['Turn conditions'] : []), 'Details']
                .forEach((text) => head.append(make('th', { scope: 'col' }, text)));
            const thead = make('thead');
            thead.append(head);
            const tbody = make('tbody');
            actions.forEach((action) => {
                const tr = make('tr', { 'data-gate': action.gate === 'closed' || action.policy === 'closed' ? 'closed' : action.gate });
                const { cell, entry } = actionCell(action.id, action.owner, true);
                const name = make('td', { 'data-label': 'Action' });
                name.append(cell);
                const gate = GATES[action.gate];
                const gateCell = make('td', { 'data-label': 'Metadata gate' });
                gateCell.append(make('span', { class: 'status-pill ' + gate.pill }, gate.text), make('p', { class: 'ac-meta-note helper-text' }, gate.note));
                tr.append(name);
                if (captured) {
                    const was = offered.has(offerKey(action));
                    const reason = OFFER_REASONS[action.offer ?? (was ? 'offered' : 'not_flagged')];
                    const turnCell = make('td', { 'data-label': 'On that turn' });
                    turnCell.append(make('span', { class: 'status-pill ' + reason.pill }, reason.text), make('p', { class: 'ac-meta-note helper-text' }, reason.note));
                    if (action.offerDetail) turnCell.append(make('p', { class: 'ac-meta-note helper-text' }, 'Rule: ' + action.offerDetail));
                    if (was && action.gate === 'closed') turnCell.append(make('p', { class: 'ac-meta-note helper-text' }, 'Saved metadata stops it now.'));
                    tr.append(turnCell);
                }
                tr.append(gateCell);
                const policy = POLICY_GATES[action.policy];
                const policyCell = make('td', { 'data-label': 'Saved restriction' });
                policyCell.append(make('span', { class: 'status-pill ' + policy.pill }, policy.text));
                if (action.policyDetail) policyCell.append(make('p', { class: 'ac-meta-note helper-text' }, action.policyDetail));
                tr.append(policyCell);
                const coolCell = make('td', { 'data-label': 'Cooldown' });
                if (action.cooldown) {
                    coolCell.append(make('span', {}, action.cooldown.effective === 0 ? 'None' : action.cooldown.effective + ' s'));
                    if (action.cooldown.effective !== action.cooldown.default) coolCell.append(make('p', { class: 'ac-meta-note helper-text' }, 'Default ' + action.cooldown.default + ' s'));
                    if (action.cooldown.shared) coolCell.append(make('p', { class: 'ac-meta-note helper-text' }, 'Shared with ' + action.cooldown.shared));
                    if (action.cooldown.holding) coolCell.append(make('p', { class: 'ac-meta-note helper-text' }, 'Holding at that line'));
                } else {
                    coolCell.append(make('span', { class: 'helper-text' }, '—'));
                }
                tr.append(coolCell);
                if (turnKnown) tr.append(make('td', { 'data-label': 'Turn conditions' }, action.turn === 'unknown' ? 'Not known here' : action.turn));
                const open = make('td', { 'data-label': 'Details', class: 'ac-preview-open' });
                if (entry) open.append(button('Details', { 'data-ac-open': entry.key, 'aria-haspopup': 'dialog', 'aria-label': 'Details: ' + entry.label }, 'advanced-options-button'));
                tr.append(open);
                tbody.append(tr);
            });
            table.append(thead, tbody);
            wrap.append(table);
            box.append(wrap);
            return box;
        }
    })();

    // ---- Interact recipes -----------------------------------------------------------------------------------

    /**
     * The stock Interact recipes, from GET /edit/interact-compositions, read only when Load recipes is pressed.
     * Each projection carries default (the code recipe), supplied (the stored sparse override, or null) and
     * effective (what the game list publishes, or null when the recipe is left out), with its row revision,
     * code revision, published revision and problems. One recipe is edited at a time below the list; every
     * draft is kept while the page is open. A field edit is PUT /{id} with {expected_revision, set, clear}; Reset
     * to stock is POST /{id}/reset with {expected_revision}; both send X-Chim-Request: interact-compositions.
     * Steps are typed: a registered effect, a number in its range, earlier steps it requires and two narration
     * lines. A recipe ID, target and owner are never written, and no custom recipe or free-text plan is offered.
     */
    (() => {
        const section = root.querySelector('[data-ac-recipes]');
        const editBase = root.dataset.editBase;
        if (!section || typeof editBase !== 'string') return;
        const base = editBase + '/interact-compositions';
        const RECIPE_MARKER = 'interact-compositions';
        const loadButton = section.querySelector('[data-ac-recipes-load]');
        const listStatus = section.querySelector('[data-ac-recipes-status]');
        const listHost = section.querySelector('[data-ac-recipes-list]');
        const editorHost = section.querySelector('[data-ac-recipes-editor]');

        // InteractCompositions::ID_PATTERN, MAX_STEPS and the narration and label limits.
        const RECIPE_ID = /^[a-z][a-z0-9_]{0,16}:[a-z][a-z0-9_]{0,32}$/;
        const MAX_STEPS = 5;
        const LABEL_MAX = 80;
        const STEP_TEXT_MAX = 160;
        const FAILURE_MAX = 500;
        // A copy of InteractEffects::REGISTERED for labels and early checks. The server's validator still decides.
        const EFFECTS = {
            heal: { label: 'Heal', unit: 'health', min: 1, max: 100, whole: false, target: 'living' },
            restore_stamina: { label: 'Restore stamina', unit: 'stamina', min: 1, max: 100, whole: false, target: 'living' },
            restore_magicka: { label: 'Restore magicka', unit: 'magicka', min: 1, max: 100, whole: false, target: 'living' },
        };
        const TARGETS = { living: 'A living actor', dead: 'A dead actor', object: 'An object', any: 'Any target' };
        // Stable problem and refusal codes, as the projection and a 409 detail name them.
        const PROBLEMS = {
            disabled: 'Switched off by a saved override.',
            stale_base: 'The saved override was made for an older stock recipe, so it is not applied. Save the recipe again, or reset it to stock.',
            invalid_rev: 'The saved revision cannot be read, so the recipe is not offered.',
            invalid_override: 'The saved override cannot be read, so the recipe is not offered.',
            invalid_label: 'The label must be 1 to 80 characters with no space at either end.',
            narration_length: 'Each narration line must have text and fit its length limit.',
            step_count: 'A recipe needs 1 to 5 steps.',
            effect_unregistered: 'A step names an effect this server knows but cannot run yet.',
            unknown_effect: 'A step names an effect this server does not know.',
            target_mismatch: 'A step\'s effect does not work on this recipe\'s target.',
            value_range: 'A step\'s amount is outside its effect\'s range.',
            whole_required: 'A step\'s effect needs a whole number.',
            invalid_dependency: 'A step can only require steps that come before it.',
            alive_mismatch: 'A step does not match its effect\'s registry entry.',
            invalid_duration: 'A step does not match its effect\'s registry entry.',
            invalid_type: 'A saved value has the wrong type.',
            missing_field: 'A saved step is missing a field.',
            unknown_key: 'A saved step has a field this server does not use.',
        };
        const STEP_DETAILS = ['step_count', 'effect_unregistered', 'unknown_effect', 'target_mismatch', 'value_range', 'whole_required',
            'invalid_dependency', 'alive_mismatch', 'invalid_duration', 'invalid_type', 'missing_field', 'unknown_key'];
        // Problems an edit can repair. Any other stored problem makes the server refuse every edit until a reset.
        const EDITABLE_PROBLEMS = ['disabled', 'stale_base'];
        const FIELD_SPECS = [
            { name: 'enabled', label: 'Enabled' },
            { name: 'label', label: 'Label', max: LABEL_MAX, note: 'The name the game shows for this recipe.' },
            { name: 'failure_narration', label: 'Failure narration', max: FAILURE_MAX, rows: 2, note: 'Narrated when the recipe fails.' },
            { name: 'steps', label: 'Steps' },
        ];

        const recipes = new Map();
        let order = [];
        let openId = null;
        let loading = false;

        const problemText = (code) => PROBLEMS[code] || code;
        // The shared describe() speaks of action metadata; these answers are about a recipe.
        const describeRecipe = (error) => (error.code === 'forbidden' ? 'This server accepts recipe changes only from a browser on its own machine.'
            : error.status === 404 ? 'This recipe is not editable on this server. Reload the recipes.' : describe(error));
        const effectName = (effect) => (EFFECTS[effect] ? EFFECTS[effect].label : effect);
        const recipeUrl = (id, suffix = '') => base + '/' + encodeURIComponent(id) + suffix;
        const cleanList = (values) => [...new Set(values)].sort((left, right) => left - right);

        /** Whether a projection has every value this page needs. revision may be null; such a recipe is read-only. */
        function validRecipe(recipe) {
            return isObject(recipe) && typeof recipe.id === 'string' && RECIPE_ID.test(recipe.id)
                && (recipe.revision === null || isInt(recipe.revision)) && Array.isArray(recipe.problems)
                && typeof recipe.included === 'boolean' && isObject(recipe.default)
                && typeof recipe.default.label === 'string' && typeof recipe.default.failure_narration === 'string'
                && stepsOf(recipe.default.steps) !== null
                && (recipe.supplied === null || isObject(recipe.supplied)) && (recipe.effective === null || isObject(recipe.effective));
        }

        /** Server steps as draft steps, or null when one is not in the typed shape. Amounts are kept as typed text. */
        function stepsOf(steps) {
            if (!Array.isArray(steps)) return null;
            const out = [];
            for (const step of steps) {
                if (!isObject(step) || typeof step.effect !== 'string' || typeof step.value !== 'number' || !Number.isFinite(step.value)
                    || !Array.isArray(step.requires) || !step.requires.every((index) => Number.isInteger(index) && index >= 0)
                    || typeof step.narration !== 'string' || typeof step.failure_narration !== 'string') return null;
                out.push({ effect: step.effect, value: String(step.value), requires: cleanList(step.requires), narration: step.narration, failure_narration: step.failure_narration });
            }
            return out;
        }

        const copySteps = (steps) => steps.map((step) => ({ ...step, requires: [...step.requires] }));
        const defaultOf = (recipe, name) => (name === 'steps' ? stepsOf(recipe.default.steps)
            : name === 'enabled' ? recipe.default.enabled !== false : recipe.default[name]);

        /** The stored override of one field: absent, readable with its value, or stored but not readable. */
        function storedOf(recipe, name) {
            if (!recipe.supplied || !Object.hasOwn(recipe.supplied, name)) return { has: false, ok: false, value: null };
            const value = recipe.supplied[name];
            if (name === 'steps') { const steps = stepsOf(value); return { has: true, ok: steps !== null, value: steps }; }
            if (name === 'enabled') return { has: true, ok: typeof value === 'boolean', value };
            return { has: true, ok: typeof value === 'string', value };
        }

        // The wire value of a draft. Text is trimmed as the server stores it; an amount is a JSON number.
        const wireSteps = (steps) => steps.map((step) => ({
            effect: step.effect, value: Number(step.value.trim()), requires: cleanList(step.requires),
            narration: step.narration.trim(), failure_narration: step.failure_narration.trim(),
        }));
        const sameValue = (name, left, right) => (name === 'steps'
            ? JSON.stringify(wireSteps(left)) === JSON.stringify(wireSteps(right))
            : name === 'enabled' ? left === right : left.trim() === right.trim());

        // Only stale_base and disabled leave a saved override editable; any other problem needs Reset to stock.
        const repairOnly = (recipe) => recipe.problems.some((code) => typeof code !== 'string' || !EDITABLE_PROBLEMS.includes(code))
            || FIELD_SPECS.some((spec) => { const stored = storedOf(recipe, spec.name); return stored.has && !stored.ok; });
        const readOnly = (recipe) => recipe.revision === null;
        const editable = (recipe) => !readOnly(recipe) && !repairOnly(recipe);
        const hasOverride = (recipe) => recipe.supplied !== null || recipe.problems.length > 0;
        // A stale_base override can be saved again unchanged; the server then stores it on the current stock recipe.
        const restampable = (recipe) => editable(recipe) && recipe.supplied !== null && recipe.problems.includes('stale_base');

        function freshDraft(recipe) {
            const draft = {};
            FIELD_SPECS.forEach(({ name }) => {
                const stored = storedOf(recipe, name);
                const value = stored.has && stored.ok ? stored.value : defaultOf(recipe, name);
                draft[name] = { mode: stored.has && stored.ok ? 'override' : 'default', value: name === 'steps' ? copySteps(value) : value };
            });
            return draft;
        }

        function fieldDirty(recipe, name, entry) {
            const stored = storedOf(recipe, name);
            if (entry.mode === 'default') return stored.has;
            return !stored.has || !stored.ok || !sameValue(name, entry.value, stored.value);
        }
        const dirtyNames = (ed) => (ed.saved && editable(ed.saved) ? FIELD_SPECS.map((spec) => spec.name).filter((name) => fieldDirty(ed.saved, name, ed.draft[name])) : []);
        const isDirty = (ed) => dirtyNames(ed).length > 0;

        // ---- Client checks, mirroring the validator ----------------------------------------------------

        const textError = (value, max) => {
            const text = value.trim();
            if (text === '') return 'Enter text, or choose Stock.';
            if (CONTROL.test(text)) return 'Line breaks and control characters are not allowed.';
            const length = Array.from(text).length;
            return length > max ? 'Use at most ' + max + ' characters; this has ' + length + '.' : '';
        };

        /** The effects one step may name: the registered ones for this target, and any the stock recipe already uses. */
        function effectChoices(recipe) {
            const names = Object.keys(EFFECTS).filter((name) => EFFECTS[name].target === recipe.target);
            (stepsOf(recipe.default.steps) || []).forEach((step) => { if (!names.includes(step.effect)) names.push(step.effect); });
            return names;
        }

        /** Errors keyed by control: label, failure_narration, steps, and steps.{index}.{part}. */
        function draftErrors(ed) {
            const errors = {};
            const recipe = ed.saved;
            dirtyNames(ed).forEach((name) => {
                const entry = ed.draft[name];
                if (entry.mode !== 'override') return;
                if (name === 'label' || name === 'failure_narration') {
                    const problem = textError(entry.value, name === 'label' ? LABEL_MAX : FAILURE_MAX);
                    if (problem) errors[name] = problem;
                } else if (name === 'steps') {
                    const steps = entry.value;
                    if (steps.length < 1 || steps.length > MAX_STEPS) errors.steps = 'A recipe needs 1 to ' + MAX_STEPS + ' steps.';
                    const choices = effectChoices(recipe);
                    steps.forEach((step, index) => {
                        const key = 'steps.' + index + '.';
                        const effect = EFFECTS[step.effect];
                        if (!choices.includes(step.effect)) errors[key + 'effect'] = 'Choose a registered effect for this target.';
                        const text = step.value.trim();
                        const number = /^\d+(?:\.\d+)?$/.test(text) ? Number(text) : NaN;
                        if (!Number.isFinite(number)) errors[key + 'value'] = 'Enter an amount' + (effect ? ' from ' + effect.min + ' to ' + effect.max : '') + '.';
                        else if (effect && (number < effect.min || number > effect.max)) errors[key + 'value'] = 'Enter an amount from ' + effect.min + ' to ' + effect.max + '.';
                        else if (effect && effect.whole && !Number.isInteger(number)) errors[key + 'value'] = 'Enter a whole number.';
                        if (step.requires.some((required) => required >= index)) errors[key + 'requires'] = 'A step can only require steps before it.';
                        ['narration', 'failure_narration'].forEach((part) => {
                            const problem = textError(step[part], STEP_TEXT_MAX);
                            if (problem) errors[key + part] = problem;
                        });
                    });
                }
            });
            return errors;
        }

        // ---- The list -----------------------------------------------------------------------------------

        const statusPills = (recipe, ed) => {
            const pills = [];
            if (recipe.included) pills.push(['custom', 'Offered']);
            else if (recipe.problems.length === 1 && recipe.problems[0] === 'disabled') pills.push(['disabled', 'Switched off']);
            else pills.push(['disabled', 'Not offered']);
            pills.push(recipe.supplied !== null ? ['custom', 'Overridden'] : ['base', 'Stock']);
            if (ed && isDirty(ed)) pills.push(['scope', 'Unsaved']);
            return pills;
        };
        const revisionText = (recipe) => (recipe.revision === null ? 'Unreadable' : recipe.revision === 0 ? 'None saved' : 'Saved revision ' + recipe.revision);
        const shownLabel = (recipe) => (isObject(recipe.effective) && typeof recipe.effective.label === 'string' ? recipe.effective.label : recipe.default.label);

        function renderList() {
            if (!order.length) {
                listHost.replaceChildren(make('p', { class: 'ac-section-text' }, 'This server declares no stock Interact recipes.'));
                return;
            }
            const wrap = make('div', { class: 'ac-preview-table-wrap ac-rc-list' });
            const table = make('table', { class: 'ac-preview-table' });
            table.append(make('caption', { class: 'sr-only' }, 'Stock Interact recipes'));
            const head = make('tr');
            ['Recipe', 'Status', 'Revision', 'Edit'].forEach((text) => head.append(make('th', { scope: 'col' }, text)));
            const thead = make('thead');
            thead.append(head);
            const tbody = make('tbody');
            order.forEach((id) => {
                const ed = recipes.get(id);
                const recipe = ed.saved;
                const tr = make('tr', { 'data-recipe': id, 'data-gate': recipe.included ? 'open' : 'closed' });
                const name = make('td', { 'data-label': 'Recipe' });
                const cell = make('div', { class: 'ac-preview-action' });
                cell.append(make('span', { class: 'action-name-text' }, shownLabel(recipe)), make('code', { class: 'action-code-hint' }, recipe.id));
                name.append(cell);
                const state = make('td', { 'data-label': 'Status' });
                const pills = make('div', { class: 'advanced-status-list' });
                statusPills(recipe, ed).forEach(([kind, text]) => pills.append(make('span', { class: 'status-pill ' + kind }, text)));
                state.append(pills);
                const revision = make('td', { 'data-label': 'Revision' }, revisionText(recipe));
                const open = make('td', { 'data-label': 'Edit', class: 'ac-preview-open' });
                const expanded = openId === id;
                open.append(button(expanded ? 'Close' : 'Edit', {
                    'data-ac-recipe-open': id, 'aria-expanded': expanded ? 'true' : 'false', 'aria-controls': 'ac-rc-editor',
                    'aria-label': (expanded ? 'Close recipe ' : 'Edit recipe ') + shownLabel(recipe),
                }, 'advanced-options-button'));
                tr.append(name, state, revision, open);
                tbody.append(tr);
            });
            table.append(thead, tbody);
            wrap.append(table);
            listHost.replaceChildren(wrap);
        }

        /** Repaints one recipe's list row without rebuilding the list, so focus in the list is kept. */
        function paintRow(id) {
            const ed = recipes.get(id);
            const row = listHost.querySelector('tr[data-recipe="' + CSS.escape(id) + '"]');
            if (!ed || !row) { renderList(); return; }
            const recipe = ed.saved;
            row.dataset.gate = recipe.included ? 'open' : 'closed';
            row.querySelector('.action-name-text').textContent = shownLabel(recipe);
            const pills = row.querySelector('.advanced-status-list');
            pills.replaceChildren(...statusPills(recipe, ed).map(([kind, text]) => make('span', { class: 'status-pill ' + kind }, text)));
            row.querySelector('td[data-label="Revision"]').textContent = revisionText(recipe);
            const toggle = row.querySelector('[data-ac-recipe-open]');
            const expanded = openId === id;
            toggle.textContent = expanded ? 'Close' : 'Edit';
            toggle.setAttribute('aria-expanded', expanded ? 'true' : 'false');
            toggle.setAttribute('aria-label', (expanded ? 'Close recipe ' : 'Edit recipe ') + shownLabel(recipe));
        }

        const anyBusy = () => Array.from(recipes.values()).some((ed) => ed.busy);
        const setListStatus = (text, isError) => {
            listStatus.textContent = text;
            listStatus.classList.toggle('is-error', Boolean(isError));
        };

        async function loadRecipes() {
            if (loading || anyBusy()) return;
            loading = true;
            loadButton.disabled = true;
            section.setAttribute('aria-busy', 'true');
            setListStatus('Reading recipes…', false);
            let failure = null;
            let list = null;
            try {
                const value = await api(base);
                if (!Array.isArray(value.compositions) || !value.compositions.every(validRecipe)) {
                    throw Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
                }
                list = value.compositions;
            } catch (error) {
                failure = error;
            }
            loading = false;
            loadButton.disabled = false;
            section.removeAttribute('aria-busy');
            if (failure) {
                const text = failure.code === 'forbidden'
                    ? 'This server shows and edits Interact recipes only for a browser on its own machine.'
                    : failure.status === 404 || failure.status === 405
                        ? 'This server does not offer the Interact recipe editor. It may be older than this page.'
                        : 'The recipes could not be read. ' + describeRecipe(failure) + ' Press ' + loadButton.textContent + ' to try again.';
                setListStatus(text + (order.length ? ' The list below is from the last read.' : ''), true);
                listStatus.focus();
                return;
            }
            const kept = [];
            const review = [];
            list.forEach((recipe) => {
                const ed = recipes.get(recipe.id);
                if (!ed) { recipes.set(recipe.id, newRecipeEditor(recipe)); return; }
                if (ed.conflictKnown) {
                    // A pending review stays; a newer read replaces the revision it compares against.
                    if (!ed.conflict || (isInt(recipe.revision) && (!isInt(ed.conflict.revision) || recipe.revision > ed.conflict.revision))) ed.conflict = recipe;
                    review.push(shownLabel(recipe));
                    return;
                }
                if (!ed.unknown && isDirty(ed) && recipe.revision !== ed.saved.revision) {
                    // A draft is never moved onto a revision saved elsewhere without the user choosing to.
                    ed.conflictKnown = true;
                    ed.conflict = recipe;
                    ed.message = { text: 'Not saved yet: this recipe changed elsewhere while you were editing it.', error: true, keep: true };
                    review.push(shownLabel(recipe));
                    return;
                }
                // A clean editor, or a draft on the same revision, takes the read as it is.
                const moved = recipe.revision !== ed.saved.revision;
                adoptRecipe(ed, recipe, true);
                if (isDirty(ed)) kept.push(shownLabel(recipe));
                else if (moved) ed.message = null;
            });
            order = list.map((recipe) => recipe.id);
            Array.from(recipes.keys()).forEach((id) => { if (!order.includes(id)) recipes.delete(id); });
            if (openId !== null && !recipes.has(openId)) closeEditor(false);
            loadButton.textContent = 'Reload recipes';
            setListStatus(plural(order.length, 'stock recipe', 'stock recipes') + ' read.'
                + (kept.length ? ' Unsaved changes are kept for: ' + kept.join(', ') + '.' : '')
                + (review.length ? ' Changed elsewhere; review your unsaved changes for: ' + review.join(', ') + '.' : ''), false);
            renderList();
            if (openId !== null) renderEditor(recipes.get(openId));
        }

        // ---- One recipe's editor ------------------------------------------------------------------------

        function newRecipeEditor(recipe) {
            return { id: recipe.id, saved: recipe, draft: freshDraft(recipe), errors: {}, message: null, busy: false, unknown: false, conflict: null, conflictKnown: false, confirmReset: false, ui: null };
        }

        /** Takes a server projection as the saved state; with keepDraft, fields the user had changed keep their draft. */
        function adoptRecipe(ed, recipe, keepDraft) {
            const before = ed.saved;
            const draft = freshDraft(recipe);
            if (keepDraft && before && editable(before) && editable(recipe)) {
                FIELD_SPECS.forEach(({ name }) => {
                    const entry = ed.draft[name];
                    if (entry && fieldDirty(before, name, entry)) draft[name] = { mode: entry.mode, value: name === 'steps' ? copySteps(entry.value) : entry.value };
                });
            }
            ed.saved = recipe;
            ed.draft = draft;
            ed.errors = {};
            ed.conflict = null;
            ed.conflictKnown = false;
            ed.unknown = false;
        }

        const recipeMounted = (ed) => ed.ui !== null && openId === ed.id && ed.ui.form.isConnected;

        function openEditor(id) {
            const ed = recipes.get(id);
            if (!ed) return;
            const previous = openId;
            if (previous !== null && previous !== id) { const old = recipes.get(previous); if (old) { if (!old.busy) old.confirmReset = false; old.ui = null; } }
            openId = id;
            if (!ed.busy) ed.confirmReset = false;
            if (isDirty(ed) && !ed.busy) ed.message = { text: 'Your unsaved changes from earlier are still here.', keep: true };
            editorHost.hidden = false;
            renderEditor(ed);
            if (previous !== null && previous !== id) paintRow(previous);
            paintRow(id);
            ed.ui.title.focus();
        }

        function closeEditor(focusRow = true) {
            const id = openId;
            const ed = id === null ? null : recipes.get(id);
            if (ed) { if (!ed.busy) ed.confirmReset = false; ed.ui = null; }
            openId = null;
            editorHost.hidden = true;
            editorHost.replaceChildren();
            if (id !== null && recipes.has(id)) paintRow(id);
            if (focusRow && id !== null) listHost.querySelector('[data-ac-recipe-open="' + CSS.escape(id) + '"]')?.focus();
        }

        /** Builds the whole editor; structural edits and server answers rebuild it, typing only refreshes it. */
        function renderEditor(ed, focusKey) {
            const recipe = ed.saved;
            editorHost.replaceChildren();
            const form = make('form', { class: 'ac-meta-form', novalidate: true, 'aria-labelledby': 'ac-rc-title' });
            const header = make('div', { class: 'ac-rc-head' });
            const title = make('h3', { class: 'ac-preview-result-title', id: 'ac-rc-title', tabindex: '-1' }, shownLabel(recipe));
            const close = button('Close editor', { 'data-ac-rc-close': true });
            header.append(title, close);
            const status = make('p', { class: 'ac-meta-status', id: 'ac-rc-status', role: 'status', tabindex: '-1' });
            ed.ui = { form, title, status, fields: {} };
            form.append(header, renderProvenance(recipe), status);

            const problems = recipe.problems.filter((code) => code !== 'disabled');
            if (problems.length || readOnly(recipe)) {
                const note = make('div', { class: 'ac-notice ac-notice-error ac-meta-blocked', 'data-ac-rc-problems': true });
                const lead = make('p');
                lead.append(make('strong', {}, recipe.included ? 'Saved override not fully applied.' : 'Recipe not offered.'), ' ',
                    readOnly(recipe) ? 'Its saved revision cannot be read, so it cannot be changed here. Reload the recipes to try again.'
                        : repairOnly(recipe) ? 'The game does not get this recipe until it is repaired. The saved override cannot be edited; Reset to stock removes it.'
                            : 'The game does not get this recipe until it is saved again or reset to stock.');
                note.append(lead);
                const list = make('ul');
                problems.forEach((code) => list.append(make('li', {}, problemText(code))));
                if (problems.length) note.append(list);
                form.append(note);
            }

            if (editable(recipe)) {
                FIELD_SPECS.forEach((spec) => form.append(spec.name === 'steps' ? renderSteps(ed) : renderField(ed, spec)));
            } else {
                form.append(renderReadOnly(recipe));
            }

            const review = make('div', { class: 'ac-notice ac-notice-error ac-meta-review', tabindex: '-1', hidden: true });
            ed.ui.review = review;
            form.append(review);
            const confirm = make('div', { class: 'ac-notice ac-notice-error ac-meta-confirm', role: 'group', 'aria-labelledby': 'ac-rc-confirm-text', hidden: true });
            confirm.append(make('p', { id: 'ac-rc-confirm-text' }));
            const confirmButtons = make('div', { class: 'ac-meta-buttons' });
            confirmButtons.append(button('Cancel', { 'data-ac-rc-cancel-reset': true }), button('Reset to stock', { 'data-ac-rc-do-reset': true }, 'delete-button'));
            confirm.append(confirmButtons);
            ed.ui.confirm = confirm;
            form.append(confirm);

            const bar = make('div', { class: 'ac-meta-bar' });
            const count = make('span', { class: 'ac-meta-count', 'aria-live': 'polite' });
            const buttons = make('div', { class: 'ac-meta-buttons' });
            const saveButton = make('button', { type: 'submit', class: 'action-button save-button' }, 'Save recipe');
            const discard = button('Discard changes', { 'data-ac-rc-discard': true });
            const resetAll = button('Reset to stock', { 'data-ac-rc-reset': true }, 'ac-danger-button');
            buttons.append(saveButton, discard, resetAll);
            bar.append(count, buttons);
            Object.assign(ed.ui, { count, saveButton, discard, resetAll });
            form.append(bar);

            form.addEventListener('submit', (event) => { event.preventDefault(); saveRecipe(ed); });
            form.addEventListener('input', (event) => onRecipeInput(ed, event));
            form.addEventListener('change', (event) => onRecipeInput(ed, event));
            form.addEventListener('keydown', (event) => {
                // Narration holds no line breaks, so Enter in its box neither adds one nor saves.
                if (event.key === 'Enter' && event.target.matches('textarea')) event.preventDefault();
                if (event.key === 'Escape' && ed.confirmReset && !ed.busy) { event.preventDefault(); cancelRecipeReset(ed); }
            });
            form.addEventListener('click', (event) => onRecipeClick(ed, event));
            editorHost.append(form);
            refreshEditor(ed);
            if (focusKey) form.querySelector('[data-focus-key="' + CSS.escape(focusKey) + '"]')?.focus();
        }

        /** The fixed identity and the revisions: code, saved row, the row's base and the one the game matches. */
        function renderProvenance(recipe) {
            const box = make('div', { class: 'ac-meta-scopes', 'data-ac-rc-provenance': true });
            const facts = make('dl', { class: 'ac-facts' });
            const code = (text) => { const dd = make('dd'); dd.append(make('code', {}, text)); return dd; };
            const target = make('dd');
            target.append(TARGETS[recipe.target] || String(recipe.target), ' ', make('code', {}, String(recipe.target)));
            facts.append(make('dt', {}, 'Recipe ID'), code(recipe.id),
                make('dt', {}, 'Owner'), code(typeof recipe.owner === 'string' && recipe.owner ? recipe.owner : recipe.id.split(':')[0]),
                make('dt', {}, 'Target'), target,
                make('dt', {}, 'Stock revision'), make('dd', {}, Number.isInteger(recipe.code_rev) ? String(recipe.code_rev) : 'Unknown'),
                make('dt', {}, 'Saved revision'), make('dd', {}, recipe.revision === null ? 'Unreadable'
                    : recipe.revision === 0 ? '0 (nothing saved)' : String(recipe.revision)
                        + (Number.isInteger(recipe.based_on_code_rev) ? ', made for stock revision ' + recipe.based_on_code_rev : '')),
                make('dt', {}, 'Published revision'), make('dd', {}, Number.isInteger(recipe.effective_rev)
                    ? recipe.effective_rev + (recipe.included ? ' (the revision the game matches)' : ' (not published: the recipe is not offered)') : 'None'));
            box.append(facts, make('p', { class: 'helper-text' }, 'Shipped with CHIM. The recipe ID, owner and target are fixed and cannot be edited here.'));
            return box;
        }

        /** A recipe this page cannot edit: its stock values and, when stored, the saved override as the server sent it. */
        function renderReadOnly(recipe) {
            const box = make('div', { class: 'ac-meta-field', 'data-ac-rc-readonly': true });
            const facts = make('dl', { class: 'ac-facts ac-meta-values' });
            facts.append(make('dt', {}, 'Stock label'), make('dd', { class: 'ac-meta-text' }, recipe.default.label),
                make('dt', {}, 'Stock failure narration'), make('dd', { class: 'ac-meta-text' }, recipe.default.failure_narration));
            box.append(facts, make('h5', {}, 'Stock steps'), stepSummary(stepsOf(recipe.default.steps)));
            if (recipe.supplied !== null) {
                box.append(make('h5', {}, 'Saved override (not applied)'), make('pre', { class: 'json-preview' }, JSON.stringify(recipe.supplied, null, 2)));
            }
            return box;
        }

        /** A read-only list of steps, as the game would run them. */
        function stepSummary(steps) {
            const list = make('ol', { class: 'ac-rc-stock' });
            steps.forEach((step) => {
                const item = make('li');
                const effect = EFFECTS[step.effect];
                const line = make('p', { class: 'ac-rc-stock-line' });
                line.append(make('strong', {}, effectName(step.effect)), ' ' + step.value + (effect ? ' ' + effect.unit : ''), ' ', make('code', {}, step.effect));
                if (step.requires.length) line.append(make('span', { class: 'helper-text' }, ' · only after step ' + step.requires.map((index) => index + 1).join(' and ') + ' succeeds'));
                item.append(line, make('p', { class: 'helper-text ac-meta-text' }, 'Success: ' + step.narration), make('p', { class: 'helper-text ac-meta-text' }, 'Failure: ' + step.failure_narration));
                list.append(item);
            });
            return list;
        }

        /** The mode select shared by every field: Stock uses the code value, Override saves the value shown. */
        function modeControl(spec) {
            const wrap = make('div', { class: 'ac-meta-mode' });
            const id = 'ac-rc-' + spec.name + '-mode';
            wrap.append(make('label', { for: id }, 'Value'));
            const select = make('select', { id, 'data-ac-rc-mode': spec.name, 'data-focus-key': spec.name + '.mode' });
            select.append(make('option', { value: 'default' }, 'Stock'), make('option', { value: 'override' }, 'Override'));
            wrap.append(select);
            return { wrap, select };
        }

        function legendFor(spec) {
            const legend = make('legend', {}, spec.label + ' ');
            const pill = make('span', { class: 'status-pill' });
            const dirtyMark = make('span', { class: 'status-pill scope', hidden: true }, 'Unsaved');
            legend.append(pill, ' ', dirtyMark);
            return { legend, pill, dirtyMark };
        }

        function renderField(ed, spec) {
            const recipe = ed.saved;
            const box = make('fieldset', { class: 'ac-meta-field', 'data-field': spec.name });
            const { legend, pill, dirtyMark } = legendFor(spec);
            box.append(legend);
            const controls = make('div', { class: 'ac-meta-controls' });
            const { wrap, select } = modeControl(spec);
            const valueWrap = make('div', { class: 'ac-meta-value' });
            const baseId = 'ac-rc-' + spec.name;
            const hint = make('p', { class: 'helper-text ac-meta-hint', id: baseId + '-hint' });
            const error = make('p', { class: 'ac-meta-error', id: baseId + '-error', hidden: true });
            let input;
            if (spec.name === 'enabled') {
                input = make('input', { type: 'checkbox', id: baseId + '-value', 'data-ac-rc-value': spec.name, 'data-focus-key': spec.name, 'aria-describedby': baseId + '-error' });
                const check = make('label', { class: 'ac-meta-check', for: baseId + '-value' });
                check.append(input, ' Offer this recipe to the game');
                valueWrap.append(check);
                hint.hidden = true;
            } else {
                valueWrap.append(make('label', { for: baseId + '-value' }, 'Text'));
                input = spec.rows
                    ? make('textarea', { id: baseId + '-value', rows: spec.rows, 'data-ac-rc-value': spec.name, 'data-focus-key': spec.name })
                    : make('input', { type: 'text', id: baseId + '-value', autocomplete: 'off', 'data-ac-rc-value': spec.name, 'data-focus-key': spec.name });
                input.setAttribute('aria-describedby', baseId + '-note ' + baseId + '-hint ' + baseId + '-error');
                valueWrap.append(input);
            }
            controls.append(wrap, valueWrap);
            box.append(controls, hint, error);
            if (spec.note) box.append(make('p', { class: 'helper-text ac-meta-note', id: baseId + '-note' }, spec.note));
            const stored = storedOf(recipe, spec.name);
            const shown = (value) => (spec.name === 'enabled' ? (value ? 'On' : 'Off (not offered)') : value);
            const facts = make('dl', { class: 'ac-facts ac-meta-values' });
            facts.append(make('dt', {}, 'Stock'), make('dd', { class: 'ac-meta-text' }, shown(defaultOf(recipe, spec.name))),
                make('dt', {}, 'Saved override'), make('dd', { class: 'ac-meta-text' }, stored.has ? shown(stored.value) : 'None'));
            box.append(facts);
            ed.ui.fields[spec.name] = { box, pill, dirtyMark, mode: select, input, hint, error };
            return box;
        }

        /** The steps field: Stock shows the code steps; Override edits a typed list of one to five registered steps. */
        function renderSteps(ed) {
            const recipe = ed.saved;
            const spec = FIELD_SPECS.find((candidate) => candidate.name === 'steps');
            const entry = ed.draft.steps;
            const box = make('fieldset', { class: 'ac-meta-field ac-rc-steps', 'data-field': 'steps' });
            const { legend, pill, dirtyMark } = legendFor(spec);
            box.append(legend);
            const controls = make('div', { class: 'ac-meta-controls' });
            const { wrap, select } = modeControl(spec);
            const about = make('p', { class: 'helper-text ac-rc-steps-note', id: 'ac-rc-steps-note' },
                'The game runs the steps in order. Each step applies one registered effect to the target, and can wait for earlier steps to succeed.');
            controls.append(wrap, about);
            box.append(controls);
            const error = make('p', { class: 'ac-meta-error', id: 'ac-rc-steps-error', tabindex: '-1', hidden: true });
            box.append(error);
            const parts = { box, pill, dirtyMark, mode: select, input: null, error, steps: [] };
            ed.ui.fields.steps = parts;
            if (entry.mode === 'default') {
                box.append(stepSummary(stepsOf(recipe.default.steps)));
                return box;
            }
            const list = make('ol', { class: 'ac-rc-step-list' });
            const choices = effectChoices(recipe);
            entry.value.forEach((step, index) => list.append(renderStep(ed, step, index, entry.value.length, choices, parts)));
            box.append(list);
            const add = button('Add step', { 'data-ac-rc-add': true, 'data-focus-key': 'steps.add', 'aria-describedby': 'ac-rc-steps-limit' });
            const addRow = make('div', { class: 'ac-meta-buttons ac-rc-add' });
            addRow.append(add, make('span', { class: 'helper-text', id: 'ac-rc-steps-limit' }, 'Up to ' + MAX_STEPS + ' steps.'));
            parts.add = add;
            box.append(addRow);
            const stock = make('details', { class: 'advanced-details ac-rc-stock-details' });
            stock.append(make('summary', {}, 'Stock steps'), stepSummary(stepsOf(recipe.default.steps)));
            if (storedOf(recipe, 'steps').has) {
                stock.append(make('p', { class: 'helper-text' }, 'A saved step list replaces these. Choose Stock above to return to them.'));
            }
            box.append(stock);
            return box;
        }

        function renderStep(ed, step, index, total, choices, parts) {
            const item = make('li', { class: 'ac-rc-step', 'data-step': index });
            const group = make('fieldset', { class: 'ac-rc-step-box' });
            group.append(make('legend', {}, 'Step ' + (index + 1)));
            const key = 'steps.' + index + '.';
            const baseId = 'ac-rc-step-' + index;
            const controls = {};
            const errorOf = (part) => make('p', { class: 'ac-meta-error', id: baseId + '-' + part + '-error', hidden: true });

            const grid = make('div', { class: 'ac-rc-step-grid' });
            const effectWrap = make('div', { class: 'ac-meta-value' });
            effectWrap.append(make('label', { for: baseId + '-effect' }, 'Effect'));
            const effect = make('select', { id: baseId + '-effect', 'data-ac-rc-step': index, 'data-part': 'effect', 'data-focus-key': key + 'effect', 'aria-describedby': baseId + '-effect-error' });
            const names = choices.includes(step.effect) ? choices : [...choices, step.effect];
            names.forEach((name) => effect.append(make('option', { value: name }, effectName(name) + (choices.includes(name) ? '' : ' (not registered)'))));
            effect.value = step.effect;
            const effectError = errorOf('effect');
            effectWrap.append(effect, effectError);
            controls.effect = { input: effect, error: effectError };

            const valueWrap = make('div', { class: 'ac-meta-value' });
            const info = EFFECTS[step.effect];
            valueWrap.append(make('label', { for: baseId + '-value' }, 'Amount' + (info ? ' (' + info.unit + ')' : '')));
            const value = make('input', {
                type: 'number', id: baseId + '-value', inputmode: 'decimal', step: info && info.whole ? 1 : 'any',
                min: info ? info.min : null, max: info ? info.max : null, 'data-ac-rc-step': index, 'data-part': 'value', 'data-focus-key': key + 'value',
                'aria-describedby': baseId + '-value-hint ' + baseId + '-value-error',
            });
            value.value = step.value;
            const valueError = errorOf('value');
            valueWrap.append(value, make('p', { class: 'helper-text ac-meta-hint', id: baseId + '-value-hint' },
                info ? 'From ' + info.min + ' to ' + info.max + (info.whole ? ', whole numbers' : '') + '.' : 'Checked by the server.'), valueError);
            controls.value = { input: value, error: valueError };
            grid.append(effectWrap, valueWrap);
            group.append(grid);

            if (index > 0) {
                const requires = make('fieldset', { class: 'ac-rc-requires', 'aria-describedby': baseId + '-requires-error' });
                requires.append(make('legend', {}, 'Runs only after these steps succeed'));
                const row = make('div', { class: 'ac-rc-require-row' });
                for (let earlier = 0; earlier < index; earlier += 1) {
                    const id = baseId + '-requires-' + earlier;
                    const check = make('input', { type: 'checkbox', id, 'data-ac-rc-step': index, 'data-part': 'requires', 'data-required': earlier, 'data-focus-key': key + 'requires.' + earlier });
                    check.checked = step.requires.includes(earlier);
                    const label = make('label', { class: 'ac-meta-check', for: id });
                    label.append(check, ' Step ' + (earlier + 1));
                    row.append(label);
                }
                const requiresError = errorOf('requires');
                requires.append(row, requiresError);
                controls.requires = { input: requires.querySelector('input'), error: requiresError };
                group.append(requires);
            }

            ['narration', 'failure_narration'].forEach((part) => {
                const wrap = make('div', { class: 'ac-meta-value ac-rc-step-text' });
                const id = baseId + '-' + part;
                wrap.append(make('label', { for: id }, part === 'narration' ? 'Success narration' : 'Failure narration'));
                const input = make('input', {
                    type: 'text', id, autocomplete: 'off', 'data-ac-rc-step': index, 'data-part': part, 'data-focus-key': key + part,
                    'aria-describedby': id + '-hint ' + id + '-error',
                });
                input.value = step[part];
                const hint = make('p', { class: 'helper-text ac-meta-hint', id: id + '-hint' });
                const error = errorOf(part);
                wrap.append(input, hint, error);
                controls[part] = { input, error, hint };
                group.append(wrap);
            });

            const label = 'step ' + (index + 1);
            const moves = make('div', { class: 'ac-meta-buttons ac-rc-step-buttons' });
            moves.append(
                button('Move up', { 'data-ac-rc-move': index, 'data-dir': -1, 'data-focus-key': key + 'up', disabled: index === 0, 'aria-label': 'Move ' + label + ' up' }),
                button('Move down', { 'data-ac-rc-move': index, 'data-dir': 1, 'data-focus-key': key + 'down', disabled: index === total - 1, 'aria-label': 'Move ' + label + ' down' }),
                button('Remove', { 'data-ac-rc-remove': index, 'data-focus-key': key + 'remove', disabled: total <= 1, 'aria-label': 'Remove ' + label }, 'ac-danger-button'),
            );
            group.append(moves);
            item.append(group);
            parts.steps[index] = controls;
            return item;
        }

        function paintEditorField(ed, spec) {
            const parts = ed.ui.fields[spec.name];
            const entry = ed.draft[spec.name];
            if (!parts || !entry) return;
            const locked = ed.busy || ed.unknown;
            const overriding = entry.mode === 'override';
            const stored = storedOf(ed.saved, spec.name);
            parts.mode.value = entry.mode;
            parts.mode.disabled = locked;
            parts.pill.className = 'status-pill ' + (stored.has ? 'custom' : 'base');
            parts.pill.textContent = stored.has ? 'Overridden' : 'Stock';
            parts.dirtyMark.hidden = !fieldDirty(ed.saved, spec.name, entry);
            const paintError = (control, message) => {
                control.error.textContent = message || '';
                control.error.hidden = !message;
                if (control.input) { if (message) control.input.setAttribute('aria-invalid', 'true'); else control.input.removeAttribute('aria-invalid'); }
            };
            if (spec.name === 'steps') {
                parts.error.textContent = ed.errors.steps || '';
                parts.error.hidden = !ed.errors.steps;
                parts.steps.forEach((controls, index) => {
                    Object.entries(controls).forEach(([part, control]) => {
                        paintError(control, ed.errors['steps.' + index + '.' + part]);
                        if (control.hint) control.hint.textContent = Array.from(control.input.value.trim()).length + ' of ' + STEP_TEXT_MAX + ' characters';
                    });
                });
                parts.box.querySelectorAll('.ac-rc-step-list :is(input, select, button)').forEach((control) => {
                    if (control.matches('[data-ac-rc-move], [data-ac-rc-remove]')) {
                        const index = Number(control.dataset.acRcMove ?? control.dataset.acRcRemove);
                        const total = entry.value.length;
                        control.disabled = locked || (control.dataset.acRcRemove !== undefined ? total <= 1
                            : Number(control.dataset.dir) < 0 ? index === 0 : index === total - 1);
                    } else {
                        control.disabled = locked;
                    }
                });
                if (parts.add) parts.add.disabled = locked || entry.value.length >= MAX_STEPS;
                return;
            }
            parts.input.disabled = locked || !overriding;
            const shown = overriding ? entry.value : defaultOf(ed.saved, spec.name);
            if (spec.name === 'enabled') parts.input.checked = shown;
            else {
                if (parts.input.value !== shown) parts.input.value = shown;
                parts.hint.textContent = Array.from(shown.trim()).length + ' of ' + spec.max + ' characters' + (overriding ? '' : ' (stock)');
            }
            paintError(parts, ed.errors[spec.name]);
        }

        /** Paints the draft, counts, buttons and status without rebuilding; writes stay locked while busy, unknown or stale. */
        function refreshEditor(ed) {
            if (!recipeMounted(ed)) return;
            const recipe = ed.saved;
            const canEdit = editable(recipe);
            const writeLocked = ed.busy || ed.unknown || ed.conflictKnown;
            if (canEdit) FIELD_SPECS.forEach((spec) => paintEditorField(ed, spec));
            const changed = dirtyNames(ed).length;
            const restamp = changed === 0 && restampable(recipe);
            ed.ui.count.textContent = !canEdit ? 'Read-only here' : restamp ? 'No unsaved changes; Save applies the saved override to the current stock recipe'
                : changed === 0 ? 'No unsaved changes' : plural(changed, 'unsaved change', 'unsaved changes');
            ed.ui.form.setAttribute('aria-busy', ed.busy ? 'true' : 'false');
            ed.ui.saveButton.hidden = !canEdit;
            ed.ui.discard.hidden = !canEdit;
            ed.ui.saveButton.disabled = writeLocked || (changed === 0 && !restamp);
            ed.ui.saveButton.textContent = ed.busy ? 'Saving…' : 'Save recipe';
            ed.ui.discard.disabled = ed.busy || changed === 0;
            ed.ui.resetAll.hidden = readOnly(recipe) || !hasOverride(recipe);
            ed.ui.resetAll.disabled = writeLocked;
            const text = ed.message ? ed.message.text : 'Saved revision ' + (recipe.revision ?? 'unreadable')
                + (recipe.supplied === null ? ': nothing saved, every field uses the stock recipe.' : '.');
            if (ed.ui.status.textContent !== text) ed.ui.status.textContent = text;
            ed.ui.status.classList.toggle('is-error', Boolean(ed.message && ed.message.error));
            paintRecipeReview(ed);
            const confirm = ed.ui.confirm;
            confirm.hidden = !ed.confirmReset;
            if (ed.confirmReset) {
                confirm.querySelector('#ac-rc-confirm-text').textContent = 'Remove every saved override for this recipe? It goes back to the stock recipe and gets a new revision.'
                    + (isDirty(ed) ? ' Your unsaved changes are discarded too.' : '');
                confirm.querySelectorAll('button').forEach((control) => { control.disabled = ed.busy; });
            }
            paintRow(ed.id);
        }

        function paintRecipeReview(ed) {
            const panel = ed.ui.review;
            panel.replaceChildren();
            if (!ed.unknown && !ed.conflictKnown) { panel.hidden = true; return; }
            const actions = make('div', { class: 'ac-meta-buttons' });
            if (ed.conflict) {
                const moved = FIELD_SPECS.filter(({ name }) => JSON.stringify(storedOf(ed.saved, name)) !== JSON.stringify(storedOf(ed.conflict, name))).map((spec) => spec.label);
                panel.append(make('p', {}, 'Not saved. This recipe was changed elsewhere and is now at revision ' + ed.conflict.revision + '. Your changes are kept below.'),
                    make('p', {}, moved.length ? 'Saved elsewhere: ' + moved.join(', ') + '.' : 'No field changed; only the revision moved.'));
                actions.append(button('Keep my changes on the new revision', { 'data-ac-rc-keep': true }),
                    button('Discard my changes and use the saved recipe', { 'data-ac-rc-take': true }));
            } else {
                panel.append(make('p', {}, ed.unknown
                    ? 'The server did not confirm whether this was saved. Your changes are kept. Read the saved recipe before saving again.'
                    : 'Not saved. This recipe was changed elsewhere. Your changes are kept. Read the saved recipe to review them.'));
                actions.append(button(ed.busy ? 'Reading…' : 'Read saved recipe', { 'data-ac-rc-reread': true, disabled: ed.busy }));
            }
            panel.append(actions);
            panel.hidden = false;
        }

        function onRecipeInput(ed, event) {
            const target = event.target;
            if (ed.busy || ed.unknown || !editable(ed.saved)) return;
            let rebuild = null;
            if (target.dataset.acRcMode) {
                const name = target.dataset.acRcMode;
                const entry = ed.draft[name];
                const next = target.value === 'override' ? 'override' : 'default';
                if (entry.mode === next) return;
                // Stock shows the stock value without forgetting the draft, so Override brings it back.
                entry.mode = next;
                Object.keys(ed.errors).forEach((key) => { if (key === name || key.startsWith(name + '.')) delete ed.errors[key]; });
                if (name === 'steps') rebuild = 'steps.mode';
            } else if (target.dataset.acRcValue) {
                const entry = ed.draft[target.dataset.acRcValue];
                if (!entry || entry.mode !== 'override') return;
                entry.value = target.type === 'checkbox' ? target.checked : target.value;
                if (ed.errors[target.dataset.acRcValue]) recheck(ed);
            } else if (target.dataset.acRcStep !== undefined) {
                const steps = ed.draft.steps.value;
                const step = steps[Number(target.dataset.acRcStep)];
                if (!step || ed.draft.steps.mode !== 'override') return;
                const part = target.dataset.part;
                if (part === 'requires') {
                    const required = Number(target.dataset.required);
                    step.requires = cleanList(target.checked ? [...step.requires, required] : step.requires.filter((index) => index !== required));
                } else if (part === 'effect') {
                    if (event.type !== 'change' || step.effect === target.value) return;
                    step.effect = target.value;
                    // Units and bounds belong to the effect, so its amount controls are rebuilt.
                    rebuild = target.dataset.focusKey;
                } else if (part === 'value' || part === 'narration' || part === 'failure_narration') {
                    step[part] = target.value;
                } else {
                    return;
                }
                if (Object.keys(ed.errors).length) recheck(ed);
            } else {
                return;
            }
            if (ed.message && !ed.message.keep) ed.message = null;
            if (rebuild) renderEditor(ed, rebuild); else refreshEditor(ed);
        }

        /** Rechecks a draft that already shows errors, so a fixed value stops being marked. */
        function recheck(ed) {
            const errors = draftErrors(ed);
            ed.errors = Object.fromEntries(Object.keys(ed.errors).filter((key) => errors[key]).map((key) => [key, errors[key]]));
        }

        /** Moves or removes a step and renumbers every requires list; a requirement that would point forward is dropped. */
        function restructure(ed, mapping, focusKey, note) {
            const steps = ed.draft.steps.value;
            const next = [];
            const dropped = [];
            mapping.forEach((from, to) => {
                const step = { ...steps[from], requires: [] };
                steps[from].requires.forEach((required) => {
                    const moved = mapping.indexOf(required);
                    if (moved >= 0 && moved < to) step.requires.push(moved); else dropped.push(to + 1);
                });
                step.requires = cleanList(step.requires);
                next.push(step);
            });
            ed.draft.steps.value = next;
            Object.keys(ed.errors).forEach((key) => { if (key.startsWith('steps')) delete ed.errors[key]; });
            const lost = [...new Set(dropped)];
            ed.message = { text: note + (lost.length ? ' Step ' + lost.join(' and ') + ' no longer waits for a step that is now after it or removed.' : '') };
            renderEditor(ed, focusKey);
        }

        function onRecipeClick(ed, event) {
            const target = event.target.closest('button');
            if (!target || target.disabled) return;
            const steps = ed.draft.steps ? ed.draft.steps.value : [];
            if (target.hasAttribute('data-ac-rc-close')) {
                closeEditor();
            } else if (target.hasAttribute('data-ac-rc-add')) {
                if (ed.busy || steps.length >= MAX_STEPS) return;
                const first = effectChoices(ed.saved)[0] || '';
                steps.push({ effect: first, value: '', requires: [], narration: '', failure_narration: '' });
                ed.message = { text: 'Step ' + steps.length + ' added. Choose its amount and narration.' };
                renderEditor(ed, 'steps.' + (steps.length - 1) + '.effect');
            } else if (target.dataset.acRcMove !== undefined) {
                const index = Number(target.dataset.acRcMove);
                const other = index + Number(target.dataset.dir);
                if (other < 0 || other >= steps.length) return;
                const mapping = steps.map((_, position) => position);
                mapping[index] = other;
                mapping[other] = index;
                const focus = 'steps.' + other + '.' + (other === 0 ? 'down' : other === steps.length - 1 ? 'up' : Number(target.dataset.dir) < 0 ? 'up' : 'down');
                restructure(ed, mapping, focus, 'Step ' + (index + 1) + ' is now step ' + (other + 1) + '.');
            } else if (target.dataset.acRcRemove !== undefined) {
                const index = Number(target.dataset.acRcRemove);
                if (steps.length <= 1) return;
                const mapping = steps.map((_, position) => position).filter((position) => position !== index);
                const focus = mapping.length > index ? 'steps.' + index + '.effect' : 'steps.add';
                restructure(ed, mapping, focus, 'Step ' + (index + 1) + ' removed.');
            } else if (target.hasAttribute('data-ac-rc-discard')) {
                ed.draft = freshDraft(ed.saved);
                ed.errors = {};
                ed.message = { text: 'Changes discarded. Nothing was sent.' };
                renderEditor(ed);
                ed.ui.status.focus();
            } else if (target.hasAttribute('data-ac-rc-reset')) {
                ed.confirmReset = true;
                refreshEditor(ed);
                ed.ui.confirm.querySelector('[data-ac-rc-cancel-reset]').focus();
            } else if (target.hasAttribute('data-ac-rc-cancel-reset')) {
                cancelRecipeReset(ed);
            } else if (target.hasAttribute('data-ac-rc-do-reset')) {
                writeRecipe(ed, 'POST', recipeUrl(ed.id, '/reset'), { expected_revision: ed.saved.revision }, []);
            } else if (target.hasAttribute('data-ac-rc-keep') || target.hasAttribute('data-ac-rc-take')) {
                const keep = target.hasAttribute('data-ac-rc-keep');
                adoptRecipe(ed, ed.conflict, keep);
                ed.message = { text: keep ? 'Now at revision ' + ed.saved.revision + '. Your changes are kept; review them and save again.' : 'Showing the saved recipe. Your changes were discarded.' };
                renderEditor(ed);
                ed.ui.status.focus();
            } else if (target.hasAttribute('data-ac-rc-reread')) {
                rereadRecipe(ed);
            }
        }

        function cancelRecipeReset(ed) {
            ed.confirmReset = false;
            refreshEditor(ed);
            ed.ui.resetAll.focus();
        }

        async function rereadRecipe(ed) {
            ed.busy = true;
            refreshEditor(ed);
            try {
                const value = await api(recipeUrl(ed.id));
                if (!validRecipe(value.composition) || value.composition.id !== ed.id) throw new Error('The server sent an answer this page cannot read.');
                if (ed.unknown) {
                    adoptRecipe(ed, value.composition, true);
                    ed.message = { text: 'Read revision ' + ed.saved.revision + '. Changes still marked Unsaved were not stored.' };
                } else {
                    ed.conflict = value.composition;
                }
            } catch (error) {
                ed.message = { text: 'The saved recipe could not be read: ' + describeRecipe(error) + ' Your changes are kept.', error: true, keep: true };
            } finally {
                ed.busy = false;
            }
            if (!recipeMounted(ed)) { paintRow(ed.id); return; }
            renderEditor(ed);
            (ed.conflictKnown ? ed.ui.review : ed.ui.status).focus();
        }

        function saveRecipe(ed) {
            if (ed.busy || ed.unknown || ed.conflictKnown || !editable(ed.saved)) return;
            ed.confirmReset = false;
            const errors = draftErrors(ed);
            ed.errors = errors;
            const keys = Object.keys(errors);
            if (keys.length) {
                ed.message = { text: 'Nothing was saved. Fix the marked ' + (keys.length === 1 ? 'value' : 'values') + ' first.', error: true, keep: true };
                refreshEditor(ed);
                const first = ed.ui.form.querySelector('[aria-invalid="true"]') || ed.ui.fields.steps?.error;
                (first || ed.ui.status).focus();
                return;
            }
            const set = {};
            const clear = [];
            dirtyNames(ed).forEach((name) => {
                const entry = ed.draft[name];
                if (entry.mode === 'default') { clear.push(name); return; }
                set[name] = name === 'steps' ? wireSteps(entry.value) : name === 'enabled' ? entry.value : entry.value.trim();
            });
            // Nothing changed is sent only to store a stale_base override again on the current stock recipe.
            if (!Object.keys(set).length && !clear.length && !restampable(ed.saved)) return;
            writeRecipe(ed, 'PUT', recipeUrl(ed.id), { expected_revision: ed.saved.revision, set, clear }, Object.keys(set));
        }

        /** Sends one revision-checked write; the editor shows only what the server answers. */
        async function writeRecipe(ed, method, url, body, sentSet) {
            ed.busy = true;
            ed.message = { text: method === 'PUT' ? 'Saving…' : 'Resetting…', keep: true };
            refreshEditor(ed);
            let focus = 'status';
            try {
                const value = await api(url, method, body, RECIPE_MARKER);
                if (!validRecipe(value.composition) || value.composition.id !== ed.id) {
                    throw Object.assign(new Error('The server sent an answer this page cannot read.'), { unknown: true });
                }
                adoptRecipe(ed, value.composition, false);
                ed.confirmReset = false;
                const folded = sentSet.filter((name) => !storedOf(ed.saved, name).has);
                ed.message = {
                    text: (method === 'PUT' ? (value.changed === false ? 'Nothing changed; the saved recipe already matched.' : 'Saved.') : 'Back to the stock recipe.')
                        + ' Revision ' + ed.saved.revision + '.'
                        + (folded.length ? ' A value equal to the stock recipe is kept as Stock, not as an override.' : '')
                        + (ed.saved.included ? '' : ' The recipe is not offered to the game.'),
                };
            } catch (error) {
                ed.confirmReset = false;
                const returned = error.body && validRecipe(error.body.composition) && error.body.composition.id === ed.id ? error.body.composition : null;
                if (error.status === 409 && error.code === 'stale_revision') {
                    ed.conflictKnown = true;
                    ed.conflict = returned;
                    ed.message = { text: 'Not saved: this recipe changed elsewhere.', error: true, keep: true };
                    focus = 'review';
                } else if (error.status === 409 && error.code === 'invalid_override' && returned && returned.revision !== ed.saved.revision) {
                    // Refused on a newer row than this page read: review that first, as for a stale revision.
                    ed.conflictKnown = true;
                    ed.conflict = returned;
                    ed.message = { text: 'Not saved: this recipe changed elsewhere, and the server refused the merged recipe.', error: true, keep: true };
                    focus = 'review';
                } else if (error.status === 409 && error.code === 'invalid_override') {
                    const detail = typeof error.body?.detail === 'string' ? error.body.detail : '';
                    const field = detail === 'invalid_label' ? 'label' : STEP_DETAILS.includes(detail) ? 'steps' : null;
                    const text = detail ? problemText(detail) : 'The server refused the merged recipe.';
                    if (field && ed.draft[field]?.mode === 'override') { ed.errors[field] = text; focus = field; }
                    ed.message = { text: 'Not saved: ' + text + ' Your changes are kept.', error: true, keep: true };
                } else if (error.status === 409 && error.code === 'revision_exhausted') {
                    ed.message = { text: 'Not saved: this recipe has used every revision number, so this server cannot store another change to it.', error: true, keep: true };
                } else if (error.unknown) {
                    ed.unknown = true;
                    ed.message = { text: 'Outcome unknown: ' + describeRecipe(error), error: true, keep: true };
                    focus = 'review';
                } else {
                    const text = error.status === 404 ? 'This recipe is no longer editable on this server. Reload the recipes.' : describeRecipe(error);
                    ed.message = { text: 'Not saved: ' + text + ' Your changes are kept.', error: true, keep: true };
                }
            } finally {
                ed.busy = false;
            }
            if (!recipeMounted(ed)) { paintRow(ed.id); return; }
            renderEditor(ed);
            if (focus === 'review') ed.ui.review.focus();
            else if (focus === 'label') ed.ui.fields.label.input.focus();
            else if (focus === 'steps') ed.ui.fields.steps.error.focus();
            else ed.ui.status.focus();
        }

        loadButton.addEventListener('click', loadRecipes);
        listHost.addEventListener('click', (event) => {
            const toggle = event.target.closest('[data-ac-recipe-open]');
            if (!toggle) return;
            const id = toggle.dataset.acRecipeOpen;
            if (openId === id) closeEditor(); else openEditor(id);
        });
        window.addEventListener('beforeunload', (event) => {
            if (Array.from(recipes.values()).some((ed) => isDirty(ed) || ed.busy)) { event.preventDefault(); event.returnValue = ''; }
        });
    })();

    // Rows show each projection's saved label and state, even before its Details are opened.
    root.querySelectorAll('template[data-ac-detail]').forEach((source) => {
        const section = source.content.querySelector('[data-ac-meta]');
        if (!section) return;
        let saved = null;
        try { saved = JSON.parse(section.dataset.acMeta || 'null'); } catch { saved = null; }
        if (validProjection(saved)) syncRow(source.dataset.acDetail, saved);
    });
    applyFilters();
})();
