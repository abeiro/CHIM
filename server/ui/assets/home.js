/** Reads the current playthrough dashboard without starting workers or generating content. */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const root = document.querySelector('.home-page');
    const escape = value => String(value ?? '').replace(/[&<>"']/g,c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
    // Home always opens at its top: on first entry, on reload and when the browser restores it from history.
    if ('scrollRestoration' in history) history.scrollRestoration = 'manual';
    const enterAtTop = () => { for (const element of [root, root.parentElement, document.scrollingElement]) if (element) element.scrollTop = 0; };
    enterAtTop();
    window.addEventListener('pageshow', event => { if (event.persisted) enterAtTop(); });
    let disposed = false;
    let retireMods = null, retireSaves = null, retireQuickstart = null, manifestSequence = 0, manifestCountKnown = false;
    const manifestController = new AbortController(), serverController = new AbortController();
    window.addEventListener('pagehide', event => { if (!event.persisted) { disposed = true; manifestController.abort(); serverController.abort(); retireMods?.(); retireSaves?.(); retireServer?.(); retireQuickstart?.(); } });
    const api = async (path, signal, headers = {}) => {
        const response = await fetch(root.dataset.apiBase + path,{signal,cache:'no-store',headers:{Accept:'application/json',...headers}});
        const data = await response.json();
        if (!response.ok) throw new Error(data.error || 'Dashboard data could not be loaded.');
        return data;
    };
    // A raw API message may lack end punctuation; end it as a sentence before any retry instruction follows.
    const sentence = text => { const value = String(text ?? '').trim(); return /[.!?…]$/.test(value) ? value : value + '.'; };
    // Donor modals close on an outside click; a click inside the panel never does.
    const closeOnBackdrop = (dialog, close) => dialog.addEventListener('click', event => {
        const box = dialog.getBoundingClientRect();
        if (event.target === dialog && (event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom)) close();
    });

    // Saved installation record: the version strip and its dialog. Never a live check, never a playthrough identity.
    const serverVersion = root.querySelector('[data-server-version]'), serverOpen = root.querySelector('[data-server-open]');
    let serverRecord, serverProblem = '', serverSequence = 0, retireServer = null;
    const verifyServer = value => {
        if (value.scope !== 'installation_record' || typeof value.available !== 'boolean') throw new Error('The saved server record could not be verified.');
        if (!value.available) {
            if (value.server !== null) throw new Error('The empty server record could not be verified.');
            return null;
        }
        const item = value.server;
        if (!item || !Number.isSafeInteger(item.id) || typeof item.version !== 'string' || typeof item.release_name !== 'string'
            || item.version.length > 510 || item.release_name.length > 510 || [...item.version].length > 255 || [...item.release_name].length > 255 || ![null,'ok','pending'].includes(item.status)
            || (item.release_date !== null && !/^[0-9]{4}-[0-9]{2}-[0-9]{2}$/.test(item.release_date))
            || (item.status_checked_at !== null && !/^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{6}Z$/.test(item.status_checked_at))) throw new Error('The saved server record could not be verified.');
        return item;
    };
    // Only the newest read may change the strip; an older answer is discarded.
    const readServer = async signal => {
        const token = ++serverSequence;
        try {
            const value = await api('/server/recorded-status',signal);
            if (disposed || token !== serverSequence) return false;
            serverRecord = verifyServer(value); serverProblem = '';
            serverVersion.textContent = serverRecord ? 'Server: ' + (serverRecord.version || 'version not recorded') : 'Server: no saved record';
            return true;
        } catch (error) {
            if (!disposed && token === serverSequence && error.name !== 'AbortError') {
                serverProblem = error.message;
                if (serverRecord === undefined) serverVersion.textContent = 'Server: saved record unavailable';
            }
            throw error;
        }
    };
    // The first read stays shared while pending so an early dialog waits for it instead of issuing another GET.
    let serverFirst = readServer(serverController.signal).finally(() => { serverFirst = null; });
    serverFirst.catch(() => {});
    serverOpen.addEventListener('click', () => {
        if (disposed || retireServer) return;
        const dialog = document.createElement('dialog');
        dialog.className = 'home-server-dialog home-catalog-dialog'; dialog.setAttribute('aria-labelledby','home-server-heading');
        dialog.innerHTML = '<header><h2 id="home-server-heading">Recorded Server</h2><button type="button" class="home-close" data-close aria-label="Close">&times;</button></header><p>Saved release and check information for this installation. Current service and game status are not checked here.</p><div data-record></div><nav class="home-pager" aria-label="Saved record"><p data-status role="status"></p><button type="button" data-refresh>Refresh saved record</button></nav>';
        document.body.append(dialog);
        let closed = false, controller = null;
        const refresh = dialog.querySelector('[data-refresh]'), status = dialog.querySelector('[data-status]');
        const paint = () => {
            const item = serverRecord;
            const record = dialog.querySelector('[data-record]');
            if (item === undefined) {
                // The failure reason lives only in the dialog status line, never here as well.
                record.innerHTML = serverFirst ? '<p>Reading saved server record…</p>' : '<p data-state="error">The saved server record has not been read.</p>';
                return;
            }
            record.innerHTML = item === null ? '<p>No saved server record.</p>' : `<dl class="home-kv"><div><dt>Recorded version</dt><dd>${escape(item.version || 'Not recorded')}</dd></div><div><dt>Release name</dt><dd>${escape(item.release_name || 'Not recorded')}</dd></div><div><dt>Release date</dt><dd>${escape(item.release_date ?? 'Not recorded')}</dd></div><div><dt>Recorded check result</dt><dd>${escape(item.status ?? 'Not available')}</dd></div><div><dt>Check time (UTC)</dt><dd>${escape(item.status_checked_at?.replace('T',' ').replace('Z',' UTC') ?? 'Not recorded')}</dd></div></dl>`;
        };
        const close = () => {
            if (closed) return;
            closed = true; controller?.abort(); dialog.close(); dialog.remove(); retireServer = null;
            if (!disposed) serverOpen.focus();
        };
        retireServer = close;
        dialog.querySelector('[data-close]').addEventListener('click',close);
        dialog.addEventListener('cancel',event => { event.preventDefault(); close(); });
        closeOnBackdrop(dialog,close);
        // Only a manual refresh, or the first read this dialog waited for, announces success.
        refresh.addEventListener('click', async () => {
            if (closed || refresh.disabled) return;
            refresh.disabled = true; status.removeAttribute('data-state'); status.textContent = 'Reading saved server record…';
            controller = new AbortController();
            try {
                const current = await readServer(controller.signal);
                if (!closed && current) { paint(); status.textContent = 'Saved record refreshed.'; }
            } catch (error) {
                if (!closed && error.name !== 'AbortError') { status.dataset.state = 'error'; status.textContent = 'Saved record not refreshed. ' + sentence(error.message) + ' Refresh to retry.'; }
            } finally { if (!closed) refresh.disabled = false; }
        });
        paint();
        if (!serverFirst && serverRecord === undefined) { status.dataset.state = 'error'; status.textContent = 'Saved record not read. ' + (serverProblem ? sentence(serverProblem) + ' ' : '') + 'Refresh to retry.'; }
        if (serverFirst) {
            // Settles this dialog only; a closed dialog ignores the answer and a reopened one waits on the same read.
            refresh.disabled = true; status.textContent = 'Reading saved server record…';
            serverFirst.then(() => {
                if (closed) return;
                paint(); status.textContent = serverRecord === undefined ? '' : 'Saved record read.';
            }, error => {
                if (closed) return;
                paint();
                if (error.name !== 'AbortError') { status.dataset.state = 'error'; status.textContent = 'Saved record not read. ' + sentence(error.message) + ' Refresh to retry.'; }
            }).finally(() => { if (!closed) refresh.disabled = false; });
        }
        dialog.showModal(); dialog.querySelector('[data-close]').focus();
    });

    // Quickstart: a static checklist of links to the pages that own each setup step. It issues no request.
    const quickstartButton = root.querySelector('[data-home-quickstart]'), quickstartTemplate = root.querySelector('[data-home-quickstart-template]');
    quickstartButton?.addEventListener('click', () => {
        if (disposed || retireQuickstart || !quickstartTemplate) return;
        const dialog = document.createElement('dialog');
        dialog.className = 'home-quickstart-dialog home-catalog-dialog'; dialog.setAttribute('aria-labelledby','home-quickstart-heading'); dialog.setAttribute('aria-describedby','home-quickstart-help');
        dialog.append(quickstartTemplate.content.cloneNode(true));
        document.body.append(dialog);
        let closed = false;
        const close = () => {
            if (closed) return;
            closed = true; dialog.close(); dialog.remove(); retireQuickstart = null;
            if (!disposed) quickstartButton.focus();
        };
        retireQuickstart = close;
        dialog.querySelector('[data-close]').addEventListener('click',close);
        dialog.addEventListener('cancel',event => { event.preventDefault(); close(); });
        closeOnBackdrop(dialog,close);
        dialog.showModal(); dialog.querySelector('[data-close]').focus();
    });

    // Detected Mods: server-wide latest manifest, independent of active-playthrough widget reads.
    const modButton = root.querySelector('[data-home-mods]'), modCount = root.querySelector('[data-mod-count]'), modStatus = root.querySelector('[data-home-mod-status]');
    const validManifestCounts = value => value?.scope === 'server_latest_manifest' && Number.isSafeInteger(value.total) && value.total >= 0 && Number.isSafeInteger(value.retained) && value.retained >= 0;
    const updateManifestCount = value => { manifestCountKnown = true; modButton.removeAttribute('data-state'); modCount.textContent = String(value.total); modStatus.textContent = 'Latest recorded manifest · server-wide · ' + value.retained + ' older excluded'; };
    const manifestProblem = text => { modButton.dataset.state = 'error'; modCount.textContent = '–'; modStatus.textContent = text; };
    const statusSequence = ++manifestSequence;
    api('/load-order/status',manifestController.signal).then(value => {
        if (disposed || statusSequence !== manifestSequence) return;
        if (!validManifestCounts(value)) throw new Error('Recorded plugin counts could not be verified.');
        updateManifestCount(value);
    }).catch(() => { if (!disposed && statusSequence === manifestSequence) manifestProblem('Recorded plugin count unavailable. Open to retry.'); });
    modButton.addEventListener('click',() => {
        if (disposed || retireMods) return;
        manifestSequence++;
        const dialog = document.createElement('dialog');
        dialog.className = 'home-mods-dialog home-catalog-dialog'; dialog.setAttribute('aria-labelledby','home-mods-heading');
        dialog.innerHTML = '<header><h2 id="home-mods-heading">Detected Mods</h2><button type="button" class="home-close" data-close aria-label="Close">&times;</button></header><p>Latest server-wide plugin report; older plugins absent from it are excluded. Recorded state, not proof the game is running.</p><p data-counts></p><nav class="home-pager" aria-label="Detected mod pages"><p data-status role="status">Loading…</p><button type="button" data-prev disabled>Previous</button><button type="button" data-next disabled>Next</button><button type="button" data-refresh disabled>Refresh</button></nav><div class="home-mods-table" tabindex="0" role="region" aria-label="Recorded game plugins"><table><thead><tr><th scope="col">Load Order</th><th scope="col">Plugin</th><th scope="col">FormID Prefix</th><th scope="col">Type</th></tr></thead><tbody></tbody></table></div>';
        document.body.append(dialog);
        let closed = false, reading = false, offset = 0, total = 0, sequence = 0, controller = null;
        const previous = dialog.querySelector('[data-prev]'), next = dialog.querySelector('[data-next]'), refresh = dialog.querySelector('[data-refresh]'), status = dialog.querySelector('[data-status]');
        const current = () => !disposed && !closed;
        const controls = () => { previous.disabled = reading || offset === 0; next.disabled = reading || offset + 50 >= total; refresh.disabled = reading; };
        const close = () => {
            if (closed) return;
            closed = true; sequence++; controller?.abort(); dialog.close(); dialog.remove(); retireMods = null;
            if (!manifestCountKnown && !disposed) manifestProblem('Recorded plugin count not loaded. Open to retry.');
            if (!disposed) modButton.focus();
        };
        retireMods = close;
        dialog.querySelector('[data-close]').addEventListener('click',close);
        dialog.addEventListener('cancel',event=>{event.preventDefault();close();});
        closeOnBackdrop(dialog,close);
        const load = async requested => {
            if (!current() || reading) return;
            const token = ++sequence;
            reading = true; controller?.abort(); controller = new AbortController(); controls(); status.textContent = 'Loading recorded plugins…';
            try {
                for (let attempt=0;attempt<2;attempt++) {
                    const value = await api('/load-order?' + new URLSearchParams({limit:'50',offset:String(requested)}),controller.signal);
                    if (!current() || token !== sequence) return;
                    if (!validManifestCounts(value) || value.limit !== 50 || value.offset !== requested || !Array.isArray(value.items)
                        || value.items.length !== Math.min(50,Math.max(0,value.total-requested))) throw new Error('The recorded plugin page could not be verified.');
                    if (value.total > 0 && requested >= value.total) {
                        if (attempt) throw new Error('The recorded manifest changed. Refresh to restart.');
                        requested = Math.floor((value.total-1)/50)*50; continue;
                    }
                    const keys = new Set();
                    for (const item of value.items) {
                        if (!item || typeof item.canonical_name !== 'string' || !item.canonical_name || keys.has(item.canonical_name) || typeof item.reported_name !== 'string'
                            || typeof item.is_light !== 'boolean' || !Number.isInteger(item.compile_index) || item.compile_index < 0 || item.compile_index > 253
                            || !Number.isInteger(item.small_file_compile_index) || item.small_file_compile_index < 0 || item.small_file_compile_index > 4095
                            || item.formid_prefix !== (item.is_light?'FE'+item.small_file_compile_index.toString(16).toUpperCase().padStart(3,'0'):item.compile_index.toString(16).toUpperCase().padStart(2,'0'))) throw new Error('Recorded plugin metadata is inconsistent. No partial page is shown.');
                        keys.add(item.canonical_name);
                    }
                    dialog.querySelector('tbody').innerHTML = value.items.map(item=>'<tr><td>'+escape(item.is_light?'FE:'+item.small_file_compile_index.toString(16).toUpperCase().padStart(3,'0'):item.compile_index.toString(16).toUpperCase().padStart(2,'0'))+'</td><td>'+escape(item.reported_name)+'</td><td>'+escape(item.formid_prefix)+'</td><td>'+(item.is_light?'Light':'Full')+'</td></tr>').join('');
                    offset = value.total ? requested : 0; total = value.total;
                    dialog.querySelector('[data-counts]').textContent = total + ' recorded plugins; ' + value.retained + ' older plugins excluded.';
                    status.textContent = total ? (offset+1)+'–'+(offset+value.items.length)+' of '+total : 'No active plugins are recorded.';
                    updateManifestCount(value); return;
                }
            } catch (error) { if (current() && token === sequence && error.name !== 'AbortError') status.textContent = error.message + ' Previous results are kept. Refresh to retry.'; }
            finally { if (current() && token === sequence) { reading = false; controls(); } }
        };
        previous.addEventListener('click',()=>{if(offset>0)load(Math.max(0,offset-50));});
        next.addEventListener('click',()=>{if(offset+50<total)load(offset+50);}); refresh.addEventListener('click',()=>load(0));
        dialog.showModal(); dialog.querySelector('[data-close]').focus(); load(0);
    });

    // Donor Home dates: PHP date('jS F, Y, H:i') in UTC.
    const months = ['January','February','March','April','May','June','July','August','September','October','November','December'];
    const utc = value => {
        const date = new Date(value);
        if (!value || !Number.isFinite(date.getTime())) return 'Not recorded';
        const day = date.getUTCDate(), suffix = day % 100 >= 11 && day % 100 <= 13 ? 'th' : ({1:'st',2:'nd',3:'rd'}[day % 10] || 'th');
        return day + suffix + ' ' + months[date.getUTCMonth()] + ', ' + date.getUTCFullYear() + ', ' + String(date.getUTCHours()).padStart(2,'0') + ':' + String(date.getUTCMinutes()).padStart(2,'0');
    };
    const gameTime = clock => clock?.date ? clock.date + (clock.time ? ', ' + clock.time : '') : 'Not recorded';

    // Saved playthroughs (donor Playthrough Saves picker), read-only: newest update first, opened in Settings › Player.
    // The game sets the active playthrough; nothing here switches, creates, imports or deletes one.
    const savesButton = root.querySelector('[data-home-saves]');
    const SAVES_PAGE = 25;
    const SAVE_ID = /^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/;
    const validSave = item => item && typeof item.playthrough_id === 'string' && SAVE_ID.test(item.playthrough_id)
        && typeof item.active === 'boolean' && typeof item.created_at === 'string' && typeof item.updated_at === 'string';
    // Page-owned history state: following a row's Player link records the picker page and that row on this Home entry,
    // so browser Back reopens the picker there with focus on the row. Closing the picker clears it; a fresh visit or
    // reload never reopens it. The values are re-validated on use and only name a page offset and a save ID.
    const SAVES_STATE = 'chimHomeSaves';
    const savedPicker = () => {
        const value = history.state && typeof history.state === 'object' ? history.state[SAVES_STATE] : null;
        return value && Number.isSafeInteger(value.offset) && value.offset >= 0 && value.offset % SAVES_PAGE === 0
            && typeof value.id === 'string' && SAVE_ID.test(value.id) ? {offset: value.offset, id: value.id} : null;
    };
    const rememberPicker = value => {
        const state = history.state && typeof history.state === 'object' ? {...history.state} : {};
        if (value) state[SAVES_STATE] = value; else delete state[SAVES_STATE];
        try { history.replaceState(state, '', location.href); } catch { /* history unavailable: Back then shows Home without the picker */ }
    };
    let reopenSaves = null;
    const openSaves = (restore = null) => {
        if (disposed || retireSaves) return;
        const dialog = document.createElement('dialog');
        dialog.className = 'home-saves-dialog home-catalog-dialog'; dialog.setAttribute('aria-labelledby','home-saves-heading'); dialog.setAttribute('aria-describedby','home-saves-help');
        dialog.innerHTML = '<header><h2 id="home-saves-heading">Saves</h2><button type="button" class="home-saves-close" data-close>Close</button></header>'
            + '<p id="home-saves-help">Newest update first. Open a save to rename it or edit its player biography in Settings › Player. The game decides which save is playing; this list cannot switch it.</p>'
            + '<nav class="home-pager" aria-label="Save pages"><p data-status role="status">Loading…</p><button type="button" data-prev disabled>Previous</button><button type="button" data-next disabled>Next</button><button type="button" data-refresh disabled>Refresh</button><label class="save-scope-empty" data-empty-toggle hidden><input type="checkbox"> Show empty saves</label></nav>'
            + '<div class="home-saves-table" tabindex="0" role="region" aria-label="Saves"><table><caption class="visually-hidden">Saves, newest update first</caption><thead><tr><th scope="col">Save</th><th scope="col">Status</th><th scope="col">Created (UTC)</th><th scope="col">Updated (UTC)</th><th scope="col"><span class="visually-hidden">Action</span></th></tr></thead><tbody></tbody></table></div>';
        document.body.append(dialog);
        let closed = false, reading = false, offset = 0, total = 0, sequence = 0, controller = null, origin = restore?.id ?? null;
        const previous = dialog.querySelector('[data-prev]'), next = dialog.querySelector('[data-next]'), refresh = dialog.querySelector('[data-refresh]'), status = dialog.querySelector('[data-status]');
        const region = dialog.querySelector('.home-saves-table'), body = dialog.querySelector('tbody');
        const current = () => !disposed && !closed;
        const controls = () => { previous.disabled = reading || offset === 0; next.disabled = reading || offset + SAVES_PAGE >= total; refresh.disabled = reading; };
        const close = () => {
            if (closed) return;
            closed = true; sequence++; controller?.abort(); dialog.close(); dialog.remove(); retireSaves = null; reopenSaves = null;
            if (!disposed) { rememberPicker(null); savesButton.focus(); }
        };
        retireSaves = close;
        dialog.querySelector('[data-close]').addEventListener('click',close);
        dialog.addEventListener('cancel',event => { event.preventDefault(); close(); });
        closeOnBackdrop(dialog,close);
        // Following a row records where it came from; the link itself navigates normally (new tabs included).
        body.addEventListener('click', event => {
            const link = event.target.closest('a[data-save]');
            if (link && SAVE_ID.test(link.dataset.save)) { origin = link.dataset.save; rememberPicker({offset, id: origin}); }
        });
        // A pager button disables itself while its page loads; keep keyboard focus in the picker afterwards.
        const settleFocus = pressed => {
            if (!pressed || !current() || (document.activeElement !== document.body && dialog.contains(document.activeElement))) return;
            const fallback = [pressed, pressed === next ? previous : next, refresh].find(button => !button.disabled);
            if (fallback) fallback.focus();
            else dialog.querySelector('[data-close]').focus();
        };
        // Inactive saves with no save point and fewer than 5 events stay hidden behind "Show empty saves" (save-label.js).
        const emptyToggle = dialog.querySelector('[data-empty-toggle]');
        const showEmpty = emptyToggle.querySelector('input');
        let shownItems = [];
        const hideEmptySaves = items => {
            shownItems = items;
            window.SaveLabel.emptySaves(root.dataset.apiBase).then(empty => {
                if (!current()) return;
                const rows = items.filter(item => !item.active && empty.has(item.playthrough_id))
                    .map(item => body.querySelector(`tr[data-save-row="${item.playthrough_id}"]`)).filter(Boolean);
                emptyToggle.hidden = rows.length === 0;
                rows.forEach(row => { row.hidden = !showEmpty.checked; });
            });
        };
        showEmpty.addEventListener('change', () => hideEmptySaves(shownItems));
        const load = async (requested, focusOrigin = false) => {
            if (!current() || reading) return;
            const token = ++sequence;
            const pressed = [previous, next, refresh].includes(document.activeElement) ? document.activeElement : null;
            reading = true; controller?.abort(); controller = new AbortController(); controls(); status.removeAttribute('data-state'); status.textContent = 'Loading saves…';
            try {
                for (let attempt = 0; attempt < 2; attempt++) {
                    const value = await api('/playthrough?' + new URLSearchParams({limit:String(SAVES_PAGE),offset:String(requested),order:'-updated_at'}),controller.signal);
                    if (!current() || token !== sequence) return;
                    if (!Number.isSafeInteger(value.total) || value.total < 0 || !Array.isArray(value.items)
                        || value.items.length !== Math.min(SAVES_PAGE,Math.max(0,value.total - requested))) throw new Error('The saved playthrough page could not be verified.');
                    // A past-end page (saves removed meanwhile) moves once to the last available page.
                    if (value.total > 0 && requested >= value.total) {
                        if (attempt) throw new Error('Saved playthroughs changed. Refresh to restart.');
                        requested = Math.floor((value.total - 1) / SAVES_PAGE) * SAVES_PAGE; continue;
                    }
                    if (!value.items.every(validSave) || new Set(value.items.map(item => item.playthrough_id)).size !== value.items.length) throw new Error('Saved playthrough records are inconsistent. No partial page is shown.');
                    body.innerHTML = value.items.map(item => {
                        const open = root.dataset.uiBase + '/configuration?' + new URLSearchParams({tab:'player',playthrough:item.playthrough_id});
                        const classes = [item.active ? 'home-saves-active' : '', item.playthrough_id === origin ? 'home-saves-origin' : ''].filter(Boolean).join(' ');
                        const detail = window.SaveLabel.detail(item);
                        return `<tr${classes ? ` class="${classes}"` : ''} data-save-row="${escape(item.playthrough_id)}"><td data-label="Save"><strong>${escape(window.SaveLabel.name(item))}</strong>${detail ? `<br><small>${escape(detail)}</small>` : ''}</td>`
                            + `<td data-label="Status">${item.active ? '<strong>Playing now</strong>' : ''}</td>`
                            + `<td data-label="Created (UTC)">${escape(utc(item.created_at))}</td><td data-label="Updated (UTC)">${escape(utc(item.updated_at))}</td>`
                            + `<td data-label="Action"><a href="${escape(open)}" data-save="${escape(item.playthrough_id)}" aria-label="Open save ${escape(window.SaveLabel.name(item))} in Settings › Player">Open in Player</a></td></tr>`;
                    }).join('');
                    offset = value.total ? requested : 0; total = value.total;
                    region.hidden = total === 0;
                    status.textContent = total ? (offset + 1) + '–' + (offset + value.items.length) + ' of ' + total + ' saves' : 'No saves yet. Load a game to start one.';
                    hideEmptySaves(value.items);
                    if (focusOrigin && origin) {
                        const link = body.querySelector(`a[data-save="${origin}"]`);
                        if (link) link.focus();
                        else status.textContent += '. The save you opened is no longer on this page.';
                    }
                    return;
                }
            } catch (error) {
                if (current() && token === sequence && error.name !== 'AbortError') { status.dataset.state = 'error'; status.textContent = sentence(error.message) + (body.children.length ? ' Previous results are kept.' : '') + ' Refresh to retry.'; }
            } finally { if (current() && token === sequence) { reading = false; controls(); settleFocus(pressed); } }
        };
        previous.addEventListener('click',() => { if (offset > 0) load(Math.max(0,offset - SAVES_PAGE)); });
        next.addEventListener('click',() => { if (offset + SAVES_PAGE < total) load(offset + SAVES_PAGE); });
        refresh.addEventListener('click',() => load(0));
        // A page restored from the back-forward cache still shows this picker: re-read its page and return to the row.
        reopenSaves = () => { if (current()) load(offset, true); };
        dialog.showModal(); dialog.querySelector('[data-close]').focus(); load(restore ? restore.offset : 0, Boolean(restore));
    };
    savesButton.addEventListener('click', () => openSaves());
    {
        const navigation = performance.getEntriesByType?.('navigation')[0];
        const restore = savedPicker();
        if (restore && navigation?.type === 'back_forward') openSaves(restore);
        else if (restore) rememberPicker(null);
    }
    window.addEventListener('pageshow', event => {
        if (!event.persisted) return;
        if (reopenSaves) reopenSaves();
        else { const restore = savedPicker(); if (restore) openSaves(restore); }
    });
    const status = root.querySelector('[data-home-status]'), statsStatus = root.querySelector('[data-stats-status]');
    const character = root.querySelector('[data-home-character]'), gameClock = root.querySelector('[data-home-gametime]');
    // home-health.js reads the active playthrough and its last activity from here instead of asking again.
    const announce = detail => root.dispatchEvent(new CustomEvent('chimhome:playthrough', {detail}));
    const scopedStats = ['[data-total-events]','[data-book-reads]'].map(selector => root.querySelector(selector));
    const statsProblem = message => {
        for (const value of scopedStats) { value.textContent = '–'; value.closest('.home-stat, .hd-number').dataset.state = 'error'; }
        statsStatus.dataset.state = 'error'; statsStatus.textContent = message;
    };
    // Widgets fail independently; one missing read must not erase another widget's evidence.
    const widget = async (selector, read) => {
        const target = root.querySelector(selector);
        try { const html = await read(); if (!disposed) target.innerHTML = html; }
        catch (error) { if (!disposed) target.innerHTML = `<p data-state="error">${escape(sentence(error.message))} Refresh Home to retry.</p>`; }
    };
    // Optional saved facts populate independently of the existing Home reads.
    const renderSummary = async (scope) => {
        const options = {'Content-Type':'application/json', 'X-Chevo-Request':'home-summary'};
        const summary = await api('/home-summary?' + new URLSearchParams({playthrough_id:scope}), undefined, options);
        if (disposed || summary.scope !== 'active_playthrough' || summary.playthrough_id !== scope) return;

        const stats = root.querySelector('[data-home-summary-stats]');
        const metrics = [
            ['Oghma Articles', summary.oghma?.supplied_articles],
            ['Custom Oghma Entries', summary.oghma?.custom_rows],
            ['Shared Memory Records', summary.memory?.count],
            ['Player Diary Entries', summary.diary?.eligible_count],
            ['Recorded Deaths', summary.events?.death],
            ['Recorded Player Dialogue', summary.events?.player_input],
        ];
        for (const [label, count] of metrics) {
            if (!Number.isSafeInteger(count) || count < 0) continue;
            const tile = document.createElement('div');
            tile.className = 'home-stat';
            tile.innerHTML = '<span class="home-stat-value"></span><span class="home-stat-label"></span>';
            tile.firstElementChild.textContent = String(count);
            tile.lastElementChild.textContent = label;
            stats.append(tile);
        }

        // The configured player name heads the playthrough card; the server-wide roster joins its facts.
        const name = typeof summary.player?.name === 'string' && summary.player.name.trim() ? summary.player.name.trim() : null;
        if (name) { character.textContent = name; character.dataset.source = 'configured'; }
        const world = root.querySelector('[data-world] dl');
        const count = summary.bgl_roster?.count;
        if (world && Number.isSafeInteger(count) && count >= 0) {
            const item = document.createElement('div');
            item.innerHTML = '<dt>Background Life NPCs (server)</dt><dd></dd>';
            item.lastElementChild.textContent = String(count);
            world.append(item);
        }
        root.dispatchEvent(new CustomEvent('chimhome:summary', {detail: summary}));

        const entry = summary.diary?.latest;
        if (typeof entry?.text_preview === 'string' && entry.text_preview.trim()) {
            const diary = root.querySelector('[data-home-diary]');
            diary.querySelector('[data-home-diary-date]').textContent = utc(entry.written_at);
            diary.querySelector('[data-home-diary-text]').textContent = entry.text_preview + (entry.text_truncated ? '…' : '');
            diary.hidden = false;
        }
    };
    const render = async () => {
        const active = await api('/playthrough?limit=2&filter[active]=true');
        if (disposed) return;
        if (active.total > 1) throw new Error('More than one active playthrough. Select the active timeline before using Home.');
        const current = active.items[0];
        if (!current) {
            window.ChimHomeLocations?.select(null);
            window.ChimHomeEventTypes?.select(null);
            window.ChimHomeWords?.select(null);
            window.ChimHomeSkyrimStats?.select(null);
            // Donor empty dashboard: the welcome replaces timeline widgets; server-wide cards stay.
            status.textContent = 'No save is playing now. Timeline widgets are not read.';
            for (const element of root.querySelectorAll('[data-home-scoped]')) element.hidden = true;
            root.querySelector('[data-home-welcome]').hidden = false;
            announce({scope: null});
            return;
        }
        const scope = current.playthrough_id;
        if (!/^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(scope)) throw new Error('Invalid active playthrough ID.');
        window.ChimHomeLocations?.select(scope.toLowerCase());
        window.ChimHomeEventTypes?.select(scope.toLowerCase());
        window.ChimHomeWords?.select(scope.toLowerCase());
        window.ChimHomeSkyrimStats?.select(scope.toLowerCase());
        // The quests the loaded save tracks: a live journal read, shown only while a playthrough is active.
        const quests = root.querySelector('[data-home-quests]');
        if (quests) window.ChevoActiveQuests?.mount(quests, {apiRoot: root.dataset.apiRoot, uiBase: root.dataset.uiBase, compact: true, limit: 3});
        status.innerHTML = `<span class="save-scope-chip" title="Save ID ${escape(scope)}">${escape(window.SaveLabel.chip(current))}</span>`;
        const detail = window.SaveLabel.detail(current);
        if (detail) status.insertAdjacentHTML('beforeend', ` <small>${escape(detail)}</small>`);
        character.textContent = 'Player name not recorded'; character.dataset.source = 'none';
        const eventLog = root.querySelector('[data-event-log]');
        eventLog.href = root.dataset.uiBase + '/?' + new URLSearchParams({section:'roleplay',tab:'eventlog',playthrough:scope});
        eventLog.hidden = false;
        const query = values => new URLSearchParams({'filter[playthrough_id]':scope,...values});
        const events = async values => {
            const result = await api('/context-event?' + query(values));
            if (result.items.some(row => row.playthrough_id !== scope)) throw new Error('Events outside the active playthrough were refused.');
            return result;
        };
        await Promise.all([
            widget('[data-world]',async () => {
                // The playthrough panel already names the scope; the failure message names it again for this widget.
                const [clock,last,config] = await Promise.all([events({limit:'1',order:'-gamets'}),events({limit:'1',order:'-recorded_at'}),api('/config')])
                    .catch(error => { throw Object.assign(error,{message:sentence(error.message) + ' Active playthrough: ' + scope + '.'}); });
                const settings = new Map(config.items.map(entry => [entry.key,entry.value]));
                const lastAt = last.items[0]?.recorded_at ?? null;
                announce({scope, lastRecordedAt: lastAt, settings});
                if (!disposed) {
                    const clockText = gameTime(clock.items[0]?._display?.clock);
                    gameClock.textContent = clockText === 'Not recorded' ? 'Game time not recorded' : clockText;
                }
                // The playthrough ID is in the card head; these are the remaining facts.
                const fact = (label,value) => `<div><dt>${label}</dt><dd>${escape(value)}</dd></div>`;
                return '<dl class="home-facts">'
                    + fact('Last Recorded Activity (UTC)',utc(lastAt))
                    + fact('Saved Conversation Mode',settings.get('llm.conversation_mode') ?? 'Unavailable')
                    + fact('Saved Conversation History',settings.get('context.history_mode') ?? 'Unavailable')
                    + '</dl>';
            }),
            widget('[data-dialogue]',async () => {
                const lists = await Promise.all(['dialogue','ambient_dialogue','menu_dialogue'].map(type => events({limit:'5',order:'-recorded_at','filter[event_type]':type})));
                // The edit API returns fixed-precision UTC text; date parsing would discard its microseconds.
                const rows = lists.flatMap(list => list.items).sort((a,b) => b.recorded_at.localeCompare(a.recorded_at) || (BigInt(a.id) < BigInt(b.id) ? -1 : BigInt(a.id) > BigInt(b.id) ? 1 : 0)).slice(0,5);
                if (rows.some(row => row.playthrough_id !== scope)) throw new Error('Dialogue outside the active playthrough was refused.');
                if (!rows.length) return '<p class="home-muted">No recorded dialogue in this playthrough.</p>';
                // Until a player name is configured, the card names the player as the newest line recorded them.
                for (const row of rows) {
                    const role = Array.isArray(row.characters_present) ? row.characters_present.find(entry => entry?.player === true)?.role : null;
                    let name = null;
                    if (role === 'speaker') name = row.payload?.speaker_name;
                    else if (role === 'listener') name = row.payload?.listener_name;
                    if (typeof name === 'string' && name.trim()) {
                        if (!disposed && character.dataset.source !== 'configured') { character.textContent = name.trim(); character.dataset.source = 'recorded'; }
                        break;
                    }
                }
                // Only lines not confirmed spoken carry a delivery chip.
                const unconfirmed = rows.some(row => row.dialogue_status !== 'spoken');
                // Chat style: the player's own lines sit on the right; each line names its game time.
                const isPlayer = row => Array.isArray(row.characters_present) && row.characters_present.some(entry => entry?.player === true && entry.role === 'speaker');
                return `<ul class="hd-chat">${rows.map(row => {
                    const speaker = row.payload?.speaker_name || 'Speaker not recorded';
                    const chip = row.dialogue_status === 'spoken' ? '' : ` <span class="home-chip">${escape(row.dialogue_status ?? 'no delivery status')}</span>`;
                    return `<li class="hd-chat-line${isPlayer(row) ? ' is-player' : ''}"><span class="hd-avatar" aria-hidden="true">${escape([...speaker][0] ?? '?')}</span>`
                        + `<div class="hd-bubble"><p class="hd-bubble-head"><b>${escape(speaker)}</b><time title="${escape(utc(row.recorded_at))} UTC">${escape(gameTime(row._display?.clock))}</time></p>`
                        + `<p class="hd-bubble-text">${escape(row.payload?.text ?? 'Text not recorded')}${chip}</p></div></li>`;
                }).join('')}</ul>`
                    + (unconfirmed ? '<p class="home-footnote">Marked lines are recorded but not confirmed spoken.</p>' : '');
            }),
            (async () => {
                try {
                    const [all,books] = await Promise.all([events({limit:'1'}),events({limit:'1','filter[event_type]':'book.read'})]);
                    if (disposed) return;
                    if (!Number.isSafeInteger(all.total) || !Number.isSafeInteger(books.total) || all.total < 0 || books.total < 0) throw new Error('Event counts could not be verified.');
                    scopedStats[0].textContent = String(all.total); scopedStats[1].textContent = String(books.total);
                } catch (error) { if (!disposed) statsProblem(sentence(error.message) + ' Refresh Home to retry.'); }
            })(),
        ]);
        if (!disposed) await renderSummary(scope.toLowerCase()).catch(() => {
            if (!disposed) statsStatus.textContent ||= 'Additional recorded stats are unavailable.';
        });
    };
    render().catch(error => {
        if (disposed) return;
        window.ChimHomeLocations?.unavailable();
        window.ChimHomeEventTypes?.select(null);
        window.ChimHomeWords?.select(null);
        window.ChimHomeSkyrimStats?.unavailable();
        status.dataset.state = 'error'; status.textContent = sentence(error.message) + ' Refresh Home to retry.';
        announce({scope: null, error: error.message});
        for (const selector of ['[data-world]','[data-dialogue]']) root.querySelector(selector).innerHTML = '<p data-state="error">Playthrough widgets unavailable.</p>';
        statsProblem('Playthrough counts unavailable.');
    });
})();
