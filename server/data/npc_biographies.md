# NPC biographies (reference data)

`npc_biographies.sql` holds HerikaServer's 1293 factory NPC biographies and the
1158 translated templates it ships with them, as rows of two session-local
tables: `pg_temp.npc_biographies` and `pg_temp.npc_biography_translations`.
Loading the file creates no permanent object. The migration below caches the
reviewed stock profiles for registration.

## Loading

Use `psql` on a UTF8 database and read in the same session (tables are temporary).
Start outside any open transaction.

```
PGCLIENTENCODING=UTF8 psql -X -v ON_ERROR_STOP=1 -d <database>
\i data/npc_biographies.sql
SELECT npc_name, core, relationships FROM pg_temp.npc_biographies WHERE npc_name = 'abelone';
SELECT npc_pers, name_trl FROM pg_temp.npc_biography_translations WHERE npc_name = 'abelone' AND lang = 'es';
```

The file names only `pg_temp`, so same-named permanent tables are never
touched. It stops before creating anything unless both encodings are UTF8.
Loading again rebuilds both tables in one transaction, and a failed reload
keeps the previous tables. In an interactive session, run `ROLLBACK` after a
failed load before running queries or loading again. `standard_conforming_strings` and line endings do
not affect the data.

The columns follow the donor tables in order: the 16 columns of
`bio_templates` (`npc_name varchar(128)` primary key, the rest `text`), and
the 6 columns of `npc_templates_trl` with their types, nullability and the
donor's only constraint, `PRIMARY KEY (npc_name, lang)`.

## Checking the data

```
SELECT count(*) AS rows,
       encode(sha256(convert_to(string_agg(json_build_array(
           npc_name, oghma_knowledge_tags, core, npc_static_bio, appearance, personality,
           relationships, occupation, skills, speechstyle, goals, voiceid, gender, race,
           refid, tts_filter_preset)::text || E'\n', '' ORDER BY npc_name COLLATE "C"), 'UTF8')), 'hex') AS digest
  FROM pg_temp.npc_biographies;

SELECT count(*) AS rows,
       encode(sha256(convert_to(string_agg(json_build_array(
           npc_name, npc_pers, npc_misc, lang, orig_desc, name_trl)::text || E'\n', ''
           ORDER BY npc_name COLLATE "C", lang COLLATE "C"), 'UTF8')), 'hex') AS digest
  FROM pg_temp.npc_biography_translations;
```

Expected: `1293` / `295e04418476322bf5c4114c8a09ead3982d6b0764cd93e72a184ba41f43a118`
and `1158` / `1301bf72ad84738d192af0d1ca629f3249c4e99be3244234ca5703e411630697`.
The file stores rows in this byte order. NULL and empty text hash differently.

## Sources

The donor is `Dwemer-Dynamics/HerikaServer` at commit
`5fe38b770ac5f0c989d24ae2e2e24ac758e35351`, read from Git objects only. The SQL
file header lists each row source with its blob ID and line ranges, in order
of application, and reproduces the donor's MIT license in full.

- **Biographies:** `public.bio_templates` after a fresh install has run
  `debug/db_updates.php`. The table is created and seeded once from
  `data/bio_templates_20250913.sql`. Then `tts_filter_preset` is added and
  never filled, `data/relationship_metadata.sql` upserts `relationships` for
  every row, and `data/canonical_npc_knowledge_tags_20260814.sql` sets every
  row's tags and strips the `common`, `esoteric` and `skyrimall` markers. That
  makes the earlier tag audit irrelevant to the final values. `voiceid`,
  `gender`, `race`, `refid` and `tts_filter_preset` are NULL in every row.
- **Translations:** `public.npc_templates_trl` as a fresh install leaves it:
  1158 rows imported from `data/database_default.sql`, stamped
  `npc_templates_trl = 20250302003`, so `db_updates.php` skips all three old
  translation scripts. Every row has `lang = 'es'`.

Not included: user rows (`bio_templates_custom`, the donor's only runtime
write target, overlaid by `combined_bio_templates`), other legacy template
tables, and the donor's name matching.

## Lookup collisions

Donor readers (`NpcMaster::fetchTemplateRow` and `createProfile`) look up
`npc_pers` by `name_trl` for the configured `CORE_LANG`, not by `npc_name`.
`name_trl` is NULL in 39 rows, which no lookup can reach. 51 rows share a
`name_trl` across 24 groups, with or without case. For example,
`guarda_del_imperio_oriental` covers 3 NPCs. Neither reader uses `ORDER BY`,
so the donor returns whichever row PostgreSQL finds first. All rows are kept
as they are.

