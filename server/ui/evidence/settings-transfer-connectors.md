# Settings transfer connector paging

The Profiles Import/Clone and Global Settings import dialogs previously read
only `limit=500` connector records. Valid local choices beyond that page were
unreachable. Transfer mapping now reads 50 records in ascending native ID order
and offers Previous, Next and Refresh choices for each field.

Only the first page is shared between fields of the same connector type within
one dialog. Later pages load on explicit navigation. A chosen mapping remains
pinned outside its current page; paging another field does not change it. File
IDs still never select local IDs automatically. Clone retains the saved local
reference, including off-page IDs, subject to native assignment validation.
Inherit and STT Off retain their existing meanings.

Complete page shape, totals, ordered unique IDs and nullable labels are checked
before replacing choices. Failure keeps the previous choices and selection with
retry. A removed final page corrects once. A selection changed during a read is
retained at completion. Replies after dialog removal cannot repaint. Pending
creation and unknown outcomes block pager actions; a known refusal restores the
correct page controls. Existing creation payloads and unknown-outcome retry
protection remain authoritative.

This bounds reads in the transfer picker only. Other saved settings/setup
projections and connector-choice readers are unchanged. No new API, provider
call, persistent cache, polling, dependency or repository test file is added.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-transfer-connector-pages` in CHIM.

- Eleven full transfer-module simulated DOM groups cover every one of 701
  choices across 15 pages, shared initial reads, off-page clone/user selections,
  independent fields, explicit import mapping/Inherit, exact mocked create
  payload/link, changed selection during a read, malformed/duplicate pages,
  empty stores, known/unknown create refusal, detached replies and one stale
  final-page correction. Forms, native validity, option selection and dialogs
  are simulated; this is not browser acceptance.
- The existing 21 Profiles sidebar/settings/transfer/rules DOM scenarios pass.
- Seventy-two native EntityEditor/PostgreSQL checks page 701 records for each
  of LLM/TTS/ITT/STT, compare complete ordered identities and verify unchanged
  temporary/shared connector rows. The unique mapped schema is dropped. This
  is not a deployed migration or provider test.
- Fifteen GET-only root/nested HTTP checks verify exact served script and the
  four native connector page shapes. No private record values are retained.
  JavaScript syntax and diff checks pass.

Native profile creation/remapping, global draft application and actual provider
readiness were not newly exercised by these probes. Earlier slice evidence has
its own scope. Browser widths, keyboard/native select behavior, network faults
and independent review remain open under the recorded Windows URL-policy gate
and Claude quota fallback. No production deployment, merge or game acceptance.
