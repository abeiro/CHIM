/*
 * CHIM 4 Utilities window behaviour.
 *
 * Web -> native: window.chim4UtilitiesCommand(json), registered by the plugin, with
 *   {"action": "export_voices"}  the Export game voices button
 *   {"action": "stop_voices"}    the Stop button
 *   {"action": "close"}          Esc or the close button
 * Native -> web:
 *   window.chim4UtilitiesSetVoiceExport(json)
 *     {"running", "total", "stored", "failed", "missing", "message"}  progress of the voice export
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the window: a page of another version is never focused.
    window.chim4UtilitiesVersion = 1;

    var closeButton = document.getElementById('tools-close');
    var exportButton = document.getElementById('voices-export');
    var stopButton = document.getElementById('voices-stop');
    var bar = document.getElementById('voices-bar');
    var counts = document.getElementById('voices-counts');
    var status = document.getElementById('voices-status');

    // Sends a command to the plugin; outside the game (a browser preview) it only logs it.
    function sendCommand(command) {
        if (typeof window.chim4UtilitiesCommand === 'function') {
            window.chim4UtilitiesCommand(JSON.stringify(command));
        } else {
            console.log('chim4UtilitiesCommand', command);
        }
    }

    // Reads a count from the plugin's progress, treating anything else as zero.
    function count(value) {
        return typeof value === 'number' && value >= 0 ? Math.floor(value) : 0;
    }

    // Shows the export progress: the bar, the counts, the message and which buttons can be used.
    window.chim4UtilitiesSetVoiceExport = function (json) {
        var state;
        try {
            state = JSON.parse(json);
        } catch (error) {
            return;
        }
        if (!state || typeof state !== 'object') {
            return;
        }
        var total = count(state.total);
        var done = count(state.stored) + count(state.failed);
        bar.style.width = (total > 0 ? Math.min(100, Math.round(done * 100 / total)) : 0) + '%';
        counts.textContent = total > 0 || done > 0
            ? done + ' of ' + total + ' sent: ' + count(state.stored) + ' stored, ' + count(state.failed) + ' failed, '
                + count(state.missing) + ' voice types without a sample.'
            : '';
        status.textContent = typeof state.message === 'string' && state.message !== '' ? state.message : 'Not run yet.';
        exportButton.disabled = state.running === true;
        stopButton.disabled = state.running !== true;
    };

    exportButton.addEventListener('click', function () {
        sendCommand({action: 'export_voices'});
    });

    stopButton.addEventListener('click', function () {
        sendCommand({action: 'stop_voices'});
    });

    closeButton.addEventListener('click', function () {
        sendCommand({action: 'close'});
    });

    // Esc closes the window anywhere on the page.
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape') {
            event.preventDefault();
            sendCommand({action: 'close'});
        }
    });
}());
