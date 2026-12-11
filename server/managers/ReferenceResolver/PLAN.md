# ReferenceResolver

## Objective

Create a centralized utility for translating runtime IDs (`rid`) sent by the
DLL into stable server-side references.

Actors are one concrete reference type:

```text
actor rid -> plugin + local baseid -> NpcActor -> character_id
```

The same infrastructure must later support other runtime references:

```text
location rid -> plugin + local baseid -> location reference
object rid   -> plugin + local baseid -> object reference
actor rid    -> plugin + local baseid -> character_id
```

The resolver must preserve the original `rid` for traceability. A `rid` is
session-dependent and may change between playthroughs, while the stable
reference is derived from the plugin and local FormID.

## Naming and scope

Rename the directory from `lib/CharacterResolver` to
`managers/ReferenceResolver`.

The generic layer is responsible for:

- validating and normalizing runtime IDs;
- synchronizing the active load order;
- decoding a runtime FormID into a plugin and local FormID;
- selecting the resolver for a reference type;
- returning explicit resolved or unresolved results.

The actor-specific layer is responsible for:

- looking up `(plugin, baseid)` in `core_npc_actor`;
- returning the associated `character_id`;
- exposing actor-specific metadata and resolution errors.

Location and object resolution should be added as separate strategies rather
than by adding type-specific conditionals throughout the generic resolver.

## Existing data model

The required actor and plugin tables already exist:

- `core_game_files` (`Plugin`):
  - `canonical_name`: normalized name used as the key;
  - `reported_name`: name received from the game;
  - `is_light`: identifies ESL/light plugins;
  - `compile_index`, `small_file_compile_index`, and `partial_index`;
  - `formid_prefix`: prefix occupying the high part of the runtime FormID.
- `core_npc_actor` (`NpcActor`):
  - composite key `(character_id, plugin, baseid)`;
  - `plugin` references `core_game_files.canonical_name`;
  - `baseid` is the local FormID within the plugin.
- `core_npc` (`Npc`):
  - contains the stable profile identified by `character_id`.

Future reference types should use their own stable tables or resolvers while
sharing the plugin and runtime-ID infrastructure.

## Reference model

Define a generic resolved reference with at least:

```php
[
    'reference_type' => 'actor',
    'rid' => '00000014',
    'plugin' => 'skyrim.esm',
    'reported_plugin' => 'Skyrim.esm',
    'baseid' => '00000014',
    'stable_id' => 42,
    'is_light' => false,
]
```

`stable_id` is type-specific:

- for actors, it is `character_id`;
- for locations, it will be the stable location identifier;
- for objects, it will be the stable object identifier.

The result must also represent unresolved references without using `null` as
the only signal. Include a reason such as:

- `invalid_rid`;
- `unknown_plugin_prefix`;
- `unknown_reference`;
- `ambiguous_reference`;
- `unsupported_reference_type`.

## Runtime ID and FormID decoding

Accept an `rid` as a hexadecimal string of exactly 8 digits after
normalization:

- remove an optional `0x` prefix;
- accept uppercase or lowercase input;
- reject empty, non-hexadecimal, or out-of-range values;
- preserve the canonical uppercase representation, such as `00000014`.

Do not use a PHP `int` as the primary representation. FormIDs must remain
hexadecimal strings.

For a normal plugin (`.esm`/`.esp`), the two-digit prefix identifies the load
index and the lower 24 bits are the local `baseid`.

For a light plugin (`.esl` or a plugin marked `is_light`), the prefix has the
form `FE###` and the FormID uses the ESL layout: the light index occupies the
middle bits and the local FormID uses 12 bits. The algorithm must use
`is_light` and `formid_prefix` from `core_game_files`.

If no plugin has a matching prefix, return `unknown_plugin_prefix`; never
silently select a plugin.

## Proposed architecture

Create classes under `managers/ReferenceResolver`:

1. `RuntimeIdParser`
   - validates and normalizes `rid`;
   - extracts the prefix and local FormID components.
2. `LoadOrderSynchronizer`
   - receives the load order sent by the DLL;
   - normalizes names, indices, and prefixes;
   - upserts by `canonical_name`;
   - updates `updated_at`;
   - does not delete historical plugins.
3. `RuntimeReferenceResolver`
   - decodes the `rid` using the active load order;
   - dispatches by `reference_type`;
   - returns a typed resolved or unresolved result.
4. `ReferenceResolution`
   - contains common fields and resolution state;
   - exposes the type-specific stable identifier.
5. `ActorReferenceResolver`
   - implements the actor strategy;
   - queries `NpcActorDAO`;
   - maps `(plugin, baseid)` to `character_id`.
6. Future strategies:
   - `LocationReferenceResolver`;
   - `ObjectReferenceResolver`.

Use an explicit registry or dependency-injected map of reference type to
strategy. Avoid a large `switch` in the generic resolver.

## DAO work

Add the required parameterized lookups:

```text
NpcActorDAO::findByPluginAndBaseId(plugin, baseid)
```

The actor query must detect more than one matching row as a data
inconsistency. It must not arbitrarily select one row.

Plugin access should support lookup by:

- canonical name;
- reported name, case-insensitively where appropriate;
- normal plugin prefix;
- ESL/light prefix and index.

Future location/object DAOs should implement the same resolver-facing
contract without forcing the generic resolver to know their schemas.

## Game-session synchronization

1. The DLL sends the load order when the game starts or the session
   changes.
2. The endpoint validates the manifest and performs the upsert in a
   transaction.
3. The received name is retained in `reported_name`; the normalized name is
   used as the key.
