# Roleplay Books action map

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/events-memories.php:2123`, `book.php:44` and
`lib/core/physical_npc_diaries.php:160`.

The donor caption says books summarized by NPCs, but its SQL lists every row
of `books`, including pending uploaded text and physical diary content. It
shows title/content, game time, UTC time and TS, ordered by descending game
time then descending row ID, up to 150 rows. Its generic table supplies row
deletion. A summary-only interpretation of that caption is insufficient.

CHIM 4 stores each shared current text in `core_book` and every timeline read
as a `book.read` context event. This adapter combines those existing contracts
without inventing a summary, historical text snapshot or diary producer.

| Action / field | Delivery |
| --- | --- |
| Books destination | Dedicated Roleplay adapter instead of a gap panel. |
| Title, game time, UTC time | Recorded title and clock from scoped read events. UTC is the recorded server audit time, not an invented gameplay timestamp. |
| Content | Fresh shared text dialog, clearly labelled current text rather than the text at read time. Markup remains inert text. Missing catalog text preserves the recorded read and shows the error. |
| Read source | Inventory/world when recorded. Missing values remain unavailable. |
| Timeline selection | Active by default, explicit saved timeline through the selector. All event reads filter both timeline and `book.read`. No active timeline requires selection. Shared text is intentionally global. |
| Paging/refresh | 150 rows per page; previous/next preserve the timeline. Descending game time with stable ascending event-ID ties follows the existing edit API; donor descending row-ID ties remain a parity gap. |
| Delete | Disabled: deleting shared catalog text is not equivalent to deleting one historical read. Timeline-event deletion and its recovery/worker effects need a separate contract. |
| NPC summaries / physical diaries / TS | No equivalent producer or full row projection verified. Not supplied by this adapter. A compatible retained record model is required for exact donor parity. |

## Evidence

Supported in-app browser against the isolated migrated PostgreSQL runtime:

- 151 active read fixtures: 150 rows on the first page, one on the next.
  Recorded book 151 came first; Recorded book 1 was on the final page.
- A newer inactive read was absent from the active page. Selecting its saved
  timeline displayed it without mixing active records.
- Fresh text dialog showed the shared title/content. Script markup displayed
  literally and created no script element. Close and Escape worked.
- A missing catalog ID produced a clear error while retaining the read row.
- At 390px the dialog was 348px wide at x=21 and document width stayed 390px.
  Screenshot: `D:/build/chevo-web-roleplay-books/browser/text-dialog-390.jpg`.
- Browser error logs were empty. JavaScript syntax, PHP lint and diff checks
  passed. No provider, worker or gameplay operation ran; no data was deployed.

No new backend or test files. Slow-read races and no-active browser state were
not exercised for this adapter. Existing sequence checks invalidate late dialog
responses. Full donor Books parity remains unfinished.
