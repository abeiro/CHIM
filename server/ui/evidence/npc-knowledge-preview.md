# NPC Oghma knowledge preview

The donor `ui/oghma_knowledge.php` lists accessible knowledge for posted NPC
tags/name. The dedicated native NPC editor now provides Preview Oghma knowledge
beside its tag field, using the existing read-only
`POST /api/v1/edit/oghma-access-preview` contract.

Opening captures the current unsaved tags, without submitting the record form.
Search/category filters and 25-topic paging use that snapshot; closing and
reopening captures later edits. The dialog renders topic/access/source and full
accessible text literally, with an installation-relative link to the existing
supplied/authored topic page. Search refuses malformed response pages and retains
the draft on errors. A shrinking result set corrects an out-of-range offset once.

Close/Escape restores focus and aborts pending reads. Removing the editor or
replacing its contents also cancels the dialog, so late replies cannot update the
next view. No preview read runs on mount. The dialog remains outside the record
form, and its unnamed preview button cannot add a record-save property.

This uses native tag-access rules and additive supplied/authored text. It does
not append the NPC's name as an access tag, copy donor permission semantics, or
claim to reproduce location/conversation ranking or final prompt truncation.
The user-selected native Oghma model remains unchanged. No backend was modified.

Validation:

- 12 focused full-module simulated DOM/API groups passed, including literal
  content, snapshots, search/category paging, stale offset, malformed/error
  replies, duplicate open, Escape/close and both navigation-removal cases.
- Three current-module simulated-DOM groups consumed the real isolated preview
  API, rendering first/second pages and preserving the NPC draft on close.
- Two read-only isolated HTTP contract probes passed: empty search and a real
  25-row page. Four relevant backend class/rule files match current Git source
  after CRLF normalization; raw hashes and that distinction are retained.
- 49 existing NPC DOM scenarios, JavaScript syntax and diff checks passed.

External evidence is in `chevo-web-npc-knowledge-preview`. No NPC/catalog writes,
provider, game, deployment or merge occurred. The authorized Codex fallback was
used while the UI worker remained unavailable. Real-browser visual/responsive
acceptance and independent review remain open; simulated DOM/HTTP is not that
proof or whole-stack target integration.
