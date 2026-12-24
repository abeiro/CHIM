/**
 * A plugin's settings form for its own page: the plugin's page is where its settings change.
 *
 * Any element with data-chim-settings and data-api-base (the page's api_base, ".../api/v1/plugin/<id>/") becomes a form
 * of the settings the plugin's plugin.json declares. It reads them from GET /api/v1/plugins/<id> and saves the
 * changed ones with PATCH /api/v1/plugins/<id>/settings, the same routes "bin/plugins.php settings" uses.
 * Plain script with no chim page code, so Twig pages and a web folder's own pages can both load it.
 * The Server Plugins page mounts the same form in each card with window.ChimPluginSettings.mount(element) when its
 * Settings section first opens; data-chim-settings-inline leaves out the form's own Settings heading there.
 */
(() => {
    'use strict';
    // Standalone plugin pages load only this script. Resolve the shared kit beside it, including on subpath installs.
    const source = document.currentScript.src;
    const styleLink = document.createElement('link');
    styleLink.rel = 'stylesheet';
    styleLink.href = new URL('settings-controls.css', source);
    document.head.append(styleLink);

    const STYLE = '.chim-settings{margin:16px 0;padding:12px;border:1px solid rgba(128,128,128,.4);border-radius:6px}'
        + '.chim-settings h2{margin:0 0 8px;font-size:1.05em}.chim-settings-row{display:grid;gap:2px;margin:0 0 10px}'
        + '.chim-settings-row label{font-weight:600}.chim-settings-row input[type=checkbox]{justify-self:start;width:auto;flex:none}.chim-settings-row small{opacity:.75}'
        + '.chim-settings input:not([type=checkbox]),.chim-settings select,.chim-settings textarea{box-sizing:border-box;width:100%;max-width:480px;padding:5px 7px;font:inherit}'
        + '.chim-settings-actions{display:flex;flex-wrap:wrap;align-items:center;gap:10px}.chim-settings-status[data-error]{color:#e86a5a}';

    // The connector list in the plugin answer that each connector setting type picks from.
    const CONNECTOR_KINDS = {llm_connector: 'llm', decision_connector: 'decision', tts_connector: 'tts', stt_connector: 'stt', vision_connector: 'vision'};

    // Builds the input of one setting from its declaration and current value.
    const inputFor = (name, setting, connectors) => {
        let input;
        let choices = null;
        if (setting.type === 'enum') {
            choices = (setting.options || []).map(option => ({value: option, label: option}));
        } else if (CONNECTOR_KINDS[setting.type]) {
            // 0 uses the Global connector; the others are the connectors chim lists for that kind.
            const rows = connectors[CONNECTOR_KINDS[setting.type]] || [];
            choices = [{value: 0, label: 'Global default'}].concat(rows.map(row => ({value: row.id, label: row.label || ('#' + row.id)})));
        }
        if (choices) {
            input = document.createElement('select');
            for (const choice of choices) input.append(new Option(choice.label, String(choice.value), false, String(choice.value) === String(setting.value)));
        } else if (setting.type === 'boolean') {
            input = document.createElement('input');
            input.type = 'checkbox';
            input.checked = setting.value === true;
        } else if (setting.type === 'secret') {
            // A secret is write-only. The server only says whether one is saved, never its value.
            input = document.createElement('input');
            input.type = 'password';
            input.autocomplete = 'new-password';
            input.placeholder = setting.is_set ? 'Saved. Type a new value to replace it.' : 'Not set';
        } else if (setting.type === 'text') {
            input = document.createElement('textarea');
            input.rows = 3;
            input.value = setting.value ?? '';
        } else {
            input = document.createElement('input');
            input.type = setting.type === 'integer' || setting.type === 'number' ? 'number' : 'text';
            if (setting.type === 'number') input.step = 'any';
            if (typeof setting.min === 'number') input.min = String(setting.min);
            if (typeof setting.max === 'number') input.max = String(setting.max);
            input.value = setting.value ?? '';
        }
        input.name = name;
        return input;
    };

    // Reads an input back as the declared type; undefined when a number field does not hold a number.
    const valueOf = (input, setting) => {
        if (setting.type === 'boolean') return input.checked;
        if (setting.type === 'integer' || setting.type === 'number' || CONNECTOR_KINDS[setting.type]) {
            const number = Number(input.value);
            if (input.value.trim() === '' || !Number.isFinite(number) || (setting.type !== 'number' && !Number.isInteger(number))
                || (typeof setting.min === 'number' && number < setting.min) || (typeof setting.max === 'number' && number > setting.max)) return undefined;
            return number;
        }
        return input.value;
    };

    // Fills one container: the form, then a Save button that sends only the changed settings.
    const mount = async root => {
        const match = /^(.*)\/plugin\/([^/]+)\/?$/.exec(root.dataset.apiBase || '');
        if (!match) return;
        const url = match[1] + '/plugins/' + encodeURIComponent(decodeURIComponent(match[2]));
        const status = document.createElement('span');
        status.className = 'chim-settings-status';
        status.setAttribute('role', 'status');
        root.classList.add('chim-settings');
        root.replaceChildren(status);
        status.textContent = 'Loading settings…';
        let data;
        try {
            if (!window.ChimSettingControls) await import(new URL('settings-controls.js', source));
            const response = await fetch(url, {headers: {Accept: 'application/json'}});
            data = await response.json();
            if (!response.ok) throw new Error(data?.error || 'The settings could not be read.');
        } catch (error) {
            status.dataset.error = '';
            status.textContent = error.message;
            return;
        }
        const settings = data.plugin?.settings || {};
        const names = Object.keys(settings);
        const heading = document.createElement('h2');
        heading.textContent = 'Settings';
        if (!names.length) {
            status.textContent = 'This plugin has no settings.';
            root.replaceChildren(heading, status);
            return;
        }
        const form = document.createElement('form');
        const fields = {};
        for (const name of names) {
            const setting = settings[name];
            const row = document.createElement('div');
            row.className = 'chim-settings-row';
            const input = inputFor(name, setting, data.connectors || {});
            // The plugin id keeps ids unique when several plugins' forms share one page.
            input.id = 'chim-setting-' + match[2] + '-' + name;
            const label = document.createElement('label');
            label.htmlFor = input.id;
            label.textContent = setting.label || name;
            row.append(label, input);
            if (setting.description) {
                const help = document.createElement('small');
                help.textContent = setting.description;
                row.append(help);
            }
            fields[name] = {input, setting, saved: valueOf(input, setting)};
            if (setting.type === 'secret') {
                // An empty secret field keeps the saved value; this box clears it instead.
                const clear = document.createElement('label');
                clear.style.fontWeight = 'normal';
                const box = document.createElement('input');
                box.type = 'checkbox';
                box.disabled = !setting.is_set;
                clear.append(box, ' Clear the saved value');
                row.append(clear);
                fields[name].clear = box;
            }
            const title = label.textContent;
            ChimSettingControls.enhance(input, {key:name, label:title, choice:setting.type === 'enum'});
            // Secrets stay write-only. The explicit Clear checkbox remains the only way to erase one.
            if (setting.type !== 'secret') {
                row.append(ChimSettingControls.reset(input,title,setting.default,() => valueOf(input,setting) !== setting.default));
            }
            form.append(row);
        }
        const save = document.createElement('button');
        save.type = 'submit';
        save.className = 'btn-save';
        save.textContent = 'Save settings';
        const actions = document.createElement('div');
        actions.className = 'chim-settings-actions';
        status.textContent = '';
        actions.append(save, status);
        form.append(actions);
        form.addEventListener('submit', async event => {
            event.preventDefault();
            const changed = {};
            for (const [name, field] of Object.entries(fields)) {
                const value = valueOf(field.input, field.setting);
                if (value === undefined) {
                    status.dataset.error = '';
                    const range = field.setting.type === 'integer' || field.setting.type === 'number'
                        ? (typeof field.setting.min === 'number' ? ' from ' + field.setting.min : '') + (typeof field.setting.max === 'number' ? ' up to ' + field.setting.max : '') : '';
                    status.textContent = (field.setting.label || name) + ' must be a number' + range + '.';
                    field.input.focus();
                    return;
                }
                if (field.setting.type === 'secret') {
                    if (value !== '') changed[name] = value;
                    else if (field.clear.checked) changed[name] = '';
                    continue;
                }
                if (value !== field.saved) changed[name] = value;
            }
            delete status.dataset.error;
            if (!Object.keys(changed).length) { status.textContent = 'Nothing changed.'; return; }
            save.disabled = true;
            status.textContent = 'Saving…';
            try {
                const response = await fetch(url + '/settings', {method: 'PATCH', headers: {'Content-Type': 'application/json', Accept: 'application/json', 'X-Chim-Request': 'plugins'}, body: JSON.stringify(changed)});
                const answer = await response.json().catch(() => null);
                if (!response.ok) throw new Error(answer?.error || 'The settings were not saved.');
                for (const name of Object.keys(changed)) {
                    const field = fields[name];
                    field.saved = changed[name];
                    if (field.setting.type === 'secret') {
                        // The typed secret leaves the page once it is saved.
                        field.input.value = '';
                        field.setting.is_set = changed[name] !== '';
                        field.input.placeholder = field.setting.is_set ? 'Saved. Type a new value to replace it.' : 'Not set';
                        field.clear.checked = false;
                        field.clear.disabled = !field.setting.is_set;
                    }
                }
                status.textContent = 'Saved.';
            } catch (error) {
                status.dataset.error = '';
                status.textContent = error.message;
            } finally {
                save.disabled = false;
            }
        });
        if (root.hasAttribute('data-chim-settings-inline')) root.replaceChildren(form);
        else root.replaceChildren(heading, form);
    };

    if (!document.getElementById('chim-settings-style')) {
        const style = document.createElement('style');
        style.id = 'chim-settings-style';
        style.textContent = STYLE;
        document.head.append(style);
    }
    window.ChimPluginSettings = {mount};
    for (const root of document.querySelectorAll('[data-chim-settings]')) mount(root);
})();
