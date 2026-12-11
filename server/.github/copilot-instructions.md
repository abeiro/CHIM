# CHIM Evolution Repository Guidelines

## Architecture

- `index.php` is the web front controller; `/api/v1` requests are dispatched by `api/index.php`.
- `core/dbmanager/Database.php` is the only place that creates the shared Doctrine `EntityManager` and configures DAOs. Application code works through business entities in `core/entities/system/`; mapped base entities live in `core/entities/base/`, and repository bridges live in `core/dbmanager/dao/`. Register new DAOs in `Database::DAOS`. Use Doctrine Migrations under `core/dbmanager/migrations` for schema changes.
- `drivers/llm/` and `drivers/tts/` isolate provider implementations behind driver interfaces and wrappers. The wrappers select drivers from connector configuration and accept transport interfaces for tests. Preserve the streaming lifecycle (`open`, `process`, `close`) where applicable; do not add provider-specific logic to shared API or entity code.
- `bin/notify-server.php` is a separate long-running process providing the WebSocket listener and internal HTTP notification endpoint. The application is designed for local deployment and may be served beneath a path such as `/chevo/`; do not assume it is hosted at the web root.

## Build, test, and lint

- Install PHP dependencies with `composer install`.
- Run the full PHPUnit suite with `vendor/bin/phpunit`.
- Run one suite with `vendor/bin/phpunit --testsuite llm` or `vendor/bin/phpunit --testsuite tts`.
- Run a single test file with `vendor/bin/phpunit tests/Llm/LLMWrapperTest.php`; narrow further with `--filter testMethodName`.
- No separate build or configured lint command is defined in `composer.json`. Check PHP syntax for a changed file with `php -l path/to/file.php`.
- PHPUnit is configured by `phpunit.xml`; tests use in-memory SQLite and fake HTTP transports so they do not call live AI providers.

## Code conventions

- Follow `coding-standards.txt`: PSR-12 formatting, four spaces, explicit visibility, PascalCase classes, camelCase methods/variables, and UPPER_SNAKE_CASE constants.
- New PHP files use `declare(strict_types=1);`, appropriate `Chevo\...` namespaces and Composer PSR-4 locations, and practical parameter/return types.
- Source files begin with a brief purpose comment, and every method has at least one intent-focused comment line, as required by `coding-standards.txt`.
- Keep persistence centralized through `Database` and its configured DAOs; do not create independent database connections or call DAOs directly from outside `core/entities` and `core/dbmanager`.
- Log through `Chevo\Lib\Logger` with a stable classifier. Levels: ERROR (something failed), WARN (degraded but handled), INFO (once per meaningful operation such as a save, load or registration), DEBUG (per message, per call, per tick or per item). Logger redacts credentials, caps each message at 4 KB and appends the game request ID; the level comes from `CHEVO_LOG_LEVEL` or `log_level` in `config/config.inc.php`.
- Name the log classifier after the class or the API area that logs (`ResolvedGesture`, `DialogueApi` only in `api/v1/dialogue`); do not borrow another area's name.
- Never swallow an exception silently. When a failure is deliberately survived (optional read, best-effort write, fallback), call `Chevo\Lib\SoftFailure::log($classifier, '<what>', $exception)`: failed game calls go to DEBUG, anything else to WARN. Uncaught API exceptions are logged by `Chevo\Lib\UncaughtErrors`.
- Keep provider-specific behavior in its driver. Treat configuration errors explicitly; wrappers do not silently fall back when a driver or connector is invalid.

For local setup, PostgreSQL, Apache, and notification-server configuration, see `install.txt`. For project direction and persistence details, see `PLAN.md` and `core/dbmanager/PLAN.MD`.
