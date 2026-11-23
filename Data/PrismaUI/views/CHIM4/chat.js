/*
 * CHIM 4 chat window behaviour.
 *
 * Web -> native: window.chim4ChatCommand(json), registered by the plugin, with
 *   {"action": "send", "text", "token", "page", "request", "opening"}  the player's line (Enter or Send)
 *   {"action": "query", "page", "request", "opening"}  asks again for the outcome of a line still waited on
 *   {"action": "close", "opening"}     Esc or the close button
 *   {"action": "cancel", "token", "opening"}  the Cancel reply button
 *   {"action": "menu", "opening"}      the title: the chat closes and the CHIM menu opens
 *   {"action": "soulgaze", "token", "opening"}  the Soulgaze button: Describe Scene (page version 14)
 * token is the opaque load token of the last chim4ChatSetTarget; the plugin refuses a line or cancel
 * whose token is not the game being played, so text typed for a previous game is never sent. opening
 * is the one given by the last chim4ChatSetTarget; a command of an earlier opening is ignored. page is
 * this page's random id and request a number that only grows within the page; each request is decided
 * at most once, so a repeated or late line is never sent twice.
 * Native -> web:
 *   window.chim4ChatAddLine(json)   {"speaker", "text", "kind": "player" | "npc" | "system", "context"}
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
 * Layout (page version 12): the page follows the original CHIM chatbox. While closed only the Recent Context
 * viewer shows, bottom left, with the public lines of chim4ChatAddLine. chim4ChatSetTarget opens the focused
 * window and moves that same panel under it; chim4ChatClearNarrator, sent when the game closes the chat, moves
 * it back. The private narrator, its status and its transcripts appear only in the focused window, never in
 * the viewer. Original controls CHIM 4 lacks are disabled in the page and have no handlers.
 * Recent Context of one game (page version 13): "context" is the local load epoch a line is shown in, a
 * whole number as text. window.chim4ChatClearContext(json) {"context"}, sent when a load or a new
 * game starts, empties the public Recent Context and its New context marker; a line of an earlier context
 * that arrives afterwards is dropped. window.chim4ChatSetContextVisible(json) {"page", "visible"} shows or
 * hides the idle viewer only: the focused window always includes the Recent Context. Neither touches the
 * private narrator, its cue, the status line or a typed draft.
 * Soulgaze (page version 14): chim4ChatSetTarget carries "soulgaze" {"offered", "reason", "listener"}. The
 * Soulgaze button is enabled only when offered is true; listener names the NPC who would answer the scene,
 * read when the window opened, and reason says why Soulgaze is not offered. The button is the original's
 * Describe Scene, the one Soulgaze action CHIM 4 offers, and is sent at most once per opening. The plugin
 * closes the chat and starts the capture once the game runs again, for that NPC only; when it refuses, the
 * chat stays open and the status line says why.
 * Clear Text empties only the message being typed. It sends nothing: a line already sent stays waited on,
 * and its later outcome never clears text typed after the clear.
 * Group conversation (page version 15): window.chim4ChatSetGroup(json) {"page", "opening", "token", "limit",
 * "choices": [{"rid", "name", "selected"}], "connection", "cell", "target"} lists the NPCs nearby who can join,
 * members first, and who would answer now. A list for another page, opening or token is ignored. Each NPC is a
 * toggle button; pressing it sends {"action": "group", "rid", "selected", "token", "opening", "connection",
 * "cell"}, with the list's server connection and player cell, and waits for the next list,
 * which the plugin sends after checking the NPC again. While it waits the group is aria-busy and takes no
 * presses; with no list after a few seconds the roster takes presses again. A refusal the plugin shows on
 * the status line during the wait is cleared by a later choice that succeeds, if still shown. Only members answer and follow up; the plugin ends the
 * group when the player changes cell, the game is loaded or the server connection is replaced.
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
    window.chim4ChatVersion = 15;
    // A context as the plugin writes it: the local load epoch, a whole number as text (0 before any game).
    var CONTEXT_PATTERN = /^(0|[1-9][0-9]{0,19})$/;

    var log = document.getElementById('chat-log');
    var logEmpty = document.getElementById('focus-chatbox-story-empty');
    var logNewButton = document.getElementById('focus-chatbox-story-new');
    var sendButton = document.getElementById('chat-send');
    var input = document.getElementById('chat-input');
    var target = document.getElementById('chat-target');
    var targetRail = document.getElementById('chat-target-rail');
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
    // The focused window; hidden while the game has the keyboard.
    var chat = document.getElementById('focus-chatbox-modal');
    var chatShell = document.getElementById('focus-chatbox-shell');
    // The Recent Context panel and the idle viewer it lives in while the chat is closed.
    var context = document.getElementById('chim-chatbox');
    var contextViewer = document.getElementById('chim-chatbox-viewer');
    var contextToggle = document.getElementById('focus-chatbox-context-toggle');
    // Minimised only for this page load and only while focused, as in the original; never stored.
    var contextCollapsed = false;
    // Newest accepted public context; older lines and resets are no longer shown.
    var contextToken = '0';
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
    var narratorToggle = document.getElementById('narrator-toggle');
    var narratorToggleName = document.getElementById('narrator-toggle-name');
    var narratorToggleMode = document.getElementById('narrator-toggle-mode');
    var narratorSlot = document.getElementById('narrator-panel-slot');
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

    var soulgazeButton = document.getElementById('chat-soulgaze');
    var soulgazeNote = document.getElementById('chat-soulgaze-note');
    var SOULGAZE_UNAVAILABLE = 'Soulgaze is unavailable here.';
    // The opening whose Describe Scene was sent; that opening never sends a second one.
    var soulgazeSentOpening = '';

    var groupBox = document.getElementById('chat-group');
    var groupLabel = document.getElementById('chat-group-label');
    var groupCount = document.getElementById('chat-group-count');
    var groupList = document.getElementById('chat-group-list');
    var groupNote = document.getElementById('chat-group-note');
    var GROUP_EMPTY = 'Nobody nearby can join a group conversation.';
    var GROUP_NO_ANSWER = 'The game did not answer the group choice. Press it again to retry.';
    var GROUP_SEND_FAILED = 'The group conversation could not be changed. Reopen the chat to try again.';
    var GROUP_MEMBER_BADGE = '✓ In group';
    // How long a choice waits for the plugin's next list before the roster takes presses again. A choice
    // names the state wanted, so pressing again after this only repeats the same request.
    var GROUP_WAIT_MS = 4000;
    var RID_PATTERN = /^[0-9A-Fa-f]{1,8}$/;
    // True from a toggle until the plugin's next list, so one press is never sent twice.
    var groupBusy = false;
    var groupWaitTimer = 0;
    // A status line the plugin showed while a choice waited: its reason for refusing that choice.
    var groupWaitStatus = '';
    // The status line last shown for a refused group choice. A later choice that succeeds clears it, but
    // only while it is still the status shown, so a newer, unrelated status line is never wiped.
    var groupStatus = '';
    // The NPC whose button was pressed and its place in the list, for focus when the list is redrawn.
    var groupFocusRid = '';
    var groupFocusIndex = -1;
    // The server connection and player cell of the list shown, sent back with a choice so the plugin can
    // refuse one made in the list of a replaced connection or another cell.
    var groupConnection = '';
    var groupCell = '';

    // Shows the game's target in the Current Target tile and the read-only Targets row.
    function showTargetName(name) {
        target.textContent = name || 'No target';
        target.classList.toggle('no-target', !name);
        target.title = name;
        targetRail.textContent = name || 'No target';
        targetRail.title = name;
    }

    // Starts or ends the wait for the plugin's answer to a choice. While waiting the group is marked busy,
    // the count beside its heading says so and the pressed NPC's badge reads Waiting.
    function setGroupWaiting(waiting, button) {
        clearTimeout(groupWaitTimer);
        groupWaitTimer = 0;
        groupBusy = waiting;
        groupBox.setAttribute('aria-busy', waiting ? 'true' : 'false');
        if (waiting) {
            groupWaitStatus = '';
            groupCount.dataset.idle = groupCount.textContent;
            groupCount.textContent = 'Updating...';
            button.lastChild.textContent = 'Waiting...';
            groupWaitTimer = setTimeout(groupWaitExpired, GROUP_WAIT_MS);
        }
    }

    // No list came back, as when the plugin refuses a choice made after the game changed. The roster takes
    // presses again as it was drawn; the plugin's reason stays on the status line, or one is shown.
    function groupWaitExpired() {
        var reason = groupWaitStatus;
        setGroupWaiting(false);
        if (chat.hidden) {
            return;
        }
        groupCount.textContent = groupCount.dataset.idle || '';
        Array.prototype.forEach.call(groupList.querySelectorAll('.chatbox-group-member'), function (button) {
            button.lastChild.textContent = button.getAttribute('aria-pressed') === 'true' ? GROUP_MEMBER_BADGE : 'Add';
        });
        if (reason === '') {
            reason = GROUP_NO_ANSWER;
            showStatus(reason);
        }
        groupStatus = reason;
        groupFocusRid = '';
        groupFocusIndex = -1;
    }

    // Settles a group-local status line when the plugin's list answers a choice: a status shown during the
    // wait was the plugin's refusal and stays; with none the choice succeeded, so an earlier refusal still
    // on the status line is cleared.
    function settleGroupStatus() {
        if (!groupBusy) {
            return;
        }
        if (groupWaitStatus !== '') {
            groupStatus = groupWaitStatus;
        } else if (groupStatus !== '') {
            if (status.textContent === groupStatus) {
                showStatus('');
            }
            groupStatus = '';
        }
    }

    // The button to focus after a redraw: the same NPC, else the one now in its place, else the first that
    // can be pressed, else the group's heading, so focus never falls back to the page.
    function groupFocusTarget(rid, index) {
        var buttons = Array.prototype.slice.call(groupList.querySelectorAll('.chatbox-group-member'));
        var same = buttons.filter(function (button) { return button.dataset.rid === rid && !button.disabled; })[0];
        if (same) {
            return same;
        }
        if (index >= 0 && index < buttons.length && !buttons[index].disabled) {
            return buttons[index];
        }
        return buttons.filter(function (button) { return !button.disabled; })[0] || groupLabel;
    }

    // Draws the group list: one toggle button per NPC, pressed for a member. Once the group is full the
    // other buttons are disabled. The badge repeats the pressed state for sight only. Focus that was in
    // the list, or left on the page by a press, stays in the list.
    function showGroup(choices, limit) {
        var members = choices.filter(function (choice) { return choice.selected; }).length;
        var active = document.activeElement;
        var inList = groupList.contains(active);
        var focusRid = inList && active.dataset.rid ? active.dataset.rid : groupFocusRid;
        var focusIndex = inList ? Array.prototype.indexOf.call(groupList.children, active.parentNode) : groupFocusIndex;
        var keepFocus = inList || (groupFocusRid !== '' && (!active || active === document.body));
        groupList.textContent = '';
        setGroupWaiting(false);
        choices.forEach(function (choice, index) {
            var item = document.createElement('li');
            var button = document.createElement('button');
            var name = document.createElement('span');
            var badge = document.createElement('span');
            button.type = 'button';
            button.className = 'chatbox-target-item chatbox-group-member';
            button.dataset.rid = choice.rid;
            button.setAttribute('aria-pressed', choice.selected ? 'true' : 'false');
            button.disabled = !choice.selected && members >= limit;
            button.title = (choice.selected ? 'Remove ' + choice.name + ' from' : 'Add ' + choice.name + ' to') + ' the group conversation';
            name.className = 'chatbox-target-name';
            name.textContent = choice.name;
            badge.className = 'chatbox-target-distance';
            badge.setAttribute('aria-hidden', 'true');
            badge.textContent = choice.selected ? GROUP_MEMBER_BADGE : 'Add';
            button.appendChild(name);
            button.appendChild(badge);
            button.addEventListener('click', function () {
                chooseGroupMember(button, choice.rid, index, !choice.selected);
            });
            item.appendChild(button);
            groupList.appendChild(item);
        });
        groupFocusRid = '';
        groupFocusIndex = -1;
        if (keepFocus) {
            groupFocusTarget(focusRid, focusIndex).focus();
        }
        if (choices.length === 0) {
            groupCount.textContent = '';
            groupNote.textContent = GROUP_EMPTY;
        } else {
            groupCount.textContent = members + ' of ' + limit;
            groupNote.textContent = (members === 0 ? 'Choose up to ' + limit + ' NPCs.' : members + ' of ' + limit + ' chosen.') +
                ' Only they answer and follow up; everyone nearby still hears.';
        }
    }

    // Asks the plugin to add or remove one NPC. The list stays as it is, marked as waiting, until the plugin
    // answers with a new one.
    function chooseGroupMember(button, rid, index, selected) {
        if (groupBusy) {
            return;
        }
        groupFocusRid = rid;
        groupFocusIndex = index;
        setGroupWaiting(true, button);
        if (sendCommand({action: 'group', rid: rid, selected: selected, token: draftToken, opening: opening,
            connection: groupConnection, cell: groupCell}) !== 'sent') {
            groupWaitStatus = GROUP_SEND_FAILED;
            showStatus(GROUP_SEND_FAILED);
            groupWaitExpired();
        }
    }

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
        // The Current Target sub-button and the popover header name the selected narrator and who answers.
        var selectedEntry = hasSelected ? narratorState.definitions[narratorState.selected] : null;
        var selectedName = selectedEntry && selectedEntry.settings && typeof selectedEntry.settings.name === 'string' ?
            selectedEntry.settings.name : '';
        var active = !!(narratorState && narratorState.active);
        narratorToggleName.textContent = selectedName || 'None selected';
        narratorToggleMode.textContent = active ? 'Narrator' : 'NPCs';
        narratorToggleMode.classList.toggle('random', active);
        narratorSlot.textContent = !narratorState ? 'Load a game to use the private narrator' :
            (selectedName ? 'Selected: ' + selectedName : 'No narrator selected') + (active ? ', answering' : '');
        populateNarratorDefinition();
    }

    // Opens or closes the CHIM 4 private narrator popover. Closing by keyboard or its close button gives
    // focus back to the Current Target sub-button; an outside click leaves focus where the player clicked.
    function setNarratorPanelOpen(open, returnFocus) {
        narratorPanel.hidden = !open;
        narratorToggle.setAttribute('aria-expanded', open ? 'true' : 'false');
        if (!open && returnFocus) {
            narratorToggle.focus();
        }
    }

    // Shows whether this opening offers Soulgaze, as the plugin read it when the window opened. Anything
    // malformed counts as not offered, and an opening that already sent the scene does not offer it again.
    function showSoulgaze(data) {
        var offered = !!(data && data.offered === true && soulgazeSentOpening !== opening);
        var listener = offered && typeof data.listener === 'string' ? data.listener : '';
        var reason = data && typeof data.reason === 'string' && data.reason !== '' ? data.reason : SOULGAZE_UNAVAILABLE;
        var text = offered ? 'Describe Scene: closes the chat and describes what you are looking at' +
            (listener ? ', for ' + listener + ' to comment on.' : '.') : reason;
        soulgazeButton.disabled = !offered;
        soulgazeButton.title = text;
        soulgazeNote.textContent = text;
    }

    // Sends Describe Scene once for this opening. The plugin closes the chat when it goes on; when the
    // command did not reach it, the chat stays as it was and the status line says so.
    function describeScene() {
        if (soulgazeButton.disabled || soulgazeSentOpening === opening) {
            return;
        }
        var result = sendCommand({action: 'soulgaze', token: draftToken, opening: opening});
        if (result === 'sent') {
            soulgazeSentOpening = opening;
            soulgazeButton.disabled = true;
            return;
        }
        showStatus(result === 'missing' ? 'The chat is not connected to the game.' : 'Soulgaze did not reach CHIM. Press Soulgaze to try again.');
    }

    // Empties the message being typed and puts the cursor back in it. Counts as an edit, so a line
    // still waited on keeps being waited on but its outcome no longer clears the box.
    function clearDraft() {
        if (input.value !== '') {
            input.value = '';
            editRevision++;
        }
        input.focus();
    }

    // Puts the Recent Context in the focused window or back in the idle viewer. The viewer always shows
    // it whole; the minimised state applies only while focused, as in the original chatbox.
    function setContextPlacement(focused) {
        var destination = focused ? chatShell : contextViewer;
        if (context.parentElement !== destination) {
            destination.appendChild(context);
        }
        contextViewer.classList.toggle('context-attached', focused);
        applyContextCollapsed(focused && contextCollapsed);
        scrollLogToBottom();
    }

    // Shows the Recent Context minimised to its header, or whole, and labels its toggle to match.
    function applyContextCollapsed(collapsed) {
        context.classList.toggle('collapsed', collapsed);
        contextToggle.textContent = collapsed ? '+' : '\u2212';
        contextToggle.setAttribute('aria-expanded', collapsed ? 'false' : 'true');
        contextToggle.title = collapsed ? 'Expand recent context' : 'Minimize recent context';
    }

    // Shows the newest line and drops the New context button, which only points there.
    function scrollLogToBottom() {
        log.scrollTop = log.scrollHeight;
        logNewButton.hidden = true;
    }

    window.chim4ChatClearNarrator = function (json) {
        var data = parse(json);
        if (!data || data.page !== pageId || typeof data.opening !== 'string' || !NUMBER_PATTERN.test(data.opening) ||
            (data.opening !== opening && !isNewerOpening(data.opening, opening))) {
            return;
        }
        opening = data.opening;
        // The game closed the chat: only the public Recent Context stays, back in the idle viewer.
        setNarratorPanelOpen(false, false);
        // The Soulgaze button belongs to the opening just closed; the next opening enables it again.
        soulgazeButton.disabled = true;
        chat.hidden = true;
        setContextPlacement(false);
        showNarrator(null);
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

    // Appends one public line to the Recent Context as an original story entry: the time it arrived, the
    // speaker and the text. Text is set as text, never as HTML. The idle viewer always follows the newest
    // line; when focused, a player who scrolled up keeps their place and gets the New context button.
    window.chim4ChatAddLine = function (json) {
        var line = parse(json);
        if (!line || typeof line.text !== 'string') {
            return;
        }
        // A line of a game that ended before the last clear arrived late: it is not shown.
        if (typeof line.context !== 'string' || !CONTEXT_PATTERN.test(line.context) || isNewerOpening(contextToken, line.context)) {
            return;
        }
        if (isNewerOpening(line.context, contextToken)) {
            clearPublicContext(line.context);
        }
        var following = chat.hidden || log.scrollHeight - log.scrollTop - log.clientHeight < 24;
        var row = document.createElement('div');
        row.className = 'story-entry ' + (line.kind === 'player' || line.kind === 'npc' ? line.kind : 'system');
        var time = document.createElement('span');
        time.className = 'story-entry-time';
        time.textContent = new Date().toLocaleTimeString('en-US', {hour12: false});
        var body = document.createElement('div');
        body.className = 'story-entry-line';
        if (typeof line.speaker === 'string' && line.speaker !== '') {
            var speaker = document.createElement('span');
            speaker.className = 'story-entry-speaker';
            speaker.textContent = line.speaker;
            body.appendChild(speaker);
        }
        var text = document.createElement('span');
        text.className = 'story-entry-text';
        text.textContent = line.text;
        body.appendChild(text);
        row.appendChild(time);
        row.appendChild(body);
        log.appendChild(row);
        while (log.children.length > MAX_LINES) {
            log.removeChild(log.firstChild);
        }
        logEmpty.hidden = true;
        if (following) {
            scrollLogToBottom();
        } else {
            logNewButton.hidden = false;
        }
    };

    // Advances to the game the plugin reports. A reset cannot remove lines already received for that
    // game or a newer one, even if it was delayed behind them.
    window.chim4ChatClearContext = function (json) {
        var data = parse(json);
        if (!data || typeof data.context !== 'string' || !CONTEXT_PATTERN.test(data.context) || !isNewerOpening(data.context, contextToken)) {
            return;
        }
        clearPublicContext(data.context);
    };

    // A newer line and a load reset both advance the public log; a delayed reset cannot erase newer lines.
    function clearPublicContext(token) {
        contextToken = token;
        log.textContent = '';
        logEmpty.hidden = false;
        logNewButton.hidden = true;
    }

    // Shows or hides the idle viewer. The panel itself is untouched, so the focused window still has it.
    window.chim4ChatSetContextVisible = function (json) {
        var data = parse(json);
        if (!data || data.page !== pageId || typeof data.visible !== 'boolean') {
            return;
        }
        contextViewer.classList.toggle('context-hidden', !data.visible);
        if (data.visible) {
            scrollLogToBottom();
        }
    };

    // The New context button jumps back to the newest line.
    logNewButton.addEventListener('click', scrollLogToBottom);
    // Scrolling back down to the newest line by hand also drops the New context button.
    log.addEventListener('scroll', function () {
        if (log.scrollHeight - log.scrollTop - log.clientHeight < 24) {
            logNewButton.hidden = true;
        }
    });
    // Minimises the docked Recent Context to its header or restores it, showing the newest line again.
    contextToggle.addEventListener('click', function () {
        contextCollapsed = !context.classList.contains('collapsed');
        applyContextCollapsed(contextCollapsed);
        if (!contextCollapsed) {
            scrollLogToBottom();
        }
    });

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
        setContextPlacement(true);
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
        showSoulgaze(data.soulgaze);
        if (data.narratorStatus) {
            showStatus(data.narratorStatus, true);
        } else if (statusFromNarrator) {
            showStatus('');
        }
        // The game's own target, shown in the Current Target tile and the read-only Targets rail.
        showTargetName(typeof data.name === 'string' && data.name !== '' ? data.name : '');
        // The list of an earlier opening is never offered; this opening's list follows from the plugin.
        groupConnection = '';
        groupCell = '';
        groupStatus = '';
        groupFocusRid = '';
        groupFocusIndex = -1;
        showGroup([], 0);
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

    // Shows the group conversation list of this opening and game. Anything malformed, or meant for another
    // page, opening or game token, is ignored, so a late list never replaces a newer one. The NPC target
    // shown is updated too, since members decide who answers; a narrator target is left as it is.
    window.chim4ChatSetGroup = function (json) {
        var data = parse(json);
        if (!data || chat.hidden || data.page !== pageId || data.opening !== opening || data.token !== draftToken
            || typeof data.limit !== 'number' || data.limit < 1 || data.limit > 8 || Math.floor(data.limit) !== data.limit
            || !Array.isArray(data.choices) || data.choices.length > 8
            || typeof data.connection !== 'string' || !CONTEXT_PATTERN.test(data.connection)
            || typeof data.cell !== 'string' || !CONTEXT_PATTERN.test(data.cell)) {
            return;
        }
        var valid = data.choices.every(function (choice) {
            return choice && typeof choice.rid === 'string' && RID_PATTERN.test(choice.rid) && typeof choice.name === 'string'
                && typeof choice.selected === 'boolean';
        });
        if (!valid) {
            return;
        }
        if (draftTarget === 'npc' && typeof data.target === 'string') {
            showTargetName(data.target);
        }
        groupConnection = data.connection;
        groupCell = data.cell;
        settleGroupStatus();
        showGroup(data.choices, data.limit);
    };

    // Shows or hides the status line under the conversation.
    window.chim4ChatSetStatus = function (json) {
        var data = parse(json);
        var text = data && typeof data.text === 'string' ? data.text : '';
        showStatus(text);
        // Shown while a group choice waits: the plugin's reason for refusing it, which it sends before its list.
        if (groupBusy) {
            groupWaitStatus = text;
        }
    };

    // Settles the line waited on. Only an outcome for this page, this opening and the waited request
    // counts; anything else, malformed or late, is ignored and the line stays waited on. The box is
    // cleared only on acceptance, and only if the player has not edited it since sending. A refusal says
    // the line was kept only while the box still holds it unedited; after a Clear Text or other edit it
    // says only that the line was not sent.
    window.chim4ChatSendResult = function (json) {
        var data = parse(json);
        if (!data || !pending || data.page !== pageId || data.request !== pending.request || data.opening !== opening
            || OUTCOMES.indexOf(data.outcome) < 0) {
            return;
        }
        var sent = pending;
        pending = null;
        var unedited = editRevision === sent.revision && input.value === sent.value && draftToken === sent.token;
        if (data.outcome === 'accepted') {
            if (unedited) {
                input.value = '';
            }
        } else if (data.outcome === 'not_ready') {
            showStatus(unedited ? 'The game is not ready yet. Your line was kept; press Send to try again.'
                : 'The game was not ready yet, so your last line was not sent.');
        } else if (data.outcome === 'not_sent' || data.outcome === 'not_received') {
            showStatus(unedited ? 'Your line was not sent. It was kept; press Send to try again.' : 'Your last line was not sent.');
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

    // The Send button sends the typed line.
    sendButton.addEventListener('click', submitLine);

    // Enter sends and Shift+Enter starts a new line, as in the original chatbox. The key code is
    // checked as well because the in-game browser does not always report the key name.
    input.addEventListener('keydown', function (event) {
        if ((event.key === 'Enter' || event.keyCode === 13) && !event.shiftKey && !event.isComposing) {
            event.preventDefault();
            submitLine();
        }
    });

    // Esc anywhere on the page closes the private narrator popover first, then the chat. The key code
    // is checked as well because the in-game browser does not always report the key name for Esc.
    document.addEventListener('keydown', function (event) {
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            if (!narratorPanel.hidden) {
                setNarratorPanelOpen(false, true);
                return;
            }
            sendCommand({action: 'close', opening: opening});
        }
    });

    // The Current Target sub-button opens the private narrator popover, or closes it when open.
    narratorToggle.addEventListener('click', function () {
        setNarratorPanelOpen(narratorPanel.hidden, false);
    });
    // The popover's close button closes it and returns focus to the sub-button that opened it.
    document.getElementById('narrator-close').addEventListener('click', function () {
        setNarratorPanelOpen(false, true);
    });
    // A click outside the popover and its button closes it, as the original's menus do.
    document.addEventListener('click', function (event) {
        if (!narratorPanel.hidden && !narratorPanel.contains(event.target) && !narratorToggle.contains(event.target)) {
            setNarratorPanelOpen(false, false);
        }
    });

    // The Soulgaze button sends Describe Scene; Clear Text empties the typed message.
    soulgazeButton.addEventListener('click', describeScene);
    document.getElementById('chat-clear').addEventListener('click', clearDraft);

    closeButton.addEventListener('click', function () {
        sendCommand({action: 'close', opening: opening});
    });

    // The title opens the CHIM menu: the plugin closes the chat first. A typed draft is kept as on close.
    document.getElementById('chat-menu').addEventListener('click', function () {
        sendCommand({action: 'menu', opening: opening});
    });

    // Stops the pending reply: the plugin cancels it on the server and stops any line being spoken.
    cancelButton.addEventListener('click', function () {
        sendCommand({action: 'cancel', token: draftToken, opening: opening});
        input.focus();
    });
}());
