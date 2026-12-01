/*
 * CHIM 4 menu behaviour. The menu is laid out like the original CHIM master menu and lists only what
 * CHIM 4 offers. It runs nothing itself: every button asks the plugin, which decides.
 *
 * Web -> native: window.chim4MasterMenuCommand(json), registered by the plugin, with
 *   {"action": "chat", "opening"}       the CHIM Chat button: the menu closes and the chat opens
 *   {"action": "utilities", "opening"}  the Utilities button under Tools: the menu closes and the
 *                                       Utilities window opens
 *   {"action": "history", "opening"}    the Conversation History button: the menu closes and the
 *                                       read-only history opens
 *   {"action": "npcView", "opening"}    the Terminator View button: the menu closes and the passive
 *                                       NPC view is shown or hidden
 *   {"action": "browserHome", "opening"}  the Server Home button: the menu closes and the server
 *                                       home page opens
 *   {"action": "requestLogs", "opening"}  the Request Logs button: the menu closes and the server's
 *                                       request logs open
 *   {"action": "diaries" | "questManager", "opening"}  the Diaries and AI Quest Manager buttons: the
 *                                       menu closes and that server page opens in the Server browser
 *   {"action": "backgroundLife", "opening"}  the Background Life button: the menu closes and CHIM's
 *                                       Background Life page opens
 *   {"action": "overlay", "opening"}    the Status Bar button: the menu closes and the passive
 *                                       Status Bar is shown or hidden
 *   {"action": "statusHud", "opening"}  the MiniHUD button: the menu closes and the passive MiniHUD
 *                                       is shown or hidden
 *   {"action": "actions", "opening"}    the CHIM Actions button: the menu closes and CHIM Actions
 *                                       opens
 *   {"action": "interact", "opening"}   the Interact button: the menu closes and the plugin opens the
 *                                       chooser for the reference under the crosshair
 *   {"action": "settings", "opening"}   the Settings button: the menu closes and Settings opens
 *   {"action": "context", "opening"}   the Context Window switch: shows or hides the passive Recent
 *                                       Context viewer; the menu stays open
 *   {"action": "npcViewProfile", "opening"}  the Profile & LLMs switch: folds or unfolds that group of
 *                                       Terminator View; the menu stays open
 *   {"action": "close", "opening"}      Esc or the close button
 * opening is the one given by the last chim4MasterMenuSetState; the plugin ignores a command of an
 * earlier opening, so a click that arrives after the menu closed does nothing.
 * Native -> web:
 *   window.chim4MasterMenuSetState(json) {"opening", "contextVisible", "overlayVisible",
 *     "statusVisible", "npcViewVisible", "version"}  sent when the menu opens and after the switch
 *     changed; opening is a whole number above 0 as text, the four flags say whether the Recent
 *     Context, the Status Bar, the MiniHUD and Terminator View are shown, and version is the plugin
 *     version for the footer. "npcViewProfileVisible", when present, says whether Terminator View
 *     shows its Profile & LLMs group; without it (an older plugin) that switch stays hidden. A
 *     malformed state, or one of an earlier opening, is ignored.
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the menu: a page of another version is never focused.
    window.chim4MasterMenuVersion = 8;

    // An opening as the plugin writes it: a whole number above 0 as text, never longer than 20 digits.
    var NUMBER_PATTERN = /^[1-9][0-9]{0,19}$/;
    var DEFAULT_HELP = 'Select a panel to toggle';
    // Longest version text shown; the plugin's is far shorter ("1.2.3.0 (abc1234)").
    var MAX_VERSION_LENGTH = 64;

    var modal = document.getElementById('master-modal');
    var closeButton = document.getElementById('menu-close');
    var chatButton = document.getElementById('chim-chat-button');
    var contextButton = document.getElementById('context-window-button');
    var historyButton = document.getElementById('history-button');
    var contextState = document.getElementById('context-window-state');
    var contextHelp = document.getElementById('context-help');
    var utilitiesButton = document.getElementById('utilities-button');
    var footerHelp = document.getElementById('hover-description');
    var versionLine = document.getElementById('plugin-version');
    // The passive displays besides the Recent Context, each with its On/Off word and spoken help.
    var displayButtons = {
        npcView: {
            button: document.getElementById('npc-view-button'),
            state: document.getElementById('npc-view-state'),
            help: document.getElementById('npc-view-help'),
            name: 'Terminator View of the NPC you look at'
        },
        overlay: {
            button: document.getElementById('overlay-button'),
            state: document.getElementById('overlay-state'),
            help: document.getElementById('overlay-help'),
            name: 'CHIM Status Bar'
        },
        statusHud: {
            button: document.getElementById('status-hud-button'),
            state: document.getElementById('status-hud-state'),
            help: document.getElementById('status-hud-help'),
            name: 'CHIM MiniHUD'
        }
    };

    // Opening given by the plugin when the menu last opened; '' before the first opening.
    var opening = '';
    // True once this opening asked for the chat or the Utilities window. Further clicks on the panel
    // buttons are then dropped, so a double click never asks twice. Closing always stays possible.
    var handedOver = false;
    // The control with keyboard focus, whose help shows when the mouse is not on another control.
    var focusedControl = null;
    // The Profile & LLMs switch of Terminator View, shown only when the plugin reports its state.
    var profileButton = document.getElementById('npc-view-profile-button');
    var profileState = document.getElementById('npc-view-profile-state');
    // The compact help beside the control; help_tip.js is missing only in a broken install.
    var helpTip = typeof window.ChimHelpTip === 'function' ? new window.ChimHelpTip(modal) : null;

    // Sends one action of this opening to the plugin. Outside the game (a browser preview) the
    // plugin's function is missing and the action is only logged.
    function sendCommand(action) {
        if (typeof window.chim4MasterMenuCommand !== 'function') {
            console.log('chim4MasterMenuCommand', action);
            return;
        }
        if (opening === '') {
            return;
        }
        try {
            window.chim4MasterMenuCommand(JSON.stringify({action: action, opening: opening}));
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

    // Shows whether Terminator View shows its Profile & LLMs group. An older plugin does not report it,
    // and the switch is then left out, as it would do nothing.
    function showProfileVisible(visible) {
        profileButton.hidden = typeof visible !== 'boolean';
        profileButton.setAttribute('aria-pressed', visible === false ? 'false' : 'true');
        profileState.textContent = visible === false ? 'Off' : 'On';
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

    // Shows help for the given element in the footer, as the original menu does, and in the compact tip
    // beside its control. An element without help falls back to the control with keyboard focus, and
    // only then to the resting line. The state classes give the line its colour from the theme, which a
    // theme pack can change.
    function showHelpFor(element) {
        var owner = helpOwner(element) || helpOwner(focusedControl);
        var text = owner ? document.getElementById(owner.getAttribute('data-help-id')).textContent : '';
        if (helpTip) { helpTip.show(owner, text); }
        footerHelp.textContent = text || DEFAULT_HELP;
        footerHelp.classList.toggle('is-help-active', !!text);
        footerHelp.classList.toggle('is-help-idle', !text);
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
        if (!data || typeof data !== 'object' || typeof data.opening !== 'string' || !NUMBER_PATTERN.test(data.opening)
            || typeof data.contextVisible !== 'boolean' || typeof data.overlayVisible !== 'boolean'
            || typeof data.statusVisible !== 'boolean' || typeof data.npcViewVisible !== 'boolean'
            || typeof data.version !== 'string') {
            return;
        }
        if (isNewerOpening(data.opening, opening)) {
            opening = data.opening;
            handedOver = false;
            chatButton.focus();
        } else if (data.opening !== opening) {
            return;
        }
        showContextVisible(data.contextVisible);
        showDisplayVisible(displayButtons.overlay, data.overlayVisible);
        showDisplayVisible(displayButtons.statusHud, data.statusVisible);
        showDisplayVisible(displayButtons.npcView, data.npcViewVisible);
        showProfileVisible(data.npcViewProfileVisible);
        // Shown as text only; an empty or over-long value leaves the line blank.
        versionLine.textContent = data.version !== '' && data.version.length <= MAX_VERSION_LENGTH ? 'CHIM ' + data.version : '';
        showHelpFor(focusedControl);
    };

    chatButton.addEventListener('click', function () {
        handOver('chat');
    });

    utilitiesButton.addEventListener('click', function () {
        handOver('utilities');
    });

    // History is a read-only child, with the same one-handoff-per-opening rule as the other panels.
    historyButton.addEventListener('click', function () { handOver('history'); });

    // The native toggle releases the menu without focusing the overlay.
    document.getElementById('npc-view-button').addEventListener('click', function () { handOver('npcView'); });

    // Server Home and Request Logs are server pages, handed over once per opening like the panels above.
    document.getElementById('browser-home-button').addEventListener('click', function () { handOver('browserHome'); });
    document.getElementById('request-logs-button').addEventListener('click', function () { handOver('requestLogs'); });
    // Diaries and AI Quest Manager are the server's own pages, opened the same way; Background Life is
    // CHIM's own page, handed over once per opening like History.
    document.getElementById('diaries-button').addEventListener('click', function () { handOver('diaries'); });
    document.getElementById('background-life-button').addEventListener('click', function () { handOver('backgroundLife'); });
    document.getElementById('quest-manager-button').addEventListener('click', function () { handOver('questManager'); });
    // The Status Bar and MiniHUD are passive overlays, handed over once per opening like Terminator View.
    document.getElementById('overlay-button').addEventListener('click', function () { handOver('overlay'); });
    document.getElementById('status-hud-button').addEventListener('click', function () { handOver('statusHud'); });
    // CHIM Actions and Settings are child windows, handed over once per opening like the panels above.
    document.getElementById('actions-button').addEventListener('click', function () { handOver('actions'); });
    // Interact hands over once per opening; the plugin reads the crosshair reference and opens the chooser.
    document.getElementById('interact-button').addEventListener('click', function () { handOver('interact'); });
    document.getElementById('settings-button').addEventListener('click', function () { handOver('settings'); });

    // The switch waits for the plugin's answer before it shows the new state.
    contextButton.addEventListener('click', function () {
        if (!handedOver) {
            sendCommand('context');
        }
    });

    // Like the context switch, Profile & LLMs keeps the menu open and waits for the plugin's answer.
    profileButton.addEventListener('click', function () {
        if (!handedOver) {
            sendCommand('npcViewProfile');
        }
    });

    closeButton.addEventListener('click', function () {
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

    // Esc closes the menu anywhere on the page. The key code is checked as well because the in-game
    // browser does not always report the key name for Esc, as in the chat.
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            sendCommand('close');
        }
    });
}());
