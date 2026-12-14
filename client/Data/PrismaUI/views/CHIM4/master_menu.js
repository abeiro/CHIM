/*
 * CHIM 4 menu behaviour. The menu is laid out like the original CHIM master menu and lists only what
 * CHIM 4 offers. It runs nothing itself: every button asks the plugin, which decides.
 *
 * Web -> native: window.chim4MasterMenuCommand(json), registered by the plugin, with
 *   {"action": "chat", "opening"}       the CHIM Chat button: the menu closes and the chat opens
 *   {"action": "utilities", "opening"}  the Utilities button under Tools: the menu closes and the
 *                                       Utilities window opens
 *   {"action": "browserHome", "opening"}  the Server Home button: the menu closes and the server
 *                                       home page opens in the player's web browser
 *   {"action": "configureNpc", "opening"}  the Configure NPC button: the menu closes and CHIM Settings opens
 *                                       on the NPC editor of the NPC looked at when the menu opened
 *   {"action": "customLocation", "opening"}  the Custom Location button: the menu closes and the
 *                                       Utilities window opens on its Custom location card alone
 *   {"action": "diaries", "opening"}    the Diaries button: the menu closes and CHIM's read-only
 *                                       Diaries page opens
 *   {"action": "backgroundLife", "opening"}  the Background Life button: the menu closes and CHIM's
 *                                       Background Life page opens
 *   {"action": "infoHud", "opening"}    the Info HUD switch: the passive Info HUD is turned on or
 *                                       off; the menu stays open and shows the new state
 *   {"action": "interact", "opening"}   the Interact button: the menu closes and the plugin opens the
 *                                       chooser for the reference under the crosshair
 *   {"action": "settings", "opening"}   the Settings button: the menu closes and Settings opens
 *   {"action": "context", "opening"}   the Context Window switch: shows or hides the passive Recent
 *                                       Context viewer; the menu stays open
 *   {"action": "close", "opening"}      Esc or the close button
 * opening is the one given by the last chim4MasterMenuSetState; the plugin ignores a command of an
 * earlier opening, so a click that arrives after the menu closed does nothing.
 * Native -> web:
 *   {"action": "objectNpcCreate", "opening", "name", "bio"}  Make this an NPC's button: the item under the crosshair
 *                                       when the menu opened becomes an NPC; the menu closes once it is queued
 *   window.chim4MasterMenuSetState(json) {"opening", "contextVisible", "infoHudVisible", "server", "version",
 *     "objectNpc": {"item", "reason", "open"}}: the item's name, or why there is none, and whether the menu opens on
 *     the Make this an NPC section (the power).
 *     server is true while the plugin is connected to the CHIM server; it is shown under the title.
 *     sent when the menu opens and after the switch changed; opening is a whole number above 0 as
 *     text, the two flags say whether the Recent Context and the Info HUD are on, and version is the
 *     plugin version for the footer. A malformed state, or one of an earlier opening, is ignored.
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the menu: a page of another version is never focused.
    window.chim4MasterMenuVersion = 16;

    // An opening as the plugin writes it: a whole number above 0 as text, never longer than 20 digits.
    var NUMBER_PATTERN = /^[1-9][0-9]{0,19}$/;
    var DEFAULT_HELP = 'Choose a menu or toggle a display.';
    // Longest version text shown; the plugin's is far shorter ("1.2.3.0 (abc1234)").
    var MAX_VERSION_LENGTH = 64;

    var modal = document.getElementById('master-modal');
    var closeButton = document.getElementById('menu-close');
    var chatButton = document.getElementById('chim-chat-button');
    var contextButton = document.getElementById('context-window-button');
    var contextState = document.getElementById('context-window-state');
    var contextHelp = document.getElementById('context-help');
    var utilitiesButton = document.getElementById('utilities-button');
    var footerHelp = document.getElementById('hover-description');
    var versionLine = document.getElementById('plugin-version');
    var serverLine = document.getElementById('master-menu-server');
    // Make this an NPC: its section replaces the menu's buttons until Back.
    var menuGroup = document.querySelector('#master-modal .modal-content > .settings-group');
    var objectPanel = document.getElementById('object-npc-panel');
    var objectItem = document.getElementById('object-npc-item');
    var objectName = document.getElementById('object-npc-name');
    var objectBio = document.getElementById('object-npc-bio');
    var objectCreate = document.getElementById('object-npc-create');
    var objectState = {item: '', reason: ''};

    // Shows the Make this an NPC section, or the menu's buttons again.
    function showObjectNpc(open) {
        objectPanel.hidden = !open;
        menuGroup.hidden = open;
        if (open) {
            objectItem.textContent = objectState.item || objectState.reason;
            objectItem.classList.toggle('is-missing', !objectState.item);
            objectCreate.disabled = !objectState.item;
            (objectState.item ? objectName : document.getElementById('object-npc-back')).focus();
        } else {
            document.getElementById('object-npc-button').focus();
        }
    }
    // The passive displays besides the Recent Context, each with its On/Off word and spoken help.
    var displayButtons = {
        infoHud: {
            button: document.getElementById('info-hud-button'),
            state: document.getElementById('info-hud-state'),
            help: document.getElementById('info-hud-help'),
            name: 'CHIM Info HUD'
        }
    };

    // Opening given by the plugin when the menu last opened; '' before the first opening.
    var opening = '';
    var creator = document.getElementById('creator-panel');
    var creatorButton = document.getElementById('creator-button');

    function closeCreator() {
        if (creator.hidden) return;
        window.ChimCharacterCreator.close();
        creator.hidden = true;
        modal.classList.remove('creating-character');
        menuGroup.hidden = false;
        creatorButton.focus();
    }

    function leaveCreator() {
        if (!window.ChimCharacterCreator.mayLeave()) return;
        sendCommand('creatorBack');
        closeCreator();
    }

    creatorButton.addEventListener('click', function () {
        if (handedOver || !opening) return;
        menuGroup.hidden = true;
        creator.hidden = false;
        modal.classList.add('creating-character');
        window.ChimCharacterCreator.open(opening);
    });
    document.getElementById('creator-back').addEventListener('click', leaveCreator);
    // True once this opening asked for the chat or the Utilities window. Further clicks on the panel
    // buttons are then dropped, so a double click never asks twice. Closing always stays possible.
    var handedOver = false;
    // The control with keyboard focus, whose help shows when the mouse is not on another control.
    var focusedControl = null;

    // Sends one action of this opening to the plugin. Outside the game (a browser preview) the
    // plugin's function is missing and the action is only logged.
    function sendCommand(action, value) {
        if (typeof window.chim4MasterMenuCommand !== 'function') {
            console.log('chim4MasterMenuCommand', action);
            return;
        }
        if (opening === '') {
            return;
        }
        try {
            window.chim4MasterMenuCommand(JSON.stringify({action: action, opening: opening, value: value}));
        } catch (error) {
            console.log('chim4MasterMenuCommand failed');
        }
    }

    // Asks for the chat or the Utilities window, once per opening.
    function handOver(action) {
        if (handedOver) {
            return;
        }
        handedOver = true;
        sendCommand(action);
    }

    // True when newOpening is a later opening than current ('' before the first). Compared as text, by
    // length and then digit by digit, so numbers too large for JavaScript keep their precision.
    function isNewerOpening(newOpening, current) {
        if (newOpening.length !== current.length) {
            return newOpening.length > current.length;
        }
        return newOpening > current;
    }

    // Shows whether the passive Recent Context viewer is on, as the plugin reported it.
    function showContextVisible(visible) {
        contextButton.setAttribute('aria-pressed', visible ? 'true' : 'false');
        contextState.textContent = visible ? 'On' : 'Off';
        contextHelp.textContent = (visible ? 'Hide' : 'Show') + ' the Recent Context window';
    }

    // Shows whether a passive display is on, as the plugin reported it. Pressing the button still
    // closes the menu and switches the display, so the word tells the player what the press will undo.
    function showDisplayVisible(display, visible) {
        display.button.setAttribute('aria-pressed', visible ? 'true' : 'false');
        display.state.textContent = visible ? 'On' : 'Off';
        display.help.textContent = (visible ? 'Hide' : 'Show') + ' the ' + display.name;
    }

    // Finds the element that owns the help of an element: itself, or the nearest element around it.
    function helpOwner(element) {
        while (element && element !== document) {
            var helpId = element.getAttribute ? element.getAttribute('data-help-id') : null;
            if (helpId && document.getElementById(helpId)) {
                return element;
            }
            element = element.parentNode;
        }
        return null;
    }

    // Keep the footer on the focused control when the pointer leaves a button.
    function showHelpFor(element) {
        var owner = helpOwner(element) || helpOwner(focusedControl);
        var text = owner ? document.getElementById(owner.getAttribute('data-help-id')).textContent : '';
        footerHelp.textContent = text || DEFAULT_HELP;
        footerHelp.classList.toggle('is-help-active', !!text);
        footerHelp.classList.toggle('is-help-idle', !text);
    }

    var startup = document.getElementById('startup');
    var apiAddress = document.getElementById('startup-api');
    var socketAddress = document.getElementById('startup-url');
    var check = document.getElementById('startup-check');
    document.getElementById('startup-close').onclick = function () { sendCommand('close'); };
    check.onclick = function () { sendCommand('check'); };
    document.getElementById('startup-save-api').onclick = function () { sendCommand('saveApi', apiAddress.value); };
    document.getElementById('startup-save-url').onclick = function () { sendCommand('saveSocket', socketAddress.value); };

    // Refreshing health must never overwrite an address the player is editing.
    function showConnection(data) {
        var fresh = isNewerOpening(data.opening, opening);
        if (!fresh && (data.opening !== opening || startup.hidden)) { return; }
        var states = {
            checking: ['Checking…', 'Contacting the current server.'],
            offline: ['Offline', 'Start the CHIM server and check the API address.'],
            compatible: ['Connected', data.socket ? 'Ready to load a save.' : 'The API answered. Check the socket address and server worker.'],
            mismatch: ['Incompatible', 'Update the client and server to compatible versions.'],
            malformed: ['Unexpected reply', 'Check that the API address points to the CHIM server.'],
            legacy: ['Older server', 'The server answered without version details.']
        };
        var state = states[data.health] || states.offline;
        modal.hidden = true;
        startup.hidden = false;
        document.getElementById('startup-build').textContent = 'Client ' + data.build;
        document.getElementById('startup-health').textContent = state[0];
        document.getElementById('startup-health').dataset.state = data.health;
        document.getElementById('startup-socket').dataset.state = data.socket ? 'connected' : 'offline';
        document.getElementById('startup-socket').textContent = data.socket ? 'Connected' : 'Offline';
        document.getElementById('startup-version').textContent = data.version || '—';
        document.getElementById('startup-guide').textContent = state[1];
        check.disabled = data.health === 'checking';
        window.chimAnnounce('connection', data.opening + ':' + data.health + ':' + data.socket,
            'Server: ' + state[0] + '. ' + state[1], data.health !== 'compatible' && !check.disabled);
        if (fresh) {
            opening = data.opening;
            apiAddress.value = data.apiUrl;
            socketAddress.value = data.socketUrl;
            document.getElementById('startup-close').focus();
        }
        if (fresh || data.notice) {
            document.getElementById('startup-notice').textContent = data.notice || 'Load a save to manage characters and playthrough settings.';
        }
    }

    // Takes the state the plugin sends. A newer opening starts the menu afresh: the panel buttons work
    // again and the first button has the keyboard.
    window.chim4MasterMenuSetState = function (json) {
        var data;
        try {
            data = JSON.parse(json);
        } catch (error) {
            return;
        }
        if (data && data.startup === true && typeof data.opening === 'string' && NUMBER_PATTERN.test(data.opening)) {
            showConnection(data);
            return;
        }
        if (!data || typeof data !== 'object' || typeof data.opening !== 'string' || !NUMBER_PATTERN.test(data.opening)
            || typeof data.contextVisible !== 'boolean' || typeof data.infoHudVisible !== 'boolean' || typeof data.server !== 'boolean'
            || typeof data.version !== 'string' || !data.objectNpc || typeof data.objectNpc.item !== 'string'
            || typeof data.objectNpc.reason !== 'string' || typeof data.objectNpc.open !== 'boolean') {
            return;
        }
        objectState = {item: data.objectNpc.item.slice(0, 128), reason: data.objectNpc.reason.slice(0, 200)};
        if (isNewerOpening(data.opening, opening)) {
            closeCreator();
            opening = data.opening;
            startup.hidden = true;
            modal.hidden = false;
            handedOver = false;
            objectName.value = '';
            objectBio.value = '';
            chatButton.focus();
            showObjectNpc(data.objectNpc.open);
        } else if (data.opening !== opening) {
            return;
        }
        showContextVisible(data.contextVisible);
        showDisplayVisible(displayButtons.infoHud, data.infoHudVisible);
        serverLine.textContent = data.server ? 'Server: connected' : 'Server: not connected';
        serverLine.classList.toggle('is-offline', !data.server);
        // Shown as text only; an empty or over-long value leaves the line blank.
        versionLine.textContent = data.version !== '' && data.version.length <= MAX_VERSION_LENGTH ? 'CHIM ' + data.version : '';
        showHelpFor(focusedControl);
    };

    document.getElementById('object-npc-button').addEventListener('click', function () { showObjectNpc(true); });
    document.getElementById('object-npc-back').addEventListener('click', function () { showObjectNpc(false); });
    objectCreate.addEventListener('click', function () {
        if (handedOver || !objectState.item) {
            return;
        }
        if (objectName.value.trim() === '') {
            objectName.focus();
            return;
        }
        if (typeof window.chim4MasterMenuCommand !== 'function' || opening === '') {
            return;
        }
        window.chim4MasterMenuCommand(JSON.stringify({action: 'objectNpcCreate', opening: opening,
            name: objectName.value.trim(), bio: objectBio.value.trim()}));
    });

    chatButton.addEventListener('click', function () {
        handOver('chat');
    });

    utilitiesButton.addEventListener('click', function () {
        handOver('utilities');
    });
    // Configure NPC opens CHIM Settings on the NPC editor of the NPC looked at when the menu opened.
    document.getElementById('configure-npc-button').addEventListener('click', function () { handOver('configureNpc'); });
    // Custom Location opens the Utilities window on its Custom location card alone.
    document.getElementById('custom-location-button').addEventListener('click', function () { handOver('customLocation'); });


    // Server Home is a server page, handed over once per opening like the panels above.
    document.getElementById('browser-home-button').addEventListener('click', function () { handOver('browserHome'); });
    // Diaries and Background Life are CHIM's own pages, each handed over once per opening like the panels above.
    document.getElementById('diaries-button').addEventListener('click', function () { handOver('diaries'); });
    document.getElementById('background-life-button').addEventListener('click', function () { handOver('backgroundLife'); });
    // The Info HUD is a passive overlay: like the Context Window switch it waits for the plugin's answer and
    // the menu stays open.
    document.getElementById('info-hud-button').addEventListener('click', function () {
        if (!handedOver) {
            sendCommand('infoHud');
        }
    });
    // Settings is a child window, handed over once per opening like the panels above.
    // Interact hands over once per opening; the plugin reads the crosshair reference and opens the chooser.
    document.getElementById('interact-button').addEventListener('click', function () { handOver('interact'); });
    document.getElementById('settings-button').addEventListener('click', function () { handOver('settings'); });

    // The switch waits for the plugin's answer before it shows the new state.
    contextButton.addEventListener('click', function () {
        if (!handedOver) {
            sendCommand('context');
        }
    });

    closeButton.addEventListener('click', function () {
        if (!creator.hidden && !window.ChimCharacterCreator.mayLeave()) return;
        sendCommand('close');
    });

    // Footer help follows the mouse over the panel and the control with keyboard focus.
    modal.addEventListener('mouseover', function (event) {
        showHelpFor(event.target);
    });

    // Leaving the panel restores help for the keyboard's focused control.
    modal.addEventListener('mouseleave', function () {
        showHelpFor(null);
    });

    // Keyboard navigation exposes the same help as the mouse.
    modal.addEventListener('focusin', function (event) {
        focusedControl = event.target;
        showHelpFor(event.target);
    });

    // A control that lost focus no longer supplies the footer fallback.
    modal.addEventListener('focusout', function () {
        focusedControl = null;
        showHelpFor(null);
    });

    // Esc goes back from creation or closes the launcher. The key code is checked as well because the in-game
    // browser does not always report the key name for Esc, as in the chat.
    document.addEventListener('keydown', function (event) {
        // Do not intercept editing keys in the connection fields or the NPC form.
        if (event.target.tagName === 'BUTTON' && !event.defaultPrevented &&
            ['Home', 'End', 'ArrowUp', 'ArrowDown'].indexOf(event.key) !== -1) {
            var panel = startup.hidden ? modal : startup;
            var choices = Array.prototype.filter.call(panel.querySelectorAll('button, input, textarea'), function (item) {
                return !item.disabled && item.tabIndex >= 0 && item.getClientRects().length;
            });
            var index = choices.indexOf(event.target);
            if (index < 0) { return; }
            var next = event.key === 'Home' ? 0 : event.key === 'End' ? choices.length - 1 :
                index + (event.key === 'ArrowDown' ? 1 : -1);
            event.preventDefault();
            choices[Math.max(0, Math.min(next, choices.length - 1))].focus();
            return;
        }
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            if (!creator.hidden) { leaveCreator(); return; }
            sendCommand('close');
        }
    });
}());