4. Store `compile_index`, `small_file_compile_index`,
   `partial_index`, `formid_prefix`, and `is_light`.
5. Resolve incoming references against the manifest for the relevant session.
6. If a `rid` arrives before the manifest, return an explicit unresolved
   result rather than inventing a stable ID.

It must be decided whether `core_game_files` represents one global manifest. If
multiple playthroughs can be connected simultaneously, add a game-session or
manifest-instance key; otherwise different load orders could overwrite each
other.

## Integration with requests and payloads

Extend contracts progressively to support typed references:

```json
{
  "speaker": {
    "reference_type": "actor",
    "rid": "00000014",
    "character_id": 42
  },
  "location": {
    "reference_type": "location",
    "rid": "02001234"
  },
  "target": {
    "reference_type": "object",
    "rid": "0300ABCD"
  }
}
```

For compatibility, existing actor fields such as `speaker_rid` and
`listener_rid` may remain during migration. The resolver should produce the
corresponding `speaker_character_id` and `listener_character_id` when the
actor mapping succeeds.

Rules:

- preserve every received `rid` in requests and responses;
- use stable IDs internally for profiles, memory, LLM processing, and
  persistence;
- do not accept an explicitly supplied stable ID without a policy for
  validating it against the runtime reference;
- return an explicit validation error or `unresolved` state according to the
  endpoint contract;
- never replace a runtime ID silently in a field that consumers expect to
  contain an `rid`.

## Errors and observability

- Validate types and limits before database access.
- Use Doctrine parameterized queries; never concatenate manifest or `rid`
  values into SQL.
- Distinguish invalid IDs, unknown plugins, unknown references, ambiguous
  references, and unsupported reference types.
- Log the reference type, `rid`, plugin/prefix, and request ID.
- Avoid duplicating complete request payloads in logs.
- Never resolve by display name: names are not unique identifiers.
- Do not remove stable associations during plugin synchronization.

## Implementation order

1. Rename the directory and establish the generic namespace and contracts.
2. Add value objects/DTOs for runtime IDs, plugin/baseid references, and
   resolution results.
3. Complete plugin and actor DAO lookups with parameterized queries.
4. Implement normal and ESL/light decoding with unit tests.
5. Implement `LoadOrderSynchronizer`.
6. Implement `RuntimeReferenceResolver` and `ActorReferenceResolver`.
7. Integrate actor resolution into dialogue requests and payloads.
8. Add location and object resolver strategies using their own stable data
   sources.
9. Add session scoping if simultaneous game sessions are supported.
10. Document the manifest and typed-reference contract for the DLL.

## Required tests

- normalization of `00000014`, `0x14`, and mixed-case values;
- rejection of empty, non-hexadecimal, and oversized FormIDs;
- normal resolution with `Skyrim.esm` and prefix `00`;
- resolution of normal plugins at different load indices;
- ESL/light resolution with prefixes `FE000`, `FE001`, and so on;
- unknown plugin and missing actor;
- detection of ambiguous actor associations;
- unsupported reference type;
- idempotent synchronization of the same manifest;
- updates when plugin load order changes;
- preservation of each `rid` alongside its stable ID;
- compatibility with clients that only know the legacy actor fields;
- dispatching location and object references to their own strategies.

## Open decisions

1. Does `core_game_files` represent one global manifest, or is a game-session
   entity required?
2. Should an unresolved reference reject each request or continue with an
   `unresolved` state?
3. Should an input stable ID be trusted, or always verified through the
   plugin/baseid association?
4. Should `NpcActor` enforce one stable association per `(plugin, baseid)`
   through an additional constraint?
5. Should the manifest contain only loaded plugins or also known inactive
   plugins?
6. What stable tables and identifiers will be used for locations and objects?

## Implementation status (2026-10-28)

Done: steps 1–7 and 10. The DLL-facing contract is in `README.md`.

- `RuntimeIdParser` became the `RuntimeId` value object (`tryParse()`,
  `pluginPrefix()`, `localFormId()`); `PluginFormId` carries the decoded
  plugin + baseid; `ReferenceTypeResolver` is the strategy interface;
  `ReferenceField` reads typed or legacy reference fields from requests.
- `baseid` is stored as 8 uppercase hex digits with the load-order part set
  to zero: `05001234` → `00001234`, `FE001ABC` → `00000ABC`.
- Load-order endpoint: `POST /api/v1/load-order` (was `plugins/manifest`).
- `core_dialogue_request` gained `speaker_character_id` and
  `listener_character_id` (migration `Version20261028110000`, which also
  indexes `core_game_files.formid_prefix` and `core_npc_actor (plugin, baseid)`).

Decisions taken for the open questions (revisit if they turn out wrong):

1. `core_game_files` is one global manifest (single local installation). A
   plugin missing from the latest manifest keeps its row but gets an empty
   `formid_prefix`, so stale prefixes never match.
2. Dialogue continues with an `unresolved` actor (null character ID) instead
   of rejecting the request.
3. Client-supplied stable IDs are ignored; they are always derived from the rid.
4. No unique constraint on `(plugin, baseid)`; duplicates are reported as
   `ambiguous_reference` at lookup time.
5. The manifest contains only loaded plugins.
6. Locations: `core_location`, resolved by `LocationReferenceResolver`
   (`../LocationManager/README.md`), registered in `createDefault()` since
   2026-11-09. Objects: still open as a reference type. Object NPCs (a world
   object the player turned into an NPC, `npc.add` with `kind: "object"`) are
   a deliberate exception: they resolve through the actor type and its
   `core_npc_actor` link, because every NPC feature reads that link. See
   `../NpcRegistration/README.md` section 6.
