# Master Menu Browser shortcut

Browser opens the existing local character editor at `/characters` on an
explicit menu action. Configure only the editor BASE in the source example's
existing `[Connection]` section:

```ini
EditorUrl=http://127.0.0.1:18082
```

The example port is not a detected/default port. Empty or unset disables Browser.
No editor address is inferred from WebSocket/API URLs. This batch does not edit
installed configuration, start the editor or add a server endpoint.

Accepted bases use HTTP and a host name or IPv4 address made of lower-case
letters, digits, `.` and `-` (for example `172.16.1.111` for a separate server
PC), or exactly `[::1]` or `[0:0:0:0:0:0:0:1]`. The scheme and host are compared
in lower case; localhost becomes 127.0.0.1 without DNS, expanded IPv6 becomes
[::1], and explicit port 80 is omitted. Optional port is plain decimal 1–65535
without leading zeros. An optional path such as `/ChimServer/editor` keeps its
case; segments use only letters, digits and `. _ ~ -`, and are never empty, `.`
or `..`. A trailing slash is dropped. No credentials, query, fragment, escapes,
whitespace/control characters or custom scheme. Other IPv6 addresses are
unsupported. The address comes only from the local INI, never from the server or
the page.

```ini
EditorUrl=http://172.16.1.111/ChimServer/editor
```
Normal outer INI value whitespace is trimmed by the existing config reader;
the destination parser itself rejects whitespace. Native appends `/characters`.

JavaScript sends only `{action:"open_browser",session:N}`. It never supplies a
URL. Native checks the current menu session, context/load and game/menu readiness
before submitting a canonical immutable URL and correlation to BrowserShortcut.
The public snapshot contains only a bounded state/reason, never the URL. Config
and opener logs do not print raw addresses, including malformed credentials.

One feature thread owns one active OS invocation and one bounded waiting slot.
At most one explicit attempt is accepted per menu session. While Windows is busy,
reopened sessions stay busy and cannot accumulate requests. Close/load/context
invalidation discards queued, not-yet-dispatched work and old results. The
dispatch cut-off is the worker's locked active claim; cancellation after that
point cannot recall the OS operation, even if Windows has not yet returned.
Final result affects the menu only for its current session/generation/context.
An old cancelled completion may clear global busy state without publishing its
old success/failure. No automatic retry; reopen permits another explicit attempt
once the global slot is free. Existing menu focus/navigation stays owned by the
menu; no off-thread game/Prisma objects or focus manipulation is performed.

The injected OS adapter initializes COM on its dedicated thread and calls
`ShellExecuteExW` with fixed `open` verb and canonical URL, no command interpreter,
parameters, environment expansion or process wait/handle. It uses NOASYNC because
that dedicated thread has no Windows message loop, and FLAG_NO_UI for shell
error dialogs. The call may block indefinitely inside Windows. This is a bound
on invocation/queue count, NOT a wall-clock timeout. A successful handoff proves
neither page availability nor sign-in; failure does not diagnose editor health.
See the [Microsoft SHELLEXECUTEINFO reference](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shellexecuteinfow).

Ownership follows the existing plugin policy: MasterMenu and BrowserShortcut are
allocated once and kept until process exit. The notifier only marks atomic
recovery state and queues the established game-thread task. The worker's mutable
slots are mutex-protected; it holds no locks while calling Windows or notifying.
No destructor/join runs under the DLL loader lock or a game callback. Windows
ends this process-lifetime thread at process exit; a still-running external
browser is not owned/closed. There is no supported hot unload. Standalone/test
`stop()` cancels queued work and joins; it honestly waits for an active opener
and has no guaranteed bound. No forced thread termination is used.

Validation uses compiled config/parser/menu/dispatcher probes with injected
success, failure and blocking/releasing openers, plus synthetic exact-source
browser previews and Release build. No real editor/browser launch was performed
on controller or laptop. OS association behavior, real game focus restoration,
controller/VR and actual editor navigation/authentication remain unverified.
The menu preview checks do not qualify native input or gameplay. Logs View is a
separate unimplemented parity requirement. S73 audience-sharing policy remains
unselected; this feature enables no conversation/candidate/learning permission.
