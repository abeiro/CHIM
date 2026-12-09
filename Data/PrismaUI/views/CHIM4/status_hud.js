/* Passive CHIM Info HUD rendering. Native code pushes state in; the page sends nothing out and
   fetches, stores and schedules nothing. Version 5 is the Info HUD: the old Status bar card and MiniHUD
   merged into this one page, with every fact either showed. "mode" is the LLM mode word or null and
   "profile" the targeted NPC's profile name or null; both show a dash until the plugin knows them. */
(function () {
    'use strict';
    window.chim4StatusHudVersion = 5;

    var NUMBER = /^[1-9][0-9]{0,19}$/;
    var MAX_JSON_LENGTH = 2048;
    var MAX_NAME_LENGTH = 80;
    var MAX_PROFILE_LENGTH = 40;
    var DASH = '\u2013';
    // The LLM modes CHIM Actions offers, as the player sees them.
    var MODE_TEXT = {standard: 'Standard', fast: 'Fast', powerful: 'Powerful', experimental: 'Experimental', rotate: 'Rotate'};
    // What the registration of the targeted actor means to the player.
    var REGISTRATION_TEXT = {
        active: 'AI enabled',
        inactive: 'Registered, AI off',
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
    var hud = document.getElementById('chim-status-hud');
    var linkStatus = document.getElementById('link-status');
    var voiceStatus = document.getElementById('voice-status');
    var linkBadge = document.getElementById('link-badge');
    var voiceBadge = document.getElementById('voice-badge');
    var micFact = document.getElementById('mic-fact');
    var micBadge = document.getElementById('mic-badge');
    var targetRow = document.getElementById('target-row');
    var targetName = document.getElementById('target-name');
    var targetStatus = document.getElementById('target-status');
    var modeBadge = document.getElementById('mode-badge');
    var targetProfile = document.getElementById('target-profile');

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

    // The facts must have exactly the expected types; anything else hides the HUD rather than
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
        linkBadge.textContent = '';
        voiceBadge.textContent = '';
        micBadge.textContent = '';
        micFact.hidden = true;
        micBadge.className = 'badge mic-badge';
        modeBadge.textContent = '';
        targetProfile.textContent = '';
        hud.hidden = !facts;
        if (!facts) { return; }
        var target = facts.target;
        // Not known yet, or no registered NPC targeted: a dash, never an old value.
        modeBadge.textContent = facts.mode ? MODE_TEXT[facts.mode] : DASH;
        modeBadge.classList.toggle('unknown', !facts.mode);
        targetProfile.textContent = facts.profile && target ? clip(facts.profile, MAX_PROFILE_LENGTH) : DASH;
        targetProfile.classList.toggle('unknown', !(facts.profile && target));
        linkStatus.classList.toggle('active', facts.connected);
        linkStatus.classList.toggle('offline', !facts.connected);
        linkBadge.classList.toggle('on', facts.connected);
        linkBadge.classList.toggle('offline', !facts.connected);
        linkBadge.textContent = facts.connected ? 'Online' : 'Offline';
        voiceStatus.classList.toggle('active', facts.speaking);
        voiceBadge.classList.toggle('on', facts.speaking);
        voiceBadge.textContent = facts.speaking ? 'Speaking' : 'Quiet';
        if (facts.mic) {
            micFact.hidden = false;
            micBadge.textContent = MIC_TEXT[facts.mic];
            micBadge.classList.toggle('on', facts.mic === 'listening' || facts.mic === 'hearing' || facts.mic === 'transcribing');
            micBadge.classList.toggle('hearing', facts.mic === 'hearing');
        }
        targetRow.classList.toggle('has-target', !!target);
        targetRow.classList.toggle('blocked-target', !!target && target.registration !== 'active');
        targetName.textContent = target ? clip(target.name, MAX_NAME_LENGTH) : 'No target';
        targetStatus.textContent = target ? REGISTRATION_TEXT[target.registration] : '';
    }

    // Native state entry point: {"opening", "status": "shown" | "hidden", "facts"}. A state of an
    // earlier opening is ignored, so nothing late can bring back what was closed.
    window.chim4StatusHudSetState = function (json) {
        var state;
        if (typeof json !== 'string' || json.length > MAX_JSON_LENGTH) { return; }
        try { state = JSON.parse(json); } catch (error) { return; }
        if (!state || typeof state.opening !== 'string' || !NUMBER.test(state.opening)
            || newer(opening, state.opening)) { return; }
        opening = state.opening;
        render(state.status === 'shown' && validFacts(state.facts) ? state.facts : null);
    };
}());
