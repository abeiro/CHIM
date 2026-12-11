/**
 * Settings → Models (Global page; tab key global-connectors), laid out like API Keys: Chat, Background and Other connectors sections with one
 * compact row per route (icon · label · current connector · Choose…). Every editable route is one of the shared Global
 * setting rows that settings.js renders and wires, so drafts, the saved-value guards, Reset, the finder and Save All
 * behave as on every other row; only their help text is folded away here. This view has no presets, import or export.
 *
 * Chat shows the active chat mode, Rotate chat models, one Global row per chat mode (Standard, Fast, Powerful, Experimental), then Director
 * Mode and its own connector. Saving a chat mode's Global row makes that mode Global at once; clearing it restores the
 * existing inheritance. A clean chat row shows the model the server reports for its mode (llm_routing.conversation),
 * which on an existing installation may still be the default profile's slot; a drafted row previews its draft.
 *
 * Background shows the Small, Large and Decisions defaults, each followed by its own collapsed Overrides (Small: player
 * respeech; Large: middle-term memory, biography, dynamic biography, Background Life, quest creation, event summaries;
 * Decisions: its switches, the JEV subroutes and relationship evaluation). The legacy fallback connectors (Default
 * background, Characters & World) have no row anywhere; their stored values are left alone. Nothing is a shared catch-all.
 * Every model route is placed here. A route a server places in another category keeps its row there, and this view
 * shows a mirror whose Choose button stages a draft in the owner's row. The Player voice is only summarised here.
 *
 * Other connectors is one section: speech input, NPC voice (with the Player voice summary) and NPC vision. The
 * pronunciation rows follow under their own Voice heading.
 *
 * The typed picker writes the chosen connector ID into the row's own control and fires its input and change events;
 * "Not set" presses the row's Reset, and "Off" chooses the row's explicit 0. Nothing is written until Save All.
 * Connector lists carry only ID, label, model or driver; record IDs are never shown, and no endpoint, key reference or
 * credential is read or shown.
 *
 * The current value is worked out from the values on the page, drafts included: an explicit choice or a saved Off wins,
 * then the workload group default (when this server offers it and it is set), then the existing fallback.
 */
