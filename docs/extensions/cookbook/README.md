# Cookbook

Five recipes for common plugin types. Each one lists the parts it uses and whether they are built
or planned. Code is short on purpose; see [server-api.md](../server-api.md) for every method.

| Recipe | Builds | Needs |
|---|---|---|
| [1. Prompt section from game state](prompt-section.md) | Papyrus sends state, NPCs see it in their prompt | built today (player turns); every turn from step 2 |
| [2. A custom AI action with a Papyrus callback](custom-action.md) | NPCs pick an action that runs Papyrus | step 3 |
| [3. Own tables and a UI page](tables-and-page.md) | A migration, a route and a page | step 2 |
| [4. A scene plugin](scene-plugin.md) | OStim-style: events, busy mouth, overrides, unprompted claim, follow-up | step 3 |
| [5. Idle chatter or a quest-like plugin](idle-chatter.md) | A worker that decides with `llm()` and speaks with `startTurn` | steps 2 and 3 |

The full two-half sample is [examples/shrine-blessings](../examples/shrine-blessings/README.md).
