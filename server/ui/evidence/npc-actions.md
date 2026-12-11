# NPC donor actions and native filters

The pinned donor `ui/core/npc_master.php` contributes 114 control/link candidates
to the inventory. Card-to-editor routing and shell geometry have historical
browser evidence in `shell-browser.md`; those checks do not accept the donor's
complete toolbar, editor, transfer or bulk-operation surface.

## Delivered list filters

Donor lines 1471, 1472 and 1474 filter Favorites, Dynamic profile and Locked.
CHIM 4 stores the corresponding scalar fields `npc_favorite`, `dynamic_profile`
and `lock_profile` in `AbstractNpc`. The existing EntityEditor supports exact
scalar predicates before count/paging. The list now exposes these three flags
without adding backend operations or inferring a flag from unrelated settings.
Dynamic profile is the recorded flag, not a claim of a running generator.

Applied flags combine with text search, and every read remains a 50-row page.
List history, card URLs and Create links carry flags/search/offset. Direct links
restore checked controls; detail and Create Cancel return to the filtered list.
Clear Search retains applied filters; Clear Filters retains search and resets
the page. Invalid supplied flag values refuse the list read rather than showing
a silently broader result. No checkbox changes an NPC or its saved flag.

## Remaining donor action boundaries

The exact inventory selection `source == ui/core/npc_master.php` contains 114
candidates. A substring match also includes the header link to that page and
incorrectly counts 115. This remains a candidate inventory, not a complete
accepted action map. The donor editor has seven tabs: General, Roleplay,
Relationships, Info, Actions, Background Life and History. The first four alone
do not cover its editor surface.

`npc-candidate-classification.md` and its CSV now assign all 114 exact source
rows to 25 workflow groups and linked evidence. This is source classification;
standalone JavaScript, individual fields and full action acceptance remain open.

The first standalone-script follow-up found Recent Events, recipient selection,
off-scene injection and shared-event deletion in `ui/js/npc_event_history.js`.
These are separate from profile-version History; see
`npc-event-history-contract.md`. They were not part of the 114-row scanner set.

| Donor action group | Current evidence / remaining work |
| --- | --- |
| Create NPC; card-to-detail; ordinary scalar editor | Existing native form now groups supported fields into seven donor categories, preserving permissions and payloads. Native creation is not proof of game registration or placed/base identity mapping. Full donor field/action acceptance remains open; see `npc-editor-tabs.md`. |
| Import NPC; Export Bio; new-name import | `npc-transfer-contract.md` accounts for every one of the 24 donor export keys and proves native reusable templates are not direct NPC transfer. Nine fields and legacy goals cannot pass through that contract. Direct preview/apply/recovery remains blocked pending scope/owner choice. The donor export has no top-level profile_id; no such remapping is invented. |
| Build Relationships; Mass Switch Profile; Unlock All; Delete All unlocked | No verified atomic preview/apply/recovery adapters for these bulk actions. Preserve Narrator/locked/active state and runtime ownership; generic CRUD loops are insufficient. |
| Favorite/picture/lock/delete card actions | Favorites now use a separate guarded star button; see `npc-favorite.md`. Other indicators still open the editor. `npc-lock-delete.md` proves locked NPCs remain editable/deletable and rewind on save load; the donor protection promise cannot be copied. Picture assets and broader protection/recovery need their own contracts. The earlier filter slices added no mutations. |
| Alphabet strip and default card order | Delivered by the exact initial predicate and composite server order described below. The pinned donor removed its visible sort toggle; no new toggle is invented here. |
| First/Previous/numbered pages/Next/Last | Delivered with the donor ten-number window over native 50-record pages; stale offset correction is bounded to one read. See `npc-numbered-pages.md`. Browser acceptance remains open. |
| Middle-term memory; Auto Greeting; background auto-actions/GPS; Created NPCs filters | Donor lines 1473 and 1475–1478 have no verified equivalent scalar semantics here. Do not bind them to similarly named configuration or observed events without an owner-backed mapping. |
| General/Roleplay/Relationships/Info/Actions/Background Life/History tabs and remaining editor actions | Seven-category native form delivered with explicit missing-action notices. `npc-editor-tabs.md` maps supported fields and precise remaining actor/settings/provider/command/history contracts. Category presence is not full action acceptance or proof that all 114 candidates are covered. |

