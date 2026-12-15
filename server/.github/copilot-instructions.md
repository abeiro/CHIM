# CHIM Evolution Repository Guidelines

## Architecture

- `index.php` is the web front controller; `/api/v1` requests are dispatched by `api/index.php`.
- `core/dbmanager/Database.php` is the only place that creates the shared Doctrine `EntityManager` and configures DAOs. Application code works through business entities in `core/entities/system/`; mapped base entities live in `core/entities/base/`, and repository bridges live in `core/dbmanager/dao/`. Register new DAOs in `Database::DAOS`. Use Doctrine Migrations under `core/dbmanager/migrations` for schema changes.
- `drivers/llm/` and `drivers/tts/` isolate provider implementations behind driver interfaces and wrappers. The wrappers select drivers from connector configuration and accept transport interfaces for tests. Preserve the streaming lifecycle (`open`, `process`, `close`) where applicable; do not add provider-specific logic to shared API or entity code.
- `bin/notify-server.php` is a separate long-running process providing the WebSocket listener and internal HTTP notification endpoint. The application may be served beneath a path such as `/chim/`; do not assume it is hosted at the web root. It must also work when the browser and the game are on another machine than the server (see below).

## Multi-machine setups: never limit a feature to this machine

CHIM must work when the game PC and the CHIM server are different machines (a second PC, a VM, WSL
reached by its LAN address). Every UI page and every route behind it must answer a browser on any
machine that can reach the server.

- Do not gate a feature on a loopback peer address, a `localhost`/`127.0.0.1`/`[::1]` Host header,
  the absence of proxy headers, or "a browser on the computer running CHIM". Do not add UI text
  such as "Only on this machine" or "localhost only".
- `Chim\Lib\LocalAccess::allows()` always returns true on purpose. Do not restore an address check
  in it or in a new helper, and do not strip `REMOTE_USER`/`AUTH_TYPE` to make a route "strictly
  local". Such checks were removed on 2026-12-15 because they broke diaries, TTS Studio, previews,
  editors and maps in two-machine setups.
- Cross-site protection stays: keep `SameOriginRequest` and the `X-Chim-Request` markers. They work
  from any address.
- Whoever wants to keep a server off a network protects it in the web server (bind address,
  firewall, login), not in CHIM code.
- The only loopback-only hops allowed are server-internal ones between processes on the server
  itself (PHP to notify-server's internal listener), never one a browser or the game makes.

## Build, test, and lint

- Install PHP dependencies with `composer install`.
- Run the full PHPUnit suite with `vendor/bin/phpunit`.
- Run one suite with `vendor/bin/phpunit --testsuite llm` or `vendor/bin/phpunit --testsuite tts`.
- Run a single test file with `vendor/bin/phpunit tests/Llm/LLMWrapperTest.php`; narrow further with `--filter testMethodName`.
- No separate build or configured lint command is defined in `composer.json`. Check PHP syntax for a changed file with `php -l path/to/file.php`.
- PHPUnit is configured by `phpunit.xml`; tests use in-memory SQLite and fake HTTP transports so they do not call live AI providers.

## Code conventions

- Follow `coding-standards.txt`: PSR-12 formatting, four spaces, explicit visibility, PascalCase classes, camelCase methods/variables, and UPPER_SNAKE_CASE constants.
- New PHP files use `declare(strict_types=1);`, appropriate `Chim\...` namespaces and Composer PSR-4 locations, and practical parameter/return types.
- Source files begin with a brief purpose comment, and every method has at least one intent-focused comment line, as required by `coding-standards.txt`.
- Keep persistence centralized through `Database` and its configured DAOs; do not create independent database connections or call DAOs directly from outside `core/entities` and `core/dbmanager`.
- Log through `Chim\Lib\Logger` with a stable classifier. Levels: ERROR (something failed), WARN (degraded but handled), INFO (once per meaningful operation such as a save, load or registration), DEBUG (per message, per call, per tick or per item). Logger redacts credentials, caps each message at 4 KB and appends the game request ID; the level comes from `CHIM_LOG_LEVEL` or `log_level` in `config/config.inc.php`.
- Name the log classifier after the class or the API area that logs (`ResolvedGesture`, `DialogueApi` only in `api/v1/dialogue`); do not borrow another area's name.
- Never swallow an exception silently. When a failure is deliberately survived (optional read, best-effort write, fallback), call `Chim\Lib\SoftFailure::log($classifier, '<what>', $exception)`: failed game calls go to DEBUG, anything else to WARN. Uncaught API exceptions are logged by `Chim\Lib\UncaughtErrors`.
- Keep provider-specific behavior in its driver. Treat configuration errors explicitly; wrappers do not silently fall back when a driver or connector is invalid.

For local setup, PostgreSQL, Apache, and notification-server configuration, see `install.txt`. For project direction and persistence details, see `PLAN.md` and `core/dbmanager/PLAN.MD`.
