// Saved music services share one global selection. Testing a record never changes the selection.
(async () => {
    'use strict';
    const root = document.querySelector('.connectors-musiccfg');
    if (!root) return;
    const find = selector => root.querySelector(selector);
    const form = find('[data-music-editor]');
    const fields = form.elements;
    const models = JSON.parse(form.dataset.models);
    const list = find('#connector-list');
    const status = find('[data-music-status]');
    const test = find('[data-test]');
    const remove = find('[data-delete]');
    const params = new URLSearchParams(location.search);
    const query = params.get('q') || '';
    const offset = Math.max(0, Number.parseInt(params.get('offset'), 10) || 0);
    const page = values => root.dataset.uiBase + '/configuration?' + new URLSearchParams({tab:'musiccfg', q:query, offset, ...values});
    const api = root.dataset.apiBase;
    const path = '/music-connector';
    let pending = false;
    let dirty = false;
    let audioUrl = '';
    const link = (text, href, className = '') => {
        const a = document.createElement('a');
        a.textContent = text;
        a.href = href;
        a.className = className;
        return a;
    };
    const request = async (route, method = 'GET', values) => {
        const response = await fetch(api + route, {
            method, cache:'no-store', headers:{Accept:'application/json','Content-Type':'application/json'},
            body:values ? JSON.stringify(values) : undefined,
        });
        if (response.status === 204) return {};
        const data = await response.json();
        if (!response.ok) throw new Error(data.error || 'Could not complete the music connector request.');
        return data;
    };
    const serviceFields = model => {
        const driver = fields.driver.value;
        find('label[for="music-service"]').dataset.musicIcon = driver;
        const local = driver === 'ace';
        fields.model.replaceChildren(...models[driver].map(id => new Option(id === 'server-default' ? 'Server default' : id,id)));
        if (models[driver].includes(model)) fields.model.value = model;
        fields.model.disabled = models[driver].length === 1;
        fields.url.disabled = !local;
        find('[data-origin]').hidden = !local;
        fields.duration.disabled = driver === 'minimax';
        fields.duration.hidden = fields.duration.disabled;
        fields.duration.max = driver === 'eleven' ? '120' : '180';
        find('[data-duration]').textContent = fields.duration.disabled ? 'MiniMax chooses the length.' : '10–' + fields.duration.max + ' seconds';
        find('[data-key]').textContent = {eleven:'ElevenLabs',suno:'SunoAPI.org',minimax:'fal.ai',ace:'ACE-Step · optional for anonymous servers'}[driver];
    };
    const refresh = () => {
        find('[data-conversion]').hidden = fields.conversion.value !== 'eleven';
        test.disabled = pending || dirty;
        remove.disabled = pending;
        form.querySelector('[type=submit]').disabled = pending;
    };
    window.addEventListener('beforeunload', event => {
        if (dirty || pending) { event.preventDefault(); event.returnValue = ''; }
    });
    try {
        const [rows, selection] = await Promise.all([
            request(path + '?' + new URLSearchParams({limit:50,offset,q:query})),
            request('/config/music.connector_id'),
        ]);
        const active = selection.item.value;
        const id = params.get('new') === '1' ? 0 : Number(params.get('record') || rows.items[0]?.id || 0);
        const selected = active ? (rows.items.find(row => row.id === active) || (await request(path + '/' + active)).item) : null;
        if (selected) find('[data-active-summary]').dataset.musicIcon = selected.driver;
        find('[data-active-summary]').replaceChildren(selected ? 'In use · ' + selected.service + ' · ' : 'Music off · ',
            link('Change in Global Settings',root.dataset.uiBase + '/configuration?tab=settings&settings_tab=global-connectors'));
        list.replaceChildren();
        for (const row of rows.items) {
            const card = document.createElement('div');
            card.className = 'conn-card' + (row.id === id ? ' active' : '');
            const sub = document.createElement('div');
            sub.className = 'conn-sub';
            sub.textContent = [row.label !== row.service ? row.label : '', row.model].filter(Boolean).join(' · ');
            const state = document.createElement('div');
            state.className = 'conn-sub music-key-status';
            state.dataset.status = row.key_status.startsWith('Check') ? 'missing' : row.key_status === 'Global key linked' ? 'linked' : 'local';
            state.textContent = row.key_status;
            const name = link(row.service,page({record:row.id}),'conn-link conn-name');
            name.dataset.musicIcon = row.driver;
            if (row.id === id) name.setAttribute('aria-current','page');
            card.append(name,sub,state);
            list.append(card);
        }
        if (!rows.items.length) list.textContent = query ? 'No matching music connectors.' : 'No music connectors saved.';
        const foot = find('[data-list-foot]');
        if (offset) foot.append(link('Previous',page({offset:Math.max(0,offset-50)})), ' ');
        if (offset + rows.items.length < rows.total) foot.append(link('Next',page({offset:offset+50})));
        const current = id ? (await request(path + '/' + id)).item : null;
        if (current) {
            for (const key of ['label','driver','url','style','conversion','duration']) {
                if (current[key] !== null) fields[key].value = current[key];
            }
        }
        serviceFields(current?.model);
        if (current) find('[data-key]').textContent += ' · ' + current.key_status;
        form.hidden = false;
        form.querySelector('[type=submit]').textContent = id ? 'Save' : 'Create';
        remove.hidden = !id || id === active;
        find('[data-audition]').hidden = !id;
        find('[data-preview-voice]').hidden = current?.conversion !== 'eleven';
        fields.driver.addEventListener('change', () => serviceFields());
        form.addEventListener('input', () => {
            dirty = true;
            status.textContent = 'Save changes before testing.';
            refresh();
        });
        refresh();
        // Keep the draft after any failed write. Destructive actions require a separate confirmation.
        const save = async deleting => {
            if (pending || (deleting && !confirm('Delete this saved music connector?'))) return;
            pending = true;
            refresh();
            const values = {
                label:fields.label.value.trim(), driver:fields.driver.value, model:fields.model.value,
                style:fields.style.value.trim(), conversion:fields.conversion.value,
                url:fields.url.disabled ? null : fields.url.value.trim().replace(/\/+$/, ''),
                duration:fields.duration.disabled ? null : fields.duration.valueAsNumber,
            };
            try {
                const result = await request(path + (id ? '/' + id : ''),deleting ? 'DELETE' : id ? 'PATCH' : 'POST',deleting ? undefined : values);
                dirty = false;
                pending = false;
                location.assign(deleting ? page({offset:0}) : page({record:result.item.id}));
            } catch (error) {
                pending = false;
                status.textContent = error.message;
                refresh();
            }
        };
        form.addEventListener('submit', event => { event.preventDefault(); save(false); });
        remove.addEventListener('click', () => save(true));
        test.addEventListener('click', async () => {
            if (pending || dirty || !id) return;
            const voice = current.conversion === 'eleven' ? find('#music-voice').value.trim() : '';
            if (current.conversion === 'eleven' && !/^[A-Za-z0-9_-]{1,128}$/.test(voice)) {
                status.textContent = 'Enter an authorised ElevenLabs voice ID to test conversion.';
                return;
            }
            pending = true;
            refresh();
            const audio = find('audio');
            audio.pause();
            audio.hidden = true;
            if (audioUrl) URL.revokeObjectURL(audioUrl);
            status.textContent = 'Generating a sample with the saved connector…';
            try {
                const response = await fetch(api.replace(/\/edit$/, '') + '/music/connector-test', {
                    method:'POST', headers:{'Content-Type':'application/json','X-Chim-Request':'music-test'},
                    body:JSON.stringify({connector_id:id,voice_id:voice}),
                });
                if (!response.ok || !response.headers.get('Content-Type')?.startsWith('audio/wav')) {
                    throw new Error('Sample unavailable. Check global keys, the saved options, voice ID, cooldown and daily limit.');
                }
                audioUrl = URL.createObjectURL(await response.blob());
                audio.src = audioUrl;
                audio.hidden = false;
                status.textContent = 'Sample ready. Press play to listen.';
            } catch (error) {
                status.textContent = error.message;
            } finally {
                pending = false;
                refresh();
            }
        });
    } catch (error) {
        status.textContent = error.message;
    } finally {
        list.setAttribute('aria-busy','false');
    }
})();
