# Profile response identity

Profile reads must identify the requested profile before mounting its editor or
transfer controls. Core and connector saves must acknowledge that same profile
and every submitted stored field before updating the local saved record or
conditional-write witness. Global Settings' default-profile slots use the same
check. A malformed successful acknowledgment follows the existing unknown-outcome
path: keep the draft, block automatic retry, and require a reload to inspect the
server outcome.

This prevents a returned ID from changing the record used by Export/Clone and
prevents an omitted connector field from silently removing the next write's
expected-value witness. Core fields still have no server revision contract.
The backend and its normalization rules are unchanged.

Validation: JavaScript syntax and diff checks; eight full-module simulated DOM/API
fault groups (wrong/missing IDs, missing/wrong core or connector values, retained
drafts, blocked retries, rejected initial identity); five existing inactive
connector groups and 21 existing profile-sidebar scenarios passed. The positive
core save still sends only changed fields. External evidence is in the task's
`chevo-web-profile-response-identity` artifact directory.

These are simulated DOM/API checks, not browser or native write proof. The
Global Settings default-slot call site is inspected but has no new dedicated
runtime probe here. No independent UI review, merge, deployment, or game test is
claimed. Scalar configuration acknowledgments remain a separate open check.
