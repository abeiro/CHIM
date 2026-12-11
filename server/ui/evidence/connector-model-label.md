# Connector model labels

TTS metadata may hold a model form descriptor rather than a configured string.
The connector list previously converted that descriptor to an object label.
Display a metadata model only when it is a string; retain ordinary model-column
values and keep descriptors untouched for the existing provider controls.

Supported-browser checks on the isolated runtime:

- PocketTTS and audio.cpp descriptor-only rows displayed no object label.
- PocketTTS provider controls still showed the original model description.
- Ordinary LLM model-column names remained visible.
- A disposable TTS clone temporarily used the string `UI model <value>`.
  It displayed literally and created no element. Original metadata was restored
  and the final list showed no model string for that descriptor-only row.
- Browser error logs were empty. JavaScript syntax and diff checks passed.

Screenshots: `D:/build/chevo-web-connector-model-label/browser/`.
No provider calls, source connector writes, deployment or gameplay acceptance.
