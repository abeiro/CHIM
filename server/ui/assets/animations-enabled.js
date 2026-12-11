/**
 * Animations (Configuration > World & Behavior): the per-row Enabled switch of the gesture catalog.
 *
 *   PATCH data-api-base + /gesture-variants/enabled   {key, enabled} -> {key, enabled, chosen}
 *
 * The choice is stored apart from the stock row: "chosen" says it now differs from the stock default, so the row
 * lists as Manual; switching back to the default makes it Stock again.
 *
 * Only an explicit press writes. Turning a variant off is always allowed; turning it on needs data-can-enable="1"
 * (set by the template from v.can_enable). An unavailable switch keeps focus (aria-disabled, not disabled) so its
 * reason stays reachable, and a press only repeats that reason. The switch changes only after the server answers,
 * and shows the state the server returned. A write whose outcome is unknown locks every switch until a reload.
 */
(() => {
    'use strict';
    const root = document.querySelector('.animations-page');
    const switches = root ? [...root.querySelectorAll('[data-anim-toggle]')] : [];
    const status = root?.querySelector('[data-anim-toggle-status]');
    if (!root || !status || switches.length === 0) return;

    const busyKeys = new Set();
    let uncertain = false, disposed = false;
    window.addEventListener('beforeunload', (event) => { if (busyKeys.size > 0) event.preventDefault(); });
    window.addEventListener('pagehide', (event) => { if (!event.persisted) disposed = true; });

    const say = (message, kind = 'info') => { status.dataset.kind = kind; status.textContent = message; };
    const nameOf = (button) => button.dataset.key;

    function renderSource(row, chosen, enabled) {
        const cell = row.querySelector('[data-anim-source-cell]');
        row.dataset.source = chosen ? 'manual' : 'stock';
        if (!cell) return;
        const badge = document.createElement('span');
        badge.className = 'library-source library-source--' + (chosen ? 'manual' : 'stock');
        badge.title = chosen ? 'Your own Enabled choice' : 'Shipped with this install';
        badge.textContent = chosen ? 'Manual' : 'Stock';
        const parts = [badge];
        if (chosen) {
            const note = document.createElement('span');
            note.className = 'library-source-note';
            note.textContent = 'stock is ' + (enabled ? 'off' : 'on');
            parts.push(note);
        }
        cell.replaceChildren(...parts);
    }

    function render(button, enabled, chosen = null) {
        const row = button.closest('[data-anim-variant]');
        const canEnable = button.dataset.canEnable === '1';
        button.setAttribute('aria-checked', enabled ? 'true' : 'false');
        button.querySelector('[data-anim-toggle-text]').textContent = enabled ? 'Enabled' : 'Disabled';
        const unavailable = uncertain || (!enabled && !canEnable);
        if (unavailable) button.setAttribute('aria-disabled', 'true'); else button.removeAttribute('aria-disabled');
        if (row) {
            const playable = enabled && row.dataset.eligibleWhenOn === '1';
            row.dataset.playable = playable ? '1' : '0';
            if (chosen !== null) renderSource(row, chosen, enabled);
        }
    }

    function lockAll() {
        uncertain = true;
        for (const button of switches) button.setAttribute('aria-disabled', 'true');
        say('The outcome of the last change is unknown. ', 'error');
        const link = document.createElement('a');
        link.href = window.location.href.split('#')[0];
        link.textContent = 'Reload the catalog';
        status.append(link, ' before changing another variant.');
    }

    async function save(key, enabled) {
        let response;
        try {
            response = await fetch(root.dataset.apiBase + '/gesture-variants/enabled', {
                method: 'PATCH', cache: 'no-store', credentials: 'same-origin',
                headers: {Accept: 'application/json', 'Content-Type': 'application/json', 'X-Chevo-Request': 'gesture-variants'},
                body: JSON.stringify({key, enabled}),
            });
        } catch {
            throw Object.assign(new Error('The server could not be reached.'), {status: 0});
        }
        let data = null;
        try { data = await response.json(); } catch { /* reported below */ }
        if (!response.ok) throw Object.assign(new Error((data && typeof data.error === 'string' && data.error) || ('Request failed (HTTP ' + response.status + ').')), {status: response.status});
        if (!data || data.key !== key || typeof data.enabled !== 'boolean' || typeof data.chosen !== 'boolean') throw Object.assign(new Error('The server returned an unreadable response.'), {status: response.status});
        return data;
    }

    for (const button of switches) {
        button.addEventListener('click', async () => {
            const key = nameOf(button);
            if (busyKeys.has(key) || disposed) return;
            if (uncertain) { lockAll(); return; }
            const current = button.getAttribute('aria-checked') === 'true';
            const target = !current;
            if (target && button.dataset.canEnable !== '1') {
                say(key + ' can’t be enabled: ' + button.dataset.reason + '.', 'error');
                return;
            }
            busyKeys.add(key);
            button.setAttribute('aria-busy', 'true');
            say((target ? 'Enabling ' : 'Disabling ') + key + '…');
            try {
                const result = await save(key, target);
                const saved = result.enabled;
                if (disposed) return;
                render(button, saved, result.chosen);
                root.dispatchEvent(new CustomEvent('anim:enabled-change', {detail: {key, enabled: saved}}));
                say(key + (saved ? ' enabled' : ' disabled') + (result.chosen ? ' (your choice; stock stays as shipped).' : ' (back to stock).') + (!saved && button.dataset.canEnable !== '1' ? ' It can’t be enabled again: ' + button.dataset.reason + '.' : ''));
            } catch (error) {
                if (disposed) return;
                if (error.status >= 400 && error.status < 500) {
                    render(button, current);
                    say(key + ' was not changed: ' + error.message, 'error');
                } else {
                    lockAll();
                }
            } finally {
                busyKeys.delete(key);
                button.setAttribute('aria-busy', 'false');
            }
        });
    }
})();
