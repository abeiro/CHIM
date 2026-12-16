/** Reads scoped generation attempts without sending requests or consuming queued dialogue. The Rate, Compare, Explain and
    rating summary buttons open the dialogs of roleplay-ratings.js, which alone sends changes or provider requests. */
(() => {
    'use strict';
    if (window.ChimEditorRedirecting) return;
    const content = document.querySelector('#roleplay-content');
    if (!window.ChimRoleplayActivity) {
        content.innerHTML = '<p class="error" role="alert">The Activity script did not load, so no responses were requested. Reload this page.</p>';
        return;
    }
    const {addTools, api, escape, loadFilters, openDetail, pagination, params, readPage, showError, unavailable, url, signal} = window.ChimRoleplayActivity;
    const limit = ['50','100','200'].includes(params.get('limit')) ? Number(params.get('limit')) : 50;
    const kinds = {prompt:'Prompt', response:'Response', http:'HTTP details'};
    // Only the three listed views exist; inherited names such as "__proto__" or "constructor" fall back to Response.
    const viewOf = view => typeof view === 'string' && Object.hasOwn(kinds, view) ? view : 'response';
    const validId = id => typeof id === 'string' && /^[1-9][0-9]{0,18}$/.test(id);
    const recorded = value => value !== null && value !== undefined && value !== '' && !(Array.isArray(value) && !value.length);
    const pretty = value => JSON.stringify(value, null, 2) ?? String(value);

    // Present message text as readable blocks while keeping the complete recorded request available below.
    const renderPrompt = (body, request, requestBody) => {
        const messages = Array.isArray(request?.messages) ? request.messages
            : Array.isArray(requestBody?.messages) ? requestBody.messages : [];
        if (!messages.length) {
            body.textContent = pretty({request, request_body:requestBody});
            return;
        }

        const prompt = document.createElement('div');
        prompt.className = 'response-prompt-view';
        body.replaceWith(prompt);
        const heading = document.createElement('h3');
        heading.textContent = 'Prompt messages';
        prompt.append(heading);
        for (const [index, message] of messages.entries()) {
            const block = document.createElement('section');
            const role = typeof message?.role === 'string' && message.role ? message.role : 'Message';
            block.className = 'response-prompt-message';
            block.dataset.role = role.toLowerCase();
            const label = document.createElement('h4');
            label.textContent = `${role} · ${index + 1}`;
            const content = document.createElement('pre');
            const messageContent = message?.content;
            content.textContent = typeof messageContent === 'string' ? messageContent : pretty(messageContent);
            block.append(label, content);
            const extra = Object.fromEntries(Object.entries(message ?? {}).filter(([key]) => !['role', 'content'].includes(key)));
            if (Object.keys(extra).length) {
                const details = document.createElement('details');
                const summary = document.createElement('summary');
                const data = document.createElement('pre');
                summary.textContent = 'Additional message data';
                data.textContent = pretty(extra);
                details.append(summary, data);
                block.append(details);
            }
            prompt.append(block);
        }

        const metadata = Object.fromEntries(Object.entries(request ?? {}).filter(([key]) => key !== 'messages'));
        const addJsonDetails = (label, value) => {
            if (!recorded(value)) return;
            const details = document.createElement('details');
            const summary = document.createElement('summary');
            const data = document.createElement('pre');
            summary.textContent = label;
            data.textContent = pretty(value);
            details.append(summary, data);
            prompt.append(details);
        };
        addJsonDetails('Request settings', metadata);
        addJsonDetails('Exact HTTP request body', requestBody);
    };

    // Put the generated text first; keep provider payloads and failure metadata expandable for troubleshooting.
    const renderResponse = (body, item) => {
        const response = typeof item.response_data?.message === 'string' && item.response_data.message
            ? item.response_data.message : item.response_content;
        let anchor = body;
        if (typeof response === 'string' && response) {
            const heading = document.createElement('h3');
            heading.textContent = 'LLM response';
            const answer = document.createElement('pre');
            answer.className = 'response-answer';
            answer.textContent = response;
            body.replaceWith(heading, answer);
            anchor = answer;
        } else {
            body.textContent = 'No response text was recorded for this attempt.';
        }

        const details = document.createElement('details');
        const summary = document.createElement('summary');
        const payload = document.createElement('pre');
        summary.textContent = 'Raw response details';
        payload.textContent = pretty({response_content:item.response_content, response_data:item.response_data, response_envelope:item.response_envelope, finish_reason:item.finish_reason, error_class:item.error_class, error_message:item.error_message});
        details.append(summary, payload);
        anchor.after(details);
    };

    // Rating is optional page furniture: without its script the list still reads as before.
    const ratings = window.ChimReplyRatings ?? null;
    // A replay row carries this status instead of its original's dialogue request status.
    const dialogueStatus = status => status === 'not_sent' ? 'Not sent to the game (replay)' : status;

    // Offer the exact displayed prompt for copying; without clipboard access the same text is selected for manual copying.
    const addCopy = (view, text) => {
        const copy = document.createElement('button');
        copy.type = 'button';
        copy.textContent = 'Copy prompt';
        view.actions.prepend(copy);
        let manual = null;
        copy.addEventListener('click', async () => {
            if (copy.disabled || !view.live()) return;
            copy.disabled = true;
            try {
                await navigator.clipboard.writeText(text);
                if (view.live()) view.status.textContent = 'Prompt copied.';
            } catch {
                if (!view.live()) return;
                if (!manual) {
                    manual = document.createElement('textarea');
                    manual.className = 'response-prompt-manual';
                    manual.readOnly = true;
                    manual.rows = 8;
                    manual.setAttribute('aria-label', 'Prompt text for manual copying');
                    manual.value = text;
                    view.node.append(manual);
                }
                view.status.textContent = 'Clipboard unavailable. Copy the selected prompt text manually.';
                manual.focus();
                manual.select();
            } finally {
                if (view.live()) copy.disabled = false;
            }
        });
    };

    // Recheck timeline membership on every detail read; a closed dialog cannot receive a late result.
    const openResponse = async (scope, id, requested, opener = null, global = false) => {
        const view = viewOf(requested);
        const kind = kinds[view];
        const valid = validId(id);
        const detailView = openDetail({title:valid ? kind + ' · Log #' + id : kind, loading:'Loading recorded detail…', record:valid ? {record:id, view} : null, scope, opener});
        try {
            if (!valid) throw new Error('Invalid response link.');
            const detail = global
                ? await api('/llm-request-log/roleplay/' + encodeURIComponent(id))
                : await api('/playthrough/' + encodeURIComponent(scope) + '/responses/' + encodeURIComponent(id));
            if (!detailView.live()) return;
            const item = detail.item;
            if (global ? String(item?.id) !== id : detail.playthrough_id !== scope || item?.id !== id) {
                throw new Error('The returned response does not match this timeline and log.');
            }
            if (kind === kinds.prompt && !recorded(item.request) && !recorded(item.request_body)) {
                detailView.status.textContent = 'No prompt was recorded for this attempt. A prompt the recorder left out cannot be recovered here.';
                return;
            }
            let text;
            if (kind === kinds.prompt) {
                text = JSON.stringify({request:item.request, request_body:item.request_body}, null, 2);
            } else if (kind === kinds.response) {
                text = JSON.stringify({response_content:item.response_content, response_data:item.response_data, response_envelope:item.response_envelope, finish_reason:item.finish_reason, error_class:item.error_class, error_message:item.error_message}, null, 2);
            } else {
                text = JSON.stringify({generation_status:item.status, dialogue_status:global ? 'Not checked for global requests' : dialogueStatus(detail.dialogue?.dialogue_status), driver:item.driver, model:item.model, connector_settings:item.connector_settings, http_status:item.http_status, duration_ms:item.duration_ms, created_at:item.created_at, finished_at:item.finished_at, request_id:detail.dialogue?.request_id ?? item.correlation_id, replay_of_id:item.replay_of_id, usage:item.usage, cost:item.cost}, null, 2);
            }
            if (kind === kinds.prompt) renderPrompt(detailView.body, item.request, item.request_body);
            else if (kind === kinds.response) renderResponse(detailView.body, item);
            else detailView.body.textContent = text;
            detailView.status.textContent = global
                ? 'Recorded private LLM request data. This global view does not confirm delivery or speech. No request was sent.'
                : 'Recorded private playthrough text. Generation and dialogue request states do not confirm delivery or speech. No request was sent.';
            if (kind === kinds.prompt) addCopy(detailView, text);
        } catch (error) { detailView.fail(error); }
    };

    const render = async () => {
        const catalog = await api('/llm-request-log/roleplay/purposes');
        if (!Array.isArray(catalog.purposes) || catalog.purposes.some(purpose => typeof purpose !== 'string')
            || typeof catalog.has_unlabelled !== 'boolean') throw new Error('The request-type list was invalid. Reload this page.');
        const requestType = params.get('request_type') ?? 'timeline';
        const purpose = requestType.startsWith('purpose:') ? requestType.slice('purpose:'.length) : null;
        if (requestType !== 'timeline' && requestType !== 'all' && requestType !== 'unlabelled'
            && (purpose === null || !catalog.purposes.includes(purpose))) {
            throw new Error('Invalid request type. Choose one of the listed types and retry.');
        }
        if (requestType === 'unlabelled' && !catalog.has_unlabelled) throw new Error('No unlabelled requests are available.');
        const global = requestType !== 'timeline';
        const typeOption = (value, label) => `<option value="${escape(value)}"${requestType === value ? ' selected' : ''}>${escape(label)}</option>`;
        const typeOptions = `<optgroup label="This save">${typeOption('timeline', 'Dialogue replies')}</optgroup>`
            + `<optgroup label="Every save and background task">${[
                typeOption('all', 'All requests'),
                ...(catalog.has_unlabelled ? [typeOption('unlabelled', 'No purpose recorded')] : []),
                ...catalog.purposes.map(value => typeOption('purpose:' + value, value)),
            ].join('')}</optgroup>`;
        const scope = await loadFilters(`<label>Show<select name="request_type">${typeOptions}</select></label>
            <label>Per page<select name="limit">${[50,100,200].map(size => `<option${size === limit ? ' selected' : ''}>${size}</option>`).join('')}</select></label>`, global);
        if (signal.aborted || (!global && !scope)) return;
        // Page links omit the open record and preserve the selected global purpose or playthrough.
        const pageUrl = (offset, detail = {}) => url({
            ...(scope ? {playthrough:scope} : {}),
            ...(requestType !== 'timeline' ? {request_type:requestType} : {}),
            limit:String(limit), offset:String(offset), ...detail
        });
        const incoming = validId(params.get('record')) ? {record:params.get('record'), view:viewOf(params.get('view'))} : {};
        const {result:list, offset} = await readPage(limit, async offset => {
            const query = new URLSearchParams({limit:String(limit), offset:String(offset)});
            if (purpose !== null) query.set('purpose', purpose);
            else if (requestType === 'unlabelled') query.set('unlabelled', '1');
            const list = global
                ? await api('/llm-request-log/roleplay?' + query)
                : await api('/playthrough/' + encodeURIComponent(scope) + '/responses?' + query);
            if (!global && list.playthrough_id !== scope) throw new Error('Responses outside the selected timeline were refused.');
            if (Array.isArray(list.items) && list.items.some(item => item === null || typeof item !== 'object' || Array.isArray(item))) {
                throw new Error('Invalid response list. Reload to try again.');
            }
            return list;
        }, offset => pageUrl(offset, incoming));
        if (signal.aborted) return;
        const missing = unavailable('Clean & export: not available', [
            ['Clean Response Log', 'Not available yet: clearing recorded attempts for a playthrough, with retention and recovery.'],
            ['Export Response Log', 'Not available yet: a complete export needs scope, redaction and size limits; prompts are private playthrough text.'],
            ['Oghma Topic column', 'Oghma retrieval provenance is not recorded for an attempt.'],
            ['Combined LLM/TTS timing', 'Only the LLM duration is recorded; TTS time is not joined to the attempt.'],
        ]);
        const activeRatings = global ? null : ratings;
        if (activeRatings) addTools('<button type="button" class="btn-sm" data-rating-tool="summary">Rating summary</button><button type="button" class="btn-sm" data-rating-tool="insight">Summarise my ratings…</button>');
        const viewButton = (index, view, label) => `<button type="button" class="btn-linklike" data-response-index="${index}" data-view="${view}">${label}</button>`;
        const ratingButton = (index, action, label) => `<button type="button" class="btn-linklike" data-rating-action="${action}" data-rating-index="${index}">${label}</button>`;
        // Rows show the UTC clock time large and the date and log ID small; the full recorded timestamp is the tooltip.
        const when = item => {
            const match = /^(\d{4}-\d{2}-\d{2})[T ](\d{2}:\d{2}:\d{2})/.exec(String(item.created_at ?? ''));
            const time = match ? match[2] : String(item.created_at ?? '');
            return `<span class="response-time" title="${escape(item.created_at)}">${escape(time)}</span>`
                + `<small>${match ? escape(match[1]) + ' · ' : ''}#${escape(item.log_id)}</small>`
                + (validId(item.replay_of_id) ? `<small class="reply-replay-mark">Replay of #${escape(item.replay_of_id)}</small>` : '');
        };
        // A coloured pill for the generation status; the dialogue request status is listed only when it says something else.
        const status = item => {
            const generation = String(item.generation_status ?? '');
            const dialogue = global ? null : dialogueStatus(item.dialogue_status);
            const tone = generation === 'completed' ? 'ok' : generation === 'failed' ? 'bad' : 'other';
            const title = 'Generation: ' + generation + (global ? '' : ' · Dialogue request: ' + (dialogue ?? 'none') + '. Neither confirms speech.');
            return `<span class="response-status response-status-${tone}" title="${escape(title)}">${escape(generation || 'unknown')}</span>`
                + `<small>${item.duration_ms === null ? 'Time not recorded' : escape(item.duration_ms) + ' ms'}</small>`
                + (!global && dialogue !== generation ? `<small>Dialogue: ${escape(dialogue ?? 'none')}</small>` : '');
        };
        const headings = ['Time (UTC)', 'Reply', 'Model', 'Status', ...(activeRatings ? ['Rating'] : [])];
        const row = (item, index) => `<tr>
            <td class="response-when">${when(item)}</td>
            <td class="response-reply"><span class="response-preview">${escape(item.response_preview) || '<span class="muted">No reply text</span>'}</span>
                <div class="response-actions">${viewButton(index, 'response', 'Response')}${viewButton(index, 'prompt', 'Prompt')}${viewButton(index, 'http', 'Details')}${global && ratings ? ratingButton(index, 'explain', 'Explain') : ''}</div></td>
            <td class="response-model">${escape(item.model)}<small class="activity-tag">${escape(item.purpose ?? 'no purpose')}</small></td>
            <td class="response-state">${status(item)}</td>
            ${activeRatings ? `<td class="reply-rating-cell"><button type="button" class="btn-linklike response-stars" data-rating-action="rate" data-rating-index="${index}" title="Rate this reply" aria-label="Rate log #${escape(item.log_id)}"><span data-rating-mark="${index}">${activeRatings.stars(item.rating)}</span></button>
                <div class="response-actions">${ratingButton(index, 'compare', 'Compare')}${ratingButton(index, 'explain', 'Explain')}</div></td>` : ''}
        </tr>`;
        const summary = `${list.items.length} of ${list.total} ${global ? 'requests from every save and background task' : 'replies'} · newest first`;
        content.innerHTML = `<div class="activity-pager">${pagination(global ? 'Request pages' : 'Response pages', offset, list.total, limit, pageUrl)}<p class="activity-summary">${summary}</p></div>
            ${list.items.length ? `<div class="table-container" tabindex="0" role="region" aria-label="${global ? 'Global LLM requests' : 'AI Responses'}"><table class="activity-table response-table"><thead><tr>${headings.map(label => `<th scope="col">${label}</th>`).join('')}</tr></thead><tbody>${list.items.map(row).join('')}</tbody></table></div>`
                : `<p class="activity-empty">${global ? 'No requests match this type.' : 'No generation attempts are recorded in this playthrough.'}</p>`}
            ${missing}`;
        const buttons = [...content.querySelectorAll('[data-response-index]')];
        for (const button of buttons) button.addEventListener('click', () => { openResponse(scope, list.items[Number(button.dataset.responseIndex)].log_id, button.dataset.view, button, global); });
        // A saved score updates its row in place; the comparison can rate rows that are not on this page.
        const showRating = (id, rating) => {
            const index = list.items.findIndex(item => item.log_id === id);
            const mark = !activeRatings || index < 0 ? null : content.querySelector('[data-rating-mark="' + index + '"]');
            if (!mark) return;
            list.items[index].rating = rating;
            mark.innerHTML = activeRatings.stars(rating);
        };
        for (const button of content.querySelectorAll('[data-rating-action]')) {
            button.addEventListener('click', () => {
                const item = list.items[Number(button.dataset.ratingIndex)];
                if (button.dataset.ratingAction === 'explain' && ratings) ratings.openExplain(scope, item, button, global);
                else if (button.dataset.ratingAction === 'rate' && activeRatings) activeRatings.openRate(scope, item, button, showRating);
                else if (button.dataset.ratingAction === 'compare' && activeRatings) activeRatings.openCompare(scope, item, button, showRating);
            });
        }
        for (const button of document.querySelectorAll('#activity-filters [data-rating-tool]')) {
            button.addEventListener('click', () => { button.dataset.ratingTool === 'summary' ? activeRatings.openSummary(scope, button) : activeRatings.openInsight(scope, button); });
        }
        if (params.has('record')) {
            const id = params.get('record');
            const view = viewOf(params.get('view'));
            await openResponse(scope, id, view, buttons.find(button => button.dataset.view === view && list.items[Number(button.dataset.responseIndex)].log_id === id) ?? null, global);
        }
    };
    render().catch(showError);
})();
