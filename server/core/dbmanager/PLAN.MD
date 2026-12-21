# Database Manager and Entities

## ORM and database access

CHIM Evolution will use **Doctrine ORM** for database mapping and persistence, with **Doctrine Migrations** for versioned database schema changes.

All database access must go through the shared Doctrine EntityManager configured by
`core/dbmanager`. Avoid opening database connections throughout the application
or building a second, custom ORM abstraction over Doctrine.

Entity-specific DAO bridge classes are responsible for repository operations.
They receive the shared EntityManager once during application setup and expose
focused persistence methods to application-facing entity classes.

## Entity design

Use a two-layer entity and DAO design where supported cleanly by Doctrine:

1. **Mapped ORM classes** declare properties corresponding to database columns and shared persistence-related behavior.
2. **Business entity classes** extend those mapped classes and remain free of EntityManager dependencies.
3. **DAO bridge classes** under `core/dbmanager/dao` handle Doctrine repositories and expose focused persistence operations to the business classes.

For example, an `AbstractNpc` class could map fields such as `name`,
`character_id`, and `biography`. An `Npc` class could extend it with methods
such as copying from a template, renaming while preserving history, or
retrieving NPC-specific event information. An `NpcDAO` class would handle
Doctrine repository operations for the entity.

### Table naming and entity ownership

The `core_` prefix identifies tables using this mapped Abstract entity,
business entity and DAO approach. It is not a generic prefix for every table
belonging to CHIM. A specialized table deliberately outside this approach must
use another appropriate name and document its owner and access path. Do not
replace `core_` with `chim_` or remove it as cosmetic cleanup.

New `core_` tables must have a Doctrine mapping under `core/entities/base`,
an application-facing entity under `core/entities/system`, and persistence
owned by `core/dbmanager`. Validate unusual identifiers and column types before
implementation. Do not build a second ORM to accommodate them.

This does not prohibit parameterized Doctrine DBAL queries inside DAOs.
Atomic updates, locks and append-only checkpoint operations must retain their
transaction semantics. A mapping must not turn internal checkpoint or proof
records into generic editable API resources or introduce competing ORM writes.

Migration metadata, temporary tables and retained historical archive tables
are not new domain entities. Preserve their established names and data; do not
rename or remap them merely to satisfy this rule.

This is the approved target architecture, not a claim that every existing
table already complies. Existing exceptions and their data-preserving alignment
plan are tracked in [CORE-ENTITY-ALIGNMENT.md](CORE-ENTITY-ALIGNMENT.md).

The current implementation uses this pattern for:

- `core/entities/base/AbstractServer.php`
- `core/entities/system/Server.php`
- `core/dbmanager/dao/ServerDAO.php`
- `core/entities/base/AbstractApiBadge.php`
- `core/entities/system/ApiBadge.php`
- `core/dbmanager/dao/ApiBadgeDAO.php`
- `core/entities/base/AbstractGameFile.php`
- `core/entities/base/AbstractTtsConnector.php`
- `core/entities/base/AbstractLlmConnector.php`
- `core/entities/base/AbstractIttConnector.php`
- `core/entities/base/AbstractProfile.php`
- `core/entities/base/AbstractNpc.php`
- `core/entities/base/AbstractNpcActor.php`
- `core/entities/base/AbstractQueuedMessage.php` (outbound message queue, see `managers/MessageHandler/PLAN.md`)
- `core/entities/base/AbstractDialogueRequest.php` (player lines from the DLL, see `api/v1/dialogue/PLAN.md`)
- `core/entities/base/AbstractPlugin.php` (installed server plugins, see `managers/PluginManager/README.md`)
- `core/entities/base/AbstractBook.php` (books the player reads, see `managers/BookManager/README.md`)
- `core/entities/base/AbstractGestureVariant.php` (global vanilla gesture catalog, read-only DAO, see `core/entities/GESTURE_CATALOG.md`)
- `core/entities/base/AbstractRelationship{Checkpoint,Session,OutputProof,Batch}.php`
  and `AbstractNarrator{Definition,Transcript,Checkpoint,Generation}.php`:
  read-only mappings (`readOnly: true`, scalar columns, no associations).
  Their DAOs keep every write in DBAL; see `CORE-ENTITY-ALIGNMENT.md`.

The corresponding application-facing classes are in
`core/entities/system`, and their Doctrine repository bridges are in
`core/dbmanager/dao`. The NPC actor uses the composite key
`(character_id, baseid, plugin)` so multiple actors can represent the same
character while remaining distinct by base record and plugin.

The DAO classes use the `Chim\Core\DbManager\Dao` namespace. Most are
singleton-backed, so the EntityManager is provided once per process. A DAO
that participates in an existing transaction may receive the shared Doctrine
connection instead; callers still remain inside the entity/database layers.
Application code uses methods on the business entity class, while the DAO
performs the underlying repository calls.

## Setup

`Chim\Core\DbManager\Database` is the only place that creates the
EntityManager and configures the DAOs. Every entry point (API scripts, workers,
command-line tools) starts with:

```php
require __DIR__ . '/vendor/autoload.php';

Database::boot();
```

`boot()` reads `config/config.inc.php`, creates the EntityManager, and
configures every DAO listed in `Database::DAOS`; calling it again does nothing.
Tests use `Database::bootWith($entityManager)` with an in-memory database.
Tools that need Doctrine itself, such as migrations, use
`Database::getEntityManager()`.

Column types beyond Doctrine's own live in `core/dbmanager/Types` and are
listed in `Database::TYPES`. `PreciseDateTimeType` (`datetimetz_precise`)
keeps microseconds, which Doctrine's date types drop. Tests that build their
own schema call `Database::registerTypes()` before creating tables.

Code outside `core/entities` and `core/dbmanager` never calls a DAO directly
and never refers to the mapped `Abstract*` classes. System classes stay free of
ORM attributes; their lookup methods return instances of the system class
itself, copied from the loaded entity by the `CopiesMappedEntity` trait.
These copies are not tracked by Doctrine, so a future save method must write
its changes through the DAO.
A new DAO is registered by adding it to `Database::DAOS`.

The goal is a straightforward developer experience: retrieve an entity, work
with its properties and domain methods, then persist changes through Doctrine.

## PostgreSQL types

The database model must support:

- `JSON` and `JSONB`
- `vector` through PostgreSQL's `pgvector` plugin where required
- `tsvector` for PostgreSQL full-text search

Validate the required Doctrine DBAL mappings and configuration before relying on these types. The prototype should verify reading and writing values and generating migrations without losing the intended types, vector dimensions, or relevant indexes.

## Schema changes

The release database starts at `Version00000000000001`. Its SQL files in
`schema/` are ordered by dependency. A line containing `-- next` separates
statements so function bodies can contain semicolons. The application runner
`php bin/migrate.php` prepares both schema and content. Follow the
[release procedure](../../SERVER-RELEASES.md#database-changes-after-release)
for all later changes.

## Initial validation

- Configure Doctrine through `core/dbmanager`.
- Prototype the mapped-base-class and business-class inheritance pattern.
- Test `JSON`, `JSONB`, `vector`, and `tsvector` mappings and migration behavior.
