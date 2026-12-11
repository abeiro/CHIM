# LLM/TTS connector CSV portability

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/core/llm_connectors.php:175,1241` and
`ui/core/tts_connectors.php:317,352`. These use named CSV columns, one
connector row per exported file, JSON metadata and multiple-file import.

## Delivered behaviour

- Export reads the saved connector afresh, with ID plus schema-declared
  create-writable fields. Generated/write-only fields are excluded. No API-key
  record is read or exported; provider metadata remains verbatim. Unsaved
  editor values are not exported or discarded.
- Import accepts the donor's named columns and boolean flag spellings. It
  handles quoted commas/newlines, doubled quotes and the donor CSV writer's
  backslash-escaped quotes inside JSON. ID is ignored; creation always uses a
  new ID. Unsupported columns, malformed CSV and invalid typed values are
  refused before any file in the batch is created.
- Preview allows name, supported driver and local shared-key selection. A
  non-null file key reference requires an explicit local choice; even matching
  numeric IDs are not reused automatically. Unsupported drivers require an
  explicit supported choice rather than silently falling back.
- Up to 20 UTF-8 files, each at most 1 MiB. Each file must contain one header and one
  nonempty data row. Extra rows are refused instead of silently discarded.
  The existing API body limit and server validation still apply.
- Batch creation is sequential, not atomic. Each success has its own saved
  link; known failures remain correctable. Retry skips already-created rows.
  An unknown outcome stops the batch and blocks retry. Pending writes prevent
  close/escape, and leaving the page stops subsequent create requests.
- Source drafts remain untouched. Export/import make no provider requests.

## Evidence

Supported in-app browser on the isolated migrated runtime:

- Actual downloaded TTS CSV imported connector 3 into new connector 8.
- Actual downloaded LLM CSV imported connector 1 into new connector 15, after
  an explicit key selection. Required key mapping blocked submission first.
  Export left an unsaved source name draft intact and used the saved name.
- API comparisons matched all returned source/copy fields except ID and name,
  including decimals, flags, provider metadata and shared-key reference.
- Two files generated with the pinned donor column order, boolean spelling and
  CSV-writer behaviour imported as connectors 16 and 17. Literal quoted/newline
  JSON content survived; the original source connector remained unchanged.
- Final preview at 390px was 348px wide and about 601px tall; document width
  remained 390px. Escape cancelled. Import retained ordinary action styling;
  Delete retains its separately scoped destructive styling.
- Browser error logs were empty. Screenshots:
  `D:/build/chevo-web-connector-csv/browser/preview-390.jpg` and
  `batch-import.jpg`.
- A malformed UTF-8 file was refused in the browser with a file-specific error
  before opening a preview or creating a connector.
- Exact-code probes separately passed codec edge cases and success/partial/
  unknown/page-left batch outcomes, including duplicate suppression and retry
  skipping. These were not browser network-fault tests.
- JavaScript syntax, PHP lint and diff checks passed. No new test files.

No provider, production deployment, merge or gameplay acceptance. Browser
network faults, pending navigation and the size/count limits remain unverified.
Unsupported legacy drivers are not implemented by this transfer adapter.
