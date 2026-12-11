# Direct NPC biography transfer boundary

Pinned donor: `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/core/npc_master.php` Export Bio/Import NPC handlers around lines 1103–1245.
This is a verified contract gap, not a direct NPC importer/exporter delivery.
Reusable-template transfer remains the separate supported native action.

## Donor behavior and complete export-key map

Export Bio emits 24 keys. Import Bio copies an allowed subset into an existing
NPC without renaming it, or creates a newly named NPC after a name lookup. It
also accepts metadata/extended_data arrays and relationship seed text. There is
no reviewed current-value witness in that handler. These are source observations;
the donor handler was not executed or its complete data corpus replayed here.

| Donor export keys | Native reusable-template mapping / blocker |
| --- | --- |
| export_version, export_date | Donor envelope. Native JSON requires its own `chevo-npc-biography-templates-1` format and document list; these are not template fields. |
| npc_name | Could supply a reviewed template label within its 128-character limit. Neither a name nor a template label identifies a native actor/NPC target. The flat donor object is not a native document. |
| npc_static_bio, oghma_knowledge_tags, personality, occupation, appearance, speechstyle, voiceid, core | Eight text-compatible storage fields, subject to native UTF-8/NUL/20000-character checks. This does not authorize overwriting an existing NPC. |
| skills | Ninth text-compatible field. Native skills is retired from ordinary NPC editing. Registration-time application combines template skills into background expertise; raw NPC-column replay is not the supported mapping. |
| gender, race | Tenth/eleventh text-compatible fields retained in template metadata. Actual actor properties belong to `AbstractNpcActor`; application does not turn this metadata into an actor update. |
| goals | Typed conflict. Native templates preserve structured IDs/text/status, not donor free text. Even an empty string is refused rather than silently converted. The separate CSV bridge has explicit conversion/loss warnings. |
| npc_favorite, lock_profile, prompt_head, emote_moods, dynamic_profile, base, tags | Seven unsupported template fields. Some exist on native NPCs, but that does not make them template import fields. Base description is not a plugin/local base identity; lock and prompt-head semantics have their own verified gaps. |
| metadata, extended_data | Eighth/ninth unsupported template fields. Native metadata includes scoped settings/revisions; extended data has producer-owned state, inventory and middle-term memory keys. Wholesale file replacement is not a safe inferred template operation. |

The three envelope keys plus eleven text-compatible fields, one typed Goals
field and nine unsupported fields account for all 24 export keys. Text-compatible
means native template storage, not full donor consumption/application parity.

The pinned export omits top-level profile_id, relationships and refid. Do not
invent a donor profile-ID remapping feature from this file. Native templates can
retain refid/relationships/tts_filter_preset metadata when supplied through their
own supported document; those fields must not be inferred from absent export
keys. Opaque metadata may require a separate reviewed mapping.

## Existing native guarantees

`NpcBiographyTemplate` creates reusable documents. Native import previews are
create_only, then batch creation is transactional. Native export reads saved,
undeleted authored documents consistently, bounded to 2000/4 MiB, without local
database row IDs or revisions. That is not an NPC backup or clone.

Documents are unbound/disabled unless explicit stable actor/base identity is
provided. Actor targets require a separate exact base witness. Runtime FF IDs,
missing plugin/base identity and a descriptive base label are not portable
bindings. Names never substitute for that identity. Retained fields.refid can
contain reference text without making target non-null or enabling a template.

`NpcBiographyApplicationDAO` source shows registration-time application fills
null destinations, preserves existing values and never writes Custom. It reports
gender/race/refid as retained metadata and handles skills/filter mapping explicitly.
This differs from donor Import Bio overwriting an already stored NPC. The raw
NPC editor also deliberately hides retired skills; using its response alone as
a purported complete NPC export can omit stored expertise. No such export is
added here.

Native JSON codecs retain the complete supported template document. CSV is an
explicitly lossy bridge: bindings, enabled state, voice filters, goal IDs/status,
null/empty and multiline boundaries are not all preserved. Its existing warning
and disabled/unbound import policy remain required. Flat donor NPC JSON is
refused, not silently treated as a reusable template.

## Pending choice and direct-transfer prerequisites

The user was asked whether to keep direct NPC transfers blocked with native
template transfers available separately, or plan a dedicated preview/apply/
recovery contract with the runtime owner. No answer is assumed. No new direct
import/export/clone control or mutation path is added by this audit.

Any direct-transfer contract must settle:

1. Recognized format/version and an explicit field manifest. Refuse unsupported
   fields rather than dropping them or replaying opaque runtime state.
2. Existing target by exact native ID, or explicitly unbound creation, with
   actor/base selection and no name-based ownership or runtime-ID inference.
3. Authored data vs producer-owned metadata/state; scoped settings and filter
   validation; retired expertise; legacy vs structured goals; and preserving
   existing Custom under the confirmed biography ownership rule.
4. Missing/null/empty/replace semantics and locked/reserved/active-owner policy.
   A reusable null-fill template operation cannot impersonate direct replacement.
5. A bounded complete preview, current-value/revision witnesses, atomic apply
   in the owner's lock/control order, recoverable original data and verified new
   IDs. Unknown outcomes must block automatic retries and duplicate creation.

Do not implement these as a generic CRUD loop or a template payload filter.
Preserve the runtime and memory owner; no owner message has been sent.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-npc-transfer-contract` in CHIM.

- Exact export keys extracted from the pinned source; 42 pure native checks
  classify all payload fields and verify refusals, null/empty distinction,
  structured goals, limits, Custom exclusion and identity boundaries. Native
  preview is confirmed create-only. The database manager remains unbooted before
  and after these validation/preview calls.
- Eight pure existing-codec checks prove native JSON roundtrip, flat donor/local
  ID refusal, explicit CSV loss and metadata/reference boundaries. Synthetic
  documents only; no file download or import apply occurs.
- Fifteen read-only HTTP checks across root, /chevo and nested mounts inspect
  native schema, template export/store, separate NPC records and actor reads.
  Private texts/actor identities are not retained in evidence. No mutation route
  is called. The application behavior above is source-inspected, not replayed
  registration or game acceptance in this audit.

No product code, repository tests/dependencies, persistent settings, worker,
production deployment or merge changes. This does not accept direct transfer,
browser file-dialog interaction, independent review or full NPC parity.