window.ChimSettingsConnectors = (() => {
    'use strict';
    const escape = (value) => String(value ?? '').replace(/[&<>"']/g, (c) => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
    // Record IDs are never shown: a connector reads as its label, an unnamed one by its model, driver or type.
    const clean = (value) => typeof value === 'string' ? value.trim() : '';
    const connectorName = (item, type = '') => clean(item?.label) || (clean(item?.model) || clean(item?.driver)
        ? `Unnamed · ${clean(item?.model) || clean(item?.driver)}` : `Unnamed ${TYPES[type] ? TYPES[type].name + ' ' : ''}connector`);
    const TYPES = {
        llm:{name:'LLM',page:'llm'},
        stt:{name:'STT',page:'sttcfg'},
        itt:{name:'ITT',page:'ittcfg'},
        tts:{name:'TTS',page:'ttscfg'},
    };
    const SMALL = 'llm.background.small_connector_id', LARGE = 'llm.background.large_connector_id';
    const STANDARD = 'dialogue.connector.standard', DIRECTOR = 'llm.director_connector_id', DECISIONS = 'llm.decisions_connector_id';
    const RESPEECH = 'llm.player_respeech_connector_id', AUTO_CHAT = 'llm.player_auto_chat_connector_id';
    const MIDDLE = 'memory.middle_term.llm_connector_id', BIO = 'biography.generation.connector_id', BGL = 'bgl.llm_connector_id';
    const QUEST_CREATION = 'quest.creation.connector_id', QUEST_ENGINE = 'quest.engine.connector_id';
    const SCENE = 'scene.classifier.connector_id', TARGET = 'speech.target_connector_id', LORE = 'oghma.routing_connector_id';
    const RELATIONSHIP = 'relationship.evaluation.connector_id', STT = 'stt.connector_id', NPC_TTS = 'tts.npc_connector_id';
    const VISION = 'vision.connector_id', DYNAMIC = 'dynamic-biography', ACTION_FALLBACK = 'llm.action_fallback_connector_id';
    const CHAT_FALLBACK = 'llm.dialogue_fallback_connector_id', FIRST_TEXT = 'llm.dialogue_first_text_seconds';
    const CHAT = [STANDARD,'dialogue.connector.fast','dialogue.connector.powerful','dialogue.connector.experimental'];
    // [type, short name, fallback steps (each read for its own value only, in order), what applies when none is set].
    // The steps follow the runtime readers (ConfigManager::resolveTaskConnector, EntityEditor's task summaries), minus the
    // legacy fallback connectors, which this view never names.
    const route = (type, short, steps, end, extra = {}) => ({type,short,steps,end,...extra});
    const ROUTES = {
        [STANDARD]:route('llm','Standard chat',[],'Not selected'),
        'dialogue.connector.fast':route('llm','Fast chat',[STANDARD],'Not selected'),
        'dialogue.connector.powerful':route('llm','Powerful chat',[STANDARD],'Not selected'),
        'dialogue.connector.experimental':route('llm','Experimental chat',[STANDARD],'Not selected'),
        [CHAT_FALLBACK]:route('llm','Chat fallback',[],'Not selected: profile fallbacks only'),
        [DIRECTOR]:route('llm','Director',[],'Not selected: Director Mode needs its own model'),
        [SMALL]:route('llm','Small default',[],'Not selected: tasks keep their current fallback'),
        [LARGE]:route('llm','Large default',[],'Not selected: tasks keep their current fallback'),
        [RESPEECH]:route('llm','Player respeech',[SMALL],'Not selected'),
        [AUTO_CHAT]:route('llm','Auto Chat',[SMALL],'Not selected'),
        [MIDDLE]:route('llm','Middle-term memory',[LARGE],'Off (built-in default)'),
        [BIO]:route('llm','Biography generation',[LARGE],'Not selected'),
        [DYNAMIC]:route('llm','Dynamic biography',[LARGE],'Not selected: no dynamic biography updates',{virtual:true}),
        [BGL]:route('llm','Background Life',[LARGE],'Off (built-in default)'),
        [QUEST_CREATION]:route('llm','Quest creation',[LARGE],'Not selected: Generate Draft is unavailable'),
        // `jev`: only JEV connectors are listed (settings.js supplies them per route).
        [DECISIONS]:route('llm','Dialogue actions',[],'Off',{jev:true}),
        [ACTION_FALLBACK]:route('llm','Two-step actions chat fallback',[],'Not selected: no chat fallback'),
        [SCENE]:route('llm','Scene classification',[DECISIONS],'Not selected: no scene cue',{jev:true}),
        [TARGET]:route('llm','Voice targeting',[],'Not selected: local targeting only',{jev:true}),
        [LORE]:route('llm','Lore topic routing',[],'Not selected: built-in matching only',{jev:true}),
        [RELATIONSHIP]:route('llm','Relationship evaluation',[],'Not selected'),
        [QUEST_ENGINE]:route('llm','Quest Engine',[DECISIONS],'Off',{jev:true}),
        [STT]:route('stt','Speech input',[],'Off (built-in default)'),
        [NPC_TTS]:route('tts','NPC voice',[],'Not selected',{profile:true}),
        [VISION]:route('itt','NPC vision',[],'Not selected: vision disabled',{profile:true}),
    };
    const domId = (key) => String(key).replace(/[^a-z0-9]+/gi,'-');
    // Decorative row icons (aria-hidden), one per route: the donor icon where Settings already has one (chat modes,
    // Director, Decisions, memory, scene, Lore, Background Life, relationship, NPC voice), otherwise a plain emoji.
    const ICONS = {
        [STANDARD]:'🕹️','dialogue.connector.fast':'🏃','dialogue.connector.powerful':'💪','dialogue.connector.experimental':'🧪',
        [DIRECTOR]:'🎬','director.enabled':'🎬',[SMALL]:'🪶',[LARGE]:'🏋️',[DECISIONS]:'⚖️',[ACTION_FALLBACK]:'🛟','llm.action_fallback_always':'🔁',[CHAT_FALLBACK]:'🛟',[FIRST_TEXT]:'⏳',
        [RESPEECH]:'🦜',[AUTO_CHAT]:'✒️',[MIDDLE]:'🧠',[BIO]:'📜',[DYNAMIC]:'✍️',[BGL]:'⏱️',[QUEST_CREATION]:'🗺️',
        [SCENE]:'🎭',[TARGET]:'🎯',[LORE]:'📖',[RELATIONSHIP]:'🔗',[QUEST_ENGINE]:'⚙️',
        [STT]:'🎙️',[NPC_TTS]:'🔊',[VISION]:'👁️','llm.conversation_mode':'💬','dialogue.connector.rotate':'🎲','player-voice':'🗣️','event-summaries':'📝',
    };
    // Picker: the modality beside the type badge; a connector option shows its driver's initial, else its modality.
    const TYPE_ICONS = {llm:'💭',stt:'🎙️',tts:'🔊',itt:'👁️'};
    const SPECIAL_ICONS = {off:'⊘',unset:'↺',missing:'!'};
    const iconHtml = (key) => ICONS[key] ? `<span class="provider-icon cx-icon" aria-hidden="true">${ICONS[key]}</span>` : '';
    // Swaps the shared row's generic icon for the route's own (rows are plain HTML strings from settings.js).
    const withIcon = (key, html) => html && ICONS[key]
        ? html.replace(/<span class="provider-icon" aria-hidden="true">[^<]*<\/span>/,iconHtml(key)) : html;
    const optionIcon = (item, type) => {
        if (item.kind !== 'record') return {text:SPECIAL_ICONS[item.kind] || '',mono:false};
        const initial = [...clean(item.driver)].find((c) => /[\p{L}\p{N}]/u.test(c));
        return initial ? {text:initial.toUpperCase(),mono:true} : {text:TYPE_ICONS[type] || '',mono:false};
    };

    /**
     * The Connectors category body. `ctx.take(key)` renders a Global row once and returns '' for a key this server
     * does not offer (or one already placed); settings.js renders any remaining Connectors rows in ordinary cards after it.
     */
    function layout(ctx) {
        const {has, connectors, memoryRows, uiBase, ittRead} = ctx;
        // Route rows carry the route's icon; other rows (thresholds) keep theirs hidden.
        const take = (key) => withIcon(key,ctx.take(key));
        // Old bookmark targets (#group-global-global-connectors-…, #cx-h-…) stay on the page.
        const anchor = (id) => `<span id="${escape(id)}" class="cx-anchor"></span>`;
        const legacyAnchor = (name) => anchor('group-global-global-connectors-' + name);
        // A compact row that is not a setting form: label · value · optional control.
        const line = (icon, label, value, control = '', extra = '', kind = '') => `<div class="cx-row${kind}"${extra}><span class="provider-title cx-title">${iconHtml(icon)}<span class="setting-label">${escape(label)}</span></span>`
            + `<div class="setting-control">${value}${control ? `<span class="setting-actions">${control}</span>` : ''}</div></div>`;
        // A mirror of a row edited in another category; its Choose button stages a draft in that row.
        const mirror = (key) => has(key) ? line(key,ROUTES[key].short,`<span class="cx-current" data-cx-value id="cx-mirror-value-${domId(key)}"></span>`,
            `<button type="button" class="setting-action cx-choose" data-cx-choose="${escape(key)}" aria-haspopup="dialog" aria-describedby="cx-mirror-value-${domId(key)}">Choose…</button>`,
            ` data-cx-mirror="${escape(key)}"`,' cx-mirror') : '';
        // A route's own row when Connectors holds it, else a mirror of its owner row.
        const placed = (key) => take(key) || mirror(key);
        const dynamicRow = line(DYNAMIC,'Dynamic biography','<span class="cx-current" data-cx-value title="No connector of its own: uses Large default"></span>','',` data-cx-info="${DYNAMIC}"`);
        const notOffered = (key, label) => line(key,label,'<span class="cx-current is-muted">Not offered</span>');
        const rowsIn = (body) => body.replace(/<span id="[^"]*" class="cx-anchor"><\/span>/g,'').trim() !== '';
        // `context` is read before the title by screen readers only, so the "Overrides" summaries stay distinct.
        // `is-collapsible` lets settings.js open the disclosure around a draft left by a failed Save All.
        const more = (section, title, body, context = '', note = '') => rowsIn(body)
            ? `<details class="cx-more is-collapsible" data-cx-section="${section}"><summary><span class="cx-more-title">${context ? `<span class="visually-hidden">${escape(context)} </span>` : ''}${escape(title)}</span><span class="cx-state" data-cx-state></span></summary>`
                + `<div class="cx-rows">${note ? `<p class="cx-note cx-more-note">${escape(note)}</p>` : ''}${body}</div></details>`
            : body;
        const section = (id, title, body, extra = '') => `<section class="content-section cx-list" aria-labelledby="${id}">`
            + `<h2 class="settings-group-title" id="${id}">${escape(title)}</h2>${extra}<div class="cx-rows">${body}</div></section>`;
        const manageLink = (type) => `<a data-settings-destination href="${escape(uiBase)}/configuration?tab=${TYPES[type].page}">${escape(TYPES[type].name)} connectors</a>`;
        const manage = (...types) => `<p class="cx-foot">${types.map(manageLink).join(' · ')}</p>`;
        // One wrapper per modality: old #cx-panel-… links and ?connector_type=… bookmarks still find a route's group.
        const group = (type, body, kind = 'cx-group') => `<div class="${kind}" id="cx-panel-${type}" data-connector-type="${type}">${body}</div>`;

        // LLM › Chat: one Global row per chat mode, then Director Mode with its own connector.
        // Rotate chat models follows the mode row; on a server that places it elsewhere, a note under the mode row names it.
        const rotateRow = take('dialogue.connector.rotate');
        const rotateNote = !rotateRow && has('dialogue.connector.rotate') ? `<p class="cx-note" data-cx-rotate-note>Rotate uses one configured chat model for each exchange where `
            + `<a data-settings-destination href="${escape(uiBase)}/configuration?tab=settings&amp;settings_tab=prompt-rechat#setting-global-dialogue-connector-rotate">Rotate chat models</a> is on, and Standard elsewhere.</p>` : '';
        // A reply whose chat model fails, or is silent past the deadline, tries the profile's fallback, else this one.
        const chat = take('llm.conversation_mode') + rotateRow + rotateNote + CHAT.map(take).join('') + take(CHAT_FALLBACK) + take(FIRST_TEXT)
            + legacyAnchor('Director-Mode') + take('director.enabled') + take(DIRECTOR);

        // LLM › Background: each workload default is followed by its own Overrides. Nothing here is a shared catch-all.
        const overrides = (sectionId, context, body, note = '') => more(sectionId,'Overrides',body,context,note);
        const small = anchor('cx-h-small') + (has(SMALL) ? take(SMALL) : notOffered(SMALL,'Small default'))
            + overrides('small-overrides','Small default',take(RESPEECH) + take(AUTO_CHAT));
        const large = anchor('cx-h-large') + (has(LARGE) ? take(LARGE) : notOffered(LARGE,'Large default'))
            + overrides('large-overrides','Large default',placed(MIDDLE) + placed(BIO) + dynamicRow + placed(BGL)
                + legacyAnchor('Quest-creation') + take(QUEST_CREATION)
                + (memoryRows || '').replace('<div class="provider-head provider-title">','$&' + iconHtml('event-summaries')));
        // Global JEV-only. Scene classification and Quest Engine use Dialogue actions when empty; the others do not.
        const decisions = anchor('cx-h-decisions') + legacyAnchor('Decisions') + take(DECISIONS) + take(ACTION_FALLBACK) + take('llm.action_fallback_always')
            + overrides('decision-overrides','Dialogue actions',take('decisions.enabled') + take('decisions.confidence_floor') + take('quest.dialogue_intent.enabled')
                + legacyAnchor('Scene-classification') + take('scene.classifier.enabled') + take(SCENE)
                + legacyAnchor('Voice-targeting') + take(TARGET) + placed(LORE)
                + legacyAnchor('Quest-Engine') + take(QUEST_ENGINE)
                + legacyAnchor('Relationship-evaluation') + take('relationship.evaluation.enabled') + take(RELATIONSHIP));
        // Old #cx-h-fallback links land at the end of Background; the legacy fallback rows are gone.
        const fallbacks = anchor('cx-h-fallback');
        const llm = section('cx-h-dialogue','Chat',chat,legacyAnchor('Chat-models'))
            + section('cx-h-background','Background',small + large + decisions + fallbacks,legacyAnchor('Task-connectors'));

        // Other connectors: speech input, NPC voice and NPC vision in one section; the old section anchors stay.
        const stt = anchor('cx-h-stt') + legacyAnchor('Speech-input') + take(STT);
        const itt = anchor('cx-h-itt') + placed(VISION)
            + (ittRead ? '' : `<p class="cx-note" role="note">Vision connector names are unavailable.</p>`);
        const player = connectors?.['Player voice'] ? line('player-voice','Player voice',`<span class="cx-current is-muted" data-summary="Player voice">${escape(ctx.statusText(connectors['Player voice']))}</span>`,
            `<a class="cx-link" data-settings-destination href="${escape(uiBase)}/configuration?tab=player" aria-label="Open the Player page">Player</a>`,' data-cx-readonly') : '';
        const tts = anchor('cx-h-tts') + legacyAnchor('NPC-voice-pronunciation') + take(NPC_TTS) + player;
        // Voice: the pronunciation rows under their own heading after Other connectors.
        const pronunciation = take('tts.pronunciation.rules') + take('tts.pronunciation.defaults');
        const voice = rowsIn(pronunciation) ? section('cx-h-voice','Voice',pronunciation) : '';
        const other = section('cx-h-other','Other connectors',group('stt',stt) + group('tts',tts) + group('itt',itt)) + manage('stt','tts','itt') + voice;

        return `<div class="cx-root" data-cx-root>${group('llm',llm + manage('llm'),'cx-panel')}${other}
            <p class="cx-live" data-cx-live role="status" aria-live="polite"></p></div>`;
    }

    /** Binds mirrors, current values and the typed picker after settings.js has wired every row. */
    function wire(ctx) {
        const {container, entryOf, choices, itt, zeroOff, settingLabel, settingTab, categories, activate} = ctx;
        const root = container.querySelector('[data-cx-root]');
        if (!root) return {sync:() => {}, dispose:() => {}};
        const live = root.querySelector('[data-cx-live]');
        let sayTimer = 0;
        const say = (text) => { live.textContent = ''; clearTimeout(sayTimer); sayTimer = setTimeout(() => { live.textContent = text; }, 30); };
        const lists = {llm:choices?.llm || [], stt:choices?.['stt.connector_id'] || [], tts:choices?.['player.tts_connector_id'] || [], itt:itt?.items || []};
        // The ITT list comes from its own read; when that failed, saved values are never called missing.
        const known = {llm:Array.isArray(choices?.llm),stt:Array.isArray(choices?.['stt.connector_id']),tts:Array.isArray(choices?.['player.tts_connector_id']),itt:Boolean(itt)};
        // A JEV route lists only JEV connectors; its saved non-JEV ID reads "Choose a JEV connector" and is kept as is.
        const jevList = (key) => { const list = ROUTES[key]?.jev ? ctx.jevChoices?.(key) : null; return Array.isArray(list) ? list : null; };
        const listOf = (key) => jevList(key) || lists[ROUTES[key].type];
        const isJev = (key) => Boolean(jevList(key));
        const record = (key, id) => listOf(key).find((item) => Number(item.id) === Number(id)) || null;
        const missing = (key, id) => known[ROUTES[key].type] && !record(key,id);
        const nameOf = (key, id) => { const item = record(key,id); return item ? connectorName(item,ROUTES[key].type)
            : missing(key,id) ? (isJev(key) ? 'Choose a JEV connector' : 'Missing connector') : 'Saved connector (list unavailable)'; };
        // A route's one Global row (rendered once by settings.js, in Connectors or in its owner category).
        const formOf = (key) => [...container.querySelectorAll('form[data-scope="global"][data-key]')].find((form) => form.dataset.key === key && !form.closest('[data-relocated]')) || null;
        const labelOf = (key) => ROUTES[key]?.short || settingLabel(key);
        const dirty = (key) => Boolean(formOf(key)?.classList.contains('is-dirty'));

        // One route's own state, as its row shows it now (drafts included).
        const own = (key) => {
            const form = formOf(key);
            if (!form) return {state:'absent'};
            if (form.elements.mode.value !== 'override') {
                const fallback = entryOf(key)?.default;
                return Number.isSafeInteger(fallback) && fallback > 0 ? {state:'default',id:fallback,form} : {state:'unset',form};
            }
            const text = String(form.elements.value.value).trim();
            if (!/^[0-9]+$/.test(text)) return {state:'invalid',form};
            const id = Number(text);
            if (id === 0) return zeroOff.has(key) ? {state:'off',form} : {state:'invalid',form};
            return {state:'set',id,form};
        };
        const resolve = (key) => {
            const spec = ROUTES[key];
            const first = spec.virtual ? {state:'unset'} : own(key);
            if (['set','default'].includes(first.state)) return {state:first.state,id:first.id,supplier:key};
            if (['off','invalid','absent'].includes(first.state)) return {state:first.state,supplier:key};
            for (const step of spec.steps) {
                const next = own(step);
                // A group default this server does not offer is skipped: the existing fallback decides.
                if (next.state === 'absent') continue;
                if (['set','default'].includes(next.state)) return {state:'inherited',id:next.id,supplier:step};
                if (next.state === 'invalid' && step !== SMALL && step !== LARGE) return {state:'invalid',supplier:step};
            }
            return {state:'end',text:spec.end};
        };
        // Chat modes: the server's effective model while the row and the row it inherits from are clean (no draft).
        const SLOT = {[STANDARD]:'llm_primary_id','dialogue.connector.fast':'llm_secondary_id','dialogue.connector.powerful':'llm_tertiary_id','dialogue.connector.experimental':'llm_quaternary_id'};
        const SOURCE = {default_profile:'default profile',profile:'default profile',npc_defaults:'kept NPC exception',default:'built-in default',fallback:'built-in fallback'};
        const effective = (key) => {
            if (!SLOT[key] || [key,...ROUTES[key].steps].some(dirty)) return null;
            const item = ctx.chatEffective?.(SLOT[key]);
            if (!item || typeof item !== 'object') return null;
            const from = 'dialogue.connector.' + item.effective_mode;
            const note = [ROUTES[from] && from !== key ? 'via ' + labelOf(from) : '',SOURCE[item.source] || ''].filter(Boolean).join(', ');
            if (item.invalid) return {text:'Invalid',note:note || 'choose again',tone:'bad'};
            const id = Number(item.connector_id);
            if (!Number.isSafeInteger(id) || id <= 0) return {text:'Not set',tone:'muted'};
            const listed = record(key,id);
            if (item.missing || (!listed && known.llm)) return {text:'Missing connector',note,tone:'bad'};
            return {text:listed ? connectorName(listed,'llm') : connectorName(item,'llm'),note,tone:note ? 'muted' : ''};
        };
        // The current value in a few words: {text, note, tone}. `note` says where an inherited value comes from.
        const brief = (key) => {
            const shown = effective(key);
            if (shown) return shown;
            const res = resolve(key);
            const bad = res.id !== undefined && missing(res.supplier,res.id);
            if (res.state === 'set') return {text:nameOf(key,res.id),tone:bad ? 'bad' : ''};
            if (res.state === 'default') return {text:nameOf(key,res.id),note:'default',tone:bad ? 'bad' : 'muted'};
            if (res.state === 'inherited') return {text:nameOf(res.supplier,res.id),note:'via ' + labelOf(res.supplier),tone:bad ? 'bad' : 'muted'};
            if (res.state === 'off') return {text:'Off',tone:'muted'};
            if (res.state === 'invalid') return {text:'Invalid',note:res.supplier !== key ? 'in ' + labelOf(res.supplier) : 'choose again',tone:'bad'};
            if (res.state === 'absent') return {text:'Not offered',tone:'muted'};
            return {text:/^Off/.test(res.text) ? 'Off' : 'Not set',tone:'muted'};
        };
        const words = (key) => { const {text, note} = brief(key); return note ? `${text} (${note})` : text; };
        const paint = (box, key, isDirty) => {
            const {text, note = '', tone = ''} = brief(key);
            box.replaceChildren(text);
            if (note) box.append(Object.assign(document.createElement('span'),{className:'cx-via',textContent:' · ' + note}));
            if (isDirty) box.append(Object.assign(document.createElement('span'),{className:'cx-dot',title:'Unsaved'}),
                Object.assign(document.createElement('span'),{className:'visually-hidden',textContent:' (unsaved)'}));
            box.classList.toggle('is-bad',tone === 'bad');
            box.classList.toggle('is-muted',tone === 'muted');
            box.title = (unsetText(key) || words(key)) + (isDirty ? ' · unsaved, Save All to keep it' : '');
        };

        // One Choose button on every connector row of this page, including owner rows in other categories.
        for (const key of Object.keys(ROUTES)) {
            const form = formOf(key);
            if (!form || ROUTES[key].virtual) continue;
            const actions = form.querySelector('[data-actions]');
            if (actions && !actions.querySelector('[data-cx-choose]')) {
                const button = document.createElement('button');
                button.type = 'button'; button.className = 'setting-action cx-choose'; button.dataset.cxChoose = key; button.textContent = 'Choose…';
                button.setAttribute('aria-haspopup','dialog');
                button.setAttribute('aria-label',`Choose ${TYPES[ROUTES[key].type].name} connector for ${settingLabel(key)}`);
                actions.prepend(button);
            }
            // In Connectors the picker's "Not set" stands in for Reset, which stays in the row for drafts.
            if (form.closest('[data-cx-root]')) form.classList.add('cx-picked');
        }
        // Where the type's list is known, the native select stays as the row's value holder (drafts, Reset and
        // Save All read it) but is visually replaced by the current value and Choose…. Focus sent to it
        // (label click, finder, deep link, failed save) moves to Choose.
        for (const key of Object.keys(ROUTES)) {
            const form = formOf(key), chooseButton = form?.querySelector(`[data-cx-choose="${CSS.escape(key)}"]`);
            const control = form?.elements.value, wrap = control?.closest('.setting-value');
            if (!chooseButton || !wrap || control.tagName !== 'SELECT' || !known[ROUTES[key].type] || form.querySelector('[data-cx-current]')) continue;
            wrap.classList.add('cx-native');
            control.tabIndex = -1;
            control.setAttribute('aria-hidden','true');
            const current = document.createElement('span');
            current.className = 'cx-current'; current.dataset.cxCurrent = key; current.id = 'cx-current-' + domId(key);
            wrap.after(current);
            chooseButton.setAttribute('aria-describedby',[current.id,control.getAttribute('aria-describedby')].filter(Boolean).join(' '));
            control.addEventListener('focus',() => { if (!chooseButton.disabled) chooseButton.focus(); });
        }
        for (const button of root.querySelectorAll('.cx-mirror [data-cx-choose]')) {
            button.setAttribute('aria-label',`Choose ${TYPES[ROUTES[button.dataset.cxChoose].type].name} connector for ${settingLabel(button.dataset.cxChoose)}`);
        }

        const sync = () => {
            for (const box of container.querySelectorAll('[data-cx-current]')) paint(box,box.dataset.cxCurrent,dirty(box.dataset.cxCurrent));
            for (const box of root.querySelectorAll('[data-cx-mirror],[data-cx-info]')) {
                const key = box.dataset.cxMirror || box.dataset.cxInfo, isDirty = dirty(key);
                paint(box.querySelector('[data-cx-value]'),key,isDirty);
                box.classList.toggle('is-dirty',isDirty);
            }
            // A closed disclosure still says when it holds an unsaved draft or a problem.
            for (const details of root.querySelectorAll('details[data-cx-section]')) {
                const state = details.querySelector(':scope > summary [data-cx-state]');
                if (!state) continue;
                const changed = Boolean(details.querySelector('form.is-dirty, .cx-mirror.is-dirty'));
                // A save error or a stored invalid value is a problem; "Saving…" and "Saved." are not.
                const problem = Boolean(details.querySelector('.cx-current.is-bad, .setting-jev-status:not([hidden])'))
                    || [...details.querySelectorAll('.setting-status')].some((status) => !['','Saving…','Saved.'].includes(status.textContent.trim()));
                state.replaceChildren(...[changed && Object.assign(document.createElement('span'),{className:'cx-state-dirty',textContent:'unsaved'}),
                    problem && Object.assign(document.createElement('span'),{className:'cx-state-bad',textContent:'check'})].filter(Boolean));
            }
        };
        let scheduled = 0;
        const schedule = () => { if (!scheduled) scheduled = setTimeout(() => { scheduled = 0; sync(); }, 0); };
        for (const type of ['input','change','click']) container.addEventListener(type,schedule);
        // Save and Reset change a row's state without an input event; its dirty mark and status tell the values.
        const watched = (item) => {
            const node = item.target.nodeType === Node.TEXT_NODE ? item.target.parentElement : item.target;
            return node?.tagName === 'FORM' || Boolean(node?.closest?.('[data-status],[data-summary],[data-jev-status]'));
        };
        const observer = new MutationObserver((records) => { if (records.some(watched)) schedule(); });
        observer.observe(container,{subtree:true,attributes:true,attributeFilter:['class','hidden'],childList:true,characterData:true});

        const openAround = (element) => { for (let card = element.closest('details'); card; card = card.parentElement?.closest('details')) card.open = true; };
        const query = new URLSearchParams(window.location.search).get('connector_type');
        let hashTarget = null;
        try { hashTarget = window.location.hash.length > 1 ? document.getElementById(decodeURIComponent(window.location.hash.slice(1))) : null; } catch { hashTarget = null; }
        // Old ?connector_type=… bookmarks (from the former type tabs) scroll to that modality's group.
        const queryGroup = !hashTarget && TYPES[query] && query !== 'llm' ? root.querySelector(`[data-connector-type="${query}"]`) : null;
        if (hashTarget && root.contains(hashTarget)) {
            openAround(hashTarget);
            const form = hashTarget.closest('form');
            requestAnimationFrame(() => {
                hashTarget.scrollIntoView({block:form ? 'center' : 'start'});
                form?.querySelector('[data-cx-choose]')?.focus({preventScroll:true});
            });
        } else if (queryGroup) {
            if (categories['global-connectors']) activate('global-connectors');
            requestAnimationFrame(() => queryGroup.scrollIntoView({block:'start'}));
        }

        // The typed picker: a modal combobox over a listbox of one connector type.
        const dialog = document.createElement('dialog');
        dialog.className = 'chim-settings cx-picker';
        dialog.setAttribute('aria-labelledby','cx-picker-title');
        dialog.setAttribute('aria-describedby','cx-picker-scope');
        dialog.innerHTML = '<div class="cx-picker-head"><span class="cx-type-badge"><span class="cx-badge-icon" aria-hidden="true" data-cx-badge-icon></span><span data-cx-badge></span></span><h2 id="cx-picker-title"></h2></div>'
            + '<p class="cx-picker-scope" id="cx-picker-scope"></p>'
            + '<label class="visually-hidden" for="cx-picker-search">Search by name, model or driver</label>'
            + '<input type="search" id="cx-picker-search" class="cx-picker-search" role="combobox" aria-expanded="true" aria-controls="cx-picker-list" aria-autocomplete="list" aria-describedby="cx-picker-count" autocomplete="off" spellcheck="false" placeholder="Search name, model or driver">'
            + '<p class="cx-picker-count" id="cx-picker-count" role="status"></p>'
            + '<ul class="cx-picker-list" id="cx-picker-list" role="listbox" aria-label="Connectors"></ul>'
            + '<div class="cx-picker-foot"><span aria-hidden="true">↑ ↓ · Enter · Esc</span><button type="button" data-cx-close>Cancel</button></div>';
        container.append(dialog);
        const search = dialog.querySelector('input'), list = dialog.querySelector('ul'), count = dialog.querySelector('#cx-picker-count');
        let key = null, opener = null, options = [], activeIndex = -1;
        const savedOf = (target) => {
            const entry = entryOf(target);
            return entry?.override?.present ? Number(entry.override.value) : null;
        };
        // What an empty choice means for a route now.
        // Chat modes: an upgraded database (not marked Global-only) keeps its previous dialogue routing while a mode is
        // unset; a fresh one sends the other modes to Standard.
        const unsetMeaning = (target) => {
            const spec = ROUTES[target];
            if (CHAT.includes(target) && !ctx.globalOnly) return 'Use the previous route';
            if (CHAT.includes(target) && target !== STANDARD) {
                const standard = own(STANDARD);
                return standard.state === 'set' ? 'Use Standard: ' + nameOf(STANDARD,standard.id) : 'Use Standard';
            }
            for (const step of spec.steps) {
                const next = own(step);
                if (next.state === 'absent') continue;
                if (['set','default'].includes(next.state)) return `Uses ${labelOf(step)}: ${nameOf(step,next.id)}`;
                if (next.state === 'invalid') return `${labelOf(step)} holds an invalid value`;
            }
            const fallback = entryOf(target)?.default;
            if (Number.isSafeInteger(fallback) && fallback > 0) return 'Built-in default: ' + nameOf(target,fallback);
            return spec.end;
        };
        const unsetText = (target) => ROUTES[target].virtual || ['unset','default'].includes(own(target).state) ? unsetMeaning(target) : '';
        const setActive = (index) => {
            activeIndex = index;
            for (const item of list.querySelectorAll('.is-active')) item.classList.remove('is-active');
            const chosen = options[index];
            if (!chosen) { search.removeAttribute('aria-activedescendant'); return; }
            const element = document.getElementById(chosen.id);
            element.classList.add('is-active');
            search.setAttribute('aria-activedescendant',chosen.id);
            element.scrollIntoView({block:'nearest'});
        };
        const render = (keepActive) => {
            const spec = ROUTES[key], mine = own(key), saved = savedOf(key);
            const terms = search.value.trim().toLowerCase().split(/\s+/).filter(Boolean);
            const matches = (text) => terms.every((term) => text.toLowerCase().includes(term));
            options = [];
            let html = '';
            const option = (item, heading) => {
                const id = 'cx-opt-' + options.length;
                options.push({...item,id});
                const icon = optionIcon(item,spec.type);
                const tags = [item.current ? '<span class="cx-tag is-current">Current</span>' : '', item.saved ? '<span class="cx-tag">Saved</span>' : ''].join('');
                return (heading ? `<li class="cx-picker-group" role="presentation" aria-hidden="true">${escape(heading)}</li>` : '')
                    + `<li role="option" id="${id}" class="cx-opt${item.kind !== 'record' ? ' is-special' : ''}" aria-selected="${item.current}"${item.disabled ? ' aria-disabled="true"' : ''}>`
                    + `<span class="cx-opt-icon${icon.mono ? ' is-mono' : ''}" aria-hidden="true">${escape(icon.text)}</span>`
                    + `<span class="cx-opt-name">${escape(item.name)}${tags}</span>`
                    + (item.sub ? `<span class="cx-opt-sub">${escape(item.sub)}</span>` : '') + '</li>';
            };
            const specials = [];
            // Off is offered only where the row itself can store 0 (its select lists Off).
            const control = formOf(key)?.elements.value;
            const offerOff = zeroOff.has(key) && (control?.tagName !== 'SELECT' || [...control.options].some((item) => item.value === '0'));
            if (offerOff) specials.push({kind:'off',name:'Off',sub:'Saved as 0: no requests, no group default.',current:mine.state === 'off',saved:saved === 0});
            specials.push({kind:'unset',name:'Not set',sub:unsetMeaning(key),current:['unset','default'].includes(mine.state),saved:false});
            specials.filter((item) => !terms.length || matches(item.name + ' ' + item.sub + ' none off inherit empty reset')).forEach((item) => { html += option(item,''); });
            // A value with no record stays visible so it is never silently replaced.
            if (mine.state === 'set' && !record(key,mine.id)) html += option({kind:'missing',name:!missing(key,mine.id) ? 'Saved connector' : isJev(key) ? 'Choose a JEV connector' : 'Missing connector',cid:mine.id,
                sub:!missing(key,mine.id) ? 'List unavailable; this saved connector is not checked.' : isJev(key) ? 'Not a JEV connector. Kept until you change it.' : 'Record not found. Choose another or leave empty.',
                current:true,disabled:true,saved:saved === mine.id},'Current value');
            const records = listOf(key).filter((item) => matches([connectorName(item,spec.type),item.label,item.model,item.driver].filter(Boolean).join(' ')));
            records.forEach((item, index) => {
                html += option({kind:'record',name:connectorName(item,spec.type),cid:Number(item.id),driver:item.driver,sub:[item.model,item.driver].filter(Boolean).join(' · '),
                    current:mine.state === 'set' && mine.id === Number(item.id),saved:saved === Number(item.id)},index === 0 ? (isJev(key) ? 'JEV connectors' : `${TYPES[spec.type].name} connectors`) : '');
            });
            list.innerHTML = html || '<li class="cx-picker-empty" role="presentation">No match. Clear the search.</li>';
            const usable = options.filter((item) => !item.disabled);
            const extra = spec.type === 'itt' && itt && itt.total > lists.itt.length ? ` First ${lists.itt.length} of ${itt.total} listed.` : '';
            count.textContent = `${records.length} match${records.length === 1 ? '' : 'es'}.${extra}`;
            const start = keepActive ? options.findIndex((item) => item.current && !item.disabled) : -1;
            setActive(start >= 0 ? start : options.indexOf(usable[0]));
        };
        const move = (step, from = activeIndex) => {
            if (!options.length) return;
            let index = from;
            for (let tries = 0; tries < options.length; tries++) {
                index = (index + step + options.length) % options.length;
                if (!options[index].disabled) break;
            }
            setActive(index);
        };
        const stage = (form, value) => {
            const control = form.elements.value;
            if (control.tagName === 'SELECT' && ![...control.options].some((item) => item.value === value)) control.add(new Option('Saved connector',value));
            control.value = value;
            control.dispatchEvent(new Event('input',{bubbles:true}));
            control.dispatchEvent(new Event('change',{bubbles:true}));
        };
        const choose = (item) => {
            if (!item || item.disabled) return;
            const form = formOf(key), target = key;
            if (!form) return;
            const before = words(target);
            if (item.kind === 'record') stage(form,String(item.cid));
            else if (item.kind === 'off') stage(form,'0');
            // "Not set" returns a Global row to its built-in default (or its empty route choice), as Reset does.
            else form.querySelector('[data-reset]')?.click();
            dialog.close();
            sync();
            const after = words(target);
            say(`${settingLabel(target)}: ${after}.${before === after && !form.classList.contains('is-dirty') ? ' No change.' : ' Save All to keep it.'}`);
        };
        search.addEventListener('input',() => render(false));
        search.addEventListener('keydown',(event) => {
            if (event.key === 'ArrowDown') { event.preventDefault(); move(1); }
            else if (event.key === 'ArrowUp') { event.preventDefault(); move(-1); }
            else if (event.key === 'PageDown' || (event.key === 'End' && event.ctrlKey)) { event.preventDefault(); move(-1,0); }
            else if (event.key === 'PageUp' || (event.key === 'Home' && event.ctrlKey)) { event.preventDefault(); move(1,options.length - 1); }
            else if (event.key === 'Enter') { event.preventDefault(); choose(options[activeIndex]); }
            // One Escape closes, also while the search box holds text.
            else if (event.key === 'Escape') { event.preventDefault(); dialog.close(); }
        });
        list.addEventListener('mousemove',(event) => {
            const item = event.target.closest('[role=option]');
            const index = item ? options.findIndex((entry) => entry.id === item.id) : -1;
            if (index >= 0 && index !== activeIndex && !options[index].disabled) setActive(index);
        });
        list.addEventListener('click',(event) => {
            const item = event.target.closest('[role=option]');
            if (item) choose(options.find((entry) => entry.id === item.id));
        });
        dialog.querySelector('[data-cx-close]').addEventListener('click',() => dialog.close());
        dialog.addEventListener('close',() => {
            const back = opener; opener = null;
            if (back?.isConnected && !back.closest('[hidden]')) back.focus();
        });
        container.addEventListener('click',(event) => {
            const button = event.target.closest('[data-cx-choose]');
            if (!button || dialog.open) return;
            const target = button.dataset.cxChoose, form = formOf(target);
            if (!form || !ROUTES[target]) return;
            if (form.elements.value.disabled) { say('Wait for the current save to finish.'); return; }
            key = target; opener = button;
            const spec = ROUTES[target], type = TYPES[spec.type];
            dialog.querySelector('[data-cx-badge]').textContent = type.name;
            dialog.querySelector('[data-cx-badge-icon]').textContent = TYPE_ICONS[spec.type] || '';
            dialog.querySelector('#cx-picker-title').textContent = settingLabel(target);
            dialog.querySelector('#cx-picker-scope').textContent = (CHAT.includes(target) ? 'Global. Applies to all NPCs.' : spec.profile ? 'Global. Named profiles keep their own.' : 'Global.')
                + (button.closest('.cx-mirror') ? ` Staged in ${categories[settingTab(entryOf(target))] || 'its own category'}.` : '')
                + ' Draft until Save All.';
            search.value = '';
            render(true);
            dialog.showModal();
            search.focus();
        });

        sync();
        return {sync,dispose:() => { observer.disconnect(); clearTimeout(scheduled); clearTimeout(sayTimer); dialog.remove(); }};
    }

    return {layout,wire,keys:{small:SMALL,large:LARGE}};
})();
