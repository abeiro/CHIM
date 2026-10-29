/* Shared startup appearance projection. No commands, storage, network, focus or input handlers. */
(function () {
    'use strict';
    var root = document.documentElement;
    var sources = ['default', 'ini', 'mcm', 'invalid_default'];
    var sourceLabels = {default: 'default', ini: 'chim.ini', mcm: 'CHIM MCM', invalid_default: 'invalid setting; default used'};

    // Accept only the closed native presentation object; never interpret CSS, URLs or markup from it.
    // A malformed update restores the original appearance instead of retaining misleading partial settings.
    window.chim4AppearanceRender = function (json) {
        var value;
        try { value = typeof json === 'string' && json.length <= 1024 ? JSON.parse(json) : null; } catch (error) { value = null; }
        var valid = value && typeof value === 'object' && !Array.isArray(value)
            && Object.keys(value).length === 5 && value.schema === 'chim.appearance/1'
            && (value.theme === 'chim' || value.theme === 'skyui_inspired')
            && Number.isInteger(value.surfaceOpacity) && value.surfaceOpacity >= 85 && value.surfaceOpacity <= 100
            && sources.indexOf(value.themeSource) !== -1 && sources.indexOf(value.opacitySource) !== -1;
        var theme = valid ? value.theme : 'chim';
        var opacity = valid ? value.surfaceOpacity : 100;
        root.setAttribute('data-chim-theme', theme);
        root.style.setProperty('--chim-chat-alpha', String(0.95 * opacity / 100));
        root.style.setProperty('--chim-menu-alpha', String(0.98 * opacity / 100));
        root.style.setProperty('--chim-hud-alpha', String(0.6 * opacity / 100));
        root.style.setProperty('--chim-themed-hud-alpha', String(0.95 * opacity / 100));
        var note = document.getElementById('appearance-note');
        if (note) {
            note.textContent = valid
                ? 'Local appearance: ' + (theme === 'chim' ? 'CHIM' : 'SkyUI-inspired') + ' (' + sourceLabels[value.themeSource] + '), surface opacity '
                    + opacity + '% (' + sourceLabels[value.opacitySource] + '). MCM values take priority over [Appearance] in chim.ini. Fully restart Skyrim after changes. Presentation only.'
                : 'Appearance: CHIM default. Invalid native appearance metadata; defaults restored.';
        }
        return !!valid;
    };
}());