## Filter verification

External controller evidence: `artifacts/chevo-web-npc-list-filters` in CHIM.

- Seven full-`app.js` DOM scenarios cover combinations, exact request predicates,
  totals/empty results, bookmarked second pages, Previous/Next, card/Create
  links, detail/Create Cancel, restored card focus, clear controls and malformed
  bookmark refusal. Forms/history/focus are simulated; all requests are reads.
- Twenty-four PostgreSQL checks use 151 NPCs in an owned temporary schema.
  Every combination of all three flags has exact matching IDs, complete totals
  and bounded pages; search combines before counting. All temporary NPC fields
  and shared public NPCs remain unchanged; the schema is dropped in cleanup.
- Twelve HTTP checks cover root/nested NPC routes, exact served script/styles
  and existing combined-filter API shape. JavaScript syntax and diff checks pass.

No schema, gameplay, registration, worker or write-API change. Real-browser
keyboard, responsive layout, Back/reload and independent review remain open.
The recorded Windows browser URL-policy gate and authorized Codex fallback for
Claude quota remain in force. No game test, production deployment or merge.

## Assigned-profile filter follow-up

Donor lines 1440–1444 filter the assigned profile by its exact ID. The native
NPC list now binds this to `filter[profile_id]`, combined with search and applied
flags before count/paging. The filter is preserved in list/card/Create URLs and
Cancel navigation. Clear Search retains it; Clear Filters returns to any profile,
including unassigned NPCs. Invalid/noncanonical/out-of-range profile bookmarks
refuse NPC reads rather than silently dropping the predicate.

The profile chooser is collapsed initially. Opening it loads only 50 names in
ID order. Previous/Next and first-page Refresh can reach the complete catalog;
these reads do not reassign NPCs or automatically apply a choice. The selected
ID stays pinned outside the current choice page, without declaring it missing or
verified. A selection made while a read is pending is retained at completion.
Native nullable/blank labels use a Profile #ID fallback; the Rules picker receives
the same nullable-label correction. No API/schema/worker behavior changes.

Complete choice-page shape, ordered unique IDs and label types are checked
before replacement. Read failure retains prior choices and permits retry.
Duplicate requests are suppressed; replies for a replaced page are ignored.
One removed-last-page reposition is allowed. No profile catalog is read merely
to render, search or page NPCs while the chooser remains closed.

External evidence: `artifacts/chevo-web-npc-profile-filter` in CHIM.
Thirteen full-app DOM scenarios pass, including the previous seven flag cases,
all 701 profile choices, off-page selection, nullable labels, lazy reads,
later-page choice, profile/flag/search navigation, malformed links, incomplete
pages and late responses. The 25-scenario Rules regression also passes with the
native nullable-label case. Sixty-one PostgreSQL checks use 151 NPCs and 701
profiles to verify every flag/profile combination, exact IDs/counts/pages and
complete choice paging. Shared/temporary NPC and profile fields are unchanged;
the owned schema is dropped. Eighteen root/nested HTTP checks verify exact served
scripts/styles and existing combined-filter/choice API shape. Script syntax and
diff checks pass. These are source/API/DOM checks; browser layout, native select
behavior, physical keyboard and independent review remain open.

## Alphabet strip follow-up

The pinned donor renders All plus A–Z and matches `lower(npc_name) LIKE 'a%'`.
The native list now accepts optional `letter` with one uppercase ASCII initial,
or blank/omitted for All. EntityEditor applies a parameterized name-only prefix
before count/paging, alongside existing exact filters and text search. It does
not substitute a contains search, filter an already-paged result, trim names,
change order, or hide other scripts/punctuation/digits when All is selected.
Invalid values and use on other entities return 400. No schema, NPC writer,
registration or worker changes.

