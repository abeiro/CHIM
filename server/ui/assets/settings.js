/** Presents CHIM profiles and global settings through the existing guarded edit API. */

/**
 * The original Profiles page's "Profile Preset" row over native presets of saved profile settings.
 *
 * Labels and actions follow the original: Apply, Save as new…, Overwrite…, Export and Import.
 * Presets hold native profile settings only, each as a value or as inheritance; they never
 * touch the profile's name, prompt, slot or connectors. Every write sends the override
 * revisions this page read, so a profile or preset changed elsewhere is refused unchanged.
 */
window.ChimProfilePresets = (() => {
    'use strict';
    const NOTICE_KEY = 'chimProfilePresetNotice';
    const MAX_IMPORT_BYTES = 256 * 1024;
    const PATH = '/profile-settings-preset';

    // Mounts the row into its placeholder; the returned dispose closes any open dialog.
    function bind(root, {api, uiBase, profile, entries, isCurrent, blocked, unsavedSettings, unsavedEdits = () => null, writing = () => {}, onUnknownApply = () => {}, onApplied = () => {}, reload}) {
        if (!root || !profile) return () => {};
        const profileName = (typeof profile.label === 'string' && profile.label.trim()) || 'Unnamed profile';
        root.className = 'profile-preset-row';
        root.innerHTML = '<label class="profile-preset-label" for="profile_preset_select">Profile Preset</label>'
            + '<select id="profile_preset_select" class="profile-preset-select" aria-describedby="profile_preset_status"><option value="">Loading presets…</option></select>'
            + '<button type="button" class="btn-save profile-preset-apply" data-preset-apply disabled>Apply</button>'
            + '<div class="profile-preset-actions">'
            + '<button type="button" class="btn-secondary profile-preset-btn" data-preset-save-new>Save as new…</button>'
            + '<button type="button" class="btn-secondary profile-preset-btn" data-preset-overwrite disabled>Overwrite…</button>'
            + '<button type="button" class="btn-secondary profile-preset-btn" data-preset-export aria-label="Export preset" disabled>Export</button>'
            + '<button type="button" class="btn-secondary profile-preset-btn" data-preset-import aria-label="Import preset">Import</button></div>'
            + '<input type="file" class="profile-preset-file" accept="application/json,.json" tabindex="-1" aria-hidden="true" hidden>'
            + '<span id="profile_preset_status" class="profile-preset-status" role="status" aria-live="polite"></span>';
        const select = root.querySelector('select'), status = root.querySelector('[role=status]'), file = root.querySelector('input[type=file]');
        const applyButton = root.querySelector('[data-preset-apply]'), saveNewButton = root.querySelector('[data-preset-save-new]');
        const overwriteButton = root.querySelector('[data-preset-overwrite]'), exportButton = root.querySelector('[data-preset-export]');
        const importButton = root.querySelector('[data-preset-import]');
        let presets = [], loading = true, pending = false, unknown = false, applied = false, disposed = false, dialog = null;

        const setStatus = (message, tone) => {
            status.textContent = message || '';
            status.classList.toggle('is-error', tone === 'error');
            status.classList.toggle('is-success', tone === 'success');
        };
        const selected = () => presets.find((preset) => String(preset.id) === select.value) || null;
        const current = () => !disposed && isCurrent();
        // Native presets are all saved by users, so a selection may be overwritten and exported.
        const sync = () => {
            const chosen = selected(), locked = loading || pending || unknown || applied;
            select.disabled = locked;
            applyButton.disabled = locked || !chosen;
            saveNewButton.disabled = locked;
            overwriteButton.disabled = locked || !chosen;
            exportButton.disabled = locked || !chosen;
            // Import reloads the list, so it waits for the first list load to finish.
            importButton.disabled = locked;
            root.setAttribute('aria-busy', String(loading || pending));
        };
        const render = (selectId) => {
            select.replaceChildren(new Option('Choose preset…', ''));
            for (const preset of presets) {
                const option = new Option(preset.name, String(preset.id));
                option.dataset.presetDescription = preset.description || '';
                select.append(option);
            }
            select.value = selectId != null && presets.some((preset) => preset.id === selectId) ? String(selectId) : '';
            sync();
        };
        const validItem = (item) => item && Number.isSafeInteger(item.id) && item.id > 0 && typeof item.name === 'string'
            && item.name.trim() !== '' && Number.isSafeInteger(item.revision) && item.revision > 0;
        const load = async (selectId = null) => {
            const result = await api(PATH);
            if (!current()) return false;
            if (!Array.isArray(result?.items) || !result.items.every(validItem)) throw new Error('The server returned an invalid preset list.');
            presets = result.items;
            render(selectId);
            return true;
        };
        // The editor's current override revisions; the server refuses them if the saved profile moved on.
        // Presets never hold the named-profile Latest Diary opt-in, so the server compares every other revision only.
        const expected = () => Object.fromEntries(entries.filter((entry) => entry.key !== 'diary.latest_context.enabled')
            .map((entry) => [entry.key, entry.override.revision]));
        // An unknown answer may have written; block further preset writes until the page is reloaded.
        const failed = (error, prefix) => {
            const uncertain = !error.status || error.status >= 500;
            if (uncertain) unknown = true;
            const message = uncertain
                ? prefix + ': outcome unknown. Reload the profile to check before using presets again.'
                : prefix + ': ' + (error.message || 'Unknown error');
            setStatus(message, 'error');
            return message;
        };
        const refusedByEditor = () => {
            if (blocked()) return 'Wait for the current save to finish, or reload if a save outcome is unknown.';
            return '';
        };

        // One modal at a time; Escape and Cancel are refused while its request runs.
        const openDialog = (html, trigger) => {
            const element = document.createElement('dialog');
            element.className = 'chim-settings transfer-dialog profile-preset-dialog';
            element.innerHTML = html;
            let busy = false;
            const close = (restore = true) => {
                if (busy || !element.isConnected) return;
                element.close();
                element.remove();
                dialog = null;
                if (restore && current()) trigger.focus();
            };
            element.addEventListener('cancel', (event) => { event.preventDefault(); close(); });
            element.querySelector('[data-cancel]').addEventListener('click', () => close());
            (root.closest('.chim-settings') || document.body).append(element);
            dialog = {element, close, setBusy: (state) => { busy = state; }};
            element.showModal();
            return dialog;
        };
        // Apply reloads the profile; describe every draft that reload would discard.
        const sameEdits = (a, b) => (a?.fingerprint ?? null) === (b?.fingerprint ?? null);
        const editsWarning = (edits) => edits
            ? ' This profile has ' + edits.count + ' unsaved ' + (edits.count === 1 ? 'edit' : 'edits') + ' (' + edits.areas.join(', ') + ') that will be discarded.'
            : ' This profile has no unsaved edits.';

        const confirmAction = ({title, description, confirmLabel, trigger, run}) => {
            if (dialog || pending || unknown || applied) return;
            const opened = openDialog('<h2 id="profile_preset_modal_title"></h2><p id="profile_preset_modal_desc"></p><p data-message role="alert"></p>'
                + '<div class="transfer-actions"><button type="button" data-cancel>Cancel</button><button type="button" class="btn-save" data-confirm></button></div>', trigger);
            const {element} = opened;
            element.setAttribute('aria-labelledby', 'profile_preset_modal_title');
            element.setAttribute('aria-describedby', 'profile_preset_modal_desc');
            element.querySelector('h2').textContent = title;
            element.querySelector('#profile_preset_modal_desc').textContent = description;
            const confirm = element.querySelector('[data-confirm]'), cancel = element.querySelector('[data-cancel]');
            confirm.textContent = confirmLabel;
            cancel.focus();
            confirm.addEventListener('click', async () => {
                const refusal = refusedByEditor();
                if (refusal) { element.querySelector('[data-message]').textContent = refusal; return; }
                opened.setBusy(true);
                confirm.disabled = cancel.disabled = true;
                const keepOpen = await run(element);
                opened.setBusy(false);
                if (keepOpen) { confirm.disabled = unknown || applied; cancel.disabled = false; cancel.focus(); }
                else opened.close();
            });
        };

        select.addEventListener('change', () => { sync(); setStatus(selected()?.description || ''); });

        applyButton.addEventListener('click', () => {
            const preset = selected();
            if (!preset) return;
            // The discard the user acknowledges; confirmation and dispatch both recheck it.
            let acknowledged = unsavedEdits();
            confirmAction({
                title: 'Apply "' + preset.name + '" to "' + profileName + '"?',
                description: 'This saves immediately and reloads "' + profileName + '".'
                    + ' Only the settings stored in the preset change; the saved name, prompt, slot and connectors are kept.'
                    + editsWarning(acknowledged),
                confirmLabel: acknowledged ? 'Discard Edits and Apply' : 'Apply Preset',
                trigger: applyButton,
                run: async (element) => {
                    const message = element.querySelector('[data-message]');
                    const edits = unsavedEdits();
                    if (!sameEdits(edits, acknowledged)) {
                        acknowledged = edits;
                        element.querySelector('#profile_preset_modal_desc').textContent = 'Your unsaved edits changed while this dialog was open.'
                            + editsWarning(edits) + ' Confirm again to apply, or Cancel to keep editing.';
                        element.querySelector('[data-confirm]').textContent = edits ? 'Discard Edits and Apply' : 'Apply Preset';
                        message.textContent = 'Nothing was applied.';
                        return true;
                    }
                    pending = true; sync(); applyButton.textContent = 'Applying...';
                    setStatus('Applying "' + preset.name + '"...');
                    writing(true);
                    let wrote = false;
                    try {
                        let result;
                        try {
                            result = await api(PATH + '/' + preset.id + '/apply', {profile_id: profile.id, expected: expected(), expected_revision: preset.revision}, 'POST');
                        } finally { writing(false); }
                        if (!current()) return false;
                        if (result?.preset_id !== preset.id || result.profile_id !== profile.id || typeof result.changed !== 'boolean') {
                            throw new Error('The apply answer is incomplete.');
                        }
                        wrote = true;
                        if (result.changed) onApplied();
                        const kept = Array.isArray(result.kept) && result.kept.length ? ' ' + result.kept.length + ' newer settings not in the preset were kept.' : '';
                        const notice = (result.changed ? 'Applied preset "' : 'Preset already matched: "') + (result.preset_name || preset.name)
                            + '" to "' + (result.profile_name || profileName) + '".' + kept;
                        pending = false;
                        applyButton.textContent = 'Apply';
                        // The saved profile moved on, so this editor's revisions are stale either way.
                        applied = true;
                        if (!sameEdits(unsavedEdits(), acknowledged)) {
                            sync();
                            setStatus(notice + ' Unsaved edits made during the apply were kept and the page was not reloaded.'
                                + ' Copy them, then reload this profile to see the preset.', 'error');
                            return false;
                        }
                        try { window.sessionStorage.setItem(NOTICE_KEY, JSON.stringify({profile: profile.id, notice})); } catch { /* The page still reloads. */ }
                        sync();
                        setStatus(notice, 'success');
                        // Reload this profile with the editor's URL state: categories and list page.
                        const destination = new URL(window.location.href);
                        for (const [name, value] of Object.entries({tab: 'profiles', profile: String(profile.id)})) destination.searchParams.set(name, value);
                        destination.searchParams.delete('scope');
                        reload(destination.href);
                        return false;
                    } catch (error) {
                        if (!current() || wrote) return false;
                        pending = false; applyButton.textContent = 'Apply'; sync();
                        message.textContent = failed(error, 'Could not apply preset');
                        if (unknown) onUnknownApply();
                        return true;
                    }
                },
            });
        });

        overwriteButton.addEventListener('click', () => {
            const preset = selected();
            if (!preset) return;
            const unsaved = unsavedSettings();
            confirmAction({
                title: 'Overwrite "' + preset.name + '"?',
                description: 'The preset will be replaced with the current settings for "' + profileName + '".'
                    + ' Presets use saved settings' + (unsaved ? '; save or discard your unsaved setting edits first.' : '.'),
                confirmLabel: 'Overwrite Preset',
                trigger: overwriteButton,
                run: async (element) => {
                    if (unsavedSettings()) { element.querySelector('[data-message]').textContent = 'Save or discard unsaved setting edits first. Presets use saved settings.'; return true; }
                    pending = true; sync(); setStatus('Saving "' + preset.name + '"...');
                    try {
                        const result = await api(PATH + '/' + preset.id, {profile_id: profile.id, expected: expected(), expected_revision: preset.revision}, 'PUT');
                        if (!current()) return false;
                        if (!validItem(result?.preset) || result.preset.id !== preset.id) throw new Error('The overwrite answer is incomplete.');
                        Object.assign(preset, result.preset);
                        pending = false;
                        await load(preset.id).catch(() => render(preset.id));
                        setStatus('Updated preset "' + result.preset.name + '".', 'success');
                        return false;
                    } catch (error) {
                        if (!current()) return false;
                        pending = false; sync();
                        element.querySelector('[data-message]').textContent = failed(error, 'Could not overwrite preset');
                        return true;
                    }
                },
            });
        });

        saveNewButton.addEventListener('click', () => {
            if (dialog || pending || unknown || applied) return;
            const opened = openDialog('<h2 id="profile_preset_name_title">Save as new preset</h2><p id="profile_preset_name_desc"></p>'
                + '<label for="profile_preset_name_input">Preset name<input type="text" id="profile_preset_name_input" maxlength="60" autocomplete="off" spellcheck="false" aria-describedby="profile_preset_name_message"></label>'
                + '<p id="profile_preset_name_message" class="profile-preset-modal-message" role="status" aria-live="polite"></p>'
                + '<div class="transfer-actions"><button type="button" data-cancel>Cancel</button><button type="button" class="btn-save" data-save>Save Preset</button></div>', saveNewButton);
            const {element} = opened;
            element.setAttribute('aria-labelledby', 'profile_preset_name_title');
            element.setAttribute('aria-describedby', 'profile_preset_name_desc');
            element.querySelector('#profile_preset_name_desc').textContent = 'Saves the current settings for "' + profileName + '" as a preset.'
                + ' Presets use saved settings; the name, prompt, slot and connectors are not included.';
            const input = element.querySelector('input'), message = element.querySelector('[role=status]');
            const save = element.querySelector('[data-save]'), cancel = element.querySelector('[data-cancel]');
            const setMessage = (text, tone) => { message.textContent = text; message.classList.toggle('is-error', tone === 'error'); };
            input.value = profileName.slice(0, 60);
            input.focus();
            input.select();
            const submit = async () => {
                if (pending) return;
                const name = input.value.trim();
                if (name === '') { setMessage('Enter a preset name.', 'error'); input.focus(); return; }
                const refusal = refusedByEditor() || (unsavedSettings() ? 'Save or discard unsaved setting edits first. Presets use saved settings.' : '');
                if (refusal) { setMessage(refusal, 'error'); return; }
                opened.setBusy(true); pending = true; sync();
                input.disabled = save.disabled = cancel.disabled = true;
                save.textContent = 'Saving...';
                setMessage('Saving...');
                try {
                    const result = await api(PATH, {name, profile_id: profile.id, expected: expected()}, 'POST');
                    if (!current()) return;
                    if (!validItem(result?.preset)) throw new Error('The save answer is incomplete.');
                    pending = false;
                    // Re-enable the row first: focus cannot return to a disabled trigger.
                    sync();
                    opened.setBusy(false);
                    opened.close(false);
                    saveNewButton.focus();
                    await load(result.preset.id).catch(() => { presets.push(result.preset); render(result.preset.id); });
                    setStatus('Saved preset "' + result.preset.name + '".', 'success');
                } catch (error) {
                    if (!current()) return;
                    pending = false; sync();
                    opened.setBusy(false);
                    const uncertain = !error.status || error.status >= 500;
                    setMessage(uncertain ? failed(error, 'Could not save preset') : (error.message || 'Could not save preset.'), 'error');
                    input.disabled = cancel.disabled = false;
                    save.disabled = unknown;
                    save.textContent = 'Save Preset';
                    input.focus();
                }
            };
            save.addEventListener('click', submit);
            input.addEventListener('keydown', (event) => { if (event.key === 'Enter') { event.preventDefault(); submit(); } });
        });

        exportButton.addEventListener('click', async () => {
            const preset = selected();
            if (!preset || pending || unknown || applied) return;
            pending = true; sync(); setStatus('Exporting "' + preset.name + '"...');
            try {
                const result = await api(PATH + '/' + preset.id + '/export');
                if (!current()) return;
                if (result?.document?.format !== 'chim4-profile-settings-preset' || typeof result.filename !== 'string') throw new Error('Export was empty');
                const url = URL.createObjectURL(new Blob([JSON.stringify(result.document, null, 2)], {type: 'application/json'}));
                const link = document.createElement('a');
                link.href = url;
                link.download = result.filename.replace(/[^A-Za-z0-9_.-]+/g, '_') || 'profile_preset.json';
                document.body.append(link);
                link.click();
                link.remove();
                setTimeout(() => URL.revokeObjectURL(url), 1000);
                setStatus('Exported "' + preset.name + '".', 'success');
            } catch (error) {
                // Export only reads, so a failure never blocks later writes.
                if (current()) setStatus('Could not export preset: ' + (error.message || 'Unknown error'), 'error');
            } finally {
                if (current()) { pending = false; sync(); exportButton.focus(); }
            }
        });

        importButton.addEventListener('click', () => {
            if (loading || pending || unknown || applied) return;
            file.value = '';
            file.click();
        });
        file.addEventListener('change', () => {
            const chosen = file.files?.[0];
            if (!chosen) return;
            if (chosen.size > MAX_IMPORT_BYTES) {
                file.value = '';
                setStatus('That file is too large. Preset files must be under 256 KB.', 'error');
                importButton.focus();
                return;
            }
            const reader = new FileReader();
            reader.onerror = () => { file.value = ''; setStatus('Could not read that file.', 'error'); importButton.focus(); };
            reader.onload = async () => {
                file.value = '';
                let document_ = null;
                try { document_ = JSON.parse(String(reader.result || '')); } catch { document_ = null; }
                if (!document_ || typeof document_ !== 'object' || Array.isArray(document_)) {
                    setStatus('That file is not a valid preset export.', 'error');
                    importButton.focus();
                    return;
                }
                if (loading || pending || unknown || applied || !current()) return;
                pending = true; sync(); setStatus('Importing preset...');
                try {
                    const result = await api(PATH + '/import', {document: document_}, 'POST');
                    if (!current()) return;
                    if (!validItem(result?.preset)) throw new Error('The import answer is incomplete.');
                    pending = false;
                    await load(result.preset.id).catch(() => { presets.push(result.preset); render(result.preset.id); });
                    setStatus('Imported preset "' + result.preset.name + '". Select it and choose Apply to use it.', 'success');
                } catch (error) {
                    if (current()) { pending = false; failed(error, 'Could not import preset'); }
                } finally {
                    if (current()) { pending = false; sync(); importButton.focus(); }
                }
            };
            reader.readAsText(chosen);
        });

        // A notice from an apply that reloaded this profile.
        try {
            const stored = JSON.parse(window.sessionStorage.getItem(NOTICE_KEY) || 'null');
            if (stored && stored.profile === profile.id && typeof stored.notice === 'string') {
                window.sessionStorage.removeItem(NOTICE_KEY);
                setStatus(stored.notice, 'success');
            }
        } catch { /* Session storage is optional. */ }

        sync();
        load().then(() => { loading = false; sync(); }).catch((error) => {
            if (!current()) return;
            loading = false;
            presets = [];
            render(null);
            select.disabled = applyButton.disabled = overwriteButton.disabled = exportButton.disabled = saveNewButton.disabled = true;
            setStatus('Presets could not be loaded: ' + (error.message || 'Unknown error') + ' Reload to try again.', 'error');
        });

        return () => { disposed = true; if (dialog) { dialog.setBusy(false); dialog.close(false); } };
    }
    return {bind};
})();