## Fresh install compared with an upgraded donor database

These are fresh-install rows. An upgraded donor database can differ:

- **Biographies:** The seed runs once, under its version key. An older seed
  keeps its values in every column except `relationships` and the tags. A
  seed that hits an existing name fails as a whole and is retried. The
  relationship refresh (`db_updates.php` 7042-7132) runs again when either
  condition holds:
  - the `bio_templates_relationship_refresh` version is below `20260619001`;
  - after trimming, `corpulus_vinius`'s `relationships` is missing, empty or
    does not start with `{`.

  A run restores a deleted base row with only `npc_name` and `relationships`,
  then, in `bio_templates` and `bio_templates_custom`, sets to NULL any
  non-blank `relationships` whose first non-whitespace character is not `{`.
  Other direct edits to base rows are kept.
- **Translations:** Without `npc_misc`, `npc_templates_trl_v1.sql` recreates
  the table and leaves `search_path` empty, so that update run fails with the
  v1 rows (1490 fields differ). The next run applies `_es_v1.sql`, then
  `_es_v2.sql`. Between them (stamp 20250117001) is an intermediate state in
  which 6 fields still differ: `npc_pers`, `npc_misc` and `name_trl` of `frost`
  and `shadowmere`. After `_es_v2` the rows match exactly, and only the stamp
  differs (20250120001). Other languages and direct edits are kept.

## Stock profiles at registration

Migration `Version20270121090000` refreshes the placement cache from
`Version20270120090000` and indexes the default catalog by name. Neither
migration changes existing profiles. When no explicit template matches,
registration uses the rules below once. Repeated registrations preserve
edits and clears. Biography autofill skips exact matches and recorded imports.
The editor shows automatic Oghma package tags separately from editable tags.

## Importing into registered NPCs

`bin/npc-biographies.php` copies biographies into NPCs that are already
registered. Back up the database first. Review the `--fill-null` dry run before
adding `--apply`. This uses the same field checks and ledger as registration.
Stock imports defer to explicit templates (`template_precedence`).

```
php bin/npc-biographies.php verify
php bin/npc-biographies.php import
php bin/npc-biographies.php import --fill-null
php bin/npc-biographies.php import --fill-null --apply [--only=hulda,lydia]
```

`verify` checks the identity map without a database. `import` is a dry run that
prints one JSON line per registered row, and a summary. Only
`--fill-null --apply` writes, in one transaction. Rules
(`NpcBiographyImport`):

- **Exact matches** use the original plugin and local FormID for both
  placement and base. A later plugin can override either record without
  changing identity. A known placement with a missing or conflicting base
  stays blocked. A different reported race gives `imported_with_race_override`.
- **Name fallback** uses the registered canonical name only when no exact
  match wins. Lowercase letters, whitespace joined with underscores and
  straight apostrophes and hyphens match the default English catalog key.
  The verified catalog has one row per key. Translations are separate
  display text and never compete for a match. Multiple eligible actors
  for one name in a backfill give `ambiguous_name`.
- **Eligibility** excludes runtime references, missing bases, template
  actors, generic names, multiple named records and conflicting reviewed
  identities. A name needs a known race in the same family. Nord, Breton,
  Imperial, Redguard and Elder are human. High, Dark, Wood and Snow Elves
  share a family. Other races stay separate. Child and vampire variants
  follow their race. A family conflict gives `race_family_mismatch`.
- **Audit** records `imported_by_name` and any race difference in
  `core_npc_biography_import.match_report`. A name import never reserves
  the slot for a later exact actor. Registration logs skipped name matches.
  The dry run shows the proposed match and the command reports rejections.
- **Fields:** only NULL columns are filled, and each NPC is imported once
  (`core_npc_biography_import`), so a field cleared later, or rewound by a
  load, is never filled again. The columns are `core`, `npc_static_bio` (with
  `skills` as expertise), `personality`, `speechstyle`, `appearance`,
  `occupation`, `goals`, `relationships`, `oghma_knowledge_tags` and `voiceid`. `voiceid` is NULL in every shipped row,
  so the current catalog assigns no voices. Stock relationships stay in the
  legacy text field. Names and groups in the JSON cannot identify directed
  character pairs in a specific playthrough. An NPC's Custom text
  (`core_npc_custom`) is never read or written.
