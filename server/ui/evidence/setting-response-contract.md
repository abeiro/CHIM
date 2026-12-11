# Scalar setting acknowledgments

Profile-setting saves previously treated a missing returned setting as success:
assigning an absent row left the old local revision in place while clearing the
draft. Global saves could adopt a different key or a missing value.

Before updating local state, the editor now requires the requested effective key,
an explicit value, the supported source, and the requested override presence and
value. Profile replies must contain exactly one matching row, a valid override,
and a native SHA-256 revision. An active profile override must identify the
selected profile; its effective value must match the submitted value. Inheritance
must resolve to a global or default source. Invalid acknowledgments use the
existing unknown-outcome path, retaining drafts and blocking automatic retry.

The backend contract is unchanged. Inherited profile replies have no owner ID,
so this check cannot establish owner identity for those responses. It validates
their setting state and revision, without claiming stronger binding.

Validation used full current UI modules with simulated DOM/API responses:

- Eight profile-setting groups: missing/duplicate rows, wrong key, missing value,
  missing revision, wrong owner, wrong override value, and valid save.
- Four global faults: wrong key, missing value, wrong scope, and wrong value.
- Four existing Global Settings memory groups and eight profile-identity groups.
- Five reset/refusal groups: profile inheritance from global/default, global reset
  to default, and editable retained profile drafts after 400/409 responses.
  Successful resets update displayed effective values and unchanged resubmission
  sends no write; refusals permit a deliberate retry.
- JavaScript syntax and diff checks.

External probes are in the task's `chevo-web-setting-response-contract` artifact
directory. No repository test harness was added. Browser acceptance, independent
UI review and native writes remain open.
No merge or deployment is included.
