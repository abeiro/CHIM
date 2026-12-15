// Private narrator turns: typed and spoken input, replies, targets and the bound objects a player addresses.
#pragma once

#include "features/dialogue/DialogueRequests.h"
#include "features/narrator/NarratorCheckpoint.h"

#include <chrono>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    class NarratorDialogue {
    public:
        static constexpr auto TRANSCRIBE_PATH = "/api/v1/narrator/transcribe";
        // The shipped default narrator. The server refuses to retire it, so the plugin never offers to.
        static constexpr auto DEFAULT_NARRATOR_ID = "6e617272-6174-4f72-8d65-6661756c7401";
        // The entry a turn speaks with, frozen when the turn begins: the selected narrator, or one bound
        // object with its exact binding. Replies and history are checked against this, never the selection.
        struct Addressee {
            std::string narratorId;
            std::string definitionId;
            nlohmann::json object;
        };
        // Local playback permission travels with the input, including through push-to-talk transcription.
        struct Turn {
            NarratorCheckpoint::Operation checkpoint;
            std::uint64_t admission;
            Addressee addressee;
        };
        using VoiceCommit = std::function<bool(const std::function<bool()>&)>;
        // LoadReady is the one resolve SaveState's ready handler starts for a load; ChatRetry is a later
        // retry from the chat. Only a LoadReady restore of a saved checkpoint may arm a welcome.
        enum class LoadOrigin { ChatRetry, LoadReady };
        // An armed welcome begins within this long of the restore, or never.
        static constexpr auto WELCOME_WINDOW = std::chrono::seconds(60);
        // A requested book reading, or its next item, begins within this long of being armed, or never.
        static constexpr auto BOOK_WINDOW = std::chrono::seconds(120);

        // Resolves the exact co-save token after the ordinary save synchronization is queued.
        static void onLoad(const LoadSession& argSession, LoadOrigin argOrigin = LoadOrigin::ChatRetry);
        // API worker: this session's save/created or save/loaded returned 200. Authored sync waits for it.
        static void onSaveServerReady(const LoadSession& argSession);
        // Game thread, from the socket connection observer: asks for authored edits once this link's health
        // answer and the restored parent both allow it. A failed attempt is retried later, not held on the queue.
        static void onServerConnected();
        // Game thread, from the player update: sends an authored sync that has become due. It returns at once
        // when none is waiting, and never blocks the shared request queue.
        static void pollAuthoredSync();
        // Game thread, from the player update: begins the armed welcome once the closed game world is safe
        // and no other narrator or speech work is running; retires it when expired or superseded.
        static void pollWelcome();
        // Game thread, with the book menu showing argRid, a book this load already recorded: freezes the
        // selected ordinary narrator, its definition, the applied parent and the current admission, and arms
        // one reading request. It starts, or resumes a reading the applied checkpoint reports as waiting, only
        // once every menu has closed under that same admission. Returns false when nothing was armed, with the
        // reason (no narrator, no player update hook, no admission, narrator busy) shown as a short game notice.
        static bool requestBook(const LoadSession& argSession, const std::string& argRid);
        // The selected narrator's claim on the plain chat key in the book menu, frozen at the press from the
        // applied checkpoint of session: the entry, its approved definition and the checkpoint token as parent.
        struct BookSummaryClaim {
            LoadSession session;
            std::string narratorId;
            std::string definitionId;
            std::string parent;
        };
        // Game thread: the claim when argSession's applied checkpoint selects an ordinary narrator whose approved
        // definition has books_only_narrator exactly true; empty when nothing is selected, the switch is absent,
        // false or malformed, so the press keeps the NPC summary. Only reads; the book's capture is not consulted.
        static std::optional<BookSummaryClaim> claimBookSummary(const LoadSession& argSession);
        // Game thread, with the book menu showing argRid and argRecorded true only when the server recorded that
        // read in argClaim's load. Consumes the claim: whatever happens, the press never reaches an NPC. Arms one
        // private summary of that exact book, under the frozen narrator, definition, parent and raw admission,
        // which starts only once every menu has closed, as a book reading does. A missing capture, admission or
        // narrator, a changed checkpoint, or a narrator reply or book item already waiting refuses it with a
        // narrator status and leaves that other work running. Returns false when nothing was armed.
        static bool requestBookSummary(const BookSummaryClaim& argClaim, const std::string& argRid, bool argRecorded);
        // Game thread: true when argSession's applied checkpoint selects an ordinary narrator (not a bound object),
        // the one a Smart Wait is told by. Only reads.
        static bool hasSelectedNarrator(const LoadSession& argSession);
        // Game thread, right after a finished Smart Wait's time.skip was queued with argWaitRequestId: arms the selected
        // narrator's private account of that wait (narrator/checkpoint generate with smart_wait {request_id}, the same
        // UUID as operation_id). It starts once every menu has closed, within BOOK_WINDOW. Returns false, telling the
        // player, when no narrator is selected or other narrator work is already waiting.
        static bool requestSmartWait(const LoadSession& argSession, const std::string& argWaitRequestId);
        // Any thread: drops an armed book request or continuation, logging argReason. A pending reply or
        // playback is left to the checkpoint's own cancellation.
        static void retireBook(const char* argReason);
        // Game thread, from the player update: begins the armed book item once the closed game world is safe
        // under its frozen admission and nothing else began since; retires it when expired or superseded.
        static void pollBook();
        // Any thread: a narrator reply is still being generated.
        static bool hasPendingReply();
        // Any thread: as hasPendingReply, except that the pending reply of the quest comment occurrence argChain
        // does not count. The quest comment's NPC reservation asks this, under the same lock, so its own optional
        // narrator reply never retires the NPC line of the same occurrence, while any other narrator reply does.
        static bool hasPendingReplyOtherThan(const std::string& argChain);
        // Any thread: how many manual narrator turns, book requests and cancels have begun. Automatic work keeps
        // the count it saw when it was decided and is retired once the count moves on.
        static std::uint64_t manualWorkCount();

        // One idle occurrence the narrator did not take, offered to the NPC owner. sessionId of session and
        // occurrenceId name it on the wire; the NPC request must use both unchanged.
        struct IdleCandidate {
            LoadSession session;
            std::string occurrenceId;
        };
        // Game thread, from the player update, with argQuiet the caller's judgement that the world is idle (no
        // speech, combat, attack, sneak, scene or dialogue). The narrator adds its own checks: no menu, chat
        // focus or voice take, nothing speaking and no reply, welcome, book item or trigger line waiting. After a
        // full quiet interval of the ready load, one occurrence rolls the selected narrator's bored chance once.
        // A hit posts the line through the pending reply with trigger {"kind":"bored","occurrence_id"} equal to
        // its operation_id and returns empty; any later refusal or failure ends that occurrence. Returns the
        // occurrence for at most one NPC only when the narrator is disabled, ineligible or the roll missed.
        // argWorldBlocker names the world check that failed (empty when argQuiet); when no idle moment came for
        // five minutes, an idle_wait log line says how long each check held the quiet interval back.
        static std::optional<IdleCandidate> pollIdle(bool argQuiet, std::string_view argWorldBlocker = {});
        // Game thread, for a confirmed conversation turn of argSession numbered argSequence from 1, which the
        // caller has already validated; argRechat says the ordinary rechat could continue there. Every turn
        // offered here counts towards the random cooldown; unoffered turns do not. Rolls the selected narrator's
        // random chance only on an open rechat turn, and returns true only when the line actually claimed the pending reply and was posted with
        // trigger {"kind":"random","occurrence_id"} equal to its operation_id. False leaves the ordinary rechat
        // to continue.
        static bool tryRandom(const LoadSession& argSession, std::uint64_t argSequence, bool argRechat);
        // Game thread: asks the selected narrator for the waiting plugin turn argTurnId (plugin.turn's turn id):
        // a generate with trigger {"kind":"plugin","occurrence_id":argTurnId}, a new operation_id and the current
        // scene, only while the narrator is quiet. argAnswer hears the server's answer on the API worker: its status,
        // and the skip reason of a 200 skip. Returns true only when the generate was posted.
        static bool requestPluginTurn(const LoadSession& argSession, const std::string& argTurnId,
            std::function<void(int, const std::string&)> argAnswer);
        // What became of the random line tryRandom took for turn argSequence of argSession. Pending while it is
        // generated or played; Resume once it was delivered, refused, failed or timed out, so the paused rechat
        // may continue if its turn is still current; Drop when manual narrator work, a cancel or a new load
        // retired it, or the line is unknown, so the paused rechat ends. Any thread; it never touches game state.
        enum class RandomSettlement { Pending, Resume, Drop };
        // Any thread: argSession is the ready load and its selected narrator has the random trigger switched on
        // with a chance above 0, so a rechat follow-up should wait for its turn's proof and be offered to tryRandom.
        // It only reads the applied selection; tryRandom still makes every check before anything is posted.
        static bool randomArmed(const LoadSession& argSession);
        static RandomSettlement randomSettlement(const LoadSession& argSession, std::uint64_t argSequence);

        // What sendQuest did with one quest comment: Wait while the narrator or the world is not quiet; Sent once
        // its single request is queued; Skipped when nothing was or ever will be sent for it.
        enum class QuestSend { Wait, Sent, Skipped };
        // Game thread, from the player update, with argQuiet the caller's judgement that the world is idle.
        // argBody is the whole dialogue.quest_comment request except "candidates" and "narrator"; its chain_id is
        // the occurrence. argCandidates (at most MAX_QUEST_COMMENT_CANDIDATES) is the one offered NPC set: it is
        // reserved with DialogueRequests::reserveQuestComment before the post and sent unchanged; a refused
        // reservation sends nothing. An occurrence of another load, or one manual narrator work followed since
        // argManualSeen, is skipped. Once quiet, a selected ordinary narrator with quest_comment_enabled exactly
        // true is frozen with its definition, applied parent and admission, and the pending reply is claimed under
        // the occurrence; otherwise "narrator" is null and only an NPC may be chosen. Nothing is sent when neither
        // could speak. The request posts once, and is withdrawn if any narrator turn or manual work follows first.
        // A validated NPC acceptance confirms its reserved pair and drops this occurrence's narrator claim; any
        // other NPC acceptance drops the claim, releases the reservation and asks the server to cancel. A narrator
        // reply plays only after the reservation was released while still current and unchosen; every other answer
        // releases the claim and the reservation, shows nothing and is never retried.
        static QuestSend sendQuest(const LoadSession& argSession, std::uint64_t argManualSeen, bool argQuiet,
            const std::vector<QuestCommentCandidate>& argCandidates, nlohmann::json argBody);

        static void onMessageAvailable(const nlohmann::json& argFrame);
        // Cancels argSession's pending reply, armed book item and playback. While the connection reports
        // narrator_cancel, the dropped generate is also cancelled on the server, best-effort, with argReason logged.
        static void cancel(const LoadSession& argSession, const char* argReason = "cancel");
        // Any thread: drops a pending reply nobody asked for (welcome, random, bored or quest line).
        static void dropPendingAutomatic(const char* argReason);
        // Game thread, after a player cell event: a change of place (an interior cell, or an exterior's
        // worldspace) cancels a pending private reply that is not bound to an object, with its generate.
        static void onPlayerCellChanged();
        // Empty while the player update hook runs; otherwise the one line the chat shows in the Private narrator
        // panel, since every automatic narrator feature starts from that update.
        static std::string automaticProblem();
        // The configured name of the entry the player now addresses, the selected narrator or a bound object;
        // empty while an NPC is the target. Any thread.
        static std::string targetName(const LoadSession& argSession);
        // Game thread: drops the narrator target when the entry it names is no longer in the applied manifest,
        // such as a retired object or a selection that became null, so nothing is sent to an entry that is gone.
        static void dropMissingTarget(const LoadSession& argSession);

        // The chat target is opt-in; choosing an NPC leaves the saved narrator selection intact. A non-empty
        // argObject addresses that bound object instead of the selected narrator; changing it cancels the turn.
        static void setTarget(const LoadSession& argSession, bool argNarrator, std::string argObject = {});
        static bool isTarget(const LoadSession& argSession);
        // The addressed object entry, or empty while the selected narrator or an NPC is the target.
        static std::string targetObject(const LoadSession& argSession);
        // Read the addressed object's saved transcript without advancing the persistent checkpoint.
        static bool refreshObjectHistory(const LoadSession& argSession, const std::string& argObject, std::string_view argExpectedParent);
        // Any thread, plain IDs only: the addressed object was moved, stored, taken or unloaded. Cancels its
        // turn, queued reply and playback while that turn is still the newest narrator work.
        static void onObjectChanged(std::uint32_t argReference, std::uint32_t argBase);
        static std::string status(const LoadSession& argSession);
        static std::optional<Turn> begin(const LoadSession& argSession, std::string_view argExpectedTarget = {});
        static std::optional<Turn> beginVoice(const LoadSession& argSession, std::uint64_t argAdmission);
        static bool voiceCurrent(const Turn& argTurn);
        static void voiceStatus(const Turn& argTurn, std::uint64_t argTake, std::string_view argText);
        static void retireVoiceStatus(std::uint64_t argTake);
        static bool sendLine(Turn argTurn, std::string argText);
        static bool sendVoice(Turn argTurn, std::string argText, VoiceCommit argCommit);
        static bool requestCommentary(Turn argTurn);
        // argObject is a new entry's binding from NarratorObject::capture, or null for an ordinary definition.
        static bool edit(const LoadSession& argSession, std::string argNarrator, nlohmann::json argSettings, std::string_view argExpectedParent,
            nlohmann::json argObject = nullptr);
        // argDone, when set, hears once on the API worker whether the selection was applied; never when this returns false.
        static bool select(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent,
            std::function<void(bool)> argDone = {});
        // Retires one entry through the checkpoint route ({"action":"retire", ..., "narrator_id"}), only while the
        // connection reports narrator_retire and never for DEFAULT_NARRATOR_ID. Answered like select and edit, with a
        // child manifest that leaves the entry out. False when nothing was sent.
        static bool retire(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent);

    private:
        static std::optional<Turn> beginTurn(const LoadSession& argSession, std::string_view argExpectedTarget, std::uint64_t argAdmission, bool argVoice);
        static bool sendInput(Turn argTurn, std::string argText, VoiceCommit argCommit);
    };

    // Local web narration editing. The player types the code the local browser shows; the plugin then asks
    // the server for a proof of its current socket and posts proof and code to PAIR_PATH over the configured
    // HTTP base. Both configured addresses must be this machine. The pairing belongs to that exact socket
    // and loaded session; a reconnect, load or unpair ends it and nothing moves to a newer one.
    //
    // While paired, the server sends these frames over that socket only; each carries id (1 to 64 of
    // A-Z a-z 0-9 . _ : -) and nonce (32 lowercase hex), and the answer, type + ".response", repeats both:
    //   narration.probe                                   -> {} (answered only while the pairing is current)
    //   narration.snapshot                                -> {"ok":true,"snapshot":{"guard","selected","narrators":[...], optional "prompt_texts":true, optional "read_all_history_supported":true}}
    //   narration.stage {"guard","narrator_id","settings"} -> {"ok":true,"operation","state":"awaiting_consent","expires_ms"}
    //   narration.status {"operation"}                    -> {"ok":true,"operation","state"[,"receipt"]}
    // Refusals are {"ok":false,"error":code}: session_changed, not_ready, stale_snapshot, unknown_entry,
    // bad_request, busy. A snapshot lists ordinary entries only, as id, name, settings and selected; the guard
    // is an opaque name for the applied checkpoint it was read from, and no token or history is sent. Snapshot
    // settings always add welcome_enabled (boolean, default false), welcome_cooldown (whole minutes 1 to
    // 1440, default 10), book_mode ("auto" or "stop", default "auto") and book_lines_per_batch (a whole
    // number from 1 to 9007199254740991, default 8). Staging needs all six settings fields; each of the four optional settings may
    // be left out, and one left out keeps its stored value, so the edit sent to the server always holds all
    // ten. Snapshot and staged settings may also hold quest_comment_enabled (boolean), quest_comment_chance (a whole
    // percent from 0 to 100) and quest_comment_cooldown (whole minutes 1 to 60); these are never defaulted, and one
    // left out of an edit keeps its stored value, or stays absent. books_only_narrator (boolean) follows the same rule and
    // reads as false while absent. read_all_history (boolean) does too: absent reads as off, and one left out of an edit
    // keeps the stored value or stays absent. The server sends it apart from the settings, as read_all_history_supported
    // exactly true plus narrator_history_access {entry: boolean} for ordinary entries only. The plugin merges each boolean
    // into that entry's settings. A flag that is not exactly true, a sidecar that is not an object, an unknown or object
    // entry, a non-boolean, or a key the settings already hold refuses the manifest. Both fields absent is an older server:
    // nothing is merged, the snapshot keeps its earlier shape and staging read_all_history is refused as bad_request. Only
    // a manifest with the flag exactly true and a valid sidecar, an empty one included, gives the snapshot the top-level
    // "read_all_history_supported": true. The prompt texts prompt_head (at most 2000 bytes), goals (1000),
    // oghma_knowledge_tags (500), welcome_prompt, random_prompt, bored_prompt and quest_comment_prompt (600 each): strings
    // without a NUL byte, trimmed when staged, where an empty one is kept and clears the stored text. The server sends
    // them in the manifest's top-level narrator_context {entry: {key: text}}, apart from the settings an older plugin
    // reads, and the plugin merges them into those ordinary entries' settings when it reads the manifest; a context
    // naming an unknown or object entry, an unknown key, a bad text or a key the settings already hold refuses the
    // manifest. Only a manifest with a valid narrator_context, an empty one included, gives a snapshot the top-level
    // "prompt_texts": true; without it the snapshot keeps its earlier shape and staging any prompt text is refused
    // as bad_request. Staging never applies anything: the player confirms in game. The plugin then
    // asks for a fresh proof of the same socket and posts {"action":"approve","operation","proof"} to
    // PAIR_PATH; only the exact answer {"ok":true} within APPROVAL_WAIT lets the edit start, and any other
    // outcome fails it with the checkpoint untouched and no retry. state is awaiting_consent, applying,
    // applied, failed, declined, expired or unknown; "receipt" appears once, only after the confirmed edit
    // changed the applied checkpoint. Every method is safe from any thread and never touches game objects.
    class NarratorWeb {
    public:
        static constexpr auto PAIR_PATH = "/api/v1/narrator/web";
        static constexpr auto PROOF_REQUEST_TYPE = "narration.proof.request";
        static constexpr auto PROOF_TYPE = "narration.proof";
        static constexpr auto PROBE_TYPE = "narration.probe";
        static constexpr auto SNAPSHOT_TYPE = "narration.snapshot";
        static constexpr auto STAGE_TYPE = "narration.stage";
        static constexpr auto STATUS_TYPE = "narration.status";
        // How long the plugin waits for the proof after asking for it.
        static constexpr auto PROOF_WAIT = std::chrono::seconds(10);
        static constexpr auto SNAPSHOT_LIFETIME = std::chrono::minutes(10);
        // The player has this long to confirm a staged edit in game.
        static constexpr auto CONSENT_LIFETIME = std::chrono::minutes(2);
        // After the player confirms, the server's approval must arrive within this; a later answer is refused.
        static constexpr auto APPROVAL_WAIT = std::chrono::seconds(30);
        // A finished edit's outcome stays readable this long.
        static constexpr auto OUTCOME_LIFETIME = std::chrono::minutes(2);
        static constexpr std::size_t MAX_SNAPSHOTS = 4;
        static constexpr std::size_t MAX_SEEN_REQUESTS = 32;

        enum class PairState { Unpaired, Pairing, Paired };
        // reason is a short code for the last refusal or failure, empty when there is none.
        struct PairStatus {
            PairState state = PairState::Unpaired;
            std::string reason;
        };
        // A staged edit waiting for the player, without any token or history.
        struct Pending {
            std::string operation;
            std::string currentName;
            nlohmann::json settings;
            std::chrono::seconds remaining{0};
        };

        // Starts pairing argSession's current socket with the browser that shows argCode. Returns false,
        // with the reason in pairStatus(), when the code is malformed, an address is not local, no game is
        // loaded, the socket is down, a pairing is already current or another attempt is still running.
        static bool pair(const LoadSession& argSession, std::string_view argCode);
        // Ends the plugin's side at once; the server forgets it when the socket closes or the browser ends.
        static void unpair();
        static PairStatus pairStatus(const LoadSession& argSession);
        static std::optional<Pending> pending(const LoadSession& argSession);
        // Asks the server to approve the staged edit after rechecking the socket, load, checkpoint and exact
        // definition; the edit starts only once that approval arrives. True when the request was sent.
        static bool confirm(const LoadSession& argSession, std::string_view argOperation);
        static bool decline(const LoadSession& argSession, std::string_view argOperation);
        // The browser state name of argOperation (awaiting_consent, applying, applied, failed, declined, expired),
        // or "unknown" once it is forgotten or belongs to another pairing. The chat reads it to show an outcome.
        static std::string editState(std::string_view argOperation);

        // Socket thread: one narration frame from the connection with argConnection.
        static void onFrame(const nlohmann::json& argFrame, std::uint64_t argConnection);
    };
}