- **Map review** covers 767 placements. For the five pinned masters,
  use the unique named base without inherited traits and its single live
  placement. Use the base record's own race, including `ElderRace` for
  elderly humans. Keep original IDs even when later plugins override them.
  For these two dogs the donor text identifies a dog, and the race comes
  from the named base's RNAM linked to RACE. Each has one live ACHR whose
  NAME points to that NPC_ in the pinned masters. All IDs are local to
  Skyrim.esm. Unique is bit 0x20 of ACBS.

  | Name | NPC_ editor ID | Base | ACHR | Race editor ID | Unique |
  | --- | --- | --- | --- | --- | --- |
  | Barbas | DA03Barbas | 0001BFC5 | 00052535 | DA03BarbasDogRace | Yes |
  | Meeko | dunPOITundraMarshDog | 000D95E9 | 000D95EA | DogCompanionRace | No |

  Meeko's `review_exception` of `single_placement_without_unique_flag`
  documents an exact placement and base only. He has a template but does
  not inherit traits. Migration `Version20270123090000` caches both bindings
  and keeps Meeko ineligible for name fallback. Existing profiles require
  the explicit import above if they have never received a stock biography.
- **Unmapped rows** retain their original reason. Of the 526 without a
  reviewed placement, 84 have a reviewed `fallback_race` from a unique
  named base or the catalog's race tag. The rest cannot match by name.

### Importing a CSV

`--csv=<file>` imports the rows of a CSV in the original CHIM `bio_templates`
format (the donor's `data/example_bios_format.csv` at the pinned commit) in
place of the catalog. Everything else is the same: dry run first, the same
options, the same identity map, guard and ledger.

```
php bin/npc-biographies.php import --csv=bios.csv
php bin/npc-biographies.php import --csv=bios.csv --fill-null
php bin/npc-biographies.php import --csv=bios.csv --fill-null --apply [--only=hulda]
```

A small `bios.csv`:

```
npc_name,core,npc_static_bio,skills,personality,speechstyle,goals,voiceid
hulda,Owner of the Bannered Mare.,"Runs the inn in Whiterun.
Knows every regular by name.","Brewing, haggling.","Warm, shrewd.",Plain and friendly.,Keep the Bannered Mare full.,femalenord
lydia,Housecarl of Whiterun.,,,"Loyal, dry.",Blunt.,"* Protect the Thane
* Carry the Thane's burdens",
```

- **Format:** UTF-8 with or without a byte order mark, comma separated,
  RFC 4180 quoting (`""` inside quotes, values may span lines), CRLF or LF.
  The header names the columns in any order: `npc_name` and any of the donor's
  other fifteen, each once. Every row needs exactly the header's fields. A
  file over 4 MiB, 2000 rows or 20000 characters in a value, an unknown or
  repeated column, a misplaced or open quote, a wrong field count, or an
  empty or repeated `npc_name` rejects the whole file before the database is
  opened; nothing is written.
- **Identity:** `npc_name` is looked up in the identity map, exactly as for
  the catalog; display names are never compared and the CSV's `refid`
  identifies nothing. Rows the map does not map, including its `unmatched`
  rows, are reported as `unmapped` and never written.
- **Fields:** the same columns as the catalog import, read the same way (empty
  is no value; `skills` becomes expertise in the background). A one-line
  plain-text `goals` is one active goal; several goals must be `* text`
  bullets, and anything else is `unusual_catalog_value`. Goals are never
  marked complete. `oghma_knowledge_tags` fills only NULL values.
  `relationships`, `gender`, `race`,
  `refid` and `tts_filter_preset` are accepted and ignored (listed in
  `csv_ignored_columns`): voice filters stay with the NPC editor.
- **Once:** an NPC already imported, from the catalog or a CSV, is
  `already_imported` and never changed. A CSV row that fills at least one
  field uses up that NPC's one import, even if its other fields are empty or
  kept; a row that fills nothing is `nothing_to_fill` and is not recorded.
  The ledger records the SHA-256 of the CSV file as it was read
  (`csv_digest` in the summary), not the catalog's.
- Not supported: voice filter input (`tts_filter_preset` is ignored),
  uploading from the UI or HTTP, updating stored values, and NPCs that are
  not registered.

## Tests

On a private PostgreSQL 15 cluster, donor statements were replayed by line
number from the pinned blobs, and every step succeeded.

- Two donor replays, a file import, a literal parse without PostgreSQL and a
  rebuild from donor SQL text matched field for field (1293 × 16, 1158 × 6),
  NULL versus empty text included.
- Reads returned the expected digests. Reloads removed stale and extra rows.
  Same-named permanent tables were unchanged, and nothing persisted.
- A `LATIN1` client stopped at the guard, and a failed reload kept both
  tables. Digests held with `standard_conforming_strings = off`, CRLF and a
  single-string `pg_query` load. The upgrade path was replayed.

Not checked: other PostgreSQL versions.
