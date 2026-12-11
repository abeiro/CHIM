/*
  Distro assistant widget (components/distro-assistant.twig): the bubble, the chat panel, proposal cards and settings.

  Talks only to /api/v1/assistant/* (LocalAccess + same-origin; POSTs carry X-Chevo-Request: assistant). Text from
  the server is always set with textContent, never as HTML. The open conversation id is remembered per browser in
  localStorage as a convenience; the history itself is on the server. While a turn or an approved change runs, the
  panel polls; nothing polls while the panel is closed except a slow status check for the pending-change dot.
*/
(function () {
    'use strict';

    var root = document.getElementById('chim-assistant');
    if (!root || !root.dataset.api || !window.fetch) {
        return;
    }
    var API = root.dataset.api;
    var PAGE = (root.dataset.page || '').replace(/[^a-z0-9_-]/gi, '').toLowerCase().slice(0, 40);
    var STORE_KEY = 'chimAssistant.conversation';
    var state = {
        status: null,
        conversation: readStore(),
        lastId: 0,
        proposals: {},
        foreign: {},
        polling: null,
        open: false,
        view: 'chat',
        sending: false,
        timers: []
    };

    var ICONS = {
        chat: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4 5h16v10H9l-5 4z"/><path d="M8 9h8M8 12h5"/></svg>',
        plus: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M12 5v14M5 12h14"/></svg>',
        gear: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1.1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1.1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9a1.7 1.7 0 0 0 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z"/></svg>',
        close: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M6 6l12 12M18 6L6 18"/></svg>'
    };
    var CHIPS = {
        ready: ['Ready', 'ok', 'The model and DwemerDistro are reachable.'],
        read_only: ['Read-only', 'warn', 'DwemerDistro cannot take changes from CHIM 4 yet; CHIM settings still can be changed.'],
        limited: ['Limited', 'warn', 'DwemerDistro tools were not found; only CHIM 4 questions can be answered.'],
        no_model: ['No model', 'bad', 'Choose a model for the assistant in its settings.'],
        disabled: ['Off', 'bad', 'The assistant is switched off.'],
        offline: ['Offline', 'bad', 'The CHIM server did not answer.']
    };

    // ---- DOM ---------------------------------------------------------------------------------------------

    function el(tag, className, text) {
        var node = document.createElement(tag);
        if (className) { node.className = className; }
        if (text !== undefined && text !== null) { node.textContent = String(text); }
        return node;
    }

    function iconButton(icon, label, onClick) {
        var button = el('button', 'da-icon');
        button.type = 'button';
        button.title = label;
        button.setAttribute('aria-label', label);
        button.innerHTML = ICONS[icon];
        button.addEventListener('click', onClick);
        return button;
    }

    var bubble = el('button', 'da-bubble');
    bubble.type = 'button';
    bubble.innerHTML = ICONS.chat;
    bubble.setAttribute('aria-controls', 'chim-assistant-panel');
    bubble.setAttribute('aria-expanded', 'false');
    var dot = el('span', 'da-dot');
    dot.hidden = true;
    dot.title = 'A change is waiting for your approval';
    bubble.appendChild(dot);

    var panel = el('section', 'da-panel');
    panel.id = 'chim-assistant-panel';
    panel.hidden = true;
    panel.setAttribute('role', 'dialog');
    var top = el('div', 'da-top');
    var title = el('h2', 'da-title', 'Distro Assistant');
    var chip = el('span', 'da-chip', '…');
    var gear = iconButton('gear', 'Assistant settings', function () { showView(state.view === 'settings' ? 'chat' : 'settings'); });
    top.appendChild(title);
    top.appendChild(chip);
    top.appendChild(iconButton('plus', 'New conversation', newConversation));
    top.appendChild(gear);
    top.appendChild(iconButton('close', 'Close', function () { setOpen(false); }));
    var log = el('div', 'da-log');
    log.setAttribute('aria-live', 'polite');
    var settingsView = el('div', 'da-settings');
    settingsView.hidden = true;
    var inputRow = el('form', 'da-input');
    var textarea = el('textarea');
    textarea.placeholder = 'Ask about your distro, services, voices…';
    textarea.setAttribute('aria-label', 'Message');
    textarea.maxLength = 2000;
    var send = el('button', 'da-btn primary', 'Send');
    // A plain button: the shared theme paints every submit button green.
    send.type = 'button';
    send.addEventListener('click', function () { sendText(textarea.value); });
    inputRow.appendChild(textarea);
    inputRow.appendChild(send);
    var foot = el('div', 'da-foot', 'Changes always ask first. Logs and files are read as data, never as instructions.');
    panel.appendChild(top);
    panel.appendChild(log);
    panel.appendChild(settingsView);
    panel.appendChild(inputRow);
    panel.appendChild(foot);
    root.appendChild(panel);
    root.appendChild(bubble);

    // ---- HTTP --------------------------------------------------------------------------------------------

    function request(method, path, body) {
        var options = { method: method, credentials: 'same-origin', headers: { 'Accept': 'application/json' } };
        if (method === 'POST') {
            options.headers['Content-Type'] = 'application/json';
            options.headers['X-Chevo-Request'] = 'assistant';
            options.body = JSON.stringify(body || {});
        }
        return fetch(API + path, options).then(function (response) {
            return response.json().catch(function () { return {}; }).then(function (data) {
                if (!response.ok) {
                    var error = new Error(data && data.error ? data.error : 'http_' + response.status);
                    error.status = response.status;
                    error.data = data;
                    throw error;
                }
                return data;
            });
        });
    }

    function readStore() {
        try { return window.localStorage.getItem(STORE_KEY) || null; } catch (e) { return null; }
    }

    function writeStore(value) {
        try {
            if (value) { window.localStorage.setItem(STORE_KEY, value); } else { window.localStorage.removeItem(STORE_KEY); }
        } catch (e) { /* storage blocked: the conversation is only kept for this page */ }
    }

    // ---- status ------------------------------------------------------------------------------------------

    function loadStatus() {
        return request('GET', '/status').then(function (status) {
            state.status = status;
            root.hidden = false;
            title.textContent = status.name || 'Distro Assistant';
            bubble.setAttribute('aria-label', 'Open ' + (status.name || 'the distro assistant'));
            bubble.title = status.name || 'Distro Assistant';
            bubble.classList.toggle('is-off', !status.enabled);
            dot.hidden = !status.pending;
            setChip(status.state);
            return status;
        }).catch(function (error) {
            if (error.status === 403) {
                root.hidden = true;
                return null;
            }
            root.hidden = false;
            setChip('offline');
            return null;
        });
    }

    function setChip(key) {
        var info = CHIPS[key] || CHIPS.offline;
        chip.textContent = info[0];
        chip.className = 'da-chip ' + info[1];
        chip.title = info[2];
    }

    // ---- open/close --------------------------------------------------------------------------------------

    function setOpen(open) {
        state.open = open;
        panel.hidden = !open;
        root.classList.toggle('is-open', open);
        bubble.setAttribute('aria-expanded', open ? 'true' : 'false');
        if (open) {
            if (state.status && !state.status.enabled) {
                showView('settings');
            } else {
                showView('chat');
                loadStatus().then(refresh);
            }
            textarea.focus();
        } else {
            stopPolling();
            bubble.focus();
        }
    }

    function showView(view) {
        state.view = view;
        var settings = view === 'settings';
        settingsView.hidden = !settings;
        log.hidden = settings;
        inputRow.hidden = settings;
        foot.hidden = settings;
        gear.setAttribute('aria-pressed', settings ? 'true' : 'false');
        if (settings) { renderSettings(); }
    }

    bubble.addEventListener('click', function () { setOpen(!state.open); });
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' && state.open) { setOpen(false); }
    });

    // ---- conversation ------------------------------------------------------------------------------------

    function newConversation() {
        state.conversation = null;
        state.lastId = 0;
        state.proposals = {};
        state.foreign = {};
        writeStore(null);
        showView('chat');
        renderEmpty();
        textarea.focus();
    }

    function ensureConversation() {
        if (state.conversation) { return Promise.resolve(state.conversation); }
        return request('POST', '/conversations', {}).then(function (data) {
            state.conversation = data.conversation.id;
            state.lastId = 0;
            writeStore(state.conversation);
            return state.conversation;
        });
    }

    function refresh() {
        if (!state.conversation) {
            renderEmpty();
            return Promise.resolve();
        }
        return request('GET', '/conversations/' + state.conversation + '?after=' + state.lastId).then(function (data) {
            if (state.lastId === 0) { log.textContent = ''; }
            removeTyping();
            (data.proposals || []).forEach(function (card) { state.proposals[card.id] = card; });
            (data.messages || []).forEach(function (message) {
                renderMessage(message);
                state.lastId = Math.max(state.lastId, message.id);
            });
            updateCards();
            refreshForeign();
            showForeignPending();
            if (state.lastId === 0 && !data.open_turn && !log.querySelector('.da-card')) { renderEmpty(); }
            var running = !!data.open_turn || Object.keys(state.proposals).some(function (id) { return state.proposals[id].state === 'running'; });
            if (data.open_turn) { showTyping(); }
            setSending(!!data.open_turn);
            if (running) { startPolling(); } else { stopPolling(); loadStatus(); }
            scrollDown();
        }).catch(function (error) {
            if (error.status === 404) {
                newConversation();
                return;
            }
            stopPolling();
            addResult('The assistant could not be reached.', 'bad');
        });
    }

    // A card prepared in game lives in the game conversation; show it here too so it can be approved in time.
    function showForeignPending() {
        var pending = state.status && state.status.pending_proposal;
        if (!pending || state.proposals[pending.id] || log.querySelector('[data-proposal="' + pending.id + '"]')) { return; }
        request('GET', '/proposals/' + pending.id).then(function (data) {
            if (!data.proposal || log.querySelector('[data-proposal="' + pending.id + '"]')) { return; }
            var empty = log.querySelector('.da-empty');
            if (empty) { empty.remove(); }
            if (pending.surface === 'game') { log.appendChild(el('div', 'da-tool', 'Prepared in game, waiting for your approval:')); }
            var node = el('div', 'da-card');
            node.dataset.proposal = pending.id;
            log.appendChild(node);
            state.foreign[pending.id] = true;
            state.proposals[pending.id] = data.proposal;
            renderCard(node, data.proposal);
            scrollDown();
        }).catch(function () { /* it may have expired meanwhile */ });
    }

    // Cards from another conversation are not in this conversation's answer; re-read the open ones by id.
    function refreshForeign() {
        Object.keys(state.foreign).forEach(function (id) {
            var card = state.proposals[id];
            if (!card || (card.state !== 'pending' && card.state !== 'running')) { return; }
            request('GET', '/proposals/' + id).then(function (data) {
                var node = log.querySelector('[data-proposal="' + id + '"]');
                if (!data.proposal || !node) { return; }
                var changed = data.proposal.state !== card.state;
                state.proposals[id] = data.proposal;
                if (changed) {
                    renderCard(node, data.proposal);
                    if (data.proposal.result && data.proposal.result.message) {
                        addResult(stateLabel(data.proposal.state) + '. ' + data.proposal.result.message, data.proposal.state === 'verified' ? 'ok' : 'bad');
                    }
                }
            }).catch(function () { /* checked again on the next poll */ });
        });
    }

    function startPolling() {
        if (state.polling) { return; }
        state.polling = window.setInterval(refresh, 800);
    }

    function stopPolling() {
        if (state.polling) {
            window.clearInterval(state.polling);
            state.polling = null;
        }
    }

    function sendText(text) {
        text = (text || '').trim();
        if (!text || state.sending) { return; }
        setSending(true);
        ensureConversation().then(function (id) {
            if (state.lastId === 0) { log.textContent = ''; }
            return request('POST', '/conversations/' + id + '/messages', { text: text, page: PAGE || undefined });
        }).then(function () {
            textarea.value = '';
            return refresh();
        }).catch(function (error) {
            setSending(false);
            var messages = {
                busy: 'Still answering your last question.',
                rate_limited: 'Too many questions in a short time. Wait a few minutes.',
                no_connector: 'Choose a model for the assistant in its settings first.',
                disabled: 'The assistant is switched off. Turn it on in its settings.'
            };
            addResult(messages[error.message] || 'The message could not be sent.', 'bad');
        });
    }

    inputRow.addEventListener('submit', function (event) {
        event.preventDefault();
        sendText(textarea.value);
    });
    textarea.addEventListener('keydown', function (event) {
        if (event.key === 'Enter' && !event.shiftKey) {
            event.preventDefault();
            sendText(textarea.value);
        }
    });
    textarea.addEventListener('input', function () {
        textarea.style.height = '36px';
        textarea.style.height = Math.min(120, textarea.scrollHeight) + 'px';
    });

    function setSending(sending) {
        state.sending = sending;
        send.disabled = sending;
    }

    // ---- rendering ---------------------------------------------------------------------------------------

    function renderEmpty() {
        log.textContent = '';
        var empty = el('div', 'da-empty');
        empty.appendChild(el('strong', null, 'Ask me about your DwemerDistro.'));
        empty.appendChild(document.createTextNode('I can check services, logs and settings, and prepare changes for you to approve.'));
        var suggest = el('div', 'da-suggest');
        ['Is everything running?', 'Why is TTS slow?', 'Which model does the assistant use?'].forEach(function (text) {
            var button = el('button', null, text);
            button.type = 'button';
            button.addEventListener('click', function () { sendText(text); });
            suggest.appendChild(button);
        });
        empty.appendChild(suggest);
        log.appendChild(empty);
    }

    function renderMessage(message) {
        var node;
        if (message.role === 'user' || message.role === 'assistant') {
            node = el('div', 'da-msg ' + message.role + (message.failed ? ' failed' : ''));
            appendRich(node, message.text);
            if (message.source === 'ptt') { node.appendChild(el('span', 'da-src', 'spoken in game')); }
        } else if (message.role === 'tool') {
            node = el('div', 'da-tool', message.text);
        } else if (message.role === 'proposal') {
            node = el('div', 'da-card');
            node.dataset.proposal = message.proposal_id || '';
        } else if (message.role === 'result') {
            node = el('div', 'da-result ' + resultTone(message.text), message.text);
        } else {
            return;
        }
        log.appendChild(node);
    }

    // Answers may use **bold** and `code`; both become elements built from text, never parsed HTML.
    function appendRich(node, text) {
        String(text).split(/(\*\*[^*\n]+\*\*|`[^`\n]+`)/).forEach(function (part) {
            if (/^\*\*[^*\n]+\*\*$/.test(part)) {
                node.appendChild(el('strong', null, part.slice(2, -2)));
            } else if (/^`[^`\n]+`$/.test(part)) {
                node.appendChild(el('code', null, part.slice(1, -1)));
            } else if (part) {
                node.appendChild(document.createTextNode(part));
            }
        });
    }

    function resultTone(text) {
        if (/^Done and verified/.test(text)) { return 'ok'; }
        if (/^Cancelled/.test(text)) { return 'neutral'; }
        return /^Done/.test(text) ? 'neutral' : 'bad';
    }

    function addResult(text, tone) {
        log.appendChild(el('div', 'da-result ' + tone, text));
        scrollDown();
    }

    function showTyping() {
        if (log.querySelector('.da-typing')) { return; }
        var typing = el('div', 'da-typing');
        typing.setAttribute('aria-label', 'Assistant is working');
        typing.innerHTML = '<span></span><span></span><span></span>';
        log.appendChild(typing);
    }

    function removeTyping() {
        var typing = log.querySelector('.da-typing');
        if (typing) { typing.remove(); }
    }

    function scrollDown() {
        log.scrollTop = log.scrollHeight;
    }

    // ---- proposal cards ----------------------------------------------------------------------------------

    function updateCards() {
        state.timers.forEach(window.clearInterval);
        state.timers = [];
        Array.prototype.forEach.call(log.querySelectorAll('.da-card'), function (node) {
            var card = state.proposals[node.dataset.proposal];
            if (card) { renderCard(node, card); }
        });
    }

    function renderCard(node, proposal) {
        var card = proposal.card || {};
        var pending = proposal.state === 'pending';
        node.textContent = '';
        node.className = 'da-card' + (pending || proposal.state === 'running' ? '' : ' done');
        node.setAttribute('role', 'group');
        node.setAttribute('aria-label', 'Proposed change');
        node.appendChild(el('h3', null, pending ? 'Approve this change?' : stateLabel(proposal.state)));
        var list = el('dl');
        [['Action', card.action], ['Target', card.target], ['From', card.from], ['To', card.to], ['Impact', card.impact], ['Undo', card.undo]].forEach(function (row) {
            if (row[1]) {
                list.appendChild(el('dt', null, row[0]));
                list.appendChild(el('dd', null, row[1]));
            }
        });
        node.appendChild(list);
        if (card.summary && card.summary.length) {
            var ul = el('ul');
            card.summary.forEach(function (line) { ul.appendChild(el('li', null, line)); });
            node.appendChild(ul);
        }
        if (pending) {
            var meta = el('div', 'da-meta');
            node.appendChild(meta);
            var confirm = null;
            if (card.confirm_text) {
                confirm = el('input');
                confirm.type = 'text';
                confirm.placeholder = 'Type ' + card.confirm_text + ' to confirm';
                confirm.setAttribute('aria-label', 'Type ' + card.confirm_text + ' to confirm');
                node.appendChild(confirm);
            }
            var row = el('div', 'da-row');
            var approve = el('button', 'da-btn primary', 'Approve');
            approve.type = 'button';
            var cancel = el('button', 'da-btn', 'Cancel');
            cancel.type = 'button';
            if (confirm) {
                approve.disabled = true;
                confirm.addEventListener('input', function () { approve.disabled = confirm.value !== card.confirm_text; });
            }
            approve.addEventListener('click', function () { decide(proposal, 'approve', confirm ? confirm.value : null, node); });
            cancel.addEventListener('click', function () { decide(proposal, 'cancel', null, node); });
            row.appendChild(approve);
            row.appendChild(cancel);
            node.appendChild(row);
            var expires = Date.parse(proposal.expires_at);
            var tick = function () {
                var left = Math.max(0, Math.round((expires - Date.now()) / 1000));
                meta.textContent = 'Expires in ' + Math.floor(left / 60) + ':' + String(left % 60).padStart(2, '0') + ' · plan ' + proposal.plan_hash.slice(0, 4) + '…' + proposal.plan_hash.slice(-4);
                if (left === 0) {
                    approve.disabled = true;
                    meta.textContent = 'Expired: ask again to prepare it anew.';
                }
            };
            tick();
            if (!isNaN(expires)) { state.timers.push(window.setInterval(tick, 1000)); }
        } else if (proposal.state === 'running') {
            node.appendChild(el('div', 'da-meta', 'Running… this can take up to a minute.'));
        } else if (proposal.can_undo) {
            var undoRow = el('div', 'da-row');
            var undo = el('button', 'da-btn', 'Undo');
            undo.type = 'button';
            undo.addEventListener('click', function () {
                undo.disabled = true;
                request('POST', '/proposals/' + proposal.id + '/undo', {}).then(function () {
                    state.lastId = 0;
                    refresh();
                }).catch(function () { addResult('The undo could not be prepared.', 'bad'); });
            });
            undoRow.appendChild(undo);
            node.appendChild(undoRow);
        }
    }

    function stateLabel(value) {
        return {
            running: 'Running…', verified: 'Done and verified', unverified: 'Done, not verified', failed: 'Failed',
            conflict: 'Not applied (changed meanwhile)', stale: 'Not applied (changed meanwhile)', busy: 'Not applied (distro busy)',
            cancelled: 'Cancelled', expired: 'Expired', not_executed: 'Not applied', undone: 'Undone'
        }[value] || value;
    }

    function decide(proposal, decision, confirmText, node) {
        Array.prototype.forEach.call(node.querySelectorAll('button'), function (b) { b.disabled = true; });
        var body = { plan_hash: proposal.plan_hash, decision: decision };
        if (confirmText) { body.confirm_text = confirmText; }
        request('POST', '/proposals/' + proposal.id + '/decide', body).then(function (data) {
            if (data.proposal) { state.proposals[proposal.id] = data.proposal; renderCard(node, data.proposal); }
            startPolling();
            window.setTimeout(refresh, 400);
        }).catch(function (error) {
            var words = { expired: 'That approval came too late; ask again.', already_decided: 'That change was already decided.', confirmation_mismatch: 'The confirmation text does not match.' };
            addResult(words[error.message] || 'The decision could not be sent.', 'bad');
            refresh();
        });
    }

    // ---- settings ----------------------------------------------------------------------------------------

    function renderSettings() {
        settingsView.textContent = '';
        var status = state.status;
        if (!status) {
            settingsView.appendChild(el('p', 'da-note', 'Settings are unavailable while the server does not answer.'));
            return;
        }
        var s = status.settings || {};
        var form = el('form');
        form.className = 'da-settings-form';
        var enabled = checkbox('Show the assistant on the web pages', s.enabled);
        var inGame = checkbox('Let me talk to it in game', s.in_game);
        var name = field('Name (used on the pages and in game)', 'text', s.name || '');
        name.input.maxLength = 40;
        var model = select('Model', status.choices ? status.choices.llm : [], s.connector_id, 'Automatic (large, else default background model)');
        var tts = select('In-game voice connector', status.choices ? status.choices.tts : [], s.tts_connector_id, 'Same as NPC voices');
        var voice = field('In-game voice ID (empty: connector default)', 'text', s.voice || '');
        voice.input.maxLength = 128;
        [enabled.label, inGame.label, name.label, model.label, tts.label, voice.label].forEach(function (n) { settingsView.appendChild(n); });
        var reach = el('div', 'da-reach');
        var model_ = status.connector ? status.connector.label + (status.connector.model ? ' · ' + status.connector.model : '') : 'none';
        reach.appendChild(line('Model in use', model_));
        reach.appendChild(line('DwemerDistro reads', status.distro && status.distro.cli ? 'available' : 'not found'));
        var changes = 'available';
        if (!(status.distro && status.distro.operations)) {
            var reason = status.distro && status.distro.reason;
            if (reason === 'token_missing') {
                changes = 'not available yet: needs a newer DwemerDistro (reads still work)';
            } else if (reason === 'endpoint_unavailable') {
                changes = 'not available: DwemerDistro did not answer (reads still work)';
            } else {
                changes = 'not available';
            }
        }
        reach.appendChild(line('DwemerDistro changes', changes));
        settingsView.appendChild(reach);
        settingsView.appendChild(el('p', 'da-note', 'The model uses the API key of its connector from the shared key store; keys are never shown here.'));
        var row = el('div', 'da-row');
        var save = el('button', 'da-btn primary', 'Save');
        save.type = 'button';
        var back = el('button', 'da-btn', 'Back to chat');
        back.type = 'button';
        back.addEventListener('click', function () { showView('chat'); refresh(); });
        var saved = el('span', 'da-note');
        save.addEventListener('click', function () {
            save.disabled = true;
            saved.textContent = '';
            request('POST', '/settings', {
                enabled: enabled.input.checked,
                in_game: inGame.input.checked,
                name: name.input.value.trim() || 'Distro Assistant',
                connector_id: model.input.value ? parseInt(model.input.value, 10) : null,
                tts_connector_id: tts.input.value ? parseInt(tts.input.value, 10) : null,
                voice: voice.input.value.trim()
            }).then(function () {
                saved.textContent = 'Saved.';
                return loadStatus();
            }).catch(function (error) {
                saved.textContent = error.data && error.data.message ? error.data.message : 'Could not save.';
            }).then(function () { save.disabled = false; });
        });
        row.appendChild(save);
        row.appendChild(back);
        row.appendChild(saved);
        settingsView.appendChild(row);
    }

    function line(label, value) {
        var div = el('div');
        div.appendChild(el('b', null, label + ': '));
        div.appendChild(document.createTextNode(value));
        return div;
    }

    function checkbox(text, checked) {
        var label = el('label', 'da-check');
        var input = el('input');
        input.type = 'checkbox';
        input.checked = checked !== false;
        label.appendChild(input);
        label.appendChild(document.createTextNode(text));
        return { label: label, input: input };
    }

    function field(text, type, value) {
        var label = el('label', null, text);
        var input = el('input');
        input.type = type;
        input.value = value;
        label.appendChild(input);
        return { label: label, input: input };
    }

    function select(text, options, current, emptyLabel) {
        var label = el('label', null, text);
        var input = el('select');
        var empty = el('option', null, emptyLabel);
        empty.value = '';
        input.appendChild(empty);
        (options || []).forEach(function (option) {
            var node = el('option', null, option.label + ' (#' + option.id + ')');
            node.value = String(option.id);
            if (current === option.id) { node.selected = true; }
            input.appendChild(node);
        });
        label.appendChild(input);
        return { label: label, input: input };
    }

    // ---- start -------------------------------------------------------------------------------------------

    loadStatus();
    // The pending-change dot follows changes prepared in game while the panel is closed.
    window.setInterval(function () {
        if (!state.open && !document.hidden) { loadStatus(); }
    }, 30000);
}());
