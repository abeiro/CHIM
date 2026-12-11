# Cookbook

Five recipes for common plugin types. Each one lists the parts it uses and the API version that
built them. Every part used here is built (chevo extension API 1.10.0). Code is short on purpose; see
[server-api.md](../server-api.md) for every method.

Start a new plugin with `php bin/extensions.php new <id>` and run it from your folder with `link`
([author-kit.md](../author-kit.md)).

| Recipe | Builds | Needs |
|---|---|---|
| [1. Prompt section from game state](prompt-section.md) | Papyrus sends state, NPCs see it in their prompt; static lore and biographies as files | built (every AI turn; content files API 1.8) |
| [2. A custom AI action with a Papyrus callback](custom-action.md) | NPCs pick an action that runs Papyrus | built (step 3; shared cooldown API 1.8.0) |
| [3. Own tables and a UI page](tables-and-page.md) | A migration, a route and a page | built (step 2; playthrough cleanup API 1.8.0) |
| [4. A scene plugin](scene-plugin.md) | Animation-framework style: events, busy mouth, overrides, unprompted claim, follow-up, fixed lines | built (step 3; `say`, `interrupt`, `withoutActions` API 1.8.0) |
| [5. Idle chatter or a quest-like plugin](idle-chatter.md) | A worker that decides with `llm()` and speaks with `startTurn` | built (steps 2 and 3; interval worker API 1.8.0) |

The full two-half sample is [examples/shrine-blessings](../examples/shrine-blessings/README.md).
