/*
 * CHIM Actions behaviour. The page never contacts the server: the plugin reads what is shown and is
 * the only one that can save.
 *
 * Web -> native: window.chim4ActionsCommand(json), registered by the plugin, with
 *   {"action": "close", "opening"}                                 Esc or the close button
 *   {"action": "save", "opening", "write", "kind": "mode", "mode"}  an LLM Profiles button
 *   {"action": "save", "opening", "write", "kind": "assign", "profile"}  an Assign Profile button
 *   {"action": "chat", "opening"}                                  Standard Chat: close, then CHIM Chat (NPCs)
 *   {"action": "narrator" | "director", "opening"}                 Narrator / Director Mode: close, then CHIM
 *                                                                  Chat with the narrator, or with Direct armed
 *   {"action": "soulgaze", "opening"}                              Soulgaze: close, then capture the scene
 *   {"action": "wait" | "follow", "opening"}                       Wait Here / Follow Me: close, then order the
 *                                                                  NPC the menu opened on
 *   {"action": "halt", "opening"}                                  Halt all AI Actions: close, stop replies and
 *                                                                  end every order CHIM holds
 *   {"action": "questManager" | "backgroundLife", "opening"}       AI Quest Manager / Background Life: close,
 *                                                                  then the server's AI Quest Manager page in the
 *                                                                  Server browser, or CHIM's Background Life page
 * opening is the one of the last chim4ActionsSetState; write is a number that grows with each save.
 * The plugin closes the menu for every command but "save" whether or not it can go on.
 * Native -> web:
 *   window.chim4ActionsSetState(json) {"opening", "write", "status", "canSave", "fenced", "actions", "data"}
 *     actions {"chat", "soulgaze", "soulgazeReason", "listener", "narrator", "narratorReason", "director",
 *     "halt", "orders", "ordersReason"} says which commands this opening offers: soulgaze is true only
 *     while an NPC who would answer was found as the menu opened (listener is its name); narrator only
 *     while a private narrator is selected; orders only for a registered NPC under the crosshair in a
 *     game with companion orders. The reasons say why not. None of them needs a server read.
 *     status is "loading", "ready", "error" or "closed". data of "ready" holds "mode", and for an NPC
 *     under the crosshair "target" {"name", "registered", "profileId", "locked"} and "slots"
 *     [{"slot", "id", "label"}]. canSave is false while the plugin cannot save. write is the number
 *     of the plugin's last save, so a reloaded page continues from it. fenced {"mode", "target"} is
 *     true for a value whose earlier save has an unknown outcome and that no later opening has read.
 *   window.chim4ActionsSaveResult(json) {"opening", "write", "outcome"}
 *     outcome is "saved", "conflict", "refused", "not_sent", "unknown", "unreconciled", "unavailable",
 *     "busy" or "invalid".
 * A state or result of another opening, or of another save, is ignored.
 * The mode is saved only while the value this menu read is still stored. The server does not check
 * the profile an NPC had before: the last assignment wins.
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the menu: a page of another version is never focused.
    window.chim4ActionsVersion = 5;

    // A receipt as the plugin writes it: a whole number above 0 as text, never longer than 20 digits.
    var NUMBER_PATTERN = /^[1-9][0-9]{0,19}$/;
    var MODES = ['standard', 'fast', 'powerful', 'experimental', 'rotate'];
    var DEFAULT_HELP = 'Hover or focus any option to see details';
    var NO_SAVE_REASON = 'Shown from the server. Changing it here needs a plugin update that can save settings.';
    var STALE_REASON = 'Close and reopen the menu to see what is stored.';
    var FENCED_REASON = 'An earlier save was not confirmed. Close and reopen the menu to read what is stored.';
    var SOULGAZE_HELP = 'Full soulgaze scene description';
    // What the footer says once a handoff button was pressed, and what is offered before any state.
    var HANDOFF_TEXT = {
        chat: 'Opening CHIM Chat...',
        narrator: 'Opening CHIM Chat with your narrator...',
        director: 'Opening CHIM Chat in Director Mode...',
        soulgaze: 'Closing the menu to capture the scene...',
        wait: 'Closing the menu to give the order...',
        follow: 'Closing the menu to give the order...',
        halt: 'Closing the menu and halting every CHIM order...',
        questManager: 'Opening the AI Quest Manager server page...',
        backgroundLife: 'Opening Background Life...'
    };
    var NO_ACTIONS = {chat: false, soulgaze: false, soulgazeReason: '', listener: '', narrator: false, narratorReason: '',
        director: false, halt: false, orders: false, ordersReason: ''};
    // What the footer says for each way a save can end without being stored for certain.
    var OUTCOME_TEXT = {
        conflict: 'Not saved: the value changed elsewhere. Close and reopen the menu.',
        refused: 'Not saved: the server refused the change.',
        not_sent: 'Not saved: the request was not sent. Try again.',
        unknown: 'The server did not confirm the save. It may or may not be stored.',
        unreconciled: 'Not saved: an earlier save was not confirmed. Close and reopen the menu.',
        unavailable: 'Not saved: this plugin version cannot save settings.',
        busy: 'Not saved: another save is still running.',
        invalid: 'Not saved: the plugin did not accept the change.'
    };
    var ROTATE_REFUSED_TEXT = 'Not saved: the server refused Rotate. An older CHIM server may not offer NPC role rotation.';

    var modal = document.getElementById('settings-modal');
    var closeButton = document.getElementById('menu-close');
    var footer = document.getElementById('hover-description');
    var llmNote = document.getElementById('llm-note');
    var assignGroup = document.getElementById('npc-settings');
    var assignNote = document.getElementById('assign-note');
    // The rows of Companions, Diaries and Dynamic profiles that act on the NPC under the crosshair.
    var targetRows = Array.prototype.slice.call(document.querySelectorAll('[data-target-only]'));
    var targetNames = Array.prototype.slice.call(document.querySelectorAll('.target-name'));
    // The compact help beside the control; help_tip.js is missing only in a broken install.
    var helpTip = typeof window.ChimHelpTip === 'function' ? new window.ChimHelpTip(modal) : null;
    var modeButtons = Array.prototype.slice.call(document.querySelectorAll('[data-mode]'));
    var slotButtons = Array.prototype.slice.call(document.querySelectorAll('[data-slot]'));
    var commandButtons = Array.prototype.slice.call(document.querySelectorAll('[data-command]'));

    // Receipts of the plugin; '' before the first opening.
    var opening = '';
    var write = '';
    var active = false;
    var retired = false;
    var status = 'loading';
    var canSave = false;
    var data = null;
    // The save waiting for its result: {write, kind, value, button}.
    var saving = null;
    // True after a save with an unknown outcome: what is shown may no longer be what is stored.
    var stale = false;
    // What the plugin still holds back after an unconfirmed save: {mode, target}.
    var fenced = {mode: false, target: false};
    // The handoffs the plugin offers in this opening: {chat, soulgaze, soulgazeReason, listener}.
    var actions = NO_ACTIONS;
    var focusedControl = null;

    // True when left is a later receipt than right. Compared as text, by length and then digit by
    // digit, so numbers too large for JavaScript keep their precision.
    function isNewer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // The receipt after argNumber, as text; '1' after ''.
    function nextNumber(argNumber) {
        var digits = argNumber.split('');
        var index = digits.length - 1;
        while (index >= 0 && digits[index] === '9') {
            digits[index--] = '0';
        }
        if (index < 0) {
            digits.unshift('1');
        } else {
            digits[index] = String(Number(digits[index]) + 1);
        }
        return digits.join('');
    }

    // Sends one command of this opening to the plugin. Outside the game the function is missing.
    // Once a close or a handoff was taken the opening is retired: nothing more is sent from it, so
    // Esc and the close button do not close it a second time.
    function sendCommand(command) {
        if (!active || retired || typeof window.chim4ActionsCommand !== 'function') {
            return false;
        }
        command.opening = opening;
        try {
            window.chim4ActionsCommand(JSON.stringify(command));
            return true;
        } catch (error) {
            return false;
        }
    }

    // Marks a button as usable, or as shown but not usable with the reason the footer gives. The
    // button stays focusable either way, so keyboard and mouse both reach its explanation.
    function setAvailable(button, reason) {
        button.reason = reason || '';
        button.setAttribute('aria-disabled', reason ? 'true' : 'false');
        button.classList.toggle('is-unavailable', !!reason);
    }

    // Marks the choice in use, for the eye and for screen readers.
    function setActive(button, isActive) {
        button.classList.toggle('is-active', isActive);
        button.setAttribute('aria-pressed', isActive ? 'true' : 'false');
    }

    // The footer text of a control: its description, then why it cannot be used.
    function helpFor(element) {
        while (element && element !== document) {
            if (element.getAttribute && element.getAttribute('data-help')) {
                var text = element.getAttribute('data-help');
                return element.reason ? text + ' - Unavailable: ' + element.reason : text;
            }
            element = element.parentNode;
        }
        return '';
    }

    // Shows help for the element under the mouse, else for the focused control, else the resting line.
    // The state classes give the line its colour from the theme, which a theme pack can change. The
    // same text shows in the compact tip beside the control it belongs to.
    function showHelpFor(element) {
        var own = helpFor(element);
        var text = own || helpFor(focusedControl);
        if (helpTip) { helpTip.show(own ? element.closest('[data-help]') : focusedControl, text); }
        footer.textContent = text || DEFAULT_HELP;
        footer.classList.toggle('is-help-active', !!text);
        footer.classList.toggle('is-help-idle', !text);
        footer.classList.remove('error');
    }

    // Shows the outcome of a save, or why a click did nothing, in the announced footer line. An error
    // takes the error state only; any other outcome is shown like help.
    function announce(text, isError) {
        footer.textContent = text;
        footer.classList.toggle('is-help-active', !isError);
        footer.classList.remove('is-help-idle');
        footer.classList.toggle('error', !!isError);
    }

    // Why one of the two server-backed groups ('mode' or 'target') cannot be changed right now; ''
    // when it can.
    function saveBlockReason(group) {
        if (status === 'loading') { return 'Loading from the server.'; }
        if (status !== 'ready') { return 'The server could not be read. Close and reopen the menu to try again.'; }
        if (stale) { return STALE_REASON; }
        if (fenced[group]) { return FENCED_REASON; }
        if (!canSave) { return NO_SAVE_REASON; }
        return saving ? 'A save is running.' : '';
    }

    // Why a handoff button ('chat' or 'soulgaze') cannot be used right now; '' when it can. The two
    // do not wait for the server, so they stay usable while it loads or could not be read.
    function handoffBlockReason(name) {
        if (!active) { return 'The menu is not open.'; }
        if (saving) { return 'A save is running.'; }
        if (name === 'chat') { return actions.chat ? '' : 'CHIM Chat cannot be opened from here right now.'; }
        if (name === 'director') { return actions.director ? '' : 'CHIM Chat cannot be opened from here right now.'; }
        if (name === 'narrator') { return actions.narrator ? '' : (actions.narratorReason || 'No private narrator is ready.'); }
        if (name === 'halt') { return actions.halt ? '' : 'Halt is unavailable right now.'; }
        // The Server browser and the Background Life page check the game themselves once the menu has closed.
        if (name === 'questManager' || name === 'backgroundLife') { return ''; }
        if (name === 'wait' || name === 'follow') {
            return actions.orders ? '' : (actions.ordersReason || 'Companion orders are unavailable here.');
        }
        return actions.soulgaze ? '' : (actions.soulgazeReason || 'Soulgaze is unavailable here.');
    }

    // Draws the command buttons, then the LLM Profiles and Assign Profile groups, from the last state.
    function render() {
        var ready = status === 'ready' && data;
        var target = ready && data.target ? data.target : null;
        commandButtons.forEach(function (button) {
            var name = button.getAttribute('data-command');
            setAvailable(button, handoffBlockReason(name));
            if (name === 'soulgaze') {
                button.setAttribute('data-help', SOULGAZE_HELP + (actions.soulgaze && actions.listener ? ', for ' + actions.listener + ' to comment on' : ''));
            }
        });
        modeButtons.forEach(function (button) {
            setActive(button, !!ready && data.mode === button.getAttribute('data-mode'));
            setAvailable(button, saveBlockReason('mode'));
        });
        llmNote.hidden = status !== 'error' && !(ready && !canSave);
        llmNote.textContent = status === 'error' ? 'The active mode could not be read from the server.' : NO_SAVE_REASON;
        llmNote.classList.toggle('error', status === 'error');

        assignGroup.hidden = !target;
        targetRows.forEach(function (row) { row.hidden = !target; });
        if (!target) {
            return;
        }
        document.getElementById('npc-name').textContent = target.name;
        targetNames.forEach(function (name) { name.textContent = target.name; });
        assignNote.hidden = target.registered && !target.locked;
        assignNote.textContent = !target.registered ? target.name + ' is not a CHIM NPC in this game.'
            : 'This NPC\'s profile is locked. Unlock it in Settings, CHIM NPCs.';
        slotButtons.forEach(function (button) {
            var slot = Number(button.getAttribute('data-slot'));
            var profile = null;
            (target.registered ? data.slots : []).forEach(function (candidate) {
                if (candidate.slot === slot) { profile = candidate; }
            });
            button.profileId = profile ? profile.id : 0;
            button.querySelector('.profile-name').textContent = profile ? (profile.label || 'Profile ' + slot) : 'Profile ' + slot;
            setActive(button, !!profile && target.profileId === profile.id);
            setAvailable(button, !target.registered ? 'Only NPCs that CHIM manages in this game have a profile.'
                : !profile ? 'No profile uses slot ' + slot + '.'
                : target.locked ? 'This NPC\'s profile is locked.' : saveBlockReason('target'));
        });
    }

    // True when the state names the fields this page reads, with the types it expects.
    function isValidData(candidate) {
        if (!candidate || typeof candidate !== 'object' || MODES.indexOf(candidate.mode) < 0) {
            return false;
        }
        var target = candidate.target;
        if (target === null || target === undefined) {
            return true;
        }
        if (typeof target !== 'object' || typeof target.name !== 'string' || typeof target.registered !== 'boolean') {
            return false;
        }
        if (!target.registered) {
            return true;
        }
        return Array.isArray(candidate.slots) && candidate.slots.length <= 4 && typeof target.locked === 'boolean'
            && (target.profileId === null || typeof target.profileId === 'number')
            && candidate.slots.every(function (slot) {
                return slot && typeof slot.slot === 'number' && typeof slot.id === 'number' && typeof slot.label === 'string';
            });
    }

    // Takes the state the plugin sends. A newer opening starts the menu afresh; a closed or older
    // opening can never fill it again, even after a delay between the plugin and the page.
    window.chim4ActionsSetState = function (json) {
        var state;
        try { state = JSON.parse(json); } catch (error) { return; }
        if (!state || typeof state.opening !== 'string' || !NUMBER_PATTERN.test(state.opening)
            || ['loading', 'ready', 'error', 'closed'].indexOf(state.status) < 0) {
            return;
        }
        if (isNewer(state.opening, opening)) {
            if (state.status !== 'loading') { return; }
            opening = state.opening;
            active = true;
            retired = false;
            saving = null;
            stale = false;
            modal.querySelector('.modal-content').scrollTop = 0;
            modal.querySelector('.setting-btn').focus();
        } else if (state.opening !== opening || !active || (retired && state.status !== 'closed')) {
            return;
        }
        // The plugin's save number outlives a page reload, so the page continues from it.
        if (typeof state.write === 'string' && (state.write === '0' || NUMBER_PATTERN.test(state.write))
            && isNewer(state.write === '0' ? '' : state.write, write)) {
            write = state.write;
        }
        canSave = state.canSave === true;
        fenced = {mode: !!state.fenced && state.fenced.mode === true, target: !!state.fenced && state.fenced.target === true};
        // Only exact values are taken: a state without "actions" offers neither handoff.
        var offered = state.actions && typeof state.actions === 'object' ? state.actions : NO_ACTIONS;
        actions = {chat: offered.chat === true, soulgaze: offered.soulgaze === true,
            soulgazeReason: typeof offered.soulgazeReason === 'string' ? offered.soulgazeReason : '',
            listener: typeof offered.listener === 'string' ? offered.listener : '',
            narrator: offered.narrator === true, narratorReason: typeof offered.narratorReason === 'string' ? offered.narratorReason : '',
            director: offered.director === true, halt: offered.halt === true, orders: offered.orders === true,
            ordersReason: typeof offered.ordersReason === 'string' ? offered.ordersReason : ''};
        status = state.status;
        data = null;
        if (status === 'closed') {
            active = false;
        } else if (status === 'ready') {
            if (isValidData(state.data)) { data = state.data; } else { status = 'error'; }
        }
        render();
        showHelpFor(focusedControl);
    };

    // Takes the outcome of the save this page is waiting for; any other is ignored.
    window.chim4ActionsSaveResult = function (json) {
        var result;
        try { result = JSON.parse(json); } catch (error) { return; }
        if (!result || !active || retired || result.opening !== opening || !saving || result.write !== saving.write) {
            return;
        }
        var finished = saving;
        saving = null;
        finished.button.classList.remove('is-busy');
        if (result.outcome === 'saved' && data) {
            if (finished.kind === 'mode') { data.mode = finished.value; } else { data.target.profileId = finished.value; }
            render();
            announce('Saved.', false);
            return;
        }
        // Only a confirmed save changes what is shown. An unknown outcome also stops further saves.
        stale = result.outcome === 'unknown' || result.outcome === 'unreconciled' || result.outcome === 'conflict';
        render();
        // A server without role rotation refuses Rotate like any other value it does not know.
        var rotateRefused = result.outcome === 'refused' && finished.kind === 'mode' && finished.value === 'rotate';
        announce(rotateRefused ? ROTATE_REFUSED_TEXT : OUTCOME_TEXT[result.outcome] || OUTCOME_TEXT.unknown, true);
    };

    // Starts one save. The button shows it is working; nothing else changes until the result arrives.
    function startSave(button, kind, value) {
        var command = {action: 'save', write: nextNumber(write), kind: kind};
        command[kind === 'mode' ? 'mode' : 'profile'] = value;
        write = command.write;
        saving = {write: command.write, kind: kind, value: value, button: button};
        button.classList.add('is-busy');
        render();
        announce('Saving...', false);
        if (!sendCommand(command)) {
            saving = null;
            button.classList.remove('is-busy');
            render();
            announce(OUTCOME_TEXT.not_sent, true);
        }
    }

    // Hands over to the plugin, which closes this menu first. Like closing, it retires the menu, so
    // nothing more is sent from it; the plugin's "closed" state follows.
    function startHandoff(name) {
        if (sendCommand({action: name})) {
            retired = true;
            announce(HANDOFF_TEXT[name], false);
        } else {
            announce('The plugin did not take the command. Close the menu and try again.', true);
        }
    }

    // One listener for every action button: an unavailable one only explains itself.
    modal.addEventListener('click', function (event) {
        var button = event.target.closest ? event.target.closest('.setting-btn') : null;
        if (!button || !active || retired) {
            return;
        }
        if (button.getAttribute('aria-disabled') === 'true') {
            announce('Unavailable: ' + (button.reason || 'not offered by CHIM 4.'), true);
        } else if (button.hasAttribute('data-command')) {
            startHandoff(button.getAttribute('data-command'));
        } else if (button.hasAttribute('data-mode')) {
            if (data && data.mode !== button.getAttribute('data-mode')) { startSave(button, 'mode', button.getAttribute('data-mode')); }
        } else if (button.hasAttribute('data-slot') && button.profileId) {
            if (data && data.target.profileId !== button.profileId) { startSave(button, 'assign', button.profileId); }
        }
    });

    // Esc and the close button give the keyboard back to the game through the plugin.
    function closeMenu() {
        if (sendCommand({action: 'close'})) {
            retired = true;
        }
    }
    closeButton.addEventListener('click', closeMenu);
    document.addEventListener('keydown', function (event) {
        // The key code is checked as well: the in-game browser does not always report the key name.
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            closeMenu();
        }
    });

    // Footer help follows the mouse and the control with keyboard focus, as in the original.
    modal.addEventListener('mouseover', function (event) { showHelpFor(event.target); });
    modal.addEventListener('mouseleave', function () { showHelpFor(null); });
    modal.addEventListener('focusin', function (event) {
        focusedControl = event.target;
        showHelpFor(event.target);
    });
    modal.addEventListener('focusout', function () {
        focusedControl = null;
        showHelpFor(null);
    });

    // Actions CHIM 4 does not offer are fixed in the page: each carries its reason, or its group's.
    // A handoff button is drawn from the plugin's state instead.
    Array.prototype.forEach.call(document.querySelectorAll('.setting-btn'), function (button) {
        var group = button.parentNode.getAttribute('data-group-reason');
        var reason = button.getAttribute('data-reason') || group;
        if (reason && !button.hasAttribute('data-command')) {
            setAvailable(button, reason);
        }
    });
    render();
}());
