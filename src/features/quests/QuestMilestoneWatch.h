// The plain-data half of quest milestone reporting: the server's watch list (GET /api/v1/quests/watch),
// the filter and per-load dedupe the TESQuestStageEvent sink runs through, the live batch timing, the
// load snapshot difference and the POST /api/v1/quests/progress bodies. It holds no game pointers and
// takes no lock, so it can be checked outside the game; QuestMilestones owns the one instance, guards
// it with its mutex and does every game read.

#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace chim {
    class QuestMilestoneWatch {
    public:
        // The server's limits for one POST: live batches, snapshot items and body bytes.
        static constexpr std::size_t LIVE_BATCH_ITEMS = 16;
        static constexpr std::size_t SNAPSHOT_ITEMS = 512;
        static constexpr std::size_t MAX_BODY_BYTES = 64 * 1024;
        // A watch larger than this is refused: the snapshot checks every watched stage and actor on the
        // game thread, so the list must stay small (the server sends about 250).
        static constexpr std::size_t MAX_WATCHED_STAGES = 512;
        static constexpr std::size_t MAX_WATCHED_ACTORS = 512;
        static constexpr std::size_t MAX_KNOWN = 4096;
        static constexpr std::size_t MAX_ALIASES = 16;
        static constexpr std::size_t MAX_NAME_BYTES = 128;
        // Live items waiting for their batch; more are dropped and the next load's snapshot repairs them.
        static constexpr std::size_t MAX_QUEUED_ITEMS = 256;

        // A form as the server names it: the plugin that first defines it and its local FormID.
        struct FormKey {
            std::string   plugin;
            std::uint32_t localId = 0;

            // Lower-case plugin and six hex digits, so two spellings of one plugin compare equal.
            std::string key() const;
            // The local FormID as the server writes it: six upper-case hex digits.
            std::string formId() const;
        };

        struct WatchedQuest {
            FormKey                  form;
            std::string              editorId;
            std::vector<std::uint16_t> stages;
            std::vector<std::string> aliases;
        };

        struct KnownStage {
            FormKey       quest;
            std::uint16_t stage = 0;
        };

        // One checked 200 answer of the watch read.
        struct Watch {
            std::string               version;
            bool                      enabled = false;
            std::vector<WatchedQuest> quests;
            std::vector<FormKey>      actors;
            std::vector<KnownStage>   knownStages;
            std::vector<FormKey>      knownDeaths;
        };

        // A reference or location an alias held, with the name the player sees.
        struct AliasFill {
            std::string alias;
            FormKey     form;
            std::string name;
        };

        enum class Kind { QuestStage, ActorDeath };

        // One reported milestone. runtimeId is the loaded quest or actor base, for the game reads made
        // just before sending; logEntry and fills are those reads.
        struct Item {
            Kind                     kind = Kind::QuestStage;
            FormKey                  form;
            std::string              editorId;
            std::uint16_t            stage = 0;
            std::uint32_t            runtimeId = 0;
            std::vector<std::string> aliasNames;
            std::optional<int>       logEntry;
            std::vector<AliasFill>   aliases;

            // Identity of the milestone, for the known and sent sets.
            std::string key() const;
        };

        // The fields every progress body shares.
        struct Header {
            std::string  playthroughId;
            std::string  sessionId;
            std::string  watchVersion;
            std::int64_t gamets = 0;
            std::int64_t gametm = 0;
        };

        // What to do with a live item just queued; Dropped when the queue was full.
        enum class Flush { Wait, StartTimer, Now, Dropped };

        // A live batch taken from the queue; rearm says the remaining items need a new timer.
        struct Batch {
            std::vector<Item> items;
            bool              rearm = false;
        };

        // A snapshot difference against the known set.
        struct Diff {
            std::vector<Item> add;
            std::vector<Item> remove;
        };

        // What a progress answer asks the client to do.
        enum class Reply { Accepted, Drop, RereadAndResend, RetryLater, Failed };

        // The loaded form behind a watched key, or 0 when its plugin is not loaded or the form is of
        // the wrong type. argActor says whether an actor base or a quest is wanted. The game side may
        // also correct the key's plugin spelling and the quest's editor ID to the loaded record's.
        using Resolver = std::function<std::uint32_t(FormKey& argForm, std::string* argEditorId, bool argActor)>;

        // Reads a 200 watch body. Empty when anything is malformed or over the limits. A disabled
        // watch keeps its version but holds no lists.
        static std::optional<Watch> parseWatch(const nlohmann::json& argBody);

        // Reads a {"plugin","form_id"} object; empty when either field is unusable.
        static std::optional<FormKey> parseForm(const nlohmann::json& argForm);

        // The JSON of one add or remove item. Remove items carry only the milestone's identity.
        static nlohmann::json itemJson(const Item& argItem, bool argRemove);

        // The body of one live POST: 1 to LIVE_BATCH_ITEMS adds and no remove list.
        static nlohmann::json liveBody(const Header& argHeader, const std::vector<Item>& argAdd);

        // The snapshot bodies for argAdd and argRemove, packed in order so no body holds more than
        // SNAPSHOT_ITEMS items or MAX_BODY_BYTES bytes. No body at all when both are empty.
        static std::vector<nlohmann::json> snapshotBodies(const Header& argHeader, const std::vector<Item>& argAdd, const std::vector<Item>& argRemove);

        // Reads a progress answer: 200 accepted, 409 inactive_* dropped, 409 watch_stale re-read,
        // 503 retried later; anything else failed and dropped.
        static Reply classify(int argStatus, const nlohmann::json& argBody);

        // Replaces the watch and its known set; this load's sent set and queue stay. Forms argResolve
        // cannot find are left out of the lookups, since they cannot be reported in this game.
        void install(Watch argWatch, const Resolver& argResolve);

        // A new load: no watch, nothing known or sent, nothing queued, no timer.
        void clear();

        // True after a read of an enabled watch.
        bool enabled() const;

        // The installed watch version, empty before the first read.
        const std::string& version() const;

        // The O(1) filter of the stage event sink: an item when the stage is watched, not known and not
        // yet sent in this load, which then counts as sent.
        std::optional<Item> acceptStage(std::uint32_t argQuestId, std::uint16_t argStage);

        // The same for a death: argBaseIds are the dead actor's base forms; the first watched one counts.
        std::optional<Item> acceptDeath(std::span<const std::uint32_t> argBaseIds);

        // Queues a live item and says whether to wait, start the 2 s timer or send a full batch now.
        Flush enqueue(Item argItem);

        // Takes up to LIVE_BATCH_ITEMS queued items. argFromTimer says the timer ended.
        Batch takeBatch(bool argFromTimer);

        // Every loaded watched stage and actor, for the snapshot's done checks.
        std::vector<Item> watchedItems() const;

        // done − known as add, known − done as remove. Remove items use the watch's editor IDs where
        // the quest is watched; others are left for the game side to fill.
        Diff diff(const std::vector<Item>& argDone) const;

        // Adds argItems to the known set, so the live filter skips them.
        void markKnown(const std::vector<Item>& argItems);

        // The items of argItems that are still watched and not known, after a re-read.
        std::vector<Item> stillWanted(const std::vector<Item>& argItems) const;

    private:
        // Packs a loaded quest ID and a stage into one hash key.
        static std::uint64_t stageKey(std::uint32_t argQuestId, std::uint16_t argStage);

        // The item of a watched quest's stage, with the alias names that watch entry asks for.
        Item stageItem(std::size_t argQuestIndex, std::uint16_t argStage) const;

        Watch watch;
        // The loaded form of each watched quest and actor, by list index; 0 when not loaded.
        std::vector<std::uint32_t> questRuntimeIds;
        std::vector<std::uint32_t> actorRuntimeIds;
        // Loaded quest and stage → index of the watched quest; loaded actor base → index of the actor.
        std::unordered_map<std::uint64_t, std::size_t> stagesByRuntime;
        std::unordered_map<std::uint32_t, std::size_t> actorsByRuntime;
        // Item::key() of every watched milestone, loaded or not, for stillWanted.
        std::unordered_set<std::string> watchedKeys;
        // The known milestones in the server's order, then the ones marked here, and their keys.
        std::vector<Item>               knownItems;
        std::unordered_set<std::string> known;
        std::unordered_set<std::string> sent;
        std::deque<Item>                queue;
        bool                            timerArmed = false;
    };
}
