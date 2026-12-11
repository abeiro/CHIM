# Integrated shell browser evidence

This slice corrects the released shell findings from #109 on the integrated
port: tab-label font/sizing/wrapping, narrow navigation height, header emblem
size and real NPC card-to-detail navigation. It does not certify the full port.

The approved reference is the static donor Configuration hub reconstructed from
HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`. It was served unchanged
from the task artifact directory. The branch used real Slim/Twig and an isolated
migrated PostgreSQL database with the disposable `UI verification NPC` record.
A supported in-app browser became available; these checks are browser checks,
not the earlier VM/GET-only frontend fixture evidence.

## Corrections

- Label spans use the donor Futura/Arial stack. Group headings keep MagicCards.
  The hub's 15px base produces the donor's 12.3px label size at these widths.
- The header emblem is 50px instead of 44px. The wordmark and original assets
  are unchanged; the finding concerned the header, not NPC portrait art.
- Native child pages scroll inside the viewport-height hub, where donor child
  iframes scrolled. This keeps the strip at the same viewport width instead of
  losing 15px to the page scrollbar and wrapping differently at 390px.
- The existing-editor expander can shrink and scroll without pushing its links
  outside the viewport. A keyboard action focused its last Configuration link
  and its bounds stayed within the visible panel.

| Viewport width | Reference and branch navigation height | Header emblem |
| --- | --- | --- |
| 1440 | 109.234375px | 50px |
| 768 | 285.859375px | 50px |
| 390 | 411.859375px | 50px |

All 17 tab widths/heights, label font stacks and font sizes matched the
reference at all three widths. Browser geometry and screenshots showed no
clipped tabs or page-wide horizontal overflow. The reference also has a tall
390px strip; this patch matches it rather than claiming a new compact design.

## Real-record and keyboard checks

- Clicking the actual NPC card opened character_id 1; name, voice, Oghma tags
  and profile fields matched its real edit-API record (nulls rendered empty).
- Detail reload retained identity. Cancel, browser Back, empty search, clearing
  search and retaining a non-empty search through detail/Cancel passed.
- NPC card/detail navigation passed at root, `/chevo` and `/review/nested`.
- Keyboard menu open/Escape and skip-link activation passed; focus reached
  main-content. Card/detail access also worked at a 568x320 viewport.
- At 390px, Profiles and Global Settings rendered in scrollable child panes
  without page-wide overflow. These were read-only layout smoke checks.
- The real Events page opened a native scoped Event #51 dialog with its fixture
  payload; it fit the viewport and Escape closed it. No editor save or voice
  preview was clicked. Captured browser error logs were empty.

Local screenshots, metrics and proof JSON are under
`D:/build/chevo-web-shell-layout/browser`. Source/served CSS was byte-compared;
SHA-256 `b7d78abb22a40bc9efb5f4cd9798aba8e1781fca35412515a343b93987a1bbbb`.
The staged LF-normalized CSS is `065512f67d6cdace440f9c7b08e38c43cb0a1590cd5ee4dd60bcf4e6a5ebf4f6`;
the byte difference was verified to be CRLF versus LF only.
Reference/shell captures exist at 1440/768/390, plus real detail and event-dialog
captures. They are local artifacts, not claimed as public PR attachments.

## Limits

This closes the measured shell-layout findings and the scoped read-only real
NPC routing check. It does not close original NPC toolbar/modal/action parity,
settings writes/conflicts/imports, provider tests, all other page acceptance or
in-game behavior. Only the inspected child-page layouts/dialog were checked;
this is not browser certification of every ported form. No backend, memory,
gameplay or worker code changed. No production deployment or merge occurred.
