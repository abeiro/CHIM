/*
 * CHIM 4 Utilities window behaviour. The window is laid out like the original CHIM master menu:
 * a Tools foldout holds the two exports and Save this place, and the footer shows help for the control in use.
 * The footer keeps one height: a longer help text scrolls inside it one line at a time, with
 * Page Up / Page Down from any control but the name field and the size picker, with the mouse wheel
 * over the footer, or with the arrow keys once Tab reaches the footer.
 *
 * Web -> native: window.chim4UtilitiesCommand(json), registered by the plugin, with
 *   {"action": "export_voices"}  the Export game voices button
 *   {"action": "stop_voices"}    the game voices Stop button
 *   {"action": "export_locations"}  the Send locations button
 *   {"action": "stop_locations"}    the locations Stop button
 *   {"action": "create_place", "name", "radius", "shared"}  the Save this place button
 *   {"action": "rename_place", "location_id", "name"}        Rename, with the place ID as text
 *   {"action": "remove_place", "location_id"}                Remove, pressed a second time to confirm
 *   {"action": "close", "opening"}  Esc or the close button
 *   {"action": "menu", "opening"}   the title: the window closes and the CHIM menu opens
 * Native -> web:
 *   window.chim4UtilitiesSetVoiceExport(json)
 *     {"running", "total", "stored", "failed", "missing", "message"}  progress of the voice export
 *   window.chim4UtilitiesSetLocationExport(json)
 *     {"running", "total", "sent", "stored", "refused", "message"}  progress of the location export
 *   window.chim4UtilitiesSetNamedPlace(json)
 *     {"busy", "outdoors", "has_place", "place_id", "name", "kind", "count", "limit", "message"}
 *     the named place at the player's spot and the last answer
 * Everything the plugin sends is shown as plain text, never as markup.
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the window: a page of another version is never focused.
    window.chim4UtilitiesVersion = 5;
    var opening = '';

    // Navigation belongs to one native opening; late updates cannot revive an older receipt.
    window.chim4UtilitiesSetOpening = function (json) {
        var data;
        try {
            data = JSON.parse(json);
        } catch (error) {
            return;
        }
        if (!data || typeof data.opening !== 'string' || !/^[1-9][0-9]{0,19}$/.test(data.opening)
            || data.opening.length < opening.length
            || (data.opening.length === opening.length && data.opening < opening)) {
            return;
        }
        if (data.opening !== opening) {
            // A new opening may follow a load: a removal asked for in the last one is not carried over.
            disarmRemove(false);
        }
        opening = data.opening;
    };

    var DEFAULT_HELP = 'Select a tool to run';

    var modal = document.getElementById('utilities-modal');
    var closeButton = document.getElementById('tools-close');
    var toolsToggle = document.getElementById('tools-toggle');
    var toolsIndicator = document.getElementById('tools-indicator');
    var toolsActivity = document.getElementById('tools-activity');
    var toolsDropdown = document.getElementById('tools-dropdown');
    var helpFooter = document.getElementById('help-footer');
    var footerHelp = document.getElementById('hover-description');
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
    var placeName = document.getElementById('place-name');
    var placeSize = document.getElementById('place-size');
    var placeShared = document.getElementById('place-shared');
    var placeCreateButton = document.getElementById('place-create');
    var placeRenameButton = document.getElementById('place-rename');
    var placeRemoveButton = document.getElementById('place-remove');
    var placeHere = document.getElementById('place-here');
    var placeStatus = document.getElementById('place-status');
    // The server ID of the named place the player stands in, as text; '' when there is none.
    var placeId = '';
    // How that place is shown and whether it is kept for every playthrough, for the confirmation.
    var placeShown = '';
    var placeIsShared = false;
    // Removal cannot be undone, so Remove asks first. The ID of the place a first press asked about;
    // '' when no removal waits for a second press.
    var removeArmedFor = '';
    // When the first press came, so the second click of a double click does not count as the answer.
    var removeArmedAt = 0;
    // The status line before Remove asked, shown again when the question is dropped.
    var statusBeforeRemove = '';
    // Enter is held down on Remove: its repeats must not answer the question the first press asked.
    var removeEnterHeld = false;
    // A mouse button is down; pressKeepsQuestion is true when it started in the question's own area.
    var pointerPressed = false;
    var pressKeepsQuestion = false;
    // The question's own area: the You are at label, Rename and Remove, the place and the status line.
    var placeReadback = placeStatus.parentNode;
    var REMOVE_LABEL = 'Remove';
    var REMOVE_CONFIRM_LABEL = 'Confirm remove';
    var REMOVE_CONFIRM_DELAY_MS = 400;

    // The foldout is open when the window first shows: this window is where the tools are.
    var toolsExpanded = true;
    var voicesRunning = false;
    var locationsRunning = false;
    // The control with keyboard focus. It stays recorded while focus is on the footer itself, so
    // the help being read there is not lost.
    var focusedControl = null;

    // Sends a command to the plugin; outside the game (a browser preview) it only logs it.
    function sendCommand(command) {
        if (command.action === 'menu' || command.action === 'close') {
            if (opening === '') {
                return;
            }
            command.opening = opening;
        }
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

    // Opens or closes the Tools foldout and keeps its "+" / "-" sign and spoken state in step.
    function setToolsExpanded(expanded) {
        toolsExpanded = expanded === true;
        toolsToggle.setAttribute('aria-expanded', toolsExpanded ? 'true' : 'false');
        toolsDropdown.hidden = !toolsExpanded;
        toolsIndicator.textContent = toolsExpanded ? '-' : '+';
    }

    // Records whether each export runs, after the plugin reported it.
    // The Tools bar says so while one runs, and a closed foldout reopens when a run ends, so the
    // result of an export is never left hidden.
    function noteRunning(voices, locations) {
        var ended = (voicesRunning && !voices) || (locationsRunning && !locations);
        voicesRunning = voices;
        locationsRunning = locations;
        toolsActivity.textContent = voicesRunning || locationsRunning ? 'Export running' : '';
        if (ended && !toolsExpanded) {
            setToolsExpanded(true);
        }
    }

    // Finds the help text of an element: its own, or that of the nearest element around it.
    function helpFor(element) {
        while (element && element !== document) {
            var helpId = element.getAttribute ? element.getAttribute('data-help-id') : null;
            var help = helpId ? document.getElementById(helpId) : null;
            if (help) {
                return help.textContent;
            }
            element = element.parentNode;
        }
        return '';
    }

    // Shows help for the given element in the footer, as the original menu does. An element without
    // help falls back to the control with keyboard focus, and only then to the resting line, so
    // moving the mouse away never hides the help of the focused control. The state classes give the
    // line its colour from the theme, which a theme pack can change.
    function showHelpFor(element) {
        var text = helpFor(element);
        if (text === '') {
            text = helpFor(focusedControl);
        }
        var shown = text !== '' ? text : DEFAULT_HELP;
        if (footerHelp.textContent !== shown) {
            // A new text starts at its first line, wherever the previous one was scrolled to.
            footerHelp.textContent = shown;
            helpFooter.scrollTop = 0;
        }
        footerHelp.classList.toggle('is-help-active', text !== '');
        footerHelp.classList.toggle('is-help-idle', text === '');
    }

    // Scrolls the footer help by whole lines and says whether there was anything to scroll.
    // The line height is measured from the text itself, so every step shows a full line even in
    // the short footer, which has room for one line only.
    function scrollHelpByLines(lines) {
        if (helpFooter.scrollHeight <= helpFooter.clientHeight) {
            return false;
        }
        var range = document.createRange();
        range.selectNodeContents(footerHelp);
        var rects = range.getClientRects();
        var lineHeight = 0;
        for (var i = 1; i < rects.length && lineHeight < 1; i++) {
            lineHeight = rects[i].top - rects[0].top;
        }
        if (lineHeight < 1) {
            return false;
        }
        helpFooter.scrollTop = (Math.round(helpFooter.scrollTop / lineHeight) + lines) * lineHeight;
        return true;
    }

    // Drops a removal that waits for its second press and gives Remove its usual label back.
    // restoreStatus puts back the status line the question replaced; a new state brings its own.
    function disarmRemove(restoreStatus) {
        if (removeArmedFor === '') {
            return;
        }
        removeArmedFor = '';
        placeRemoveButton.textContent = REMOVE_LABEL;
        if (restoreStatus) {
            placeStatus.textContent = statusBeforeRemove;
        }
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
        noteRunning(state.running === true, locationsRunning);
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
        noteRunning(voicesRunning, state.running === true);
    };

    // Shows the named place at the player's spot and the last answer, and which place buttons can be used.
    window.chim4UtilitiesSetNamedPlace = function (json) {
        var state;
        try {
            state = JSON.parse(json);
        } catch (error) {
            return;
        }
        if (!state || typeof state !== 'object') {
            return;
        }
        var busy = state.busy === true;
        var hasPlace = state.has_place === true && typeof state.name === 'string' && state.name !== ''
            && typeof state.place_id === 'string' && /^[1-9][0-9]{0,17}$/.test(state.place_id);
        // Any new state may mean another place, a request under way or a different game: a removal
        // waiting for its second press is dropped, and Remove must be pressed twice again.
        disarmRemove(false);
        placeId = hasPlace ? state.place_id : '';
        placeShown = hasPlace ? state.name : '';
        placeIsShared = hasPlace && state.kind === 'curated';
        if (hasPlace) {
            placeHere.textContent = state.name + (placeIsShared ? ' (every playthrough)' : ' (this playthrough)');
        } else {
            placeHere.textContent = state.outdoors === true ? 'No saved place here.' : 'Not outdoors.';
        }
        var limit = count(state.limit);
        var message = typeof state.message === 'string' ? state.message : '';
        if (message === '' && limit > 0) {
            message = count(state.count) + ' of ' + limit + ' places of this playthrough saved.';
        }
        placeStatus.textContent = message;
        placeCreateButton.disabled = busy;
        placeRenameButton.disabled = busy || !hasPlace;
        placeRemoveButton.disabled = busy || !hasPlace;
    };

    placeCreateButton.addEventListener('click', function () {
        disarmRemove(true);
        sendCommand({action: 'create_place', name: placeName.value, radius: Number(placeSize.value), shared: placeShared.checked === true});
    });

    placeRenameButton.addEventListener('click', function () {
        disarmRemove(true);
        if (placeId !== '') {
            sendCommand({action: 'rename_place', location_id: placeId, name: placeName.value});
        }
    });

    // The first press only asks, in the status line, which screen readers announce. The removal is
    // sent on a second press for the same place, after a moment, so a double click is not an answer.
    placeRemoveButton.addEventListener('click', function () {
        if (placeId === '' || placeRemoveButton.disabled) {
            disarmRemove(true);
            return;
        }
        if (removeArmedFor !== placeId) {
            removeArmedFor = placeId;
            removeArmedAt = Date.now();
            statusBeforeRemove = placeStatus.textContent;
            placeRemoveButton.textContent = REMOVE_CONFIRM_LABEL;
            placeStatus.textContent = 'Remove ' + placeShown + (placeIsShared ? ' from every playthrough' : '')
                + '? This cannot be undone. Press ' + REMOVE_CONFIRM_LABEL + ' to remove it, or use any other control to keep it.';
            // In a short or narrow window the question may sit below the visible part of the content.
            if (typeof placeStatus.scrollIntoView === 'function') {
                placeStatus.scrollIntoView({block: 'nearest'});
            }
            return;
        }
        if (Date.now() - removeArmedAt < REMOVE_CONFIRM_DELAY_MS) {
            return;
        }
        var removedId = removeArmedFor;
        disarmRemove(false);
        sendCommand({action: 'remove_place', location_id: removedId});
    });

    // A held Enter repeats its key press, and each repeat would press the button again: only the first
    // press counts, so the answer needs Enter released and pressed again. The held state is kept as
    // well as the repeat flag, for an engine that does not set the flag.
    placeRemoveButton.addEventListener('keydown', function (event) {
        if (event.key !== 'Enter' && event.keyCode !== 13) {
            return;
        }
        if (event.repeat === true || removeEnterHeld) {
            event.preventDefault();
        }
        removeEnterHeld = true;
    });

    placeRemoveButton.addEventListener('keyup', function (event) {
        if (event.key === 'Enter' || event.keyCode === 13) {
            removeEnterHeld = false;
        }
    });

    // A key released elsewhere is not seen here, so leaving Remove ends a held Enter.
    placeRemoveButton.addEventListener('blur', function () {
        removeEnterHeld = false;
    });

    // Enter in the name field saves the place, as the button does.
    placeName.addEventListener('keydown', function (event) {
        if ((event.key === 'Enter' || event.keyCode === 13) && !placeCreateButton.disabled) {
            event.preventDefault();
            placeCreateButton.click();
        }
    });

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
        disarmRemove(true);
        sendCommand({action: 'close'});
    });

    // The title opens the CHIM menu: the plugin closes this window first. A running export goes on.
    document.getElementById('utilities-menu').addEventListener('click', function () {
        sendCommand({action: 'menu'});
    });

    // The Tools bar opens and closes the foldout. Nothing is sent to the plugin and nothing is saved.
    toolsToggle.addEventListener('click', function () {
        setToolsExpanded(!toolsExpanded);
    });

    // Footer help follows the mouse over the whole panel. The footer itself is skipped: the text
    // shown there stays while the mouse is on it, so it can be scrolled and read.
    modal.addEventListener('mouseover', function (event) {
        if (!helpFooter.contains(event.target)) {
            showHelpFor(event.target);
        }
    });

    // When the mouse leaves the panel the footer shows the help of the focused control, if any.
    modal.addEventListener('mouseleave', function () {
        showHelpFor(null);
    });

    // Keyboard focus on a control shows its help. Focus on the footer keeps the help it shows, so
    // the arrow keys can scroll it. Focus moving off Remove, to another control or to the footer,
    // keeps the place: a waiting removal is dropped. Focus taken by a mouse press is left to the
    // mouseup below, so the layout does not move under the pointer before its click.
    modal.addEventListener('focusin', function (event) {
        if (event.target !== placeRemoveButton && !pointerPressed) {
            disarmRemove(true);
        }
        if (!helpFooter.contains(event.target)) {
            focusedControl = event.target;
            showHelpFor(event.target);
        }
    });

    // Focus leaving a control ends its help, unless focus only moved to the footer to read it.
    // Focus moving to another control is shown by the focusin that follows.
    modal.addEventListener('focusout', function (event) {
        if (event.relatedTarget && helpFooter.contains(event.relatedTarget)) {
            return;
        }
        focusedControl = null;
        showHelpFor(null);
    });

    // A mouse press outside the question's own area, on another control, the footer or an empty part
    // of the window, drops a waiting removal. A press inside it keeps the question, as the question
    // moves Remove a little and a second press may miss it. Rename drops it with its own click.
    // It is dropped on the release, not the press: the question's longer label and text move the
    // controls, and the browser has already found the targets that decide where the click goes.
    document.addEventListener('mousedown', function (event) {
        pointerPressed = true;
        pressKeepsQuestion = placeReadback.contains(event.target) && !placeRenameButton.contains(event.target);
    }, true);

    document.addEventListener('mouseup', function () {
        if (pointerPressed && !pressKeepsQuestion) {
            disarmRemove(true);
        }
        pointerPressed = false;
    }, true);

    // Esc closes the window anywhere on the page. The key code is checked as well because the
    // in-game browser does not always report the key name for Esc, as in the chat.
    // Page Up and Page Down scroll a help text that is longer than the footer, as the up and down
    // arrows do while the footer has focus; with a short help text the keys keep their usual meaning.
    document.addEventListener('keydown', function (event) {
        // A key press means the keyboard moves focus from here on, even if a mouse release was missed.
        pointerPressed = false;
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            disarmRemove(true);
            sendCommand({action: 'close'});
            return;
        }
        // Page and arrow keys keep their meaning inside the name field and the size picker.
        if (event.target === placeName || event.target === placeSize) {
            return;
        }
        var onFooter = event.target === helpFooter;
        var lines = 0;
        if (event.key === 'PageDown' || event.keyCode === 34
            || (onFooter && (event.key === 'ArrowDown' || event.keyCode === 40))) {
            lines = 1;
        } else if (event.key === 'PageUp' || event.keyCode === 33
            || (onFooter && (event.key === 'ArrowUp' || event.keyCode === 38))) {
            lines = -1;
        }
        if (lines !== 0 && scrollHelpByLines(lines)) {
            event.preventDefault();
        }
    });

    // The wheel over the footer moves its help one line per notch: the usual wheel step is taller
    // than the footer and would skip lines.
    helpFooter.addEventListener('wheel', function (event) {
        if (event.deltaY !== 0 && scrollHelpByLines(event.deltaY > 0 ? 1 : -1)) {
            event.preventDefault();
        }
    });

    setToolsExpanded(true);
}());
