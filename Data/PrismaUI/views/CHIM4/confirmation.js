/* Buy/Cancel dialog of a confirmed purchase. Native code pushes the question in; the page sends back
   one answer per opening and stores, fetches and schedules nothing. */
(function () {
    'use strict';
    window.chim4ConfirmationVersion = 1;

    var NUMBER = /^[1-9][0-9]{0,19}$/;
    var MAX_JSON_LENGTH = 8192;
    var MAX_MESSAGE_LENGTH = 1024;
    // A click or key that was already on its way when the dialog appeared must not buy anything.
    var BUY_ARM_DELAY_MS = 400;

    var root = document.getElementById('chim-confirmation');
    var message = document.getElementById('confirmation-message');
    var cancelButton = document.getElementById('confirmation-cancel');
    var acceptButton = document.getElementById('confirmation-accept');
    var closeButton = document.getElementById('confirmation-close');
    // Tab order: Cancel first, so it is the resting choice.
    var controls = [cancelButton, acceptButton, closeButton];

    var opening = '', active = false, openedAt = 0;

    // Decimal receipts stay exact even beyond JavaScript's integer precision.
    function newer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // Removes the question, so a closed dialog never keeps an earlier purchase on the page.
    function hide() {
        active = false;
        root.hidden = true;
        message.textContent = '';
    }

    // Sends the one answer of this opening. The dialog is retired first, so a double click or a
    // second key press finds nothing to answer; native code checks the echoed opening again.
    function answer(choice) {
        if (!active) { return; }
        if (choice === 'buy' && Date.now() - openedAt < BUY_ARM_DELAY_MS) { return; }
        var echoed = opening;
        hide();
        if (typeof window.chim4ConfirmationAnswer === 'function') {
            window.chim4ConfirmationAnswer(JSON.stringify({opening: echoed, answer: choice}));
        }
    }

    // Native state entry point: {"opening", "status": "open" | "closed", "message"}. Only a newer
    // opening can show the dialog, and only the current one can close it.
    window.chim4ConfirmationSetState = function (json) {
        var state;
        if (typeof json !== 'string' || json.length > MAX_JSON_LENGTH) { return; }
        try { state = JSON.parse(json); } catch (error) { return; }
        if (!state || typeof state.opening !== 'string' || !NUMBER.test(state.opening)) { return; }
        if (state.status === 'closed') {
            if (state.opening === opening) { hide(); }
            return;
        }
        if (state.status !== 'open' || !newer(state.opening, opening)
            || typeof state.message !== 'string' || state.message.length === 0
            || state.message.length > MAX_MESSAGE_LENGTH) { return; }
        opening = state.opening;
        message.textContent = state.message;
        root.hidden = false;
        active = true;
        openedAt = Date.now();
        cancelButton.focus();
    };

    cancelButton.addEventListener('click', function () { answer('cancel'); });
    closeButton.addEventListener('click', function () { answer('cancel'); });
    acceptButton.addEventListener('click', function () { answer('buy'); });

    // A click beside the panel must not take the keyboard away from the buttons.
    root.addEventListener('mousedown', function (event) {
        if (controls.indexOf(event.target) < 0) { event.preventDefault(); }
    });

    // Escape always cancels. Tab and the arrow keys stay inside the three controls; Enter and Space
    // press the focused one, which is Cancel unless the player moved.
    document.addEventListener('keydown', function (event) {
        if (!active) { return; }
        var key = event.key;
        if (key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            answer('cancel');
            return;
        }
        var step = key === 'Tab' ? (event.shiftKey ? -1 : 1)
            : (key === 'ArrowRight' || key === 'ArrowDown') ? 1
            : (key === 'ArrowLeft' || key === 'ArrowUp') ? -1 : 0;
        if (step === 0) { return; }
        event.preventDefault();
        var index = controls.indexOf(document.activeElement);
        var next = index < 0 ? 0 : (index + step + controls.length) % controls.length;
        controls[next].focus();
    });
}());
