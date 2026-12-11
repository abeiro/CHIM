# 3. Own tables and a UI page

Goal: keep a journal of every location the player visits and show it on a page.

| Part | Status |
|---|---|
| Migrations, `database()`, routes, `game.event.recorded`, `save.loaded` | built |
| `pages`, `page()`, served `assets/` | built (API 1.5, step 2) |
| Own HTML and PHP instead of Twig (`web`, page `url`) | built (API 1.9.0), see [ui-pages.md](../ui-pages.md#custom-web-pages) |
| Any SQL in migrations (views, functions) | built (API 1.5, step 2) |
| `playthrough.deleted`, `playthrough.copied` | built (API 1.8.0) |

## Files

```text
travel-journal/
  extension.json
  src/TravelJournalExtension.php
  migrations/0001_create_visits.sql
  migrations/0001_create_visits.down.sql
  ui/journal.twig
  assets/journal.js
```

## Manifest

```json
{
  "id": "travel-journal",
  "name": "Travel Journal",
  "version": "1.0.0",
  "api": "^1.9.2",
  "entry": "TravelJournal\\TravelJournalExtension",
  "autoload": {"psr-4": {"TravelJournal\\": "src/"}},
  "hooks": ["game.event.recorded", "save.loaded"],
  "provides": {"routes": ["GET visits"]},
  "permissions": ["storage.tables", "http.routes"],
  "pages": [{"id": "journal", "title": "Travel Journal", "template": "journal.twig", "icon": "🗺️"}]
}
```

## Migration

```sql
-- migrations/0001_create_visits.sql
CREATE TABLE ext_travel_journal_visits (
    id BIGSERIAL PRIMARY KEY,
    playthrough_id TEXT NOT NULL,
    gamets BIGINT NOT NULL,
    place TEXT NOT NULL
);
CREATE INDEX ext_travel_journal_visits_pt ON ext_travel_journal_visits (playthrough_id, gamets);
```

```sql
-- migrations/0001_create_visits.down.sql
DROP TABLE IF EXISTS ext_travel_journal_visits;
```

## PHP

```php
public function register(ExtensionRegistrar $registrar): void
{
    $context = $registrar->context();
    $table = static fn (): string => $context->database()->table('visits');

    $registrar->on('game.event.recorded', static function (GameEventRecordedEvent $event) use ($context, $table): void {
        if ($event->eventType === 'location' && ($event->payload['name'] ?? '') !== '') {
            $context->database()->execute(
                'INSERT INTO ' . $table() . ' (playthrough_id, gamets, place) VALUES (?, ?, ?)',
                [$event->playthroughId, $event->gamets, $event->payload['name']],
            );
        }
    });

    // A loaded save makes later visits untrue.
    $registrar->on('save.loaded', static function (SaveEvent $save) use ($context, $table): void {
        $context->database()->execute('DELETE FROM ' . $table() . ' WHERE playthrough_id = ? AND gamets > ?', [$save->playthroughId, $save->gamets]);
    });

    $registrar->route('GET', 'visits', static function (ExtensionRoute $route) use ($context, $table): ApiResponse {
        $rows = $context->database()->fetchAll('SELECT place, gamets FROM ' . $table() . ' ORDER BY gamets DESC LIMIT 100');

        return new ApiResponse(200, ['visits' => $rows]);
    });
}
```

## Page

```twig
{# ui/journal.twig #}
{% extends "herika-shell.twig" %}
{% block title %}Travel Journal{% endblock %}
{% block content %}
  <h1>Travel Journal</h1>
  <ol id="visits" data-api="{{ api_base }}visits"></ol>
{% endblock %}
{% block scripts %}<script type="module" src="{{ assets_base }}journal.js"></script>{% endblock %}
```

```js
// assets/journal.js
const list = document.getElementById('visits');
const response = await fetch(list.dataset.api);
const {visits} = await response.json();
list.replaceChildren(...visits.map((visit) => Object.assign(document.createElement('li'), {textContent: visit.place})));
```

## Notes

- **Open** on the plugin's Server Plugins card shows the page once the extension is enabled.
- Use `$database->table('visits')`, not a hard-coded name, so the prefix is always right.
- Uninstall on Server Plugins with "also delete its data" drops every `ext_travel_journal_*` table after the
  `.down.sql` files run.
- Remove a deleted save's rows (API 1.8.0): declare `playthrough.deleted` and delete
  `WHERE playthrough_id = ?` with `$event->playthroughId`.
- Playthrough copies hold core's NPC data only. To keep your rows with a copy, declare
  `playthrough.copied` and store a snapshot under `$event->copyId` when `operation` is `created`;
  put it back when it is `restored`.
