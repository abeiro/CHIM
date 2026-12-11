# Event Log numbered pages

Pinned donor `ui/events-memories.php` at
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, lines 1023–1072, shows all
numbered pages for at most ten pages. Larger results show the first/last page,
up to two neighbors on each side of the current page and ellipses across gaps.
Previous/Next appear only where available. The native Event Log previously
offered only Previous/Next and Refresh.

The Event Log now supplies that bounded numbered navigation and a current/total
page indicator over its existing 50-row pages. The donor defaults to 100;
this change retains the native page size. The current number is marked with
`aria-current=page`; other numbers are ordinary navigation links. First/last
numbers allow direct jumps without reading intervening event pages. Links
preserve the explicit playthrough, search, exact type and installation prefix.
Applying the existing filter form starts at page one.

Malformed/negative/fractional/unsafe bookmarked offsets are refused before API
reads. A valid non-boundary offset normalizes to its containing page before the
event request. An offset beyond the current total gets one additional read at
the final page. The corrected URL replaces the current history entry and keeps
an explicit full-record target. If the correction is also out of range, the
page stops with reload guidance. Empty results show one current page.

Unsafe or non-integer totals refuse numbered controls. At most ten numbers
appear for small results and seven for larger results, regardless of catalog
size. Existing wrapping toolbar styles are reused. Normal navigation still
uses one event page request; recovery uses at most two. No full-event traversal,
polling, API/query/schema change, storage preference or runtime-worker change.
Offset paging is not a snapshot guarantee when events change between requests.

## Verification

Controller artifacts: `artifacts/chevo-web-event-log-pages/` outside Git.

- 31 exact-script simulated DOM groups cover empty/single/ten/eleven/33-page
  results, first/interior/final windows, direct jumps, root/two nested mounts,
  applied filters and literal payloads, normalization, one correction, repeated
  shrink refusal, invalid/unsafe totals and offsets, largest safe total,
  foreign-scope refusal, late replies after page disposal, preserved full-record
  bookmarks and filter-form page reset.
- The earlier 12 Event Log order DOM groups still pass.
- 18 isolated HTTP checks still pass, including real Twig pages and the exact
  updated script at all three mounts, plus existing order-option API refusals.
- JavaScript syntax and whitespace checks pass. No repository tests or
  dependencies are added. Backend behavior is unchanged, so the prior database
  suite is not rerun or represented as fresh evidence for this UI change.

The authorized fallback was used while the UI worker was quota-limited.
Simulated DOM and HTTP checks do not establish real-browser responsive widths,
physical keyboard, focus, Back/reload or independent review. Those gates remain
open. No production deployment, merge, provider or game/rig test.

Base: draft #203, `f3c56bf4d8682e95004e6b1826c4f2bde02bdbfb`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.
Target integration remains unverified. Native clock ordering remains documented
separately in `event-log-order.md`. The later `event-log-filter-contract.md`
clarifies donor search attribution. Live monitoring, hide rules and deletion
remain incomplete.
