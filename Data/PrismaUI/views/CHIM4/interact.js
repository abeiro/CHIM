/* Interact chooser. Native code pushes a small view model in through window.chimInteract.setModel and the
   page sends back at most one choice or one cancel per request through window.chim4InteractCommand. The
   page decides nothing about what an action does: it shows what it is given, as plain text, and native
   code checks the echoed request and action again before acting. It stores, fetches and schedules nothing. */
(function () {
    'use strict';

    var VIEW_VERSION = 1;
    var COMMAND_FUNCTION = 'chim4InteractCommand';
    var TOKEN = /^[A-Za-z0-9_.:-]{1,64}$/;
    var MAX_JSON_LENGTH = 16384;
    var MAX_ACTIONS = 16;
    var MAX_TARGET_LENGTH = 96;
    var MAX_LABEL_LENGTH = 80;
    var MAX_DESCRIPTION_LENGTH = 280;
    var MAX_MESSAGE_LENGTH = 600;
    // An Enter press that was already on its way when the chooser appeared must not pick an action.
    var SELECT_ARM_DELAY_MS = 350;

    // States that may start a new request; the others only update the request already on screen.
    var OPENING_STATES = {opening: true, choosing: true, unavailable: true};
    var KNOWN_STATES = {opening: true, choosing: true, awaiting: true, result: true, unavailable: true, closed: true};
    var OUTCOME_LABELS = {succeeded: 'Done', failed: 'Could not complete', skipped: 'Skipped', cancelled: 'Cancelled'};

    var root = document.getElementById('chim-interact');
    var targetText = document.getElementById('interact-target');
    var statusText = document.getElementById('interact-status');
    var actionList = document.getElementById('interact-actions');
    var outcomeBox = document.getElementById('interact-outcome');
    var outcomeLabel = document.getElementById('interact-outcome-label');
    var outcomeMessage = document.getElementById('interact-outcome-message');
    var hintText = root.querySelector('.interact-hint');
    var cancelButton = document.getElementById('interact-cancel');
    var closeButton = document.getElementById('interact-close');

    var requestId = '';
    var viewState = 'closed';
    var actionIds = [];
    var shownActions = [];
    var chosenActionId = '';
    var chosenLabel = '';
    var choiceSent = false;
    var openedAt = 0;

    // Keeps a native string only when it is present, short enough and not blank.
    function boundedText(value, maxLength) {
        if (typeof value !== 'string' || value.length > maxLength) { return null; }
        var trimmed = value.trim();
        return trimmed.length > 0 ? trimmed : null;
    }

    // Reads the action list. Any malformed, oversized or repeated entry rejects the whole model, so the
    // player never sees a partial list that hides the action they expected.
    function readActions(list) {
        if (list === undefined) { return []; }
        if (!Array.isArray(list) || list.length > MAX_ACTIONS) { return null; }
        var seen = {};
        var actions = [];
        for (var index = 0; index < list.length; index += 1) {
            var entry = list[index];
            if (!entry || typeof entry !== 'object') { return null; }
            var label = boundedText(entry.label, MAX_LABEL_LENGTH);
            if (typeof entry.id !== 'string' || !TOKEN.test(entry.id) || seen[entry.id] || label === null) { return null; }
            var description = null;
            if (entry.description !== undefined && entry.description !== null && entry.description !== '') {
                description = boundedText(entry.description, MAX_DESCRIPTION_LENGTH);
                if (description === null) { return null; }
            }
            seen[entry.id] = true;
            actions.push({id: entry.id, label: label, description: description});
        }
        return actions;
    }

    // Reads a plugin-reported outcome. An unrecognised status is kept as "unknown" rather than dropped, so
    // the player still learns that the plugin answered.
    function readResult(result) {
        if (!result || typeof result !== 'object') { return {status: 'unknown', message: null}; }
        var status = typeof result.status === 'string' && OUTCOME_LABELS.hasOwnProperty(result.status)
            ? result.status : 'unknown';
        return {status: status, message: boundedText(result.message, MAX_MESSAGE_LENGTH)};
    }

    // Validates and normalises a model. Accepts the object itself or its JSON text; returns null when
    // anything required is missing or out of bounds.
    function readModel(input) {
        var model = input;
        if (typeof input === 'string') {
            if (input.length > MAX_JSON_LENGTH) { return null; }
            try { model = JSON.parse(input); } catch (error) { return null; }
        }
        if (!model || typeof model !== 'object' || model.v !== VIEW_VERSION) { return null; }
        if (typeof model.requestId !== 'string' || !TOKEN.test(model.requestId)) { return null; }
        if (typeof model.state !== 'string' || !KNOWN_STATES.hasOwnProperty(model.state)) { return null; }
        var actions = readActions(model.actions);
        if (actions === null) { return null; }
        var selected = typeof model.selectedActionId === 'string' && TOKEN.test(model.selectedActionId)
            ? model.selectedActionId : '';
        return {
            requestId: model.requestId,
            state: model.state,
            targetLabel: boundedText(model.targetLabel, MAX_TARGET_LENGTH),
            actions: actions,
            selectedActionId: selected,
            message: boundedText(model.message, MAX_MESSAGE_LENGTH),
            result: model.state === 'result' ? readResult(model.result) : null
        };
    }

    // Sends one small message to native code through the PrismaUI listener it registered.
    function send(kind, actionId) {
        if (typeof window[COMMAND_FUNCTION] !== 'function') { return; }
        var message = {v: VIEW_VERSION, requestId: requestId, kind: kind};
        if (actionId) { message.actionId = actionId; }
        window[COMMAND_FUNCTION](JSON.stringify(message));
    }

    // Removes everything from the panel, so a closed chooser never keeps an earlier target on the page.
    function hide() {
        viewState = 'closed';
        root.hidden = true;
        root.setAttribute('data-state', 'closed');
        targetText.textContent = '';
        statusText.textContent = '';
        actionList.textContent = '';
        outcomeLabel.textContent = '';
        outcomeMessage.textContent = '';
        actionIds = [];
    }

    // The list entries currently on screen, in order.
    function options() {
        return Array.prototype.slice.call(actionList.querySelectorAll('.interact-action'));
    }

    // Moves keyboard focus to one list entry and marks it as the current choice for screen readers.
    function focusOption(option) {
        var all = options();
        for (var index = 0; index < all.length; index += 1) {
            var current = all[index] === option;
            all[index].setAttribute('aria-selected', current ? 'true' : 'false');
            all[index].tabIndex = current ? 0 : -1;
        }
        option.focus();
        if (typeof option.scrollIntoView === 'function') { option.scrollIntoView({block: 'nearest'}); }
    }

    // Builds the action list with text nodes only; labels and descriptions are never parsed as markup.
    function renderActions(actions) {
        actionList.textContent = '';
        actionIds = [];
        actions.forEach(function (action, index) {
            var item = document.createElement('li');
            item.className = 'interact-action';
            item.id = 'interact-action-' + index;
            item.setAttribute('role', 'option');
            item.setAttribute('aria-selected', 'false');
            item.setAttribute('data-action-index', String(index));
            item.tabIndex = -1;
            var label = document.createElement('span');
            label.className = 'interact-action-label';
            label.textContent = action.label;
            item.appendChild(label);
            if (action.description) {
                var description = document.createElement('span');
                description.className = 'interact-action-description';
                description.textContent = action.description;
                item.appendChild(description);
            }
            actionList.appendChild(item);
            actionIds.push(action.id);
        });
    }

    // The label of the chosen action, for the waiting and outcome lines. Native code may name the action
    // itself; otherwise the page uses the one the player picked from the list it last showed.
    function actionLabel(id) {
        for (var index = 0; index < shownActions.length; index += 1) {
            if (shownActions[index].id === id) { return shownActions[index].label; }
        }
        return id === chosenActionId ? chosenLabel : '';
    }

    // Draws one state. Each state names its text, which part of the panel shows and where focus rests.
    function render(model) {
        var previousState = viewState;
        viewState = model.state;
        root.setAttribute('data-state', model.state);
        root.setAttribute('aria-busy', model.state === 'opening' || model.state === 'awaiting' ? 'true' : 'false');
        targetText.textContent = model.targetLabel || '';
        targetText.hidden = !model.targetLabel;
        outcomeBox.hidden = true;
        outcomeBox.removeAttribute('data-outcome');
        actionList.hidden = true;
        cancelButton.textContent = 'Cancel';
        closeButton.setAttribute('aria-label', 'Cancel');

        if (model.state === 'opening') {
            statusText.textContent = model.message || 'Finding what you can do…';
            hintText.textContent = 'Esc close';
            if (previousState !== 'opening') { cancelButton.focus(); }
            return;
        }
        if (model.state === 'unavailable') {
            statusText.textContent = model.message || 'Interact actions are not available right now.';
            hintText.textContent = 'Enter or Esc close';
            cancelButton.textContent = 'Close';
            closeButton.setAttribute('aria-label', 'Close');
            cancelButton.focus();
            return;
        }
        if (model.state === 'choosing') {
            shownActions = model.actions;
            renderActions(model.actions);
            if (model.actions.length === 0) {
                statusText.textContent = model.message || 'Nothing to do with this target.';
                hintText.textContent = 'Enter or Esc close';
                cancelButton.textContent = 'Close';
                closeButton.setAttribute('aria-label', 'Close');
                cancelButton.focus();
                return;
            }
            statusText.textContent = model.message || 'Choose an action.';
            hintText.textContent = '↑↓ choose · Enter select · Esc cancel';
            actionList.hidden = false;
            focusOption(options()[0]);
            return;
        }

        var label = actionLabel(model.selectedActionId || chosenActionId);
        if (model.state === 'awaiting') {
            statusText.textContent = model.message || (label ? label + '…' : 'Working…');
            hintText.textContent = 'Esc cancel';
            cancelButton.focus();
            return;
        }
        // Plugin-reported outcome: the label comes from a fixed table, the message only from native code.
        var outcome = model.result;
        statusText.textContent = label;
        outcomeBox.hidden = false;
        outcomeBox.setAttribute('data-outcome', outcome.status);
        outcomeLabel.textContent = outcome.status === 'unknown' ? 'Outcome unknown' : OUTCOME_LABELS[outcome.status];
        outcomeMessage.textContent = outcome.message
            || (outcome.status === 'unknown' ? 'The action reported a result CHIM does not recognise.' : '');
        outcomeMessage.hidden = !outcomeMessage.textContent;
        hintText.textContent = 'Enter or Esc close';
        cancelButton.textContent = 'Close';
        closeButton.setAttribute('aria-label', 'Close');
        cancelButton.focus();
    }

    // Sends the player's one choice for this request. Further presses find nothing to send; the panel
    // shows the waiting line at once and native code replaces it with its own awaiting or result state.
    function choose(index) {
        if (viewState !== 'choosing' || choiceSent || index < 0 || index >= actionIds.length) { return; }
        if (Date.now() - openedAt < SELECT_ARM_DELAY_MS) { return; }
        choiceSent = true;
        chosenActionId = actionIds[index];
        chosenLabel = shownActions[index].label;
        send('select', chosenActionId);
        render({state: 'awaiting', targetLabel: targetText.textContent, actions: [], selectedActionId: '', message: null});
    }

    // Asks native code to close the chooser, then retires the page so a second press sends nothing.
    function cancel() {
        if (viewState === 'closed') { return; }
        send('cancel');
        hide();
    }

    // Native entry point. A different request replaces the one on screen only when it opens a chooser;
    // awaiting, result and closed models must name the request already shown, so a late answer from an
    // earlier request can never land on a new one. A request the player closed stays closed, and once a
    // choice is sent the same request cannot be shown as a fresh list again.
    function setModel(input) {
        var model = readModel(input);
        if (model === null) { return false; }
        var sameRequest = model.requestId === requestId;
        if (!sameRequest && !OPENING_STATES[model.state]) { return false; }
        if (sameRequest && viewState === 'closed') { return false; }
        if (sameRequest && choiceSent && (model.state === 'opening' || model.state === 'choosing')) { return false; }
        if (model.state === 'closed') {
            hide();
            return true;
        }
        if (!sameRequest || (model.state === 'choosing' && viewState !== 'choosing')) {
            openedAt = Date.now();
        }
        if (!sameRequest) {
            requestId = model.requestId;
            shownActions = [];
            chosenActionId = '';
            chosenLabel = '';
            choiceSent = false;
        }
        root.hidden = false;
        render(model);
        return true;
    }

    window.chimInteract = {version: VIEW_VERSION, setModel: setModel};
    window.chim4InteractVersion = VIEW_VERSION;

    actionList.addEventListener('click', function (event) {
        var option = event.target.closest ? event.target.closest('.interact-action') : null;
        if (option) { choose(Number(option.getAttribute('data-action-index'))); }
    });
    actionList.addEventListener('mousemove', function (event) {
        var option = event.target.closest ? event.target.closest('.interact-action') : null;
        if (option && document.activeElement !== option) { focusOption(option); }
    });
    cancelButton.addEventListener('click', cancel);
    closeButton.addEventListener('click', cancel);

    // A click beside the panel must not take the keyboard away from the chooser.
    root.addEventListener('mousedown', function (event) {
        var target = event.target;
        if (target !== cancelButton && target !== closeButton && !(target.closest && target.closest('.interact-action'))) {
            event.preventDefault();
        }
    });

    // Escape always cancels. Arrows, Home and End move through the list; Tab cycles list, Cancel and Close
    // without leaving the panel; Enter and Space press whatever has focus. While the panel is opening or
    // waiting on an action, Enter does nothing, so a repeated select press cannot turn into a cancel.
    document.addEventListener('keydown', function (event) {
        if (viewState === 'closed') { return; }
        var key = event.key;
        if (key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            cancel();
            return;
        }
        var all = actionList.hidden ? [] : options();
        var focusedIndex = all.indexOf(document.activeElement);
        if (key === 'Enter' || key === ' ' || key === 'Spacebar') {
            event.preventDefault();
            if (viewState === 'opening' || viewState === 'awaiting') { return; }
            if (focusedIndex >= 0) { choose(focusedIndex); }
            else if (document.activeElement === cancelButton || document.activeElement === closeButton) { cancel(); }
            else if (viewState !== 'choosing') { cancel(); }
            return;
        }
        if (all.length > 0 && (key === 'ArrowDown' || key === 'ArrowUp' || key === 'Home' || key === 'End')) {
            event.preventDefault();
            var next = key === 'Home' ? 0
                : key === 'End' ? all.length - 1
                : focusedIndex < 0 ? (key === 'ArrowDown' ? 0 : all.length - 1)
                : (focusedIndex + (key === 'ArrowDown' ? 1 : -1) + all.length) % all.length;
            focusOption(all[next]);
            return;
        }
        if (key === 'Tab') {
            event.preventDefault();
            var current = all.filter(function (option) { return option.tabIndex === 0; })[0] || all[0];
            var stops = (current ? [current] : []).concat([cancelButton, closeButton]);
            var index = stops.indexOf(document.activeElement);
            var target = stops[index < 0 ? 0 : (index + (event.shiftKey ? -1 : 1) + stops.length) % stops.length];
            if (all.indexOf(target) >= 0) { focusOption(target); } else { target.focus(); }
        }
    });
}());
