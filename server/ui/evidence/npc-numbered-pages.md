# NPC page navigation

Pinned donor `ui/core/npc_master.php` at
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, lines 1451–1458, exposes First,
Previous, numbered pages, Next, Last and a current/total page indicator.
`renderNpcToolbar()` bounds the number window to ten and places four numbers
before the current page when available, keeping a full window near either end.

The native NPC toolbar now provides that navigation with the same ten-number
window over its existing 50-record API pages. The donor's 12-record page size is
not reproduced; native page size and server composite ordering remain unchanged.
Applied search, flags, assigned profile and initial survive page jumps, URLs,
detail links and Cancel. Other entities retain their previous table pager.

Current numbered pages expose aria-current and are disabled. First/Last disable
at the corresponding boundary; an empty result has one disabled page. The NPC
pager wraps using its scoped CSS. After a jump, focus returns to its surviving
control or the list heading when the destination control is disabled. A reply
for an older view cannot repaint or steal focus; detached jump controls cannot
issue reads. Physical keyboard and layout acceptance remain unverified.

Non-boundary bookmarked offsets normalize to the containing 50-record page
before reading. A stale offset beyond the result total corrects once to the last
page, preserving filters and updating the URL. If that corrective read is also
out of range, the client stops with reload guidance. It does not loop, traverse
intervening pages or read the full catalog. Invalid/unsafe totals refuse numbered
navigation. There is no polling, write, API/schema or runtime-worker change.

Controller evidence: `artifacts/chevo-web-npc-numbered-pages` in CHIM.

- 36 full-client simulated DOM scenarios pass: the previous 26 filter/order/
  Favorite regressions plus ten pager groups. A 1601-record fixture exercises
  a 33-page catalog through direct Last/First and interior jumps, the
  ten-number window, boundaries, combined filters and detail/Cancel, offset
  normalization, one corrective read, empty results, repeated shrink refusal,
  invalid totals, superseded responses and unchanged non-NPC paging. The test
  does not sequentially read all 33 pages or prove browser interaction.
- Fifteen root/nested HTTP checks verify routes, exact current scripts/styles,
  module order and native NPC reads. The DOM regression includes a live nested
  native catalog/list GET; writes elsewhere in the regression are explicit mocks.
- JavaScript syntax and diff checks pass. No repository test or dependency is
  added. Existing bounded native reads and ordering evidence remain in
  `npc-actions.md`; no new database performance claim is made.

Claude quota was unavailable; authorized Codex fallback used. Independent review,
real-browser responsive widths, physical keyboard, Back/reload and focus behavior
remain open under the recorded Windows URL-policy gate. No production deployment,
merge or native-game testing.
