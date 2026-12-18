# Profile creation evidence

Profiles > New now matches the donor action: create a blank profile named
`New Profile`, then open it for editing. The request is a deliberate POST with
only the label. Existing prompts, slots, default flags, connectors and metadata
are not copied. The existing entity editor remains available.

New checks the current settings draft before creating anything. Duplicate
clicks and unknown-outcome retries are blocked. The editor freezes during
creation and waits for any existing save to finish. On confirmed success it opens
the saved profile under the current installation prefix; a saved-profile link
remains if automatic navigation fails. Drafts are discarded only after prior
confirmation and a confirmed create. Refused writes retain the current editor.

The shared Import/Clone creation dialog now prevents Cancel/Escape while a
request is pending, freezes controls, protects page unload during a request,
requires confirmation to close an unknown creation outcome and removes its
unload listener when closed. Unknown outcomes keep Create disabled. A malformed
success response is not reported as a completed profile creation. Current
profile/global transfer formats and field scope are unchanged.

Validation:
- The real isolated migrated API created and reloaded a blank profile with the
  exact label and null untouched fields. No provider/gameplay calls.
- Exact New callback VM checks covered unsaved-draft cancellation, blank POST,
  duplicate clicks, installation-prefix navigation, pending protection,
  unknown-outcome blocking and retry after a refused request.
- Exact transfer callback VM checks covered pending Cancel/Escape/unload,
  unknown-outcome close confirmation/no retry, success close and listener removal.
- Existing settings binding regression checks passed.
- Twelve HTTP route/byte comparisons passed across root and two nested prefixes.
- JavaScript syntax and whitespace checks passed. No backend code changed and
  no new test files were committed.

The VM uses element doubles; it is not a browser or DOM test. Actual browser
navigation, file picker, native dialog behavior, keyboard access, screenshots
and responsive acceptance remain open. No deployment or full-parity claim.

This creation slice originally omitted Profile Delete. The later user-selected
atomic reference/default guard and dedicated confirmation are implemented in
#121–122; see [deletion evidence](profile-delete.md). Direct SQL still has SET NULL
semantics. Recreating a profile cannot restore its identity or assignments;
the port does not promise the Assignment rules dialog's simpler recreate recovery here.
Preset persistence and donor-provider tests also remain separate gaps.
