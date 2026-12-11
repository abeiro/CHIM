# Pinned donor file and script coverage

This is file-level accounting, not accepted UI parity or a complete action audit.
The original 1159 PHP/HTML candidate rows cover 76 files. All 1159 rows match
their exact source lines at HerikaServer
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.

- [`donor-source-files.csv`](donor-source-files.csv) retains all 76 source files,
  candidate counts, pinned byte hashes/line counts, lexical reference witnesses
  and links to existing native evidence or the delivery ledger.
- [`donor-standalone-scripts.csv`](donor-standalone-scripts.csv) retains all nine
  standalone JavaScript files in the same filtered UI tree. All nine now have
  contract audits, including the [addon follow-up](donor-addon-script-contracts.md). A contract
  audit is not proof that its actions were implemented or accepted.
- The filtered tree actually contains 209 PHP/HTML/JavaScript files: 76 original
  candidate sources, nine scripts, and 124 PHP/HTML files with no original
  candidate row. [`donor-support-files.csv`](donor-support-files.csv) now retains
  those 124 identities and lexical source/evidence references; see the
  [support-file follow-up](donor-support-file-coverage.md). They are not 124
  missing features, and a literal evidence reference does not certify a handler.
  Final handler/field coverage still needs semantic traversal.

The source is the [pinned donor UI tree](https://github.com/Dwemer-Dynamics/HerikaServer/tree/748f62d48dfcc9519320bcfd9a585cb1cc23a4ab/ui).
Hashes come from Git blobs, so unrelated working-tree changes cannot redefine
the donor. Reference witnesses are file/line pointers where a target path or
unique or same-directory basename appears lexically. They can be comments, hidden links or
conditional paths. They do not prove visible navigation, execution or ownership.
No source excerpts, credentials or runtime records are copied into these indexes.

## Source-role counts

| Source role | Files | Meaning |
| --- | ---: | --- |
| hub-shell | 4 | Configuration, Roleplay, Control Panel and the nested AI Quest shell. |
| hub-lexical-reference | 34 | A lexical reference appears in a hub shell; visibility/conditions remain separate. |
| shared-fragment | 7 | Navigation, layout or editor fragments; not seven new screens. |
| supporting-endpoint | 1 | The original candidate set happens to contain one UI API file. Other handlers are not excluded. |
| direct-or-legacy-reachability-open | 30 | No hub witness was established by this rule; these files remain in the audit, not declared dead or out of scope. |

The rows count source containers, not unique controls, delivered actions or
completion percentages. Existing native evidence links are starting points;
they do not certify every field/dialog/handler in a linked source file.

## Newly exposed coverage gaps

The active Roleplay shell embeds `addons/snqe/hub.php`. Its tab array defines
seven destinations: AI Quest Manager, four reference datasets (item types, NPC
templates, NPC own templates, outfits), server logs and traditional quests.
The original scanner gives that shell only **one** candidate row because a loop
renders the buttons. A pure replay of the unchanged pinned tab-array assignment
confirms all seven keys/targets, without loading a donor runtime or database.
The child manager/reference/traditional pages remain separate audit surfaces.
No native quest administration or producer parity is claimed. A separate quest
subsystem-plan versus explicit-owner-blocker choice was requested; no answer or
runtime implementation is assumed.

The five additional scripts are the older diary page-turning and browser-speech
scripts, plus the browser-extension background/content/popup scripts under the
websocket addon. Their existence does not prove current visibility, supported
installation or compatibility with the active Diaries backend. Their
[source/contract audit](donor-addon-script-contracts.md) now records presentation,
request-correlation, queue and startup boundaries. Native compatibility,
installation and browser/audio acceptance remain open.

Native NPC history has another distinct read boundary. In the current draft,
`ContextManager::buildContext()` supplies type switches, party-visible types,
everyone-visible time skips and a requested game moment to `findHappened()`.
The runtime DAO first collects all matching IDs before applying its final limit.
Reusing that call does not establish a bounded admin page/count API; filtering
only `characters_present` does not establish parity with native eligibility.
Preserve these rules and runtime ownership when the exact-NPC reader is built.

## Verification and reproducibility

Controller artifacts: `artifacts/chevo-web-donor-file-coverage/` outside Git.
The generator reads the pinned UI tree via Git objects, checks every original
candidate against its exact stripped source line, sums all 76 file counts to
1159, writes the two indexes, verifies native evidence targets and records the
124 zero-candidate support-file identities separately. The tab-array replay
returns seven keys/targets. No donor handler, database, browser extension,
speech service or provider was executed.

The original line scanner considers `.php` and `.html`, excludes `/lib/`,
`/vendor/`, `/css/`, and emits at most one candidate per matching source line:

```regex
<(?:button|form|a)\b|type\s*=\s*["'](?:submit|button)|(?:fetch|\$\.ajax|\$\.post|\$\.get)\s*\(
```

The script index adds `.js` under the same exclusions. Libraries outside those
rules, scalar fields, dynamic controls, conditional visibility and handlers
outside `ui/` still need explicit traversal. The lexical index cannot decide
scope or replace a semantic workflow audit. This leaves the full original port
objective intact; no older/direct file is silently waived.

Native snapshot: draft #200, `c2c1e2b367f2d6795afd42c049399bf1f961fae4`.
Latest fetched target is `3a810f24c20d745774271be85e75f4a095bc5e44`;
target integration, real browser acceptance and independent review remain open.
This change contains documentation/indexes only. No product code, native query,
repository test/dependency, worker, production deployment or merge is changed.
