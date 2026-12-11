/*
 * CHIM Settings behaviour. The page never contacts the server: the plugin reads what is shown, field
 * by field, and is the only one that can save. Edits stay on the page until Save is pressed, and an
 * edit is only taken as saved when the plugin reports that the server stored it.
 *
 * Web -> native: window.chim4ConfigCommand(json), registered by the plugin, with
 *   {"action": "close", "opening"}
 *   {"action": "read", "opening", "request", "what": "globals" | "profiles" | "profile" | "npcs" | "npc",
 *    "id", "offset", "search", "profile"}       id for one profile or NPC; the last three for "npcs"
 *   {"action": "save", "opening", "write", "request", "kind", ...}   one change, with the read that
 *     showed the values it replaces; kind is
 *     "global"          {"key", "value", "expected": {"present", "value"}}
 *     "globalReset"     {"key", "expected": {"present", "value"}}   a stored connector choice back
 *                       to the server's default
 *     "profile"         {"id", "columns": {...}, "expected": {slot column: previous value}}
 *     "npc"             {"id", "columns": {...}}        only the changed columns, never metadata
 *     "profileSetting"  {"id", "key", "present", "value", "expected": revision}
 *     "npcSetting"      the same for an NPC
 *     "npcFavorite"     {"id", "favorite", "expected"}
 *   {"action": "relation", "opening", "request", "read", "what": "npcs", "offset", "search"}
 *   {"action": "openMcm", "opening"}   the CHIM MCM tab's Open MCM button: the window closes and the
 *     plugin opens the game's Journal, where Mod Configuration lists CHIM
 *   {"action": "relation", "opening", "request", "read", "what": "pair", "source", "target"}
 *     the two read-only reads of the Relationships tab. Each kind counts its own "request". "read"
 *     is the "request" of the completed NPC read the editor shows; the plugin ignores the command
 *     when that is no longer its current read. One of source and target is the NPC the editor
 *     shows; the other was offered by the last "npcs" read.
 * Native -> web:
 *   window.chim4ConfigSetState(json) {"opening", "request", "write", "status", "what", "id", "canSave",
 *     "fenced", "data"}
 *     status is "loading", "ready", "error" or "closed"; data of "ready" is what the read named by
 *     "what" returned. canSave is false while the plugin cannot save. fenced is true while an earlier
 *     save of the record being read has an unknown outcome; only a read that ends well clears it.
 *     When the first state of a new opening is a read of one NPC ("what": "npc", the NPC editor key),
 *     the page opens that NPC's editor at once, and closing the editor closes the window.
 *   window.chim4ConfigSaveResult(json) {"opening", "write", "outcome"}
 *     outcome is "saved", "conflict", "refused", "not_sent", "unknown", "unreconciled", "unavailable",
 *     "busy" or "invalid".
 *   window.chim4ConfigSetRelation(json) {"opening", "request", "what", "status", "data"}
 *     what is "npcs" or "pair"; status is "ready", "missing", "malformed" or "error". data of a ready
 *     "npcs" is {"npcs": [{"id", "name"}], "total", "offset", "pageSize"}. data of a "pair" names
 *     "source" and "target"; when ready it adds "stored", "exists" {"playthrough", "source",
 *     "target"}, "relationDetail", "customInfo", "affinity" and "type", each null when the server's
 *     value cannot be shown. The private notes of a relationship are never part of it.
 * A state of an earlier opening or read, and a result of another save, are ignored.
 *
 * A global setting with the control "connector" is a choice among "options" [{"value", "label"}],
 * the connectors the server lists for it; "allowsNone" adds 0 for none.
 *
 * What a save is checked against: a global setting, an override, the favorite switch and a profile's
 * chat model slots carry the value the edit was made over, and the server refuses the save when that
 * value changed. The other columns of a profile or NPC have no such check on the server: the last
 * save wins. The page only notices a change it sees in a later read.
 */
