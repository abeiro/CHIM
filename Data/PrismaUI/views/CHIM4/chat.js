/*
 * CHIM 4 chat window behaviour.
 *
 * Web -> native: window.chim4ChatCommand(json), registered by the plugin, with
 *   {"action": "send", "text": "...", "token": "..."}  the player's line (Enter or the Send button)
 *   {"action": "close"}                Esc or the close button
 *   {"action": "cancel", "token": "..."}  the Cancel reply button
 * token is the opaque game token of the last chim4ChatSetTarget; the plugin refuses a line or
 * cancel whose token is not the game being played, so text typed for a previous game is never sent.
 * Native -> web:
 *   window.chim4ChatAddLine(json)   {"speaker", "text", "kind": "player" | "npc" | "system"}
 *   window.chim4ChatSetTarget(json) {"name", "token"}  who answers, shown when the window opens
 *   window.chim4ChatSetStatus(json) {"text"}  a status line such as "Waiting for Lydia..."; "" hides it
 */
(function () {
    'use strict';

    // Oldest lines are removed beyond this many, so the page never grows without limit.
    var MAX_LINES = 100;

    // Checked by the plugin before it opens the window: a page of another version is never focused.
    window.chim4ChatVersion = 5;

    var log = document.getElementById('chat-log');
    var form = document.getElementById('chat-form');
    var input = document.getElementById('chat-input');
    var target = document.getElementById('chat-target');
    var closeButton = document.getElementById('chat-close');
    var status = document.getElementById('chat-status');
    var cancelButton = document.getElementById('chat-cancel');
    // Game token the text in the box was typed for; kept as a string, never as a number.
    var draftToken = '';

    // Sends a command to the plugin; outside the game (a browser preview) it only logs it.
    function sendCommand(command) {
        if (typeof window.chim4ChatCommand === 'function') {
            window.chim4ChatCommand(JSON.stringify(command));
        } else {
            console.log('chim4ChatCommand', command);
        }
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

    // Shows who will answer and puts the cursor in the text box. A draft typed for another game is
    // cleared; a draft of the same game is kept when the window is closed and opened again.
    window.chim4ChatSetTarget = function (json) {
        var data = parse(json);
        var token = data && typeof data.token === 'string' ? data.token : '';
        if (token !== draftToken) {
            input.value = '';
            draftToken = token;
        }
        target.textContent = data && typeof data.name === 'string' && data.name !== '' ? data.name : 'nobody';
        input.focus();
    };

    // Shows or hides the status line under the conversation.
    window.chim4ChatSetStatus = function (json) {
        var data = parse(json);
        status.textContent = data && typeof data.text === 'string' ? data.text : '';
    };

    // Sends the line and clears the box; empty lines are not sent. Line breaks pasted into the box
    // become spaces.
    function submitLine() {
        var text = input.value.replace(/[\r\n]+/g, ' ').trim();
        if (text !== '') {
            sendCommand({action: 'send', text: text, token: draftToken});
            input.value = '';
        }
        input.focus();
    }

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
            sendCommand({action: 'close'});
        }
    });

    closeButton.addEventListener('click', function () {
        sendCommand({action: 'close'});
    });

    // Stops the pending reply: the plugin cancels it on the server and stops any line being spoken.
    cancelButton.addEventListener('click', function () {
        sendCommand({action: 'cancel', token: draftToken});
        input.focus();
    });
}());
