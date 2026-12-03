/* Passive CHIM Status card rendering. Native code pushes state in; the page sends nothing out and
   fetches, stores and schedules nothing. Version 2 adds "mode" (the LLM mode word or null) and
   "profile" (the targeted NPC's profile name or null) to the facts, both read by the plugin. Version 3
   only matches the mini HUD's version: the two pages share one native version check. */
(function () {
    'use strict';
    window.chim4OverlayVersion = 4;

    var NUMBER = /^[1-9][0-9]{0,19}$/;
    var MAX_JSON_LENGTH = 2048;
    var MAX_NAME_LENGTH = 80;
    var MAX_PROFILE_LENGTH = 64;
    // The LLM modes CHIM Actions offers, as the player sees them.
    var MODE_TEXT = {standard: 'Standard', fast: 'Fast', powerful: 'Powerful', experimental: 'Experimental', rotate: 'Rotate'};
    // What the registration of the targeted actor means to the player.
    var REGISTRATION_TEXT = {
        active: 'AI enabled',
        inactive: 'Registered with the server, AI off',
        pending: 'Registering with the server...',
        none: 'Not registered with the server'
    };

    // Open mic state from native code: null when open mic is not installed.
    var MIC_TEXT = {
        off: 'Off',
        muted: 'Muted',
        paused: 'Paused',
        listening: 'Listening',
        hearing: 'Hearing you',
        transcribing: 'Transcribing'
    };

    var opening = '';
    var card = document.getElementById('chim-overlay');
    var targetName = document.getElementById('target-name');
    var targetStatus = document.getElementById('target-status');
    var linkIndicator = document.getElementById('link-indicator');
    var voiceIndicator = document.getElementById('voice-indicator');
    var micBlock = document.getElementById('mic-block');
    var micIndicator = document.getElementById('mic-indicator');
    var modeValue = document.getElementById('mode-value');
    var profileValue = document.getElementById('profile-value');

    // Decimal receipts stay exact even beyond JavaScript's integer precision.
    function newer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // Long names are cut with an ellipsis; a cut never leaves half of a two-unit character behind.
    function clip(text, limit) {
        if (text.length <= limit) { return text; }
        var last = text.charCodeAt(limit - 1);
        var end = last >= 0xD800 && last <= 0xDBFF ? limit - 1 : limit;
        return text.slice(0, end) + '…';
    }

    // The facts must have exactly the expected types; anything else hides the card rather than
    // showing a part of it.
    function validFacts(facts) {
        if (!facts || typeof facts !== 'object' || typeof facts.connected !== 'boolean'
            || typeof facts.speaking !== 'boolean') { return false; }
        if (!(facts.mode === null || Object.prototype.hasOwnProperty.call(MODE_TEXT, facts.mode))
            || !(facts.profile === null || typeof facts.profile === 'string')) { return false; }
        if (!(facts.mic === undefined || facts.mic === null || Object.prototype.hasOwnProperty.call(MIC_TEXT, facts.mic))) { return false; }
        var target = facts.target;
        return target === null || (typeof target === 'object' && typeof target.name === 'string'
            && Object.prototype.hasOwnProperty.call(REGISTRATION_TEXT, target.registration));
    }

    // Removes every earlier value first, so a hidden or invalid state leaves nothing on screen.
    function render(facts) {
        targetName.textContent = '';
        targetStatus.textContent = '';
        linkIndicator.textContent = '';
        voiceIndicator.textContent = '';
        micIndicator.textContent = '';
        micBlock.hidden = true;
        modeValue.textContent = '';
        profileValue.textContent = '';
        card.hidden = !facts;
        if (!facts) { return; }
        var target = facts.target;
        targetName.className = 'target-name' + (!target ? ' no-target' : target.registration === 'active' ? '' : ' blocked-target');
        targetName.textContent = target ? clip(target.name, MAX_NAME_LENGTH) : 'No target';
        targetStatus.textContent = target ? REGISTRATION_TEXT[target.registration] : '';
        linkIndicator.className = 'toggle-indicator ' + (facts.connected ? 'on' : 'offline');
        linkIndicator.textContent = facts.connected ? 'Connected' : 'Disconnected';
        voiceIndicator.className = 'toggle-indicator ' + (facts.speaking ? 'on' : 'off');
        voiceIndicator.textContent = facts.speaking ? 'Playing' : 'Quiet';
        if (facts.mic) {
            micBlock.hidden = false;
            var micOn = facts.mic === 'listening' || facts.mic === 'hearing' || facts.mic === 'transcribing';
            micIndicator.className = 'toggle-indicator ' + (micOn ? 'on' : 'off');
            micIndicator.textContent = MIC_TEXT[facts.mic];
        }
        // Not known yet, or no registered NPC targeted: a dash, never an old value.
        modeValue.textContent = facts.mode ? MODE_TEXT[facts.mode] : '–';
        profileValue.textContent = facts.profile ? clip(facts.profile, MAX_PROFILE_LENGTH) : '–';
    }

    // Native state entry point: {"opening", "status": "shown" | "hidden", "facts"}. A state of an
    // earlier opening is ignored, so nothing late can bring back what was closed.
    window.chim4OverlaySetState = function (json) {
        var state;
        if (typeof json !== 'string' || json.length > MAX_JSON_LENGTH) { return; }
        try { state = JSON.parse(json); } catch (error) { return; }
        if (!state || typeof state.opening !== 'string' || !NUMBER.test(state.opening)
            || newer(opening, state.opening)) { return; }
        opening = state.opening;
        render(state.status === 'shown' && validFacts(state.facts) ? state.facts : null);
    };
}());
