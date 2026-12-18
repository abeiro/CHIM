# Reviewed Profile Rule deletion

The Assignment rules dialog previously fetched the rule, compared its fields with the
saved editor record and then sent a separate generic DELETE. A concurrent edit
between that check and deletion could be removed without review.

The dialog now submits `expected` with all ten saved fields to
`DELETE /edit/npc-profile-rule/{id}/reviewed`. One parameterized conditional
SQL deletion compares the ID and every value, including explicit nulls. There
is no separate read/check window. A changed or missing rule returns 409;
only one affected row returns `deleted:true`. The route validates a canonical
positive 32-bit ID, the exact body/field set and saved scalar types. It does not
normalize expected values or reinterpret them as a new rule's conditions.
Non-DELETE methods and query/extra path options are refused; responses use
no-store. Existing local API access applies.

The UI sends the reviewed saved values, refuses dirty-draft deletion, locks
pending controls and verifies `deleted:true`. A 409 retains the saved editor
without offering recovery for a deletion that did not occur. A lost/malformed
response enters the existing unknown-outcome state with no automatic retry.
Successful deletion retains the existing temporary recreate recovery, which
uses a new ID and can change priority ties. A late success after disposal
cannot repaint or trigger list refresh.

This is a current-value comparison, not a revision history: a value changed and
later restored to the same snapshot can match. Rule saves and the generic
delete route retain their existing behavior. No existing NPC is reassigned;
registration matching, schema, profile references and runtime owners are
unchanged. The delete uses the primary-key lookup and one conditional statement
instead of a separate record GET plus generic deletion. No provider, polling or
ongoing query is added, and no capacity benchmark is claimed.

## Verification

Controller artifacts: `artifacts/chim-web-profile-rule-delete-guard/` outside Git.

- 61 database assertions across an owned PostgreSQL schema and SQLite memory:
  each field mismatch, null versus blank, disabled rules, signed priority,
  all-nonnull values, Unicode/quoted labels, repeated deletion, malformed
  body/field/type/ID input and unchanged complete rows after refusal.
- 29 owned HTTP/concurrency assertions: success/refusal/no-store at root and
  two nested mounts, method/path/query validation, unchanged generic deletion
  and complete shared rule/NPC rows. An independent transaction holds a rule
  edit while the HTTP DELETE waits. Committing that edit causes 409 and
  preserves it; rolling it back permits deletion of the unchanged snapshot.
  Both workers terminate, the owned HTTP server stops and the schema is dropped.
- Eight full-module simulated DOM groups cover exact expected fields, absence
  of the old precheck GET, explicit restore under a new ID, 409, unknown and
  malformed replies, duplicate suppression, dirty drafts and disposal.
- 25 existing rule/profile-picker DOM scenarios pass with the mock route
  updated for the atomic DELETE and valid nullable profile labels. Reads/writes
  in these scenarios are synthetic, including the historical profile-page
  fixture; they are not fresh browser or native-API acceptance.
- 15 additional read-only HTTP page/asset/list checks serve the exact updated
  module at three prefixes. Existing editor suite: 19 tests, 378 assertions.
  Both changed PHP files lint; JavaScript syntax and whitespace checks pass.
  No repository tests, dependencies, schema or new source files are added.

The authorized fallback was used while the UI worker was quota-limited.
Independent review, real-browser dialog/keyboard/responsive acceptance and
target integration remain unverified. No production deployment, merge or
game/rig test. New regex/name/faction/metadata rule matching is not implied.

Base: draft #205, `332039f843117c096405292416b92e82608cfff9`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.
