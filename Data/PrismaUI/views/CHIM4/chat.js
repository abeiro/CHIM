/*
 * CHIM 4 chat window behaviour.
 *
 * Web -> native: window.chim4ChatCommand(json), registered by the plugin, with
 *   {"action": "send", "text", "token", "page", "request", "opening"}  the player's line (Enter or Send)
 *   {"action": "query", "page", "request", "opening"}  asks again for the outcome of a line still waited on
 *   {"action": "close", "opening"}     Esc or the close button
 *   {"action": "cancel", "token", "opening"}  the Cancel reply button
 * token is the opaque load token of the last chim4ChatSetTarget; the plugin refuses a line or cancel
 * whose token is not the game being played, so text typed for a previous game is never sent. opening
 * is the one given by the last chim4ChatSetTarget; a command of an earlier opening is ignored. page is
 * this page's random id and request a number that only grows within the page; each request is decided
 * at most once, so a repeated or late line is never sent twice.
 * Native -> web:
 *   window.chim4ChatAddLine(json)   {"speaker", "text", "kind": "player" | "npc" | "system"}
 *   window.chim4ChatSetTarget(json) {"name", "token", "opening", "page"}  who answers, shown when the window opens;
 *     opening is a whole number above 0 as text and token "" or such a number; a target that is malformed
 *     or not of a newer opening than the last is ignored
 *   window.chim4ChatSetStatus(json) {"text"}  a status line such as "Waiting for Lydia..."; "" hides it
 *   window.chim4ChatSendResult(json) {"page", "request", "opening", "outcome"}  outcome of a send:
 *     "accepted" (queued for the server, not yet answered), "not_ready", "not_sent", "other_game" or
 *     "not_received" (it never reached the game and never will)
 * Bound objects (page version 11): a definition with "object" belongs to one object in the world. The target's
 * narrator data carries "selected" (null when only objects exist), "object" (the addressed object id or "") and
 * optionally "addressed" {"id", "history"}. {"action": "narratorEdit", "bindObject": true} binds a new definition
 * to the object under the crosshair; {"action": "narratorTarget", "target": "object", "narrator"} addresses it.
 */
