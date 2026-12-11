# 5. Idle chatter or a quest-like plugin

Goal: a "promises" plugin. When an NPC promises the player something, a worker remembers it. Later,
in a quiet moment, the NPC brings it up, and the server checks with an LLM whether the promise was
kept.

| Part | Status |
|---|---|
| `dialogue.reply.completed`, workers, `database()` | built |
| `llm()->chat()`, `llm_connector` setting picker, `core()` helpers | built (API 1.5, step 2) |
| `dialogue.unprompted.decide`, `game()->startTurn()`, `game()->notify()` | built (API 1.6, step 3) |
| Worker `interval_seconds`, `wakeWorker()` | built (API 1.8.0) |
| No `permissions` needed | built (API 1.10.0). For an older server, add `"permissions": ["storage.tables", "llm.call"]`. |

## Manifest (parts)

```json
"hooks": ["dialogue.reply.completed", "dialogue.unprompted.decide", "save.loaded"],
"provides": {"workers": ["promise-checker"]},
"settings": {
  "judge_connector": {"type": "llm_connector", "default": 0, "label": "Model that judges promises"}
}
```

## 1. Notice promises (deferred, never slows the game)

```php
$registrar->on('dialogue.reply.completed', static function (DialogueReplyCompletedEvent $reply) use ($context): void {
    if ($reply->npcCharacterId === null || !preg_match('/\bI (promise|swear|will)\b/i', $reply->text)) {
        return;
    }
    $answer = $context->llm()->chat([
        ['role' => 'system', 'content' => 'Reply with JSON {"promise": string|null}: the promise this line makes to the player, or null.'],
        ['role' => 'user', 'content' => $reply->text],
    ], 'judge_connector', ['json' => true, 'max_tokens' => 120]);
    $promise = json_decode($answer, true)['promise'] ?? null;
    if (is_string($promise) && $promise !== '') {
        $context->database()->execute(
            'INSERT INTO ' . $context->database()->table('promises') . ' (playthrough_id, character_id, gamets, promise, state) VALUES (?, ?, ?, ?, ?)',
            [$reply->playthroughId, $reply->npcCharacterId, $reply->gamets, $promise, 'open'],
        );
    }
});
```

## 2. Bring it up in a quiet moment

```php
$registrar->filter('dialogue.unprompted.decide', static function (UnpromptedDecisionPayload $decision) use ($context): UnpromptedDecisionPayload {
    if ($decision->kind !== 'idle' || $decision->claimed()) {
        return $decision;
    }
    $open = $context->database()->fetchOne(
        'SELECT character_id, promise FROM ' . $context->database()->table('promises')
            . ' WHERE state = ? ORDER BY gamets LIMIT 1',
        ['open'],
    );
    $candidates = array_column($decision->candidates, 'characterId');
    if ($open === null || !in_array((int) $open['character_id'], $candidates, true)) {
        return $decision;
    }

    return $decision->claim((int) $open['character_id'], "Remind the player, in your own words, that you promised: {$open['promise']}", 30);
});
```

The claim replaces core's idle line with a full turn by that NPC. It only happens in moments core
already chose as quiet.

## 3. A worker that judges promises

```php
final class PromiseChecker implements WorkerInterface
{
    public function __construct(private readonly ExtensionContext $context) {}

    public function name(): string { return 'promise-checker'; }
    public function description(): string { return 'Checks open promises against recent events.'; }

    public function pendingUnits(): int
    {
        return (int) ($this->context->database()->fetchOne('SELECT count(*) AS n FROM ' . $this->context->database()->table('promises') . " WHERE state = 'open'")['n'] ?? 0);
    }

    public function run(WorkerLimits $limits): WorkerReport
    {
        $events = $this->context->core()->events()->recent(['npc.action', 'location'], 30);
        // ...ask llm()->chat() whether each open promise was kept, update its state, and:
        // $this->context->game()->notify('A promise was kept.');
        // $this->context->game()->startTurn($characterId, 'Tell the player you kept your word.');
        return (new WorkerReport($this->name()))->finish($this->pendingUnits());
    }
}
```

- Register it with `$registrar->worker(new PromiseChecker($context))` and list it in
  `provides.workers`.
- The supervisor starts it right after install.
- Run it every 10 minutes, whatever it found last time (API 1.8.0):
  `"workers": {"promise-checker": {"interval_seconds": 600}}`, with `api` `^1.8`.
- When a new promise is stored, run it soon: `$context->wakeWorker('promise-checker')`.
- `startTurn` throws `GameNotConnectedException` when no game is connected; catch it and try on the
  next run.

## Quest-like variant

Replace "promise" with a task the plugin invents: a worker writes a task with `llm()`, stores it in
its table, tells the player with `game()->notify()`, and checks progress against
`core()->events()->recent()`. Use `saveStore()` for the task stage, so loading a save
rewinds it.
