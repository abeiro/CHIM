# LLM connector menu

Donor: HerikaServer `47eaae92` (equal to `origin/unstable`),
`ui/core/llm_connectors.php` with `ui/js/dwemerdistro_connector.js` and
`ui/js/ploofy_connector.js`. Chevo base `b54f859` already had the desktop
connector port (`4caa774`). This slice changes only the LLM editor.

## Added

- OpenRouter **Model** and **Provider** lists (donor "OpenRouter model
  dropdown", model info box and "Providers dropdown"). They open when the
  user focuses or clicks the field while OpenRouter is the service and the
  endpoint or driver is OpenRouter's. They read
  `https://openrouter.ai/api/v1/models` and `/providers` once per page, without
  credentials or referrer. A failure is shown in the list and retried on the
  next open. Typing filters by ID or name; providers are narrowed to the
  model's vendor slug. Arrow keys, Enter and Escape work (ploofy_connector.js
  handling), with combobox/listbox roles only while OpenRouter owns the field.
  A choice only fills the field; Save sends it like any other edit.
- Donor service imagery for supported services, terms-of-service warning, and full-width numeric entries. The icon files are from the donor commit and covered by the existing HerikaServer MIT notice.
- A saved connector Test dialog. Opening the dialog reads readiness only. Run test sends one bounded chat request for the selected saved connector with a matching revision. A reply is reduced to a fixed outcome. Each dialog runs one test. Close and reopen to refresh and rerun it. The global test retains its own route-based contract.
- Donor decision-model note under Model, using the rule of
  `LLMWrapper::isDecisionOnly()`.
- DwemerDistro note gains the donor **Open LLM Studio** link (port 8081,
  `/Dwemer-Dashboard/lmstudio.php`, new tab).
- Slider number boxes carry the donor bounds; Top K and Max Tokens take whole
  numbers. Save refuses a changed out-of-range or non-numeric value, names the
  field and focuses it. The donor clamped Temperature silently instead.
- The Metadata JSON help says that `disable_streaming`, `remove_action_prompt`,
  `extra_parameters` and `extra_parameters_enabled` are kept but not applied.

## Deliberately not ported

- Provider autofill from the model slug and clearing Provider on every model
  edit: it would silently change OpenRouter provider routing.
- Choosing an API key by label when a service is picked: keys are always
  chosen by ID (see README).
- `New` creating a record at once with OpenRouter defaults and key #1: chevo
  keeps an unsaved draft until Create.

## Backend work needed (not done here)

- Groq and Ploofy model lists need a server route that reads the selected key
  server-side (donor `ui/cmd/action_groq_get_models.php`,
  `action_ploofy_get_models.php`).
- The LLM Studio loaded-model list needs a status route (donor
  `ui/api/dwemerdistro_llm.php`).
- Disable Streaming, Remove Action Prompt and YAML body parameters need driver
  support before the toggles can be offered.
- Google (`google_openaijson`) and Player2 (`player2json`) need drivers before
  their tiles can be offered; WSL IP / PC IP buttons need the network
  addresses the donor read from `conf_opts`.

## Evidence

Headless Edge over CDP against the live loopback page, read-only:
`D:/build/chevo-llm-donor/probe.mjs`. Worktree `connectors.js`,
`connectors.css` and `llm-model-catalog.js` were served in; the live LLM
schema and page shell were used; every connector, key, readiness and
assignment read was a 27-record fixture; writes were answered by stubs and
recorded; OpenRouter answers were fixtures behind a dead proxy. 38 checks
passed at 1440 and 390 px, including keyboard selection, a PATCH holding only
the changed model and provider, refused out-of-range saves and no stray
browser errors. Screenshots: `D:/build/chevo-llm-donor/browser/`.
A second Edge pass rendered the candidate with the actual PHP route and a
disposable PostgreSQL database. The matching 1440px donor and candidate list,
edit, model-picker, provider-picker and Test dialog screenshots are in the
LLM follow-up evidence bundle. The candidate also passed a 390px check.
Create, changed-field save, reload, clone, CSV export, import review and
cancel, delete cancel, and navigation away from a draft were exercised.
A 15-check HTTP probe covered the global list, dedicated ID-bound Test,
stale revisions and origin refusals. The successful Test contacted only a
loopback mock. No installed deployment or gameplay check.
