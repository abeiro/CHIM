/* The CHIM confirmation dialog: Buy/Cancel for a confirmed purchase, Give Gold/Cancel for a payment
   or Submit/Resist/Cancel for an arrest. Native code pushes the question and its kind in; the page sends back one answer per
   opening and stores, fetches and schedules nothing. */
(function () {
    'use strict';
    window.chim4ConfirmationVersion = 3;

    var NUMBER = /^[1-9][0-9]{0,19}$/;
    var MAX_JSON_LENGTH = 8192;
    var MAX_MESSAGE_LENGTH = 1024;
    // A click or key that was already on its way when the dialog appeared must not buy, give, submit
    // or resist anything.
    var ARM_DELAY_MS = 400;

    var root = document.getElementById('chim-confirmation');
    var title = document.getElementById('confirmation-title');
    var message = document.getElementById('confirmation-message');
    var cancelButton = document.getElementById('confirmation-cancel');
    var acceptButton = document.getElementById('confirmation-accept');
    var giveButton = document.getElementById('confirmation-give');
    var submitButton = document.getElementById('confirmation-submit');
    var resistButton = document.getElementById('confirmation-resist');
    var closeButton = document.getElementById('confirmation-close');

    // What each kind of question shows. Tab order: Cancel first, so the harmless answer is the
    // resting choice; then the effectful buttons in reading order; then the header's close control.
    // dismiss is what Cancel, Escape and the close control send; effectful answers wait for the arm delay.
    var KINDS = {
        purchase: {
            title: 'Confirm purchase',
            closeLabel: 'Cancel purchase',
            dismiss: 'cancel',
            shown: [acceptButton],
            controls: [cancelButton, acceptButton, closeButton],
            effectful: {buy: true}
        },
        payment: {
            title: 'Give Gold',
            closeLabel: 'Decline',
            dismiss: 'cancel',
            shown: [giveButton],
            controls: [cancelButton, giveButton, closeButton],
            effectful: {give: true}
        },
        arrest: {
            title: 'Arrest',
            closeLabel: 'Cancel',
            dismiss: 'dismiss',
            shown: [submitButton, resistButton],
            controls: [cancelButton, submitButton, resistButton, closeButton],
            effectful: {submit: true, resist: true}
        }
    };
    var ANSWER_BUTTONS = [acceptButton, giveButton, submitButton, resistButton];

    var opening = '', active = false, openedAt = 0, kind = KINDS.purchase;

    // Decimal receipts stay exact even beyond JavaScript's integer precision.
    function newer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // Removes the question, so a closed dialog never keeps an earlier question on the page.
    function hide() {
        active = false;
        root.hidden = true;
        message.textContent = '';
    }

    // Shows only the buttons of nextKind and names the dialog for it. data-kind lets the stylesheet
    // give the purchase's Cancel its own tint without changing the other questions.
    function applyKind(nextKind, kindName) {
        kind = nextKind;
        root.setAttribute('data-kind', kindName);
        title.textContent = kind.title;
        closeButton.setAttribute('aria-label', kind.closeLabel);
        closeButton.title = kind.closeLabel + ' (Esc)';
        ANSWER_BUTTONS.forEach(function (button) { button.hidden = kind.shown.indexOf(button) < 0; });
    }

    // Sends the one answer of this opening. The dialog is retired first, so a double click or a
    // second key press finds nothing to answer; native code checks the echoed opening and kind again.
    function answer(choice) {
        if (!active) { return; }
        if (kind.effectful[choice] === true && Date.now() - openedAt < ARM_DELAY_MS) { return; }
        var echoed = opening;
        hide();
        if (typeof window.chim4ConfirmationAnswer === 'function') {
            window.chim4ConfirmationAnswer(JSON.stringify({opening: echoed, answer: choice}));
        }
    }

    // Native state entry point: {"opening", "status": "open" | "closed", "kind": "purchase" |
    // "payment" | "arrest", "message"}. Only a newer opening can show the dialog, and only the current one can
    // close it. A state without a known kind shows nothing.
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
            || (state.kind !== 'purchase' && state.kind !== 'payment' && state.kind !== 'arrest')
            || typeof state.message !== 'string' || state.message.length === 0
            || state.message.length > MAX_MESSAGE_LENGTH) { return; }
        opening = state.opening;
        applyKind(KINDS[state.kind], state.kind);
        message.textContent = state.message;
        root.hidden = false;
        active = true;
        openedAt = Date.now();
        cancelButton.focus();
    };

    // Cancel and the close control send the harmless answer of the open kind.
    cancelButton.addEventListener('click', function () { answer(kind.dismiss); });
    closeButton.addEventListener('click', function () { answer(kind.dismiss); });
    acceptButton.addEventListener('click', function () { answer('buy'); });
    giveButton.addEventListener('click', function () { answer('give'); });
    submitButton.addEventListener('click', function () { answer('submit'); });
    resistButton.addEventListener('click', function () { answer('resist'); });

    // A click beside the panel must not take the keyboard away from the buttons.
    root.addEventListener('mousedown', function (event) {
        if (kind.controls.indexOf(event.target) < 0) { event.preventDefault(); }
    });

    // Escape always sends the harmless answer. Tab and the arrow keys stay inside the shown
    // controls; Enter and Space press the focused one, which is Cancel unless the player moved.
    document.addEventListener('keydown', function (event) {
        if (!active) { return; }
        var key = event.key;
        if (key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            answer(kind.dismiss);
            return;
        }
        var step = key === 'Tab' ? (event.shiftKey ? -1 : 1)
            : (key === 'ArrowRight' || key === 'ArrowDown') ? 1
            : (key === 'ArrowLeft' || key === 'ArrowUp') ? -1 : 0;
        if (step === 0) { return; }
        event.preventDefault();
        var controls = kind.controls;
        var index = controls.indexOf(document.activeElement);
        var next = index < 0 ? 0 : (index + step + controls.length) % controls.length;
        controls[next].focus();
    });
}());
