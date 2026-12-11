/** Edits registration profile rules without reassigning existing NPCs. */
window.ChimProfileRules = (() => {
    'use strict';
    const fields = ['label','enabled','priority','profile_id','race','gender','actor_class','plugin','local_formid','faction'];
    const escape = value => String(value ?? '').replace(/[&<>"']/g,c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));

    // Keep rule drafts and recovery separate from the profile editor beneath the modal.
    function bind(button,{apiBase,uiBase}) {
        let dialog = null;
        let dirty = false;
        let pending = false;
        let uncertain = false;
        let deleted = null;
        let disposed = false;
        const api = async (path,body = null,method = 'PATCH') => {
            const response = await fetch(apiBase + path,{cache:'no-store',headers:{Accept:'application/json',...(body ? {'Content-Type':'application/json'} : {})},...(body || method === 'DELETE' ? {method,...(body ? {body:JSON.stringify(body)} : {})} : {})});
            const data = response.status === 204 ? {} : await response.json();
            if (!response.ok) throw Object.assign(new Error(data.error || 'The rule operation could not be completed.'),{status:response.status});
            return data;
        };
        const beforeUnload = event => { if (dirty || pending || uncertain || deleted) event.preventDefault(); };
        window.addEventListener('beforeunload',beforeUnload);
        const mayLeave = () => {
            if (pending) { window.alert('Wait for the rule operation to finish.'); return false; }
            if (uncertain) return window.confirm('The last operation has an unknown outcome. Copy your draft and check the saved rule in another tab before closing. Close this dialog?');
            if (deleted) return window.confirm('Leaving this rule discards its deleted-rule recovery. Continue anyway?');
            return !dirty || window.confirm('Discard unsaved rule changes?');
        };
        const close = () => {
            if (!mayLeave()) return;
            dialog.close();
            dialog.remove();
            dialog = null;
            dirty = uncertain = false;
            deleted = null;
            button.focus();
        };
        button.addEventListener('click',async () => {
            if (disposed) return;
            if (dialog) { dialog.focus(); return; }
            dialog = document.createElement('dialog');
            dialog.className = 'chim-settings profile-rules-dialog';
            dialog.setAttribute('aria-labelledby','profile-rules-heading');
            dialog.innerHTML = `<header class="rules-header"><h2 id="profile-rules-heading">Profile Rules</h2><button type="button" data-close>Close</button></header><p>Rules choose profiles only when NPCs first register. Existing NPCs keep their profiles.</p><p>All filled conditions must match. Text matches are exact, ignoring case and surrounding spaces. Highest priority wins, then lowest rule ID. Saving does not check for concurrent edits. Deletion is refused if the saved rule has changed.</p><div class="rules-layout"><section><button type="button" data-new>+ New Rule</button><nav class="rules-actions" aria-label="Rule pages"><button type="button" data-rules-prev disabled>Previous</button><button type="button" data-rules-next disabled>Next</button><button type="button" data-rules-refresh disabled>Refresh List</button></nav><p data-rules-page role="status">Loading rules…</p><div data-rules-list></div></section><section data-rule-editor></section></div><p><a href="${escape(uiBase)}/entity/npc-profile-rule" target="_blank" rel="noopener">Open existing rule editor in another tab</a></p><p class="hint">Regex, multiple alternatives in one field, name matches and metadata actions from older rules are not supported by CHIM 4 registration rules.</p>`;
            document.body.append(dialog);
            const instance = dialog;
            const current = () => !disposed && dialog === instance;
            let readSequence = 0;
            dialog.querySelector('[data-new]').disabled = true;
            dialog.querySelector('[data-close]').addEventListener('click',close);
            dialog.addEventListener('cancel',event => { event.preventDefault(); close(); });
            dialog.showModal();
            const list = dialog.querySelector('[data-rules-list]');
            const editor = dialog.querySelector('[data-rule-editor]');
            let profileControls = () => {};
            let offset = 0, total = 0, listSequence = 0, listReading = false;
            const previous = dialog.querySelector('[data-rules-prev]'), next = dialog.querySelector('[data-rules-next]');
            const refreshButton = dialog.querySelector('[data-rules-refresh]'), pageStatus = dialog.querySelector('[data-rules-page]');
            // List navigation never replaces the editor's draft or deleted-rule recovery.
            const listControls = () => {
                previous.disabled = pending || listReading || offset === 0;
                next.disabled = pending || listReading || offset + 50 >= total;
                refreshButton.disabled = pending || listReading;
                list.querySelectorAll('[data-rule]').forEach(entry => { entry.disabled = pending || listReading; });
                profileControls();
            };
            const refresh = async (requestedOffset = offset, repositioned = false) => {
                if (!current()) return;
                const sequence = ++listSequence;
                listReading = true;
                listControls();
                pageStatus.textContent = 'Loading rule page…';
                let rules;
                try {
                    rules = await api('/npc-profile-rule?' + new URLSearchParams({limit:'50',offset:String(requestedOffset),order:'-priority'}));
                    if (!current() || sequence !== listSequence) return;
                    if (!Number.isSafeInteger(rules.total) || rules.total < 0 || rules.offset !== requestedOffset || rules.limit !== 50 || !Array.isArray(rules.items) || rules.items.length > 50) throw new Error('The rule page could not be verified.');
                    if (rules.total > 0 && requestedOffset >= rules.total) {
                        if (repositioned) throw new Error('The rule list changed. Refresh List to reload it.');
                        return await refresh(Math.floor((rules.total - 1) / 50) * 50,true);
                    }
                    if (rules.items.length !== Math.min(50,Math.max(0,rules.total - requestedOffset))
                        || !rules.items.every(rule => rule && Number.isSafeInteger(rule.id) && rule.id > 0 && typeof rule.label === 'string' && typeof rule.enabled === 'boolean' && Number.isInteger(rule.priority))
                        || new Set(rules.items.map(rule => rule.id)).size !== rules.items.length) throw new Error('The rule list changed or returned an incomplete page. Refresh List to reload it.');
                    offset = rules.total === 0 ? 0 : requestedOffset;
                    total = rules.total;
                } catch (error) {
                    if (current() && sequence === listSequence) pageStatus.textContent = 'Rule page not refreshed. ' + error.message + ' The open editor is unchanged.';
                    return;
                } finally {
                    if (current() && sequence === listSequence) { listReading = false; listControls(); }
                }
                if (!current() || sequence !== listSequence) return;
                pageStatus.textContent = total ? (offset + 1) + '–' + (offset + rules.items.length) + ' of ' + total + ' rules · priority descending, then ID ascending' : 'No profile rules.';
                list.innerHTML = rules.items.map(rule => `<button type="button" data-rule="${rule.id}">${escape(rule.label)} #${rule.id} · ${rule.enabled ? 'On' : 'Off'} · Priority ${rule.priority}</button>`).join('') || '<p>No profile rules.</p>';
                listControls();
                list.querySelectorAll('[data-rule]').forEach(entry => entry.addEventListener('click',async () => {
                    if (!current() || listReading || !mayLeave()) return;
                    const sequence = ++readSequence;
                    editor.textContent = 'Loading rule…';
                    try {
                        const result = await api('/npc-profile-rule/' + Number(entry.dataset.rule));
                        if (current() && sequence === readSequence) show(result.item);
                    } catch (error) { if (current() && sequence === readSequence) editor.textContent = error.message; }
                }));
            };
            previous.addEventListener('click',() => { if (!pending && !listReading && offset > 0) refresh(Math.max(0,offset - 50)); });
            next.addEventListener('click',() => { if (!pending && !listReading && offset + 50 < total) refresh(offset + 50); });
            refreshButton.addEventListener('click',() => { if (!pending && !listReading) refresh(); });

            // Use only supported author fields, preserving untouched values and server-generated IDs.
            const show = (record = null) => {
                readSequence++;
                dirty = uncertain = false;
                deleted = null;
                let saved = record;
                const baseline = record || {label:'',enabled:true,priority:0,profile_id:null,race:null,gender:null,actor_class:null,plugin:null,local_formid:null,faction:null};
                const profileOptions = baseline.profile_id === null ? '' : `<option selected value="${baseline.profile_id}">Selected profile (not on this page)</option>`;
                editor.innerHTML = `<h3>${saved ? 'Edit Rule #' + saved.id : 'New Rule'}</h3><form data-rule-form><p role="status"></p><label>Name<input name="label" required maxlength="100" value="${escape(baseline.label)}"></label><div class="rules-fields"><label>Enabled<select name="enabled"><option value="true">On</option><option value="false"${!baseline.enabled ? ' selected' : ''}>Off</option></select></label><label>Priority<input type="number" step="1" min="-2147483648" max="2147483647" name="priority" required value="${baseline.priority}"></label><label>Profile<select name="profile_id" required><option value="">Choose profile</option>${profileOptions}</select></label><label>Race<input name="race" maxlength="128" placeholder="NordRace" value="${escape(baseline.race)}"></label><label>Gender<select name="gender"><option value="">Any</option>${['female','male'].map(gender => `<option${baseline.gender === gender ? ' selected' : ''}>${gender}</option>`).join('')}</select></label><label>Class<input name="actor_class" maxlength="128" value="${escape(baseline.actor_class)}"></label><label>Base or template plugin<input name="plugin" maxlength="255" placeholder="Skyrim.esm" value="${escape(baseline.plugin)}"></label><label>Local FormID<input name="local_formid" maxlength="8" value="${escape(baseline.local_formid)}"></label><label>Faction<input name="faction" maxlength="255" list="rule-factions" placeholder="Name, or Skyrim.esm|0001BCC0" value="${escape(baseline.faction)}"><datalist id="rule-factions" data-rule-factions></datalist></label></div><nav class="rules-actions" aria-label="Profile choice pages"><button type="button" data-profiles-prev disabled>Previous Profiles</button><button type="button" data-profiles-next disabled>Next Profiles</button><button type="button" data-profiles-refresh disabled>Refresh Profiles</button></nav><p data-profiles-page role="status">Loading profile choices…</p><p>Enter at least one condition. Local FormID requires its plugin and excludes the load-order prefix. Faction matches any membership the game reported, by name or by plugin and local FormID; hidden and secret factions match too. Blank conditions match any value.</p><div class="rules-actions"><button type="submit" class="btn-save">Save</button>${saved ? '<button type="button" data-delete>Delete</button>' : ''}<button type="button" data-restore hidden>Restore deleted rule</button></div></form>`;
                const form = editor.querySelector('form');
                const status = form.querySelector('[role="status"]');
                const profileSelect = form.elements.namedItem('profile_id'), profileStatus = form.querySelector('[data-profiles-page]');
                const profilePrevious = form.querySelector('[data-profiles-prev]'), profileNext = form.querySelector('[data-profiles-next]'), profileRefresh = form.querySelector('[data-profiles-refresh]');
                let profileOffset = 0, profileTotal = 0, profileReading = false;
                const sameForm = () => current() && editor.querySelector('form') === form;
                profileControls = () => {
                    profilePrevious.disabled = pending || !!deleted || profileReading || profileOffset === 0;
                    profileNext.disabled = pending || !!deleted || profileReading || profileOffset + 50 >= profileTotal;
                    profileRefresh.disabled = pending || !!deleted || profileReading;
                };
                // Replace only the choice page, retaining the exact selected ID and every other draft field.
                const loadProfiles = async (requested = profileOffset, repositioned = false) => {
                    if (!sameForm() || profileReading || deleted) return;
                    profileReading = true; profileControls(); profileStatus.textContent = 'Loading profile choices…';
                    try {
                        const page = await api('/profile?' + new URLSearchParams({limit:'50',offset:String(requested),order:'id'}));
                        if (!sameForm()) return;
                        if (!Number.isSafeInteger(page.total) || page.total < 0 || page.limit !== 50 || page.offset !== requested || !Array.isArray(page.items) || page.items.length !== Math.min(50,Math.max(0,page.total-requested))) throw new Error('The complete profile choice page could not be verified.');
                        if (page.total > 0 && requested >= page.total) {
                            if (repositioned) throw new Error('Profile choices changed. Refresh Profiles to restart.');
                            profileReading = false;
                            return await loadProfiles(Math.floor((page.total-1)/50)*50,true);
                        }
                        let prior = 0;
                        for (const profile of page.items) {
                            if (!profile || !Number.isSafeInteger(profile.id) || profile.id <= prior || (profile.label !== null && typeof profile.label !== 'string')) throw new Error('Profile choice identities could not be verified.');
                            prior = profile.id;
                        }
                        const selected = profileSelect.value;
                        const selectedLabel = [...profileSelect.options].find(option => option.value === selected)?.textContent || 'Selected profile';
                        const pinned = selected !== '' && !page.items.some(profile => String(profile.id) === selected);
                        profileSelect.innerHTML = '<option value="">Choose profile</option>' + (pinned ? `<option value="${escape(selected)}">${escape(selectedLabel)}</option>` : '')
                            + page.items.map(profile => `<option value="${profile.id}">${escape(profile.label || 'Unnamed profile')}</option>`).join('');
                        profileSelect.value = selected;
                        profileOffset = page.total ? requested : 0; profileTotal = page.total;
                        profileStatus.textContent = (page.total ? (profileOffset+1)+'–'+(profileOffset+page.items.length)+' of '+page.total+' profiles · ID ascending' : 'No profiles in the catalog.')
                            + (pinned ? ' The selected profile is retained outside this page; its current existence is not verified by this page.' : '');
                    } catch (error) { if (sameForm()) profileStatus.textContent = error.message + ' Previous choices and selection are kept. Refresh Profiles to retry.'; }
                    finally { if (sameForm()) { profileReading = false; profileControls(); } }
                };
                // Suggests the factions the server has seen; typing any other name or form is still allowed.
                const loadFactions = async () => {
                    try {
                        const page = await api('/factions?' + new URLSearchParams({limit:'500',order:'members'}));
                        if (!sameForm()) return;
                        form.querySelector('[data-rule-factions]').innerHTML = page.items.map(faction => `<option value="${escape(faction.name || faction.plugin + '|' + faction.local_formid)}">${escape(faction.plugin + '|' + faction.local_formid)}</option>`).join('');
                    } catch (error) { if (sameForm()) console.warn('Faction suggestions could not be read.', error); }
                };
                loadFactions();
                profilePrevious.addEventListener('click',() => { if (!pending && profileOffset > 0) loadProfiles(Math.max(0,profileOffset-50)); });
                profileNext.addEventListener('click',() => { if (!pending && profileOffset+50 < profileTotal) loadProfiles(profileOffset+50); });
                profileRefresh.addEventListener('click',() => { if (!pending) loadProfiles(0); });
                const values = () => Object.fromEntries(fields.map(field => {
                    let value = form.elements.namedItem(field).value;
                    if (field === 'enabled') value = value === 'true';
                    else if (field === 'priority' || field === 'profile_id') value = value === '' ? null : Number(value);
                    else if (field !== 'label' && value === '') value = null;
                    return [field,value];
                }));
                const changes = () => Object.fromEntries(Object.entries(values()).filter(([field,value]) => !saved || value !== saved[field]));
                const lock = busy => { form.querySelectorAll('input,select,button').forEach(input => { input.disabled = busy; }); listControls(); };
                form.addEventListener('input',() => { dirty = Object.keys(changes()).length > 0; });
                const failed = error => {
                    if (!error.status || error.status >= 500) {
                        uncertain = true;
                        dirty = true;
                        status.textContent = 'Operation outcome unknown. Copy your draft and check the saved rule in another tab. This form will not retry.';
                    } else status.textContent = error.message;
                };
                form.addEventListener('submit',async event => {
                    event.preventDefault();
                    if (pending || uncertain || deleted) return;
                    const body = changes();
                    if (!Object.keys(body).length) { status.textContent = 'No changes to save.'; return; }
                    pending = true;
                    lock(true);
                    try {
                        const result = await api('/npc-profile-rule' + (saved ? '/' + saved.id : ''),body,saved ? 'PATCH' : 'POST');
                        if (!current()) return;
                        saved = result.item;
                        dirty = false;
                        show(saved);
                        editor.querySelector('[role="status"]').textContent = 'Saved. Existing NPCs were not reassigned.';
                        await refresh();
                    } catch (error) { failed(error); }
                    finally { pending = false; if (current()) { if (!deleted) lock(false); listControls(); } }
                });
                form.querySelector('[data-delete]')?.addEventListener('click',async () => {
                    if (pending || uncertain || deleted) return;
                    if (dirty) { status.textContent = 'Save or discard your changes before deleting the saved rule.'; return; }
                    if (!window.confirm('Delete rule #' + saved.id + '? Existing NPCs keep their profiles. Recovery is available only while this dialog remains open and creates a new ID, which can change priority ties.')) return;
                    pending = true;
                    lock(true);
                    try {
                        const result = await api('/npc-profile-rule/' + saved.id + '/reviewed',{expected:Object.fromEntries(fields.map(field => [field,saved[field]]))},'DELETE');
                        if (!current()) return;
                        if (result.deleted !== true) throw new Error('Rule deletion could not be verified.');
                        deleted = Object.fromEntries(fields.map(field => [field,saved[field]]));
                        dirty = false;
                        status.textContent = 'Deleted. Restore here before closing if needed. Restoring creates a new ID and may change tie order.';
                        const restore = form.querySelector('[data-restore]');
                        restore.hidden = false;
                        restore.disabled = false;
                        await refresh();
                    } catch (error) { failed(error); }
                    finally { pending = false; if (current()) { if (!deleted) lock(false); listControls(); } }
                });
                form.querySelector('[data-restore]').addEventListener('click',async () => {
                    if (pending || uncertain || !deleted) return;
                    pending = true;
                    lock(true);
                    try {
                        const result = await api('/npc-profile-rule',deleted,'POST');
                        if (!current()) return;
                        show(result.item);
                        editor.querySelector('[role="status"]').textContent = 'Restored as new rule #' + result.item.id + '. Review priority ties.';
                        await refresh();
                    } catch (error) { failed(error); }
                    finally { pending = false; if (current()) { if (deleted && !uncertain) form.querySelector('[data-restore]').disabled = false; listControls(); } }
                });
                loadProfiles(0);
            };
            dialog.querySelector('[data-new]').addEventListener('click',() => { if (mayLeave()) show(); });
            try {
                await refresh();
                if (current()) { show(); dialog.querySelector('[data-new]').disabled = false; }
            } catch (error) { if (current()) { list.textContent = error.message; editor.textContent = 'Rules could not be loaded. Close and reopen to try again.'; } }
        });
        return () => { disposed = true; dialog?.remove(); dialog = null; window.removeEventListener('beforeunload',beforeUnload); };
    }
    return {bind};
})();