(function () {
    'use strict';

    // Oldest lines are removed beyond this many, so the page never grows without limit.
    var MAX_LINES = 100;
    // Outcomes the plugin may report; anything else is ignored and the line stays waited on.
    var OUTCOMES = ['accepted', 'not_ready', 'not_sent', 'other_game', 'not_received'];
    // An opening, or a token other than "", as the plugin writes it: a whole number above 0 as text.
    var NUMBER_PATTERN = /^[1-9][0-9]*$/;

    // Checked by the plugin before it opens the window: a page of another version is never focused.
    window.chim4ChatVersion = 11;

    var log = document.getElementById('chat-log');
    var form = document.getElementById('chat-form');
    var input = document.getElementById('chat-input');
    var target = document.getElementById('chat-target');
    var closeButton = document.getElementById('chat-close');
    var status = document.getElementById('chat-status');
    var statusFromNarrator = false;
    var cancelButton = document.getElementById('chat-cancel');
    // Game token the text in the box was typed for; kept as a string, never as a number.
    var draftToken = '';
    var draftTarget = 'npc';
    // Opening given by the plugin when the window last opened; '' before the first opening.
    var opening = '';
    // Random id of this page load, so outcomes meant for an earlier page never match.
    var pageId = makePageId();
    window.chim4ChatPageId = pageId;
    var chat = document.querySelector('.chat');
    var narratorCue = document.getElementById('narrator-cue');
    // Clear also advances the receipt so a delayed show cannot resurrect a retired cue.
    var latestCue = '';
    var offeredCue = '';
    var cueTimer = 0;
    var cueTicket = null;
    // Next request number; requests are strings on the wire.
    var nextRequest = 1;
    // Counts every edit of the box: a line is cleared only if the player has not typed since sending it.
    var editRevision = 0;
    // The one line sent and not yet answered, or null. While set, no other line is sent.
    var pending = null;

    var narratorPanel = document.getElementById('narrator-panel');
    var narratorForm = document.getElementById('narrator-form');
    var narratorSelect = document.getElementById('narrator-select');
    var narratorDefinition = document.getElementById('narrator-definition');
    var narratorTarget = document.getElementById('narrator-target');
    var narratorComment = document.getElementById('narrator-comment');
    var narratorHistory = document.getElementById('narrator-history');
    var narratorProfile = document.getElementById('narrator-profile');
    var narratorBind = document.getElementById('narrator-bind');
    var narratorObject = document.getElementById('narrator-object');
    var narratorTalkObject = document.getElementById('narrator-talk-object');
    var narratorFields = ['name', 'personality', 'background', 'style', 'voice'];
    var narratorState = null;

    function narratorCommand(action, data) {
        if (draftToken === '') {
            showStatus('Load a game before using the private narrator.');
            return;
        }
        var checkpoint = narratorState && typeof narratorState.checkpoint === 'string' ? narratorState.checkpoint : '';
        var command = Object.assign({action: action, token: draftToken, opening: opening, checkpoint: checkpoint}, data);
        if (sendCommand(command) !== 'sent') {
            showStatus('The narrator action did not reach CHIM.');
        }
    }

    // A definition bound to one object in the world; it can be addressed but never selected.
    function isObjectEntry(entry) {
        return !!(entry && entry.object && typeof entry.object === 'object');
    }

    // Shows the selected narrator's transcript, or an object's own transcript once the game has sent it.
    function showNarratorHistory(id, entry) {
        narratorHistory.textContent = '';
        var speaker = narratorState && narratorState.definitions[narratorState.selected];
        var lines = narratorState && Array.isArray(narratorState.history) ? narratorState.history : [];
        if (isObjectEntry(entry)) {
            var addressed = narratorState.addressed;
            speaker = entry;
            lines = addressed && addressed.id === id && Array.isArray(addressed.history) ? addressed.history : [];
        }
        if (!speaker || !speaker.settings) {
            return;
        }
        lines.forEach(function (line) {
            if (line && typeof line.body === 'string') {
                var row = document.createElement('p');
                row.textContent = (line.role === 'player' ? 'You' : speaker.settings.name) + ': ' + line.body;
                narratorHistory.appendChild(row);
            }
        });
    }

    function populateNarratorDefinition() {
        var id = narratorDefinition.value;
        var entry = narratorState && narratorState.definitions[id];
        var settings = entry ? entry.settings : {};
        var object = isObjectEntry(entry);
        narratorFields.forEach(function (field) {
            var value = settings[field];
            document.getElementById('narrator-' + field).value = typeof value === 'string' ? value : '';
        });
        narratorProfile.value = Number.isInteger(settings.profile_id) ? settings.profile_id : '';
        // Only a new definition can be bound; an existing binding never changes.
        narratorBind.hidden = !!id;
        if (id) {
            narratorObject.checked = false;
        }
        narratorSelect.disabled = !id || object || id === (narratorState && narratorState.selected);
        narratorTalkObject.disabled = !object || !!(narratorState && narratorState.active && narratorState.object === id);
        showNarratorHistory(id, entry);
    }

    function showNarrator(data) {
        narratorState = data && typeof data.definitions === 'object' && data.definitions ? data : null;
        narratorDefinition.textContent = '';
        narratorDefinition.add(new Option('New narrator', ''));
        narratorObject.checked = false;
        var shown = '';
        if (narratorState) {
            Object.keys(narratorState.definitions).forEach(function (id) {
                var entry = narratorState.definitions[id];
                if (entry && entry.settings && typeof entry.settings.name === 'string') {
                    narratorDefinition.add(new Option(entry.settings.name + (isObjectEntry(entry) ? ' (object)' : ''), id));
                }
            });
            var addressedObject = narratorState.active && typeof narratorState.object === 'string' ? narratorState.object : '';
            shown = addressedObject || (typeof narratorState.selected === 'string' ? narratorState.selected : '');
        }
        narratorDefinition.value = shown;
        var hasSelected = !!(narratorState && typeof narratorState.selected === 'string');
        narratorTarget.disabled = !narratorState || (!narratorState.active && !hasSelected);
        narratorTarget.textContent = narratorState && narratorState.active ? 'Talk to NPCs' : 'Talk to narrator';
        narratorComment.disabled = !hasSelected;
        populateNarratorDefinition();
    }

    window.chim4ChatClearNarrator = function (json) {
        var data = parse(json);
        if (!data || data.page !== pageId || typeof data.opening !== 'string' || !NUMBER_PATTERN.test(data.opening) ||
            (data.opening !== opening && !isNewerOpening(data.opening, opening))) {
            return;
        }
        opening = data.opening;
        chat.hidden = true;
        showNarrator(null);
        narratorPanel.open = false;
        acknowledgeCueOffer();
    };

    // Drops text as well as visibility. Pending frame callbacks recheck the same cue identity.
    function hideCue() {
        cueTicket = null;
        offeredCue = '';
        clearTimeout(cueTimer);
        narratorCue.hidden = true;
        narratorCue.textContent = '';
    }

    function readCue(json) {
        var data = parse(json);
        return data && data.page === pageId && typeof data.cue === 'string' &&
            NUMBER_PATTERN.test(data.cue) && data.cue.length <= 20 ? data : null;
    }

    window.chim4ChatClearCue = function (json) {
        var data = readCue(json);
        if (!data) {
            return;
        }
        if (isNewerOpening(data.cue, latestCue)) {
            latestCue = data.cue;
        }
        if (data.cue === offeredCue || (cueTicket && data.cue === cueTicket.id)) {
            hideCue();
        }
    };

    function acknowledgeCueOffer() {
        if (chat.hidden && offeredCue) {
            sendCommand({action: 'narratorCueReady', page: pageId, cue: offeredCue});
        }
    }

    window.chim4ChatOfferCue = function (json) {
        var data = readCue(json);
        if (!data || !isNewerOpening(data.cue, latestCue)) {
            return;
        }
        latestCue = data.cue;
        hideCue();
        offeredCue = data.cue;
        acknowledgeCueOffer();
    };

    window.chim4ChatShowCue = function (json) {
        var data = readCue(json);
        if (!data || !chat.hidden || data.cue !== offeredCue || !Number.isSafeInteger(data.expires) ||
            typeof data.text !== 'string' || !data.text || data.text.length > 256) {
            return;
        }
        hideCue();
        // The ticket identity also distinguishes an exact clear from a second show of the same ID.
        var ticket = {id: data.cue};
        cueTicket = ticket;
        function isCurrentCue() {
            return cueTicket === ticket && chat.hidden && Date.now() < data.expires;
        }
        requestAnimationFrame(function () {
            if (!isCurrentCue()) {
                return;
            }
            narratorCue.textContent = data.text;
            narratorCue.hidden = false;
            cueTimer = setTimeout(function () {
                if (cueTicket === ticket) {
                    hideCue();
                }
            }, Math.max(0, data.expires - Date.now()));
            requestAnimationFrame(function () {
                if (isCurrentCue() && !narratorCue.hidden && narratorCue.textContent === data.text) {
                    sendCommand({action: 'narratorCueRendered', page: pageId, cue: data.cue});
                }
            });
        });
    };

    narratorDefinition.addEventListener('change', populateNarratorDefinition);
    document.getElementById('narrator-new').addEventListener('click', function () {
        narratorDefinition.value = '';
        populateNarratorDefinition();
        document.getElementById('narrator-name').focus();
    });
    narratorTarget.addEventListener('click', function () {
        narratorCommand('narratorTarget', {target: narratorState.active ? 'npc' : 'narrator'});
    });
    narratorComment.addEventListener('click', function () {
        var selected = narratorState && narratorState.definitions[narratorState.selected];
        if (selected) {
            narratorCommand('narratorCommentary', {target: narratorState.selected + '/' + selected.definition_id});
        }
    });
    narratorSelect.addEventListener('click', function () {
        narratorCommand('narratorSelect', {narrator: narratorDefinition.value});
    });
    narratorTalkObject.addEventListener('click', function () {
        narratorCommand('narratorTarget', {target: 'object', narrator: narratorDefinition.value});
    });
    narratorForm.addEventListener('submit', function (event) {
        event.preventDefault();
        var settings = {profile_id: narratorProfile.value === '' ? null : narratorProfile.valueAsNumber};
        narratorFields.forEach(function (field) {
            settings[field] = document.getElementById('narrator-' + field).value;
        });
        var bindObject = narratorDefinition.value === '' && narratorObject.checked;
        narratorCommand('narratorEdit', {narrator: narratorDefinition.value, settings: settings, bindObject: bindObject});
    });

    // A random id for this page load; crypto when the browser has it.
    function makePageId() {
        var id = '';
        if (window.crypto && typeof window.crypto.getRandomValues === 'function') {
            var bytes = new Uint32Array(4);
            window.crypto.getRandomValues(bytes);
            for (var i = 0; i < bytes.length; i++) {
                id += bytes[i].toString(16);
            }
        } else {
            id = Math.random().toString(16).slice(2) + Date.now().toString(16);
        }
        return id.slice(0, 64);
    }

    // Sends a command to the plugin. Returns 'sent', 'missing' when the plugin's function is absent (a
    // browser preview: the command is only logged), or 'failed' when the call threw, so it is unknown
    // whether the plugin got it.
    function sendCommand(command) {
        if (typeof window.chim4ChatCommand !== 'function') {
            if (!command.action.startsWith('narrator') && !(command.action === 'send' && command.target !== 'npc')) {
                console.log('chim4ChatCommand', command);
            }
            return 'missing';
        }
        try {
            window.chim4ChatCommand(JSON.stringify(command));
            return 'sent';
        } catch (error) {
            console.log('chim4ChatCommand failed');
            return 'failed';
        }
    }

    // Track narrator text separately so a new opening preserves an unrelated page notice.
    function showStatus(text, fromNarrator = false) {
        status.textContent = text;
        statusFromNarrator = fromNarrator;
    }

    // Reads the plugin's JSON argument; anything malformed is ignored.
    function parse(json) {
        try {
            var value = JSON.parse(json);
            return value && typeof value === 'object' ? value : null;
        } catch (error) {
            return null;
        }
    }

    // True when newOpening is a later opening than current ('' before the first). Compared as text, by
    // length and then digit by digit, so numbers too large for JavaScript keep their precision.
    function isNewerOpening(newOpening, current) {
        if (newOpening.length !== current.length) {
            return newOpening.length > current.length;
        }
        return newOpening > current;
    }

    // Asks the plugin again for the outcome of the line still waited on. Only asks; never sends the
    // line again. Repeated answers are harmless. The plugin may answer, or the window be opened again,
    // before the call returns: only a line still waited on is then marked.
    function queryPending() {
        var asked = pending;
        var result = sendCommand({action: 'query', page: pageId, request: asked.request, opening: opening});
        if (pending !== asked) {
            return;
        }
        asked.needsCheck = result !== 'sent';
        if (result !== 'sent') {
            showStatus('Your last line may or may not have been sent. Reopen the chat or press Send to check.');
        }
    }

    // Appends one line to the log and keeps the newest line in view. Text is set as text, never as HTML.
    window.chim4ChatAddLine = function (json) {
        var line = parse(json);
        if (!line || typeof line.text !== 'string') {
            return;
        }
        var row = document.createElement('p');
        row.className = 'chat-line chat-line-' + (line.kind === 'player' || line.kind === 'npc' ? line.kind : 'system');
        if (typeof line.speaker === 'string' && line.speaker !== '') {
            var speaker = document.createElement('span');
            speaker.className = 'chat-speaker';
            speaker.textContent = line.speaker + ': ';
            row.appendChild(speaker);
        }
        row.appendChild(document.createTextNode(line.text));
        log.appendChild(row);
        while (log.children.length > MAX_LINES) {
            log.removeChild(log.firstChild);
        }
        log.scrollTop = log.scrollHeight;
    };

    // Shows who will answer and puts the cursor in the text box. A draft typed for another load is
    // cleared, with any line still waited on; a draft of the same load is kept when the window is
    // closed and opened again, and a line still waited on is asked about again. A malformed, repeated
    // or late target is ignored before anything changes, so it never clears a newer draft or moves the
    // page back to an earlier opening, whose commands the plugin would ignore.
    window.chim4ChatSetTarget = function (json) {
        var data = parse(json);
        if (!data || data.page !== pageId || typeof data.opening !== 'string' || !NUMBER_PATTERN.test(data.opening) || !isNewerOpening(data.opening, opening)
            || typeof data.token !== 'string' || (data.token !== '' && !NUMBER_PATTERN.test(data.token))) {
            return;
        }
        hideCue();
        chat.hidden = false;
        var token = data.token;
        var currentTarget = 'npc';
        if (data.narrator && data.narrator.active) {
            // An addressed object answers instead of the selected narrator, which stays selected.
            var activeId = typeof data.narrator.object === 'string' && data.narrator.object !== '' ? data.narrator.object : data.narrator.selected;
            var narrator = typeof activeId === 'string' ? data.narrator.definitions[activeId] : null;
            currentTarget = narrator ? activeId + '/' + narrator.definition_id : '';
        }
        if (token !== draftToken || currentTarget !== draftTarget) {
            input.value = '';
            editRevision++;
            pending = null;
            draftToken = token;
            draftTarget = currentTarget;
        }
        opening = data.opening;
        showNarrator(data.narrator);
        if (data.narratorStatus) {
            showStatus(data.narratorStatus, true);
        } else if (statusFromNarrator) {
            showStatus('');
        }
        target.textContent = typeof data.name === 'string' && data.name !== '' ? data.name : 'nobody';
        if (pending) {
            queryPending();
        }
        input.focus();
    };

    // Fill the addressed object's saved history without changing focus, the target or a typed draft.
    window.chim4ChatSetObjectHistory = function (json) {
        var data = parse(json);
        if (!data || chat.hidden || data.page !== pageId || data.opening !== opening || data.token !== draftToken
            || !narratorState || data.checkpoint !== narratorState.checkpoint || data.object !== narratorState.object
            || !Array.isArray(data.history) || data.history.length > 32) {
            return;
        }
        narratorState.addressed = {id: data.object, history: data.history};
        var id = narratorDefinition.value;
        showNarratorHistory(id, narratorState.definitions[id]);
    };

    // Shows or hides the status line under the conversation.
    window.chim4ChatSetStatus = function (json) {
        var data = parse(json);
        showStatus(data && typeof data.text === 'string' ? data.text : '');
    };

    // Settles the line waited on. Only an outcome for this page, this opening and the waited request
    // counts; anything else, malformed or late, is ignored and the line stays waited on. The box is
    // cleared only on acceptance, and only if the player has not edited it since sending.
    window.chim4ChatSendResult = function (json) {
        var data = parse(json);
        if (!data || !pending || data.page !== pageId || data.request !== pending.request || data.opening !== opening
            || OUTCOMES.indexOf(data.outcome) < 0) {
            return;
        }
        var sent = pending;
        pending = null;
        if (data.outcome === 'accepted') {
            if (editRevision === sent.revision && input.value === sent.value && draftToken === sent.token) {
                input.value = '';
            }
        } else if (data.outcome === 'not_ready') {
            showStatus('The game is not ready yet. Your line was kept; press Send to try again.');
        } else if (data.outcome === 'not_sent' || data.outcome === 'not_received') {
            showStatus('Your line was not sent. It was kept; press Send to try again.');
        }
    };

    // Sends the line; empty lines are not sent. The box keeps the text until the plugin reports that
    // it accepted it. While a line is waited on nothing else is sent. Line breaks pasted into the box
    // become spaces. If the plugin answers (or the window is opened again) before the call returns,
    // that answer stands, even when the call then throws.
    function submitLine() {
        var text = input.value.replace(/[\r\n]+/g, ' ').trim();
        if (pending) {
            if (pending.needsCheck) {
                queryPending();
            } else {
                showStatus('Still waiting for the game to take your last line. Reopen the chat to check.');
            }
        } else if (text !== '') {
            var sent = {request: String(nextRequest++), value: input.value, token: draftToken, revision: editRevision, needsCheck: false};
            pending = sent;
            var result = sendCommand({action: 'send', target: draftTarget, text: text, token: sent.token, page: pageId, request: sent.request, opening: opening});
            if (pending === sent && result === 'missing') {
                pending = null;
                showStatus('The chat is not connected to the game. Your line was kept.');
            } else if (pending === sent && result === 'failed') {
                sent.needsCheck = true;
                showStatus('Your line may or may not have been sent. Press Send to check before trying again.');
            }
        }
        input.focus();
    }

    // Every edit counts, even one that brings back the same text.
    input.addEventListener('input', function () {
        editRevision++;
    });

    // The Send button submits the form.
    form.addEventListener('submit', function (event) {
        event.preventDefault();
        submitLine();
    });

    // Enter sends too. Handled here as well because the in-game browser does not always submit
    // the form on Enter.
    input.addEventListener('keydown', function (event) {
        if (event.key === 'Enter' || event.keyCode === 13) {
            event.preventDefault();
            submitLine();
        }
    });

    // Esc closes the window anywhere on the page. The key code is checked as well because the
    // in-game browser does not always report the key name for Esc.
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            sendCommand({action: 'close', opening: opening});
        }
    });

    closeButton.addEventListener('click', function () {
        sendCommand({action: 'close', opening: opening});
    });

    // Stops the pending reply: the plugin cancels it on the server and stops any line being spoken.
    cancelButton.addEventListener('click', function () {
        sendCommand({action: 'cancel', token: draftToken, opening: opening});
        input.focus();
    });
}());
