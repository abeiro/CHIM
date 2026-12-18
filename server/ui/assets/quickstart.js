/** Quickstart keeps drafts on this page and writes only on Save or an explicit first-run dismissal. */
(() => {
    'use strict';
    const root = document.querySelector('.qs');
    const find = selector => root.querySelector(selector);
    const key = find('#qs-key'), model = find('#qs-model'), speech = find('[data-speech]');
    const buttons = [...root.querySelectorAll('[data-provider]')];
    let selected = buttons[0], source = null, busy = false, selection = 0, microphone, stopTimer;
    const provider = () => selected.dataset.provider;
    const name = () => selected.querySelector('strong').textContent;
    const micState = find('[data-mic-state]');
    const stopMic = () => {
        if (microphone) {
            micState.textContent = 'Mic untested';
            find('[data-mic-result]').textContent = '';
        }
        clearTimeout(stopTimer);
        microphone?.getTracks().forEach(track => track.stop());
        microphone = null;
    };
    window.addEventListener('pagehide', () => {
        stopMic();
        key.value = '';
    });

    // Only explicit model requests and the final save receive a key.
    async function send(action) {
        const body = {action, provider:provider()};
        if (['models','test','apply'].includes(action)) {
            Object.assign(body, {model:find('[data-custom]').hidden ? '' : model.value.trim(), source, speech:speech.checked,
                turbo:provider() === 'nanogpt' && find('[data-turbo]').checked});
        }
        if (source === 'missing' && key.value.trim() && ['test','models','apply'].includes(action)) body.secret = key.value.trim();
        const response = await fetch(root.dataset.apiBase + '/quickstart', {
            method:'POST', headers:{'Content-Type':'application/json','X-Chim-Request':'quickstart'},
            body:JSON.stringify(body)
        });
        const data = await response.json();
        if (!response.ok) throw new Error(data.error || 'Check your settings and try again.');
        return data;
    }

    // A saved key does not prove the selected model can answer. Only a dialogue test can do that.
    let dialogueStatus = '';
    function updateChecks(test = dialogueStatus) {
        dialogueStatus = test;
        const ai = find('[data-ai]');
        const needsKey = source === 'missing' && !key.value.trim();
        const needsModel = !find('[data-custom]').hidden && !model.value.trim();
        ai.textContent = test || (!source ? 'Checking AI…' : needsKey ? 'AI key needed' : needsModel ? 'Choose a model'
            : source === 'local' ? 'Local model selected' : source === 'missing' ? 'AI key entered' : 'AI key found');
        ai.classList.toggle('qs-online', test ? test === 'Dialogue tested' : !!source && !needsKey && !needsModel);
        for (const [selector, service, label] of [['[data-voice]', 'tts', 'Voices'], ['[data-listen]', 'stt', 'Speech recognition']]) {
            const check = find(selector);
            const state = find('[data-' + service + ']').textContent;
            check.hidden = !speech.checked;
            check.textContent = label + ' ' + state.toLowerCase();
            check.classList.toggle('qs-online', state === 'Online');
        }
    }

    // Manual choices bypass the provider preset and keep the local single-model flow.
    function showModels() {
        const custom = provider() === 'local' || find('[data-single]').checked;
        find('[data-custom]').hidden = !custom;
        find('[data-details]').hidden = custom;
        updateChecks('');
        root.querySelectorAll('[data-defaults]').forEach(list => {
            list.hidden = custom || list.dataset.defaults !== provider();
        });
        find('[data-test-result]').textContent = '';
    }
    find('[data-single]').onchange = showModels;

    // Switching providers clears private input and invalidates any earlier key lookup.
    function choose(button) {
        const id = ++selection;
        selected = button;
        buttons.forEach(item => item.setAttribute('aria-pressed', String(item === button)));
        key.value = model.value = '';
        find('[data-turbo]').checked = false;
        find('#qs-models').replaceChildren();
        find('[data-error]').textContent = find('[data-test-result]').textContent = '';
        source = null;
        const router = provider() === 'openrouter', local = provider() === 'local';
        find('[data-heading]').textContent = 'Connect ' + name();
        find('[data-cloud]').hidden = local;
        find('[data-local]').hidden = !local;
        find('[data-override]').hidden = router || local;
        find('[data-single]').checked = false;
        find('[data-details]').open = false;
        showModels();
        find('[data-nano]').hidden = provider() !== 'nanogpt';
        find('[data-race]').hidden = !router;
        find('[data-cost]').textContent = local ? 'One short local request.' : 'One short request. Charges may apply.';
        find('[data-entry]').hidden = true;
        if (local) { source = 'local'; updateChecks(); return; }
        key.placeholder = 'Paste your ' + name() + ' key';
        const note = find('[data-key-note]');
        note.textContent = 'Checking DwemerDistro…';
        note.classList.remove('qs-connected');
        send('status').then(data => {
            if (selection !== id) return;
            source = data.source;
            updateChecks();
            find('[data-entry]').hidden = source !== 'missing';
            note.classList.toggle('qs-connected', source !== 'missing');
            note.textContent = source === 'distro' ? 'Using your DwemerDistro API key'
                : source === 'saved' ? 'Using your saved CHIM key'
                : 'No matching key in DwemerDistro. Add one there and reload, or save a key here for CHIM only.';
        }).catch(error => {
            if (selection !== id) return;
            updateChecks('AI check failed');
            note.textContent = error.message || 'Could not check DwemerDistro. Reload to retry.';
        });
    }
    buttons.forEach(button => button.onclick = () => { if (selected !== button) choose(button); });
    find('[data-turbo]').onchange = event => find('[data-race]').hidden = !event.target.checked;
    for (const input of [key, model]) input.oninput = () => {
        find('[data-test-result]').textContent = find('[data-error]').textContent = '';
        updateChecks('');
        if (input === key) find('#qs-models').replaceChildren();
    };

    // Keep a test or save bound to the provider shown when it began.
    async function run(action) {
        if (busy) return;
        const status = find(action === 'skip' || action === 'apply' ? '[data-error]' : '[data-test-result]');
        if (action !== 'skip') {
            if (!source) { find('[data-test-result]').textContent = 'Wait for the key check or reload Quickstart.'; return; }
            if (source === 'missing' && !key.value.trim()) {
                key.focus(); find('[data-test-result]').textContent = 'Enter an API key.'; return;
            }
            if (action !== 'models' && !find('[data-custom]').hidden && !model.value.trim()) {
                model.focus(); find('[data-test-result]').textContent = 'Enter a model ID.'; return;
            }
        }
        stopMic();
        busy = true;
        const controls = root.querySelectorAll('button, input');
        controls.forEach(control => control.disabled = true);
        status.textContent = {test:'Waiting for a reply…', models:'Loading models…', apply:'Saving settings…', skip:'Opening Home…'}[action];
        try {
            const data = await send(action);
            status.textContent = '';
            if (action === 'skip') {
                location.assign(root.dataset.home);
            } else if (action === 'models') {
                find('#qs-models').replaceChildren(...data.models.map(id => new Option(id,id)));
                if (data.models.length === 1) model.value = data.models[0];
                updateChecks('');
                status.textContent = data.models.length ? 'Models loaded. Choose one in the field above.' : 'No models listed. Enter an ID manually.';
            } else if (action === 'test') {
                updateChecks('Dialogue tested');
                status.textContent = 'The model returned a valid dialogue sample.';
            } else {
                key.value = '';
                find('[data-summary]').textContent = 'Standard mode now uses ' + data.model + '.'
                    + (data.decisions ? ' Decisions use the decision model.' : ' Decisions are off.');
                find('[data-setup]').hidden = find('[data-skip]').hidden = true;
                find('[data-done]').hidden = false;
                find('[data-done] h2').focus();
            }
        } catch (error) {
            if (action === 'test') updateChecks('Dialogue test failed');
            status.textContent = error.message || 'Check your connection and saved settings.';
        } finally {
            busy = false;
            controls.forEach(control => control.disabled = false);
        }
    }
    find('[data-models]').onclick = () => run('models');
    find('[data-test]').onclick = () => run('test');
    find('[data-save]').onclick = () => run('apply');
    find('[data-skip]').onclick = () => run('skip');
    speech.onchange = () => {
        updateChecks();
        find('[data-audio]').hidden = !speech.checked;
        find('[data-keep]').hidden = speech.checked;
    };

    // Check the browser's input level locally. No recording leaves the device.
    find('[data-mic]').onclick = async () => {
        const result = find('[data-mic-result]');
        stopMic();
        try {
            const stream = await navigator.mediaDevices.getUserMedia({audio:true});
            if (document.hidden || busy || find('[data-setup]').hidden) {
                stream.getTracks().forEach(track => track.stop());
                return;
            }
            stopMic();
            microphone = stream;
            micState.classList.remove('qs-online');
            micState.textContent = 'Checking mic…';
            result.textContent = 'Speak now. Checking input for 3 seconds…';
            const context = new AudioContext(), analyser = context.createAnalyser();
            context.createMediaStreamSource(stream).connect(analyser);
            const samples = new Uint8Array(analyser.fftSize);
            let heard = false;
            const check = setInterval(() => {
                if (microphone !== stream || !stream.active) { clearInterval(check); context.close(); return; }
                analyser.getByteTimeDomainData(samples);
                heard ||= samples.some(value => Math.abs(value - 128) > 5);
            }, 60);
            stopTimer = setTimeout(() => {
                stopMic();
                micState.textContent = heard ? 'Mic signal detected' : 'No mic signal';
                micState.classList.toggle('qs-online', heard);
                result.textContent = heard ? 'Microphone signal detected. No audio was sent.' : 'No microphone signal detected.';
            }, 3000);
        } catch {
            stopMic();
            micState.textContent = 'Check microphone';
            micState.classList.remove('qs-online');
            result.textContent = 'Check microphone permission and your input device.';
        }
    };
    choose(selected);
    send('speech').then(data => {
        for (const service of ['tts','stt']) {
            const badge = find('[data-' + service + ']');
            badge.textContent = data[service] ? 'Online' : 'Unavailable';
            badge.classList.toggle('qs-online', data[service]);
        }
        if (data.tts && data.stt) find('[data-service-note]').textContent = 'Bind Push to Talk in Skyrim to use your microphone. You can also type in chat.';
    }).catch(() => {
        find('[data-tts]').textContent = find('[data-stt]').textContent = 'Unknown';
        find('[data-service-note]').textContent = 'Could not check speech services. Check DwemerDistro.';
    }).finally(() => updateChecks());
})();
