# Gallery command and storage contracts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Nine gallery command/handler files have a bounded source trace. Exact paths and
full hashes are in `donor-support-files.csv`; these prefixes join their identities.

| Source hash prefix | Operation / boundary |
| --- | --- |
| e2d2203ec70b71a4 | Image/video deletion chooses a legacy gallery/uploads path from URL path components and basename. Image deletion also removes matching visual-context metadata. Unlink outcomes are not checked before success. |
| 24d5f8111249b76f | Animation reads source media, requests a description, submits a remote video prediction, optionally waits/rechecks and copies output into gallery storage. This is a multi-request provider job, not local playback. |
| 326d44a9c8c7c7ca | Direct image-edit path reads the submitted source, uploads it with prompt/hints and saves decoded returned image data. |
| 18a317c33e358540 | Description/reconstruction path creates a filtered intermediate image, obtains a description, logs/saves descriptive text and saves generated output. |
| 32dd5736775ab640 | Direct prediction path reads/encodes source media, submits an image-edit prediction and copies returned output into gallery storage. |
| 442eedf3b54f51bf | Handler wrapper passes source, user hint and image-shape/quality/resolution choices to a separate image generator. |
| 76a36e2cb3908da3 | Handler wrapper passes source and user hint to the other image generator. |
| 80d464997bc0f6af | Shared handler uploads source images, obtains descriptive hints, submits generation, polls processing results and saves output. Its upload temporary file has a cleanup path. |
| 29e3659d2dc81db5 | Shared handler prepares inline image input, obtains descriptive hints, submits/polls generation and saves output. A separate upload helper leaves its temporary-file unlink commented. |

The handlers use stored credentials and fixed provider model endpoints. Several
paths use absolute legacy output directories. Prediction polling has retry counts
and per-request timeouts; that is not an end-to-end deadline, cancellation or
client-load identity contract. A provider output URL/file and a successful JSON
response do not establish a verified durable native gallery asset. Individual
write/copy checks differ and need separate persistence validation.

## Bounded checks

Two groups passed without provider or storage access:

- Private path converters were invoked on objects created without constructors.
  Both map a matching legacy URL path regardless of host, retain arbitrary local
  paths, and leave parent segments uncanonicalized. No path was opened.
- The extracted deletion body used fake unlink/database functions. Both image
  and video deletion attempts proceeded after false returns; visual-context
  metadata deletion still ran for the image.

These are source/pure/fake-I/O observations, not an exploit or full job test.
All nine hashes match the existing inventory. External
`chevo-web-gallery-command-contract` retains source hashes and `pure-results.json`.
No image, video, stored credential or runtime record was read; no file deletion,
provider call, remote download, generation or polling job ran.

## Native prerequisite and remaining coverage

The inspected native route/catalog paths have no corresponding gallery operation.
Vision scene descriptions, voice preview and the audio cache are separate stores
and consumers; see `cache-viewer-contract.md`. The existing gallery/storage owner
decision remains pending. A native contract needs owned asset IDs and canonical
containment, upload/media bounds, provenance, provider/job lifecycle and cost
consent, recoverable deletion with metadata reconciliation, verified persistence
and a bounded reader. No arbitrary-path or raw-provider proxy is added.

The focused evidence series now reconciles all 41 command-support files by exact
inventory hash. `command-reconciliation.json` verifies the union without overlaps
or missing files. This closes file accounting only: handlers' complete branches,
fields, callers, out-of-tree dependencies and whole-port native/browser acceptance
remain incomplete. Independent review is open. No merge or deployment.
