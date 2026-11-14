/*
 * CHIM 4 Utilities window behaviour.
 *
 * Web -> native: window.chim4UtilitiesCommand(json), registered by the plugin, with
 *   {"action": "export_voices"}  the Export game voices button
 *   {"action": "stop_voices"}    the Stop button
 *   {"action": "export_locations"}  the Send locations button
 *   {"action": "stop_locations"}    the locations Stop button
 *   {"action": "close"}          Esc or the close button
 * Native -> web:
 *   window.chim4UtilitiesSetVoiceExport(json)
 *     {"running", "total", "stored", "failed", "missing", "message"}  progress of the voice export
 *   window.chim4UtilitiesSetLocationExport(json)
 *     {"running", "total", "sent", "stored", "refused", "message"}  progress of the location export
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the window: a page of another version is never focused.
    window.chim4UtilitiesVersion = 2;

    var closeButton = document.getElementById('tools-close');
    var exportButton = document.getElementById('voices-export');
    var stopButton = document.getElementById('voices-stop');
    var bar = document.getElementById('voices-bar');
    var counts = document.getElementById('voices-counts');
    var status = document.getElementById('voices-status');
    var locationsExportButton = document.getElementById('locations-export');
    var locationsStopButton = document.getElementById('locations-stop');
    var locationsBar = document.getElementById('locations-bar');
    var locationsCounts = document.getElementById('locations-counts');
    var locationsStatus = document.getElementById('locations-status');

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

    // Shows the location export progress, like the voice export.
    window.chim4UtilitiesSetLocationExport = function (json) {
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
        var sent = count(state.sent);
        locationsBar.style.width = (total > 0 ? Math.min(100, Math.round(sent * 100 / total)) : 0) + '%';
        locationsCounts.textContent = total > 0
            ? sent + ' of ' + total + ' sent: ' + count(state.stored) + ' stored, ' + count(state.refused) + ' refused.'
            : '';
        locationsStatus.textContent = typeof state.message === 'string' && state.message !== '' ? state.message : 'Not run yet.';
        locationsExportButton.disabled = state.running === true;
        locationsStopButton.disabled = state.running !== true;
    };

    locationsExportButton.addEventListener('click', function () {
        sendCommand({action: 'export_locations'});
    });

    locationsStopButton.addEventListener('click', function () {
        sendCommand({action: 'stop_locations'});
    });

    exportButton.addEventListener('click', function () {
        sendCommand({action: 'export_voices'});
    });

    stopButton.addEventListener('click', function () {
        sendCommand({action: 'stop_voices'});
    });

    closeButton.addEventListener('click', function () {
        sendCommand({action: 'close'});
    });

    // Esc closes the window anywhere on the page. The key code is checked as well because the
    // in-game browser does not always report the key name for Esc, as in the chat.
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            sendCommand({action: 'close'});
        }
    });
}());
