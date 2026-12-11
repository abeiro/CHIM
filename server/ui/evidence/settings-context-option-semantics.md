# Prompt-context selection semantics

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Native source: UI stack through `8d2eb1651af688fd0eb17fb70f1303eea8599d5b`.
This traces all 44 bucket/option identities from the settings editor manifest;
it does not add a native prompt filter or accept missing runtime features.

[`donor-context-option-semantics.csv`](donor-context-option-semantics.csv)
retains each exact donor source/line, current native source witness and boundary.
All 156 crosswalk identities remain present; only these 44 rows change from
untraced to `context-option-owner-contract-required` and link to this evidence.

## The donor filter is not a set of independent native keys

`lib/settings.php` declares the catalog, defaults and normalization. It stores
the selections under the single `PROMPT_CONTEXT_OPTIONS` setting. Missing
options use defaults; an explicitly empty bucket stays empty. Unknown and
duplicate choices are removed. Normalization also handles legacy placement of
appearance-related selections; the complete bucket structure matters.

`main.php` applies `chimApplyPromptContextOptionsToSystemPrompt()` to assembled
prompt XML. That function in `processor/misc.php` iterates disabled tag names
and removes matching XML blocks across the whole string. It does not restrict
removal to the named bucket's parent section. For example, disabling appearance
in the appearance bucket removes both character and nearby-actor appearance
blocks even when the nearby-actor bucket still enables appearance. This behavior
was reproduced with the exact extracted donor functions and synthetic XML.

Other donor producers also read individual options, including nearby actor
construction in `lib/data_functions.php:995-1002`. The final XML filter is not
proof that every option has a complete or active producer in every request.
Do not copy the catalog as 44 independent native ConfigManager settings or
apply the donor string filter to native prompts without the prompt owner.

## Native mapping results

| Classification | Options | Meaning |
| --- | ---: | --- |
| Fixed native rendering | 8 | Related data/template has a fixed rendering path; no matching donor selection switch. |
| Related native setting | 3 | Oghma enablement, admitted nearby-item observation and listener-faction observation have narrower native controls. They are not equivalent generic section switches. |
| Related native projection | 14 | Native data exists in a different shape, scope or section. Presence does not establish donor filtering parity. |
| Direct projection not established | 19 | No matching core projection/switch is established in the traced path. This is not a claim that every extension or private observation lacks related information. |

Native PromptManager assembles a fixed section map and omits empty sections.
Character rendering includes stored text/state, directed relationships are a
separate bounded projection, and memories are composed by their own owner.
The ordinary nearby-actor renderer includes name, distance and a creature
marker; it does not expose every actor's appearance, equipment or custom state.
Native JSON emotion/gesture answer fields are not a donor paralinguistic-tags
instruction section.

Private observations must retain their scope: a question-bound journal/skill
read is not a persistent active-quest/RPG subsection; listener factions do not
authorize arbitrary nearby-actor faction disclosure; listener-owned inventory
and cell-bound loose items are separately admitted snapshots. These boundaries
cannot be reconstructed from a list of enabled tag names.

### Skills

Two native exclusions in `ConfigManager::PROMPT_EXCLUDABLE_SECTIONS` relate to
the donor skills options without matching them. `character.skills` removes
only the retired `skills` text stored apart from the background; the raw
background and generated selectable expertise notes stay. Older/imported or
edited backgrounds where expertise was flattened have no separate source.
Donor narrative `<skills>` is `HERIKA_SKILLS` from the NPC record.
`character.listener_skills` removes only the private current-turn native
level and 18-skill message; the turn stays private. Donor `rpg_skills` is a
general persisted NPC measurement instead (HerikaServer `47eaae92`:
`gamedata.php::handleSkillsUpdate` -> actor metadata ->
`data_functions.php::buildDynamicBiography` -> `processor/misc.php` XML
switch), and remains not established natively.

The existing prompt-authoring decision in
[`prompts-authoring-contract.md`](prompts-authoring-contract.md) remains pending.
Any owner plan needs explicit section identities, producer and recipient scope,
safe enable/disable semantics, inheritance and actual prompt-consumption proof.
The donor's cross-bucket removal is a compatibility fact to resolve, not a native
behavior introduced by this documentation. No new user answer is inferred.

## Verification and limits

On 2026-11-14, 25 focused checks passed against exact extracted donor functions
and the current native renderer with synthetic structured context. Checks cover
all 44 catalog identities, missing/empty/unknown/duplicate normalization,
cross-bucket tag removal, fourteen rendered markers, four unsupported actor/
character fields, and unchanged native rendering when synthetic legacy options
are attached as extra context data. The last check is not API input acceptance.
Three native loaded-class roots and hashes were verified. The mapping generator
matched every identity to both the donor manifest and replayed catalog, retained
156 crosswalk rows and updated exactly 44 selections.

Controller artifacts: `chevo-web-context-option-semantics/results.json` and
`map.py`, outside Git. No application/database boot, provider, worker, private
observation RPC, browser or game ran. No product code, repository test,
dependency, schema, deployment, merge or authoring API changed. This does not
integrate latest-target prompt/history changes; see `target-composition.md`
for that separate exact-source composition evidence. Independent review remains
unavailable under the reported usage limit; authorized Codex fallback applies.
