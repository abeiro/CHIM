# Group conversations

With [Multichat](multi-conversation.md) enabled, choose up to six NPCs. A clear
address or a sustained approach can add a member. Returning actors get a new
joining number. Proximity alone gives no order authority. Changing exterior cells
within the same worldspace preserves eligible members. The full hearing range
controls exits. The following three-person and cell-reset rules describe the default mode.

By default the player can choose up to three nearby NPCs in the chat to talk to as a group. Typed and push-to-talk
lines then go to one of them, and only they take the follow-up turns of [Bounded Rechat](bounded-rechat.md).
Everyone nearby still hears and remembers the lines as before. Nothing is saved and no setting is added.

## Giving several companions orders

You can type or say "Both of you, wait here" or "Lydia, follow me. Aela, sit down."
One NPC can answer for the group. Rechat is optional. You do not need Director Mode.

- With a group selected, only those members are candidates. Otherwise CHIM uses nearby active
  followers in hearing range, including teammates. Selecting a group lets you include other NPCs.
- Use names to address a subset or exclude someone. For "both of you" there must be exactly two.
  A group larger than five, an incomplete roster or ambiguous names can prompt a clarification.
  Select a smaller group and repeat the instruction.
- Supported orders are Follow, Wait, Release, Sit, Sleep and following another member.
  Each companion can take one order per turn. Release ends a CHIM order and keeps recruitment intact.
- The server uses the configured action decision model to recognize group requests and check the
  proposed actions. Without a usable decision lane the usual dialogue flow remains in place.
  A model can misunderstand a request. The spoken reply alone does not prove an action happened.
- The decision model receives the eligible companions' profiles, relationships with you and
  memories together in one request. It decides separately for each companion, so one can agree
  while another refuses or asks for clarification. An unanswered order is skipped.
- Only accepted orders reach the game for individual checks. A companion who declined can explain
  if they speak next. A new line or load cancels pending orders. Already applied orders keep their
  usual lifetime.

## Choosing the group

Open the chat. The Targets rail lists, under **Group conversation**, up to eight NPCs who can join now:
the members first, then the nearest others. Each NPC is a toggle button; press it (mouse, or Tab and
Enter/Space) to add or remove that NPC. A member shows **In group** and is announced as pressed. Once
three are chosen the other buttons are disabled. The note under the list says how many are chosen.
The Current Target tile shows who would answer a line now.

An NPC can join when it is loaded, alive, of a kind the plugin manages, not disabled, within
`min(1024, [Context] ListenDistance)` units of the player, and registered by the server and active in
this session. The plugin checks this again when the button is pressed, so a list that went out of date
cannot add an NPC that has left.

## Who answers

While a group is chosen:

- A typed or push-to-talk line goes to the member under the crosshair, or else the nearest member. An
  NPC outside the group never answers a player line. With no group the usual rule applies (crosshair,
  else the nearest managed NPC). Soulgaze, book summaries and action results keep the usual rule.
- A push-to-talk line keeps the listener chosen at key press. It is sent only if that NPC is still the
  member of the same joining when the transcript is ready; removed, dropped, chosen again or a group that
  ended means nothing is sent and the player is told the NPC can no longer hear them. A line pinned without
  a group is likewise not sent if a group chosen meanwhile leaves that NPC out. It is never given to another NPC.
- With Rechat on, follow-ups are taken only by members captured with that line. Members added later
  join from the next line. A member removed in the chat or dropped while a line's follow-ups run is
  out of that line's follow-ups for good, even if chosen again at once: each joining is numbered, and
  the line keeps the numbers it captured. The Rechat mode, `RechatMaxTurns` (0 still means no limit),
  the turn order and the cancellation rules are unchanged, and there is still no time limit.
- `conversation_id` is unchanged: every line of the conversation keeps the same ID, and each line
  starts a new `chain_id`.

## Leaving and ending

The group is checked whenever it is used: when the chat opens, when a member is toggled, when a line
is sent and before a follow-up is asked for. A member that is no longer eligible (it walked out of
range, died, unloaded or lost its registration) is dropped, and the chat log says
"<name> left the group conversation." A member who comes back must be chosen again. If the member
chosen for the next follow-up has left, that exchange ends. The same check runs when a follow-up line
that is already on its way or queued is about to start: if its speaker is no longer the member captured
with the line (removed, dropped, chosen again, or the group ended), the line is skipped before it plays
and the exchange ends, through the existing Rechat start check. Lines already played and their receipts
are unchanged.

The whole group ends, with "The group conversation ended.", when the player changes cell, the game is
loaded or started, or the server connection is replaced, the same rules that start a new
`conversation_id`. A player cell change is also checked from the existing cell event, in a game-thread
task, so the line appears without waiting for the next use. Hearing still uses distance only, so
members in an adjacent exterior cell keep hearing; only the player's own cell change ends the group.

## Wire contract

A root `dialogue.request` that opts into Rechat carries, besides the unchanged `rechat_audience`, the
optional `rechat_roster`:

```json
"rechat_roster": [{"rid": "0001A694", "character_id": 11}, {"rid": "0001A695", "character_id": 12}]
```

- A group starting Rechat sends two or three distinct `{rid, character_id}` pairs by default,
  up to six with Multichat. Each must be in `rechat_audience` with the same ID, including the NPC
  answering the line (`routing.listener_rid`). A chosen member that is resting, asleep or otherwise not
  in the audience is left out. With fewer than two members left, the line carries no Rechat fields.
- `rechat_audience` stays the managed NPCs who can hear, members or not. `actors.present` and the
  `rechat_hearers` of each spoken receipt are unchanged, so the server's history still records every
  NPC that was present. Choosing a group never makes an NPC a witness.
- `dialogue.rechat` and `dialogue.spoken` are unchanged. The server stores the roster with the root
  request and picks the next speaker only among members who heard every line. The plugin also refuses a
  `rechat_next` naming a non-member, closing only that exchange (`rechat_only` cancel).
- An older server ignores `rechat_roster` and may pick any hearer; the plugin then refuses a
  non-member and ends the exchange.

Request, receipt, cancel, session, epoch, chain and ordinal checks are the existing ones, so a late,
duplicate or cancelled reply of a replaced exchange is still dropped.

## Chat page (version 15)

- Native to page: `chim4ChatSetGroup({"page", "opening", "token", "limit", "choices": [{"rid", "name",
  "selected"}], "connection", "cell", "target"})`, sent when the chat opens and after each toggle.
  `connection` and `cell` are the conversation's server connection epoch and player cell FormID, as
  decimal text. A list for another page, opening or game token, or a malformed one, is ignored. A new
  opening clears the old list first.
- Page to native: `{"action": "group", "rid", "selected", "token", "opening", "connection", "cell"}`,
  echoing the list's `connection` and `cell`. It is refused when the opening, page load or game token is
  not current, or when the server connection was replaced or the player changed cell since that list
  (the chat then says the list was out of date and gets the current one). One press sends one command;
  the buttons wait for the next list.

## Verification

Built (Release). The page wiring was checked headless (stale lists, the limit, one command per press with
the list's connection and cell, focus). The server side was checked against a disposable PostgreSQL: two
inputs of one group conversation, where only members may answer, every NPC present keeps what it heard,
a member absent then does not, and a cancelled follow-up stays out after a late duplicate receipt.
Not verified: the native gates themselves (reconnect fence, a removed and re-chosen member, a queued
follow-up skipped at start) have no native test harness and were reviewed and built only; selecting in
the in-game chat, live hearing samples and a real server exchange need in-game acceptance. Requires the
paired chim change for the server to narrow its choice.