The accessible button strip indicates the selected initial with aria-pressed.
Selecting an initial resets paging and retains other applied filters/search;
All clears only the initial. Clear Search retains it; Clear Filters clears it.
List/card/Create URLs preserve it for reload and Cancel. The chosen button regains
focus after its own render; superseded responses cannot repaint or steal focus.
Actual browser Back/keyboard/layout acceptance remains open.

External evidence: `artifacts/chevo-web-npc-alphabet` in CHIM.

- 49 PostgreSQL/SQLite checks over 10009 fixture NPCs cover every letter,
  mixed case, exact leading character, All with non-letter/non-Latin names,
  5003 matching A names beyond the first page, a last-page boundary, matching
  biography text without falsely treating it as a name prefix, combined profile/
  flag/search predicates, malformed inputs and non-NPC refusals. Temporary and
  shared NPC fields are unchanged; the owned schema is dropped.
- The existing EntityEditor suite passes 19 tests and 378 assertions. Its one
  runner deprecation is the invocation's `--do-not-cache-result` flag, not a
  product/test failure. No repository test file was added or changed.
- Seventeen full-client DOM scenarios include the previous thirteen NPC/profile
  cases plus initial selection/state/focus, combined bookmarked navigation,
  invalid links and superseded replies. DOM/history/focus are simulated.
- Twenty-four root/nested HTTP checks verify routes, exact served script/styles,
  native letter/All shape and refusal statuses. PHP lint, script syntax and diff
  checks pass.
- A local 10000-row baseline unfiltered read was about 9 ms; the first prefix
  read was about 8.6 ms on a 10009-row fixture. These are approximate local
  measurements, not a production capacity claim. No index improvement is claimed.

Claude quota remains unavailable; the authorized Codex fallback was used.
Independent review and browser acceptance remain open under the recorded Windows
URL-policy gate. No game test, production deployment or merge.

## Donor composite card order

The donor's actual order expression prioritizes exact `The Narrator` name, then
favorite value descending, `gamets_last_updated` descending with null as zero,
lowercased name ascending, and ID ascending. Its current client explicitly uses
ascending name order and says the alpha toggle was removed. A plain alphabetical
sort would not match those priorities, and sorting one page in the client would
not match the complete result set.

`npc_order=cards` applies the exact composite priorities to native columns before
paging. Doctrine's hidden ranks never enter serialized records. It composes with
the initial, profile, flags and search. Other values, non-NPC use and simultaneous
generic `order` are refused. Generic API callers retain their existing default
when the option is absent. Every NPC card-list read explicitly opts in, including
paging, bookmarked filters and Cancel; no new toggle or configuration is added.

The literal-name rank is only a display preference. It does not designate a
stable narrator identity, bind a private checkpoint, grant session access or
change any profile. Decimal update times remain database values for sorting;
the browser never rounds them or reorders the returned page. No schema, writer,
registration, worker, provider or native-game changes.

Controller evidence: `artifacts/chevo-web-npc-donor-order` in CHIM.
Twenty-one PostgreSQL/SQLite checks compare all 10010 identities across 51 pages
to the complete native-column donor order, including duplicate names, exact-case
literal-name preference, numeric favorite priority, null/zero ties and adjacent
large decimal timestamps differing by one microsecond. Combined predicates,
empty results, hidden-field exclusion, invalid options and unchanged generic
ordering pass. Temporary/shared NPC fields are unchanged; owned schema is dropped.
Nineteen full-client DOM scenarios include the previous 17 filter/navigation
cases plus native priority rendering and a live nested catalog/card read.
Twenty-one HTTP checks cover root/nested routes, exact source, combined queries
and refusals. The existing EntityEditor suite passes 19 tests/378 assertions
cleanly, using the current test-run-history flag. PHP lint, script syntax and
diff checks pass. The local 10010-row fixture read was about 7 ms with either
default or card ordering; this is not a production benchmark or an index claim.
DOM/navigation/focus remain simulated, and browser/independent review gates remain
open. Claude quota fallback is unchanged. No production deployment or merge.