(function () {
    'use strict';

    // Checked by the plugin before it opens the window: a page of another version is never focused.
    window.chim4ConfigVersion = 10;

    // A receipt as the plugin writes it: a whole number above 0 as text, never longer than 20 digits.
    var NUMBER_PATTERN = /^[1-9][0-9]{0,19}$/;
    var PAGES = ['globals', 'profiles', 'npcs', 'mcm'];
    var MAX_TEXT_BYTES = 8000;
    var WEB_NOTE = 'Edit it in the CHIM web settings.';
    var READ_ONLY_NOTE = 'Read only: this plugin version cannot save settings.';
    // The edit of a connector choice that removes the stored value, so the server's default applies.
    var RESET = {reset: true};
    // What the two connector choices are called; the full key stays in the tooltip.
    var CONNECTOR_LABELS = {'stt.connector_id': 'Speech-to-text connector', 'player.tts_connector_id': 'Player text-to-speech connector'};
    // What is said for each way a save can end without being stored for certain.
    var OUTCOME_TEXT = {
        conflict: 'It changed on the server meanwhile. Press Reload, check the value and save again.',
        refused: 'The server refused this value.',
        not_sent: 'The request was not sent. Press Save to try again.',
        too_large: 'This batch is too large. Shorten or undo some edits, then save again.',
        unknown: 'The server did not confirm the save; it may or may not be stored. Press Reload to see the stored value.',
        unreconciled: 'An earlier save was not confirmed. Press Reload to see the stored value first.',
        unavailable: 'This plugin version cannot save settings.',
        busy: 'Another save was still running. Press Save to try again.',
        invalid: 'The plugin did not accept this change. Press Reload and try again.'
    };

    // Receipts of the plugin; '' before the first opening.
    var opening = '';
    var request = '';
    var write = '';
    var active = false;
    var retired = false;
    var canSave = false;
    // The last state of the newest read, and the last "ready" data of each kind of read.
    var view = {status: 'loading', what: 'globals', id: 0};
    var store = {};
    // Unsaved edits, client-side problems, server refusals and "reload first" marks, by scope
    // ("globals", "profile:3", "npc:12") and then by field. bases holds, for each edit, the stored
    // value it was made over; moved marks an edit whose stored value changed in a later read.
    var drafts = {};
    var bases = {};
    var moved = {};
    var invalid = {};
    var failed = {};
    var blocked = {};
    // The wrappers of the fields drawn for each scope, to mark them without drawing again.
    var wrappers = {};
    // Saves of one Save press that still wait, the one in flight, and the tally for the note.
    var queue = [];
    var saving = null;
    var tally = null;
    var page = 'globals';
    var globalGroup = '';
    var selectedProfile = 0;
    var editorNpc = 0;
    // True when this opening came from [Npcs] EditKey: the plugin opened the editor of one NPC, and
    // closing that editor closes the whole window.
    var direct = false;
    var editorTab = 'general';
    var editorSaved = false;
    var npcQuery = {offset: 0, search: '', profile: 0};
    var searchTimer = 0;
    // The labels the page drew for each edited field, by scope and field, so the unsaved-changes
    // question can name a field whose form is no longer on screen. Kept until the next opening.
    var captions = {};
    // The control that had the keyboard before the unsaved-changes question opened.
    var focusBeforeUnsaved = null;
    // How many changed fields the question lists before Show more.
    var UNSAVED_FIRST = 3;
    // The Relationships tab of the NPC editor: the list to pick the other NPC from, the NPC picked,
    // the direction and the pair read for them. receipts holds the number of the newest read of each
    // kind in this opening; an answer with any other number is ignored.
    var relation = newRelation();
    var relationReceipts = {npcs: '', pair: '', history: '', schedules: ''};
    // The Schedules tab of the NPC editor: the NPC's schedules as last read.
    var schedulesTab = {status: 'idle', data: null};
    // The number of the last relationship save sent; it is not reset with an opening, because the
    // plugin forgets it only on a close or page reload, after which this page starts again too.
    var relationWrite = '';
    // Relationship type as the server stores it: a known type, an alias or an author's own type.
    var RELATION_TYPE_PATTERN = /^[a-z][a-z0-9_-]{0,49}$/;
    // Profile actions: the number of the last one sent and of the one awaited, what box is open
    // ("new", "delete", "presetSave", "presetOverwrite", "copy"), the reviewed copy, the presets as
    // last listed, and the line that says how the last action ended.
    var profileWrite = '';
    // Visit, Teleport and Return: the number of the last one sent, the one awaited and its outcome.
    var moveWrite = '';
    // What the unsaved-changes question leads to when its discard button is pressed: '' to close the
    // window, or 'visit' to go on with a Visit.
    var unsavedThen = '';
    var npcMove = {pending: '', note: '', kind: ''};
    // What is said for each way a move can end.
    var MOVE_TEXT = {
        absent: 'This NPC is not in the world of this game right now, or the plugin has not met it yet.',
        blocked: 'This NPC cannot be moved now: it is disabled or not placed in the world.',
        no_return: 'Nothing to return to: this NPC was not teleported in this save, or its place no longer exists.',
        full: 'Too many NPCs are away from home. Return some of them first.',
        busy: 'A save is still running. Try again in a moment.'
    };
    var profileAct = newProfileAct();
    // The History tab of the NPC editor: one page of events and the type shown. The filter only hides
    // events of the page already read; the server is asked for every type.
    var historyTab = newHistory();
    // What each history event type is called.
    var HISTORY_LABELS = {dialogue: 'Dialogue', ambient_dialogue: 'Ambient dialogue', menu_dialogue: 'Menu dialogue', location: 'Location',
        'npc.action': 'NPC action', 'player.action': 'Player action', 'book.read': 'Book read', 'time.skip': 'Time skip',
        'editor.event': 'Editor note', other: 'Other'};

    // Finds one element of the page by its ID.
    function byId(id) { return document.getElementById(id); }

    // Creates an element with a class and plain text; data is never written as markup.
    function el(tag, className, text) {
        var node = document.createElement(tag);
        if (className) { node.className = className; }
        if (text !== undefined && text !== null) { node.textContent = text; }
        return node;
    }

    // Empties an element before it is drawn again.
    function clear(node) { while (node.firstChild) { node.removeChild(node.firstChild); } }

    // True when left is a later receipt than right; compared as text so large numbers stay exact.
    function isNewer(left, right) {
        return left.length !== right.length ? left.length > right.length : left > right;
    }

    // The receipt after argNumber, as text; '1' after ''.
    function nextNumber(argNumber) {
        var digits = argNumber.split('');
        var index = digits.length - 1;
        while (index >= 0 && digits[index] === '9') { digits[index--] = '0'; }
        if (index < 0) { digits.unshift('1'); } else { digits[index] = String(Number(digits[index]) + 1); }
        return digits.join('');
    }

    // True when two plain values are equal, compared as JSON.
    function same(left, right) { return JSON.stringify(left) === JSON.stringify(right); }

    // Bytes of a text in UTF-8, the unit of the plugin's length limit.
    function byteLength(text) {
        var bytes = 0;
        for (var index = 0; index < text.length; index++) {
            var code = text.charCodeAt(index);
            bytes += code < 0x80 ? 1 : code < 0x800 ? 2 : (code >= 0xD800 && code <= 0xDFFF) ? 2 : 3;
        }
        return bytes;
    }

    // "context.max_events" -> "Max events"; the full key stays in the tooltip.
    function labelOf(key) {
        var text = key.split('.').slice(1).join(' ').replace(/_/g, ' ') || key;
        return text.charAt(0).toUpperCase() + text.slice(1);
    }

    // Sends one command of this opening to the plugin. Outside the game the function is missing.
    function sendCommand(command) {
        if (!active || retired || typeof window.chim4ConfigCommand !== 'function') { return false; }
        command.opening = opening;
        try {
            window.chim4ConfigCommand(JSON.stringify(command));
            return true;
        } catch (error) {
            return false;
        }
    }

    // Asks the plugin for one read. The page shows "loading" at once, so the values of the previous
    // read leave the screen and its late answer is ignored.
    function requestRead(what, extra) {
        // The answer of a save belongs to the record on screen, so that record stays until it came.
        if (saving) { return; }
        // The plugin forgets the relationship choices with every read of an NPC, and so does the page.
        if (what === 'npc') { resetRelation(); }
        var command = extra || {};
        command.action = 'read';
        command.what = what;
        command.request = nextNumber(request);
        request = command.request;
        view = {status: sendCommand(command) ? 'loading' : 'error', what: what, id: command.id || 0};
        render();
    }

    // ---- Edits ---------------------------------------------------------------------------------

    // The fields kept for one scope in one of the maps above, created on first use.
    function bucket(map, scope) { return map[scope] || (map[scope] = {}); }

    // The value a field shows: its unsaved edit when there is one, else the stored value.
    function shown(scope, field, stored) {
        var edits = drafts[scope];
        return edits && Object.prototype.hasOwnProperty.call(edits, field) ? edits[field] : stored;
    }

    // Keeps or drops an edit: an edit equal to the stored value is no edit. result is what the
    // control read: {ok, value} or {ok: false, message}.
    function edit(scope, field, stored, result) {
        delete bucket(failed, scope)[field];
        if (!result.ok) {
            bucket(invalid, scope)[field] = result.message;
        } else {
            delete bucket(invalid, scope)[field];
            // A new edit, and an edit made again after its stored value changed, is made over the
            // value stored now. An edit that is only continued keeps the value it started from.
            var edits = bucket(drafts, scope);
            var isFresh = !Object.prototype.hasOwnProperty.call(edits, field) || !!bucket(moved, scope)[field];
            delete bucket(moved, scope)[field];
            if (same(result.value, stored)) {
                delete edits[field];
                delete bucket(bases, scope)[field];
            } else {
                edits[field] = result.value;
                if (isFresh) { bucket(bases, scope)[field] = storedOf(scope, field); }
            }
        }
        mark(scope);
    }

    // What the server holds for one field, as far as the last read of its record told: the value, and
    // for a setting also whether it is stored and its revision. undefined when the read did not show it.
    function storedOf(scope, field) {
        var parts = scope.split(':');
        if (scope === 'globals') {
            var setting = store.globals ? findSetting(store.globals.settings, field) : null;
            return setting ? {present: setting.present, value: setting.value} : undefined;
        }
        var record = store[parts[0]];
        if (!record || record.id !== Number(parts[1])) { return undefined; }
        if (field === 'fav') { return record.favorite; }
        if (field.indexOf('s:') === 0) {
            var override = findSetting(record.settings, field.slice(2));
            return override ? {present: override.present, value: override.present ? override.value : null, revision: override.revision} : undefined;
        }
        var column = field.slice(2);
        if (parts[0] === 'profile') {
            if (column === 'label' || column === 'prompt') { return record[column].value; }
            var connector = connectorOf(column);
            return connector ? connector.value : undefined;
        }
        if (column === 'profile_id') { return record.profileId; }
        if (column === 'lock_profile') { return record.locked; }
        if (column === 'voicefilter') { return record.voiceFilter.value; }
        return record.texts[column] ? record.texts[column].value : undefined;
    }

    // True for the edit that puts a connector choice back to the server's default.
    function isReset(value) { return !!value && typeof value === 'object' && value.reset === true; }

    // After a read: compares each kept edit of the scope with what is stored now. An edit whose
    // stored value is unchanged stays as it is. One that now equals the stored value is no edit any
    // more. Any other is kept on screen but cannot be saved until it is changed again, so a value
    // nobody looked at is never written over.
    function review(scope) {
        var edits = drafts[scope] || {};
        Object.keys(edits).forEach(function (field) {
            var now = storedOf(scope, field);
            var base = bucket(bases, scope)[field];
            // A reset of a value that is no longer stored has nothing left to do.
            if (scope === 'globals' && isReset(edits[field]) && now !== undefined && !now.present) {
                delete edits[field];
                delete bucket(bases, scope)[field];
                delete bucket(moved, scope)[field];
                return;
            }
            var plain = now && typeof now === 'object' ? (now.present ? now.value : null) : now;
            var wanted = edits[field] && typeof edits[field] === 'object' ? (edits[field].present ? edits[field].value : null) : edits[field];
            var isSetting = field.indexOf('s:') === 0;
            if (now !== undefined && (scope !== 'globals' || now.present) && same(wanted, plain)
                && (!isSetting || edits[field].present === now.present)) {
                delete edits[field];
                delete bucket(bases, scope)[field];
                delete bucket(moved, scope)[field];
            } else if (now === undefined) {
                bucket(moved, scope)[field] = 'This value can no longer be edited here. Your edit is kept but cannot be saved.';
            } else if (!same(now, base)) {
                var text = scope === 'globals' ? now.value : plain;
                bucket(moved, scope)[field] = 'The stored value changed' +
                    (text === null || text === undefined || text === '' ? '' : ' to "' + String(text).slice(0, 60) + '"') +
                    '. Your edit is kept but not saved: change this field again to save over the new value.';
            } else {
                delete bucket(moved, scope)[field];
            }
        });
    }

    // How many fields of a scope a map holds.
    function count(map, scope) { return map[scope] ? Object.keys(map[scope]).length : 0; }

    // True while any scope has an unsaved edit.
    function hasEdits() {
        return Object.keys(drafts).some(function (scope) { return count(drafts, scope) > 0; }) || isRelationDirty();
    }

    // Registers the wrapper of a field so mark() can show its state, and keeps its label for the
    // unsaved-changes question.
    function track(scope, field, wrapper) {
        bucket(wrappers, scope)[field] = wrapper;
        var caption = wrapper && wrapper.querySelector ? wrapper.querySelector('span') : null;
        if (caption && caption.textContent.trim() !== '') {
            bucket(captions, scope)[field] = caption.textContent.trim();
        }
        return wrapper;
    }

    // Shows which fields are edited or were refused, and whether Save can be pressed, for one scope.
    function mark(scope) {
        var fields = wrappers[scope] || {};
        Object.keys(fields).forEach(function (field) {
            var wrapper = fields[field];
            var problem = (invalid[scope] || {})[field] || (moved[scope] || {})[field] || (failed[scope] || {})[field] || '';
            wrapper.classList.toggle('is-dirty', !problem && Object.prototype.hasOwnProperty.call(drafts[scope] || {}, field));
            wrapper.classList.toggle('has-error', !!problem);
            var note = wrapper.querySelector('.field-problem');
            if (problem && !note) {
                note = el('small', 'field-note error field-problem');
                wrapper.appendChild(note);
            }
            if (note) {
                note.textContent = problem;
                note.hidden = !problem;
            }
        });
        var button = saveButton(scope);
        if (button) {
            button.disabled = !canSave || view.status !== 'ready' || !!saving || !!blocked[scope] ||
                count(drafts, scope) === 0 || count(invalid, scope) > 0 || count(moved, scope) > 0;
        }
    }

    // The Save button that belongs to a scope.
    function saveButton(scope) {
        return byId(scope === 'globals' ? 'globals-save' : scope.indexOf('profile:') === 0 ? 'profile-save' : 'save-button');
    }

    // The line beside a Save button: what the last save did, or why saving is not possible.
    function note(scope, text, kind) {
        var node = byId(scope === 'globals' ? 'globals-save-note' : scope.indexOf('profile:') === 0 ? 'profile-save-note' : 'save-status');
        node.textContent = text;
        node.className = (node.id === 'save-status' ? '' : 'save-note ') + (kind || '');
    }

    // ---- Controls ------------------------------------------------------------------------------

    // Builds the control of one value: a checkbox, number, list, line or text box, as the server
    // describes the setting. read() checks what was typed before it can become an edit.
    function makeControl(spec, onChange) {
        var kind = spec.control;
        var isNumber = kind === 'int' || kind === 'float';
        var node = el(kind === 'select' ? 'select' : kind === 'multiline' ? 'textarea' : 'input');
        if (kind === 'bool') {
            node.type = 'checkbox';
        } else if (kind === 'select') {
            spec.options.forEach(function (option) {
                var item = el('option', '', option.label || String(option.value));
                item.value = JSON.stringify(option.value);
                node.appendChild(item);
            });
        } else if (kind === 'multiline') {
            node.rows = spec.rows || 4;
        } else {
            node.type = isNumber ? 'number' : 'text';
            if (isNumber) {
                if (typeof spec.min === 'number') { node.min = spec.min; }
                if (typeof spec.max === 'number') { node.max = spec.max; }
                node.step = kind === 'int' ? '1' : 'any';
            }
            node.readOnly = kind === 'readonly';
        }
        if (typeof spec.maxLength === 'number' && (kind === 'text' || kind === 'multiline')) { node.maxLength = spec.maxLength; }
        var control = {node: node};
        control.set = function (value) {
            if (kind === 'bool') {
                node.checked = value === true;
            } else if (kind === 'select') {
                var wanted = JSON.stringify(value);
                var found = Array.prototype.some.call(node.options, function (item) { return item.value === wanted; });
                if (!found) {
                    // A stored value outside the list is shown as it is, never silently replaced.
                    var extra = el('option', '', value === null || value === undefined ? 'Not set' : String(value) + ' (stored)');
                    extra.value = value === null || value === undefined ? '' : wanted;
                    node.insertBefore(extra, node.firstChild);
                }
                node.value = found || (value !== null && value !== undefined) ? wanted : '';
            } else if (kind === 'readonly') {
                node.value = value === null || value === undefined ? '' : String(value);
                node.placeholder = WEB_NOTE;
            } else {
                node.value = value === null || value === undefined ? '' : String(value);
            }
        };
        control.read = function () {
            if (kind === 'bool') { return {ok: true, value: node.checked}; }
            if (kind === 'select') {
                return node.value === '' ? {ok: false, message: 'Choose a value.'} : {ok: true, value: JSON.parse(node.value)};
            }
            if (isNumber) {
                var text = node.value.trim();
                var number = Number(text);
                if (text === '' || !isFinite(number) || (kind === 'int' && Math.floor(number) !== number)) {
                    return {ok: false, message: kind === 'int' ? 'Enter a whole number.' : 'Enter a number.'};
                }
                if ((typeof spec.min === 'number' && number < spec.min) || (typeof spec.max === 'number' && number > spec.max)) {
                    return {ok: false, message: 'Use a value from ' + spec.min + ' to ' + spec.max + '.'};
                }
                return {ok: true, value: number};
            }
            if (byteLength(node.value) > (spec.maxBytes || MAX_TEXT_BYTES)) {
                return {ok: false, message: 'This text is too long to save here.'};
            }
            return spec.required && node.value.trim() === '' ? {ok: false, message: 'This cannot be empty.'} : {ok: true, value: node.value};
        };
        if (kind !== 'readonly') {
            node.addEventListener(kind === 'bool' || kind === 'select' ? 'change' : 'input', function () { onChange(control.read()); });
        }
        return control;
    }

    // One labelled value in a form: label, control, optional help line. The wrapper is tracked so an
    // edit, a refusal or a typing problem shows on it. spec.note explains a control that is disabled.
    function fieldRow(scope, field, spec, stored, enabled) {
        var isCheck = spec.control === 'bool';
        var wrapper = el('label', spec.className || (isCheck ? 'toggle-field' : 'field'));
        var control = makeControl(spec, function (result) { edit(scope, field, stored, result); });
        var caption = el('span', '', spec.label);
        if (spec.title) { caption.title = spec.title; }
        control.node.setAttribute('data-fid', scope + '|' + field);
        control.set(shown(scope, field, stored));
        control.node.disabled = !enabled && spec.control !== 'readonly';
        if (isCheck) {
            wrapper.appendChild(control.node);
            wrapper.appendChild(caption);
        } else {
            wrapper.appendChild(caption);
            wrapper.appendChild(control.node);
        }
        var help = spec.note || spec.description;
        if (help) {
            var box = isCheck ? el('div', 'field') : wrapper;
            if (isCheck) {
                box.appendChild(wrapper);
                box.appendChild(el('small', '', help));
                track(scope, field, box);
                return box;
            }
            box.appendChild(el('small', '', help));
        }
        return track(scope, field, wrapper);
    }

    // The spec of a setting for fieldRow: its label, help and why it may be shown only.
    function settingSpec(setting, extraNote) {
        var spec = {control: setting.control, label: labelOf(setting.key), title: setting.key, description: setting.description,
            min: setting.min, max: setting.max, maxLength: setting.maxLength, options: setting.options || []};
        if (setting.control === 'readonly') {
            spec.note = (setting.description ? setting.description + ' ' : '') + (setting.withheld ? 'Not shown in the game. ' : '') + WEB_NOTE;
        }
        if (extraNote) { spec.note = (spec.note || spec.description || '') + ' ' + extraNote; }
        return spec;
    }

    // The control of a global connector choice: the connectors the server lists, "Off" where 0 means
    // none, the value in use even when no listed connector has it, and, over a stored value, the way
    // back to the server's default. A value outside the list is shown as it is, never replaced.
    function connectorSpec(setting) {
        function nameOf(id) {
            if (id === 0 && setting.allowsNone) { return 'Off'; }
            var match = setting.options.filter(function (option) { return option.value === id; })[0];
            return match ? (match.label || 'Connector ' + id) : 'Connector ' + id + ' (not in the list)';
        }
        var options = [];
        if (setting.present) {
            options.push({value: RESET, label: 'Use the default' + (typeof setting.default === 'number' ? ': ' + nameOf(setting.default) : '')});
        }
        if (setting.allowsNone) { options.push({value: 0, label: 'Off'}); }
        setting.options.forEach(function (option) { options.push({value: option.value, label: nameOf(option.value)}); });
        var isListed = options.some(function (option) { return option.value === setting.value; });
        if (!isListed) { options.push({value: setting.value, label: nameOf(setting.value)}); }
        var spec = settingSpec(setting, (setting.present ? '' : 'Default in use. ') +
            (isListed ? '' : 'The connector in use is not among the connectors the server lists.'));
        spec.control = 'select';
        spec.label = CONNECTOR_LABELS[setting.key] || spec.label;
        spec.options = options;
        return spec;
    }

    // Values of a scope can be edited while saving is possible and no save or reload is pending.
    function editable(scope) { return canSave && !blocked[scope] && !saving; }

    // An override of a profile or NPC: a switch that says whether it overrides, and the value. With
    // the switch off the value in use is shown and the stored override is removed on Save.
    function overrideRow(scope, setting) {
        var field = 's:' + setting.key;
        var stored = {present: setting.present, value: setting.present ? setting.value : null};
        var current = shown(scope, field, stored);
        var canEdit = editable(scope) && setting.control !== 'readonly' && typeof setting.revision === 'string';
        var row = el('div', 'override-field' + (current.present ? '' : ' disabled'));
        var enable = el('label', 'override-enable');
        var toggle = el('input');
        toggle.type = 'checkbox';
        toggle.checked = current.present;
        toggle.disabled = !canEdit;
        toggle.setAttribute('data-fid', scope + '|' + field + '|on');
        enable.appendChild(toggle);
        var caption = el('span', '', labelOf(setting.key));
        caption.title = setting.key;
        enable.appendChild(caption);
        row.appendChild(enable);
        var spec = settingSpec(setting, 'In use: ' + (setting.effective === null ? 'not set' : String(setting.effective)) +
            (setting.source ? ' (' + setting.source + ')' : '') + '.');
        spec.label = 'Value';
        spec.className = spec.control === 'bool' ? 'toggle-field' : 'field';
        var control = makeControl(spec, function (result) {
            edit(scope, field, stored, result.ok ? {ok: true, value: {present: true, value: result.value}} : result);
        });
        control.node.setAttribute('data-fid', scope + '|' + field);
        control.node.setAttribute('aria-label', labelOf(setting.key) + ' value');
        control.set(current.present ? current.value : setting.effective);
        control.node.disabled = !canEdit || !current.present;
        var box = el('div', 'field');
        box.appendChild(control.node);
        box.appendChild(el('small', '', spec.note || spec.description || ''));
        row.appendChild(box);
        if (scope.indexOf('profile:') === 0 && typeof setting.revision === 'string') {
            // Copies the stored override (or its absence) of this profile to every other profile.
            var copy = el('button', 'button secondary compact override-copy', 'Copy to all profiles');
            copy.type = 'button';
            copy.setAttribute('data-copy', setting.key);
            copy.disabled = !canSave || !!saving || !!profileAct.pending || count(drafts, scope) > 0;
            copy.title = count(drafts, scope) > 0 ? 'Save or undo this profile\'s edits first.' : 'Copies the saved value, not an unsaved edit.';
            copy.addEventListener('click', function () { startProfileAction('copyPreview', {key: setting.key}); });
            box.appendChild(copy);
        }
        toggle.addEventListener('change', function () {
            row.classList.toggle('disabled', !toggle.checked);
            control.node.disabled = !toggle.checked;
            if (toggle.checked) {
                var result = control.read();
                edit(scope, field, stored, result.ok ? {ok: true, value: {present: true, value: result.value}} : result);
            } else {
                control.set(setting.effective);
                edit(scope, field, stored, {ok: true, value: {present: false, value: null}});
            }
        });
        return track(scope, field, row);
    }

    // An on/off setting of an NPC as in the original's Profile Features: the switch and an Inherit
    // button that removes the NPC's own value so its profile decides again.
    function featureCard(scope, setting) {
        var field = 's:' + setting.key;
        var stored = {present: setting.present, value: setting.present ? setting.value : null};
        var current = shown(scope, field, stored);
        var canEdit = editable(scope) && typeof setting.revision === 'string';
        var card = el('div', 'toggle-card');
        var toggle = el('input');
        toggle.type = 'checkbox';
        toggle.checked = current.present ? current.value === true : setting.effective === true;
        toggle.disabled = !canEdit;
        toggle.setAttribute('data-fid', scope + '|' + field);
        toggle.setAttribute('aria-label', labelOf(setting.key));
        var caption = el('span', 'toggle-label', labelOf(setting.key));
        caption.title = setting.description || setting.key;
        var inherit = el('button', 'inherit-button' + (current.present ? '' : ' inherited'), current.present ? 'Inherit' : 'Inherited');
        inherit.type = 'button';
        inherit.disabled = !canEdit || !current.present;
        inherit.setAttribute('aria-label', 'Inherit ' + labelOf(setting.key) + ' from the profile');
        inherit.setAttribute('data-fid', scope + '|' + field + '|inherit');
        function update(value) {
            edit(scope, field, stored, {ok: true, value: value});
            inherit.textContent = value.present ? 'Inherit' : 'Inherited';
            inherit.classList.toggle('inherited', !value.present);
            inherit.disabled = !value.present;
        }
        toggle.addEventListener('change', function () { update({present: true, value: toggle.checked}); });
        inherit.addEventListener('click', function () {
            toggle.checked = setting.effective === true;
            update({present: false, value: null});
        });
        card.appendChild(toggle);
        card.appendChild(caption);
        card.appendChild(inherit);
        return track(scope, field, card);
    }

    // ---- Saving --------------------------------------------------------------------------------

    // Turns the edits of one scope into single saves: one per setting, and one for all changed
    // columns of a record. Each lists the fields it covers, to mark them by the outcome. What the
    // server compares is the value each edit was made over, not whatever a later read brought.
    function changesOf(scope) {
        var edits = drafts[scope] || {};
        var base = bases[scope] || {};
        var parts = scope.split(':');
        var id = Number(parts[1]);
        var changes = [];
        var columns = {};
        var expected = {};
        var columnFields = [];
        Object.keys(edits).forEach(function (field) {
            var value = edits[field];
            if (scope === 'globals') {
                var before = {present: base[field].present, value: base[field].present ? base[field].value : null};
                changes.push({fields: [field], command: isReset(value) ? {kind: 'globalReset', key: field, expected: before}
                    : {kind: 'global', key: field, value: value, expected: before}});
            } else if (field === 'fav') {
                changes.push({fields: [field], command: {kind: 'npcFavorite', id: id, favorite: value, expected: base[field]}});
            } else if (field.indexOf('s:') === 0) {
                var key = field.slice(2);
                changes.push({fields: [field], command: {kind: parts[0] + 'Setting', id: id, key: key, present: value.present,
                    value: value.present ? value.value : null, expected: base[field].revision}});
            } else {
                var column = field.slice(2);
                columns[column] = value;
                columnFields.push(field);
                if (parts[0] === 'profile' && /^llm_/.test(column)) { expected[column] = base[field]; }
            }
        });
        if (columnFields.length) {
            changes.unshift({fields: columnFields, command: {kind: parts[0], id: id, columns: columns, expected: expected}});
        }
        return changes;
    }

    // The setting of a list with the given key.
    function findSetting(settings, key) {
        return settings.filter(function (setting) { return setting.key === key; })[0];
    }

    // The connector choice of the loaded profile for one column.
    function connectorOf(column) {
        return store.profile.connectors.filter(function (connector) { return connector.column === column; })[0];
    }

    // Save was pressed: nothing is sent for a scope with a typing problem or without edits.
    function startSave(scope) {
        if (saving || !canSave || blocked[scope] || view.status !== 'ready' || count(invalid, scope) > 0 || count(moved, scope) > 0) { return; }
        queue = changesOf(scope);
        if (!queue.length) { return; }
        failed[scope] = {};
        tally = {scope: scope, total: queue.length, saved: 0};
        note(scope, 'Saving...', '');
        sendNext();
    }

    // Sends the next waiting save; the page waits for its result before the one after.
    function sendNext() {
        var change = queue.shift();
        if (!change) {
            finishSave('');
            return;
        }
        var command = JSON.parse(JSON.stringify(change.command));
        command.action = 'save';
        // The read that showed this record: the plugin saves nothing for any other.
        command.request = request;
        command.write = nextNumber(write);
        write = command.write;
        saving = {write: command.write, change: change};
        render();
        // Count the same UTF-8 bytes as the native listener, including the opening and JSON escaping.
        command.opening = opening;
        if (encodeURIComponent(JSON.stringify(command)).replace(/%[0-9A-F]{2}/g, 'x').length > 64 * 1024) {
            takeResult('too_large');
        } else if (!sendCommand(command)) {
            takeResult('not_sent');
        }
    }

    // Only "saved" turns an edit into the stored value. Anything else keeps the edit on screen, says
    // why on its field, and stops the saves still waiting so nothing is sent blindly after a failure.
    function takeResult(outcome) {
        var scope = tally.scope;
        var change = saving.change;
        saving = null;
        if (outcome === 'saved') {
            change.fields.forEach(function (field) {
                applySaved(scope, field, drafts[scope][field]);
                delete drafts[scope][field];
                delete bucket(bases, scope)[field];
            });
            tally.saved++;
            if (scope.indexOf('npc:') === 0) { editorSaved = true; }
            sendNext();
            return;
        }
        change.fields.forEach(function (field) { bucket(failed, scope)[field] = 'Not saved. ' + (OUTCOME_TEXT[outcome] || OUTCOME_TEXT.unknown); });
        if (outcome === 'unknown' || outcome === 'unreconciled' || outcome === 'conflict' || outcome === 'invalid') { blocked[scope] = true; }
        queue = [];
        finishSave(OUTCOME_TEXT[outcome] || OUTCOME_TEXT.unknown);
    }

    // Writes the tally beside the Save button. After a confirmed save the scope is read again, so the
    // page shows what the server holds and has the revisions the next save needs.
    function finishSave(problem) {
        var done = tally;
        tally = null;
        var text = problem ? 'Saved ' + done.saved + ' of ' + done.total + '. ' + problem + ' Your edits are kept.'
            : 'Saved ' + done.saved + (done.saved === 1 ? ' change.' : ' changes.');
        if (done.saved > 0 && !blocked[done.scope]) {
            reload();
        } else {
            render();
        }
        note(done.scope, text, problem ? 'error' : 'ok');
    }

    // Puts a confirmed value where the page keeps the stored ones, until the next read replaces it.
    function applySaved(scope, field, value) {
        if (scope === 'globals') {
            var setting = findSetting(store.globals.settings, field);
            // After a reset nothing is stored and the default is the value in use.
            setting.value = isReset(value) ? setting.default : value;
            setting.present = !isReset(value);
            return;
        }
        var record = store[scope.split(':')[0]];
        if (field === 'fav') {
            record.favorite = value;
        } else if (field.indexOf('s:') === 0) {
            var override = findSetting(record.settings, field.slice(2));
            override.present = value.present;
            override.value = value.value;
            // The revision of the new override is only known after the next read.
            override.revision = null;
        } else if (field === 'c:label' || field === 'c:prompt') {
            record[field.slice(2)].value = value;
        } else if (field === 'c:profile_id') {
            record.profileId = value;
        } else if (field === 'c:lock_profile') {
            record.locked = value;
        } else if (field === 'c:voicefilter') {
            record.voiceFilter.value = value;
        } else if (scope.indexOf('profile:') === 0) {
            connectorOf(field.slice(2)).value = value;
        } else {
            record.texts[field.slice(2)].value = value;
        }
    }

    // ---- Drawing -------------------------------------------------------------------------------

    // Whether the newest read is of the given kind and still running, or failed.
    function isLoading(what) { return view.status === 'loading' && view.what === what; }
    function isBroken(what) { return view.status === 'error' && view.what === what; }

    // Draws every part again from the last state and the kept edits, and keeps the keyboard where it
    // was when the same control still exists.
    function render() {
        var focused = document.activeElement;
        var focusKey = focused && focused.getAttribute ? (focused.getAttribute('data-fid') || focused.id) : '';
        wrappers = {};
        try {
            renderShell();
            if (page === 'globals') { renderGlobals(); }
            if (page === 'profiles') { renderProfiles(); }
            if (page === 'npcs') { renderNpcs(); }
            renderEditor();
        } catch (error) {
            // Data the page cannot draw is treated as a failed read, never shown half drawn.
            view.status = 'error';
            renderShell();
        }
        ['globals', 'profile:' + selectedProfile, 'npc:' + editorNpc].concat(Object.keys(wrappers)).forEach(mark);
        // A save result or a read can change what the unsaved-changes question lists.
        if (isUnsavedOpen()) { fillUnsaved(); }
        if (focusKey && (!document.activeElement || document.activeElement === document.body)) {
            var again = document.querySelector('[data-fid="' + focusKey.replace(/["\\]/g, '\\$&') + '"]') || byId(focusKey);
            if (again && !again.disabled) { again.focus(); }
        }
    }

    // The tabs, the status line and which page is visible.
    function renderShell() {
        PAGES.forEach(function (name) {
            var tab = byId('tab-' + name);
            var isActive = name === page;
            tab.classList.toggle('active', isActive);
            tab.setAttribute('aria-selected', isActive ? 'true' : 'false');
            tab.tabIndex = isActive ? 0 : -1;
            byId(name + '-page').hidden = !isActive;
            byId(name + '-page').classList.toggle('active', isActive);
        });
        var line = byId('status-line');
        var names = {globals: 'global settings', profiles: 'profiles', profile: 'profile', npcs: 'NPCs', npc: 'NPC'};
        line.parentNode.classList.toggle('error', view.status === 'error');
        line.textContent = view.status === 'loading' ? 'Loading ' + names[view.what] + '...'
            : view.status === 'error' ? 'The CHIM server could not be read. Press Reload to try again.'
            : saving ? 'Saving...'
            : canSave ? 'Showing what the CHIM server holds. Edits are saved only when you press Save.' : 'Showing what the CHIM server holds.';
        byId('reload-button').disabled = page === 'mcm' || !!saving || view.status === 'loading';
        byId('editor-reload').disabled = !!saving || view.status === 'loading';
        byId('save-notice').hidden = canSave;
    }

    // Global Settings: one tab per group, one card per part of the key, one row per setting.
    function renderGlobals() {
        var tabs = byId('global-tabs');
        var sections = byId('global-sections');
        clear(tabs);
        clear(sections);
        var data = store.globals;
        if (isLoading('globals') || isBroken('globals') || !data) {
            sections.appendChild(el('p', 'loading-row', isBroken('globals') ? 'Global settings are unavailable.' : 'Loading global settings...'));
            return;
        }
        var groups = [];
        data.settings.forEach(function (setting) { if (groups.indexOf(setting.group) < 0) { groups.push(setting.group); } });
        if (groups.indexOf(globalGroup) < 0) { globalGroup = groups[0] || ''; }
        groups.forEach(function (group) {
            // Short group names are abbreviations (stt, tts, llm) and are written in capitals.
            var tab = el('button', 'sub-tab' + (group === globalGroup ? ' active' : ''), group.length <= 3 ? group.toUpperCase() : group);
            tab.type = 'button';
            tab.id = 'global-tab-' + group;
            tab.setAttribute('role', 'tab');
            tab.setAttribute('aria-selected', group === globalGroup ? 'true' : 'false');
            tab.addEventListener('click', function () {
                globalGroup = group;
                render();
            });
            tabs.appendChild(tab);
        });
        // Settings of a group are gathered in cards by the second part of their key.
        var cards = {};
        data.settings.forEach(function (setting) {
            if (setting.group !== globalGroup) { return; }
            var parts = setting.key.split('.');
            var name = parts.length > 2 ? parts[1].replace(/_/g, ' ') : 'general';
            if (!cards[name]) {
                cards[name] = el('section', 'settings-section');
                cards[name].appendChild(el('h2', '', name.charAt(0).toUpperCase() + name.slice(1)));
                sections.appendChild(cards[name]);
            }
            var spec = setting.control === 'connector' ? connectorSpec(setting) : settingSpec(setting, setting.present ? '' : 'Default in use.');
            if (parts.length > 2) { spec.label = labelOf(parts.slice(1).join('.')); }
            cards[name].appendChild(fieldRow('globals', setting.key, spec, setting.value, editable('globals')));
        });
        if (!canSave) { note('globals', READ_ONLY_NOTE, ''); }
    }

    // Profiles: the slot summary and the list; the editor beside it is drawn by renderProfile().
    function renderProfiles() {
        var list = byId('profile-list');
        var slots = byId('profile-slot-summary');
        clear(list);
        clear(slots);
        var data = store.profiles;
        if (!data || isLoading('profiles') || isBroken('profiles')) {
            list.appendChild(el('p', 'loading-row', isBroken('profiles') ? 'Profiles are unavailable.' : 'Loading profiles...'));
        } else {
            [1, 2, 3, 4].forEach(function (slot) {
                var row = el('div', 'slot-summary-row');
                var owner = data.profiles.filter(function (profile) { return profile.slot === slot; })[0];
                row.appendChild(el('strong', '', 'Slot ' + slot));
                row.appendChild(el('span', '', owner ? owner.label : 'Empty'));
                slots.appendChild(row);
            });
            data.profiles.forEach(function (profile) {
                var card = el('button', 'profile-card' + (profile.id === selectedProfile ? ' active' : ''));
                card.type = 'button';
                card.id = 'profile-card-' + profile.id;
                card.setAttribute('aria-pressed', profile.id === selectedProfile ? 'true' : 'false');
                card.disabled = !!saving;
                var title = el('span', 'profile-card-title');
                title.appendChild(el('strong', '', profile.label));
                if (profile.slot !== null) {
                    var badges = el('span', 'profile-badges');
                    badges.appendChild(el('span', 'profile-badge', 'Slot ' + profile.slot));
                    title.appendChild(badges);
                }
                card.appendChild(title);
                card.appendChild(el('small', '', 'Profile ' + profile.id + (count(drafts, 'profile:' + profile.id) ? ' - unsaved edits' : '')));
                card.addEventListener('click', function () {
                    if (saving) { return; }
                    selectedProfile = profile.id;
                    requestRead('profile', {id: profile.id});
                });
                list.appendChild(card);
            });
            if (!data.complete) { list.appendChild(el('p', 'field-note', 'Only the first 100 profiles are listed.')); }
        }
        renderProfile();
        renderProfileActions();
    }

    // ---- Profile actions -----------------------------------------------------------------------

    // The profile actions before anything was asked.
    function newProfileAct() {
        return {pending: '', op: '', mode: '', copy: null, presets: null, presetsStatus: 'idle', note: '', noteKind: '', presetNote: '', presetKind: '', draftName: ''};
    }

    // The profile the editor shows after a completed read, or null.
    function shownProfile() {
        return store.profile && store.profile.id === selectedProfile && view.status === 'ready' && view.what === 'profile' ? store.profile : null;
    }

    // Sends one profile action with the next number; the answer comes to chim4ConfigProfileResult.
    function startProfileAction(op, extra) {
        if (profileAct.pending || saving || !canSave) { return; }
        var profile = shownProfile();
        var command = {action: 'profileAction', op: op, write: nextNumber(profileWrite)};
        if (profile) { command.id = profile.id; }
        Object.keys(extra || {}).forEach(function (key) { command[key] = extra[key]; });
        profileWrite = command.write;
        profileAct.pending = command.write;
        profileAct.op = op;
        if (op !== 'presets') {
            profileAct.note = 'Working...';
            profileAct.noteKind = '';
        }
        if (!sendCommand(command)) {
            profileAct.pending = '';
            profileAct.note = OUTCOME_TEXT.not_sent;
            profileAct.noteKind = 'error';
        }
        render();
    }

    // Lists the presets once the Profiles page shows a profile; Apply and the others need it.
    function startPresets() {
        if (page === 'profiles' && shownProfile() && canSave && profileAct.presetsStatus === 'idle' && !profileAct.pending && !saving) {
            profileAct.presetsStatus = 'loading';
            startProfileAction('presets');
        }
    }

    // A one-line name box with a confirm and a cancel button, for New and Save as new.
    function nameBox(box, label, maxLength, confirmText, onConfirm) {
        var field = el('label', 'form-field');
        field.appendChild(el('span', '', label));
        var input = el('input');
        input.type = 'text';
        input.maxLength = maxLength;
        input.id = box.id + '-name';
        // What was typed survives a redraw of the box.
        input.value = profileAct.draftName;
        field.appendChild(input);
        box.appendChild(field);
        var buttons = el('div', 'profile-action-buttons');
        var cancel = el('button', 'button secondary compact', 'Cancel');
        cancel.type = 'button';
        cancel.addEventListener('click', function () { profileAct.mode = ''; render(); });
        var confirm = el('button', 'button primary compact', confirmText);
        confirm.type = 'button';
        confirm.id = box.id + '-confirm';
        confirm.disabled = input.value.trim() === '';
        input.addEventListener('input', function () {
            profileAct.draftName = input.value;
            confirm.disabled = input.value.trim() === '';
        });
        input.addEventListener('keydown', function (event) {
            if ((event.key === 'Enter' || event.keyCode === 13) && input.value.trim() !== '') {
                event.preventDefault();
                onConfirm(input.value.trim());
            }
        });
        confirm.addEventListener('click', function () { onConfirm(input.value.trim()); });
        buttons.appendChild(cancel);
        buttons.appendChild(confirm);
        box.appendChild(buttons);
    }

    // A question with a confirm and a cancel button, for Delete, Overwrite and Copy.
    function confirmBox(box, text, confirmText, isDanger, onConfirm) {
        box.appendChild(el('p', '', text));
        var buttons = el('div', 'profile-action-buttons');
        var cancel = el('button', 'button secondary compact', 'Cancel');
        cancel.type = 'button';
        cancel.addEventListener('click', function () { profileAct.mode = ''; profileAct.copy = null; render(); });
        var confirm = el('button', 'button compact ' + (isDanger ? 'danger' : 'primary'), confirmText);
        confirm.type = 'button';
        confirm.id = box.id + '-confirm';
        confirm.addEventListener('click', onConfirm);
        buttons.appendChild(cancel);
        buttons.appendChild(confirm);
        box.appendChild(buttons);
    }

    // Draws New, Delete, the preset row and the copy question from the current state.
    function renderProfileActions() {
        var profile = shownProfile();
        var busy = !!profileAct.pending || !!saving;
        var listReady = !!store.profiles && !isLoading('profiles') && !isBroken('profiles');
        byId('profile-new').disabled = !canSave || busy || !listReady;
        byId('profile-delete').disabled = !canSave || busy || !profile || profile.isDefault;
        byId('profile-delete').title = profile && profile.isDefault ? 'The default profile cannot be deleted.' : '';
        var note = byId('profile-action-note');
        note.textContent = canSave ? profileAct.note : READ_ONLY_NOTE;
        note.className = 'field-note ' + profileAct.noteKind;

        var box = byId('profile-action-box');
        clear(box);
        box.hidden = profileAct.mode !== 'new' && profileAct.mode !== 'delete';
        if (profileAct.mode === 'new') {
            nameBox(box, 'New profile name', 128, 'Create', function (name) { startProfileAction('create', {label: name}); });
        } else if (profileAct.mode === 'delete' && profile) {
            confirmBox(box, 'Delete the profile "' + profile.label.value + '"? NPCs that use it go back to the default profile. This cannot be undone here.',
                'Delete', true, function () { startProfileAction('delete'); });
        }

        var select = byId('profile-preset-select');
        var presets = profileAct.presets || [];
        var chosen = select.value;
        clear(select);
        if (!presets.length) {
            select.appendChild(el('option', '', profileAct.presetsStatus === 'loading' ? 'Loading presets...' : 'No presets'));
        }
        presets.forEach(function (preset) {
            var option = el('option', '', preset.name);
            option.value = String(preset.id);
            select.appendChild(option);
        });
        if (presets.some(function (preset) { return String(preset.id) === chosen; })) { select.value = chosen; }
        var hasPreset = presets.length > 0;
        var unsaved = profile && count(drafts, 'profile:' + profile.id) > 0;
        select.disabled = !hasPreset || busy;
        // presetsUsable is false when the profile's settings read could not be named back to the server.
        var usable = !!profile && profile.presetsUsable === true;
        byId('profile-preset-apply').disabled = !canSave || busy || !usable || !hasPreset || unsaved;
        byId('profile-preset-overwrite').disabled = !canSave || busy || !usable || !hasPreset || unsaved;
        byId('profile-preset-save').disabled = !canSave || busy || !usable || unsaved;
        var status = byId('profile-preset-status');
        status.textContent = profileAct.presetNote || (unsaved ? 'Save or undo this profile\'s edits before using presets.'
            : profile && !usable ? 'Presets cannot be used with this profile here: a stored setting is malformed. ' + WEB_NOTE
            : 'Presets hold a profile\'s setting overrides. Export and Import need a file, which the game window cannot open.');
        status.className = 'profile-preset-status ' + profileAct.presetKind;
        var presetBox = byId('profile-preset-box');
        clear(presetBox);
        presetBox.hidden = !profile || ['presetSave', 'presetOverwrite', 'presetApply'].indexOf(profileAct.mode) < 0;
        var presetName = (presets.filter(function (preset) { return String(preset.id) === select.value; })[0] || {}).name;
        if (profile && profileAct.mode === 'presetSave') {
            nameBox(presetBox, 'New preset name', 60, 'Save preset', function (name) { startProfileAction('presetSave', {name: name}); });
        } else if (profile && profileAct.mode === 'presetApply' && presetName) {
            confirmBox(presetBox, 'Apply the preset "' + presetName + '" to "' + profile.label.value + '"? The preset\'s settings replace this profile\'s overrides.',
                'Apply', false, function () { startProfileAction('presetApply', {preset: Number(select.value)}); });
        } else if (profile && profileAct.mode === 'presetOverwrite' && presetName) {
            confirmBox(presetBox, 'Replace the preset "' + presetName + '" with the saved overrides of "' + profile.label.value + '"?', 'Overwrite', true,
                function () { startProfileAction('presetOverwrite', {preset: Number(select.value)}); });
        }

        var copyBox = byId('profile-copy-box');
        clear(copyBox);
        copyBox.hidden = !(profile && profileAct.mode === 'copy' && profileAct.copy);
        if (!copyBox.hidden) {
            var copy = profileAct.copy;
            var names = copy.names.join(', ') + (copy.count > copy.names.length ? ' and ' + (copy.count - copy.names.length) + ' more' : '');
            confirmBox(copyBox, (copy.present ? 'Copy the saved value of ' : 'Remove the override of ') + labelOf(copy.key) + ' (' + copy.key + ') '
                + (copy.present ? 'to ' : 'from ') + copy.count + (copy.count === 1 ? ' profile' : ' profiles') + (names ? ': ' + names : '') + '.',
                copy.present ? 'Copy to all' : 'Remove from all', false, function () { startProfileAction('copy', {key: copy.key}); });
        }
    }

    // Takes how a profile action ended. Only the action awaited counts.
    window.chim4ConfigProfileResult = function (json) {
        var result;
        try { result = JSON.parse(json); } catch (error) { return; }
        if (!result || !active || retired || result.opening !== opening || !profileAct.pending || result.write !== profileAct.pending
            || typeof result.outcome !== 'string') {
            return;
        }
        var op = profileAct.op;
        var data = result.data && typeof result.data === 'object' ? result.data : {};
        var message = typeof result.message === 'string' && result.message ? ' ' + result.message : '';
        profileAct.pending = '';
        if (result.outcome !== 'done') {
            var why = (result.outcome === 'conflict' ? 'It changed on the server meanwhile. Press Reload and try again.'
                : OUTCOME_TEXT[result.outcome] || OUTCOME_TEXT.unknown) + message;
            if (op === 'presets') {
                profileAct.presetsStatus = 'error';
                profileAct.presetNote = 'The presets could not be listed.' + message;
                profileAct.presetKind = 'error';
            } else if (op.indexOf('preset') === 0) {
                profileAct.presetNote = 'Not done. ' + why;
                profileAct.presetKind = 'error';
            } else {
                profileAct.note = 'Not done. ' + why;
                profileAct.noteKind = 'error';
            }
            profileAct.mode = '';
            profileAct.copy = null;
            render();
            return;
        }
        profileAct.mode = '';
        if (op === 'presets') {
            var list = Array.isArray(data.presets) ? data.presets.filter(function (preset) {
                return preset && typeof preset.id === 'number' && typeof preset.name === 'string';
            }) : [];
            profileAct.presets = list;
            profileAct.presetsStatus = 'ready';
            profileAct.note = '';
        } else if (op === 'create') {
            profileAct.note = 'Profile created.';
            profileAct.noteKind = 'ok';
            if (typeof data.id === 'number') { selectedProfile = data.id; }
            requestRead('profiles');
        } else if (op === 'delete') {
            profileAct.note = 'Profile deleted.';
            profileAct.noteKind = 'ok';
            delete drafts['profile:' + selectedProfile];
            selectedProfile = 0;
            requestRead('profiles');
        } else if (op === 'copyPreview') {
            if (typeof data.count === 'number' && Array.isArray(data.names) && typeof data.key === 'string' && typeof data.present === 'boolean') {
                profileAct.copy = data;
                profileAct.mode = 'copy';
                profileAct.note = '';
            } else {
                profileAct.note = 'Not done. ' + OUTCOME_TEXT.unknown;
                profileAct.noteKind = 'error';
            }
        } else if (op === 'copy') {
            profileAct.copy = null;
            profileAct.note = 'Copied to ' + data.destinations + (data.destinations === 1 ? ' profile' : ' profiles') + ' (' + data.changed + ' changed).';
            profileAct.noteKind = 'ok';
            requestRead('profile', {id: selectedProfile});
        } else {
            profileAct.presetNote = op === 'presetApply' ? 'Preset applied: ' + data.updated + ' settings updated.'
                : op === 'presetSave' ? 'Preset saved.' : 'Preset overwritten.';
            profileAct.presetKind = 'ok';
            profileAct.presetsStatus = 'idle';
            if (op === 'presetApply') { requestRead('profile', {id: selectedProfile}); }
        }
        render();
        // The copy question appears at the top of the overrides; bring it into view with its button focused.
        if (op === 'copyPreview' && profileAct.mode === 'copy' && byId('profile-copy-box-confirm')) {
            byId('profile-copy-box').scrollIntoView({block: 'center'});
            byId('profile-copy-box-confirm').focus();
        }
        startPresets();
    };

    // The profile editor: name, slot, prompt, connector choices and setting overrides.
    function renderProfile() {
        var body = byId('profile-body');
        var empty = byId('profile-empty');
        var profile = store.profile && store.profile.id === selectedProfile ? store.profile : null;
        var busy = isLoading('profile') || isBroken('profile');
        body.hidden = !profile || busy;
        empty.hidden = !!profile && !busy;
        empty.textContent = isBroken('profile') ? 'This profile is unavailable.' : isLoading('profile') ? 'Loading profile...'
            : 'Select a profile to see its settings.';
        byId('profile-editor-name').textContent = profile ? (shown('profile:' + profile.id, 'c:label', profile.label.value) || 'Profile ' + profile.id) : 'Select a profile';
        if (!profile || busy) {
            byId('profile-save').disabled = true;
            return;
        }
        var scope = 'profile:' + profile.id;
        var canEdit = editable(scope);
        var core = byId('profile-core');
        clear(core);
        core.appendChild(fieldRow(scope, 'c:label', {control: 'text', label: 'Name', maxLength: 128, maxBytes: 128, required: true,
            note: profile.label.editable ? '' : 'Too long to edit here. ' + WEB_NOTE}, profile.label.value, canEdit && profile.label.editable));
        var slot = el('label', 'field');
        slot.appendChild(el('span', '', 'Slot'));
        var slotValue = el('input');
        slotValue.readOnly = true;
        slotValue.value = profile.slot === null ? 'No slot' : String(profile.slot);
        slot.appendChild(slotValue);
        slot.appendChild(el('small', '', 'Read only here.'));
        core.appendChild(slot);
        var fallback = el('label', 'toggle-field profile-default-card');
        var check = el('input');
        check.type = 'checkbox';
        check.checked = profile.isDefault;
        check.disabled = true;
        fallback.appendChild(check);
        fallback.appendChild(el('span', '', 'Default NPC Profile'));
        fallback.title = 'Set in the server\'s configuration file.';
        core.appendChild(fallback);
        var prompt = byId('profile-prompt');
        clear(prompt);
        prompt.appendChild(fieldRow(scope, 'c:prompt', {control: 'multiline', rows: 7, label: 'Prompt',
            note: profile.prompt.editable ? '' : 'Too long to edit here. ' + WEB_NOTE}, profile.prompt.value, canEdit && profile.prompt.editable));

        var connectors = byId('profile-connectors');
        clear(connectors);
        profile.connectors.forEach(function (connector) {
            var card = el('section', 'settings-section');
            card.appendChild(el('h2', '', connector.label));
            var options = [{value: null, label: 'Use the default profile\'s'}].concat(connector.options.map(function (option) {
                return {value: option.id, label: option.label + (option.model ? ' (' + option.model + ')' : '')};
            }));
            card.appendChild(fieldRow(scope, 'c:' + connector.column, {control: 'select', label: 'Connector', options: options}, connector.value, canEdit));
            connectors.appendChild(card);
        });
        if (!profile.connectors.length) { connectors.appendChild(el('p', 'field-note', 'No connector choices were returned.')); }

        var overrides = byId('profile-override-sections');
        clear(overrides);
        profile.settings.forEach(function (setting) { overrides.appendChild(overrideRow(scope, setting)); });
        if (!canSave) { note(scope, READ_ONLY_NOTE, ''); }
    }

    // CHIM NPCs: the filter choices, the count, the page of cards and the paging buttons.
    function renderNpcs() {
        var grid = byId('npc-grid');
        var data = store.npcs;
        clear(grid);
        var filter = byId('profile-filter');
        if (data) {
            var chosen = String(npcQuery.profile || '');
            clear(filter);
            filter.appendChild(el('option', '', 'All profiles')).value = '';
            data.profiles.forEach(function (profile) { filter.appendChild(el('option', '', profile.label)).value = String(profile.id); });
            filter.value = chosen;
        }
        var loading = isLoading('npcs');
        var broken = isBroken('npcs');
        byId('status-text').textContent = broken ? 'NPCs are unavailable.' : loading || !data ? 'Loading NPCs...' : 'All NPCs the CHIM server knows.';
        byId('result-count').textContent = data && !loading && !broken ? data.total + (data.total === 1 ? ' NPC' : ' NPCs') : '';
        var pages = data ? Math.max(1, Math.ceil(data.total / data.pageSize)) : 1;
        var current = data ? Math.floor(data.offset / data.pageSize) + 1 : 1;
        byId('page-label').textContent = 'Page ' + current + ' of ' + pages;
        byId('previous-page').disabled = !data || loading || !!saving || current <= 1;
        byId('next-page').disabled = !data || loading || !!saving || current >= pages;
        filter.disabled = !!saving;
        byId('search-input').disabled = !!saving;
        byId('refresh-button').disabled = !!saving;
        if (!data || loading || broken) { return; }
        if (!data.npcs.length) {
            grid.appendChild(el('div', 'empty-state', 'No NPCs match.'));
            return;
        }
        data.npcs.forEach(function (npc) {
            var card = el('button', 'npc-card');
            card.type = 'button';
            card.id = 'npc-card-' + npc.id;
            card.disabled = !!saving;
            card.appendChild(el('span', 'npc-card-portrait', npc.name.charAt(0).toUpperCase() || '?')).setAttribute('aria-hidden', 'true');
            var copy = el('span', 'npc-card-copy');
            copy.appendChild(el('span', 'npc-card-name', npc.name || 'NPC ' + npc.id)).style.display = 'block';
            copy.appendChild(el('span', 'npc-card-meta', npc.occupation || 'NPC ' + npc.id)).style.display = 'block';
            copy.appendChild(el('span', 'npc-card-profile', profileLabel(npc.profileId))).style.display = 'block';
            var flags = el('span', 'npc-card-flags');
            if (npc.favorite) { flags.appendChild(el('span', 'pill good', 'Favorite')); }
            if (npc.locked) { flags.appendChild(el('span', 'pill', 'Locked')); }
            if (count(drafts, 'npc:' + npc.id)) { flags.appendChild(el('span', 'pill nearby', 'Unsaved edits')); }
            copy.appendChild(flags);
            card.appendChild(copy);
            card.addEventListener('click', function () { openEditor(npc.id); });
            grid.appendChild(card);
        });
    }

    // The name of a profile for an NPC card; an NPC without one uses the default profile.
    function profileLabel(id) {
        if (id === null) { return 'Default profile'; }
        // The NPC list's profiles, else the NPC read's own (the editor key opens without the list).
        var source = store.npcs || store.npc;
        var match = source ? source.profiles.filter(function (profile) { return profile.id === id; })[0] : null;
        return match ? match.label : 'Profile ' + id;
    }

    // The NPC editor: its tabs, and the values of the NPC it was opened for.
    function renderEditor() {
        var backdrop = byId('editor-backdrop');
        backdrop.classList.toggle('hidden', !editorNpc);
        byId('settings-shell').setAttribute('aria-hidden', editorNpc ? 'true' : 'false');
        if (!editorNpc) { return; }
        var npc = store.npc && store.npc.id === editorNpc ? store.npc : null;
        var busy = isLoading('npc') || isBroken('npc') || !npc;
        var scope = 'npc:' + editorNpc;
        Array.prototype.forEach.call(document.querySelectorAll('.editor-tab'), function (tab) {
            var isActive = tab.getAttribute('data-tab') === editorTab;
            tab.classList.toggle('active', isActive);
            tab.setAttribute('aria-selected', isActive ? 'true' : 'false');
            tab.tabIndex = isActive ? 0 : -1;
        });
        Array.prototype.forEach.call(document.querySelectorAll('.tab-panel'), function (panel) {
            var isActive = !busy && panel.getAttribute('data-panel') === editorTab;
            panel.classList.toggle('active', isActive);
            panel.hidden = !isActive;
        });
        var loading = byId('editor-loading');
        loading.hidden = !busy;
        loading.textContent = isBroken('npc') ? 'This NPC is unavailable. Press Reload to try again.' : 'Loading NPC...';
        byId('editor-title').textContent = npc ? npc.name || 'NPC ' + npc.id : 'NPC Profile';
        byId('editor-subtitle').textContent = npc ? 'NPC ' + npc.id + ' - ' + profileLabel(npc.profileId) : '';
        byId('editor-portrait').textContent = npc ? npc.name.charAt(0).toUpperCase() : '';
        if (busy) {
            byId('save-button').disabled = true;
            return;
        }
        var canEdit = editable(scope);
        byId('npc-name').value = npc.name;
        byId('npc-base').value = npc.shown.base;
        // From the game; an older plugin sends none of the three.
        byId('npc-gender').value = typeof npc.shown.gender === 'string' ? npc.shown.gender : '';
        byId('npc-race').value = typeof npc.shown.race === 'string' ? npc.shown.race : '';
        byId('npc-ref').value = typeof npc.shown.refId === 'string' ? npc.shown.refId : '';
        byId('npc-goals').value = npc.shown.goals;

        // The voice filter is a choice among the filters the server lists; a stored filter outside
        // that list is shown as it is and can only be replaced by a listed one.
        var filterField = byId('npc-voicefilter-field');
        var filter = fieldRow(scope, 'c:voicefilter', {control: 'select', label: 'Voice filter', options: npc.voiceFilter.options,
            className: 'form-field', note: npc.voiceFilter.editable ? '' : 'Not editable here. ' + WEB_NOTE},
            npc.voiceFilter.value, canEdit && npc.voiceFilter.editable);
        filter.id = 'npc-voicefilter-field';
        filterField.parentNode.replaceChild(filter, filterField);

        var profileField = byId('npc-profile-field');
        var options = [{value: null, label: 'Default profile'}].concat(npc.profiles.map(function (profile) {
            return {value: profile.id, label: profile.label};
        }));
        var replacement = fieldRow(scope, 'c:profile_id', {control: 'select', label: 'Profile', options: options, className: 'form-field'},
            npc.profileId, canEdit && npc.profileEditable);
        replacement.id = 'npc-profile-field';
        profileField.parentNode.replaceChild(replacement, profileField);

        [['npc-favorite', 'fav', npc.favorite, npc.favoriteEditable], ['npc-locked', 'c:lock_profile', npc.locked, npc.lockedEditable]].forEach(function (flag) {
            var box = byId(flag[0]);
            box.checked = shown(scope, flag[1], flag[2]);
            box.disabled = !canEdit || !flag[3];
            box.setAttribute('data-fid', scope + '|' + flag[1]);
            box.onchange = function () { edit(scope, flag[1], flag[2], {ok: true, value: box.checked}); };
            track(scope, flag[1], byId(flag[0] + '-field'));
        });

        var toggles = byId('feature-toggles');
        var others = byId('npc-settings');
        clear(toggles);
        clear(others);
        npc.settings.forEach(function (setting) {
            if (setting.control === 'bool') { toggles.appendChild(featureCard(scope, setting)); } else { others.appendChild(overrideRow(scope, setting)); }
        });
        if (!npc.settings.length) { toggles.appendChild(el('p', 'field-note', 'No settings can be overridden for an NPC.')); }

        Array.prototype.forEach.call(document.querySelectorAll('[data-text]'), function (holder) {
            var column = holder.getAttribute('data-text');
            var text = npc.texts[column];
            // data-line marks a one-line value with its longest length in bytes.
            var line = Number(holder.getAttribute('data-line')) || 0;
            clear(holder);
            holder.appendChild(fieldRow(scope, 'c:' + column, {control: line ? 'text' : 'multiline', rows: Number(holder.getAttribute('data-rows')),
                maxBytes: line || undefined, label: holder.getAttribute('data-label'), className: 'form-field',
                note: text.editable ? '' : 'Too long or not text: not editable here. ' + WEB_NOTE}, text.value, canEdit && text.editable));
        });
        if (!canSave) { note(scope, READ_ONLY_NOTE, ''); }
        renderRelation(npc);
        renderHistory();
        renderMoves(npc);
        renderSchedules();
    }

    // ---- Relationships -------------------------------------------------------------------------

    // The Relationships tab before anything was listed or picked.
    function newRelation() {
        return {list: {status: 'idle', data: null, offset: 0, search: ''}, other: null, reversed: false, pair: {status: 'none', data: null},
            form: null, saving: '', note: '', noteKind: ''};
    }

    // Forgets the list, the NPC picked and the pair. Used when the editor closes or reads its NPC:
    // an answer still on its way then finds nothing waiting for it.
    function resetRelation() {
        relation = newRelation();
        byId('relation-search').value = '';
        historyTab = newHistory();
        byId('history-type').value = '';
        npcMove = {pending: '', note: '', kind: ''};
        schedulesTab = {status: 'idle', data: null};
    }

    // Sends one read of the Relationships tab with the next number of its kind. It names the NPC
    // read the editor shows, so the plugin can tell a read asked for an earlier NPC from this one.
    function sendRelationRead(what, command) {
        command.action = 'relation';
        command.what = what;
        command.read = request;
        command.request = nextNumber(relationReceipts[what]);
        relationReceipts[what] = command.request;
        return sendCommand(command);
    }

    // Reads one page of NPCs to pick the other NPC from, with the current search text.
    function readRelationNpcs() {
        relation.list.status = sendRelationRead('npcs', {offset: relation.list.offset, search: relation.list.search}) ? 'loading' : 'error';
        render();
    }

    // The pair on screen: the editor's NPC sees the other NPC, or the reverse after a switch.
    function relationPair() {
        return relation.reversed ? {source: relation.other.id, target: editorNpc} : {source: editorNpc, target: relation.other.id};
    }

    // Reads how the source of the pair on screen sees its target. What was shown before leaves the
    // screen at once, so a value of another pair or direction is never read as this one.
    function readRelationPair() {
        if (!relation.other || !editorNpc) { return; }
        relation.pair = {status: sendRelationRead('pair', relationPair()) ? 'loading' : 'error', data: null};
        relation.form = null;
        relation.note = '';
        relation.noteKind = '';
        render();
    }

    // The first time a side tab is shown for an NPC, its first read starts: the list of other NPCs
    // for Relationships, the newest events for History.
    function startRelation() {
        var isLoaded = editorNpc && store.npc && store.npc.id === editorNpc && view.status === 'ready' && view.what === 'npc';
        if (isLoaded && editorTab === 'relationships' && relation.list.status === 'idle') { readRelationNpcs(); }
        if (isLoaded && editorTab === 'history' && historyTab.status === 'idle') { readHistory(); }
        if (isLoaded && editorTab === 'schedules' && schedulesTab.status === 'idle') { readSchedules(); }
    }

    // ---- Visit, Teleport and Return -------------------------------------------------------------

    // Sends one move of the NPC the editor shows.
    function startMove(op) {
        if (npcMove.pending || saving || !editorNpc || !store.npc || store.npc.id !== editorNpc) { return; }
        // Visit closes the window, so unsaved edits are asked about first, as when closing.
        if (op === 'visit' && hasEdits()) {
            unsavedThen = 'visit';
            openUnsaved();
            return;
        }
        sendMove(op);
    }

    // Sends one move of the NPC the editor shows, without asking anything.
    function sendMove(op) {
        var command = {action: 'npcMove', op: op, id: editorNpc, write: nextNumber(moveWrite)};
        moveWrite = command.write;
        npcMove = {pending: command.write, note: 'Working...', kind: ''};
        if (!sendCommand(command)) {
            npcMove = {pending: '', note: OUTCOME_TEXT.not_sent, kind: 'error'};
        }
        render();
    }

    // Draws the three move buttons and the line that says how the last move ended.
    function renderMoves(npc) {
        var travel = npc.travel;
        var busy = !!npcMove.pending || !!saving;
        byId('npc-visit').disabled = busy || !travel.present;
        byId('npc-teleport').disabled = busy || !travel.present;
        byId('npc-return').disabled = busy || !travel.present || !travel.canReturn;
        var status = byId('npc-move-status');
        status.textContent = npcMove.note || (travel.present ? '' : MOVE_TEXT.absent);
        status.className = 'action-status ' + npcMove.kind;
    }

    // Takes how a move ended. Only the move awaited counts.
    window.chim4ConfigMoveResult = function (json) {
        var result;
        try { result = JSON.parse(json); } catch (error) { return; }
        if (!result || !active || retired || result.opening !== opening || !npcMove.pending || result.write !== npcMove.pending
            || typeof result.outcome !== 'string') {
            return;
        }
        if (store.npc && typeof result.canReturn === 'boolean') { store.npc.travel.canReturn = result.canReturn; }
        var done = {visit: 'The player was moved to this NPC.', teleport: 'This NPC was moved to the player.', 'return': 'This NPC was moved back.'};
        npcMove = result.outcome === 'done' ? {pending: '', note: done[result.op] || 'Done.', kind: 'ok'}
            : {pending: '', note: 'Not moved. ' + (MOVE_TEXT[result.outcome] || OUTCOME_TEXT[result.outcome] || OUTCOME_TEXT.invalid), kind: 'error'};
        render();
    };

    // ---- Schedules -----------------------------------------------------------------------------

    // Reads the NPC's schedules. What was shown leaves the screen.
    function readSchedules() {
        if (!editorNpc) { return; }
        schedulesTab = {status: sendRelationRead('schedules', {}) ? 'loading' : 'error', data: null};
        render();
    }

    // A minute of the game day as a 24-hour clock time.
    function clockOf(minute) {
        var hours = Math.floor(minute / 60);
        var minutes = minute % 60;
        return (hours < 10 ? '0' : '') + hours + ':' + (minutes < 10 ? '0' : '') + minutes;
    }

    // A length in game minutes, in hours and minutes.
    function lengthOf(minutes) {
        var hours = Math.floor(minutes / 60);
        var rest = minutes % 60;
        return hours ? hours + ' h' + (rest ? ' ' + rest + ' min' : '') : rest + ' min';
    }

    // A destination key as the server writes it: "game:<plugin>:<form>", "curated:<id>" or "player:<id>".
    function destinationOf(key) {
        var parts = key.split(':');
        if (parts[0] === 'game' && parts.length === 3) { return parts[1] + ' ' + parts[2]; }
        if (parts[0] === 'curated' && parts.length === 2) { return 'Named place #' + parts[1]; }
        if (parts[0] === 'player' && parts.length === 2) { return 'Player place #' + parts[1]; }
        return key;
    }

    // Draws the Schedules tab: one card per schedule, in the order the server keeps them.
    function renderSchedules() {
        var list = byId('schedules-list');
        clear(list);
        var data = schedulesTab.status === 'ready' ? schedulesTab.data : null;
        byId('schedules-count').textContent = data ? data.schedules.length + ' of at most ' + data.max + ' schedules' : 'Schedules';
        byId('schedules-refresh').disabled = schedulesTab.status === 'loading';
        if (schedulesTab.status === 'loading' || schedulesTab.status === 'idle') {
            list.appendChild(el('p', 'loading-row', 'Loading schedules...'));
            return;
        }
        if (!data) {
            list.appendChild(el('p', 'field-note error', schedulesTab.status === 'malformed' ? 'Malformed: the server\'s answer cannot be shown.'
                : 'The schedules could not be read. Press Refresh to try again.'));
            return;
        }
        if (!data.schedules.length) {
            list.appendChild(el('p', 'field-note', 'This NPC has no schedules in this playthrough.'));
        }
        data.schedules.forEach(function (schedule) {
            var row = el('article', 'history-event');
            row.setAttribute('role', 'listitem');
            row.id = 'schedule-' + schedule.id;
            var head = el('div', 'history-event-head');
            head.appendChild(el('span', 'pill' + (schedule.enabled ? ' good' : ''), schedule.enabled ? 'On' : 'Off'));
            head.appendChild(el('span', 'pill nearby', schedule.kind === 'stay' ? 'Stay' : 'Visit'));
            head.appendChild(el('strong', '', schedule.name));
            row.appendChild(head);
            // Sets out "travel" minutes before arriving, and leaves once the stay is over.
            var setsOut = (schedule.arrive - schedule.travel + 1440) % 1440;
            var leaves = (schedule.arrive + schedule.duration) % 1440;
            row.appendChild(el('p', 'history-event-text', 'Sets out at ' + clockOf(setsOut) + ' (' + lengthOf(schedule.travel) + ' of travel), arrives at '
                + clockOf(schedule.arrive) + ' at ' + destinationOf(schedule.destination) + ', stays ' + lengthOf(schedule.duration)
                + ' and leaves at ' + clockOf(leaves) + '.'));
            list.appendChild(row);
        });
    }

    // True when data has the parts the Schedules tab draws.
    function isValidSchedules(data) {
        return !!data && Array.isArray(data.schedules) && typeof data.max === 'number' && data.schedules.every(function (schedule) {
            return schedule && typeof schedule.id === 'string' && typeof schedule.name === 'string' && typeof schedule.destination === 'string'
                && (schedule.kind === 'visit' || schedule.kind === 'stay') && typeof schedule.enabled === 'boolean'
                && [schedule.arrive, schedule.travel, schedule.duration].every(function (value) { return typeof value === 'number' && value >= 0; });
        });
    }

    // ---- History -------------------------------------------------------------------------------

    // The History tab before anything was read.
    function newHistory() {
        return {status: 'idle', data: null, offset: 0};
    }

    // Reads one page of the NPC's events at the current offset. What was shown leaves the screen.
    function readHistory() {
        if (!editorNpc) { return; }
        historyTab.status = sendRelationRead('history', {offset: historyTab.offset}) ? 'loading' : 'error';
        historyTab.data = null;
        render();
    }

    // Draws the History tab: the events of the page read that match the chosen type, and paging.
    function renderHistory() {
        var list = byId('history-list');
        var wanted = byId('history-type').value;
        clear(list);
        if (historyTab.status === 'loading' || historyTab.status === 'idle') {
            list.appendChild(el('p', 'loading-row', 'Loading history...'));
        } else if (historyTab.status === 'error') {
            list.appendChild(el('p', 'field-note error', 'The history could not be read. Press Refresh to try again.'));
        } else if (historyTab.status === 'missing') {
            list.appendChild(el('p', 'field-note error', 'Missing: the CHIM server does not have the playthrough of this game or this NPC.'));
        } else if (historyTab.status === 'malformed') {
            list.appendChild(el('p', 'field-note error', 'Malformed: the server\'s answer cannot be shown.'));
        } else {
            var shownEvents = historyTab.data.events.filter(function (event) { return !wanted || event.type === wanted; });
            if (!historyTab.data.events.length) {
                list.appendChild(el('p', 'field-note', 'No events are stored for this NPC.'));
            } else if (!shownEvents.length) {
                list.appendChild(el('p', 'field-note', 'No events of this type on this page.'));
            }
            shownEvents.forEach(function (event) {
                var row = el('article', 'history-event');
                row.setAttribute('role', 'listitem');
                row.id = 'history-event-' + event.id;
                var head = el('div', 'history-event-head');
                head.appendChild(el('span', 'pill' + (event.type === 'editor.event' ? ' nearby' : ''), HISTORY_LABELS[event.type] || HISTORY_LABELS.other));
                if (event.time) { head.appendChild(el('span', '', event.time.replace('T', ' ').slice(0, 16))); }
                if (event.recipients) { head.appendChild(el('span', '', 'Shared with ' + event.recipients + (event.recipients === 1 ? ' NPC' : ' NPCs'))); }
                row.appendChild(head);
                row.appendChild(el('p', 'history-event-text', event.text === null ? '(No text)' : event.text));
                list.appendChild(row);
            });
        }
        var data = historyTab.status === 'ready' ? historyTab.data : null;
        var pages = data ? Math.max(1, Math.ceil(data.total / data.pageSize)) : 1;
        var current = data ? Math.floor(data.offset / data.pageSize) + 1 : 1;
        byId('history-page-label').textContent = 'Page ' + current + ' of ' + pages + (data ? ' (' + data.total + ' events)' : '');
        byId('history-previous').disabled = !data || current <= 1;
        byId('history-next').disabled = !data || current >= pages;
        byId('history-refresh').disabled = historyTab.status === 'loading';
    }

    // True when data has the parts the History tab draws.
    function isValidHistory(data) {
        return !!data && Array.isArray(data.events) && typeof data.total === 'number' && typeof data.offset === 'number' && data.pageSize > 0
            && data.events.every(function (event) {
                return event && typeof event.id === 'number' && typeof event.type === 'string' && typeof event.time === 'string'
                    && (event.text === null || typeof event.text === 'string') && (event.recipients === null || typeof event.recipients === 'number');
            });
    }

    // Shows one tab of the NPC editor.
    function showEditorTab(name) {
        editorTab = name;
        render();
        startRelation();
    }

    // Searches the NPC list from its first page with the text typed, bounded like the main search.
    function searchRelationNpcs() {
        var text = byId('relation-search').value.trim().slice(0, 64);
        while (byteLength(text) > 64) { text = text.slice(0, -1); }
        relation.list.search = text;
        relation.list.offset = 0;
        readRelationNpcs();
    }

    // One read-only value of a relationship. An empty value says "Not set"; a value the plugin could
    // not pass on (null) says so instead of showing something else.
    function relationField(label, value, rows) {
        var wrapper = el('label', 'form-field');
        wrapper.appendChild(el('span', '', label));
        var box = el(rows ? 'textarea' : 'input');
        if (rows) { box.rows = rows; }
        box.readOnly = true;
        box.value = value === null || value === undefined ? '' : String(value);
        box.placeholder = value === null || value === undefined ? 'Cannot be shown' : 'Not set';
        wrapper.appendChild(box);
        if (value === null || value === undefined) {
            wrapper.appendChild(el('small', 'field-note error', 'Malformed: the server\'s value for this field cannot be shown.'));
        }
        return wrapper;
    }

    // ---- Relationship editing ------------------------------------------------------------------

    // The values the pair form starts from: what the last pair read showed.
    function relationFormOf(data) {
        return {type: data.type, affinity: String(data.affinity), relationDetail: data.relationDetail, customInfo: data.customInfo,
            locked: data.locked === true};
    }

    // True while the pair form holds a value that differs from what the pair read showed.
    function isRelationDirty() {
        if (!relation.form || relation.pair.status !== 'ready') { return false; }
        return !same(relation.form, relationFormOf(relation.pair.data));
    }

    // Checks the pair form like the server will; returns the problem to show, or ''.
    function relationProblem() {
        var form = relation.form;
        var affinity = Number(form.affinity.trim());
        if (!RELATION_TYPE_PATTERN.test(form.type)) {
            return 'Type: lowercase letters, digits, - or _, starting with a letter, at most 50 characters.';
        }
        if (form.affinity.trim() === '' || Math.floor(affinity) !== affinity || affinity < -100 || affinity > 100) {
            return 'Affinity: a whole number from -100 to 100.';
        }
        if (Array.from(form.relationDetail).length > 512) { return 'Relation detail: at most 512 characters.'; }
        if (Array.from(form.customInfo).length > 4096) { return 'Custom info: at most 4096 characters.'; }
        if (/\u0000/.test(form.relationDetail + form.customInfo)) { return 'The texts cannot hold a NUL character.'; }
        return '';
    }

    // Enables Save relationship and shows the form's problem, without drawing the form again.
    function markRelationForm() {
        var button = byId('relation-save-button');
        if (!button) { return; }
        var problem = relationProblem();
        var noteNode = byId('relation-save-note');
        button.disabled = !canSave || !!relation.saving || !isRelationDirty() || !!problem;
        noteNode.textContent = problem || relation.note;
        noteNode.className = 'save-note ' + (problem ? 'error' : relation.noteKind);
    }

    // One editable value of the pair form; typing changes the form only.
    function relationInput(label, key, rows, extra) {
        var wrapper = el('label', 'form-field');
        wrapper.appendChild(el('span', '', label));
        var box = el(rows ? 'textarea' : 'input');
        if (rows) { box.rows = rows; } else { box.type = extra && extra.number ? 'number' : 'text'; }
        if (extra && extra.number) { box.min = '-100'; box.max = '100'; box.step = '1'; }
        if (extra && extra.maxLength) { box.maxLength = extra.maxLength; }
        if (extra && extra.placeholder) { box.placeholder = extra.placeholder; }
        box.id = 'relation-' + key;
        box.value = relation.form[key];
        box.disabled = !canSave || !!relation.saving;
        box.addEventListener('input', function () {
            relation.form[key] = box.value;
            relation.note = '';
            markRelationForm();
        });
        wrapper.appendChild(box);
        return wrapper;
    }

    // Sends the pair form as one save of the pair on screen, at the revision its read showed.
    function saveRelation() {
        if (relation.saving || !canSave || !relation.other || relation.pair.status !== 'ready' || relationProblem() || !isRelationDirty()) { return; }
        var pair = relationPair();
        var form = relation.form;
        var command = {action: 'relationSave', read: request, pair: relationReceipts.pair, write: nextNumber(relationWrite),
            source: pair.source, target: pair.target, type: form.type, affinity: Number(form.affinity.trim()),
            relationDetail: form.relationDetail, customInfo: form.customInfo, locked: form.locked};
        relationWrite = command.write;
        relation.saving = command.write;
        relation.note = 'Saving...';
        relation.noteKind = '';
        if (!sendCommand(command)) {
            relation.saving = '';
            relation.note = 'Not saved. ' + OUTCOME_TEXT.not_sent;
            relation.noteKind = 'error';
        }
        render();
    }

    // Draws the pair form: type, affinity, the two texts, the pair's own lock and Save relationship.
    function renderRelationForm(box, data) {
        if (!relation.form) { relation.form = relationFormOf(data); }
        var grid = el('div', 'form-grid two-columns');
        grid.appendChild(relationInput('Type', 'type', 0, {maxLength: 50, placeholder: 'friend, rival, liege...'}));
        grid.appendChild(relationInput('Affinity (-100 to 100)', 'affinity', 0, {number: true}));
        box.appendChild(grid);
        box.appendChild(relationInput('Relation detail', 'relationDetail', 3));
        box.appendChild(relationInput('Custom info', 'customInfo', 5));
        var lock = el('label', 'check-field');
        var check = el('input');
        check.type = 'checkbox';
        check.id = 'relation-locked';
        check.checked = relation.form.locked;
        check.disabled = !canSave || !!relation.saving;
        check.addEventListener('change', function () {
            relation.form.locked = check.checked;
            relation.note = '';
            markRelationForm();
        });
        lock.appendChild(check);
        lock.appendChild(el('span', '', 'Lock automatic updates of this pair'));
        box.appendChild(lock);
        var bar = el('div', 'relation-save');
        var noteNode = el('span', 'save-note');
        noteNode.id = 'relation-save-note';
        noteNode.setAttribute('role', 'status');
        bar.appendChild(noteNode);
        var undo = el('button', 'button secondary compact', 'Undo changes');
        undo.type = 'button';
        undo.id = 'relation-undo';
        undo.disabled = !!relation.saving;
        undo.addEventListener('click', function () {
            relation.form = relationFormOf(data);
            relation.note = '';
            render();
        });
        bar.appendChild(undo);
        var button = el('button', 'button primary', 'Save relationship');
        button.type = 'button';
        button.id = 'relation-save-button';
        button.addEventListener('click', saveRelation);
        bar.appendChild(button);
        box.appendChild(bar);
        markRelationForm();
    }

    // Draws the Relationships tab: the list to pick from, the direction line and the pair.
    function renderRelation(npc) {
        var name = npc.name || 'NPC ' + npc.id;
        var list = relation.list;
        var isListing = list.status === 'loading';
        var holder = byId('relation-candidates');
        clear(holder);
        if (list.status === 'error') {
            holder.appendChild(el('p', 'field-note error', 'The NPC list could not be read. Press Search to try again.'));
        } else if (isListing || !list.data) {
            holder.appendChild(el('p', 'field-note', isListing ? 'Loading NPCs...' : 'Press Search to list NPCs.'));
        } else if (!list.data.npcs.length) {
            holder.appendChild(el('p', 'field-note', 'No NPCs match.'));
        } else {
            list.data.npcs.forEach(function (candidate) {
                var isSelf = candidate.id === npc.id;
                var isChosen = !!relation.other && relation.other.id === candidate.id;
                var label = candidate.name || 'NPC ' + candidate.id;
                var button = el('button', 'relation-candidate' + (isChosen ? ' active' : ''), label + (isSelf ? ' (this NPC)' : ''));
                button.type = 'button';
                button.id = 'relation-npc-' + candidate.id;
                button.title = label;
                button.disabled = isSelf;
                button.setAttribute('aria-pressed', isChosen ? 'true' : 'false');
                button.addEventListener('click', function () {
                    relation.other = {id: candidate.id, name: label};
                    readRelationPair();
                });
                holder.appendChild(button);
            });
        }
        var pages = list.data ? Math.max(1, Math.ceil(list.data.total / list.data.pageSize)) : 1;
        var current = list.data ? Math.floor(list.data.offset / list.data.pageSize) + 1 : 1;
        byId('relation-page-label').textContent = 'Page ' + current + ' of ' + pages;
        byId('relation-previous').disabled = !list.data || isListing || current <= 1;
        byId('relation-next').disabled = !list.data || isListing || current >= pages;
        byId('relation-search-button').disabled = isListing;

        var pair = relation.pair;
        var from = relation.other && relation.reversed ? relation.other.name : name;
        var to = relation.other && relation.reversed ? name : relation.other ? relation.other.name : '';
        byId('relation-direction-label').textContent = relation.other ? 'How ' + from + ' sees ' + to
            : 'Choose another NPC to see how ' + name + ' sees them.';
        byId('relation-switch').disabled = !relation.other || pair.status === 'loading' || !!relation.saving;
        byId('relation-reload').disabled = !relation.other || pair.status === 'loading' || !!relation.saving;
        var box = byId('relation-view');
        clear(box);
        if (pair.status === 'loading') {
            box.appendChild(el('p', 'loading-row', 'Loading relationship...'));
        } else if (pair.status === 'error') {
            box.appendChild(el('p', 'field-note error', 'The relationship could not be read. Press Read again to try again.'));
        } else if (pair.status === 'missing') {
            box.appendChild(el('p', 'field-note error', 'Missing: the CHIM server does not have this pair. The playthrough of this game or one of the two NPCs is not stored there.'));
        } else if (pair.status === 'malformed') {
            box.appendChild(el('p', 'field-note error', 'Malformed: the server\'s answer for this pair cannot be shown.'));
        } else if (pair.status === 'ready') {
            var data = pair.data;
            var flags = el('div', 'relation-flags');
            flags.appendChild(el('span', 'pill' + (data.stored ? ' good' : ''), data.stored ? 'Configured' : 'Not set'));
            flags.appendChild(el('span', 'pill nearby', from + ' \u2192 ' + to));
            box.appendChild(flags);
            if (!data.stored) {
                box.appendChild(el('p', 'field-note', 'Nothing is configured for this direction. The values below are the server\'s defaults.'));
            }
            var gone = [['playthrough', 'the playthrough'], ['source', from], ['target', to]].filter(function (part) {
                return !data.exists[part[0]];
            }).map(function (part) { return part[1]; });
            if (gone.length) {
                box.appendChild(el('p', 'field-note error', 'Kept on the server, but no longer stored there: ' + gone.join(', ') + '.'));
            }
            if (data.editable && canSave) {
                renderRelationForm(box, data);
            } else {
                var grid = el('div', 'form-grid two-columns');
                grid.appendChild(relationField('Type', data.type, 0));
                grid.appendChild(relationField('Affinity (-100 to 100)', data.affinity, 0));
                box.appendChild(grid);
                box.appendChild(relationField('Relation detail', data.relationDetail, 3));
                box.appendChild(relationField('Custom info', data.customInfo, 5));
                box.appendChild(el('p', 'field-note', canSave ? 'This pair cannot be saved from here: a stored value is malformed. ' + WEB_NOTE
                    : READ_ONLY_NOTE));
            }
        }
    }

    // True when data has the parts the Relationships tab draws for an answer of the given kind.
    function isValidRelation(what, data) {
        if (!data || typeof data !== 'object') { return false; }
        if (what === 'npcs') {
            return Array.isArray(data.npcs) && typeof data.total === 'number' && typeof data.offset === 'number' && data.pageSize > 0
                && data.npcs.every(function (npc) { return npc && typeof npc.id === 'number' && typeof npc.name === 'string'; });
        }
        var isText = function (value) { return value === null || typeof value === 'string'; };
        return typeof data.stored === 'boolean' && !!data.exists && typeof data.exists.playthrough === 'boolean'
            && typeof data.exists.source === 'boolean' && typeof data.exists.target === 'boolean'
            && isText(data.relationDetail) && isText(data.customInfo) && isText(data.type)
            && (data.affinity === null || typeof data.affinity === 'number')
            && typeof data.editable === 'boolean' && (data.locked === null || typeof data.locked === 'boolean')
            && (!data.editable || (typeof data.type === 'string' && typeof data.affinity === 'number' && typeof data.locked === 'boolean'
                && typeof data.relationDetail === 'string' && typeof data.customInfo === 'string'));
    }

    // Takes the answer of a Relationships read. Only the newest read of its kind in this opening is
    // waited for, and a pair answer must name the pair and direction still on screen.
    window.chim4ConfigSetRelation = function (json) {
        var answer;
        try { answer = JSON.parse(json); } catch (error) { return; }
        if (answer && active && !retired && answer.opening === opening && answer.what === 'pairSave') {
            takeRelationSave(answer);
            return;
        }
        if (!answer || !active || retired || answer.opening !== opening || !editorNpc
            || ['npcs', 'pair', 'history', 'schedules'].indexOf(answer.what) < 0 || answer.request !== relationReceipts[answer.what]
            || ['ready', 'missing', 'malformed', 'error'].indexOf(answer.status) < 0) {
            return;
        }
        if (answer.what === 'schedules') {
            if (schedulesTab.status !== 'loading') { return; }
            var isSchedules = answer.status === 'ready' && isValidSchedules(answer.data);
            schedulesTab = {status: answer.status === 'ready' && !isSchedules ? 'malformed' : answer.status, data: isSchedules ? answer.data : null};
        } else if (answer.what === 'history') {
            if (historyTab.status !== 'loading') { return; }
            var isPage = answer.status === 'ready' && isValidHistory(answer.data) && answer.data.offset === historyTab.offset;
            historyTab.status = answer.status === 'ready' && !isPage ? 'malformed' : answer.status;
            historyTab.data = isPage ? answer.data : null;
        } else if (answer.what === 'npcs') {
            if (relation.list.status !== 'loading') { return; }
            var isList = answer.status === 'ready' && isValidRelation('npcs', answer.data);
            relation.list.status = isList ? 'ready' : 'error';
            relation.list.data = isList ? answer.data : null;
        } else {
            if (relation.pair.status !== 'loading' || !relation.other) { return; }
            var wanted = relationPair();
            var named = answer.data && typeof answer.data === 'object' ? answer.data : null;
            if (named && (named.source !== wanted.source || named.target !== wanted.target)) { return; }
            var status = answer.status === 'ready' && !(named && isValidRelation('pair', named)) ? 'malformed' : answer.status;
            relation.pair = {status: status, data: status === 'ready' ? named : null};
        }
        render();
    };

    // How a relationship save ended. Only a confirmed save reads the pair again, which brings its new
    // revision; any other outcome keeps the form as typed and says why.
    function takeRelationSave(answer) {
        if (!relation.saving || answer.request !== relation.saving || typeof answer.status !== 'string') { return; }
        relation.saving = '';
        if (answer.status === 'saved') {
            readRelationPair();
            relation.note = 'Relationship saved.';
            relation.noteKind = 'ok';
            render();
            return;
        }
        relation.note = 'Not saved. ' + (answer.status === 'conflict'
            ? 'It changed on the server meanwhile. Press Read again, check the values and save again.'
            : OUTCOME_TEXT[answer.status] || OUTCOME_TEXT.unknown);
        relation.noteKind = 'error';
        render();
    }

    // ---- Navigation ----------------------------------------------------------------------------

    // Reads again what the visible page shows. Edits are kept. Nothing is unblocked here: a record
    // that needs a reload stays blocked until its read ends well (see chim4ConfigSetState), so a
    // failed read never makes saving possible again.
    function reload() {
        if (page === 'globals') {
            requestRead('globals');
        } else if (page === 'profiles') {
            requestRead('profiles');
        } else if (page === 'npcs' && editorNpc) {
            requestRead('npc', {id: editorNpc});
        } else if (page === 'npcs') {
            readNpcs();
        }
    }

    // Reads one page of NPCs with the current search text and profile filter.
    function readNpcs() {
        var command = {offset: npcQuery.offset, search: npcQuery.search};
        if (npcQuery.profile) { command.profile = npcQuery.profile; }
        requestRead('npcs', command);
    }

    // Shows a top page and reads it; edits of the other pages stay in memory.
    function showPage(name) {
        if (saving || name === page) { return; }
        page = name;
        if (name === 'mcm') { render(); } else { reload(); }
    }

    // Opens the NPC editor over the list and reads that NPC.
    function openEditor(id) {
        if (saving) { return; }
        editorNpc = id;
        editorTab = 'general';
        editorSaved = false;
        note('npc:' + id, '', '');
        requestRead('npc', {id: id});
        document.querySelector('.editor-tab').focus();
    }

    // Closing the editor keeps its unsaved edits in memory; the list is read again after a save.
    function closeEditor() {
        if (saving) { return; }
        // The relationship form is dropped with the editor, so an unsaved change there is shown first.
        if (isRelationDirty() || relation.saving) {
            relation.note = relation.saving ? 'A relationship save is still running.'
                : 'Save or undo this relationship change before closing the NPC.';
            relation.noteKind = 'error';
            showEditorTab('relationships');
            if (byId('relation-save-note')) { byId('relation-save-note').scrollIntoView({block: 'center'}); }
            return;
        }
        // Opened by the NPC editor key: there is no list to go back to, so the window closes (asking
        // first about unsaved edits).
        if (direct) {
            closeWindow();
            return;
        }
        var id = editorNpc;
        editorNpc = 0;
        resetRelation();
        if (editorSaved) {
            readNpcs();
        } else {
            view = {status: 'ready', what: 'npcs', id: 0};
            render();
        }
        var card = byId('npc-card-' + id);
        if (card) { card.focus(); } else { byId('tab-npcs').focus(); }
    }

    // ---- Closing with unsaved edits ----------------------------------------------------------

    // What the question calls the record a scope belongs to: its name when a read showed it.
    function scopeName(scope) {
        if (scope === 'globals') { return 'Global settings'; }
        var parts = scope.split(':');
        var id = Number(parts[1]);
        if (parts[0] === 'profile') {
            if (store.profile && store.profile.id === id && store.profile.label.value) { return store.profile.label.value; }
            var listed = store.profiles ? store.profiles.profiles.filter(function (profile) { return profile.id === id; })[0] : null;
            return listed && listed.label ? listed.label : 'Profile ' + id;
        }
        if (store.npc && store.npc.id === id) { return store.npc.name; }
        var npc = store.npcs ? store.npcs.npcs.filter(function (candidate) { return candidate.id === id; })[0] : null;
        return npc ? npc.name : 'NPC ' + id;
    }

    // What the question calls one edited field: the label the page drew for it, else a name made
    // from its key.
    function fieldName(scope, field) {
        var drawn = (captions[scope] || {})[field];
        if (drawn) { return drawn; }
        if (scope === 'globals') { return CONNECTOR_LABELS[field] || labelOf(field); }
        if (field === 'fav') { return 'Favorite'; }
        var key = field.indexOf('s:') === 0 ? field.slice(2) : field.replace(/^c:/, '');
        var text = (key.split('.').pop() || key).replace(/_/g, ' ');
        return text.charAt(0).toUpperCase() + text.slice(1);
    }

    // Every unsaved edit, global settings first, as {scope, field} names in the order they were made.
    function unsavedFields() {
        var scopes = Object.keys(drafts).sort(function (left, right) {
            return (left === 'globals' ? 0 : 1) - (right === 'globals' ? 0 : 1);
        });
        var list = [];
        scopes.forEach(function (scope) {
            Object.keys(drafts[scope] || {}).forEach(function (field) {
                list.push({scope: scopeName(scope), field: fieldName(scope, field)});
            });
        });
        // The relationship form keeps its own edit, apart from the drafts: it is lost on close too.
        if (isRelationDirty() && relation.other) {
            var pair = relationPair();
            var names = {};
            names[editorNpc] = scopeName('npc:' + editorNpc);
            names[relation.other.id] = relation.other.name;
            list.push({scope: scopeName('npc:' + editorNpc), field: 'Relationship: how ' + names[pair.source] + ' sees ' + names[pair.target]});
        }
        return list;
    }

    // Writes one changed field as a list line: the field, then the record it belongs to.
    function unsavedItem(entry) {
        var item = el('li', '', entry.field);
        item.appendChild(el('span', 'unsaved-scope', ' - ' + entry.scope));
        return item;
    }

    // Fills the question from the edits and the save in progress: the first three changed fields
    // are listed, the others wait behind Show more, which keeps its open or closed state.
    function fillUnsaved() {
        var list = unsavedFields();
        var first = byId('unsaved-first');
        var rest = byId('unsaved-rest');
        var more = byId('unsaved-more');
        clear(first);
        clear(rest);
        list.slice(0, UNSAVED_FIRST).forEach(function (entry) { first.appendChild(unsavedItem(entry)); });
        list.slice(UNSAVED_FIRST).forEach(function (entry) { rest.appendChild(unsavedItem(entry)); });
        var extra = list.length - UNSAVED_FIRST;
        var expanded = extra > 0 && more.getAttribute('aria-expanded') === 'true';
        more.hidden = extra <= 0;
        more.setAttribute('aria-expanded', expanded ? 'true' : 'false');
        more.textContent = expanded ? 'Show fewer' : 'Show ' + extra + ' more';
        rest.hidden = !expanded;
        first.hidden = list.length === 0;
        var edits = list.length === 1 ? '1 unsaved change' : list.length + ' unsaved changes';
        byId('unsaved-title').textContent = list.length ? 'Discard unsaved changes?' : saving ? 'Close while saving?' : 'Close settings?';
        var discard = list.length ? 'Discard and close' : saving ? 'Close anyway' : 'Close';
        if (unsavedThen === 'visit') {
            discard = list.length ? 'Discard and visit' : 'Visit';
        } else if (unsavedThen === 'mcm') {
            discard = list.length ? 'Discard and open MCM' : 'Open MCM';
        }
        byId('unsaved-discard').textContent = discard;
        // A save that ended while the question was open can leave nothing to lose.
        byId('unsaved-summary').textContent = (list.length ? 'You have ' + edits + '. Closing discards ' + (list.length === 1 ? 'it' : 'them') + '.' : '')
            + (saving ? (list.length ? ' ' : '') + 'A save is still running; after closing you will not see whether it was stored.' : '')
            + (!list.length && !saving ? 'Nothing is left unsaved.' : '');
    }

    // True while the unsaved-changes question is shown.
    function isUnsavedOpen() { return !byId('unsaved-backdrop').hidden; }

    // Shows the question with Keep editing focused, the safe answer.
    function openUnsaved() {
        focusBeforeUnsaved = document.activeElement;
        byId('unsaved-more').setAttribute('aria-expanded', 'false');
        fillUnsaved();
        byId('unsaved-backdrop').hidden = false;
        byId('unsaved-keep').focus();
    }

    // Hides the question. Keep editing gives the keyboard back to the control that had it.
    function hideUnsaved(restoreFocus) {
        if (!isUnsavedOpen()) { return; }
        unsavedThen = '';
        byId('unsaved-backdrop').hidden = true;
        var target = focusBeforeUnsaved;
        focusBeforeUnsaved = null;
        if (restoreFocus && target && target.focus && document.contains(target) && !target.disabled) {
            target.focus();
        } else if (restoreFocus) {
            byId('close-button').focus();
        }
    }

    // Esc and the close button give the keyboard back to the game through the plugin. Unsaved edits
    // or a running save ask first, because closing discards what is on the page. A window that already
    // asked to close, or that no opening has filled, asks nothing more.
    function closeWindow() {
        unsavedThen = '';
        if (!active || retired) {
            return;
        }
        if (hasEdits() || saving) {
            openUnsaved();
            return;
        }
        sendClose();
    }

    // Asks the plugin to close this window and open the MCM; like a close, the window is then retired.
    function sendOpenMcm() {
        hideUnsaved(false);
        if (sendCommand({action: 'openMcm'})) {
            retired = true;
        }
    }

    // Asks the plugin to close. When it cannot take the command the window stays and says so.
    function sendClose() {
        hideUnsaved(false);
        if (sendCommand({action: 'close'})) {
            retired = true;
        } else {
            byId('status-line').textContent = 'The window could not be closed. Press Esc to try again.';
        }
    }

    // Takes the state the plugin sends. A newer opening starts the window afresh; a closed or older
    // opening, or an older read, can never fill it again.
    window.chim4ConfigSetState = function (json) {
        var state;
        try { state = JSON.parse(json); } catch (error) { return; }
        if (!state || typeof state.opening !== 'string' || !NUMBER_PATTERN.test(state.opening)
            || typeof state.request !== 'string' || !NUMBER_PATTERN.test(state.request)
            || ['loading', 'ready', 'error', 'closed'].indexOf(state.status) < 0) {
            return;
        }
        if (isNewer(state.opening, opening)) {
            if (state.status !== 'loading') { return; }
            opening = state.opening;
            request = '';
            active = true;
            retired = false;
            store = {};
            drafts = {};
            bases = {};
            moved = {};
            invalid = {};
            failed = {};
            blocked = {};
            queue = [];
            saving = null;
            tally = null;
            page = 'globals';
            selectedProfile = 0;
            editorNpc = 0;
            npcQuery = {offset: 0, search: '', profile: 0};
            captions = {};
            hideUnsaved(false);
            resetRelation();
            relationReceipts = {npcs: '', pair: '', history: '', schedules: ''};
            profileAct = newProfileAct();
            byId('search-input').value = '';
            ['globals', 'profile:0', 'npc:0'].forEach(function (scope) { note(scope, '', ''); });
            // The NPC editor key opens with a read of one NPC: the editor is shown over the NPCs page.
            direct = state.what === 'npc' && Number(state.id) > 0;
            if (direct) {
                page = 'npcs';
                editorNpc = Number(state.id);
                editorTab = 'general';
                editorSaved = false;
            } else {
                byId('tab-globals').focus();
            }
        } else if (state.opening !== opening || !active || (retired && state.status !== 'closed')) {
            return;
        }
        if (isNewer(request, state.request)) { return; }
        request = state.request;
        // The plugin's save number outlives a page reload, so the page continues from it.
        if (typeof state.write === 'string' && NUMBER_PATTERN.test(state.write) && isNewer(state.write, write)) { write = state.write; }
        canSave = state.canSave === true;
        if (state.status === 'closed') {
            active = false;
            hideUnsaved(false);
            return;
        }
        view = {status: state.status, what: String(state.what), id: Number(state.id) || 0};
        // Data that is not what this read should return is a failed read: what was shown before is
        // not replaced by it, and nothing can be saved over it.
        if (state.status === 'ready') {
            if (isValidData(view.what, view.id, state.data)) { store[view.what] = state.data; } else { view.status = 'error'; }
        }
        var scope = view.what === 'globals' ? 'globals' : (view.what === 'profile' || view.what === 'npc') && view.id ? view.what + ':' + view.id : '';
        if (scope && state.fenced === true) {
            blocked[scope] = true;
        } else if (scope && view.status === 'ready') {
            // Only a read that ended well lifts a "reload first" mark; then every kept edit is
            // compared with what is stored now.
            if (blocked[scope]) {
                delete blocked[scope];
                delete failed[scope];
            }
            review(scope);
        }
        render();
        if (direct && state.status === 'loading' && editorNpc && !document.querySelector('#editor-modal :focus')) {
            document.querySelector('.editor-tab').focus();
        }
        // An NPC read that ended while its Relationships tab is shown is followed by the list there.
        startRelation();
        startPresets();
        // The profile list is followed by the selected profile, so the editor never shows old values.
        if (view.status === 'ready' && view.what === 'profiles' && page === 'profiles' && selectedProfile) {
            var exists = store.profiles.profiles.some(function (profile) { return profile.id === selectedProfile; });
            if (exists) { requestRead('profile', {id: selectedProfile}); } else { selectedProfile = 0; render(); }
        }
    };

    // True when data has the parts the page draws for a read of the given kind, with the right record.
    function isValidData(what, id, data) {
        var isList = Array.isArray;
        if (!data || typeof data !== 'object') { return false; }
        var hasSettings = isList(data.settings) && data.settings.every(function (setting) {
            return setting && typeof setting.key === 'string' && typeof setting.control === 'string';
        });
        var hasProfiles = isList(data.profiles) && data.profiles.every(function (profile) {
            return profile && typeof profile.id === 'number' && typeof profile.label === 'string';
        });
        if (what === 'globals') {
            // A connector choice needs a number in use and a list of numbered, named connectors.
            return hasSettings && data.settings.every(function (setting) {
                return typeof setting.group === 'string' && typeof setting.present === 'boolean' && (setting.control !== 'connector'
                    || (typeof setting.value === 'number' && isList(setting.options) && setting.options.every(function (option) {
                        return option && typeof option.value === 'number' && typeof option.label === 'string';
                    })));
            });
        }
        if (what === 'profiles') { return hasProfiles; }
        if (what === 'profile') {
            return data.id === id && hasSettings && isList(data.connectors) && !!data.label && !!data.prompt
                && typeof data.label.value === 'string' && typeof data.prompt.value === 'string'
                && data.connectors.every(function (connector) { return connector && typeof connector.column === 'string' && isList(connector.options); });
        }
        if (what === 'npcs') {
            return hasProfiles && isList(data.npcs) && typeof data.total === 'number' && typeof data.offset === 'number' && data.pageSize > 0
                && data.npcs.every(function (npc) { return npc && typeof npc.id === 'number' && typeof npc.name === 'string'; });
        }
        if (what === 'npc') {
            return data.id === id && hasSettings && hasProfiles && typeof data.name === 'string' && !!data.shown && !!data.texts
                && typeof data.favorite === 'boolean' && typeof data.locked === 'boolean'
                && !!data.travel && typeof data.travel.present === 'boolean' && typeof data.travel.canReturn === 'boolean'
                && !!data.voiceFilter && typeof data.voiceFilter.value === 'string' && typeof data.voiceFilter.editable === 'boolean'
                && isList(data.voiceFilter.options) && data.voiceFilter.options.every(function (option) {
                    return option && typeof option.value === 'string' && typeof option.label === 'string';
                })
                && Object.keys(data.texts).every(function (column) { return data.texts[column] && typeof data.texts[column].value === 'string'; });
        }
        return false;
    }

    // Takes the outcome of the save this page is waiting for; any other is ignored.
    window.chim4ConfigSaveResult = function (json) {
        var result;
        try { result = JSON.parse(json); } catch (error) { return; }
        if (!result || !active || retired || result.opening !== opening || !saving || result.write !== saving.write
            || typeof result.outcome !== 'string') {
            return;
        }
        takeResult(result.outcome);
    };

    // ---- Wiring --------------------------------------------------------------------------------

    PAGES.forEach(function (name) {
        byId('tab-' + name).addEventListener('click', function () { showPage(name); });
    });

    // Left and Right move between tabs of a tab row, as in a tab list.
    function arrowKeys(selector, choose) {
        document.addEventListener('keydown', function (event) {
            var tabs = Array.prototype.slice.call(document.querySelectorAll(selector));
            var index = tabs.indexOf(document.activeElement);
            if (index < 0 || (event.key !== 'ArrowRight' && event.key !== 'ArrowLeft')) { return; }
            event.preventDefault();
            var next = tabs[(index + (event.key === 'ArrowRight' ? 1 : tabs.length - 1)) % tabs.length];
            (choose(next) || next).focus();
        });
    }
    arrowKeys('.top-tab', function (tab) { showPage(tab.getAttribute('data-page')); });
    arrowKeys('.editor-tab', function (tab) { showEditorTab(tab.getAttribute('data-tab')); });
    // A group tab is drawn again when chosen, so the keyboard moves to its new element.
    arrowKeys('.sub-tab', function (tab) {
        tab.click();
        return byId(tab.id);
    });

    Array.prototype.forEach.call(document.querySelectorAll('.editor-tab'), function (tab) {
        tab.addEventListener('click', function () { showEditorTab(tab.getAttribute('data-tab')); });
    });

    // Relationships: search, paging, the direction switch and reading the pair again. Enter in the
    // search box searches instead of submitting the NPC form around it.
    byId('relation-search-button').addEventListener('click', searchRelationNpcs);
    byId('relation-search').addEventListener('keydown', function (event) {
        if (event.key === 'Enter' || event.keyCode === 13) {
            event.preventDefault();
            searchRelationNpcs();
        }
    });
    byId('relation-previous').addEventListener('click', function () {
        relation.list.offset = Math.max(0, relation.list.offset - relation.list.data.pageSize);
        readRelationNpcs();
    });
    byId('relation-next').addEventListener('click', function () {
        relation.list.offset += relation.list.data.pageSize;
        readRelationNpcs();
    });
    byId('relation-switch').addEventListener('click', function () {
        relation.reversed = !relation.reversed;
        readRelationPair();
    });
    byId('relation-reload').addEventListener('click', readRelationPair);

    // History: the type filter only redraws; Refresh, Newer and Older read a page.
    byId('history-type').addEventListener('change', function () { render(); });
    byId('history-refresh').addEventListener('click', readHistory);
    byId('schedules-refresh').addEventListener('click', readSchedules);
    byId('npc-visit').addEventListener('click', function () { startMove('visit'); });
    byId('npc-teleport').addEventListener('click', function () { startMove('teleport'); });
    byId('npc-return').addEventListener('click', function () { startMove('return'); });
    byId('history-previous').addEventListener('click', function () {
        historyTab.offset = Math.max(0, historyTab.offset - historyTab.data.pageSize);
        readHistory();
    });
    byId('history-next').addEventListener('click', function () {
        historyTab.offset += historyTab.data.pageSize;
        readHistory();
    });

    // The MCM is the game's own menu: the plugin closes this window and opens the Journal. Unsaved
    // edits or a running save ask first, as Close does.
    byId('open-mcm').addEventListener('click', function () {
        if (!active || retired) { return; }
        if (hasEdits() || saving) {
            unsavedThen = 'mcm';
            openUnsaved();
            return;
        }
        sendOpenMcm();
    });
    byId('reload-button').addEventListener('click', function () {
        if (saving) { return; }
        // A preset list that failed is asked for again with the profile.
        if (profileAct.presetsStatus === 'error') { profileAct.presetsStatus = 'idle'; profileAct.presetNote = ''; }
        reload();
    });
    byId('editor-reload').addEventListener('click', function () { if (!saving && editorNpc) { reload(); } });
    byId('close-button').addEventListener('click', closeWindow);
    byId('unsaved-keep').addEventListener('click', function () { hideUnsaved(true); });
    byId('unsaved-discard').addEventListener('click', function () {
        // The question asked before a Visit goes on with the Visit, which closes the window itself.
        if (unsavedThen === 'visit') {
            unsavedThen = '';
            hideUnsaved(false);
            sendMove('visit');
            return;
        }
        if (unsavedThen === 'mcm') {
            sendOpenMcm();
            return;
        }
        sendClose();
    });
    byId('unsaved-more').addEventListener('click', function () {
        var more = byId('unsaved-more');
        more.setAttribute('aria-expanded', more.getAttribute('aria-expanded') === 'true' ? 'false' : 'true');
        fillUnsaved();
    });
    byId('editor-close').addEventListener('click', closeEditor);
    byId('cancel-button').addEventListener('click', closeEditor);
    byId('globals-form').addEventListener('submit', function (event) {
        event.preventDefault();
        startSave('globals');
    });
    byId('profile-form').addEventListener('submit', function (event) {
        event.preventDefault();
        if (selectedProfile) { startSave('profile:' + selectedProfile); }
    });
    byId('npc-form').addEventListener('submit', function (event) {
        event.preventDefault();
        if (editorNpc) { startSave('npc:' + editorNpc); }
    });

    byId('profile-new').addEventListener('click', function () { profileAct.mode = profileAct.mode === 'new' ? '' : 'new'; profileAct.draftName = ''; profileAct.note = ''; render();
        if (byId('profile-action-box-name')) { byId('profile-action-box-name').focus(); }
    });
    byId('profile-delete').addEventListener('click', function () { profileAct.mode = profileAct.mode === 'delete' ? '' : 'delete'; profileAct.note = ''; render(); });
    byId('profile-preset-apply').addEventListener('click', function () {
        // Apply replaces overrides, so it asks first, like Overwrite and Delete.
        if (Number(byId('profile-preset-select').value)) { profileAct.mode = 'presetApply'; profileAct.presetNote = ''; render(); }
    });
    byId('profile-preset-save').addEventListener('click', function () { profileAct.mode = 'presetSave'; profileAct.draftName = ''; profileAct.presetNote = ''; render();
        if (byId('profile-preset-box-name')) { byId('profile-preset-box-name').focus(); }
    });
    byId('profile-preset-overwrite').addEventListener('click', function () { profileAct.mode = 'presetOverwrite'; profileAct.presetNote = ''; render(); });
    byId('profile-preset-select').addEventListener('change', function () { profileAct.mode = ''; render(); });

    byId('refresh-button').addEventListener('click', function () { if (!saving) { readNpcs(); } });
    byId('previous-page').addEventListener('click', function () {
        if (saving) { return; }
        npcQuery.offset = Math.max(0, npcQuery.offset - store.npcs.pageSize);
        readNpcs();
    });
    byId('next-page').addEventListener('click', function () {
        if (saving) { return; }
        npcQuery.offset += store.npcs.pageSize;
        readNpcs();
    });
    byId('profile-filter').addEventListener('change', function (event) {
        if (saving) { return; }
        npcQuery.profile = Number(event.target.value) || 0;
        npcQuery.offset = 0;
        readNpcs();
    });
    // The search waits for a pause in typing, then reads the first page of matches.
    byId('search-input').addEventListener('input', function (event) {
        clearTimeout(searchTimer);
        searchTimer = setTimeout(function () {
            npcQuery.search = event.target.value.trim().slice(0, 64);
            while (byteLength(npcQuery.search) > 64) { npcQuery.search = npcQuery.search.slice(0, -1); }
            npcQuery.offset = 0;
            if (active && !retired && page === 'npcs' && !editorNpc && !saving) { readNpcs(); }
        }, 350);
    });

    document.addEventListener('keydown', function (event) {
        // The key code is checked as well: the in-game browser does not always report the key name.
        if (event.key === 'Escape' || event.keyCode === 27) {
            event.preventDefault();
            // In the unsaved-changes question Esc is Keep editing: nothing is discarded by a key alone.
            if (isUnsavedOpen()) { hideUnsaved(true); } else if (editorNpc) { closeEditor(); } else { closeWindow(); }
            return;
        }
        // Tab stays inside the unsaved-changes question while it is shown.
        if (event.key === 'Tab' && isUnsavedOpen()) {
            var choices = Array.prototype.filter.call(byId('unsaved-dialog').querySelectorAll('button'), function (item) {
                return !item.hidden;
            });
            var at = choices.indexOf(document.activeElement);
            event.preventDefault();
            choices[at < 0 ? 0 : (at + (event.shiftKey ? choices.length - 1 : 1)) % choices.length].focus();
            return;
        }
        // Tab stays inside the NPC editor while it is open.
        if (event.key === 'Tab' && editorNpc) {
            var items = Array.prototype.filter.call(byId('editor-modal').querySelectorAll('button, input, select, textarea'), function (item) {
                return !item.disabled && item.tabIndex !== -1 && item.offsetParent !== null;
            });
            if (!items.length) { return; }
            var first = items[0];
            var last = items[items.length - 1];
            if (items.indexOf(document.activeElement) < 0 || (event.shiftKey && document.activeElement === first) ||
                (!event.shiftKey && document.activeElement === last)) {
                event.preventDefault();
                (event.shiftKey ? last : first).focus();
            }
        }
    });

    render();
}());
