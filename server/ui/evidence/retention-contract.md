# Playthrough retention administration boundary

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
`ui/js/playthrough_retention.js` is loaded by playthrough_manager.php and was
excluded by the original PHP/HTML scanner. Its API and producer are
`ui/api/playthrough_retention.php`, `lib/playthrough_retention.php` and
`service/processors/retention/entrypoint.php`.

## Donor actions and safety semantics

| Action | Pinned source behavior | Missing native contract |
| --- | --- | --- |
| State / last run | Returns saved policy, playthrough protection and last cleanup outcome; reports more work may remain. | A scoped administration projection with actual producer outcomes, not fabricated empty history or zero savings. |
| Save policy | Opt-in automatic/diagnostic/playthrough switches; diagnostic age/size, automatic-playthrough count and event-preview age. Policy lives outside saved playthroughs so game restore cannot re-enable an old policy. Saving alone deletes nothing. | An owned policy store and scheduler consumer, with restore/rewind semantics. Ordinary ConfigManager values do not create cleanup behavior. |
| Protect / remove protection | pin operates on chim_meta.playthrough_profiles and invalidates the session preview. Protected playthroughs cannot be deleted until unprotected. | Native playthroughs use UUID identities; donor profile_id here means a legacy playthrough record, not a CHIM 4 NPC profile. Needs real protection and timeline-owner enforcement. |
| Preview | Uses saved policy under repeatable-read/read-only isolation. Session token expires after five minutes; settings/protection changes invalidate it. Plan retains selected row versions and database/playthrough/policy identity. | A bounded, complete native plan with current identity/revision witnesses, expiry and exact table/record scope. A client confirmation dialog alone supplies none of these guarantees. |
| Run cleanup now | Requires confirmation and matching session token, consumes the token and revalidates plan identity/expiry. Transactionally removes allowlisted diagnostic rows and eligible automatic playthroughs. | Timeline-owner lock order, worker quiescence/reconciliation, conditional deletion, recovery and verified outcome. Raw entity DELETE loops or donor schema-drop helpers are not integration APIs. |
| Automatic cleanup | Hourly eligibility check registers maintenance only when automatic policy and a cleanup category are enabled. | An explicitly owned worker and schedule; no browser polling or hidden maintenance worker is added by this port. |
| Event age preview | Counts old events by recorded game time. The UI and API explicitly say retention never deletes events. | Preserve this read-only meaning. It must not become an event-deletion policy; authored event deletion is a separate unresolved contract. |

Diagnostic deletion is limited to donor log, audit_request and responselog.
Previews cap selection at 1000 diagnostic rows per table and three automatic
playthroughs per round. Active/default/protected playthroughs are excluded;
manual playthroughs are never automatically selected. Donor execution uses
statement/lock timeouts and its playthrough-operation lock. These are source
observations, not acceptance of that implementation or permission to reuse its
tables and locks in CHIM 4.

The donor promises reusable database space, not guaranteed filesystem shrink.
Do not equate estimated selected bytes, rows deleted, archive size and disk
space recovered. Archive/backup/restore workflows are separate from retention.

## Preserve the native timeline

Current native playthrough/save-point edit entities expose list/read only.
Game save/load uses PlaythroughDAO's timeline control row, revisions and
worker freshness rules. Its existing background editor is a separate guarded
subresource, not retention administration. No native policy, protection,
cleanup preview/run or retention worker contract was found in the inspected
source. Possible external extensions are not proof of donor compatibility.

The user was asked whether retention should remain blocked on its timeline
owner or also receive a separate storage/retention plan. No answer is assumed;
no owner message has been sent. A plan must settle ownership, UUID scope,
protected/active/pending data, producer dependencies, quiescence/lock order,
preview identity/expiry, policy persistence across restore, batch bounds,
recovery and unknown outcomes before controls can be built.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-retention-contract` in CHIM.
Six GET-only root/nested checks confirm read-only timeline edit operations and
absence of retention/backup/archive entities and the retention route. No
private values are retained. Donor browser, API, library and worker were
source-inspected only; no policy save, preview token, pin, cleanup, automatic
worker or database administration function was executed.

No product code, test/dependency, runtime setting, production deployment,
merge, browser/game acceptance, data replay or independent-review claim.