window.ChimSettings = (() => {
    'use strict';
    // Connector and profile record IDs stay in values, links and keys only: a record reads as its label, an unnamed
    // connector by its model or driver, an unnamed profile as such.
    const cleanText = (value) => typeof value === 'string' ? value.trim() : '';
    const connectorTitle = (item) => cleanText(item?.label) || (cleanText(item?.model) || cleanText(item?.driver)
        ? 'Unnamed · ' + (cleanText(item?.model) || cleanText(item?.driver)) : 'Unnamed connector');
    // An option names the record, then its model once (an unnamed record already reads as its model).
    const connectorOption = (item) => connectorTitle(item) + (cleanText(item?.label) && cleanText(item?.model) ? ' · ' + cleanText(item.model) : '');
    const profileTitle = (item) => cleanText(item?.label) || 'Unnamed profile';
    const escape = (value) => String(value ?? '').replace(/[&<>"']/g, (c) => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
    // Verify the saved owner and submitted fields before adopting a write acknowledgment.
    const verifyProfile = (item, id, fields = {}) => {
        if (!Number.isSafeInteger(item?.id) || item.id <= 0 || item.id > 2147483647 || item.id !== id
            || Object.entries(fields).some(([key,value]) => !Object.hasOwn(item,key) || item[key] !== value)) {
            throw new Error('Invalid profile response. Reload Profiles to check the saved outcome.');
        }
    };
    // Tab keys stay as they were so saved links, bookmarks and other pages' links keep working; only the labels changed.
    const categories = {'prompt-rechat':'Dialogue','global-connectors':'Models','ai-memory':'Memory','context-knowledge':'Context','world':'World rules'};
    // Where each setting is shown: [Settings tab, group card]. Which model does a job lives in Models; whether a feature runs,
    // and how often, lives with that feature. Player voice defaults belong to the Player page only. Keys added later and not
    // listed here still appear, in an "Other settings" card of the tab their first key segment suggests.
    const placement = {
        'player.respeech':['player','Global voice defaults'],
        'player.auto_chat':['player','Global voice defaults'],
        'player.tts':['player','Global voice defaults'],
        'player.tts_connector_id':['player','Global voice defaults'],
        'player.voice_id':['player','Global voice defaults'],
        'player.tts_filter_preset':['player','Global voice defaults'],
        'player.menu_voice':['player','Global voice defaults'],
        'player.menu_voice_mode':['player','Global voice defaults'],
        'player.menu_voice_wait':['player','Global voice defaults'],
        'player.menu_voice_skip_goodbye':['player','Global voice defaults'],
        'player.menu_voice_cold_wait_ms':['player','Global voice defaults'],
        // Models: settings-connectors.js lays these out by key; the group names only matter without that view.
        'llm.conversation_mode':['global-connectors','Chat models'],
        'llm.background.default_connector_id':['global-connectors','Task connectors'],
        'llm.background.small_connector_id':['global-connectors','Task connectors'],
        'llm.background.large_connector_id':['global-connectors','Task connectors'],
        'llm.character_connector_id':['global-connectors','Task connectors'],
        'llm.director_connector_id':['global-connectors','Task connectors'],
        'director.auto.enabled':['global-connectors','Task connectors'],
        'director.auto.chance':['global-connectors','Task connectors'],
        'director.auto.min_gap_seconds':['global-connectors','Task connectors'],
        'director.auto.max_per_hour':['global-connectors','Task connectors'],
        'director.auto.max_judgements_per_hour':['global-connectors','Task connectors'],
        'director.auto.quiet_seconds':['global-connectors','Task connectors'],
        'llm.player_respeech_connector_id':['global-connectors','Task connectors'],
        'llm.player_auto_chat_connector_id':['global-connectors','Task connectors'],
        'llm.decisions_connector_id':['global-connectors','Decisions'],
        'decisions.enabled':['global-connectors','Decisions'],
        'decisions.confidence_floor':['global-connectors','Decisions'],
        'quest.dialogue_intent.enabled':['global-connectors','Decisions'],
        'scene.classifier.enabled':['global-connectors','Decisions'],
        'scene.classifier.connector_id':['global-connectors','Decisions'],
        'quest.engine.connector_id':['global-connectors','Decisions'],
        'speech.target_connector_id':['global-connectors','Decisions'],
        'oghma.routing_connector_id':['global-connectors','Decisions'],
        'llm.action_fallback_connector_id':['global-connectors','Decisions'],
        'llm.action_fallback_always':['global-connectors','Decisions'],
        'relationship.evaluation.enabled':['global-connectors','Relationship evaluation'],
        'relationship.evaluation.connector_id':['global-connectors','Relationship evaluation'],
        'quest.creation.connector_id':['global-connectors','Quest creation'],
        'stt.connector_id':['global-connectors','Speech input'],
        // Open mic and transcript checks. The device and the two calibrated levels are written by the game.
        'speech.open_mic.enabled':['global-connectors','Speech input'],
        'speech.open_mic.npc_voice_policy':['global-connectors','Speech input'],
        'speech.open_mic.end_delay_ms':['global-connectors','Speech input'],
        'speech.open_mic.min_speech_ms':['global-connectors','Speech input'],
        'speech.open_mic.margin_db':['global-connectors','Speech input'],
        'speech.open_mic.pause_in_combat':['global-connectors','Speech input'],
        'speech.open_mic.loudness_speech_mode':['global-connectors','Speech input'],
        'speech.open_mic.max_per_minute':['global-connectors','Speech input'],
        'speech.open_mic.device_id':['global-connectors','Speech input'],
        'speech.open_mic.noise_floor_dbfs':['global-connectors','Speech input'],
        'speech.open_mic.speech_level_dbfs':['global-connectors','Speech input'],
        'speech.echo_guard':['global-connectors','Speech input'],
        'speech.filler_filter':['global-connectors','Speech input'],
        'tts.npc_connector_id':['global-connectors','NPC voice & pronunciation'],
        'tts.pronunciation.rules':['global-connectors','Voice'],
        'tts.filler_voices':['global-connectors','Voice'],
        'tts.pronunciation.defaults':['global-connectors','Voice'],
        // Read only while Active chat mode is Rotate; a scoped switch, so profiles get it too. Shown beside the chat modes.
        'dialogue.connector.rotate':['global-connectors','Chat models'],
        'llm.dialogue_fallback_connector_id':['global-connectors','Chat models'],
        'llm.dialogue_first_text_seconds':['global-connectors','Chat models'],
        // Task models edited here rather than mirrored from their feature's tab.
        'memory.middle_term.llm_connector_id':['global-connectors','Task connectors'],
        'biography.generation.connector_id':['global-connectors','Task connectors'],
        'bgl.llm_connector_id':['global-connectors','Task connectors'],
        'vision.connector_id':['global-connectors','Vision'],
        // Dialogue. Prompt head leads the default view: first row of the first group of the first tab.
        'dialogue.roleplay_guidance':['prompt-rechat','Dialogue'],
        'dialogue.reply_language':['prompt-rechat','Dialogue'],
        'dialogue.reply_language_from_voice':['prompt-rechat','Dialogue'],
        'dialogue.reply_word_target':['prompt-rechat','Dialogue'],
        'dialogue.emotions':['prompt-rechat','Dialogue'],
        'diary.latest_context.enabled':['prompt-rechat','Dialogue'],
        // Global, named profile and NPC; never NPC Defaults, the legacy fallback profile or compat entries.
        'dialogue.private_thoughts.enabled':['prompt-rechat','Dialogue'],
        'dialogue.compact_prompt_info':['prompt-rechat','Dialogue'],
        'dialogue.inline_narration.mode':['prompt-rechat','Inline narration'],
        'dialogue.inline_narration.strip_npc_marks':['prompt-rechat','Inline narration'],
        'dialogue.inline_narration.preserve_in_context':['prompt-rechat','Inline narration'],
        // Global only: the player's own speech, edited beside the NPC reply rows (the Player page links here).
        'player.input_asterisks':['prompt-rechat','Inline narration'],
        'player.respeech_stage_directions':['prompt-rechat','Inline narration'],
        'dialogue.rechat.mode':['prompt-rechat','Rechat'],
        'dialogue.rechat.strict_reply':['prompt-rechat','Rechat'],
        'dialogue.rechat.follow_up_limit':['prompt-rechat','Rechat'],
        'dialogue.rechat.follow_up_chance':['prompt-rechat','Rechat'],
        // Profile-only: shown in a profile's Rechat card; the Global Rechat card links to Profiles.
        'dialogue.rechat.allow_actions':['prompt-rechat','Rechat'],
        'dialogue.companion_comments.enabled':['prompt-rechat','Unprompted speech'],
        'dialogue.companion_comments.chance':['prompt-rechat','Unprompted speech'],
        'dialogue.event_comments.types':['prompt-rechat','Unprompted speech'],
        'dialogue.event_comments.chance':['prompt-rechat','Unprompted speech'],
        'dialogue.event_comments.rules':['prompt-rechat','Unprompted speech'],
        'dialogue.event_comments.npc_cooldown_seconds':['prompt-rechat','Unprompted speech'],
        'dialogue.interjections.enabled':['prompt-rechat','Unprompted speech'],
        'dialogue.unprompted.min_gap_seconds':['prompt-rechat','Unprompted speech'],
        'dialogue.unprompted.max_per_10_minutes':['prompt-rechat','Unprompted speech'],
        'dialogue.combat_barks.cooldown_seconds':['prompt-rechat','Unprompted speech'],
        'dialogue.bored_event.chance':['prompt-rechat','Unprompted speech'],
        'quest.npc_comments.enabled':['prompt-rechat','Unprompted speech'],
        'quest.npc_comments.chance':['prompt-rechat','Unprompted speech'],
        'quest.npc_comments.cooldown_minutes':['prompt-rechat','Unprompted speech'],
        'book.comments_enabled':['prompt-rechat','Books'],
        'book.passages_before_comment':['prompt-rechat','Books'],
        'actions.use_soulgaze.authorized':['prompt-rechat','Actions'],
        // Memory
        'memory.summary.enabled':['ai-memory','Memory'],
        'memory.compact_scene_history':['ai-memory','Memory'],
        'memory.compact_scene_history.limit':['ai-memory','Memory'],
        'memory.gap_memories.limit':['ai-memory','Memory'],
        'memory.middle_term.enabled':['ai-memory','Memory'],
        'memory.middle_term.min_memories':['ai-memory','Memory'],
        'memory.middle_term.keep':['ai-memory','Memory'],
        'memory.recall.enabled':['ai-memory','Memory'],
        'memory.recall.limit':['ai-memory','Memory'],
        'minime.enabled':['ai-memory','MiniMe'],
        'minime.url':['ai-memory','MiniMe'],
        'minime.action_trigger':['ai-memory','MiniMe'],
        'relationships.update_chance':['ai-memory','Relationships'],
        'relationships.never_clear_data':['ai-memory','Relationships'],
        'timeline.rollback_prompt_days':['ai-memory','Save loading'],
        'timeline.kept_branches':['ai-memory','Save loading'],
        'biography.dynamic.enabled':['ai-memory','Dynamic profiles'],
        'biography.dynamic.npc_default':['ai-memory','Dynamic profiles'],
        'biography.dynamic.fields':['ai-memory','Dynamic profiles'],
        'biography.dynamic.min_events':['ai-memory','Dynamic profiles'],
        'biography.dynamic.min_update_events':['ai-memory','Dynamic profiles'],
        'biography.dynamic.max_events':['ai-memory','Dynamic profiles'],
        'biography.dynamic.max_event_tokens':['ai-memory','Dynamic profiles'],
        'biography.dynamic.min_interval_hours':['ai-memory','Dynamic profiles'],
        'biography.autofill.enabled':['ai-memory','First biographies'],
        'biography.autofill.min_lines':['ai-memory','First biographies'],
        // Automatic NPC diaries after a wait: the Global cooldown. Its wording (diary.prompt) has no row; Prompts Manager edits it.
        'diary.cooldown_seconds':['ai-memory','NPC diaries'],
        'diary.prompt':['ai-memory','NPC diaries'],
        // Context: what goes into the prompt.
        'context.prompt_excluded_sections':['context-knowledge','Prompt sections'],
        'context.group_nearby_items':['context-knowledge','Prompt sections'],
        'context.include.active_quests':['context-knowledge','Prompt sections'],
        'context.include.power_awareness':['context-knowledge','Prompt sections'],
        'context.include.player_identity':['context-knowledge','Prompt sections'],
        'context.include.transformation_state':['context-knowledge','Prompt sections'],
        'context.include.speech_tags':['context-knowledge','Prompt sections'],
        'context.include.listener_factions':['context-knowledge','Prompt sections'],
        'context.include.nearby_actor_factions':['context-knowledge','Prompt sections'],
        'context.history_mode':['context-knowledge','History'],
        'context.max_events':['context-knowledge','History'],
        'context.max_tokens':['context-knowledge','History'],
        'context.history_timestamps':['context-knowledge','History'],
        'context.exact_timestamps':['context-knowledge','History'],
        'context.rough_timestamps':['context-knowledge','History'],
        'context.skyrim_start_date':['context-knowledge','History'],
        'context.history_excluded_event_types':['context-knowledge','Recorded events'],
        'context.hide_ambient_combat':['context-knowledge','Recorded events'],
        'context.include.ambient_dialogue':['context-knowledge','Recorded events'],
        'context.include.book_read':['context-knowledge','Recorded events'],
        'context.include.npc_action':['context-knowledge','Recorded events'],
        'context.include.player_action':['context-knowledge','Recorded events'],
        'context.include.location':['context-knowledge','Recorded events'],
        'context.include.time_skip':['context-knowledge','Recorded events'],
        'context.include.quest_progress':['context-knowledge','Recorded events'],
        'context.include.bgl_thought':['context-knowledge','Recorded events'],
        'context.include.bgl_conversation':['context-knowledge','Recorded events'],
        'context.include.first_meeting':['context-knowledge','Recorded events'],
        'context.first_meeting.exchanges':['context-knowledge','Recorded events'],
        'context.record.npc_spell_casts':['context-knowledge','Recorded events'],
        'context.record.ignored_spells':['context-knowledge','Recorded events'],
        'context.include.editor_event':['context-knowledge','Recorded events'],
        'context.include.nearby_items':['context-knowledge','Items'],
        'context.include.nearby_items_descriptions_only':['context-knowledge','Items'],
        'context.include.inventory_items_descriptions_only':['context-knowledge','Items'],
        'context.pickup_min_value':['context-knowledge','Items'],
        'context.prompt_excluded_items':['context-knowledge','Items'],
        'location.vicinity':['context-knowledge','Places'],
        'location.near_radius':['context-knowledge','Places'],
        'location.around_radius':['context-knowledge','Places'],
        'context.prompt_excluded_locations':['context-knowledge','Places'],
        'oghma.enabled':['context-knowledge','Oghma'],
        'oghma.max_articles':['context-knowledge','Oghma'],
        'oghma.force_location':['context-knowledge','Oghma'],
        'oghma.force_race':['context-knowledge','Oghma'],
        'oghma.updates.enabled':['context-knowledge','Oghma'],
        'oghma.updates.shadow':['context-knowledge','Oghma'],
        'oghma.gameplay.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.shadow':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.talk_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.party_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.relationship_affinity':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.bgl_counts':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.heard_of':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.heard_of_per_line':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.knows.max_names_per_level':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.deaths':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.crime_murder':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.crime_assault':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.crime_theft':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.crime_pickpocket':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.place_articles':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.facts.max_per_article_day':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.hold_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.faction_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.neighbour_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.common_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.in_prompt':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.max_age_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.judge':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.lifetime.minor':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.lifetime.notable':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.lifetime.major':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.lifetime.legendary':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.reach.minor':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.reach.notable':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.reach.major':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.reach.legendary':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.legendary_lore':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.retire_after_days':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.group.window_hours':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.group.min_deaths':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.scanner.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.scanner.max_log_chars':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.scanner.max_per_day':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.rumors.threshold.notable':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.threshold.major':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.threshold.legendary':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.death':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.murder':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.crime':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.assault':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.fight':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.follower':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.famous':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.settlement':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.witnessed':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.crowd':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.crowd_size':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.bounty':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.big_bounty':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.bounty':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.big_bounty':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.extra_death':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.dragon_kill':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.stronger_kill':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.dragon_soul':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.shout':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.transform':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.reanimate':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.jarl_change':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.rumors.points.hold_side':['context-knowledge','Dynamic Oghma scores'],
        'oghma.gameplay.npc.learns':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.npc.tracked':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.worker.batch':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.bgl.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.bgl.facts':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.bgl.letters':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.lore.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.lore.per_line':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.places.discovered':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.books.enabled':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.books.topics_per_book':['context-knowledge','Dynamic Oghma'],
        'oghma.gameplay.followers.enabled':['context-knowledge','Dynamic Oghma'],
        // World: systems that run on their own.
        'bgl.enabled':['world','Background Life'],
        'bgl.schedule':['world','Background Life'],
        'bgl.control':['world','Background Life'],
        'bgl.relation':['world','Background Life'],
        'bgl.standard.period_hours':['world','Background Life'],
        'bgl.auto_enroll.enabled':['world','Background Life'],
        'bgl.auto_enroll.min_events':['world','Background Life'],
        'bgl.auto_drive.enabled':['world','Background Life'],
        'bgl.auto_drive.min_events':['world','Background Life'],
        'bgl.track.max_age_hours':['world','Background Life'],
        'bgl.track.drive_max_age_hours':['world','Background Life'],
        'bgl.llm_enabled':['world','Background Life'],
        'bgl.budget.calls_per_hour':['world','Background Life'],
        'bgl.courier.fee':['world','Background Life'],
        'bgl.courier.delay_hours':['world','Background Life'],
        'bgl.courier.timeout_seconds':['world','Background Life'],
        'bgl.courier.daily_limit':['world','Background Life'],
        'bgl.economy':['world','Background Life NPC defaults'],
        'bgl.job':['world','Background Life NPC defaults'],
        'bgl.job_item':['world','Background Life NPC defaults'],
        'bgl.home':['world','Background Life NPC defaults'],
        'bgl.needs.max_awake_hours':['world','Background Life NPC defaults'],
        'bgl.trade.sell_factor':['world','Background Life NPC defaults'],
        'bgl.trade.buy_factor':['world','Background Life NPC defaults'],
        'bgl.trade.max_value':['world','Background Life NPC defaults'],
        'bgl.trade.max_per_day':['world','Background Life NPC defaults'],
        'bgl.anomaly.gold_delta':['world','Background Life NPC defaults'],
        'quest.engine.enabled':['world','CHIM Quests'],
        'quest.creation.enabled':['world','CHIM Quests'],
        'quest.ai_progression.enabled':['world','CHIM Quests'],
        'quest.player_only_advancement':['world','CHIM Quests'],
        'quest.vanilla.enabled':['world','CHIM Quests'],
        'quest.vanilla.shadow':['world','CHIM Quests'],
        'quest.vanilla.scope':['world','CHIM Quests'],
        'quest.vanilla.confirm':['world','CHIM Quests'],
        'quest.vanilla.max_runs_per_hour':['world','CHIM Quests'],
        'bard.singing_voice':['world','Game dialogue voice'],
        'bard.performer':['world','Game dialogue voice'],
        'bard.restrict':['world','Game dialogue voice'],
        'bard.autonomous':['world','Game dialogue voice'],
        'bard.memories':['world','Game dialogue voice'],
        'bard.cache':['world','Game dialogue voice'],
        'bard.cooldown':['world','Game dialogue voice'],
        'bard.daily_limit':['world','Game dialogue voice'],
        'music.connector_id':['global-connectors','Music'],
        'npc.silent_voice':['world','Game dialogue voice'],
        'npc.silent_voice_scope':['world','Game dialogue voice'],
        'npc.silent_voice_cold_wait_ms':['world','Game dialogue voice'],
        'npc.silent_voice_hold_next_choice':['world','Game dialogue voice'],
        'vision.background.enabled':['world','Background vision'],
        'vision.background.interval_seconds':['world','Background vision'],
        'vision.background.calls_per_hour':['world','Background vision'],
        'vision.background.subjects_per_session':['world','Background vision'],
        'vision.background.npc_refresh_hours':['world','Background vision'],
        'vision.background.location_refresh_hours':['world','Background vision'],
        'vision.gallery.keep_images':['world','Soulgaze gallery'],
        'vision.gallery.max_megabytes':['world','Soulgaze gallery'],
        'perception.enabled':['world','NPC perception'],
        'perception.max_age_minutes':['world','NPC perception'],
        'perception.image.mode':['world','NPC perception'],
        'perception.image.cooldown_minutes':['world','NPC perception'],
        'perception.image.calls_per_hour':['world','NPC perception'],
        'perception.notice.enabled':['world','NPC perception'],
    };
    const placementOrder = Object.keys(placement);
    // Card order inside each section; Chat models and Task connectors lead Connectors with their own layout.
    const groupOrder = {
        'prompt-rechat':['Dialogue','Inline narration','Rechat','Unprompted speech','Books','Actions'],
        'ai-memory':['Memory','MiniMe','Relationships','Save loading','Dynamic profiles','First biographies','NPC diaries'],
        'context-knowledge':['Prompt sections','History','Recorded events','Items','Places','Oghma','Dynamic Oghma','Dynamic Oghma scores'],
        'global-connectors':['Chat models','Task connectors','Decisions','Relationship evaluation','Quest creation','Speech input','NPC voice & pronunciation','Vision','Voice'],
        'world':['Background Life','Background Life NPC defaults','CHIM Quests','Background vision'],
    };
    // Visible card headings that differ from the group name; the name keeps data-group and the card's fragment.
    const groupTitles = {'Prompt sections':'Context Selections','Dialogue':'Replies','Inline narration':'Stage directions','Oghma':'Lore (Oghma)','CHIM Quests':'Quests','Background Life NPC defaults':'Background Life: NPC defaults',
        'Dynamic Oghma scores':'Dynamic Oghma: Advanced Rumor Scores'};
    const groupNotes = {
        'Dynamic Oghma scores':'Advanced. A happening adds up these points; its score sets its severity. The lowest scores must rise from notable to legendary, and Bounty must stay below Big bounty.',
        'Rechat':'Enable Rechat in chim.ini. MCM → Dialogue shows the game mode and lets you set the game’s maximum. These settings apply to NPC follow-ups after a reply to your line.',
        'Relationships':'Relationship updates run only after the game has played and confirmed a direct exchange.',
        'Relationship evaluation':'Proposes directed relationship updates from fully delivered dialogue when the relationship worker is scheduled. Authored relationships are never changed by these settings.',
        'Quest creation':'Allows draft generation in the AI Quest Manager when a connector is selected. Pausing keeps saved drafts and the connector selection.',
        'Prompt sections':'Choose what NPC dialogue prompts show, omit or group.',
        'Unprompted speech':'Lines NPCs say without being spoken to: after fights, while idle and about quests.',
        'Books':'What companions say while a book is read aloud, and the voice used for reading.',
        'Recorded events':'Which game events NPCs see in their history.',
        'Background Life':'Times on this card are game hours.',
        'Background Life NPC defaults':'Defaults for every Background Life NPC; an NPC can set its own. Times are game hours.',
        'Background vision':'Refresh times on this card are real hours, not game hours.',
        'Dynamic Oghma':'What play teaches NPCs: who knows whom, witnessed deaths and crimes, and rumors. Days on this card are game days. Oghma Infinium → Dynamic Oghma shows what this playthrough has learned.',
    };
    // Server descriptions that name the legacy fallback connectors, which have no row here; the rest of each text is kept.
    const descriptionText = {
        'llm.player_respeech_connector_id':'Model for player respeech.',
        'llm.player_auto_chat_connector_id':'Model that writes Auto Chat player lines.',
        'relationship.evaluation.connector_id':'Connector for relationship evaluation.',
        'biography.generation.connector_id':'Connector for the Generate biography action.',
        'context.include.speech_tags':'Lets a voice that supports speech tags add a sound, such as a laugh or a sigh, to NPC replies.',
        'biography.autofill.enabled':'Writes a first biography in the background for an NPC with no biography and no matching template, once it has spoken enough lines in the current playthrough. Uses the biography generation connector; locked profiles are never filled.',
    };
    const descriptionOf = (entry) => descriptionText[entry.key] ?? entry.description;
    // What the runtime does with a setting, where its description alone is easy to misread (checked against the readers).
    const helpNotes = {
        'context.prompt_excluded_locations':'Omits matching points of interest, such as named doors and passages, from dialogue context.',
        'context.prompt_excluded_sections':'Clear a checkbox to omit an eligible section from dialogue and Rechat. This grid affects Goals, Knowledge and Nearby actors on narrator turns.',
        'context.include.nearby_actor_factions':'Covers the people near the NPC, not the answering NPC\'s own factions or Profile group guidance. The Factions page decides which factions are public. Choose faction names and descriptions under Prompt sections, Nearby actor details.',
        'context.prompt_excluded_items':'Omits matching inventory, equipment, crosshair and nearby items from dialogue context. Trades and actions still use the real items.',
        'decisions.enabled':'Controls optional typed choices. Turning this off uses each caller’s typed-choice fallback. Two-step action resolution uses the Decisions connector and follows its own switch.',
        'book.passages_before_comment':'A passage counts toward a comment once the game confirms it was spoken.',
        'biography.dynamic.fields':'Picked fields are updated from what the NPC lived while its Dynamic Profile is 1; the Backstory is never changed. An NPC\'s own choice comes first, then its assigned Profile, then Global. By default Personality, Occupation, Speech Style and Goals. None picked keeps only the recent-developments summary.',
        'biography.dynamic.npc_default':'Turns on the dynamic profile for every NPC of this level whose own Dynamic Profile is Inherit. NPCs set to Yes or No in their editor keep their choice. An NPC follows its Profile, then NPC defaults, then Global.',
        'quest.npc_comments.chance':'NPC quest comments do not advance quests. Narrator quest comments follow their own settings.',
        'dialogue.rechat.follow_up_limit':'The slider and its field set 0 to 10. A higher value saved earlier is kept until you edit it.',
        // Rotate is the last Active chat mode choice; the chat modes themselves ignore the switch.
        'llm.conversation_mode':'Rotate picks one chat mode marked Rotate (Chat modes, below) for each player and NPC exchange where Rotate chat models is on, and uses Standard elsewhere.',
        'dialogue.connector.rotate':'Applies only while Active chat mode (above) is Rotate: each player and NPC exchange then uses one chat mode marked Rotate. Off uses Standard. The other chat modes ignore this switch.',
        'dialogue.private_thoughts.enabled':'An NPC’s own choice comes first, then its assigned named Profile, then Global. NPC Defaults and the legacy fallback profile are never read.',
    };
    const helpNoteOf = (entry) => entry.key === 'diary.cooldown_seconds' ? diaryCooldownNote(entry) : helpNotes[entry.key];
    // Automatic NPC diary cooldown: what an attempt is, with the range the server declares for the row (its default is the row's Built-in default).
    const diaryCooldownNote = (entry) => {
        const {minimum,maximum} = entry.json_schema ?? {};
        const range = Number.isFinite(minimum) && Number.isFinite(maximum) ? ` Allowed: ${minimum} to ${maximum} seconds.` : '';
        return 'An attempt is one automatic diary request for one NPC, written or not. Diaries you request yourself are not affected.' + range;
    };
    // Dynamic biography fields: a fixed list edited as labelled checkboxes. The row's hidden value control carries the
    // picked names as JSON in this order, so drafts, Save All and presets read it like any other array setting.
    const bioFieldChoices = [['personality','Personality'],['occupation','Occupation'],['speechstyle','Speech Style'],['goals','Goals'],['core','Core'],['appearance','Appearance']];
    // Game event comments: the events a nearby NPC may comment on, edited the same way as the biography fields.
    const eventCommentChoices = [['mighty_kill','Dragon or far stronger foe felled'],['shout_learned','Shout learned'],['dragon_soul','Dragon soul'],
        ['level_up','Level up'],['bleedout','Bleedout'],['woke_up','Waking up'],['fast_travel_arrival','Fast travel or carriage arrival'],
        ['location_entered','Entering a named place'],['lockpick','Lockpicking'],
        ['grab_item','Grab an object']];
    // Per-event chance and cooldown: a compact table of number pairs, blank meaning the event's built-in value. The row's
    // hidden value control carries only the changed numbers as a JSON object in catalog order, as the server stores it.
    const isRuleTable = (entry) => entry.type === 'event_comment_rules';
    const ruleDefaults = (entry) => entry.json_schema?.['x-event-defaults'] ?? {};
    const ruleJson = (entry, rules) => {
        const kept = {};
        for (const event of Object.keys(ruleDefaults(entry))) {
            const rule = rules && typeof rules === 'object' ? rules[event] : null;
            if (!rule || typeof rule !== 'object') continue;
            const own = {};
            if (Number.isInteger(rule.chance)) own.chance = rule.chance;
            if (Number.isInteger(rule.cooldown_seconds)) own.cooldown_seconds = rule.cooldown_seconds;
            if (Object.keys(own).length) kept[event] = own;
        }
        return JSON.stringify(kept);
    };
    const rulesFromParts = (parts) => {
        const rules = {};
        for (const part of parts) {
            const text = part.value.trim();
            if (text === '') continue;
            const number = Number(text);
            (rules[part.dataset.ruleEvent] ??= {})[part.dataset.ruleField] = Number.isFinite(number) ? number : text;
        }
        return rules;
    };
    const fieldChoices = (entry) => entry.type === 'event_comment_type_list' ? eventCommentChoices : bioFieldChoices;
    // Prompt sections: the donor's grouped "Context Selections" cards (HerikaServer ui/global_settings.php). The options
    // are the server's own allowlist (json_schema.items.enum), so a section the registry adds later still gets a card,
    // under "Other sections". A ticked card is shown in the prompt, as in the donor; the saved value stays the list of
    // omitted sections, in allowlist order. [group title, [[key, label, what it holds]...]]; keys not offered are skipped.
    const isSectionList = (entry) => entry.type === 'prompt_section_list' && sectionKeys(entry).length > 0;
    const sectionKeys = (entry) => {
        const keys = entry.json_schema?.items?.enum;
        return Array.isArray(keys) ? [...new Set(keys.filter((key) => typeof key === 'string' && key !== ''))] : [];
    };
    const sectionCatalog = [
        ['Top-level sections',[
            ['roleplay_instructions','Roleplay instructions','The shared roleplay preamble.'],
            ['shared_roleplay_guidance','Prompt head','The shared Prompt head from settings.'],
            ['world','World','Location, place, interior, hold, weather, date and time.'],
            ['knowledge','Knowledge','The lore selected for the prompt.'],
            ['first_meeting','First meeting','The note that the NPC and the player have only just met.'],
            ['nearby_actors','Nearby actors','The people near the NPC.'],
            ['nearby_creatures','Nearby creatures','Creatures, enemies and bodies near the player.'],
            ['nearby_items','Crosshair object','The object under the crosshair.'],
            ['adventuring_party','Adventuring party','The player\'s companions.'],
            ['points_of_interest','Points of interest','The doors and passages the game lists.'],
            ['scene_notes','Scene notes','The Director\'s scene notes for the current load.'],
            ['player_background','Player background','The background the player wrote for their own character.'],
            ['player_condition','Player condition','How the player looks, judged from the game when they spoke.'],
            ['player_identity','Player race and gear','The player\'s race, sex and visible gear, read from the game.'],
            ['player_identity.equipment','Player visible gear','What the player is visibly wearing and wielding.'],
        ]],
        ['World details',[
            ['world.location','Location','The named location.'],
            ['world.place','Place','Where the player stands relative to a place.'],
            ['world.location_look','Location look','The stored look of the place.'],
            ['world.interior','Interior','Whether the scene is indoors.'],
            ['world.hold','Hold','The hold.'],
            ['world.weather','Weather','The weather.'],
            ['world.date','Date','The game date.'],
            ['world.time','Time of day','The game time of day.'],
        ]],
        ['Character subsections',[
            ['character.basic_summary','Basic summary','The NPC\'s short description and biography.'],
            ['character.group','Group','The group guidance of the NPC\'s profile.'],
            ['character.personality','Personality','The NPC\'s personality.'],
            ['relationships','Relationships','The author\'s relationships of the NPC to the people present.'],
            ['character.occupation','Occupation','The NPC\'s occupation.'],
            ['character.home','Home','The NPC\'s home, as set in Background Life.'],
            ['character.groups','Factions','The factions the game says the NPC belongs to.'],
            ['character.skills','Skills','Authored skills text stored apart from the background. The background stays.'],
            ['character.listener_skills','Level and skills reading','The game\'s private reading of the NPC\'s own level and skills.'],
            ['character.speech_style','Speech style','The NPC\'s speech style.'],
            ['character.goals','Goals','The NPC\'s goals.'],
            ['character.recent_developments','Recent developments','What has changed for the NPC lately, noted from its memories.'],
            ['character.middle_term_memory','Middle-term memory','The middle-term memory summary. Recalled memories stay.'],
            ['current_quest','Current quest','Title and briefing of an active quest the author cast the NPC in.'],
            ['quest_topics','Quest topics','Authored topics of an active quest that the NPC gives.'],
        ]],
        ['Appearance / state subsections',[
            ['character.appearance','Appearance','The NPC\'s written appearance.'],
            ['character.observed_appearance','Observed appearance','The stored look of the NPC, apart from its written appearance.'],
            ['character.in_sight','In sight','What the NPC can see from its own eyes, from the game scan of its line of sight.'],
            ['character.equipment','Stored equipment','The NPC\'s stored equipment. Already left out while a current inventory is known.'],
            ['dialogue_target.equipment','Target equipment','Equipped items the game read for the NPC the player addresses.'],
            ['inventory','Inventory','The current inventory, with its descriptions-only form.'],
            ['character.identity','Sex and race','The NPC\'s sex and race.'],
            ['character.activity','Activity','What the NPC is doing.'],
            ['character.condition','Condition','The NPC\'s health, stamina and magicka words.'],
            ['character.spells','Spells','The NPC\'s stored spells.'],
        ]],
        ['General instruction subsections',[
            ['standing_orders','Standing orders','Lasting orders the player gave the NPC that it is still carrying out.'],
            ['quest_journal','Quest journal','The player’s tracked quests, for a follower who was with the player.'],
            ['letter_correspondence','Letter correspondence','Letters the player and the NPC exchanged by courier and have not talked through yet.'],
            ['task_reminders','Task reminders','The author\'s open reminders for the NPC on a direct line.'],
            ['action_outcomes','Action outcomes','What the game did with the NPC\'s recent actions, and actions it named that were never carried out.'],
        ]],
        ['Nearby actor details',[
            ['nearby_actors.basic_summary','Actor summaries','The player\'s background when known to all, and nearby NPCs\' public summaries.'],
            ['nearby_actors.appearance','Actor appearance','The player\'s written description for the NPC spoken to, and nearby NPCs\' observable appearance.'],
            ['nearby_actors.equipment','Actor equipment','Nearby NPCs\' equipped items, with their descriptions.'],
            ['nearby_actors.equipment_descriptions','Actor equipment descriptions','Descriptions of nearby NPCs\' equipped items. The names stay.'],
            ['nearby_actors.identity','Actor sex and race','The sex and race of nearby actors.'],
            ['nearby_actors.current_activity','Actor states','Observed combat and other states of nearby actors.'],
            ['nearby_actors.power_awareness','Actor power awareness','How strong nearby actors look to the NPC.'],
            ['nearby_actors.factions','Actor factions','Faction names of nearby actors, while Nearby actor factions is on. Not the answering NPC\'s own factions.'],
            ['nearby_actors.faction_descriptions','Actor faction descriptions','Descriptions of nearby actors\' factions. Shown only with the names.'],
            ['nearby_actors.custom_state','Actor custom state','Observable details that plugins provide for nearby actors.'],
        ]],
        ['Nearby item details',[
            ['nearby_items.item_descriptions','Item descriptions','Descriptions of the crosshair object and nearby loose objects. The names stay.'],
            ['nearby_items.crosshair_description','Crosshair description','The description of the object under the crosshair. Its name stays.'],
            ['ground_items.item_descriptions','Ground item descriptions','Descriptions of nearby loose objects. Their names stay.'],
        ]],
    ];
    const sectionInfo = new Map(sectionCatalog.flatMap(([,items]) => items.map(([key,label,text]) => [key,{label,text}])));
    // The cards of one row: catalog groups in order with the offered keys, then every other offered key.
    const sectionGroups = (entry) => {
        const offered = new Set(sectionKeys(entry));
        const groups = sectionCatalog.map(([title,items]) => [title,items.filter(([key]) => offered.has(key)).map(([key]) => key)]);
        const other = [...offered].filter((key) => !sectionInfo.has(key));
        return [...groups,['Other sections',other]].filter(([,keys]) => keys.length);
    };
    const sectionLabel = (key) => sectionInfo.get(key)?.label || key;
    // A parent can hide a fact while the child's checkbox keeps the preference for when the parent is shown.
    const sectionMask = (key, omitted) => {
        const parents = [];
        if (key.startsWith('world.')) parents.push('world');
        if (key.startsWith('nearby_actors.')) parents.push('nearby_actors');
        if (key === 'player_background') parents.push('nearby_actors', 'nearby_actors.basic_summary');
        if (key === 'nearby_actors.equipment_descriptions') parents.push('nearby_actors.equipment');
        if (key === 'nearby_actors.faction_descriptions') parents.push('nearby_actors.factions');
        if (key === 'nearby_items.crosshair_description') parents.push('nearby_items');
        if (key === 'nearby_items.crosshair_description' || key === 'ground_items.item_descriptions') {
            parents.push('nearby_items.item_descriptions');
        }
        return parents.find((parent) => omitted.includes(parent));
    };
    const maskText = (key, omitted) => {
        const parent = sectionMask(key, omitted);
        return parent ? `Hidden by ${sectionLabel(parent)}.` : '';
    };
    // The count above the cards; a saved key the server does not offer is named so dropping it on save is no surprise.
    const sectionSummary = (entry, omitted) => {
        const keys = sectionKeys(entry), list = Array.isArray(omitted) ? omitted : [];
        const shown = keys.filter((key) => !list.includes(key) && !sectionMask(key,list)).length;
        const unknown = list.filter((key) => !keys.includes(key));
        return `Includes ${shown} of ${keys.length} sections when available.` + (unknown.length
            ? ` Saved but not offered by this server: ${unknown.map(String).join(', ')}; removed on the next save of this row.` : '');
    };
    const isFieldList = (entry) => entry.type === 'dynamic_biography_field_list' || entry.type === 'event_comment_type_list' || isSectionList(entry);
    // A field-list box is ticked for a listed key, except a section box, which is ticked while the section is shown.
    const fieldListKeys = (entry) => isSectionList(entry) ? sectionKeys(entry) : fieldChoices(entry).map(([key]) => key);
    const fieldListTicked = (entry, value, key) => (Array.isArray(value) && value.includes(key)) !== isSectionList(entry);
    // Only offered keys are written; a saved key the server no longer offers is dropped on the row's next save.
    const fieldListJson = (entry, picked) => JSON.stringify(fieldListKeys(entry).filter((key) => Array.isArray(picked) && picked.includes(key)));
    // Prompt wording settings, edited for Global and named profiles in Prompts Manager: setting key → its prompt ID.
    // Neither Global nor profile settings list a row for them, not even a hidden one, so Prompts Manager is their only editor;
    // presets and transfers keep them server-side. A kept NPC exception still links to Prompts Manager.
    const promptWording = {'diary.prompt':'wait_npc_diary'};
    // Settings > Prompt & Rechat > Inline narration: one Global card for the NPC reply and Player speech rows, with the
    // page's own Save All, finder and guarded writes. Each list is [subheading, keys in order]. The card's section has
    // the stable id narration-inline, which old Narration, Player and Prompts Manager links open.
    const inlineNarrationGroups = [
        ['NPC replies',['dialogue.inline_narration.mode','dialogue.inline_narration.strip_npc_marks','dialogue.inline_narration.preserve_in_context']],
        ['Player speech',['player.input_asterisks','player.respeech_stage_directions']],
    ];
    const relocated = Object.fromEntries(Object.entries(promptWording).map(([key,prompt]) => [key,['Prompts Manager','tab=prompts&prompt=' + prompt]]));
    // Connector settings whose saved value 0 means "none" keep 0 as an explicit Off choice instead of an empty one.
    const zeroOff = new Set(['stt.connector_id','music.connector_id','memory.middle_term.llm_connector_id','bgl.llm_connector_id','quest.engine.connector_id','speech.target_connector_id','oghma.routing_connector_id']);
    // LLM connector settings drawn from the LLM connector list; the NPC voice uses the TTS list the server sends for the player voice.
    const llmChoiceKeys = new Set(['llm.background.default_connector_id','llm.background.small_connector_id','llm.background.large_connector_id','llm.decisions_connector_id','llm.character_connector_id','llm.player_respeech_connector_id','llm.player_auto_chat_connector_id','llm.director_connector_id',
        'memory.middle_term.llm_connector_id','bgl.llm_connector_id','speech.target_connector_id','oghma.routing_connector_id',
        'relationship.evaluation.connector_id','biography.generation.connector_id','quest.creation.connector_id','scene.classifier.connector_id','quest.engine.connector_id']);
    // Decision pickers: one global JEV connector (llm.decisions_connector_id) and the per-feature overrides under it.
    // They list only JEV connectors: the server's list keyed by the setting, else the decision-only connectors of the
    // general LLM list (same model rule as LLMWrapper::isDecisionOnly()). A chat connector is never offered here.
    const DECISIONS_KEY = 'llm.decisions_connector_id';
    const jevKeys = new Set([DECISIONS_KEY,'scene.classifier.connector_id','quest.engine.connector_id','speech.target_connector_id','oghma.routing_connector_id']);
    const jevOverrideKeys = ['scene.classifier.enabled','scene.classifier.connector_id','quest.engine.connector_id','speech.target_connector_id','oghma.routing_connector_id'];
    const jevModel = (model) => ['typesafe/jev-router','typesafe/jev-1.13'].includes(String(model || '').trim().toLowerCase());
    const choicesFor = (entry, choices) => {
        if (jevKeys.has(entry.key)) {
            if (!choices) return undefined;
            if (Array.isArray(choices[entry.key])) return choices[entry.key];
            return (Array.isArray(choices.llm) ? choices.llm : []).filter((item) => item?.decision_only === true || jevModel(item?.model));
        }
        if (choices?.[entry.key]) return choices[entry.key];
        // The two-step chat fallback lists chat connectors only: a JEV connector is never asked as chat.
        if (entry.key === 'llm.action_fallback_connector_id' || entry.key === 'llm.dialogue_fallback_connector_id') return (Array.isArray(choices?.llm) ? choices.llm : []).filter((item) => item?.decision_only !== true && !jevModel(item?.model));
        if (llmChoiceKeys.has(entry.key)) return choices?.llm;
        if (entry.key === 'tts.npc_connector_id') return choices?.['player.tts_connector_id'];
        return undefined;
    };
    // The empty choice of a global connector route means "no global value": the route's own fallback applies.
    const emptyChoices = {
        'llm.background.default_connector_id':'Not selected',
        'llm.background.small_connector_id':'Not selected',
        'llm.background.large_connector_id':'Not selected',
        'llm.decisions_connector_id':'Off',
        'llm.character_connector_id':'Use default background model',
        'llm.director_connector_id':'Choose a model',
        'llm.player_respeech_connector_id':'Not selected',
        'llm.player_auto_chat_connector_id':'Not selected',
        'speech.target_connector_id':'Use Decisions connector',
        'llm.action_fallback_connector_id':'Not selected: no chat fallback',
        'llm.dialogue_fallback_connector_id':'Not selected: profile fallbacks only',
        'oghma.routing_connector_id':'Use Decisions connector',
        'scene.classifier.connector_id':'Use Decisions connector',
        'quest.engine.connector_id':'Use Decisions connector',
        'relationship.evaluation.connector_id':'Not selected',
        'biography.generation.connector_id':'Not selected',
        'quest.creation.connector_id':'Choose a connector',
        'tts.npc_connector_id':'Not selected',
    };
    // Numbers whose unset value is meaningful, shown as a placeholder. A blank or invalid entry is refused; only Reset or Inherit clears one.
    const blankNumbers = {
        'dialogue.rechat.follow_up_limit':"Game's limit",
        'dialogue.rechat.follow_up_chance':'100%',
        'speech.open_mic.margin_db':'Automatic',
        'speech.open_mic.noise_floor_dbfs':'Not calibrated',
        'speech.open_mic.speech_level_dbfs':'Not calibrated',
    };
    // Numbers edited with a native slider paired with a compact number field (HerikaServer ui/core/tmpl/metadata_json_editor.php
    // .range-pair), each following the other. A deliberate edit stays in [min, max]; the server keeps its wider range, so an
    // older saved value outside the track is shown as saved and written back unchanged until the slider or field is edited.
    // Unset rests the thumb at max with the field blank and stays distinct from an explicit value: only an edit or Reset/Use
    // Global changes it. Unlike the donor's metaClamp, typing is never clamped: an out-of-range or blank entry is flagged and refused at save.
    const sliderSettings = {
        'dialogue.rechat.follow_up_limit':{min:0,max:10,unit:'',field:'follow-ups',text:(n) => String(n),spoken:(n) => n === 1 ? '1 follow-up' : n + ' follow-ups'},
        'dialogue.rechat.follow_up_chance':{min:0,max:100,unit:'%',field:'percent',text:(n) => n + '%',spoken:(n) => n + ' percent'},
    };
    // A typed slider value: a whole number in [min, max], or the reason it is refused. Blank is never read as 0.
    const sliderTyped = (slider, field) => {
        const text = field.value.trim();
        if (!field.validity.badInput && /^\d+$/.test(text) && Number(text) >= slider.min && Number(text) <= slider.max) return {number:Number(text)};
        return {error:`Enter a whole number from ${slider.min} to ${slider.max}${slider.unit}.`};
    };
    // Where the thumb sits and what the row's hidden slider_stored marker holds: '' (the slider's own value), 'unset', or a saved value off the track.
    const sliderState = (slider, value) => {
        if (value === null || value === undefined) return {position:slider.max,stored:'unset'};
        const number = Number(value);
        if (Number.isInteger(number) && number >= slider.min && number <= slider.max) return {position:number,stored:''};
        return {position:Number.isFinite(number) ? Math.min(slider.max,Math.max(slider.min,Math.round(number))) : slider.max,stored:JSON.stringify(value)};
    };
    // Row icons from HerikaServer 47eaae92 ui/global_settings.php icon_for_field(): the donor icon of each chim setting
    // that has a donor counterpart, then the donor's own keyword fallbacks, applied to the chim key.
    const donorIcons = {
        'dialogue.roleplay_guidance':'🔝','dialogue.emotions':'🎭','dialogue.rechat.mode':'🔁',
        'dialogue.rechat.strict_reply':'🎯','oghma.enabled':'📚','oghma.max_articles':'🔢',
        'oghma.force_race':'🧬','oghma.force_location':'📍','oghma.updates.enabled':'🌍','oghma.updates.shadow':'👁️',
        'biography.autofill.enabled':'✨','biography.autofill.min_lines':'🎯','bgl.standard.period_hours':'🌍',
        'bgl.auto_drive.enabled':'⚠️','bgl.auto_drive.min_events':'🔢',
        'bgl.auto_enroll.enabled':'🌍','bgl.auto_enroll.min_events':'🔢','context.skyrim_start_date':'📅','quest.ai_progression.enabled':'🗺️',
        'quest.player_only_advancement':'🧍','quest.vanilla.enabled':'📜','quest.vanilla.shadow':'👁️','quest.vanilla.scope':'✅','quest.vanilla.confirm':'🙋','quest.vanilla.max_runs_per_hour':'⏱️','npc.silent_voice':'🗣️','npc.silent_voice_scope':'🎬','npc.silent_voice_cold_wait_ms':'⏳','npc.silent_voice_hold_next_choice':'✋','quest.npc_comments.enabled':'💬','quest.npc_comments.chance':'🎲','quest.npc_comments.cooldown_minutes':'⏳','scene.classifier.enabled':'🎭','relationship.evaluation.enabled':'💞',
        'relationship.evaluation.connector_id':'🔗','relationships.update_chance':'🎲','relationships.never_clear_data':'🕰️','timeline.rollback_prompt_days':'⏪','timeline.kept_branches':'🗂️','context.hide_ambient_combat':'🕊️',
        'context.include.nearby_items_descriptions_only':'🪨','context.include.inventory_items_descriptions_only':'🎒','context.include.transformation_state':'🐺','context.include.player_identity':'🧝',
        'context.include.power_awareness':'⚔️','context.include.speech_tags':'🎙️','context.pickup_min_value':'💰','context.rough_timestamps':'🕐','context.exact_timestamps':'📅','context.history_timestamps':'🕐',
        'context.record.ignored_spells':'🪄','context.prompt_excluded_locations':'📍','context.prompt_excluded_items':'📦','context.history_excluded_event_types':'🔍',
        'memory.middle_term.llm_connector_id':'🧠','llm.decisions_connector_id':'⚖️','scene.classifier.connector_id':'🎭','llm.director_connector_id':'🎬',
        'director.enabled':'🎬','bgl.llm_connector_id':'⏱️','oghma.routing_connector_id':'📖','llm.character_connector_id':'👥',
        // Not a donor setting: the Edit NPC toggle's icon.
        'dialogue.private_thoughts.enabled':'💭',
        // Connector rows: the donor Profiles connector icons (core_profiles.php $connectorGroups).
        'dialogue.connector.rotate':'🔁','tts_connector_id':'🔊','tts.npc_connector_id':'🔊',
        'diary_connector_id':'📓',
    };
    const iconFor = (key) => {
        if (donorIcons[key]) return donorIcons[key];
        const u = key.toUpperCase();
        if (u.endsWith('CONNECTOR_ID')) return '🔌';
        if (u.includes('RESPEECH')) return '🦜';
        if (u.includes('DIARY')) return '📙';
        if (u.includes('NARRATOR')) return '🗣️';
        if (u.includes('MEMORY')) return '🧠';
        if (u.includes('COOLDOWN') || u.includes('INTERVAL')) return '⏱️';
        return '🧩';
    };
    // The donor title row: icon, then the row's own label element (kept bare so the finder reads only its text).
    const providerTitle = (key, labelHtml) => `<div class="provider-head provider-title"><span class="provider-icon" aria-hidden="true">${iconFor(key)}</span>${labelHtml}</div>`;
    const labels = {
        'llm.conversation_mode': 'Active chat mode',
        'speech.open_mic.enabled': 'Open mic',
        'speech.open_mic.npc_voice_policy': 'While NPCs speak',
        'speech.open_mic.end_delay_ms': 'End of speech delay (ms)',
        'speech.open_mic.min_speech_ms': 'Shortest speech (ms)',
        'speech.open_mic.margin_db': 'Voice detection margin (dB)',
        'speech.open_mic.pause_in_combat': 'Pause open mic in combat',
        'speech.open_mic.loudness_speech_mode': 'Whisper and shout from loudness',
        'speech.open_mic.max_per_minute': 'Open mic lines per minute',
        'speech.open_mic.device_id': 'Microphone',
        'speech.open_mic.noise_floor_dbfs': 'Calibrated noise level (dBFS)',
        'speech.open_mic.speech_level_dbfs': 'Calibrated speaking level (dBFS)',
        'speech.echo_guard': 'Echo guard',
        'speech.filler_filter': 'Filler filter',
        'llm.background.default_connector_id': 'Default background model',
        'llm.background.small_connector_id': 'Small model',
        'llm.background.large_connector_id': 'Large model',
        'llm.decisions_connector_id': 'Decisions connector (JEV)',
        'llm.character_connector_id': 'Default model',
        'director.enabled': 'Director mode',
        'llm.director_connector_id': 'Director chat model',
        'director.auto.enabled': 'Automatic director',
        'director.auto.chance': 'Automatic scene chance (%)',
        'director.auto.min_gap_seconds': 'Gap between automatic scenes (seconds)',
        'director.auto.max_per_hour': 'Automatic scenes per hour',
        'director.auto.max_judgements_per_hour': 'Director judgements per hour',
        'director.auto.quiet_seconds': 'Quiet time after the player (seconds)',
        'llm.player_respeech_connector_id': 'Player respeech model',
        'llm.player_auto_chat_connector_id': 'Auto Chat model',
        'dialogue.reply_language': 'Reply language',
        'dialogue.reply_language_from_voice': 'Use voice connector language when Automatic',
        'dialogue.reply_word_target': 'Reply word target',
        'dialogue.roleplay_guidance': 'Prompt head',
        'dialogue.emotions': 'Reply emotions',
        'diary.latest_context.enabled': 'Include Latest Diary Entry',
        'dialogue.private_thoughts.enabled': 'Private NPC thoughts',
        'dialogue.compact_prompt_info': 'Markdown prompt headings',
        'dialogue.connector.rotate': 'Rotate chat models',
        'dialogue.rechat.mode': 'Rechat mode',
        'dialogue.rechat.strict_reply': 'Strict replies',
        'dialogue.rechat.follow_up_limit': 'Follow-up limit',
        'dialogue.rechat.follow_up_chance': 'Follow-up chance',
        'dialogue.rechat.allow_actions': 'Allow actions during Rechat',
        'relationships.update_chance': 'Relationship update chance (%)',
        'relationships.never_clear_data': 'Never clear relationship data',
        'timeline.rollback_prompt_days': 'Keep rollbacks of at least (in-game days)',
        'timeline.kept_branches': 'Other timelines kept per playthrough',
        'dialogue.companion_comments.enabled': 'Post-combat companion comments',
        'dialogue.companion_comments.chance': 'Comment chance',
        'dialogue.event_comments.types': 'Game event comments',
        'dialogue.event_comments.chance': 'Event comment readiness (50 = normal)',
        'dialogue.event_comments.rules': 'Chance and cooldown per game event',
        'dialogue.event_comments.npc_cooldown_seconds': 'Event comment cooldown per NPC (seconds)',
        'dialogue.interjections.enabled': 'Remarks on overheard conversations',
        'dialogue.unprompted.min_gap_seconds': 'Gap between unprompted lines (seconds)',
        'dialogue.unprompted.max_per_10_minutes': 'Unprompted lines per 10 minutes (0 = no cap)',
        'dialogue.combat_barks.cooldown_seconds': 'Combat bark cooldown in seconds',
        'dialogue.bored_event.chance': 'Idle NPC speech chance (%)',
        'diary.prompt': 'Automatic NPC diary prompt',
        'diary.cooldown_seconds': 'Automatic NPC diary cooldown (seconds)',
        'dialogue.inline_narration.mode': 'NPC stage directions',
        'dialogue.inline_narration.strip_npc_marks': 'Clean up NPC emotes',
        'dialogue.inline_narration.preserve_in_context': 'Include stage directions in dialogue history',
        'context.max_events': 'History event limit',
        'context.max_tokens': 'History token budget',
        'context.history_mode': 'Conversation history',
        'context.exact_timestamps': 'Exact timestamps',
        'context.skyrim_start_date': 'Skyrim start date',
        'context.rough_timestamps': 'Rough timestamps',
        'context.history_excluded_event_types': 'Excluded history event types',
        'context.hide_ambient_combat': 'Hide ambient combat',
        'context.prompt_excluded_sections': 'Context selections',
        'context.group_nearby_items': 'Group repeated nearby items',
        'context.include.active_quests': 'Follower active quests',
        'context.include.power_awareness': 'Power awareness',
        'context.include.transformation_state': 'Transformation detection',
        'context.include.player_identity': 'Player race and visible gear',
        'context.include.speech_tags': 'Speech tag context',
        'context.prompt_excluded_items': 'Excluded items',
        'context.prompt_excluded_locations': 'Excluded places (points of interest)',
        'oghma.enabled': 'Oghma lore',
        'oghma.max_articles': 'Maximum Oghma articles',
        'oghma.force_location': 'Prioritize location and hold',
        'oghma.force_race': 'Prioritize the NPC\'s race',
        'oghma.updates.enabled': 'World Oghma from quest progress',
        'oghma.updates.shadow': 'World Oghma shadow mode (record only)',
        'oghma.gameplay.enabled': 'Dynamic Oghma',
        'oghma.gameplay.shadow': 'Dynamic Oghma shadow mode (record only)',
        'oghma.gameplay.knows.enabled': 'Who knows whom',
        'oghma.gameplay.knows.talk_days': 'Talk days before NPCs know each other well',
        'oghma.gameplay.knows.party_days': 'Party days before NPCs know each other well',
        'oghma.gameplay.knows.relationship_affinity': 'Relationship affinity for knowing well (±)',
        'oghma.gameplay.knows.bgl_counts': 'Background Life conversations count as talking',
        'oghma.gameplay.knows.heard_of': 'Hear of NPCs named in a line',
        'oghma.gameplay.knows.heard_of_per_line': 'NPC names heard per line',
        'oghma.gameplay.knows.max_names_per_level': 'Most gameplay names per article level',
        'oghma.gameplay.facts.deaths': 'Death facts',
        'oghma.gameplay.facts.crime_murder': 'Witnessed murder facts',
        'oghma.gameplay.facts.crime_assault': 'Witnessed assault facts',
        'oghma.gameplay.facts.crime_theft': 'Witnessed theft facts',
        'oghma.gameplay.facts.crime_pickpocket': 'Witnessed pickpocketing facts',
        'oghma.gameplay.facts.place_articles': 'Also write facts on the place article',
        'oghma.gameplay.facts.max_per_article_day': 'Most facts per article per game day',
        'oghma.gameplay.rumors.enabled': 'Rumors spread',
        'oghma.gameplay.rumors.hold_days': 'Game days before a rumor reaches the hold',
        'oghma.gameplay.rumors.faction_days': 'Game days before a rumor reaches the factions',
        'oghma.gameplay.rumors.neighbour_days': 'Big news: game days to the neighbouring holds',
        'oghma.gameplay.rumors.common_days': 'Big news: game days to all of Skyrim',
        'oghma.gameplay.rumors.in_prompt': 'Rumors in the NPC\'s dialogue',
        'oghma.gameplay.rumors.max_age_days': 'Oldest rumor told (game days)',
        'oghma.gameplay.rumors.judge': 'Decisions model judges rumors',
        'oghma.gameplay.rumors.lifetime.minor': 'Minor rumor: game days told',
        'oghma.gameplay.rumors.reach.minor': 'Minor rumor: reach',
        'oghma.gameplay.rumors.lifetime.notable': 'Notable rumor: game days told',
        'oghma.gameplay.rumors.reach.notable': 'Notable rumor: reach',
        'oghma.gameplay.rumors.lifetime.major': 'Major rumor: game days told',
        'oghma.gameplay.rumors.reach.major': 'Major rumor: reach',
        'oghma.gameplay.rumors.lifetime.legendary': 'Legendary rumor: game days told',
        'oghma.gameplay.rumors.reach.legendary': 'Legendary rumor: reach',
        'oghma.gameplay.rumors.legendary_lore': 'Legendary rumors become lore',
        'oghma.gameplay.rumors.retire_after_days': 'Delete ended rumors after (game days)',
        'oghma.gameplay.rumors.threshold.notable': 'Lowest notable score',
        'oghma.gameplay.rumors.threshold.major': 'Lowest major score',
        'oghma.gameplay.rumors.threshold.legendary': 'Lowest legendary score',
        'oghma.gameplay.rumors.points.death': 'Points: death',
        'oghma.gameplay.rumors.points.murder': 'Points: murder by you',
        'oghma.gameplay.rumors.points.crime': 'Points: theft or pickpocketing',
        'oghma.gameplay.rumors.points.assault': 'Points: assault',
        'oghma.gameplay.rumors.points.fight': 'Points: Background Life fight',
        'oghma.gameplay.rumors.points.follower': 'Points: follower',
        'oghma.gameplay.rumors.points.famous': 'Points: famous person',
        'oghma.gameplay.rumors.points.settlement': 'Points: in a city or town',
        'oghma.gameplay.rumors.points.witnessed': 'Points: witnessed',
        'oghma.gameplay.rumors.points.crowd': 'Points: seen by a crowd',
        'oghma.gameplay.rumors.crowd_size': 'Witnesses in a crowd',
        'oghma.gameplay.rumors.points.bounty': 'Points: bounty',
        'oghma.gameplay.rumors.points.big_bounty': 'Points: big bounty',
        'oghma.gameplay.rumors.bounty': 'Bounty (gold)',
        'oghma.gameplay.rumors.big_bounty': 'Big bounty (gold)',
        'oghma.gameplay.rumors.group.window_hours': 'Group of deaths: game hours',
        'oghma.gameplay.rumors.group.min_deaths': 'Group of deaths: deaths needed',
        'oghma.gameplay.rumors.scanner.enabled': 'Daily rumor scanner',
        'oghma.gameplay.rumors.scanner.max_log_chars': 'Daily scanner: most characters of the day log',
        'oghma.gameplay.rumors.scanner.max_per_day': 'Daily scanner: most rumors per day',
        'oghma.gameplay.rumors.points.extra_death': 'Points: each extra death in a group',
        'oghma.gameplay.rumors.points.dragon_kill': 'Points: dragon slain',
        'oghma.gameplay.rumors.points.stronger_kill': 'Points: far stronger foe killed',
        'oghma.gameplay.rumors.points.dragon_soul': 'Points: dragon soul absorbed',
        'oghma.gameplay.rumors.points.shout': 'Points: shout in a city or town',
        'oghma.gameplay.rumors.points.transform': 'Points: transformation',
        'oghma.gameplay.rumors.points.reanimate': 'Points: raised from the dead',
        'oghma.gameplay.rumors.points.jarl_change': 'Points: new Jarl',
        'oghma.gameplay.rumors.points.hold_side': 'Points: hold changes sides',
        'oghma.gameplay.npc.learns': 'NPC learns from play',
        'oghma.gameplay.npc.tracked': 'Others learn about this NPC from play',
        'oghma.gameplay.worker.batch': 'Events per Gameplay Oghma worker batch',
        'oghma.gameplay.bgl.enabled': 'Background Life fights and letters count as meeting',
        'oghma.gameplay.bgl.facts': 'Background Life fight facts',
        'oghma.gameplay.bgl.letters': 'Background Life letter facts',
        'oghma.gameplay.lore.enabled': 'Learn places and lore named in a line',
        'oghma.gameplay.lore.per_line': 'Places or lore topics learned per line',
        'oghma.gameplay.places.discovered': 'Facts for places you find (first visit)',
        'oghma.gameplay.books.enabled': 'Followers learn from books you read',
        'oghma.gameplay.books.topics_per_book': 'Topics learned per book',
        'oghma.gameplay.followers.enabled': 'Facts when followers join or leave',
        'oghma.routing_connector_id': 'Oghma routing connector (JEV)',
        'memory.summary.enabled': 'Memory summaries',
        'memory.compact_scene_history': 'Short-term memory in compact chat',
        'memory.compact_scene_history.limit': 'Short-term memory scene limit',
        'memory.gap_memories.limit': 'Memories between middle-term and history',
        'memory.middle_term.enabled': 'Middle-term memory',
        'memory.middle_term.llm_connector_id': 'Middle-term summary connector',
        'memory.middle_term.min_memories': 'New memories before a middle-term update',
        'memory.middle_term.keep': 'Middle-term summaries kept per NPC',
        'memory.recall.enabled': 'Long-term memory recall',
        'memory.recall.limit': 'Maximum recalled memories',
        'bgl.enabled': 'Background Life',
        'bgl.schedule': 'Background Life schedule',
        'bgl.control': 'Background Life control',
        'bgl.relation': 'Relation to the player',
        'bgl.llm_connector_id': 'Background Life connector',
        'bgl.llm_enabled': 'Background Life model requests',
        'relationship.evaluation.enabled': 'Relationship evaluation',
        'relationship.evaluation.connector_id': 'Relationship evaluation connector',
        'llm.action_fallback_connector_id': 'Two-step actions chat fallback',
        'llm.dialogue_fallback_connector_id': 'Chat fallback connector',
        'llm.dialogue_first_text_seconds': 'First words deadline (seconds)',
        'llm.action_fallback_always': 'Always use the fallback chat connector',
        'biography.generation.connector_id': 'Biography generation connector',
        'quest.creation.enabled': 'Quest creation',
        'quest.creation.connector_id': 'Quest creation connector',
        'bgl.track.max_age_hours': 'Position refresh, observed NPCs (game hours)',
        'bgl.track.drive_max_age_hours': 'Position refresh, driven NPCs (game hours)',
        'minime.enabled': 'MiniMe',
        'minime.url': 'MiniMe URL',
        'minime.action_trigger': 'MiniMe action filter',
        'player.tts': 'Player TTS',
        'player.respeech': 'Player Respeech',
        'player.auto_chat': 'Auto Chat',
        'player.tts_connector_id': 'Player TTS Connector',
        'player.voice_id': 'Player Voice',
        'player.tts_filter_preset': 'Player Voice Filter',
        'player.menu_voice': 'Player Dialogue-Menu Voice',
        'player.menu_voice_mode': 'Dialogue-Menu Choice Wording',
        'player.menu_voice_wait': 'Dialogue-Menu NPC Answer Timing',
        'player.menu_voice_skip_goodbye': 'Dialogue-Menu Skip Goodbye',
        'player.menu_voice_cold_wait_ms': 'Dialogue-Menu Unready Wait (ms)',
        'player.input_asterisks': 'Marked *text* in your voice',
        'player.respeech_stage_directions': 'Stage directions in generated speech',
        'stt.connector_id': 'STT connector',
        'tts.pronunciation.rules': 'Pronunciation rules',
        'tts.filler_voices': 'Enable Filler Voices',
        'tts.pronunciation.defaults': 'Skyrim pronunciations',
        'tts.npc_connector_id': 'Global NPC voice connector',
        'speech.target_connector_id': 'STT Targeting connector (JEV)',
        'decisions.enabled': 'Decisions',
        'decisions.confidence_floor': 'Decision confidence floor',
        'scene.classifier.enabled': 'Scene classification',
        'scene.classifier.connector_id': 'Scene connector (JEV)',
        'book.comments_enabled': 'Companion reading comments',
        'book.passages_before_comment': 'Passages before a comment',
        'context.include.ambient_dialogue': 'Include ambient dialogue',
        'context.include.book_read': 'Include books read',
        'context.include.npc_action': 'Include NPC actions',
        'context.include.player_action': 'Include player actions',
        'context.include.location': 'Include location changes',
        'context.include.time_skip': 'Include skipped time',
        'context.include.quest_progress': 'Followers know quest progress',
        'context.include.bgl_thought': 'Include Background Life thoughts',
        'context.include.bgl_conversation': 'Include Background Life conversations',
        'context.include.first_meeting': 'Tell NPCs about a first meeting',
        'context.first_meeting.exchanges': 'First-meeting exchanges',
        'context.include.nearby_items': 'Nearby loose items',
        'context.include.nearby_items_descriptions_only': 'Ground items: descriptions only',
        'context.include.inventory_items_descriptions_only': 'Inventory items: descriptions only',
        'actions.use_soulgaze.authorized': 'Allow NPCs to use Soulgaze',
        'context.include.editor_event': 'Include editor notes',
        'context.pickup_min_value': 'Minimum pickup value (gold)',
        'context.record.npc_spell_casts': 'Detect NPC spell casts',
        'context.record.ignored_spells': 'Ignored spells',
        'context.include.listener_factions': 'Own factions and guild ranks',
        'context.include.nearby_actor_factions': 'Nearby actor factions',
        'location.vicinity': 'Name the current place',
        'location.near_radius': 'Near radius (game units)',
        'location.around_radius': 'Surroundings radius (game units)',
        'vision.connector_id': 'Global vision connector',
        'vision.background.enabled': 'Background vision',
        'vision.background.interval_seconds': 'Seconds between descriptions',
        'vision.background.calls_per_hour': 'Descriptions per hour',
        'vision.background.subjects_per_session': 'Subjects per game session',
        'vision.background.npc_refresh_hours': 'NPC refresh (real hours)',
        'vision.background.location_refresh_hours': 'Place refresh (real hours)',
        'vision.gallery.keep_images': 'Keep Soulgaze frames in the gallery',
        'vision.gallery.max_megabytes': 'Gallery space (MB)',
        'perception.enabled': 'NPCs see what is in front of them',
        'perception.max_age_minutes': 'Scan stays fresh (game minutes)',
        'perception.image.mode': 'NPC view picture',
        'perception.image.cooldown_minutes': 'View picture cooldown (game minutes)',
        'perception.image.calls_per_hour': 'View pictures per hour',
        'perception.notice.enabled': 'Note notable sightings in NPC history',
        'biography.dynamic.enabled': 'Dynamic profiles',
        'biography.dynamic.npc_default': 'Dynamic profile for NPCs',
        'biography.dynamic.min_events': 'New events before an update',
        'biography.dynamic.min_update_events': 'Fewest events for any update',
        'biography.dynamic.max_events': 'Events read per update',
        'biography.dynamic.max_event_tokens': 'Event token budget per update',
        'biography.dynamic.min_interval_hours': 'Game hours between updates',
        'biography.dynamic.fields': 'Dynamic profile fields',
        'biography.autofill.enabled': 'Write first biographies automatically',
        'biography.autofill.min_lines': 'Spoken lines before a first biography',
        'bgl.standard.period_hours': 'Hours between runs (standard NPCs)',
        'bgl.auto_enroll.enabled': 'Auto Observe',
        'bgl.auto_enroll.min_events': 'Shared events for Auto Observe',
        'bgl.auto_drive.enabled': 'Auto Drive (experimental)',
        'bgl.auto_drive.min_events': 'Shared events for Auto Drive',
        'bgl.budget.calls_per_hour': 'Background Life calls per hour',
        'bgl.courier.fee': 'Courier fee per letter (gold)',
        'bgl.courier.delay_hours': 'Letter travel time (game hours)',
        'bgl.courier.timeout_seconds': 'Courier patience (real seconds)',
        'bgl.courier.daily_limit': 'Letters the player may send per game day',
        'bgl.economy': 'Economy',
        'bgl.job': 'Job',
        'bgl.job_item': 'Job item',
        'bgl.home': 'Home place',
        'bgl.needs.max_awake_hours': 'Longest time awake (game hours)',
        'bgl.trade.sell_factor': 'Sale value share',
        'bgl.trade.buy_factor': 'Purchase price factor',
        'bgl.trade.max_value': 'Largest single sale (gold)',
        'bgl.trade.max_per_day': 'Sales per game day (gold)',
        'bgl.anomaly.gold_delta': 'Daily gold change limit',
        'quest.engine.enabled': 'Quest Engine',
        'quest.engine.connector_id': 'Quest Engine connector (JEV)',
        'quest.dialogue_intent.enabled': 'Quest dialogue intent',
        'quest.ai_progression.enabled': 'AI quest progression',
        'quest.player_only_advancement': 'Player-only quest advancement',
        'quest.vanilla.enabled': 'Vanilla quest dialogue decisions',
        'quest.vanilla.shadow': 'Vanilla quest shadow mode (log only)',
        'quest.vanilla.scope': 'Vanilla quests a live decision may run',
        'quest.vanilla.confirm': 'Ask before running a game line',
        'quest.vanilla.max_runs_per_hour': 'Game lines run per hour',
        'npc.silent_voice': 'Voice silent game lines',
        'bard.singing_voice': 'ElevenLabs singing voice',
        'bard.performer': 'Bard capability',
        'bard.restrict': 'Restrict songs to bards',
        'bard.autonomous': 'Autonomous bard songs',
        'bard.memories': 'Use memories in songs',
        'bard.cache': 'Reuse bard songs',
        'bard.cooldown': 'Bard cooldown (seconds)',
        'bard.daily_limit': 'Daily song generation limit',
        'music.connector_id': 'Music connector',
        'npc.silent_voice_scope': 'Silent lines to voice',
        'npc.silent_voice_cold_wait_ms': 'Wait for an unready silent line (ms)',
        'npc.silent_voice_hold_next_choice': 'Hold my next choice until the NPC finishes',
        'quest.npc_comments.enabled': 'NPC quest comments',
        'quest.npc_comments.chance': 'Quest comment chance (%)',
        'quest.npc_comments.cooldown_minutes': 'Quest comment cooldown (minutes)',
    };
    // Two stored switches shown as one choice. Each option is the explicit [first, second] pair it saves; the readers
    // let the first switch win. The effective choice is shown without changing a mixed or inherited stored pair.
    // The raw keys keep their own revisions, presets,
    // import and export; a choice made here saves both through PATCH /config or PATCH /…/settings in one request.
    const settingPairs = [
        {id:'context.history_timestamps',label:'History timestamps',keys:['context.exact_timestamps','context.rough_timestamps'],
            description:'Time labels in conversation history: Relative adds rough labels such as “About an hour ago”, Exact adds in-game dates and times. The oldest labels are dropped when space runs out.',
            options:[['off','Off',[false,false]],['relative','Relative',[false,true]],['exact','Exact',[true,false]]]},
    ];
    // What applies for two switch values: the first switch wins, then the second, else the first option.
    const pairChoice = (pair, first, second) => pair.options[first === true ? 2 : second === true ? 1 : 0];
    // A state is {key: {present, value}}; only both set to one option's pair, or both unset, saves through the pair route.
    const pairCanonical = (pair, state) => {
        const [first, second] = pair.keys.map((key) => state[key]);
        if (first.present !== second.present) return false;
        return !first.present || pair.options.some(([,,values]) => first.value === values[0] && second.value === values[1]);
    };
    // Retired MiniMe settings: MiniMe is On/Off, an address and the action filter. A catalog read from an older server may still
    // list these keys; they get no row anywhere, so no draft or Save All touches them. Presets and transfers keep the raw list.
    const retiredSettings = new Set(['minime.timeout_ms']);
    // Kept in storage and read by the server, but never edited here: the legacy fallback connectors (Default background,
    // Characters & World) and the Reply word target. No row, draft, kept-exception card or Save All touches them.
    const unlistedSettings = new Set(['llm.background.default_connector_id','llm.character_connector_id','dialogue.reply_word_target']);
    const editable = (entry) => !retiredSettings.has(entry?.key) && !unlistedSettings.has(entry?.key);
    // The reviewed section of a setting; an unlisted key falls back to the section of its first key segment.
    const settingTab = (entry) => {
        if (placement[entry.key]) return placement[entry.key][0];
        if (['llm','stt','music','tts','speech','decisions'].includes(entry.group)) return 'global-connectors';
        if (entry.group === 'player') return 'player';
        if (['bgl','quest'].includes(entry.group) || entry.key.startsWith('vision.background.')) return 'world';
        if (['memory','biography','minime'].includes(entry.group)) return 'ai-memory';
        if (['context','oghma','location','vision'].includes(entry.group)) return 'context-knowledge';
        return 'prompt-rechat';
    };
    const settingGroup = (entry) => placement[entry.key]?.[1] ?? 'Other settings';
    const settingLabel = (key) => labels[key] || key.split('.').map((part) => part.replaceAll('_',' ')).join(' · ');
    // One element ID per setting row and scope; dotted keys become hyphens.
    const rowId = (global, key) => (global ? 'setting-global-' : 'setting-profile-') + key.replace(/[^a-z0-9]+/gi,'-');
    // Replaces both raw entries of a pair by one row entry at the place of the first one listed. The raw entry objects
    // are shared, so a saved pair updates what presets, import guards and later reads see. A lone raw key stays a row.
    const withPairs = (entries) => entries.flatMap((entry) => {
        const pair = settingPairs.find((item) => item.keys.includes(entry.key));
        const parts = pair ? pair.keys.map((key) => entries.find((item) => item.key === key)) : [];
        if (!pair || parts.some((part) => !part?.override)) return [entry];
        if (entries.find((item) => pair.keys.includes(item.key)) !== entry) return [];
        return [{key:pair.id,pair,parts,group:parts[0].group,description:pair.description,json_schema:{},
            override:{present:parts.some((part) => part.override.present)},effective:parts[0].effective}];
    });

    // Each mount owns its requests and drafts; leaving invalidates late responses.
    async function mount(container, {apiBase, apiRoot = '', uiBase, page = 'globals', toolbar: toolbarElement = null}) {
        // The page toolbar beside the title holds the save status and Save All (and global Import/Export).
        let toolbar = toolbarElement || (() => {
            const element = document.createElement('div');
            element.className = 'settings-toolbar-actions';
            container.before(element);
            return element;
        })();
        let disposed = false;
        let generation = 0;
        let drafts = [];
        let selected = null;
        let allowDeparture = false;
        let discarded = false;
        let disposeRules = null;
        let disposePresets = null;
        // Settings → Connectors (settings-connectors.js): releases its observers and picker.
        let disposeConnectors = null;
        let disposeHashLinks = null;
        let busy = false;
        let writes = 0;
        let summaryRead = 0;
        let summaryPath = null;
        let uncertainCreation = false;
        let uncertainDeletion = false;
        let uncertainCopy = false;
        let uncertainPreset = false;
        let copyDialog = null;
        let profilePageControls = () => {};
        let profileListFrozen = false;
        // A confirmed Apply stamps its profile for this tab, so an older cached copy of that profile's page can tell it is stale.
        const appliedKey = (id) => 'chimProfileSettingsApplied:' + id;
        let profileReadAt = Infinity;
        const dirty = () => busy || writes > 0 || uncertainCreation || uncertainDeletion || uncertainCopy || uncertainPreset || drafts.some((draft) => draft.changed());
        const mayLeave = () => {
            if (busy || writes || drafts.some((draft) => draft.saving())) {
                window.alert('Wait for the current save to finish.');
                return false;
            }
            if (uncertainCreation) return window.confirm('A profile creation may have completed. Check the profile list before creating another. Leave this page?');
            if (uncertainDeletion) return window.confirm('Profile deletion outcome unknown. Reload the profile list before editing or deleting again. Leave this page?');
            if (uncertainCopy) return window.confirm('Setting copy outcome unknown. Inspect destination profiles before copying again. Leave this page?');
            if (uncertainPreset) return window.confirm('Preset apply outcome unknown. Reload to check the saved settings before editing again. Leave this page?');
            return !dirty() || window.confirm('Discard unsaved settings?');
        };
        const beforeUnload = (event) => { if (!allowDeparture && dirty()) event.preventDefault(); };
        window.addEventListener('beforeunload', beforeUnload);
        const api = async (path, body, method = 'PATCH', signal) => {
            if (body) { writes++; profilePageControls(); }
            try {
                const result = await fetch(apiBase + path, {signal,cache:'no-store', headers:{Accept:'application/json',...(body ? {'Content-Type':'application/json'} : {})}, ...(body ? {method,body:JSON.stringify(body)} : {})});
                const data = await result.json();
                if (!result.ok) throw Object.assign(new Error(data.error || 'The edit could not be completed.'), {status:result.status});
                return data;
            } finally {
                if (body) { writes--; profilePageControls(); }
            }
        };
        const options = (choices, value, empty = 'Inherit', emptyValue = '') => {
            const isEmpty = value === null || value === undefined || String(value) === emptyValue;
            const missing = !isEmpty && !choices.some((item) => Number(item.id) === Number(value));
            return `<option value="${emptyValue}"${isEmpty ? ' selected' : ''}>${empty}</option>${missing ? `<option selected value="${escape(value)}">Missing connector</option>` : ''}` + choices.map((item) => `<option value="${Number(item.id)}"${Number(item.id) === Number(value) && !isEmpty ? ' selected' : ''}>${escape(connectorOption(item))}</option>`).join('');
        };
        const sourceLabel = source => ({
            profile:'Profile override',npc_profile:'Assigned profile',default_profile:'Default profile',npc_defaults:'Kept NPC exception',
            global:'Global setting',default:'Built-in default',fallback:'Built-in fallback connector',
            // The legacy fallback connectors are never named: a route the server resolves through one says so plainly.
            category:'Task category',llm_global:'Saved fallback',unset:'Not selected',disabled:'Disabled',
            characters:'Saved fallback',
        }[source] || source);
        const statusText = (item) => {
            if (!item) return 'Not selected';
            const source = sourceLabel(item.source);
            const origin = source;
            const name = item.connector_id === null && !cleanText(item.label) ? 'Not selected' : connectorTitle(item);
            return `${name} · ${origin} · ${item.readiness?.message || ''}`;
        };
        // Saved summaries refresh independently so a successful write never discards another draft.
        const refreshSummary = async () => {
            const sequence = ++summaryRead;
            const token = generation;
            try {
                const latest = await api(summaryPath);
                if (disposed || sequence !== summaryRead || token !== generation) return;
                for (const element of container.querySelectorAll('[data-summary]')) {
                    const key = element.dataset.summary;
                    const item = latest.connectors?.[key] ?? latest.llm_routing?.conversation?.[key]
                        ?? latest.llm_routing?.background?.[key] ?? latest.llm_routing?.memory?.[key];
                    element.textContent = statusText(item);
                }
            } catch {
                if (!disposed && token === generation) {
                    for (const element of container.querySelectorAll('[data-summary]')) {
                        element.textContent = 'Saved status could not be refreshed. Reload to check.';
                    }
                }
            }
        };
        // Global connector selects inherit through their empty choice, except those whose explicit 0 means Off (STT, memory, Background Life, Quest Engine).
        // Quest Engine keeps 0 as an explicit Off; once the server declares no default, its empty choice inherits the Decisions connector.
        const offAndInherit = (entry) => jevKeys.has(entry.key) && zeroOff.has(entry.key) && (entry.default === null || entry.default === undefined);
        const inheritsByEmpty = (entry, choices, global) => Boolean(global && choices && (!zeroOff.has(entry.key) || offAndInherit(entry)));
        const choiceLabel = (choices, value) => {
            const item = choices?.find((choice) => Number(choice.id) === Number(value));
            return item ? connectorTitle(item) : 'Missing connector';
        };
        // A short, readable value: On/Off, enum names, connector labels, and explicit blank and zero values.
        const display = (entry, value, choices = null, full = false) => {
            const schema = entry.json_schema || {};
            if (value === null || value === undefined) return choices ? (emptyChoices[entry.key] || 'Not selected') : (blankNumbers[entry.key] || 'Not set');
            if (typeof value === 'boolean') return value ? 'On' : 'Off';
            if (sliderSettings[entry.key] && typeof value === 'number') return sliderSettings[entry.key].text(value);
            if (choices) return zeroOff.has(entry.key) && Number(value) === 0 ? 'Off' : choiceLabel(jevKeys.has(entry.key) ? llmCatalog : choices,value);
            if (schema.enum) {
                const index = schema.enum.indexOf(value);
                if (index >= 0) return String(schema.enumNames?.[index] ?? value);
            }
            if (isSectionList(entry) && Array.isArray(value)) {
                const omitted = value.filter((key) => typeof key === 'string');
                if (!omitted.length) return 'All sections shown';
                const text = 'Omits ' + omitted.map(sectionLabel).join(', ');
                return !full && text.length > 80 ? text.slice(0,79) + '…' : text;
            }
            if (isRuleTable(entry)) {
                const changed = value && typeof value === 'object' ? Object.keys(value).length : 0;
                return changed ? `${changed} event${changed === 1 ? '' : 's'} changed` : 'Built-in values';
            }
            if (isFieldList(entry) && Array.isArray(value)) {
                if (value.length) return fieldChoices(entry).filter(([key]) => value.includes(key)).map(([,title]) => title).join(', ') || 'Unknown fields';
                return entry.type === 'event_comment_type_list' ? 'None' : 'None: recent developments only';
            }
            if (value === '') return 'Blank';
            const text = typeof value === 'string' ? value : JSON.stringify(value);
            return !full && text.length > 80 ? text.slice(0,79) + '…' : text;
        };
        const emptyLabel = (entry, choices) => emptyChoices[entry.key]
            || 'Built-in default' + (entry.default === null || entry.default === undefined ? '' : ' (' + display(entry,entry.default,choices) + ')');
        const input = (entry, value, choices, id, describedBy) => {
            const schema = entry.json_schema;
            const attributes = `name="value" id="${id}" aria-describedby="${describedBy}"`;
            if (choices && jevKeys.has(entry.key)) return `<select ${attributes}>${jevOptions(entry,choices,value)}</select>`;
            if (choices) return `<select ${attributes}>${zeroOff.has(entry.key)
                ? options(choices,value,'Off','0') : options(choices,value,escape(emptyLabel(entry,choices)))}</select>`;
            if (schema.enum) return `<select ${attributes}>${schema.enum.map((item,index) => `<option value="${escape(item)}"${item === value ? ' selected' : ''}>${escape(schema.enumNames?.[index] || item)}</option>`).join('')}</select>`;
            if (schema.type === 'boolean') return `<input type="checkbox" ${attributes} value="true"${value === true ? ' checked' : ''}>`;
            const slider = sliderSettings[entry.key];
            if (slider) {
                const state = sliderState(slider,value);
                const typed = state.stored === 'unset' ? '' : state.stored === '' ? String(state.position) : String(value);
                // The slider keeps the row label and announces its state through aria-valuetext; the field has its own name and
                // reads the note (unset, kept older value or why a typed entry is refused) as its description. The note itself
                // is hidden from the reading order so it is not read twice. The field is a value part: disabled while a profile inherits.
                return `<input ${attributes} type="range" min="${slider.min}" max="${slider.max}" step="1" value="${state.position}" data-slider>`
                    + `<span class="setting-slider-field"><input type="number" id="${id}-number" min="${slider.min}" max="${slider.max}" step="1" inputmode="numeric" placeholder="—" value="${escape(typed)}"`
                    + ` aria-label="${escape(settingLabel(entry.key))} in ${slider.field}, ${slider.min} to ${slider.max}" aria-describedby="${id}-note ${describedBy}" data-value-part data-slider-number>`
                    + `<span class="setting-slider-unit" aria-hidden="true">${slider.unit}</span></span>`
                    + `<input type="hidden" name="slider_stored" value="${escape(state.stored)}">`
                    + `<output class="setting-slider-value" id="${id}-note" for="${id} ${id}-number" data-slider-value aria-hidden="true"></output>`;
            }
            if (['integer','number'].includes(schema.type)) return `<input ${attributes} type="number"${blankNumbers[entry.key] ? ` placeholder="${escape(blankNumbers[entry.key])}"` : ''} step="${schema.type === 'integer' ? '1' : 'any'}"${schema.minimum !== undefined && schema.minimum !== null ? ` min="${schema.minimum}"` : ''}${schema.maximum !== undefined && schema.maximum !== null ? ` max="${schema.maximum}"` : ''} value="${escape(value)}">`;
            if (isSectionList(entry)) {
                const omitted = Array.isArray(value) ? value : [];
                const card = (key) => {
                    const info = sectionInfo.get(key), boxId = `${id}-part-${key.replace(/[^a-z0-9_-]+/gi,'-')}`;
                    const mask = maskText(key,omitted);
                    return `<label class="prompt-context-card" for="${boxId}"><input type="checkbox" id="${boxId}" data-value-part value="${escape(key)}" aria-describedby="${boxId}-desc ${boxId}-mask"${fieldListTicked(entry,omitted,key) ? ' checked' : ''}>`
                        + `<span><span class="prompt-context-label">${escape(info?.label || key)}</span>`
                        + `<span class="prompt-context-desc" id="${boxId}-desc">${escape(info?.text || 'A prompt section this server offers.')}</span>`
                        + `<span class="prompt-context-desc" id="${boxId}-mask" data-section-mask${mask ? '' : ' hidden'}>${escape(mask)}</span></span></label>`;
                };
                return `<input type="hidden" ${attributes} value="${escape(fieldListJson(entry,omitted))}">`
                    + `<div class="prompt-context-wrap" role="group" aria-label="${escape(settingLabel(entry.key))}: ticked sections are shown" aria-describedby="${describedBy}" data-field-list data-section-list>`
                    + `<span class="prompt-context-summary" data-section-summary>${escape(sectionSummary(entry,omitted))}</span>`
                    + sectionGroups(entry).map(([title,keys]) => `<fieldset class="prompt-context-group"><legend class="prompt-context-title">${escape(title)}</legend>`
                        + `<span class="prompt-context-grid">${keys.map(card).join('')}</span></fieldset>`).join('')
                    + '</div>';
            }
            if (isRuleTable(entry)) {
                const rules = value && typeof value === 'object' ? value : {};
                const cell = (event, field, own, fallback, label, max) => `<input type="number" min="0" max="${max}" step="1" data-value-part`
                    + ` data-rule-event="${escape(event)}" data-rule-field="${field}" placeholder="${escape(String(fallback))}"`
                    + ` aria-label="${escape(label)}" value="${Number.isInteger(own) ? own : ''}" style="width:6.5rem">`;
                return `<input type="hidden" ${attributes} value="${escape(ruleJson(entry,rules))}">`
                    + `<table class="setting-rule-table" aria-describedby="${describedBy}" data-rule-table><thead><tr><th scope="col">Event</th>`
                    + '<th scope="col">Chance (%)</th><th scope="col">Cooldown (s)</th></tr></thead><tbody>'
                    + Object.entries(ruleDefaults(entry)).map(([event,row]) => `<tr><th scope="row" style="font-weight:normal">${escape(row.label)}</th>`
                        + `<td>${cell(event,'chance',rules[event]?.chance,row.chance,row.label + ' chance, blank for ' + row.chance,100)}</td>`
                        + `<td>${cell(event,'cooldown_seconds',rules[event]?.cooldown_seconds,row.cooldown_seconds,row.label + ' cooldown in seconds, blank for ' + row.cooldown_seconds,86400)}</td></tr>`).join('')
                    + '</tbody></table>';
            }
            if (isFieldList(entry)) {
                const picked = Array.isArray(value) ? value : [];
                return `<input type="hidden" ${attributes} value="${escape(fieldListJson(entry,picked))}">`
                    + `<span class="setting-field-list" role="group" aria-label="${escape(settingLabel(entry.key))}" aria-describedby="${describedBy}" data-field-list style="display:inline-flex;flex-wrap:wrap;gap:.25rem .9rem;align-items:center">`
                    + fieldChoices(entry).map(([key,title]) => `<label style="display:inline-flex;align-items:center;gap:.3rem;margin:0;width:auto;font-weight:normal"><input type="checkbox" data-value-part value="${key}"${picked.includes(key) ? ' checked' : ''}> ${escape(title)}</label>`).join('')
                    + '</span>';
            }
            if (schema.type === 'array' || entry.type === 'multiline_text') return `<textarea ${attributes} rows="4">${escape(schema.type === 'array' ? JSON.stringify(value,null,2) : value)}</textarea>`;
            return `<input ${attributes} value="${escape(value)}">`;
        };
        // A parent changes the rendered state without rewriting any of its children's saved preferences.
        const refreshSectionCards = (form, entry, value) => {
            const summary = form.querySelector('[data-section-summary]');
            if (!summary) return;
            const omitted = Array.isArray(value) ? value : [];
            summary.textContent = sectionSummary(entry,omitted);
            for (const box of form.querySelectorAll('[data-value-part]')) {
                const note = box.closest('label').querySelector('[data-section-mask]');
                note.textContent = maskText(box.value,omitted);
                note.hidden = !note.textContent;
            }
        };
        // Places a value in a row's control without making it a draft by itself.
        // A slider row's note under the pair: its unset meaning, a saved value off the track, or why a typed entry is refused.
        // The field shows the number itself, so a plain valid value leaves the note empty.
        const paintSlider = (form, entry) => {
            const slider = sliderSettings[entry.key], control = form.elements.value, stored = form.elements.slider_stored.value;
            const position = Number(control.value), output = form.querySelector('[data-slider-value]');
            const field = form.querySelector('[data-slider-number]'), refused = field.getAttribute('aria-invalid') === 'true';
            let shown = '', spoken;
            if (refused) {
                shown = sliderTyped(slider,field).error + ' Not saved until fixed.';
                spoken = slider.spoken(position) + '. The typed value is not valid';
            } else if (stored === 'unset') {
                shown = 'Not set · ' + blankNumbers[entry.key];
                spoken = 'Not set, ' + blankNumbers[entry.key] + (form.elements.mode.value === 'override' ? '. Move the slider or type a value to choose one' : '');
            } else if (stored !== '') {
                const saved = JSON.parse(stored);
                shown = `Saved ${slider.text(saved)} is kept (${saved > slider.max ? 'over ' + slider.text(slider.max) : 'off the slider'}) until you edit it.`;
                spoken = `Saved value ${slider.spoken(saved)}, outside the slider's ${slider.min} to ${slider.max} range. Editing replaces it`;
            } else {
                spoken = slider.spoken(position);
            }
            output.textContent = shown;
            output.classList.toggle('is-unset',stored === 'unset' && !refused);
            output.classList.toggle('is-legacy',stored !== '' && stored !== 'unset' && !refused);
            output.classList.toggle('is-invalid',refused);
            control.setAttribute('aria-valuetext',spoken);
        };
        const setControl = (form, entry, value) => {
            const control = form.elements.value;
            if (sliderSettings[entry.key]) {
                const state = sliderState(sliderSettings[entry.key],value), field = form.querySelector('[data-slider-number]');
                control.value = String(state.position);
                form.elements.slider_stored.value = state.stored;
                field.value = state.stored === 'unset' ? '' : state.stored === '' ? String(state.position) : String(value);
                field.removeAttribute('aria-invalid');
                paintSlider(form,entry);
                return;
            }
            if (isRuleTable(entry)) {
                const rules = value && typeof value === 'object' ? value : {};
                for (const part of form.querySelectorAll('[data-value-part]')) {
                    const own = rules[part.dataset.ruleEvent]?.[part.dataset.ruleField];
                    part.value = Number.isInteger(own) ? String(own) : '';
                }
                control.value = ruleJson(entry,rules);
                return;
            }
            if (isFieldList(entry)) {
                for (const box of form.querySelectorAll('[data-value-part]')) box.checked = fieldListTicked(entry,value,box.value);
                control.value = fieldListJson(entry,value);
                refreshSectionCards(form,entry,value);
                return;
            }
            if (control.type === 'checkbox') { control.checked = value === true; return; }
            const text = value === null || value === undefined ? '' : entry.json_schema.type === 'array' ? JSON.stringify(value,null,2) : String(value);
            if (control.tagName === 'SELECT' && text !== '' && ![...control.options].some((option) => option.value === text)) {
                control.add(new Option(jevKeys.has(entry.key) ? strayLabel(text) : 'Missing connector', text));
            }
            control.value = text;
            if (jevKeys.has(entry.key)) jevState(form);
        };
        // Save All shows how many rows hold unsaved drafts.
        const syncSaveAll = () => {
            const button = toolbar.querySelector('[data-save-all]');
            if (!button) return;
            const count = drafts.filter((draft) => draft.changed()).length;
            button.textContent = count ? `Save All (${count})` : 'Save All';
            for (const box of container.querySelectorAll('[data-jev-overrides]')) {
                const set = [...box.querySelectorAll('form[data-key] input[name="mode"]')].filter((mode) => mode.value === 'override').length;
                box.querySelector('[data-overrides-count]').textContent = set ? ` (${set} set)` : '';
            }
        };
        // Register one guarded write without making unrelated controls part of its payload.
        // Writes run only from Save All; `view` repaints the row's own state after every change.
        const bind = (form, save, initiallyDirty = false, view = () => {}) => {
            const controls = [...form.querySelectorAll('input,select,textarea')];
            const valueOf = (control) => control.type === 'checkbox' ? String(control.checked) : control.value;
            // A field-list row's checkboxes are parts of its value control and follow it.
            const isValue = (control) => control.name === 'value' || control.hasAttribute('data-value-part');
            const snapshot = () => {
                const inheriting = form.elements.namedItem('mode')?.value === 'inherit';
                return JSON.stringify(controls.map((control) => inheriting && isValue(control) ? null : valueOf(control)));
            };
            let saved = initiallyDirty ? null : snapshot();
            let pending = false;
            let uncertain = false;
            const changed = () => pending || uncertain || snapshot() !== saved;
            const status = form.querySelector('[data-status]');
            const refresh = () => {
                // Global rows edit directly; a profile row's value is only editable while it overrides.
                const inherit = form.elements.namedItem('mode')?.value === 'inherit' && form.dataset.scope !== 'global';
                for (const control of controls) control.disabled = pending || (inherit && isValue(control));
                form.classList.toggle('is-dirty', changed());
                view(pending);
                syncSaveAll();
            };
            const write = async () => {
                if (pending || uncertain) return false;
                if (!changed()) return true;
                pending = true;
                refresh();
                status.textContent = 'Saving…';
                try {
                    await save();
                    if (disposed) return false;
                    saved = snapshot();
                    status.textContent = 'Saved.';
                    await refreshSummary();
                    return true;
                } catch (error) {
                    uncertain = !error.status || error.status >= 500;
                    status.textContent = uncertain ? `${error.settingsPartial ? 'One imported value was saved. ' : ''}Save outcome unknown. Copy your draft, then reload to check saved values. No automatic retry.`
                        // A revision conflict: someone saved this value after the page read it, so nothing was written.
                        : error.status === 409 ? error.settingsPartial
                            ? 'One imported value was saved. Another changed elsewhere after the page was read. Copy the remaining draft, then reload.'
                            : 'Not saved: this value changed elsewhere after the page was read. Your draft is kept; copy it, then reload to see the saved value.'
                        : `${error.settingsPartial ? 'One imported value was saved. ' : ''}${error.message} Your draft is kept.`;
                    return false;
                } finally {
                    pending = false;
                    if (!disposed) refresh();
                    profilePageControls();
                }
            };
            const draft = {changed,write,saving:() => pending,uncertain:() => uncertain,snapshot,form,refresh};
            drafts.push(draft);
            form.addEventListener('input',refresh);
            form.addEventListener('change',refresh);
            // Enter never writes one row on its own; Save All is the only write path.
            form.addEventListener('submit', (event) => event.preventDefault());
            refresh();
            return draft;
        };
        // Words of a named profile's row: a profile stores only its differences from Global.
        const rowWords = {tag:'Override',tagTitle:'Saved or staged override on this profile',clear:'Use Global',set:'Add override',
            clearLabel:(label) => `Remove this profile's override of ${label} and use Global`,setLabel:(label) => `Add an override of ${label} for this profile`,
            listed:'Override',empty:'No differences from Global in this category. Choose Add override to set one.'};
        // One compact row: label | control with scope tag and actions | description and status.
        const renderSetting = (entry, choices, tab, global = false) => {
            const id = rowId(global,entry.key), label = escape(settingLabel(entry.key));
            const present = entry.override.present;
            const value = present && entry.override.valid !== false ? entry.override.value
                : inheritsByEmpty(entry,choices,global) ? null : entry.effective.value;
            const wide = entry.json_schema.type === 'array' || isRuleTable(entry) || entry.type === 'multiline_text';
            const sections = isSectionList(entry);
            // Raw keys and card labels let the finder reach the cards row by any section it lists.
            const findKeys = sections ? [entry.key,...sectionKeys(entry),...sectionKeys(entry).map(sectionLabel)].join(' ') : '';
            const check = entry.json_schema.type === 'boolean' && !choices && !entry.json_schema.enum;
            const jev = Boolean(choices) && jevKeys.has(entry.key);
            const actions = global
                ? `<button type="button" class="setting-action" data-reset aria-label="Reset ${label} to its built-in default">Reset</button>`
                : `<button type="button" class="setting-action" data-inherit aria-label="${rowWords.clearLabel(label)}">${rowWords.clear}</button>`
                    + `<button type="button" class="setting-action" data-override aria-label="${rowWords.setLabel(label)}">${rowWords.set}</button>`;
            // Donor shapes: a Global row is a ui/global_settings.php .provider-card (title | control | help); a profile row is
            // an override_editor.php .prof-ovr-inline-item (name, description and inherited value | override controls).
            return `
            <form class="setting-row ${global ? 'provider-card' : 'prof-ovr-inline-item'}${wide ? ' is-wide' : ''}${sections ? ' is-section-list' : ''}" data-key="${escape(entry.key)}"${sections ? ` data-find-keys="${escape(findKeys)}"` : ''} data-category="${tab}" data-scope="${global ? 'global' : 'profile'}">
                <input type="hidden" name="mode" value="${present ? 'override' : 'inherit'}">
                ${providerTitle(entry.key,`<label class="setting-label" for="${id}">${label}</label>`)}
                <div class="setting-control${global ? ' provider-body' : ''}">
                    ${global ? '' : '<span class="setting-inherited" data-inherited></span>'}
                    <span class="setting-value${check ? ' is-check' : ''}${sliderSettings[entry.key] ? ' is-slider' : ''}" data-value>${input(entry,value,choices,id,`${jev ? id + '-jev ' : ''}${id}-desc ${id}-status`)}</span>
                    <span class="setting-tag" data-tag title="${global ? 'Saved Global value' : rowWords.tagTitle}">${global ? 'Global' : rowWords.tag}</span>
                    <span class="setting-actions" data-actions>${actions}</span>
                </div>
                <div class="setting-help provider-help">
                    ${jev ? `<p class="setting-summary setting-jev-status" id="${id}-jev" data-jev-status hidden></p>` : ''}
                    <p class="setting-desc" id="${id}-desc">${escape(descriptionOf(entry))}${helpNoteOf(entry) ? ` <span class="setting-note" data-help-note>${escape(helpNoteOf(entry))}</span>` : ''}</p>
                    ${global ? `<p class="setting-default" data-default-note>Built-in default: ${escape(display(entry,entry.default,choices))}</p>`
                        : '<p class="setting-next" data-next-inherited></p>'}
                    <p class="setting-status" id="${id}-status" role="status" data-status>${entry.override.valid === false ? 'Stored override is invalid. Choose a valid value or inherit.' : ''}</p>
                </div>
            </form>`;
        };
        // One paired row: the choice select, the scope tag and actions of an ordinary row, a Mixed note, and one hidden
        // [data-key] target per raw key so Import Settings still finds and stages each key on its own.
        const pairKeysNote = (pair) => 'Stored as ' + pair.keys.join(' and ') + '.';
        const renderPair = (entry, tab, global) => {
            const {pair, parts} = entry;
            const id = rowId(global,entry.key), label = escape(pair.label);
            const present = parts.some((part) => part.override.present);
            const invalid = parts.some((part) => part.override.present && part.override.valid === false);
            const actions = global
                ? `<button type="button" class="setting-action" data-reset aria-label="Reset ${label} to its built-in default">Reset</button>`
                : `<button type="button" class="setting-action" data-inherit aria-label="${rowWords.clearLabel(label)}">${rowWords.clear}</button>`
                    + `<button type="button" class="setting-action" data-override aria-label="${rowWords.setLabel(label)}">${rowWords.set}</button>`;
            const findKeys = [entry.key,...pair.keys,...pair.keys.map(settingLabel)].join(' ');
            return `
            <form class="setting-row setting-pair ${global ? 'provider-card' : 'prof-ovr-inline-item'}" data-key="${escape(entry.key)}" data-pair="${escape(entry.key)}" data-find-keys="${escape(findKeys)}" data-category="${tab}" data-scope="${global ? 'global' : 'profile'}">
                <input type="hidden" name="mode" value="${present ? 'override' : 'inherit'}">
                <input type="hidden" name="pair_state" value="">
                ${providerTitle(entry.key,`<label class="setting-label" for="${id}">${label}</label>`)}
                <div class="setting-control${global ? ' provider-body' : ''}">
                    ${global ? '' : '<span class="setting-inherited" data-inherited></span>'}
                    <span class="setting-value" data-value><select name="value" id="${id}" aria-describedby="${id}-desc ${id}-mixed ${id}-status"></select></span>
                    <span class="setting-tag" data-tag title="${global ? 'Saved Global value' : rowWords.tagTitle}">${global ? 'Global' : rowWords.tag}</span>
                    <span class="setting-actions" data-actions>${actions}</span>
                </div>
                <div class="setting-help provider-help">
                    <p class="setting-desc" id="${id}-desc">${escape(pair.description)} <span class="setting-note" data-help-note>${escape(pairKeysNote(pair))}</span></p>
                    ${global ? `<p class="setting-default" data-default-note>Built-in default: ${escape(pairChoice(pair,parts[0].default,parts[1].default)[1])}</p>`
                        : '<p class="setting-next" data-next-inherited></p>'}
                    <p class="setting-next setting-pair-note" id="${id}-mixed" data-pair-note hidden></p>
                    <p class="setting-status" id="${id}-status" role="status" data-status>${invalid ? 'A stored value is invalid. Choose an option or ' + (global ? 'Reset' : 'inherit') + '.' : ''}</p>
                </div>
                ${parts.map((part) => `<span hidden data-key="${escape(part.key)}" data-pair-part="${escape(part.key)}"></span>`).join('')}
            </form>`;
        };
        // Choices each rendered global row was drawn with, so wiring can reuse them.
        const rowChoices = new Map();
        // The general LLM list, only to name a stored connector a decision picker does not offer.
        let llmCatalog = [];
        const strayLabel = (text) => {
            const item = llmCatalog.find((choice) => String(Number(choice?.id)) === text);
            return item ? `${connectorTitle(item)} · not JEV` : 'Missing connector';
        };
        // A decision picker: the empty choice (Off, or the route it inherits), Quest Engine's explicit Off, and JEV
        // connectors only. A stored ID the list lacks stays selected as it is, so nothing is replaced or saved.
        const jevOptions = (entry, choices, value) => {
            const oldOff = zeroOff.has(entry.key) && !offAndInherit(entry);
            const text = value === null || value === undefined ? (oldOff ? '0' : '') : String(value);
            const first = oldOff ? `<option value="0"${text === '0' ? ' selected' : ''}>Off</option>`
                : `<option value=""${text === '' ? ' selected' : ''}>${escape(emptyLabel(entry,choices))}</option>`
                    + (offAndInherit(entry) ? `<option value="0"${text === '0' ? ' selected' : ''}>Off</option>` : '');
            const known = (id) => choices.some((item) => String(Number(item.id)) === id);
            const stray = text !== '' && text !== '0' && !known(text) ? `<option selected value="${escape(text)}">${escape(strayLabel(text))}</option>` : '';
            return first + stray + choices.map((item) => `<option value="${Number(item.id)}"${String(Number(item.id)) === text ? ' selected' : ''}>${escape(connectorOption(item))}</option>`).join('');
        };
        // A stored or staged ID that is not a listed JEV connector asks for one; the value itself is left as it is.
        const jevState = (form) => {
            const note = form.querySelector('[data-jev-status]'), control = form.elements.value;
            if (!note || !control) return;
            const choices = rowChoices.get(control.id) || [];
            const text = control.value;
            const stray = text !== '' && text !== '0' && !choices.some((item) => String(Number(item.id)) === text);
            note.textContent = stray ? 'Choose a JEV connector.'
                : form.dataset.key === DECISIONS_KEY && !choices.length ? 'No JEV connector yet. Add one under LLM connectors.' : '';
            note.hidden = !note.textContent;
            if (stray) control.setAttribute('aria-invalid','true'); else control.removeAttribute('aria-invalid');
        };
        const renderRow = (entry, choices, tab, global = false) => {
            rowChoices.set(rowId(global,entry.key),choices || null);
            return entry.pair ? renderPair(entry,tab,global) : renderSetting(entry,choices,tab,global);
        };
        // Global NPC diaries card: what the Global cooldown row drives, and where the wording (Global and named-profile),
        // per-NPC, per-playthrough and named-profile diary controls are owned. Links only: nothing here edits or moves them.
        const diaryGroupNote = () => {
            const link = (query, text) => `<a data-settings-destination href="${escape(uiBase)}/configuration?${escape(query)}">${escape(text)}</a>`;
            return `<div class="settings-note settings-diary-help" data-diary-help>
                <p>After an uninterrupted wait, each party NPC you allowed may write one diary entry through the Diary Connector of its assigned profile. The Global cooldown below sets how often. Elsewhere:</p>
                <ul>
                    <li>Automatic NPC diary prompt, the Global wording and each named profile’s own, with a preview: ${link('tab=prompts&prompt=wait_npc_diary','Prompts Manager')}.</li>
                    <li>Allow per NPC and playthrough: ${link('tab=npc','NPCs')} → Edit NPC → General → Auto Diary Wait.</li>
                    <li>Diary Connector, and Include Latest Diary Entry (named profiles only): ${link('tab=profiles','Profiles')}.</li>
                    <li>Player diary: ${link('tab=player','Player')}.</li>
                </ul></div>`;
        };
        // Restrained cards in the reviewed group order of one section; rows keep the reviewed key order.
        // `custom` supplies the whole body of a card with its own layout (the Connectors chat and task cards).
        const groupCards = (entries, render, prefix, tab, custom = {}) => {
            const rank = (key) => { const index = placementOrder.indexOf(key); return index < 0 ? Infinity : index; };
            const order = groupOrder[tab] || [];
            const groups = [...new Set([...order.filter((group) => custom[group]), ...entries.map(settingGroup)])]
                .sort((a,b) => (order.includes(a) ? order.indexOf(a) : order.length) - (order.includes(b) ? order.indexOf(b) : order.length));
            // Global cards are donor .content-section boxes (ui/global_settings.php), two-column .connector-section ones under
            // Global Connectors; profile cards are override_editor.php .prof-ovr-category boxes.
            const profile = prefix.startsWith('profile-');
            const cardClass = profile ? 'settings-group prof-ovr-category' : 'settings-group content-section' + (tab === 'global-connectors' ? ' connector-section' : '');
            return groups.map((group) => {
                // Preserve the original Quests fragment when the group is renamed.
                const anchor = group === 'CHIM Quests' ? 'Quests' : group;
                const id = 'group-' + prefix + '-' + String(anchor).replace(/[^a-z0-9]+/gi,'-');
                const heading = escape(groupTitles[group] ?? group);
                const title = profile ? `<h3 class="settings-group-title prof-ovr-category-title" id="${id}">${heading}</h3>`
                    : `<h2 class="settings-group-title" id="${id}">${heading}</h2>`;
                const note = !profile && group === 'NPC diaries' ? diaryGroupNote()
                    : groupNotes[group] ? `<p class="settings-note">${escape(groupNotes[group])}</p>` : '';
                // Allow actions during Rechat is profile-only, so the Global Rechat card points to where it is set.
                const profileHint = !profile && group === 'Rechat'
                    ? `<p class="settings-note" data-rechat-actions-hint>Allow actions during Rechat is set per profile on the <a data-settings-destination href="${escape(uiBase)}/configuration?tab=profiles">Profiles</a> page.</p>` : '';
                const groupEntries = custom[group] ? [] : entries.filter((entry) => settingGroup(entry) === group).sort((a,b) => rank(a.key) - rank(b.key));
                // Global Context Selections: a link before the long checkbox grid jumps to the card's other rows under
                // a Context options heading. Profile cards hide unlisted rows one by one, so they keep the plain list.
                const grid = !profile && group === 'Prompt sections' ? groupEntries.filter(isSectionList) : [];
                const others = groupEntries.filter((entry) => !grid.includes(entry));
                const rows = custom[group] ?? (grid.length && others.length
                    ? `<a class="settings-skip-link" href="#${id}-options">Skip to Context options</a>${grid.map(render).join('')}`
                        + `<h3 class="settings-subgroup-title" id="${id}-options" tabindex="-1">Context options</h3>${others.map(render).join('')}`
                    : groupEntries.map(render).join(''));
                const body = `<div class="${profile ? 'prof-ovr-category-settings' : 'provider-grid'}">${note}${profileHint}${rows}</div>`;
                return `<section class="${cardClass}" data-group="${escape(group)}" aria-labelledby="${id}">${title}${body}</section>`;
            }).join('');
        };
        // Find a setting by name, key or description across every category of this page. Choosing a result only
        // navigates: `go` opens its category in place and moves focus there. Nothing is edited or saved from here.
        // Each item is {label, key, description, section, note(), go}; note() reads the row's current source.
        const mountFinder = (host, items, before = null) => {
            if (!host || !items.length) return null;
            const box = document.createElement('div');
            box.className = 'settings-find';
            box.setAttribute('role','search');
            box.innerHTML = '<label class="settings-find-label" for="settings-find-input">Find a setting</label>'
                + '<div class="settings-find-field"><input type="search" id="settings-find-input" role="combobox" autocomplete="off" spellcheck="false" placeholder="Name, key or description"'
                + ' aria-autocomplete="list" aria-expanded="false" aria-describedby="settings-find-status" aria-controls="settings-find-results">'
                + '<ul class="settings-find-results" id="settings-find-results" role="listbox" aria-label="Matching settings" hidden></ul></div>'
                + '<p class="settings-find-status" id="settings-find-status" role="status"></p>';
            if (before && before.parentNode === host) host.insertBefore(box,before); else host.prepend(box);
            const field = box.querySelector('input'), status = box.querySelector('[role=status]'), list = box.querySelector('ul');
            const haystacks = items.map((item) => [item,[item.label,item.key,item.description,item.section].join(' ').toLowerCase()]);
            let shown = [];
            // Escape keeps the list closed until the user types again or presses Arrow Down.
            let dismissed = false;
            const setOpen = (open) => {
                list.hidden = !open;
                field.setAttribute('aria-expanded',String(open));
            };
            const countText = (terms, total) => {
                if (!terms.length) return '';
                if (!total) return 'No setting matches. Try another word.';
                if (total > shown.length) return `${total} matches; the first ${shown.length} are listed.`;
                return total === 1 ? '1 match.' : `${total} matches.`;
            };
            const search = () => {
                list.replaceChildren();
                const terms = field.value.toLowerCase().split(/\s+/).filter(Boolean);
                const matches = terms.length ? haystacks.filter(([,text]) => terms.every((term) => text.includes(term))).map(([item]) => item) : [];
                // Name matches come first; the rest keep the page order.
                const named = matches.filter((item) => terms.every((term) => item.label.toLowerCase().includes(term)));
                shown = [...named,...matches.filter((item) => !named.includes(item))].slice(0,12);
                status.textContent = countText(terms,matches.length);
                shown.forEach((item, index) => {
                    const row = document.createElement('li'), button = document.createElement('button');
                    const name = document.createElement('span'), where = document.createElement('span');
                    row.setAttribute('role','none');
                    button.type = 'button'; button.className = 'settings-find-result'; button.tabIndex = -1; button.dataset.index = String(index);
                    button.setAttribute('role','option'); button.setAttribute('aria-selected','false');
                    name.className = 'settings-find-name'; name.textContent = item.label;
                    where.className = 'settings-find-where'; where.textContent = [item.section,item.note?.()].filter(Boolean).join(' · ');
                    button.append(name,where);
                    row.append(button); list.append(row);
                });
                setOpen(shown.length > 0 && !dismissed);
            };
            const choose = (item) => {
                field.value = ''; shown = []; list.replaceChildren(); setOpen(false);
                status.textContent = 'Showing ' + item.label + '.';
                item.go();
            };
            const close = () => { dismissed = true; setOpen(false); };
            // One set of listeners per finder; result buttons are rebuilt on each search and handled here.
            list.addEventListener('click', (event) => {
                const button = event.target.closest('button[data-index]');
                if (button) choose(shown[Number(button.dataset.index)]);
            });
            list.addEventListener('focusin', (event) => {
                for (const button of list.querySelectorAll('button')) button.setAttribute('aria-selected',String(button === event.target));
            });
            field.addEventListener('input', () => { dismissed = false; search(); });
            field.addEventListener('keydown', (event) => {
                if (event.key === 'Enter') {
                    event.preventDefault();
                    if (shown.length) choose(shown[0]);
                } else if (event.key === 'ArrowDown' && shown.length) {
                    event.preventDefault();
                    dismissed = false; setOpen(true);
                    list.querySelector('button').focus();
                } else if (event.key === 'Escape' && !list.hidden) {
                    event.preventDefault(); close();
                } else if (event.key === 'Escape' && field.value) {
                    event.preventDefault(); field.value = ''; search();
                }
            });
            list.addEventListener('keydown', (event) => {
                const buttons = [...list.querySelectorAll('button')], index = buttons.indexOf(document.activeElement);
                if (['ArrowDown','ArrowUp'].includes(event.key)) {
                    event.preventDefault();
                    const next = index + (event.key === 'ArrowDown' ? 1 : -1);
                    if (next < 0) field.focus(); else buttons[Math.min(next,buttons.length - 1)].focus();
                } else if (event.key === 'Escape') {
                    event.preventDefault(); close(); field.focus();
                }
            });
            // The result list closes when focus leaves the finder and returns with it unless Escape dismissed it.
            box.addEventListener('focusout', (event) => { if (!box.contains(event.relatedTarget)) setOpen(false); });
            box.addEventListener('focusin', () => { if (shown.length && !dismissed) setOpen(true); });
            return box;
        };
        // Brings a found row into view, opens a closed card around it, marks it briefly and focuses its control.
        // The mark is removed after a short time, also when reduced motion shows it without animation.
        let foundRow = null, foundTimer = 0;
        const revealRow = (row, target) => {
            const card = row.closest('details');
            if (card && !card.open) card.open = true;
            row.scrollIntoView({block:'center'});
            clearTimeout(foundTimer);
            foundRow?.classList.remove('is-found');
            void row.offsetWidth;
            row.classList.add('is-found');
            foundRow = row;
            foundTimer = setTimeout(() => { row.classList.remove('is-found'); }, 2400);
            (target || row).focus({preventScroll:true});
        };
        // Finder items for the editable rows of this page: a row with a labelled control, in page order.
        const findableRows = (sectionOf, noteOf) => [...container.querySelectorAll('.setting-row:not(.is-readonly)')].flatMap((row) => {
            const label = row.querySelector('label.setting-label[for]');
            const target = label && document.getElementById(label.htmlFor);
            const control = target?.type === 'hidden' ? row.querySelector('[data-value-part]') : target;
            if (!control) return [];
            // A paired row is also found by both raw keys and their former labels.
            return [{label:label.textContent.trim(),key:row.dataset.findKeys || row.dataset.key || row.dataset.slot || row.dataset.connector || '',
                description:row.querySelector('.setting-desc')?.textContent || '',section:sectionOf(row),note:() => noteOf(row),row,control}];
        });
        // A read-only row aligned with the editable ones; label and value are already escaped.
        const readonlyRow = (label, value, attributes = '') => `<div class="setting-row provider-card is-readonly"${attributes}><div class="provider-head provider-title"><span class="setting-label">${label}</span></div><span class="setting-control">${value}</span><span class="setting-help"></span></div>`;
        // Copy uses saved values and never applies the source form's unsaved draft to other profiles.
        const bindSettingCopy = (form, entry, profileId, pairActions = null) => {
            const button = document.createElement('button'); button.type = 'button'; button.className = 'setting-action is-secondary'; button.dataset.copySetting = entry.key;
            button.textContent = pairActions ? 'Copy ' + settingLabel(entry.key).toLowerCase() : 'Copy to all profiles';
            button.setAttribute('aria-label','Copy ' + settingLabel(entry.key) + ' to all other profiles');
            button.disabled = uncertainCopy;
            const notice = document.createElement('p'); notice.className = 'setting-status'; notice.setAttribute('role','status'); notice.hidden = true;
            (pairActions || form.querySelector('[data-actions]') || form).append(button);
            (form.querySelector('.setting-help') || form).append(notice);
            button.addEventListener('click',async()=>{
                if (disposed || copyDialog || busy || writes || uncertainCopy || uncertainCreation || uncertainDeletion || drafts.some(draft=>draft.saving())) return;
                notice.hidden = true; notice.textContent = '';
                const dialog = document.createElement('dialog'); dialog.className = 'chim-settings transfer-dialog profile-copy-dialog'; dialog.setAttribute('aria-labelledby','chim-copy-setting-title');
                dialog.innerHTML = '<h2 id="chim-copy-setting-title">Copy setting to all other profiles</h2><p data-key></p><p>This copies the saved source override. Your unsaved edits are kept and are not copied. Other settings, prompts and connectors are kept.</p><p data-source></p><pre data-value></pre><p data-count></p><nav class="transfer-actions" aria-label="Copy destination pages"><button type="button" data-previous>Previous</button><span data-page></span><button type="button" data-next>Next</button></nav><ol data-items></ol><label><input type="checkbox" data-confirm> I reviewed every destination. Replace this setting in all other profiles.</label><p role="status" data-status></p><div class="transfer-actions"><button type="button" data-refresh>Refresh review</button><button type="button" data-apply>Copy reviewed setting</button><button type="button" data-close>Cancel</button></div>';
                dialog.querySelector('[data-key]').textContent = labels[entry.key] || entry.key;
                let preview = null, page = 0, pending = false, reading = false, applied = false, unknown = false, closed = false, sequence = 0, controller = null;
                const status = dialog.querySelector('[data-status]'), confirm = dialog.querySelector('[data-confirm]');
                const retire = () => { closed = true; sequence++; controller?.abort(); dialog.remove(); copyDialog = null; };
                const close = () => { if (pending) return; dialog.close(); retire(); button.focus(); };
                copyDialog = {retire};
                dialog.querySelector('[data-close]').addEventListener('click',close);
                dialog.addEventListener('cancel',event=>{ event.preventDefault(); close(); });
                const controls = () => {
                    dialog.querySelector('[data-close]').disabled = pending;
                    dialog.querySelector('[data-refresh]').disabled = pending || reading || applied || unknown;
                    dialog.querySelector('[data-apply]').disabled = pending || reading || applied || unknown || !preview?.items.length || !confirm.checked;
                    confirm.disabled = pending || reading || applied || unknown || !preview?.items.length;
                    dialog.querySelector('[data-previous]').disabled = pending || reading || !preview || page === 0;
                    dialog.querySelector('[data-next]').disabled = pending || reading || !preview || (page+1)*50 >= preview.items.length;
                };
                const render = () => {
                    const rows = dialog.querySelector('[data-items]'); rows.replaceChildren();
                    const items = preview?.items ?? [];
                    dialog.querySelector('[data-count]').textContent = items.length + ' destination profiles. Current list filters and page limits do not restrict this action.';
                    dialog.querySelector('[data-page]').textContent = 'Page ' + (page+1) + ' / ' + Math.max(1,Math.ceil(items.length/50));
                    rows.start = page*50+1;
                    for (const item of items.slice(page*50,(page+1)*50)) {
                        const row = document.createElement('li'), link = document.createElement('a'), value = document.createElement('pre');
                        link.href = uiBase + '/configuration?' + new URLSearchParams({tab:'profiles',profile:String(item.id)}); link.target = '_blank'; link.rel = 'noopener'; link.textContent = profileTitle(item) + ' (opens in a new tab)';
                        value.textContent = !item.override.valid ? 'Invalid saved override (will be replaced)' : item.override.present ? JSON.stringify(item.override.value,null,2) : 'Inherit'; row.append(link,value); rows.append(row);
                    }
                    controls();
                };
                const path = `/profile/${profileId}/settings/${encodeURIComponent(entry.key)}/copy`;
                const review = async () => {
                    if (pending || reading || applied || unknown) return;
                    preview = null; page = 0; confirm.checked = false; reading = true; const token = ++sequence; controller?.abort(); controller = new AbortController(); render(); status.textContent = 'Reading saved source and all destinations…';
                    dialog.querySelector('[data-source]').textContent = ''; dialog.querySelector('[data-value]').textContent = '';
                    try {
                        const result = await api(path + '/preview',{},'POST',controller.signal);
                        if (disposed || closed || token !== sequence) return;
                        if (result.setting !== entry.key || result.source?.id !== profileId || !result.source.override?.valid || typeof result.copy?.present !== 'boolean' || !Object.hasOwn(result.copy,'value') || !Array.isArray(result.items) || result.items.length > 1999 || !/^[0-9a-f]{64}$/.test(result.preview_digest)) throw new Error('The server returned an invalid copy review.');
                        const ids = new Set();
                        for (const item of result.items) {
                            if (!Number.isSafeInteger(item.id) || item.id < 1 || item.id === profileId || ids.has(item.id) || !item.override || typeof item.override.present !== 'boolean' || typeof item.override.valid !== 'boolean') throw new Error('The server returned invalid destination profiles.');
                            ids.add(item.id);
                        }
                        preview = result;
                        dialog.querySelector('[data-source]').textContent = 'Saved source: ' + profileTitle(result.source) + ' · ' + entry.key;
                        dialog.querySelector('[data-value]').textContent = result.copy.present ? 'Copy explicit value: ' + JSON.stringify(result.copy.value,null,2) : 'Copy inheritance: remove this override from every destination. Each profile then inherits normally.';
                        status.textContent = result.items.length ? 'Review every destination and confirm. Changes to the reviewed settings or profile set require a fresh review.' : 'There are no other profiles to copy to.';
                    } catch (error) { if (!disposed && !closed && token === sequence) status.textContent = error.message + ' No copy was attempted.'; }
                    finally { if (!disposed && !closed && token === sequence) { reading = false; render(); } }
                };
                confirm.addEventListener('change',controls);
                dialog.querySelector('[data-previous]').addEventListener('click',()=>{ if (!pending && !reading && page) { page--; render(); } });
                dialog.querySelector('[data-next]').addEventListener('click',()=>{ if (!pending && !reading && preview && (page+1)*50 < preview.items.length) { page++; render(); } });
                dialog.querySelector('[data-refresh]').addEventListener('click',review);
                dialog.querySelector('[data-apply]').addEventListener('click',async()=>{
                    if (pending || reading || applied || unknown || !preview?.items.length || !confirm.checked) return;
                    pending = busy = true; controls(); status.textContent = 'Copying the reviewed setting…';
                    try {
                        const result = await api(path,{preview_digest:preview.preview_digest},'POST');
                        if (disposed || closed) return;
                        if (result.setting !== entry.key || result.source_id !== profileId || result.destinations !== preview.items.length || !Number.isSafeInteger(result.changed) || result.changed < 0 || result.changed > result.destinations) throw new Error('The copy answer is incomplete.');
                        applied = true; status.textContent = 'Reviewed ' + result.destinations + ' destinations; ' + result.changed + ' changed. The source profile and your draft are kept.'; notice.textContent = status.textContent; notice.hidden = false;
                        dialog.querySelector('[data-close]').textContent = 'Close';
                    } catch (error) {
                        if (disposed || closed) return;
                        if (!error.status || error.status >= 500) {
                            unknown = uncertainCopy = true; status.textContent = 'Copy outcome unknown. Inspect destination profiles before copying again. Retries are blocked until reload.'; notice.textContent = status.textContent; notice.hidden = false;
                            for (const copy of container.querySelectorAll('[data-copy-setting]')) copy.disabled = true;
                        } else { preview = null; confirm.checked = false; status.textContent = error.message + ' No profiles were changed. Refresh the review before retrying.'; }
                    } finally { pending = busy = false; if (!disposed && !closed) controls(); }
                });
                container.append(dialog); dialog.showModal(); await review();
            });
        };
        // inheritedOf(key) is the next level a profile override hides ({value, source}: a kept NPC exception, Global or built-in), or null if unread.
        // ownSources are the effective sources that mean "this record's own value"; nextLevel names what a cleared row falls back to.
        // Adopts one raw key's saved state from a write answer, checked as wireSettings checks a single-key answer.
        const adoptPart = (part, result, state, global, profileId, ownSources, single) => {
            const updated = global
                ? (() => { const item = single ? result?.item : result?.items?.find?.((candidate) => candidate?.key === part.key);
                    return item ? {effective:item,override:{present:item.source === 'global',value:item.value,valid:true}} : null; })()
                : (() => { const matches = result?.settings?.filter?.((item) => item?.key === part.key); return matches?.length === 1 ? matches[0] : null; })();
            const effective = updated?.effective, override = updated?.override;
            const own = !global && ownSources.includes(effective?.source)
                && (effective.profile_id === profileId || (effective.source === 'npc_defaults' && (effective.profile_id ?? null) === null));
            if (!effective || effective.key !== part.key || !Object.hasOwn(effective,'value')
                || !['default','global',...(!global ? ['profile','npc_defaults'] : [])].includes(effective.source)
                || !override || override.present !== state.present || !Object.hasOwn(override,'value')
                || (state.present && (override.value !== state.value || effective.value !== state.value))
                || (!global && (override.valid !== true || !/^[a-f0-9]{64}$/.test(override.revision)
                    || (state.present && !own) || (!state.present && ownSources.includes(effective.source))))) {
                throw new Error('Invalid setting response. Reload to check the saved outcome.');
            }
            Object.assign(part,updated);
        };
        // Raw key → the state its paired row shows, so a Settings Preset reads the pair's draft per key.
        const pairDrafts = new Map();
        // One paired row. A choice, Reset or Inherit is an explicit change of both keys and saves them in one request
        // with each key's saved state or revision as its guard. A raw state staged by Import keeps the single-key
        // routes, writing only the keys it changed. Nothing is written until Save All.
        const wirePair = (entry, global, profileId, inheritedOf, {ownSources = ['profile'], nextLevel = 'Global or the built-in default', copy = true} = {}) => {
            const {pair, parts} = entry;
            const form = container.querySelector('#' + rowId(global,entry.key)).closest('form');
            const mode = form.elements.mode, control = form.elements.value, stateField = form.elements.pair_state;
            const find = (selector) => form.querySelector(selector);
            const tag = find('[data-tag]'), valueWrap = find('[data-value]'), inherited = find('[data-inherited]');
            const reset = find('[data-reset]'), inheritButton = find('[data-inherit]'), overrideButton = find('[data-override]');
            const note = find('[data-default-note]'), nextNote = find('[data-next-inherited]'), pairNote = find('[data-pair-note]');
            if (!global && copy) {
                const copyActions = document.createElement('details');
                const summary = document.createElement('summary');
                summary.textContent = 'Copy saved settings to all profiles';
                copyActions.append(summary);
                find('.setting-help').append(copyActions);
                for (const part of parts) bindSettingCopy(form,part,profileId,copyActions);
            }
            const unset = () => Object.fromEntries(parts.map((part) => [part.key,{present:false}]));
            const fromOption = (option) => Object.fromEntries(parts.map((part, index) => [part.key,{present:true,value:option[2][index]}]));
            const savedState = () => Object.fromEntries(parts.map((part) => [part.key,!part.override.present ? {present:false}
                : {present:true,value:part.override.valid === false ? part.effective?.value === true : part.override.value}]));
            const sameState = (a, b) => a.present === b.present && (!a.present || a.value === b.value);
            const savedPart = (part) => part.override.present && part.override.valid !== false ? {present:true,value:part.override.value} : part.override.present ? null : {present:false};
            // What an unset key falls back to: a Global row's built-in default, a profile row's next level (null when unread).
            const nextOf = (part) => global ? {value:part.default,source:'default'} : part.override.present ? inheritedOf(part.key) : part.effective;
            const valueIn = (state, part) => state[part.key].present ? state[part.key].value : nextOf(part)?.value;
            const choiceIn = (state) => pairChoice(pair,valueIn(state,parts[0]),valueIn(state,parts[1]));
            const describe = (state) => parts.map((part) => {
                const own = state[part.key];
                const value = own.present ? own.value : nextOf(part)?.value;
                const where = own.present ? (global ? 'saved' : 'set here') : global ? 'built-in default' : nextOf(part) ? 'inherited from ' + sourceLabel(nextOf(part).source) : 'inherited, not read';
                return settingLabel(part.key) + ' ' + (value === true ? 'On' : value === false ? 'Off' : display(part,value)) + ' (' + where + ')';
            }).join(', ');
            let state = savedState(), via = 'raw', retained = null, draft = null;
            const importedKeys = new Set();
            let reference = {state,via};
            control.replaceChildren(...pair.options.map(([value,text]) => new Option(text,value)));
            const paint = () => {
                control.value = choiceIn(state)[0];
                stateField.value = JSON.stringify(parts.map((part) => state[part.key]));
                mode.value = parts.some((part) => state[part.key].present) ? 'override' : 'inherit';
                paintNote();
            };
            // The Mixed note only; repainting the options on every input would undo a choice before it is staged.
            const paintNote = () => {
                const canonical = pairCanonical(pair,state);
                pairNote.hidden = canonical;
                pairNote.textContent = canonical ? '' : 'Mixed: ' + describe(state) + '. ' + choiceIn(state)[1] + ' applies. '
                    + (via === 'raw' && draft?.changed() ? 'Save All saves each setting on its own, as staged. ' : '')
                    + 'Choose an option to save both together.';
            };
            const stage = (next, how, remember = true) => {
                state = next;
                via = how;
                if (remember) reference = {state,via};
                paint();
                draft?.refresh();
            };
            control.addEventListener('change', () => {
                const choice = pair.options.find(([value]) => value === control.value);
                // Returning to the displayed loaded or imported choice restores its exact raw state.
                if (choice[0] === choiceIn(reference.state)[0]) stage(reference.state,reference.via,false);
                else stage(fromOption(choice),'pair',false);
            });
            const view = (pending) => {
                const override = mode.value === 'override';
                form.classList.toggle('is-override',override);
                tag.hidden = !override;
                for (const button of [reset,inheritButton,overrideButton]) if (button) button.disabled = pending;
                paintNote();
                if (global) { reset.hidden = !override; note.hidden = !override; return; }
                valueWrap.hidden = !override;
                inheritButton.hidden = !override;
                overrideButton.hidden = override;
                inherited.hidden = override;
                const next = parts.map(nextOf);
                const sources = [...new Set(next.map((item) => item && sourceLabel(item.source)))];
                const nextText = next.every(Boolean) ? pairChoice(pair,next[0].value,next[1].value)[1] + ' · ' + sources.join(' and ') : null;
                const savedSome = parts.some((part) => part.override.present);
                if (nextText && savedSome) inherited.textContent = 'After Save All: inherits ' + nextText;
                else if (nextText) inherited.textContent = 'Inherits ' + nextText;
                else inherited.textContent = `Will inherit from ${nextLevel} after Save All`;
                nextNote.hidden = !override;
                nextNote.textContent = nextText ? 'Inherited value: ' + nextText : `Inherited value: ${nextLevel} (not read).`;
                if (override || form.classList.contains('is-dirty')) form.dataset.listed = 'true';
            };
            if (global) {
                reset.addEventListener('click', () => { stage(unset(),'pair'); control.focus(); });
            } else {
                // Override starts from what this record saves, else from the choice it inherits now; Inherit clears both keys.
                overrideButton.addEventListener('click', () => {
                    if (retained) stage(retained.state,retained.via);
                    else if (parts.some((part) => part.override.present)) stage(savedState(),'raw');
                    else stage(fromOption(choiceIn(unset())),'pair');
                    retained = null;
                    control.focus();
                });
                inheritButton.addEventListener('click', () => {
                    retained = {state,via};
                    stage(unset(),'pair');
                    overrideButton.focus();
                });
            }
            // Import stages one raw key at a time, as on its own row; the other key keeps its draft.
            for (const part of parts) {
                find(`[data-pair-part="${part.key}"]`).chimSetDraft = (present, value) => {
                    retained = null;
                    importedKeys.add(part.key);
                    stage({...state,[part.key]:present ? {present:true,value} : {present:false}},'raw');
                };
                pairDrafts.set(part.key,() => state[part.key]);
            }
            const guard = (part) => global ? (part.override.present ? {present:true,value:part.override.value} : {present:false}) : part.override.revision;
            const path = global ? '/config' : `/profile/${profileId}/settings`;
            paint();
            draft = bind(form, async () => {
                const target = state;
                const changed = parts.filter((part) => {
                    const saved = savedPart(part);
                    return saved ? !sameState(saved,target[part.key]) : via === 'pair' || importedKeys.has(part.key);
                });
                if (!changed.length) return;
                if (via === 'pair' && pairCanonical(pair,target)) {
                    const changes = Object.fromEntries(parts.map((part) => [part.key,{...target[part.key],expected:guard(part)}]));
                    const result = await api(path,{changes});
                    if (disposed) return;
                    for (const part of parts) adoptPart(part,result,target[part.key],global,profileId,ownSources,false);
                } else {
                    let savedCount = 0;
                    try {
                        for (const part of changed) {
                            const own = target[part.key];
                            const result = await api(global ? '/config/' + encodeURIComponent(part.key) : `${path}/${encodeURIComponent(part.key)}`,
                                {present:own.present,value:own.present ? own.value : part.override.value,expected:global ? {present:part.override.present,value:part.override.value} : part.override.revision});
                            if (disposed) return;
                            adoptPart(part,result,own,global,profileId,ownSources,true);
                            savedCount++;
                        }
                    } catch (error) {
                        if (savedCount) error.settingsPartial = true;
                        throw error;
                    }
                }
                importedKeys.clear();
                retained = null;
                stage(savedState(),'raw');
            },false,view);
        };
        const wireSettings = (entries, global, profileId, inheritedOf = () => null, {ownSources = ['profile'], nextLevel = 'Global or the built-in default', copy = true, onSaved} = {}) => {
            for (const entry of entries) {
                if (entry.pair) { wirePair(entry,global,profileId,inheritedOf,{ownSources,nextLevel,copy}); continue; }
                const form = container.querySelector('#' + rowId(global,entry.key)).closest('form');
                const choices = rowChoices.get(rowId(global,entry.key)) ?? null;
                const byEmpty = inheritsByEmpty(entry,choices,global);
                const mode = form.elements.mode, control = form.elements.value;
                // A field-list row is focused at its first checkbox; ticking one rewrites the hidden value before the draft reads it.
                const fieldList = isFieldList(entry), ruleTable = isRuleTable(entry);
                const focusTarget = fieldList || ruleTable ? form.querySelector('[data-value-part]') : control;
                if (ruleTable) {
                    // Typed numbers go into the hidden value as they are; the server refuses one out of range on save.
                    const parts = [...form.querySelectorAll('[data-value-part]')];
                    const write = () => { control.value = JSON.stringify(rulesFromParts(parts)); };
                    for (const part of parts) { part.addEventListener('input',write); part.addEventListener('change',write); }
                }
                if (fieldList) {
                    const parts = [...form.querySelectorAll('[data-value-part]')];
                    const pick = () => {
                        const listed = parts.filter((part) => part.checked !== isSectionList(entry)).map((part) => part.value);
                        control.value = fieldListJson(entry,listed);
                        refreshSectionCards(form,entry,listed);
                    };
                    for (const part of parts) { part.addEventListener('input',pick); part.addEventListener('change',pick); }
                }
                // A slider edit makes the thumb's own value the draft. Unset or a saved off-track value stays as it is until then.
                const slider = sliderSettings[entry.key], sliderStored = slider ? form.elements.slider_stored : null;
                const sliderField = slider ? form.querySelector('[data-slider-number]') : null;
                if (slider) {
                    // Moving the slider writes its value into the field and clears any refused entry there.
                    const choose = () => {
                        sliderStored.value = '';
                        sliderField.value = control.value;
                        sliderField.removeAttribute('aria-invalid');
                    };
                    control.addEventListener('input',choose);
                    control.addEventListener('change',choose);
                    // Typing moves the thumb only for a whole number in range. Anything else, blank included, stays as typed
                    // (no clamping mid-entry), is flagged, and is refused at save; the thumb keeps its last valid place.
                    sliderField.addEventListener('input', () => {
                        sliderStored.value = '';
                        const typed = sliderTyped(slider,sliderField);
                        if (typed.error) sliderField.setAttribute('aria-invalid','true');
                        else { sliderField.removeAttribute('aria-invalid'); control.value = String(typed.number); }
                    });
                    // The browser fires no input event for a key toward an end the thumb already sits at, so that key still
                    // chooses the end explicitly (0 stays reachable); clicking the thumb of an unset slider chooses its value.
                    const commit = () => control.dispatchEvent(new Event('input',{bubbles:true}));
                    control.addEventListener('keydown', (event) => {
                        const chosen = sliderStored.value === '' && sliderField.getAttribute('aria-invalid') !== 'true';
                        if (control.disabled || chosen || event.altKey || event.ctrlKey || event.metaKey) return;
                        const position = Number(control.value);
                        const atMin = position <= slider.min && ['ArrowLeft','ArrowDown','PageDown','Home'].includes(event.key);
                        const atMax = position >= slider.max && ['ArrowRight','ArrowUp','PageUp','End'].includes(event.key);
                        if (atMin || atMax) { event.preventDefault(); commit(); }
                    });
                    control.addEventListener('click', () => { if (!control.disabled && sliderStored.value === 'unset') commit(); });
                }
                const find = (selector) => form.querySelector(selector);
                const tag = find('[data-tag]'), valueWrap = find('[data-value]'), inherited = find('[data-inherited]');
                const reset = find('[data-reset]'), inheritButton = find('[data-inherit]'), overrideButton = find('[data-override]');
                const note = find('[data-default-note]'), nextNote = find('[data-next-inherited]');
                // What the control shows while the row inherits: a global row's built-in default (or its empty route choice).
                const inheritedDisplay = () => byEmpty ? null : global ? entry.default : entry.effective.value;
                // Override starts from the saved override, else from the value the profile inherits now.
                const restoreValue = () => entry.override.present && entry.override.valid !== false ? entry.override.value
                    : byEmpty ? null : entry.effective.value;
                const view = (pending) => {
                    const override = mode.value === 'override';
                    if (slider) paintSlider(form,entry);
                    form.classList.toggle('is-override',override);
                    tag.hidden = !override;
                    for (const button of [reset,inheritButton,overrideButton]) if (button) button.disabled = pending;
                    if (global) { reset.hidden = !override; note.hidden = !override; return; }
                    valueWrap.hidden = !override;
                    inheritButton.hidden = !override;
                    overrideButton.hidden = override;
                    inherited.hidden = override;
                    // The next level is read from Global, so explicit false, 0 and blank show as saved there.
                    const next = entry.override.present ? inheritedOf(entry.key) : entry.effective;
                    const nextText = next ? display(entry,next.value,choices) + ' · ' + sourceLabel(next.source) : null;
                    // A saved override equal to what it hides stays stored (a later Global edit would not move it), so it says so.
                    const same = override && entry.override.present && entry.override.valid !== false && next
                        && !form.classList.contains('is-dirty') && JSON.stringify(entry.override.value) === JSON.stringify(next.value);
                    const sameWord = next?.source === 'global' ? 'Same as Global' : next?.source === 'default' ? 'Same as built-in' : 'Same as inherited';
                    tag.textContent = same ? sameWord : rowWords.tag;
                    tag.title = same ? `Saved on this profile with the value it would inherit. It stays pinned if ${next.source === 'global' ? 'Global' : 'that value'} changes; Use Global removes it.` : rowWords.tagTitle;
                    tag.classList.toggle('is-same',Boolean(same));
                    // A saved override the user chose to clear stays saved until Save All, so the row says so.
                    if (nextText && entry.override.present) inherited.textContent = 'After Save All: inherits ' + nextText;
                    else if (nextText) inherited.textContent = 'Inherits ' + nextText;
                    else inherited.textContent = ownSources.includes(entry.effective.source)
                        ? `Will inherit from ${nextLevel} after Save All`
                        : `Inherits ${display(entry,entry.effective.value)} · ${sourceLabel(entry.effective.source)}`;
                    nextNote.hidden = !override;
                    nextNote.textContent = nextText ? 'Inherited value: ' + nextText : `Inherited value: ${nextLevel} (not read).`;
                    // A row the user overrides or changes stays listed in the Overrides view until the page is left.
                    if (override || form.classList.contains('is-dirty')) form.dataset.listed = 'true';
                };
                let draft = null;
                // After Inherit the disabled control keeps the profile's unsaved value for the next Override.
                let retained = false;
                if (global) {
                    // Editing a global value sets it; a connector route's empty choice is the same as Reset.
                    const follow = (event) => {
                        if (event.target !== control && !((fieldList || ruleTable || slider) && event.target.hasAttribute?.('data-value-part'))) return;
                        mode.value = byEmpty && control.value === '' ? 'inherit' : 'override';
                    };
                    form.addEventListener('input',follow);
                    form.addEventListener('change',follow);
                    reset.addEventListener('click', () => {
                        mode.value = 'inherit';
                        setControl(form,entry,inheritedDisplay());
                        draft.refresh();
                        focusTarget.focus();
                    });
                    // Import fills the draft through the row, so checkboxes and empty routes keep their meaning.
                    form.chimSetDraft = (present, value) => {
                        mode.value = present ? 'override' : 'inherit';
                        setControl(form,entry,present ? value : inheritedDisplay());
                        draft.refresh();
                    };
                } else {
                    overrideButton.addEventListener('click', () => {
                        mode.value = 'override';
                        if (!retained) setControl(form,entry,restoreValue());
                        draft.refresh();
                        focusTarget.focus();
                    });
                    // Inherit clears only this profile's key; Global and other profiles are untouched.
                    inheritButton.addEventListener('click', () => {
                        mode.value = 'inherit';
                        retained = true;
                        draft.refresh();
                        overrideButton.focus();
                    });
                }
                draft = bind(form, async () => {
                    const present = mode.value === 'override';
                    let value = control.type === 'checkbox' ? control.checked : control.value;
                    // Confirm at save so an imported draft cannot bypass the warning.
                    if (global && entry.key === 'bgl.auto_drive.enabled' && present && value === true &&
                        !window.confirm('Enable Auto Drive?\n\nCHIM can move NPCs and interrupt AI packages, quests and other mods. NPCs may leave expected locations. Make a separate save before enabling this experimental feature.')) {
                        throw Object.assign(new Error('Auto Drive was not enabled.'), {status:400});
                    }
                    // A refused typed entry and an unchosen slider are refused like a blank number; a saved off-track value is sent
                    // back as saved, never clamped.
                    if (present && slider && sliderField.getAttribute('aria-invalid') === 'true') {
                        throw Object.assign(new Error(`${sliderTyped(slider,sliderField).error} Or choose ${global ? 'Reset' : rowWords.clear}.`), {status:400});
                    }
                    if (present && slider && sliderStored.value === 'unset') {
                        throw Object.assign(new Error(`Move the slider or type a value, or choose ${global ? 'Reset' : rowWords.clear}.`), {status:400});
                    }
                    if (present && slider && sliderStored.value !== '') value = sliderStored.value;
                    if (present && control.type !== 'checkbox' && ['boolean','integer','number','array','object'].includes(entry.json_schema.type)) {
                        try { value = JSON.parse(value); }
                        catch { throw Object.assign(new Error(blankNumbers[entry.key] && value === '' ? `Enter a number, or choose ${global ? 'Reset' : 'Inherit'}.` : 'Enter a valid value.'), {status:400}); }
                    }
                    // Language codes are stored trimmed and in ASCII upper case (ConfigManager), so they are sent that way.
                    const languageCode = present && entry.type === 'language_code' && typeof value === 'string';
                    if (languageCode) value = value.trim().replace(/[a-z]+/g, (letters) => letters.toUpperCase());
                    const result = await api(global ? '/config/' + encodeURIComponent(entry.key) : `/profile/${profileId}/settings/${encodeURIComponent(entry.key)}`, {present,value,expected:global ? {present:entry.override.present,value:entry.override.value} : entry.override.revision});
                    if (disposed) return;
                    // Match PHP trim() for the two name list types. All other values must come back as sent.
                    const expected = present && ['name_list','spell_name_list'].includes(entry.type) && Array.isArray(value)
                        ? value.map((item) => typeof item === 'string'
                            ? item.replace(/^[\x00\x09\x0a\x0b\x0d\x20]+|[\x00\x09\x0a\x0b\x0d\x20]+$/g,'')
                            : item)
                        // PHP stores an empty rule object as an empty list.
                        : present && isRuleTable(entry) && value && typeof value === 'object' && !Object.keys(value).length ? [] : value;
                    const matches = global ? [] : result?.settings?.filter?.((item) => item?.key === entry.key);
                    const updated = global
                        ? {effective:result?.item,override:{present:result?.item?.source === 'global',value:result?.item?.value}}
                        : matches?.length === 1 ? matches[0] : null;
                    const effective = updated?.effective, override = updated?.override;
                    // Adopt only the requested setting's complete saved state and guard.
                    // A profile row may inherit a kept NPC exception; its own saved value is one of ownSources for this record.
                    const own = !global && ownSources.includes(effective?.source)
                        && (effective.profile_id === profileId || (effective.source === 'npc_defaults' && (effective.profile_id ?? null) === null));
                    if (!effective || effective.key !== entry.key || !Object.hasOwn(effective,'value')
                        || !['default','global',...(!global ? ['profile','npc_defaults'] : [])].includes(effective.source)
                        || !override || override.present !== present || !Object.hasOwn(override,'value')
                        || (present && JSON.stringify(override.value) !== JSON.stringify(expected))
                        || (present && JSON.stringify(effective.value) !== JSON.stringify(expected))
                        || (!global && (override.valid !== true || !/^[a-f0-9]{64}$/.test(override.revision)
                            || (present && !own)
                            || (!present && ownSources.includes(effective.source))))) {
                        throw new Error('Invalid setting response. Reload to check the saved outcome.');
                    }
                    Object.assign(entry,updated);
                    // The row then shows the code as saved, so the normalized value is not left as a draft.
                    if (languageCode) setControl(form,entry,override.value);
                    // A saved Inherit starts the next Override from the now-inherited value.
                    if (!present) { retained = false; setControl(form,entry,byEmpty ? null : entry.effective.value); }
                    // A trimmed name list shows what was saved, so the row is clean again.
                    else if (expected !== value) setControl(form,entry,entry.override.value);
                    onSaved?.(entry);
                },entry.override.valid === false,view);
                if (!global && copy) bindSettingCopy(form,entry,profileId);
            }
        };
        // A collapsed card opens around a remaining draft or save error so it is not hidden; open cards stay as they are.
        const revealCards = (forms) => {
            for (const form of forms) {
                const card = form.closest('details.is-collapsible');
                if (card && !card.open) card.open = true;
            }
        };
        const saveAll = async () => {
            const summary = toolbar.querySelector('[data-save-status]') || {};
            if (busy || writes || drafts.some(draft => draft.saving())) {
                summary.textContent = 'Wait for the current save to finish.';
                return false;
            }
            if (uncertainDeletion) {
                summary.textContent = 'Deletion outcome unknown. Reload the profile list to check. Editing and deletion are paused; do not retry.';
                return false;
            }
            if (uncertainPreset) {
                summary.textContent = 'Preset apply outcome unknown. Reload Settings to check what was saved.';
                return false;
            }
            if (drafts.some(draft => draft.uncertain())) {
                summary.textContent = 'A save may have completed. Copy any unsaved values and reload to check what was saved.';
                return false;
            }
            busy = true;
            const pending = drafts.filter((draft) => draft.changed());
            let succeeded = 0;
            for (const draft of pending) {
                if (disposed || draft.uncertain()) break;
                if (await draft.write()) succeeded++;
                if (draft.uncertain()) break;
            }
            busy = false;
            profilePageControls();
            syncSaveAll();
            const firstUnsaved = pending.find(draft => draft.changed());
            if (!disposed) {
                revealCards(pending.filter(draft => draft.changed()).map(draft => draft.form));
                const movedCard = container.querySelector('[data-relocated]');
                if (movedCard && !movedCard.querySelector('.is-dirty')) movedCard.hidden = true;
            }
            if (!disposed && firstUnsaved) activate(firstUnsaved.form.closest('[data-category]')?.dataset.category
                || activeTab);
            if (!disposed) summary.textContent = succeeded === pending.length ? `${succeeded} changes saved.` : `${succeeded} of ${pending.length} changes saved. Unsaved drafts are still in the editor.`;
            return !dirty();
        };

        // Use real page navigation so history and legacy links resolve through the same routes.
        const navigate = (destination, trigger) => {
            if (!dirty()) {
                window.location.assign(destination);
                return;
            }
            const dialog = document.createElement('dialog');
            dialog.className = 'chim-settings transfer-dialog';
            dialog.setAttribute('aria-labelledby','settings-leave-title');
            dialog.innerHTML = '<h2 id="settings-leave-title">Leave these settings?</h2><p data-notice role="status"></p><div class="transfer-actions"><button type="button" data-cancel>Cancel</button><button type="button" data-discard>Discard</button><button type="button" class="btn-save" data-save>Save All</button></div>';
            const notice = dialog.querySelector('[data-notice]');
            const cancel = dialog.querySelector('[data-cancel]');
            const discard = dialog.querySelector('[data-discard]');
            const save = dialog.querySelector('[data-save]');
            const blocked = () => busy || writes || drafts.some(draft => draft.saving());
            const unknown = () => uncertainCreation || uncertainDeletion || uncertainCopy || uncertainPreset || drafts.some(draft => draft.uncertain());
            const update = () => {
                save.disabled = discard.disabled = Boolean(blocked() || unknown());
                notice.textContent = blocked() ? 'Wait for the current save to finish, then try again.'
                    : unknown() ? 'A write may have completed. Copy any unsaved values and reload this scope to inspect saved settings.'
                    : 'Save or discard your changes before switching.';
            };
            const leave = () => {
                allowDeparture = true;
                window.location.assign(destination);
            };
            cancel.addEventListener('click', () => dialog.close());
            discard.addEventListener('click', () => {
                discarded = true;
                leave();
            });
            save.addEventListener('click', async () => {
                save.disabled = discard.disabled = cancel.disabled = true;
                notice.textContent = 'Saving…';
                if (await saveAll()) {
                    // A restored copy of this page would hold stale revisions, so Back reloads it as after Discard.
                    discarded = true;
                    leave();
                    return;
                }
                cancel.disabled = false;
                update();
                if (!unknown()) notice.textContent = 'Some changes could not be saved. Cancel to review the remaining drafts.';
                cancel.focus();
            });
            dialog.addEventListener('cancel', (event) => { if (cancel.disabled) event.preventDefault(); });
            dialog.addEventListener('close', () => { dialog.remove(); trigger.focus(); }, {once:true});
            container.append(dialog);
            update();
            dialog.showModal();
            cancel.focus();
        };
        // Global categories are links of the shell's Settings menu and Settings bar (components/top-nav.twig, settings-nav.twig); a
        // profile's categories are a smaller tab row inside its editor.
        const sectionLinks = [...document.querySelectorAll('.chim-top-nav [data-settings-section], .chim-navigation [data-settings-section], .chim-settings-nav [data-settings-section]')]
            .filter((link) => Object.hasOwn(categories,link.dataset.settingsSection));
        let activeTab = null;
        const categoryTabs = (available, label = 'Profile setting categories') => `
            <div class="pf-tabs" role="tablist" aria-label="${escape(label)}">
                ${available.map(([key,label]) => `<button type="button" class="pf-tab" role="tab" id="tab-${key}" aria-controls="panel-${key}" data-tab="${key}">${label}</button>`).join('')}
            </div>`;
        const activate = (tab) => {
            if (!tab) return;
            activeTab = tab;
            for (const button of container.querySelectorAll('[data-tab]')) {
                const active = button.dataset.tab === tab;
                button.classList.toggle('is-active',active);
                button.setAttribute('aria-selected',String(active));
                button.tabIndex = active ? 0 : -1;
            }
            if (page === 'globals') for (const link of sectionLinks) {
                const active = link.dataset.settingsSection === tab;
                link.classList.toggle('active',active);
                if (active) link.setAttribute('aria-current','page');
                else link.removeAttribute('aria-current');
            }
            // A profile category has its own parameter, so settings_tab keeps the last global category.
            const url = new URL(window.location.href);
            url.searchParams.set(page === 'globals' ? 'settings_tab' : 'profile_tab',tab);
            window.history.replaceState(null,'',url);
            const categorySelector = page === 'globals' ? '[data-category]' : '[role="tabpanel"][data-category]';
            for (const row of container.querySelectorAll(categorySelector)) row.hidden = row.dataset.category !== tab;
        };
        // Kept NPC exceptions on the Global page. Each applicable value the protected record still stores
        // is shown under the Global row it overrides for NPCs whose own
        // settings and profile leave it unset, or in a Kept NPC exceptions card when this page has no row for it.
        // Use Global stages removing it; Copy to Global stages the Global row to the kept value and removes the
        // exception only after that Global value is saved, so those NPCs keep their value. Each removal is guarded by
        // the revision read here; nothing is written before Save All.
        const KEPT_UNREAD = new Set(['diary.latest_context.enabled','dialogue.private_thoughts.enabled']);
        const mountKept = (items, recordId, entries) => {
            if (recordId === null) return;
            const entryOf = new Map(entries.map((entry) => [entry.key,entry]));
            const orphanCards = new Map();
            for (const item of items) {
                if (!item?.override?.present || KEPT_UNREAD.has(item.key) || !editable(item) || !Object.hasOwn(item.override,'value')) continue;
                const entry = entryOf.get(item.key) ?? item;
                const invalid = item.override.valid === false;
                const globalRow = [...container.querySelectorAll('form[data-scope="global"]')].find((form) => !form.closest('[data-relocated]')
                    && (form.dataset.key === item.key || [...form.querySelectorAll('[data-pair-part]')].some((part) => part.dataset.pairPart === item.key)));
                const target = globalRow && (globalRow.dataset.key === item.key ? globalRow
                    : [...globalRow.querySelectorAll('[data-pair-part]')].find((part) => part.dataset.pairPart === item.key));
                const choices = rowChoices.get(rowId(true,item.key)) ?? null;
                // Text is quoted (and shortened) so it reads as the stored wording, not as part of the sentence.
                const quoted = (value) => '“' + (value.length > 80 ? value.slice(0,77) + '…' : value) + '”';
                const shown = invalid ? 'an invalid value' : typeof item.override.value === 'string' && item.override.value !== ''
                    ? quoted(item.override.value) : display(entry,item.override.value,choices,true);
                const id = 'kept-' + item.key.replace(/[^a-z0-9]+/gi,'-');
                const form = document.createElement('form');
                form.className = 'setting-kept';
                form.dataset.kept = item.key;
                form.setAttribute('aria-labelledby',id + '-text');
                const home = relocated[item.key];
                form.innerHTML = `<input type="hidden" name="mode" value="keep">`
                    + (globalRow ? '' : `<p class="setting-kept-label"><strong>${escape(settingLabel(item.key))}</strong>${home ? ` · edited on <a data-settings-destination href="${escape(uiBase)}/configuration?${escape(home[1].split('&prompt=')[0])}">${escape(home[0])}</a>` : ''}</p>`)
                    + `<p class="setting-kept-text" id="${id}-text" data-kept-text></p>`
                    + `<span class="setting-actions"><button type="button" class="setting-action" data-kept-clear>${invalid ? 'Remove invalid value' : 'Use Global'}</button>`
                    + (globalRow && !invalid ? `<button type="button" class="setting-action" data-kept-copy>Copy to Global</button>` : '')
                    + `<button type="button" class="setting-action" data-kept-keep hidden>Keep exception</button></span>`
                    + `<p class="setting-status" data-status role="status"></p>`;
                form.addEventListener('submit', (event) => event.preventDefault());
                if (globalRow) globalRow.after(form);
                else {
                    const tab = settingTab(entry);
                    let card = orphanCards.get(tab);
                    if (!card) {
                        card = document.createElement('section');
                        card.className = 'settings-group content-section kept-exceptions';
                        card.dataset.group = 'Kept NPC exceptions';
                        card.setAttribute('aria-labelledby','group-kept-' + tab);
                        card.innerHTML = `<h2 class="settings-group-title" id="group-kept-${tab}">Kept NPC exceptions</h2><div class="provider-grid"><p class="settings-note">Saved by an earlier version for NPCs without a profile value. They apply before Global until you choose Use Global and Save All.</p></div>`;
                        (container.querySelector(`.settings-panel[data-category="${tab}"]`) || container.querySelector('.settings-panel')).prepend(card);
                        orphanCards.set(tab,card);
                    }
                    card.querySelector('.provider-grid').append(form);
                }
                const mode = form.elements.mode, text = form.querySelector('[data-kept-text]');
                const clear = form.querySelector('[data-kept-clear]'), copy = form.querySelector('[data-kept-copy]'), keep = form.querySelector('[data-kept-keep]');
                const globalDraft = () => drafts.find((draft) => draft.form === globalRow);
                const savedGlobal = () => entryOf.get(item.key)?.override;
                let removed = false, draft = null;
                const stage = (next) => { mode.value = next; draft.refresh(); };
                clear.addEventListener('click', () => { stage('clear'); keep.focus(); });
                copy?.addEventListener('click', () => {
                    target.chimSetDraft?.(true,item.override.value);
                    stage('copy');
                    keep.focus();
                });
                keep.addEventListener('click', () => {
                    if (mode.value === 'copy' && globalDraft()?.changed()) {
                        // Undo the staged Global copy too, back to the row's saved state.
                        const saved = savedGlobal();
                        target.chimSetDraft?.(Boolean(saved?.present),saved?.value);
                    }
                    stage('keep');
                    clear.focus();
                });
                draft = bind(form,async () => {
                    if (mode.value === 'keep') return;
                    if (mode.value === 'copy') {
                        const saved = savedGlobal();
                        if (globalDraft()?.changed() || !saved?.present || JSON.stringify(saved.value) !== JSON.stringify(item.override.value)) {
                            throw Object.assign(new Error('Not removed: Global does not hold the kept value yet, so the exception is kept.'),{status:400});
                        }
                    }
                    const result = await api(`/profile/${recordId}/settings/${encodeURIComponent(item.key)}`,{present:false,value:item.override.value,expected:item.override.revision});
                    const matches = result?.settings?.filter?.((candidate) => candidate?.key === item.key);
                    if (matches?.length !== 1 || matches[0].override?.present !== false || typeof matches[0].override.revision !== 'string') {
                        throw new Error('Invalid setting response. Reload to check the saved outcome.');
                    }
                    item.override = matches[0].override;
                    removed = true;
                },false,(pending) => {
                    const staged = mode.value;
                    for (const button of [clear,copy,keep]) if (button) button.disabled = pending || removed;
                    clear.hidden = removed || staged !== 'keep';
                    if (copy) copy.hidden = removed || staged !== 'keep';
                    keep.hidden = removed || staged === 'keep';
                    form.classList.toggle('is-removed',removed);
                    form.classList.toggle('is-staged',!removed && staged !== 'keep');
                    if (removed) text.textContent = staged === 'copy' ? 'Kept exception removed. Global holds its value, so these NPCs keep it.'
                        : 'Kept exception removed. These NPCs now use Global.';
                    else if (staged === 'clear') text.textContent = invalid ? 'After Save All the invalid kept value is removed. Global already applies.'
                        : `After Save All the kept value (${shown}) is removed and NPCs without a profile value use Global.`;
                    else if (staged === 'copy') text.textContent = `After Save All Global becomes ${shown} for everyone, then the kept exception is removed, so these NPCs keep ${shown}.`;
                    else text.textContent = invalid ? 'Kept NPC exception: the stored value is invalid, so it is skipped and Global applies.'
                        : `Kept NPC exception: NPCs whose own settings and profile leave this unset use ${shown}, not Global.`;
                });
            }
        };
        async function showGlobal() {
            const token = ++generation;
            const connectorView = window.ChimSettingsConnectors;
            // Chat modes are records (chat-mode), edited in Models › Chat; a failed read shows a note there instead.
            const [catalog,data,chatModes] = await Promise.all([api(''),api('/config'),
                connectorView ? api('/chat-mode?' + new URLSearchParams({limit:'50'})).catch(() => null) : null]);
            if (disposed || token !== generation) return;
            // Connectors names ITT records from the server's vision choices when it sends them, else from the ITT
            // connector list, keeping only ID, label, model and driver; a failed read leaves saved values unnamed.
            const ittChoices = data.choices?.['vision.connector_id'];
            const ittList = connectorView && !Array.isArray(ittChoices) ? await api('/itt-connector?' + new URLSearchParams({limit:'500'})).catch(() => null) : null;
            if (disposed || token !== generation) return;
            const ittRows = Array.isArray(ittChoices) ? ittChoices : ittList?.items;
            const itt = Array.isArray(ittRows) ? {
                items:ittRows.filter((item) => Number.isSafeInteger(Number(item?.id)) && Number(item.id) > 0)
                    .map((item) => ({id:Number(item.id),label:typeof item.label === 'string' ? item.label : '',
                        ...(typeof item.model === 'string' ? {model:item.model} : {}),...(typeof item.driver === 'string' ? {driver:item.driver} : {})}))
                    .sort((a,b) => a.label.localeCompare(b.label) || a.id - b.id),
                total:Array.isArray(ittChoices) ? ittChoices.length : Number.isSafeInteger(ittList?.total) ? ittList.total : ittRows.length,
            } : null;
            // The protected record that held NPC Defaults: the values it still keeps. A kept value applies to NPCs whose
            // own settings and profile leave a setting unset, before Global, so each is shown on the Global row it
            // overrides. Nothing is copied or removed unless the user stages it and saves. The record's historical
            // prompt column is neither shown nor written here.
            const defaults = npcDefaultsId(data);
            let keptRead = null;
            let keptProblem = defaults.reported && defaults.id === null ? 'invalid' : null;
            if (defaults.id !== null) {
                try {
                    keptRead = await api(`/profile/${defaults.id}/settings`);
                    if (!Array.isArray(keptRead?.settings) || (Object.hasOwn(keptRead,'npc_defaults_profile_id') && keptRead.npc_defaults_profile_id !== defaults.id)
                        || keptRead.settings.some((item) => item?.override?.present && typeof item.override.revision !== 'string')) {
                        throw new Error('incomplete');
                    }
                } catch { keptRead = null; keptProblem = 'unread'; }
                if (disposed || token !== generation) return;
            }
            drafts = [];
            // Profile-only settings (the two named-profile consents) have no Global row; they are edited on profiles.
            const entries = catalog.entities.find((item) => item.name === 'config').settings.filter((entry) => entry.scopes?.includes('global')).map((entry) => {
                const effective = data.items.find((item) => item.key === entry.key);
                return {...entry,effective,override:{present:effective.source === 'global',value:effective.value,valid:true}};
            });
            const routing = data.llm_routing;
            summaryPath = '/config';
            // Player voice defaults are edited on the Player page only; every other setting has one row here.
            const visible = entries.filter((entry) => settingTab(entry) !== 'player' && editable(entry));
            const byKey = new Map(visible.map((entry) => [entry.key,entry]));
            // The legacy fallback keys stay listed so they never become ordinary rows; they have no row (unlistedSettings).
            const taskRoutes = [
                ['Default',['llm.background.default_connector_id']],
                // Size models: each is its own choice. Nothing is chosen for them automatically; Large stays empty until picked.
                ['Size',['llm.background.small_connector_id','llm.background.large_connector_id']],
                ['Characters & World',['llm.character_connector_id','llm.player_respeech_connector_id','llm.player_auto_chat_connector_id']],
                ['Director Mode',['director.enabled','llm.director_connector_id','director.auto.enabled','director.auto.chance','director.auto.min_gap_seconds','director.auto.max_per_hour','director.auto.max_judgements_per_hour','director.auto.quiet_seconds']],
            ];
            const taskKeys = taskRoutes.flatMap(([,keys]) => keys);
            const mode = byKey.get('llm.conversation_mode');
            // A fresh install marks its dialogue as Global-only (dialogue.connector.global_only, reported as
            // llm_routing.dialogue_global_only). The marker itself is never a row. Absent means false.
            const globalOnly = routing?.dialogue_global_only === true;
            const special = new Set(['llm.conversation_mode','dialogue.connector.global_only',...taskKeys]);
            const ordinary = withPairs(visible.filter((entry) => !special.has(entry.key) && !Object.hasOwn(relocated,entry.key)));
            // Inline narration: the NPC reply rows, then the Player speech rows, each under its own subheading, then the
            // links to the stage-direction prompts (mountInlinePrompts). A row the server adds to the group later follows.
            const inlineRows = ordinary.filter((entry) => settingGroup(entry) === 'Inline narration');
            const inlineListed = new Set(inlineNarrationGroups.flatMap(([,keys]) => keys));
            const inlineParts = [...inlineNarrationGroups.map(([title,keys]) => [title,keys.map((key) => inlineRows.find((entry) => entry.key === key)).filter(Boolean)]),
                ['Other',inlineRows.filter((entry) => !inlineListed.has(entry.key))]].filter(([,rows]) => rows.length);
            const inlineCard = inlineParts.length ? '<p class="settings-note narration-inline-note">Stage directions in NPC replies and in your own speech. A profile or NPC can still set its own NPC emote cleanup.</p>'
                + inlineParts.map(([title,rows]) => {
                    const id = 'narration-inline-' + title.toLowerCase().replace(/[^a-z0-9]+/g,'-');
                    return `<div class="narration-inline-group" role="group" data-inline-part="${escape(title)}" aria-labelledby="${id}">
                        <h3 class="provider-subsection-title narration-inline-subtitle" id="${id}">${escape(title)}</h3>
                        ${rows.map((entry) => renderRow(entry,choicesFor(entry,data.choices),'prompt-rechat',true)).join('')}</div>`;
                }).join('')
                + (inlineRows.some((entry) => entry.key === 'dialogue.inline_narration.mode') ? `<div class="narration-inline-prompts" data-inline-prompts>
                    <p class="settings-note narration-inline-prompt">The wording that asks NPCs for a stage direction is the
                    <a data-settings-destination data-inline-prompt="shared" href="${escape(uiBase)}/configuration?tab=prompts&amp;prompt=general_instructions_inline_narration">Inline narration instructions</a> prompt in Prompts Manager.</p>
                    <p class="settings-note narration-inline-prompt" data-inline-prompt-current hidden></p></div>` : '') : '';
            // Prompt wording keys get no Global row, hidden or not: Prompts Manager is their only editor.
            const moved = visible.filter((entry) => Object.hasOwn(relocated,entry.key) && !Object.hasOwn(promptWording,entry.key));
            // The pages the hidden rows belong to, each linked once, in the order first listed.
            const movedHomes = [...new Map(moved.map((entry) => [relocated[entry.key][0],relocated[entry.key]])).values()];
            const movedLinks = movedHomes.map(([name,link]) => `<a data-settings-destination href="${escape(uiBase)}/configuration?${escape(link.split('&prompt=')[0])}">${escape(name)}</a>`);
            const movedPages = movedLinks.length < 2 ? movedLinks.join('') : movedLinks.slice(0,-1).join(', ') + ' and ' + movedLinks[movedLinks.length - 1];
            const taskEntries = taskKeys.map((key) => byKey.get(key)).filter(Boolean);
            llmCatalog = Array.isArray(data.choices?.llm) ? data.choices.llm : [];
            const row = (entry, tab) => renderRow(entry,choicesFor(entry,data.choices),tab,true);
            // Without the Connectors view only the active chat mode is shown; chat modes are edited in that view.
            const chatCard = mode ? row(mode,'global-connectors') : '';
            // Background tasks use their category model; memory routes are read here only.
            const taskCard = '<p class="settings-note">Director Mode requires its own model.</p>'
                + taskRoutes.map(([heading,keys]) => !keys.some((key) => byKey.get(key)) ? '' : `<h3 class="provider-subsection-title">${escape(heading)}</h3>`
                    + (heading === 'Size' && !globalOnly ? '<p class="settings-note" data-size-note>Optional. Each size is set only when chosen.</p>' : '') + keys.map((key) => byKey.get(key) ? row(byKey.get(key),'global-connectors') : '').join('')).join('')
                + `<h3 class="provider-subsection-title">Memory</h3><p class="settings-note">Read only here. Memory connectors are set in their Overrides.</p>`
                + Object.entries(routing?.memory || {}).map(([label,item]) => readonlyRow(escape(label),`<span data-summary="${escape(label)}">${escape(statusText(item))}</span>`)).join('');
            // Decisions: the one global JEV selector and its switches, then the per-feature JEV overrides, collapsed.
            const decisionEntries = ordinary.filter((entry) => settingGroup(entry) === 'Decisions');
            const decisionMain = [DECISIONS_KEY,'decisions.enabled','decisions.confidence_floor','quest.dialogue_intent.enabled'];
            const decisionRank = (entry) => { const index = decisionMain.indexOf(entry.key); return index < 0 ? decisionMain.length : index; };
            const decisionOverrides = jevOverrideKeys.map((key) => decisionEntries.find((entry) => entry.key === key)).filter(Boolean);
            const decisionCard = decisionEntries.filter((entry) => !decisionOverrides.includes(entry)).sort((a,b) => decisionRank(a) - decisionRank(b))
                .map((entry) => row(entry,'global-connectors')).join('')
                + (decisionOverrides.length ? `<details class="is-collapsible settings-overrides" data-jev-overrides>
                    <summary class="provider-subsection-title">Overrides<span data-overrides-count></span></summary>
                    <div class="provider-grid">${decisionOverrides.map((entry) => row(entry,'global-connectors')).join('')}</div></details>` : '');
            // Connectors by type and workload (settings-connectors.js). Every row it places is a Global row rendered here
            // exactly once; Connectors rows it does not place follow in ordinary cards, so nothing is lost when the
            // server adds keys. Without that view the cards above are used unchanged.
            let connectorsHtml = null;
            if (connectorView) {
                const pool = new Map([mode,...taskEntries,...ordinary.filter((entry) => settingTab(entry) === 'global-connectors')]
                    .filter(Boolean).map((entry) => [entry.key,entry]));
                const used = new Set();
                const take = (key) => {
                    const entry = pool.get(key);
                    if (!entry || used.has(key)) return '';
                    used.add(key);
                    return row(entry,'global-connectors');
                };
                const eventSummaries = routing?.memory?.['Event summaries'];
                connectorsHtml = connectorView.layout({take,has:(key) => pool.has(key) || byKey.has(key),connectors:data.connectors,uiBase,ittRead:Boolean(itt),statusText,
                    memoryRows:eventSummaries ? readonlyRow('Event summaries',`<span data-summary="Event summaries">${escape(statusText(eventSummaries))}</span>`) : ''});
                const rest = [...pool.values()].filter((entry) => !used.has(entry.key));
                if (rest.length) connectorsHtml += groupCards(withPairs(rest),(entry) => row(entry,'global-connectors'),'global-global-connectors','global-connectors');
            }
            toolbar.innerHTML = '<span class="settings-status" data-save-status role="status"></span>'
                + '<button type="button" class="btn-save-green" data-save-all>Save All</button>';
            // Before the settings migration an NPC without a profile still reads the legacy fallback profile first.
            const legacyId = routing?.legacy_fallback_profile_id ?? null;
            const legacyNote = Number.isSafeInteger(legacyId) && legacyId > 0
                ? `<p class="settings-note settings-compat-note" data-legacy-fallback>${routing?.profile
                    ? `Until the settings migration is applied, NPCs without a profile use <a data-settings-destination href="${escape(uiBase)}/configuration?tab=profiles&amp;profile=${Number(legacyId)}">${cleanText(routing.profile.label) ? '“' + escape(cleanText(routing.profile.label)) + '”' : 'the default profile'}</a> first; Global applies to what it leaves unset.`
                    : 'The profile configured as the fallback for NPCs without a profile no longer exists, so those NPCs use Global.'}</p>` : '';
            const keptNote = keptProblem === 'unread'
                ? '<p role="alert" class="settings-compat-note" data-kept-unread>Kept NPC exceptions could not be read, so they are not shown. Reload Settings to check.</p>'
                : keptProblem === 'invalid' ? '<p role="alert" class="settings-compat-note" data-kept-unread>The server reported an invalid protected settings record, so kept NPC exceptions are not shown.</p>' : '';
            container.innerHTML = `
                <div class="settings-panels">
                    ${Object.entries(categories).map(([key,label]) => `
                        <div class="settings-panel" id="panel-${key}" data-category="${key}" role="region" aria-label="${escape(label)}">
                            ${key === 'global-connectors' && connectorsHtml !== null ? connectorsHtml
                                : groupCards(ordinary.filter((entry) => settingTab(entry) === key),(entry) => row(entry,key),'global-' + key,key,
                                key === 'global-connectors' ? {'Chat models':chatCard,'Task connectors':taskCard,...(decisionEntries.length ? {'Decisions':decisionCard} : {})}
                                : key === 'prompt-rechat' && inlineCard ? {'Inline narration':inlineCard} : {})}
                            ${key === 'prompt-rechat' ? legacyNote + keptNote : ''}
                            ${key === 'prompt-rechat' && moved.length ? `<section class="settings-group content-section" data-relocated hidden aria-labelledby="group-global-relocated">
                                <h2 class="settings-group-title" id="group-global-relocated">Settings edited on other pages</h2>
                                <div class="provider-grid"><p class="settings-note">Imported values for settings edited on the
                                ${movedPages} pages. Review them, then Save All.</p>
                                ${moved.map((entry) => row(entry,key)).join('')}</div></section>` : ''}
                        </div>`).join('')}
                </div>`;
            wireSettings(ordinary,true);
            wireSettings(moved,true);
            const movedCard = container.querySelector('[data-relocated]');
            for (const form of movedCard?.querySelectorAll('form[data-key]') ?? []) form.dataset.settingsHome = relocated[form.dataset.key][1];
            if (mode) wireSettings([mode],true);
            // The saved route's readiness sits with the row's description.
            for (const entry of taskEntries) {
                if (entry.key === 'director.enabled' || entry.key.startsWith('director.auto.')) continue;
                container.querySelector(`[data-key="${entry.key}"] .setting-help`).insertAdjacentHTML('afterbegin',
                    `<p class="setting-summary" data-summary="${entry.key}">${escape(statusText(routing?.background?.[entry.key]))}</p>`);
            }
            wireSettings(taskEntries,true);
            // Decision pickers show whether their value is a listed JEV connector.
            for (const form of container.querySelectorAll('form[data-key]')) {
                if (!form.querySelector('[data-jev-status]')) continue;
                jevState(form);
                form.addEventListener('change',() => jevState(form));
            }
            // Task connectors outside the Task connectors card show the route an empty choice falls back to.
            for (const key of [DECISIONS_KEY,'relationship.evaluation.connector_id','biography.generation.connector_id']) {
                if (key === DECISIONS_KEY && !routing?.background?.[key]) continue;
                container.querySelector(`[data-key="${key}"] .setting-help`)?.insertAdjacentHTML('afterbegin',
                    `<p class="setting-summary" data-summary="${key}">${escape(statusText(routing?.background?.[key]))}</p>`);
            }
            mountKept(keptRead?.settings ?? [],defaults.id,entries);
            // The Inline narration card keeps the fragment of the retired Narration card, so its old links land here.
            const inlineSection = container.querySelector('#panel-prompt-rechat > [data-group="Inline narration"]');
            if (inlineSection) {
                inlineSection.id = 'narration-inline';
                inlineSection.classList.add('narration-inline');
                inlineSection.querySelector('.settings-group-title')?.setAttribute('tabindex','-1');
            }
            mountInlinePrompts(token);
            bindCategoryTabs(Object.entries(categories));
            // Connectors: current values, mirrors and the typed picker over the rows wired above.
            disposeConnectors?.();
            disposeConnectors = null;
            if (connectorsHtml !== null) {
                const globalEntries = new Map(entries.map((entry) => [entry.key,entry]));
                // Chat modes list chat connectors only, as the chat fallback does.
                const chatChoices = choicesFor({key:'llm.dialogue_fallback_connector_id'},data.choices);
                const wired = connectorView.wire({container,entryOf:(key) => globalEntries.get(key),choices:data.choices,itt,zeroOff,settingLabel,settingTab,categories,activate,
                    jevChoices:(key) => rowChoices.get(rowId(true,key)) ?? null,chatModes:Array.isArray(chatModes?.items) ? chatModes.items : null,chatChoices,
                    api:(path, body, method) => api(path,body,method)});
                disposeConnectors = wired.dispose;
            }
            // Global rows hold their own value; a row shows "Global" once it is saved, otherwise the built-in default applies.
            const globalNote = (row) => row.elements?.namedItem('mode')?.value === 'override' ? 'Global value' : 'Built-in default';
            // A moved row is found under its own page and opens it there.
            mountFinder(container,findableRows((row) => relocated[row.dataset.key]?.[0] || categories[row.closest('[data-category]')?.dataset.category] || '',
                (row) => relocated[row.dataset.key] && movedCard?.hidden ? 'On the ' + relocated[row.dataset.key][0] + ' page' : globalNote(row))
                .map((item) => ({...item,go:() => {
                    const home = relocated[item.row.dataset.key];
                    if (home && movedCard?.hidden) { navigate(`${uiBase}/configuration?${home[1]}#${rowId(true,item.row.dataset.key)}`,document.getElementById('settings-find-input') || item.row); return; }
                    activate(item.row.closest('[data-category]').dataset.category); revealRow(item.row,item.control);
                }})));
        }
        // Global Inline narration card: the optional Narrator voice and NPC voice prompts, when the prompt catalog lists
        // them, beside the shared one, and which one the mode now chosen in the card uses (staged or saved). A failed or slow read leaves the
        // shared link alone; nothing here changes a setting.
        async function mountInlinePrompts(token) {
            const box = container.querySelector('[data-inline-prompts]');
            if (!box) return;
            const promptHref = (id) => `${uiBase}/configuration?tab=prompts&prompt=${encodeURIComponent(id)}`;
            const shared = 'general_instructions_inline_narration';
            const variants = [['narrator','general_instructions_inline_narration_narrator','Narrator voice'],
                ['npc','general_instructions_inline_narration_npc','NPC voice and Subtitles only']];
            let listed = null;
            if (apiRoot) {
                const controller = new AbortController();
                const timer = window.setTimeout(() => controller.abort(),8000);
                try {
                    const response = await fetch(`${apiRoot}/prompt-templates`,{cache:'no-store',credentials:'same-origin',headers:{Accept:'application/json'},signal:controller.signal});
                    const read = response.ok ? await response.json() : null;
                    if (Array.isArray(read?.templates)) listed = new Map(read.templates.filter((item) => typeof item?.id === 'string').map((item) => [item.id,item]));
                } catch { listed = null; } finally { window.clearTimeout(timer); }
            }
            if (disposed || token !== generation || !box.isConnected) return;
            // Without the mode prompts (an older server, or a failed read) the shared sentence stays as it is.
            const present = variants.filter(([,id]) => listed?.get(id)?.editable === true);
            if (!present.length) return;
            const link = (key,id,text) => `<a data-settings-destination${key ? ` data-inline-prompt="${key}"` : ''} href="${escape(promptHref(id))}">${escape(text)}</a>`;
            box.querySelector('p').innerHTML = `Stage-direction wording in Prompts Manager: the shared ${link('shared',shared,'Inline narration instructions')}, `
                + 'and optional wording for one mode: ' + present.map(([mode,id,label]) => link(mode,id,label)).join(' · ') + '.';
            const current = box.querySelector('[data-inline-prompt-current]');
            // An active Custom Prompt is known only to a request allowed to edit wording; otherwise this is null.
            const saved = (id) => {
                const override = listed.get(id)?.override;
                if (!override || override.writable !== true) return null;
                return override.state === 'active';
            };
            const modeForm = container.querySelector('form[data-key="dialogue.inline_narration.mode"]');
            const sync = () => {
                const control = modeForm?.elements?.namedItem('value');
                const value = control ? String(control.value) : '';
                const option = control?.selectedOptions?.[0]?.textContent?.trim() || '';
                for (const item of box.querySelectorAll('[data-applies]')) item.removeAttribute('data-applies');
                const variant = value === 'narrator' ? present.find(([mode]) => mode === 'narrator')
                    : ['npc','text_only'].includes(value) ? present.find(([mode]) => mode === 'npc') : null;
                if (!variant) {
                    current.textContent = value === 'disabled' ? 'With NPC stage directions off, none of these prompts is used.' : '';
                    current.hidden = value !== 'disabled';
                    return;
                }
                const [mode,id,label] = variant;
                const named = escape(option ? `${option} mode` : 'This mode');
                const own = saved(id);
                const sharedSaved = saved(shared);
                const active = own === true || (own === false && sharedSaved === false) ? mode
                    : own === false && sharedSaved === true ? 'shared' : null;
                if (active) box.querySelector(`[data-inline-prompt="${active}"]`)?.setAttribute('data-applies','');
                const modeLink = link('',id,label + ' prompt');
                current.innerHTML = own === true ? `${named} uses the Custom Prompt of the ${modeLink}.`
                    : active === 'shared' ? `${named} uses the shared Custom Prompt.`
                        : active === mode ? `${named} uses the default wording of the ${modeLink}.`
                            : `${named} uses its saved wording first, then saved shared wording, then the default wording of the ${modeLink}.`;
                current.hidden = false;
            };
            // Choosing, Reset and Save all pass through these events; read the control once they settle.
            for (const type of ['change','input','click']) modeForm?.addEventListener(type,() => window.setTimeout(sync,0));
            sync();
        }
        // Keep category keyboard navigation identical in both scopes.
        const bindCategoryTabs = (available) => {
            toolbar.querySelector('[data-save-all]')?.addEventListener('click',saveAll);
            // Plain clicks switch global categories in place, keeping drafts in every category; modifier clicks stay native.
            if (page === 'globals') for (const link of sectionLinks) link.addEventListener('click', (event) => {
                if (disposed || event.defaultPrevented || event.button !== 0 || event.altKey || event.ctrlKey || event.metaKey || event.shiftKey) return;
                event.preventDefault();
                activate(link.dataset.settingsSection);
            });
            for (const button of container.querySelectorAll('[data-tab]')) button.addEventListener('click',() => activate(button.dataset.tab));
            container.querySelector('[role=tablist]')?.addEventListener('keydown', (event) => {
                const buttons = [...container.querySelectorAll('[data-tab]')];
                const current = buttons.indexOf(event.target);
                if (current < 0 || !['ArrowLeft','ArrowRight','Home','End'].includes(event.key)) return;
                event.preventDefault();
                const next = event.key === 'Home' ? 0 : event.key === 'End' ? buttons.length - 1
                    : (current + (event.key === 'ArrowRight' ? 1 : -1) + buttons.length) % buttons.length;
                activate(buttons[next].dataset.tab);
                buttons[next].focus();
            });
            const query = new URLSearchParams(window.location.search);
            // Old row links may still point to Connectors for either of these switches.
            const questLink = page === 'globals' && ['quest.engine.enabled','quest.creation.enabled']
                .some((key) => window.location.hash === '#' + rowId(true,key));
            // A row link opens the category that holds the row.
            const linked = page === 'globals' && window.location.hash.length > 1 ? (() => {
                try { return document.getElementById(decodeURIComponent(window.location.hash.slice(1))); } catch { return null; }
            })() : null;
            const linkedTab = container.contains(linked) && !linked.closest('[data-relocated]') ? linked.closest('.settings-panel[data-category]')?.dataset.category : null;
            const requestedTabs = page === 'globals' ? [questLink ? 'world' : null,linkedTab] : [query.get('profile_tab')];
            const initialTab = [...requestedTabs,query.get('settings_tab')].find((tab) => available.some(([key]) => key === tab));
            activate(initialTab ?? available[0][0]);
            if (page !== 'globals') return;
            // A row link also shows its row: on load, and when the shell's search links to another row of this page.
            const revealLinked = () => {
                let control = null;
                try { control = document.getElementById(decodeURIComponent(window.location.hash.slice(1))); } catch { return; }
                const row = control?.closest('.setting-row');
                if (!row || !container.contains(row) || row.closest('[data-relocated]')) return;
                activate(row.closest('.settings-panel[data-category]')?.dataset.category);
                revealRow(row,control);
            };
            if (linkedTab) revealLinked();
            window.addEventListener('hashchange',revealLinked);
            disposeHashLinks = () => window.removeEventListener('hashchange',revealLinked);
        };
        // A named profile's categorised settings editor: category tabs, the saved differences, Add override (which lists
        // the settings that follow Global), the rows (renderRow and wireSettings) and Find a setting. `title` and `hint` are trusted HTML.
        const overridesSection = (title, hint) => `<section class="provider-card profile-global-overrides" aria-labelledby="profile-overrides-title"><div class="provider-head"><div class="provider-title"><div class="provider-icon" aria-hidden="true">🌐</div><h2 id="profile-overrides-title">${title}</h2></div></div>
            <small class="profile-overrides-hint">${hint}</small>
            ${categoryTabs(Object.entries(categories))}
            <div class="profile-override-filter"><button type="button" class="btn-secondary" data-show-inherited aria-pressed="false">+ Add override</button>
                <small class="hint" data-show-inherited-hint>Lists the settings that follow Global, so you can add an override.</small></div>
            ${Object.keys(categories).map((key) => `<div role="tabpanel" id="panel-${key}" aria-labelledby="tab-${key}" data-category="${key}"><div class="prof-ovr-list" data-overrides="${key}"></div><p class="prof-ovr-empty" data-overrides-empty hidden></p></div>`).join('')}
            </section>`;
        // Fills and wires the overridesSection on this page. sectionOf and noteOf describe the page's other findable rows.
        const mountOverrides = (rawEntries, profileId, inheritedOf, options, sectionOf = () => '', noteOf = () => '') => {
            const section = container.querySelector('.profile-global-overrides');
            // Paired switches share one row; the raw entries stay with presets and the profile's other readers.
            const entries = withPairs(rawEntries.filter(editable));
            for (const key of Object.keys(categories)) {
                const rows = entries.filter((entry) => settingTab(entry) === key);
                if (!rows.length) continue;
                // Each row inherits the next level until it sets its own value; NPC overrides stay in the NPC editor.
                section.querySelector('[data-overrides="' + key + '"]').innerHTML =
                    groupCards(rows,(entry) => renderRow(entry,null,key,false),'profile-' + key,key);
            }
            wireSettings(entries,false,profileId,inheritedOf,options);
            const inheritedToggle = section.querySelector('[data-show-inherited]');
            const inheritedHint = section.querySelector('[data-show-inherited-hint]');
            let showInherited = false;
            const syncInherited = () => {
                inheritedToggle.setAttribute('aria-pressed',String(showInherited));
                inheritedToggle.textContent = showInherited ? 'Show differences only' : '+ Add override';
                inheritedHint.textContent = showInherited ? 'Settings that follow Global are listed; choose Add override on one, then Save All.'
                    : 'Lists the settings that follow Global, so you can add an override.';
                for (const group of section.querySelectorAll('[data-overrides] .settings-group')) {
                    const forms = [...group.querySelectorAll('form[data-key]')];
                    for (const form of forms) form.hidden = !showInherited && form.dataset.listed !== 'true';
                    group.hidden = forms.every(form => form.hidden);
                }
                // A category whose rows are all hidden (or that has none) says so instead of showing an empty box.
                for (const panel of section.querySelectorAll('[role=tabpanel]')) {
                    const empty = panel.querySelector('[data-overrides-empty]');
                    const shown = [...panel.querySelectorAll('form[data-key]')].some(form => !form.hidden);
                    empty.hidden = shown;
                    empty.textContent = panel.querySelector('form[data-key]') ? rowWords.empty : 'No profile settings in this category.';
                }
            };
            inheritedToggle.addEventListener('click',() => { showInherited = !showInherited; syncInherited(); });
            syncInherited();
            // Finding a setting opens its category; an inherited row is listed and its set button focused.
            const listedRow = (row) => Boolean(row.dataset.key) && section.contains(row);
            mountFinder(section,findableRows(
                (row) => categories[row.closest('[role=tabpanel]')?.dataset.category] || sectionOf(row),
                (row) => listedRow(row) ? (row.elements.mode.value === 'override' ? rowWords.listed : 'Follows Global') : noteOf(row))
                .map((item) => ({...item,go:() => {
                    const panel = item.row.closest('[role=tabpanel]');
                    if (panel) activate(panel.dataset.category);
                    if (listedRow(item.row)) { item.row.dataset.listed = 'true'; syncInherited(); }
                    revealRow(item.row,item.control.disabled ? item.row.querySelector('[data-override]') : item.control);
                }})),section.querySelector('[role=tablist]'));
            bindCategoryTabs(Object.entries(categories));
        };
        // The protected record that held NPC Defaults: it keeps any kept NPC exceptions (and a historical prompt, left untouched).
        // GET /config reports its ID at the top level; llm_routing is accepted as a fallback. `id` is a positive ID or null; `reported` says whether the server named one at all.
        const npcDefaultsId = (config) => {
            const routing = config?.llm_routing;
            const top = Boolean(config) && Object.hasOwn(config,'npc_defaults_profile_id');
            const reported = top || Boolean(routing && typeof routing === 'object' && Object.hasOwn(routing,'npc_defaults_profile_id'));
            const value = top ? config.npc_defaults_profile_id : routing?.npc_defaults_profile_id;
            return {id:Number.isSafeInteger(value) && value > 0 && value <= 2147483647 ? value : null,reported,value};
        };
        async function showProfiles(id = null) {
            const token = ++generation;
            const pageQuery = new URLSearchParams(window.location.search);
            let search = pageQuery.get('profile_q') ?? '';
            const profileQuery = (offset, term) => new URLSearchParams({limit:'50',offset:String(offset),order:'id',q:term});
            const requestedOffset = pageQuery.get('profile_offset');
            let profileOffset = pageQuery.getAll('profile_offset').length === 1 && /^\d+$/.test(requestedOffset ?? '') && Number.isSafeInteger(Number(requestedOffset)) ? Math.floor(Number(requestedOffset) / 50) * 50 : 0;
            // Global values and the protected record's ID; a failed read leaves the inherited values unread.
            const configRead = api('/config').catch(() => null);
            let profiles = await api('/profile?' + profileQuery(profileOffset,search));
            if (profiles?.total > 0 && profileOffset >= profiles.total) {
                profileOffset = Math.floor((profiles.total - 1) / 50) * 50;
                if (disposed || token !== generation) return;
                profiles = await api('/profile?' + profileQuery(profileOffset,search));
            }
            const validPage = (value, offset) => value && Number.isSafeInteger(value.total) && value.total >= 0 && value.offset === offset && value.limit === 50 && Array.isArray(value.items)
                && value.items.length === Math.min(50,Math.max(0,value.total - offset)) && new Set(value.items.map(item=>item?.id)).size === value.items.length
                && value.items.every(item=>item && Number.isSafeInteger(item.id) && item.id > 0 && (item.label===null || typeof item.label==='string'));
            if (!validPage(profiles,profileOffset) || (profiles.total > 0 && profileOffset >= profiles.total)) throw new Error('The profile page changed or is incomplete. Reload Profiles to check.');
            if (profiles.total === 0) profileOffset = 0;
            const config = await configRead;
            if (disposed || token !== generation) return;
            // The protected record is not a named profile: its kept NPC exceptions are shown on Global Settings.
            const defaultsId = npcDefaultsId(config).id;
            const globalSettingsUrl = escape(uiBase) + '/configuration?tab=settings';
            const protectedPlaceholder = id !== null && id === defaultsId
                ? `<div class="connector-placeholder" role="note"><div class="connector-placeholder-title">Not a named profile</div><div>This record keeps any kept NPC exceptions. Review them in <a data-settings-destination href="${globalSettingsUrl}">Global Settings</a>.</div></div>` : '';
            selected = protectedPlaceholder ? null : id ?? profiles.items.find(item => item.id !== defaultsId)?.id ?? null;
            profileReadAt = Date.now();
            const [data, record, defaultsRead] = selected ? await Promise.all([
                api(`/profile/${selected}/settings`),
                api(`/profile/${selected}`).then(response => response.item),
                defaultsId ? api(`/profile/${defaultsId}/settings`).catch(() => null) : null,
            ]) : [null, null, null];
            if (selected) verifyProfile(record, selected);
            if (disposed || token !== generation) return;
            drafts = [];
            summaryPath = selected ? `/profile/${selected}/settings` : null;
            const legacyId = data?.default_profile_id ?? null;
            const pinnedName = legacyId ? 'Legacy fallback profile' : 'Default NPC';
            const coreDefaultNote = record?.id === legacyId
                ? 'NPCs without a profile use this profile until the settings migration is applied.'
                : 'NPCs without a profile use Global settings, and any kept NPC exception shown there.';
            // The order an NPC assigned to this profile resolves a setting in.
            const overridesHint = 'Only the settings this profile changes are saved here; everything else follows <a data-settings-destination href="'
                + escape(uiBase) + '/configuration?tab=settings">Global Settings</a>. An NPC’s own override on its NPC page still wins. Off, 0 and blank are saved differences too.';
            // Donor connector rows (core_profiles.php $connectorGroups): icon, title, description, select. Empty means inherit here.
            // Chat connectors are chosen per chat mode in Settings → Models (chat modes are Global), so a profile has no chat
            // slots; its Dialogue Fallback is not edited here and its saved value is left untouched.
            const connectorGroups = [
                ['Other Connectors','Voice and image services used by this profile.',[
                    ['tts_connector_id','TTS Connector','Voice synthesis connector used for spoken output.'],
                    ['itt_connector_id','ITT Connector','Image-to-text connector used for vision.']]],
                // Diaries use only this profile's own choice: empty is None (no diary connector), never Global or a fallback.
                // The choices are the LLM connectors the profile read lists for the Diary connector.
                ['Diary','Diaries written through this profile.',[
                    ['diary_connector_id','Diary Connector','Used for diaries of NPCs assigned this profile, and for Player diaries when this is the server’s default profile. None means no diary connector.',
                        {choices:'diary_connector_id',empty:'None',warning:'Changing this connector clears Auto Diary Wait consent for NPCs using this profile. You can grant it again on each NPC’s page. Player diaries may also need fresh consent.'}]]],
            ];
            const connectorCard = ([field,title,description,{choices = field,empty = 'Inherit',warning = ''} = {}]) => {
                const id = 'profile-connector-' + field.replaceAll('_','-');
                const describedBy = (warning ? id + '-warning ' : '') + id + '-status';
                return `<form class="setting-row connector-option-card" data-connector="${field}"><div class="setting-key"><span class="setting-icon" aria-hidden="true">${iconFor(field)}</span><label class="setting-label" for="${id}">${title}</label></div>`
                    + `<div class="setting-desc">${description}</div><div class="setting-control"><select id="${id}" name="value" aria-describedby="${describedBy}">${options(data.choices[choices] || [],record[field],empty)}</select></div>`
                    + (warning ? `<small class="hint" id="${id}-warning">⚠️ ${warning}</small>` : '')
                    + `<p class="setting-status" id="${id}-status" data-status role="status"></p></form>`;
            };
            container.innerHTML = `
                <div class="llm-layout">
                    <details class="llm-left profile-picker" open>
                        <summary>Profile: ${escape(record ? profileTitle(record) : 'Choose a profile')}</summary>
                        <div class="profile-picker-content">
                        <div class="sidebar-action-grid profile-tools" role="group" aria-label="Profile actions"><button type="button" class="btn-save" data-new-profile>New</button><button type="button" class="btn-primary" data-profile-rules>Assignment Rules</button></div>
                        <form data-profile-search class="profile-search list-filters"><label for="profile-search-input">Find a profile</label><div class="profile-search-row"><input type="search" id="profile-search-input" name="q" value="${escape(search)}" placeholder="Name"><button type="submit" class="btn-secondary">Search</button></div></form>
                        <div class="connector-card profile-slots"><h2 class="connector-title" title="Can be assigned to NPCs ingame with the Settings Wheel hotkey">Profile Slots</h2>${[1,2,3,4].map((slot) => `<div class="slot-row"><span class="slot-key">Slot ${slot}</span><span class="slot-val" data-profile-slot="${slot}">Loading…</span></div>`).join('')}</div>
                        <p data-profile-page role="status"></p><div class="conn-list" data-profile-list></div>
                        <nav class="profile-page-actions" aria-label="Profile pages"><button type="button" class="btn-secondary" data-profile-prev>Previous</button><button type="button" class="btn-secondary" data-profile-next>Next</button><button type="button" class="btn-secondary" data-profile-refresh>Refresh List</button></nav>
                        <a class="profile-generic-link" href="${escape(uiBase)}/entity/profile">Open existing editor</a>
                        </div>
                    </details>
                    <div class="llm-right">
                        ${record ? `<div class="profile-editor-toolbar"><div><div class="profile-editor-toolbar-label">Editing Profile</div><div class="profile-editor-toolbar-name">${escape(profileTitle(record))}</div></div><div class="settings-toolbar-actions" data-profile-toolbar></div></div><div data-profile-presets></div>
                        <section class="connector-card profile-core-card" aria-labelledby="group-profile-core"><h2 class="connector-title" id="group-profile-core">Profile Core</h2><div class="connector-subtitle">ⓘ Core identity and runtime options for this profile.</div>
                            <form data-core>
                                <div class="profile-core-grid">
                                <div class="setting-row profile-core-compact-field"><label class="setting-label" for="profile-core-label">Name</label><input type="text" id="profile-core-label" name="label" placeholder="Name" value="${escape(record.label)}"><small class="hint">Name shown when assigning this profile.</small></div>
                                <div class="setting-row profile-core-compact-field"><label class="setting-label" for="profile-core-slot" title="Can be assigned to NPCs ingame with the Settings Wheel hotkey">Slot</label><select id="profile-core-slot" name="slot"><option value="">—</option>${[1,2,3,4].map((slot) => `<option value="${slot}"${record.slot === slot ? ' selected' : ''}>${slot}</option>`).join('')}</select></div>
                                <div class="profile-default-card is-readonly" role="group" aria-label="${pinnedName}"><span class="profile-toggle-heading"><span>👤 ${pinnedName}</span><span class="profile-toggle-control"><span class="toggle-text">${record.id === legacyId ? 'On' : 'Off'}</span></span></span><span class="profile-toggle-description">${escape(coreDefaultNote)}</span></div>
                                </div>
                                <div class="setting-row profile-prompt-field"><label class="setting-label" for="profile-core-prompt">Profile Prompt</label>
                                    <label class="profile-prompt-unset"><input type="checkbox" name="prompt_unset" aria-describedby="profile-core-prompt-source"${record.prompt === null ? ' checked' : ''}> No prompt saved</label>
                                    <textarea id="profile-core-prompt" name="prompt" rows="4" aria-describedby="profile-core-prompt-source profile-core-status"${record.prompt === null ? ' disabled' : ''}>${escape(record.prompt)}</textarea>
                                    <small class="hint" id="profile-core-prompt-source" data-prompt-source></small><p class="setting-status" id="profile-core-status" data-status role="status"></p></div>
                            </form></section>
                        <section class="connector-card profile-connectors-card" aria-labelledby="group-profile-connectors"><h2 class="connector-title" id="group-profile-connectors">Connector Selection</h2><div class="connector-subtitle">ⓘ Choose connector assignments for each role. Saved with Save All.</div>
                            <div class="connector-selection-grid">${connectorGroups.map(([title,description,fields]) => `<section class="connector-group-card"><h3 class="connector-group-title">${title}</h3><div class="connector-group-subtitle">${description}</div><div class="connector-group-fields">${fields.map(connectorCard).join('')}</div></section>`).join('')}</div>
                            <h3 class="provider-subsection-title">Stored inactive connectors</h3><p class="settings-note">This selection is stored and inactive in native dialogue.</p>${[['llm_formatter_id','Formatter Connector']].map(([field,title]) => readonlyRow(title,record[field] == null ? 'Not selected' : escape((() => { const item = (data?.choices?.diary_connector_id || []).find((choice) => Number(choice.id) === Number(record[field])); return item ? connectorTitle(item) : 'Stored connector (not listed)'; })()),` data-inactive-profile-connector="${field}"`)).join('')}
                            <h3 class="provider-subsection-title">Effective connectors</h3>${Object.entries(data.connectors).map(([label,item]) => readonlyRow(escape(label),`<span data-summary="${escape(label)}">${escape(statusText(item))}</span>`)).join('')}</section>
                        ${overridesSection('Differences from Global',overridesHint)}` : protectedPlaceholder || '<div class="connector-placeholder"><div class="connector-placeholder-title">No profile selected</div><div>Create a profile to add overrides.</div></div>'}
                    </div>
                </div>`;
            const picker = container.querySelector('.profile-picker');
            picker.open = !record || !window.matchMedia('(max-width: 760px)').matches;
            // The page toolbar saves this profile's drafts; profile Import, Export and Clone stay with the sidebar actions.
            toolbar.innerHTML = '';
            if (record) {
                toolbar = container.querySelector('[data-profile-toolbar]');
                toolbar.innerHTML = '<span class="settings-status" data-save-status role="status"></span>'
                    + '<button type="button" class="btn-save" data-save-all>Save All</button>';
            }
            syncSaveAll();
            const list = container.querySelector('[data-profile-list]'), pageStatus = container.querySelector('[data-profile-page]');
            const previous = container.querySelector('[data-profile-prev]'), next = container.querySelector('[data-profile-next]'), reload = container.querySelector('[data-profile-refresh]');
            let listReading = false, listSequence = 0, slotSequence = 0;
            const current = () => !disposed && token === generation;
            const renderProfilePage = () => {
                list.innerHTML = profiles.items.map(item => {
                    const saved = item.id === selected && record ? {...item,...record} : item;
                    // The profile the Default NPC follows before the settings migration.
                    const flag = saved.id === legacyId ? '<span class="pf-flag">Legacy fallback</span>' : '';
                    // The donor's connector lines in its order (TTS, then ITT; chat modes are Global); an unset one inherits.
                    const lines = Object.entries({tts_connector_id:'TTS Connector',itt_connector_id:'ITT Connector'}).map(([field,label]) => {
                        const set = saved[field] !== null && saved[field] !== undefined;
                        const value = set ? escape((data?.choices[field] || []).find(choice => Number(choice.id) === Number(saved[field])) ? connectorTitle((data?.choices[field] || []).find(choice => Number(choice.id) === Number(saved[field]))) : 'Missing connector') : 'Inherit';
                        return `<div class="pf-line${set ? '' : ' is-inherit'}"><span class="pf-icon" aria-hidden="true">${iconFor(field)}</span><span class="pf-key">${label}</span><span class="pf-val">${value}</span></div>`;
                    }).join('');
                    // The protected record is not a named profile, so it is not listed; its prompt and exceptions are in Settings.
                    if (saved.id === defaultsId) return '';
                    return `<a class="conn-li${saved.id === selected ? ' active' : ''}"${saved.id === selected ? ' aria-current="page"' : ''} data-settings-destination href="${escape(uiBase)}/configuration?${escape(new URLSearchParams({tab:'profiles',profile:String(saved.id),profile_offset:String(profileOffset),profile_q:search}))}"><div class="head"><div class="title">${escape(profileTitle(saved))}</div>${flag ? `<div class="pf-badges"><div class="pf-badges-row">${flag}</div></div>` : ''}</div>${saved.slot ? `<div class="sub pf-id">Slot ${Number(saved.slot)}</div>` : ''}<div class="pf-lines">${lines}</div></a>`;
                }).join('') || '<p>No profiles.</p>';
                pageStatus.textContent = (profiles.total ? (profileOffset + 1) + '–' + (profileOffset + profiles.items.length) + ' of ' + profiles.total + ' profiles.' : 'No matching profiles.')
                    + (selected && !profiles.items.some(item=>item.id===selected) ? ' Editing ' + (record ? '“' + profileTitle(record) + '”' : 'a profile') + ' from another list page.' : '');
                try {
                    const destination = new URL(window.location.href);
                    destination.searchParams.set('profile_offset',String(profileOffset));
                    if (search) destination.searchParams.set('profile_q',search);
                    else destination.searchParams.delete('profile_q');
                    if (selected) destination.searchParams.set('profile',String(selected));
                    window.history.replaceState(window.history.state,'',destination);
                } catch { /* Record links still retain the page when history access is unavailable. */ }
            };
            profilePageControls = () => {
                const locked = listReading || busy || writes > 0 || uncertainDeletion || profileListFrozen || drafts.some(draft=>draft.saving());
                previous.disabled = locked || profileOffset === 0;
                next.disabled = locked || profileOffset + 50 >= profiles.total;
                reload.disabled = locked;
            };
            // Update only sidebar records, keeping every existing editor and draft binding intact.
            const readProfilePage = async (requested, updateSlots = false, term = search) => {
                if (!current() || listReading || uncertainDeletion || profileListFrozen) return;
                if (busy || writes || drafts.some(draft=>draft.saving())) { pageStatus.textContent = 'Wait for the current save before refreshing profiles.'; return; }
                const sequence = ++listSequence;
                listReading = true; profilePageControls(); pageStatus.textContent = 'Loading profiles…';
                try {
                    for (let attempt=0;attempt<2;attempt++) {
                        const result = await api('/profile?' + profileQuery(requested,term));
                        if (!current() || sequence !== listSequence || uncertainDeletion || profileListFrozen) return;
                        if (!validPage(result,requested)) throw new Error('The profile page changed or is incomplete. Refresh List to check.');
                        if (result.total > 0 && requested >= result.total) {
                            if (attempt) throw new Error('The profile list changed again. Refresh List to check.');
                            requested = Math.floor((result.total - 1) / 50) * 50;
                            continue;
                        }
                        profiles = result;
                        search = term;
                        profileOffset = result.total ? requested : 0;
                        renderProfilePage();
                        if (updateSlots) refreshSlots();
                        return;
                    }
                } catch (error) { if (current() && sequence === listSequence) pageStatus.textContent = 'Profile page not refreshed. ' + error.message + ' Your editor is kept.'; }
                finally { if (current() && sequence === listSequence) { listReading = false; profilePageControls(); } }
            };
            // Slot assignments cover the whole store, independently of the visible profile page.
            const refreshSlots = () => {
                const sequence = ++slotSequence;
                for (const slot of [1,2,3,4]) {
                    api('/profile?' + new URLSearchParams({limit:'1',order:'id','filter[slot]':String(slot)})).then(result => {
                        if (!current() || sequence !== slotSequence) return;
                        const first = result.items?.[0];
                        if (!Number.isSafeInteger(result.total) || result.total < 0 || !Array.isArray(result.items) || result.items.length !== Math.min(1,result.total)
                            || (first && (first.slot !== slot || !Number.isSafeInteger(first.id) || first.id < 1 || (first.label !== null && typeof first.label !== 'string')))) throw new Error('Invalid slot read.');
                        const cell = container.querySelector('[data-profile-slot="'+slot+'"]');
                        if (!first) { cell.textContent = '— Empty —'; return; }
                        const link = document.createElement('a');
                        link.href = uiBase + '/configuration?tab=profiles&profile=' + first.id;
                        link.dataset.settingsDestination = '';
                        link.textContent = profileTitle(first);
                        cell.replaceChildren(link, result.total > 1 ? ' (+' + (result.total - 1) + ' other profiles)' : '');
                    }).catch(() => { if (current() && sequence === slotSequence) container.querySelector('[data-profile-slot="'+slot+'"]').textContent = 'Could not load slot.'; });
                }
            };
            const searchForm = container.querySelector('[data-profile-search]');
            searchForm.addEventListener('submit', event => {
                event.preventDefault();
                readProfilePage(0,false,searchForm.elements.q.value.trim());
            });
            previous.addEventListener('click',()=>{if(profileOffset>0)readProfilePage(Math.max(0,profileOffset-50));});
            next.addEventListener('click',()=>{if(profileOffset+50<profiles.total)readProfilePage(profileOffset+50);});
            reload.addEventListener('click',()=>readProfilePage(profileOffset,true));
            renderProfilePage(); profilePageControls(); refreshSlots();
            let definitions = data?.settings ?? null;
            // Import needs the catalog; if it cannot be read, Import refuses files while New and Assignment Rules still work.
            if (!definitions) { try { definitions = (await api('')).entities.find((entry) => entry.name === 'config').settings; } catch { definitions = null; } }
            window.ChimSettingsTransfer.bind(container, {
                api,uiBase,page,record,definitions,isCurrent:current,
                mayCreate:() => {
                    if (!uncertainCreation && !uncertainDeletion && !busy && !writes) return true;
                    const status = container.querySelector('[data-transfer-status]');
                    status.textContent = uncertainCreation || uncertainDeletion
                        ? 'Reload to inspect the saved profile list before creating a profile.'
                        : 'Wait for the current write to finish.';
                    return false;
                },
                onUnknownCreation:() => { uncertainCreation = true; },
            });
            disposeRules?.();
            disposeRules = window.ChimProfileRules.bind(container.querySelector('[data-profile-rules]'),{apiBase,uiBase});
            const newButton = container.querySelector('[data-new-profile]');
            newButton.addEventListener('click',async () => {
                if (uncertainCreation || newButton.dataset.created || !mayLeave()) return;
                busy = true;
                newButton.disabled = true;
                const controls = [...container.querySelectorAll('input,select,textarea,button')].map((control) => [control,control.disabled]);
                for (const [control] of controls) control.disabled = true;
                const notice = container.querySelector('[data-transfer-status]');
                notice.textContent = 'Creating profile…';
                try {
                    const result = await api('/profile',{label:'New Profile'},'POST');
                    if (!Number.isSafeInteger(result.item?.id) || result.item.id < 1) throw new Error('Invalid creation response.');
                    if (disposed) return;
                    newButton.dataset.created = String(result.item.id);
                    profileListFrozen = true;
                    drafts = [];
                    busy = false;
                    const destination = uiBase + '/configuration?tab=profiles&profile=' + result.item.id;
                    notice.innerHTML = 'Profile created. <a href="' + escape(destination) + '">Open profile</a>';
                    try { window.location.assign(destination); } catch { /* The saved-profile link remains usable. */ }
                } catch (error) {
                    if (disposed) return;
                    uncertainCreation = !error.status || error.status >= 500;
                    notice.textContent = uncertainCreation
                        ? 'Creation outcome unknown. Check the profile list before creating another. This button will not retry.' : error.message;
                } finally {
                    busy = false;
                    if (!newButton.dataset.created) for (const [control,disabled] of controls) control.disabled = disabled;
                    if (!disposed) newButton.disabled = uncertainCreation || Boolean(newButton.dataset.created);
                    profilePageControls();
                }
            });
            if (!record) return;
            const deleteButton = document.createElement('button');
            deleteButton.type = 'button';
            deleteButton.textContent = 'Delete';
            deleteButton.className = 'btn-danger';
            container.querySelector('.sidebar-action-grid').append(deleteButton);
            deleteButton.addEventListener('click', () => {
                if (busy || writes || uncertainCreation || uncertainDeletion) return;
                const dialog = document.createElement('dialog');
                dialog.className = 'chim-settings transfer-dialog';
                dialog.setAttribute('aria-labelledby', 'chim-delete-title');
                dialog.innerHTML = '<form><h2 id="chim-delete-title">Delete Profile</h2><p data-question></p><p>Deletion cannot be undone. Profiles assigned to NPCs or rules, and the default profile, cannot be deleted.</p><p data-error role="alert"></p><div class="transfer-actions"><button type="button" data-cancel>Cancel</button><button type="submit" class="btn-danger">Delete Profile</button></div></form>';
                const savedName = container.querySelector('.profile-editor-toolbar-name').textContent;
                dialog.querySelector('[data-question]').textContent = `Permanently delete “${savedName}”?${drafts.some((draft) => draft.changed()) ? ' Unsaved edits to this profile will be discarded only if deletion succeeds.' : ''}`;
                const controls = [...container.querySelectorAll('input,select,textarea,button')].map((control) => [control,control.disabled]);
                const cancel = dialog.querySelector('[data-cancel]');
                const submit = dialog.querySelector('[type=submit]');
                let pending = false;
                let deleted = false;
                const close = () => { if (!pending) dialog.close(); };
                cancel.addEventListener('click', close);
                dialog.addEventListener('cancel', (event) => { event.preventDefault(); close(); });
                dialog.addEventListener('close', () => dialog.remove(), {once:true});
                dialog.querySelector('form').addEventListener('submit', async (event) => {
                    event.preventDefault();
                    if (pending || deleted || uncertainDeletion) return;
                    pending = busy = true;
                    cancel.disabled = submit.disabled = true;
                    for (const [control] of controls) control.disabled = true;
                    const notice = dialog.querySelector('[data-error]');
                    notice.textContent = 'Deleting…';
                    try {
                        const result = await api(`/profile/${selected}`,{},'DELETE');
                        if (result.deleted !== true) throw new Error('Invalid deletion response.');
                        if (disposed) return;
                        deleted = true;
                        profileListFrozen = true;
                        drafts = [];
                        busy = false;
                        const destination = uiBase + '/configuration?tab=profiles';
                        const status = container.querySelector('[data-transfer-status]');
                        status.innerHTML = 'Profile deleted. <a href="' + escape(destination) + '">Open Profiles</a>';
                        dialog.close();
                        try { window.location.assign(destination); } catch { /* The list link remains usable. */ }
                    } catch (error) {
                        if (disposed) return;
                        uncertainDeletion = !error.status || error.status >= 500;
                        notice.textContent = uncertainDeletion
                            ? 'Deletion outcome unknown. Reload the profile list to check. Editing and deletion are paused; do not retry.'
                            : error.message + ' Your draft is kept.';
                    } finally {
                        pending = busy = false;
                        if (!deleted && !uncertainDeletion) for (const [control,disabled] of controls) control.disabled = disabled;
                        cancel.disabled = false;
                        submit.disabled = deleted || uncertainDeletion;
                        profilePageControls();
                    }
                });
                container.append(dialog);
                dialog.showModal();
                cancel.focus();
            });
            const coreForm = container.querySelector('[data-core]');
            // The Profile Prompt keeps both stored forms: null (no prompt saved) and a string, even an empty one, which is
            // this profile's own saved prompt. Neither form is described as taking a prompt from anywhere else.
            const promptUnset = coreForm.elements.prompt_unset, promptText = coreForm.elements.prompt;
            const promptSource = coreForm.querySelector('[data-prompt-source]');
            const original = {label:record.label ?? '',prompt:record.prompt === null ? null : record.prompt ?? '',slot:record.slot === null ? '' : String(record.slot)};
            // The text set aside while no prompt is staged; unticking restores it, or an explicit empty prompt.
            let promptAside = original.prompt ?? '';
            const stagedPrompt = () => promptUnset.checked ? null : promptText.value;
            const promptMeaning = (value) => value === null ? 'no prompt'
                : value === '' ? 'an empty prompt'
                : 'this profile\'s own prompt';
            promptUnset.addEventListener('change',() => {
                if (promptUnset.checked) { promptAside = promptText.value; promptText.value = ''; }
                else promptText.value = promptAside;
            });
            bind(coreForm,async () => {
                const body = {};
                for (const field of ['label','slot']) {
                    const value = coreForm.elements[field].value;
                    if (value !== original[field]) body[field] = field === 'slot' ? (value === '' ? null : Number(value)) : value;
                }
                const prompt = stagedPrompt();
                if (prompt !== original.prompt) body.prompt = prompt;
                // These fields have no conditional-write API; untouched fields are omitted.
                const result = await api(`/profile/${selected}`,body);
                verifyProfile(result?.item,selected,body);
                for (const field of Object.keys(body)) original[field] = field === 'prompt' ? result.item.prompt : String(result.item[field] ?? '');
                const label = profileTitle(result.item);
                container.querySelector('.profile-editor-toolbar-name').textContent = label;
                picker.querySelector('summary').textContent = 'Profile: ' + label;
                const sidebarTitle = container.querySelector('.conn-li.active .title');
                if (sidebarTitle) sidebarTitle.textContent = profileTitle(result.item);
                Object.assign(record,result.item);
                if (Object.hasOwn(body,'label') || Object.hasOwn(body,'slot')) refreshSlots();
            },false,(pending) => {
                // With no prompt saved there is no text to edit; the state line shows the saved and staged meaning.
                promptText.disabled = pending || promptUnset.checked;
                const staged = stagedPrompt();
                promptSource.textContent = `Saved: ${promptMeaning(original.prompt)}.`
                    + (staged === original.prompt ? '' : ` Unsaved: ${promptMeaning(staged)} after Save All.`);
            });
            for (const form of container.querySelectorAll('[data-connector]')) {
                const field = form.dataset.connector;
                bind(form,async () => {
                    const chosen = form.elements.value.value === '' ? null : Number(form.elements.value.value);
                    const body = {[field]:chosen};
                    const result = await api(`/profile/${selected}`,body);
                    verifyProfile(result?.item,selected,{[field]:chosen});
                    Object.assign(record,result.item);
                });
            }
            const overrides = data.settings.filter(entry => entry.override && editable(entry));
            // The level a cleared override falls back to: a kept NPC exception when the protected record still stores one,
            // else Global or the built-in default. While that record exists but could not be read, the row says the value was not read.
            const globalByKey = new Map((Array.isArray(config?.items) ? config.items : []).map(entry => [entry.key, entry]));
            const defaultsByKey = new Map((Array.isArray(defaultsRead?.settings) ? defaultsRead.settings : []).map(entry => [entry?.key, entry]));
            const inheritedOf = (key) => {
                // A named profile never inherits the Latest Diary opt-in: cleared, it is off (the built-in default).
                // Private NPC Thoughts skips the kept NPC Defaults record too: cleared, the profile follows Global.
                if (key === 'diary.latest_context.enabled' || key === 'dialogue.private_thoughts.enabled') return globalByKey.get(key) ?? null;
                if (defaultsId && !Array.isArray(defaultsRead?.settings)) return null;
                const own = defaultsByKey.get(key)?.override;
                if (own?.present && own.valid !== false && Object.hasOwn(own,'value')) return {value:own.value,source:'npc_defaults'};
                return globalByKey.get(key) ?? null;
            };
            // Prompt wording settings are edited in the Prompts Manager; presets below still receive every override.
            mountOverrides(overrides.filter((entry) => !Object.hasOwn(promptWording,entry.key)),selected,inheritedOf,{nextLevel:'Global or the built-in default'},
                (row) => row.closest('.profile-core-card') ? 'Profile Core' : row.closest('.profile-connectors-card') ? 'Connector Selection' : '',
                (row) => row.dataset.connector ? 'Connector selection' : 'Profile core');
            // Named presets of the saved profile settings, below the editor toolbar as on the original page.
            disposePresets?.();
            disposePresets = window.ChimProfilePresets?.bind(container.querySelector('[data-profile-presets]'), {
                api,uiBase,profile:record,entries:overrides,isCurrent:current,
                blocked:() => busy || writes > 0 || uncertainCreation || uncertainDeletion || uncertainCopy || uncertainPreset || drafts.some(draft => draft.saving() || draft.uncertain()),
                // Save as new and Overwrite read saved settings, so only setting drafts matter to them.
                unsavedSettings:() => drafts.some(draft => draft.form.matches('[data-key]') && draft.changed()),
                // Apply reloads the profile, so every draft it would discard is described and fingerprinted.
                unsavedEdits:() => {
                    const changed = drafts.filter(draft => draft.changed());
                    if (!changed.length) return null;
                    const area = draft => draft.form.matches('[data-core]') ? 'name, slot or prompt'
                        : draft.form.matches('[data-connector]') ? 'connector selections' : 'profile settings';
                    return {count:changed.length,areas:[...new Set(changed.map(area))],
                        fingerprint:JSON.stringify(changed.map(draft => [drafts.indexOf(draft),draft.snapshot()]))};
                },
                // An apply in flight is a guarded editor write: saves, switches and departures wait for it.
                writing:(state) => { busy = state; profilePageControls(); },
                onUnknownApply:() => { uncertainPreset = true; },
                onApplied:() => { try { window.sessionStorage.setItem(appliedKey(record.id),String(Date.now())); } catch { /* Back may then show a cached copy. */ } },
                // An applied preset is saved; reloading shows it. Apply rechecked drafts before calling this.
                reload:(destination) => { allowDeparture = true; discarded = true; window.location.assign(destination); },
            }) ?? null;
        }
        const showError = (error) => {if (!disposed) {const notice = document.createElement('p');notice.setAttribute('role','alert');notice.textContent = error.message;container.prepend(notice);}};
        container.innerHTML = '<p role="status">Loading settings…</p>';
        const initialQuery = new URLSearchParams(window.location.search);
        const requestedProfile = Number(initialQuery.get('profile'));
        const profileId = /^[1-9][0-9]{0,9}$/.test(initialQuery.get('profile') ?? '') && requestedProfile <= 2147483647 ? requestedProfile : null;
        try {
            if (page === 'profiles') await showProfiles(profileId);
            else await showGlobal();
        } catch (error) {
            showError(error);
        }
        // A clean page of a profile changed by a later Apply in this tab; pages with drafts keep them.
        const stale = () => {
            if (dirty() || page !== 'profiles' || !selected) return false;
            try { return Number(window.sessionStorage.getItem(appliedKey(selected)) || 0) > profileReadAt; } catch { return false; }
        };
        return {navigate,discarded:() => discarded,stale,dispose:() => {disposeRules?.();disposePresets?.();disposeConnectors?.();disposeHashLinks?.();disposed = true;generation++;copyDialog?.retire();window.removeEventListener('beforeunload',beforeUnload);}};
    }
    // The shell's search (settings-search.js) names each setting as this page does and links to its row.
    const catalog = {categories,groupTitles,relocated,editable,settingPairs,settingTab,settingGroup,settingLabel,descriptionOf,rowId};
    return {mount,catalog};
})();
