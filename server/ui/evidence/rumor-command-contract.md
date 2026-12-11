# Authored rumor command contract

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This adds a focused trace for `ui/cmd/action_create_rumor.php` and
`ui/cmd/rumor_service.php`, following their Background Life API caller. The
focused command traces now cover 21 distinct inventory files out of 41.

The create wrapper accepts POST (plus OPTIONS), opens the fixed legacy database
connection and passes authored hold/type/content/lifetime fields to the shared
service. It does not ask a model to generate rumor text. The service validates
against eleven named geography choices, trims text, defaults an empty type to
General, and defaults blank lifetime to seven days. Lifetime must be digit-only
and positive; no explicit small upper bound or content-length cap is imposed.

Creation reads the maximum legacy event game timestamp and refuses a missing or
nonpositive clock. It then inserts the authored fields with that timestamp and
current wall-clock milliseconds. Shared update/delete helpers use parameterized
queries and check affected rows. Update replaces authored fields/lifetime while
retaining the original creation game timestamp; it does not renew the clock.
These helpers have no revision witness or playthrough identity argument.

The Background Life API uses its own database mutation path while reusing the
validation helper. Its current/outdated projection compares creation game time
plus lifetime against the latest event clock, using a strict greater-than test.
Expiry is a read classification, not demonstrated physical deletion. Updating
lifetime therefore changes the cutoff relative to original creation time.

## Bounded validation

Four pure/extracted PHP groups passed:

- Whitespace trimming, General type and seven-day defaults.
- Case-mismatched geography, empty content, zero and decimal lifetime rejection.
- Acceptance of a 100,000-character fixture and 999,999-day positive lifetime.
- Strict expiry: equality is outdated; moving the supplied clock backward can
  make an entry current again.

These do not execute database queries or prove the downstream gameplay consumer.
External `chevo-web-rumor-command-contract` retains three pinned source hashes
and `pure-results.json`. No configured database connection, credentials, runtime
records, provider or game operation was used.

## Native owner prerequisite

Current `RumorManager::rumorsFor()` explicitly returns none until storage exists.
It is not an authored store, a truthful empty current/outdated catalog or an
expiry policy. The existing Background Life owner-plan decision remains pending;
see `background-life-contract.md`. It must cover exact playthrough/geography
identity, clock source and rewind semantics, bounded authored data, revisions,
deletion/recovery and the real prompt consumer. No placeholder CRUD or automatic
gossip generation is added by this trace.

Independent review, browser acceptance and real native persistence/consumption
remain open. Documentation only; no merge or deployment.
