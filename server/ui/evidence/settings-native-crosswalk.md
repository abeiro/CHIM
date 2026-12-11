# Native settings name and profile-column checks

[`donor-settings-native-crosswalk.csv`](donor-settings-native-crosswalk.csv)
joins all 156 rows of the pinned donor editor manifest to a bounded native
check. It distinguishes request-name acceptance, stored columns and unresolved
prompt-section semantics. It is not a completed gameplay/transfer mapping.

## Settings names

The exact 71 donor global names and 28 metadata names were passed to native
`ConfigManager::normalizeKey()`. All 99 are rejected. All 52 canonical native
keys were accepted as positive controls, using the same loaded source verified
against this worktree. Native definitions were read without fetching saved
values or booting the application database.

This proves that legacy names cannot be passed through as native settings keys.
It does not prove that all 99 purposes are absent: the UI already exposes
canonical controls, including Oghma and dialogue settings. Any equivalence needs
an explicit semantic adapter, supported scope, value conversion and consumer
review. Do not add 99 aliases merely to make a manifest appear accepted.
The [Oghma follow-up](settings-oghma-semantics.md) traces all eight Oghma
editor fields and corrects two dedicated-screen labels that overstated native
topic-count and forced-location behavior. The other semantic mappings remain open.
The [memory follow-up](settings-memory-semantics.md) traces 14 donor memory/task
fields, including interval units and distinct short-term versus recall paths.
It labels all 17 existing native memory controls without adding aliases.
The [dialogue follow-up](settings-dialogue-semantics.md) traces 26 more rows:
Prompt & Rechat, profile LLM/Rechat and Translation. Native language guidance,
model-slot selection and word targets do not establish donor runtime parity.
The [remaining-contract follow-up](settings-remaining-contracts.md) accounts for
the final 51 rows: nine related native settings and 42 unverified owner contracts.
All 156 editor identities have bounded assessments; unresolved consumers and
runtime/transfer acceptance remain open.

The 44 prompt-context selections are section/subsection options, not independent
ConfigManager keys. The [selection follow-up](settings-context-option-semantics.md)
now traces every identity to a native projection, narrower setting or explicit
gap, retaining the prompt-owner contract blocker. No bare-option key rejection
is used to claim those features are missing. Existing prompt/context ownership
and pending authoring decisions remain intact.

## Profile columns and visible status

All eight donor connector names and five core response fields have stored
columns in the native profile schema, but their meaning and value shapes differ:

| Fields | Verified native boundary |
| --- | --- |
| Four LLM slots | The dedicated editor configures them; Profile/NpcDialogueModel select the requested native mode. This is not a donor randomizer or failover implementation. |
| TTS connector | Native Profile/NpcVoice selects it with the existing inheritance rules. No real provider/audio acceptance is implied. |
| Diary connector | Profiles edits the stored reference for diary generation. NPC diaries read their assigned profile, and player diaries read the server's default profile. |
| Formatter and Fallback connectors | Saved profile references. Profiles displays Formatter as read-only, and dialogue fallback is configured under Global Settings. |
| ID | Local server identity; donor IDs are not portable native assignments. |
| Label and prompt | Native nullable text versus the donor handler's string-shaped responses/updates. Existing native forms remain authoritative. |
| Slot | Native nullable integer versus donor blank/null conversion. The editable column does not establish gameplay wheel support. |
| Default NPC flag | Native nullable text versus donor boolean presentation. A stored flag does not switch the configured runtime default. |

The Diary Connector picker uses the existing profile write and connector
list. **None** clears the stored reference. An unlisted value remains
selected until the user explicitly replaces or clears it. Stored references
still count in the connector-deletion guards.

## Verification and limits

Controller artifacts: `artifacts/chevo-web-settings-native-crosswalk/` outside Git.

- 99 exact legacy-name checks plus 52 canonical positive controls; 52 native
  definitions and the 16-field profile description generated without application
  database boot. Four loaded classes match current source hashes. The crosswalk
  preserves every donor manifest identity, matches all 13 profile columns and
  keeps all 44 unverified section options separate. Nine native source files
  are fingerprinted for the declaration, UI, selection and reference tracing.
- Five full-module simulated DOM groups verify three stored IDs with no form
  controls, six preserved active forms, no added connector lookups, unchanged
  inactive IDs after a dirty-only name save, null display and literal rendering
  of unexpected response text. All writes in these scenarios are mocks.
- The existing 21 profile-sidebar DOM scenarios pass. Fifteen read-only HTTP
  checks serve the exact updated settings module, styles and Profiles routes at
  root and two nested prefixes, with native bounded profile reads.
- JavaScript syntax and whitespace checks pass. No repository tests,
  dependencies, schema or backend implementation changes. The prior editor
  suite is not rerun or claimed as fresh evidence for this display change.

The authorized fallback was used while the UI worker was quota-limited. Real
browser responsive/keyboard/Back/reload acceptance, independent review and
target integration remain unverified. Alias rejection and schema inspection
do not establish complete native field semantics or an implemented missing
runtime. No production deployment, merge, provider or game/rig test.

Base: draft #208, `1862f8b837fb8e545f4dbf3866ea9281206bf1ed`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.
