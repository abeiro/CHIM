// CHIM Actions menu. See SettingsView.h. Built like HistoryView: the PrismaUI SDK header needs
// <Windows.h> with the Unicode API, so it is only included here. The NPC under the crosshair, and the
// NPC who would answer the chat or a Soulgaze scene, are read once, when the menu opens, as the
// original menu did.

#include "ui/SettingsView.h"

#include "core/AgentRegistry.h"
#include "core/Config.h"
#include "core/Text.h"
#include "features/assistant/AssistantDialogue.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/dialogue/PushToTalk.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/orders/CompanionOrders.h"
#include "features/references/ReferenceResolver.h"
#include "features/vision/ManualCapture.h"
#include "features/vision/Soulgaze.h"
#include "ui/BrowserView.h"
#include "ui/ChatView.h"
#include "ui/ConfigManagerView.h"
#include "ui/ConfirmationView.h"
#include "ui/InteractView.h"
#include "ui/HistoryView.h"
#include "ui/BackgroundLifeView.h"
#include "ui/MasterMenuView.h"
#include "ui/UtilitiesView.h"
#include "ui/ViewSupport.h"

#ifndef UNICODE
#define UNICODE
#endif
#include <Windows.h>

#include "ui/PrismaUI_API.h"

#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

namespace chim {
    namespace {
        using Json = nlohmann::json;

        // Game thread only. The NPC who would answer when the menu opened, kept for this opening
        // with its actor pinned, and why Soulgaze is not offered when it is not. The types belong to
        // the dialogue feature, so they stay out of the header. A handoff carries its own copy.
        std::optional<DialogueTarget> openingListener;
        std::string soulgazeProblem;
        // Game thread only. The NPC under the crosshair when the menu opened, for Wait Here and Follow
        // Me; empty when there was none.
        RE::ActorHandle openingTarget;
        // Game thread only. Who the chat a chat handoff opens talks to: set with each handoff, and
        // only one handoff is ever live, so the next one replaces it.
        ChatView::OpenMode handoffChatMode = ChatView::OpenMode::KEEP;
        // Game thread only. What a Soulgaze handoff does once the game runs again: Describe Scene when
        // empty, or one of the chat's capture actions. Set with each handoff, like handoffChatMode.
        std::optional<ManualCapture::Subject> handoffCapture;
        // Game thread only. Why Narrator Mode is not offered in this opening, empty when it is.
        std::string narratorProblem;

        constexpr std::int64_t MAX_RECORD_ID = 2147483647;
        constexpr auto EDIT_PATH = "/api/v1/edit/";
        constexpr std::array<const char*, 5> MODES = {"standard", "fast", "powerful", "experimental", "rotate"};

        // Keep the SDK type out of the public header.
        PRISMA_UI_API::IVPrismaUI1* api(void* argPrisma) {
            return static_cast<PRISMA_UI_API::IVPrismaUI1*>(argPrisma);
        }

        // The member argKey of an object, or null when it is missing or argObject is not an object.
        const Json& member(const Json& argObject, const char* argKey) {
            static const Json missing;
            const auto found = argObject.is_object() ? argObject.find(argKey) : argObject.end();
            return argObject.is_object() && found != argObject.end() ? *found : missing;
        }

        // The text of a member; empty when it is missing or not text.
        std::string textOf(const Json& argObject, const char* argKey) {
            const auto& value = member(argObject, argKey);
            return value.is_string() ? value.get<std::string>() : std::string();
        }

        // The ID of a stored record: a whole number from 1 to the largest the server's tables hold.
        std::optional<std::int64_t> recordId(const Json& argValue) {
            if (!argValue.is_number_integer() || argValue.is_number_float()) {
                return std::nullopt;
            }
            if (argValue.is_number_unsigned() && argValue.get<std::uint64_t>() > static_cast<std::uint64_t>(MAX_RECORD_ID)) {
                return std::nullopt;
            }
            const auto id = argValue.get<std::int64_t>();
            return id > 0 && id <= MAX_RECORD_ID ? std::optional(id) : std::nullopt;
        }

        // True for one of the chat model modes CHIM Actions offers: the four fixed ones and rotate.
        bool isMode(const std::string& argMode) {
            for (const auto* known : MODES) {
                if (argMode == known) {
                    return true;
                }
            }
            return false;
        }

        // How a save ended, judged from its answer alone. Reads only its arguments, so it may run on
        // the HTTP worker. A 200 counts only when argAcknowledged says it confirms this very save.
        // The server refuses with 400, 404 or 405 and reports a changed value with 409, each with an
        // "error" text and nothing written. Every other answer, or none, leaves the outcome unknown.
        const char* outcomeOf(const ApiResponse& argResponse, bool argAcknowledged) {
            if (argResponse.withdrawn) {
                return "not_sent";
            }
            if (argResponse.status == 200) {
                return argAcknowledged ? "saved" : "unknown";
            }
            if (!member(argResponse.body, "error").is_string()) {
                return "unknown";
            }
            if (argResponse.status == 409) {
                return "conflict";
            }
            return argResponse.status == 400 || argResponse.status == 404 || argResponse.status == 405 ? "refused" : "unknown";
        }

        // The actor under the crosshair, read from the settled pick; never the player.
        RE::NiPointer<RE::TESObjectREFR> crosshairActor() {
            const auto* pick = RE::CrosshairPickData::GetSingleton();
            const auto ref = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
            return ref && ref.get() != RE::PlayerCharacter::GetSingleton() && ref->As<RE::Actor>() ? ref : RE::NiPointer<RE::TESObjectREFR>();
        }

        // The server ID of an actor, only for a registration this game's session was given; 0 otherwise.
        std::int64_t registeredId(RE::TESObjectREFR& argRef, const LoadSession& argSession) {
            const auto agent = AgentRegistry::get().find(ReferenceResolver::toRid(argRef.GetFormID()));
            if (!agent || agent->state != Agent::State::MANAGED || !agent->active || agent->sessionId != argSession.sessionId ||
                (ReferenceResolver::isRuntimeForm(argRef.GetFormID()) && agent->name != Text::from(argRef.GetDisplayFullName()))) {
                return 0;
            }
            return agent->characterId;
        }

        // True while another CHIM window is open, focused or not: the windows Soulgaze stays out of.
        bool isOtherWindowOpen() {
            return ChatView::isVisible() || UtilitiesView::isVisible() || MasterMenuView::isVisible() || HistoryView::isVisible() || BackgroundLifeView::isVisible() ||
                BrowserView::isVisible() || ConfirmationView::isVisible() || InteractView::isVisible() || ConfigManagerView::isVisible();
        }

        // True when argCurrent, the NPC who would answer now, is the very actor pinned in argPinned:
        // the same game, the same form and the same live actor, so a reused form is not taken for it.
        bool isSameListener(const DialogueTarget& argPinned, const DialogueTarget& argCurrent) {
            const auto pinned = argPinned.listenerHandle.get();
            return pinned && argCurrent.session == argPinned.session && argCurrent.listenerId == argPinned.listenerId &&
                RE::TESForm::LookupByID<RE::Actor>(argCurrent.listenerId) == pinned.get();
        }
    }

    void SettingsView::init() {
        // Without PrismaUI no command is registered and the menu is never offered.
        prisma = PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1);
        if (!prisma) {
            spdlog::warn("actions_menu_disabled reason=prisma_missing");
            return;
        }
        view = api(prisma)->CreateView(VIEW_PATH, [](PrismaView) {
            // Counted here, not on the game thread, so the old page is refused from this moment on.
            const auto next = latestGeneration.fetch_add(1) + 1;
            ViewSupport::onGameThread([next]() { onDomReady(next); });
        });
        if (!view || !api(prisma)->IsValid(view)) {
            spdlog::error("actions_menu_disabled reason=view_create_failed path={}", VIEW_PATH);
            view = 0;
            return;
        }
        api(prisma)->Hide(view);
        api(prisma)->RegisterJSListener(view, COMMAND_FUNCTION, [](const char* argJson) {
            // The page load and the game are noted now, so a click that waits across either is
            // refused. The text is copied: the page's string is not ours to keep.
            const auto page = latestGeneration.load();
            const auto epoch = LoadEpoch::ready();
            auto json = Text::from(argJson);
            if (json.size() <= MAX_COMMAND_LENGTH) {
                ViewSupport::onGameThread([json = std::move(json), page, epoch]() { onCommand(json, page, epoch); });
            }
        });
        spdlog::info("actions_menu_view_created path={}", VIEW_PATH);
    }

    void SettingsView::onDomReady(std::uint64_t argGeneration) {
        // Only the newest reported load is taken in. A menu left open over a reloaded page is closed
        // to give the keyboard back, and the new page must answer with its version before it can open.
        if (argGeneration <= generation || argGeneration != latestGeneration.load()) {
            return;
        }
        close();
        generation = argGeneration;
        compatible = false;
        const auto check = "String(window.chim4ActionsVersion) + '/" + std::to_string(generation) + "'";
        api(prisma)->Invoke(view, check.c_str(), [](const char* argResult) {
            ViewSupport::onGameThread([result = Text::from(argResult)]() {
                // The result may come back as plain text or as a JSON string.
                const auto expected = std::string(PAGE_VERSION) + "/" + std::to_string(generation);
                if (generation == latestGeneration.load() && (result == expected || result == "\"" + expected + "\"")) {
                    compatible = true;
                }
            });
        });
    }

    void SettingsView::openFromMenu() {
        // A failed handoff stays closed; it never restores the menu or takes another window's focus.
        if (!MasterMenuView::releaseFocus()) {
            return;
        }
        auto* ui = RE::UI::GetSingleton();
        if (!prisma || !view || !compatible || generation != latestGeneration.load() ||
            ViewSupport::isGameMenuBlocking() || (ui && ui->GameIsPaused()) || api(prisma)->HasAnyActiveFocus()) {
            RE::DebugNotification("CHIM Actions are unavailable.", nullptr, false);
            return;
        }
        const auto current = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!current) {
            RE::DebugNotification("Load a game before opening CHIM Actions.", nullptr, false);
            return;
        }
        session = *current;
        // The target is taken now and kept for this opening: the game pauses while the menu is shown.
        const auto target = crosshairActor();
        targetName = target ? Text::limit(Text::from(target->GetDisplayFullName()), MAX_LABEL_LENGTH) : std::string();
        targetCharacter = target ? registeredId(*target, session) : 0;
        // Wait Here and Follow Me go to this very actor, and only while it is registered in this game.
        auto* targetActor = target && targetCharacter > 0 ? target->As<RE::Actor>() : nullptr;
        openingTarget = targetActor ? targetActor->GetHandle() : RE::ActorHandle();
        // Narrator Mode needs a selected narrator, as "Talk to narrator" in the chat does.
        const auto narrator = NarratorCheckpoint::view(session);
        narratorProblem = narrator && !narrator->narratorId.empty() ? std::string() : std::string("Create or select a ready narrator in the chat first.");
        // The chat and Soulgaze from this menu go to the NPC who would answer now, as the chat key
        // and the Soulgaze key choose. The actor is pinned, so the later handoff can tell it from
        // another one with the same form. Soulgaze is offered only where its key would work.
        std::string nobody;
        openingListener = DialogueRequests::prepareTarget(nobody, true);
        soulgazeProblem.clear();
        if (REL::Module::IsVR()) {
            soulgazeProblem = "Soulgaze is not offered in VR.";
        } else if (Config::key(Hotkey::Soulgaze) == 0) {
            soulgazeProblem = "Soulgaze has no key. Set one on the Controls page of CHIM's MCM.";
        } else if (!openingListener) {
            soulgazeProblem = nobody;
        }
        handoff.fetch_add(1);
        ++opening;
        isOpen = true;
        sendState("loading");
        api(prisma)->Show(view);
        if (!api(prisma)->Focus(view, true, false)) {
            close();
            spdlog::warn("actions_menu_open_failed reason=focus_refused");
            return;
        }
        refresh();
    }

    void SettingsView::fetch(const std::string& argPath, BodyHandler argOnBody) {
        // The answer keeps the opening, page and game it was asked for and is dropped when any of them
        // moved on. Nothing but a 200 JSON object is handed on, on the game thread.
        const auto origin = session;
        const auto originOpening = opening;
        const auto originPage = generation;
        const bool queued = ApiClient::get().get(argPath,
            [origin, originOpening, originPage, onBody = std::move(argOnBody)](const ApiResponse& argResponse) {
                ViewSupport::onGameThread([response = argResponse, origin, originOpening, originPage, onBody]() {
                    if (!isOpen || opening != originOpening || generation != originPage ||
                        latestGeneration.load() != originPage || !LoadEpoch::matches(origin)) {
                        return;
                    }
                    if (response.status != 200 || !response.body.is_object()) {
                        sendState("error");
                        return;
                    }
                    onBody(response.body);
                });
            }, origin.localEpoch);
        if (!queued) {
            sendState("error");
        }
    }

    void SettingsView::refresh() {
        // First the active chat model mode. With a registered target, the profile slots and then the
        // target's own profile follow; an unregistered or missing target needs neither.
        fetch(std::string(EDIT_PATH) + "config/" + MODE_KEY, [](const Json& argSetting) {
            const auto& item = member(argSetting, "item");
            const auto value = textOf(item, "value");
            if (textOf(item, "key") != MODE_KEY || !isMode(value)) {
                sendState("error");
                return;
            }
            mode = value;
            modeStored = textOf(item, "source") == "global";
            modeKnown = true;
            reconcile("mode");
            if (targetCharacter <= 0) {
                sendState("ready", {{"mode", mode}, {"target", targetName.empty() ? Json() : Json{{"name", targetName}, {"registered", false}}}});
                return;
            }
            fetch(std::string(EDIT_PATH) + "profile?limit=" + std::to_string(MAX_PROFILES) + "&order=slot", [](const Json& argProfiles) {
                const auto& items = member(argProfiles, "items");
                if (!items.is_array() || items.size() > MAX_PROFILES) {
                    sendState("error");
                    return;
                }
                // The original menu offers the profiles in slots 1 to 4; a slot nobody uses stays empty.
                auto slots = Json::array();
                std::set<std::int64_t> ids;
                for (const auto& item : items) {
                    const auto id = recordId(member(item, "id"));
                    const auto slot = recordId(member(item, "slot"));
                    if (id && slot && *slot <= 4 && ids.insert(*id).second) {
                        slots.push_back({{"slot", *slot}, {"id", *id}, {"label", Text::limit(textOf(item, "label"), MAX_LABEL_LENGTH)}});
                    }
                }
                fetch(std::string(EDIT_PATH) + "npc/" + std::to_string(targetCharacter), [slots = std::move(slots), ids = std::move(ids)](const Json& argNpc) {
                    const auto& item = member(argNpc, "item");
                    if (recordId(member(item, "character_id")) != targetCharacter) {
                        sendState("error");
                        return;
                    }
                    // A profile that is neither empty nor an ID, or a lock flag that is not 0 or 1, is
                    // not shown as something else.
                    const auto& stored = member(item, "profile_id");
                    const auto& lock = member(item, "lock_profile");
                    const auto profile = recordId(stored);
                    if (!(stored.is_null() || profile) || !(lock == 0 || lock == 1)) {
                        sendState("error");
                        return;
                    }
                    slotProfiles = ids;
                    targetLocked = lock == 1;
                    targetKnown = true;
                    reconcile(targetOwner());
                    sendState("ready", {{"mode", mode}, {"slots", slots},
                        {"target", {{"name", targetName}, {"registered", true}, {"profileId", profile ? Json(*profile) : Json()},
                            {"locked", targetLocked}}}});
                });
            });
        });
    }

    void SettingsView::onCommand(const std::string& argJson, std::uint64_t argGeneration, std::uint64_t argEpoch) {
        // Commands are data from the page. Close stays possible during a load; a save needs the game
        // the menu was opened in and the menu's own keyboard focus.
        const auto command = Json::parse(argJson, nullptr, false);
        if (!isOpen || argGeneration != generation || argGeneration != latestGeneration.load() || !command.is_object() ||
            textOf(command, "opening") != std::to_string(opening)) {
            return;
        }
        const auto action = textOf(command, "action");
        if (action == "close") {
            close();
        } else if (action == "save") {
            // Every save gets an answer, so the page never waits on one that was not sent.
            const auto next = LoadEpoch::parseToken(textOf(command, "write"));
            if (next <= write) {
                return;
            }
            write = next;
            if (argEpoch != session.localEpoch || !LoadEpoch::matches(session) || !api(prisma)->HasFocus(view) ||
                ViewSupport::isGameMenuBlocking()) {
                sendSaveResult(next, "not_sent");
            } else {
                save(command);
            }
        } else if (action == "chat" || action == "narrator" || action == "director" || action == "soulgaze" || action == "wait" ||
                   action == "follow" || action == "halt") {
            // The menu always closes; what follows needs the game the menu was opened in and the
            // menu's own keyboard focus, checked before that focus is given up.
            const bool owned = argEpoch == session.localEpoch && LoadEpoch::matches(session) && api(prisma)->HasFocus(view) &&
                !ViewSupport::isGameMenuBlocking();
            if (action == "wait" || action == "follow" || action == "halt") {
                giveOrder(action, owned);
                return;
            }
            // The Mode buttons choose who the chat talks to: Standard Chat the NPCs, Narrator Mode the
            // selected narrator, Director Mode the NPCs with Direct armed for that opening.
            handoffChatMode = ChatView::OpenMode::NPC;
            if (action == "narrator") {
                handoffChatMode = ChatView::OpenMode::NARRATOR;
            } else if (action == "director") {
                handoffChatMode = ChatView::OpenMode::DIRECTOR;
            }
            handOff(action != "soulgaze", owned);
        } else if (action == "questManager" || action == "backgroundLife") {
            // AI Quest Manager is the server's own page in the Server browser; Background Life is CHIM's
            // own page. The menu closes first and gives up the keyboard; the next window waits for the
            // pause to lift.
            const bool owned = argEpoch == session.localEpoch && LoadEpoch::matches(session) && api(prisma)->HasFocus(view) &&
                !ViewSupport::isGameMenuBlocking();
            close();
            if (!owned) {
                RE::DebugNotification(action == "questManager" ? "Server browser is unavailable." : "Background Life is unavailable.", nullptr, false);
                return;
            }
            if (action == "questManager") {
                BrowserView::openAfterHandoff(BrowserView::Page::QUEST_MANAGER);
            } else {
                BackgroundLifeView::openAfterHandoff();
            }
        } else {
            spdlog::warn("actions_menu_command_ignored reason=unknown_action");
        }
    }

    void SettingsView::handOff(bool argToChat, bool argOwned) {
        // What the opening noted is copied first: close() forgets it. The menu gives up the keyboard
        // and hides before anything else happens, so it is never part of a capture.
        const auto origin = session;
        const auto listener = openingListener;
        const bool offered = argToChat || (listener && soulgazeProblem.empty());
        close();
        if (!argOwned || !offered) {
            RE::DebugNotification(argToChat ? "CHIM Chat is unavailable." : "CHIM: Soulgaze is unavailable here.", nullptr, false);
            return;
        }
        // close() already ended every earlier handoff, so the ticket read next belongs to this one.
        // The menu's Soulgaze button always describes the scene.
        handoffCapture.reset();
        startHandoff(argToChat, "actions_menu", origin, listener ? &*listener : nullptr);
    }

    void SettingsView::giveOrder(const std::string& argAction, bool argOwned) {
        // What the opening noted is copied first: close() forgets it. The menu closes before anything
        // happens, and the order itself applies on the player update once the game runs again.
        const auto origin = session;
        const auto target = openingTarget;
        const auto name = targetName.empty() ? std::string("The NPC") : targetName;
        close();
        if (!argOwned) {
            RE::DebugNotification("CHIM: the order was not given; open CHIM Actions again.", nullptr, false);
            return;
        }
        if (argAction == "halt") {
            // The same as Cancel reply in the chat, then every order CHIM holds ends.
            ChatView::cancelPlayerWork(origin.localEpoch);
            if (!CompanionOrders::get().requestHalt()) {
                RE::DebugNotification("CHIM: replies stopped; companion orders are unavailable in this game.", nullptr, false);
            }
            return;
        }
        const bool wait = argAction == "wait";
        const auto actor = target.get();
        const auto verb = wait ? CompanionOrderCommand::Verb::WAIT : CompanionOrderCommand::Verb::FOLLOW;
        if (!actor || !CompanionOrders::get().queuePlayerOrder(*actor, verb, origin)) {
            const auto notice = "CHIM: " + name + " can't take that order right now.";
            RE::DebugNotification(notice.c_str(), nullptr, false);
            return;
        }
        const auto notice = "CHIM: " + name + (wait ? " will wait here." : " will follow you.");
        RE::DebugNotification(notice.c_str(), nullptr, false);
    }

    void SettingsView::handOffSoulgaze(const LoadSession& argSession, const DialogueTarget* argListener, std::uint64_t argChatOpening,
        std::uint64_t argChatPage, std::optional<ManualCapture::Subject> argCapture) {
        // The chat closed itself first. A new ticket ends any handoff still waiting, of this menu or of
        // an earlier chat opening, so only the newest press can start a capture.
        handoff.fetch_add(1);
        if (!prisma) {
            spdlog::warn("chat_handoff_failed to=soulgaze reason=prisma_missing");
            RE::DebugNotification("CHIM: Soulgaze is unavailable here.", nullptr, false);
            return;
        }
        handoffCapture = argCapture;
        startHandoff(false, "chat", argSession, argListener, argChatOpening, argChatPage);
    }

    void SettingsView::startHandoff(bool argToChat, const char* argFrom, const LoadSession& argSession, const DialogueTarget* argListener,
        std::uint64_t argChatOpening, std::uint64_t argChatPage) {
        // Copied, so the checks own what they compare with after the caller has forgotten it.
        const auto origin = argSession;
        const auto listener = argListener ? std::optional<DialogueTarget>(*argListener) : std::nullopt;
        // The release of the keyboard and of the pause may only take effect on a later frame. A short
        // wait off the game thread asks the game thread to look again; it touches no game object and
        // ends as soon as the handoff was started, refused or replaced. The check queued last runs
        // after the deadline and reports that the game did not come back in time. clearSince lives
        // only as long as these checks do; the wait passes it on and the game thread alone reads it.
        const auto ticket = handoff.load();
        const auto deadline = std::chrono::steady_clock::now() + SETTLE_TIMEOUT;
        const auto clearSince = std::make_shared<std::optional<std::chrono::steady_clock::time_point>>();
        try {
            std::thread([ticket, argToChat, argFrom, origin, listener, argChatOpening, argChatPage, deadline, clearSince]() {
                while (handoff.load() == ticket) {
                    std::this_thread::sleep_for(SETTLE_INTERVAL);
                    ViewSupport::onGameThread([ticket, argToChat, argFrom, origin, listener, argChatOpening, argChatPage, deadline, clearSince]() {
                        settleHandoff(ticket, argToChat, argFrom, origin, listener ? &*listener : nullptr, argChatOpening, argChatPage, deadline,
                            *clearSince);
                    });
                    if (std::chrono::steady_clock::now() >= deadline) {
                        break;
                    }
                }
            }).detach();
        } catch (const std::system_error&) {
            handoff.fetch_add(1);
            spdlog::warn("{}_handoff_failed reason=thread_start", argFrom);
            RE::DebugNotification(argToChat ? "CHIM Chat is unavailable." : "CHIM: Soulgaze is unavailable here.", nullptr, false);
        }
    }

    void SettingsView::settleHandoff(std::uint64_t argTicket, bool argToChat, const char* argFrom, const LoadSession& argSession,
        const DialogueTarget* argListener, std::uint64_t argChatOpening, std::uint64_t argChatPage,
        std::chrono::steady_clock::time_point argDeadline, std::optional<std::chrono::steady_clock::time_point>& argClearSince) {
        // A new opening, a close or a load changed the ticket: this handoff is over. Every way out
        // below except waiting changes the ticket too, so the checks still queued do nothing.
        if (handoff.load() != argTicket) {
            return;
        }
        const char* name = argToChat ? "chat" : "soulgaze";
        const char* unavailable = argToChat ? "CHIM Chat is unavailable." : "CHIM: Soulgaze is unavailable here.";
        // The clock decides first, so a check that waited in the queue never acts late.
        const auto now = std::chrono::steady_clock::now();
        if (now >= argDeadline) {
            handoff.fetch_add(1);
            spdlog::warn("{}_handoff_dropped to={} reason=release_not_settled", argFrom, name);
            RE::DebugNotification(unavailable, nullptr, false);
            return;
        }
        // The game the menu was opened in must still be played; after a load nothing is said.
        if (!LoadEpoch::matches(argSession)) {
            handoff.fetch_add(1);
            spdlog::info("{}_handoff_dropped to={} reason=game_changed", argFrom, name);
            return;
        }
        // A chat handoff belongs to the opening that pressed Soulgaze: a later opening, even one
        // closed again since, or a new page load ends it, so it never acts for another opening.
        if (argChatOpening != 0 && !ChatView::isClosedSince(argChatOpening, argChatPage)) {
            handoff.fetch_add(1);
            spdlog::info("{}_handoff_dropped to={} reason=chat_reopened", argFrom, name);
            return;
        }
        // A game menu or another CHIM window that opened meanwhile keeps the keyboard and the screen.
        if (ViewSupport::isGameMenuBlocking() || isOtherWindowOpen()) {
            handoff.fetch_add(1);
            spdlog::info("{}_handoff_dropped to={} reason=menu_or_window_open", argFrom, name);
            RE::DebugNotification(unavailable, nullptr, false);
            return;
        }
        // Still shown, focused or paused: the next check looks again. A focus of any PrismaUI view
        // counts, so nothing starts under a window of another plugin or the chat either. A chat
        // handoff can run without this menu's view, which then has nothing to wait for.
        auto* ui = RE::UI::GetSingleton();
        // A chat handoff also waits for the game window to be in the foreground, so the capture is of the game.
        if ((view && (!api(prisma)->IsHidden(view) || api(prisma)->HasFocus(view))) || (ui && ui->GameIsPaused()) ||
            api(prisma)->HasAnyActiveFocus() || (argChatOpening != 0 && !PushToTalk::gameInForeground())) {
            argClearSince.reset();
            return;
        }
        // A capture must not start on the first check that finds the game running: the menu may
        // still be on the screen. Soulgaze waits for a second such check a set time later on the
        // clock, so two checks run in one frame do not count. This lowers the chance of capturing
        // the menu; it cannot show that a frame without it was drawn. The chat needs no such wait.
        if (!argToChat) {
            if (!argClearSince) {
                argClearSince = now;
                return;
            }
            if (now - *argClearSince < SETTLE_SEPARATION) {
                return;
            }
        }
        // The game runs again. Whoever would answer now is compared with the NPC of the opening:
        // Soulgaze needs that very actor. The chat keeps its own choice when the narrator or the
        // assistant is addressed, when the menu found nobody or when nobody would answer now; only
        // another actor than the one the menu was opened for is refused.
        // Capture Visual Description is of the place, so it needs no NPC and nobody is compared.
        const bool isPlace = !argToChat && handoffCapture == ManualCapture::Subject::Place;
        std::string problem;
        const auto current = DialogueRequests::prepareTarget(problem);
        const bool isSame = argListener && current && isSameListener(*argListener, *current);
        const bool npcAddressed = !NarratorDialogue::isTarget(argSession) && !AssistantDialogue::isTarget(argSession);
        const bool isChanged = argToChat ? (argListener && current && !isSame && npcAddressed) : (!isSame && !isPlace);
        handoff.fetch_add(1);
        if (isChanged) {
            spdlog::info("{}_handoff_dropped to={} reason=target_changed listener={:08X}", argFrom, name,
                argListener ? argListener->listenerId : 0);
            RE::DebugNotification(argToChat ? "CHIM: the chat target changed; the chat was not opened."
                                            : "CHIM: the Soulgaze target changed; nothing was captured.", nullptr, false);
            return;
        }
        if (argToChat) {
            // The chat opens as it does from the CHIM menu, with its own checks and its own target.
            if (!ChatView::openFromWindow(handoffChatMode)) {
                spdlog::warn("{}_handoff_failed to=chat reason=chat_refused", argFrom);
                RE::DebugNotification(unavailable, nullptr, false);
            }
            return;
        }
        PushToTalk::get().cancel("soulgaze");
        if (handoffCapture) {
            // The chat's capture actions store a look; ManualCapture checks the pinned actor again itself.
            ManualCapture::get().start(*handoffCapture, isPlace ? nullptr : argListener);
            return;
        }
        // Started as the Soulgaze key does, with the pinned listener of the opening as the one who
        // must still answer. Soulgaze says so itself when it is busy or blocked, and the pinned actor
        // is checked once more before the scene is sent.
        Soulgaze::get().onKeyDown(DialogueRequests::sendScene, argListener);
    }

    void SettingsView::save(const nlohmann::json& argCommand) {
        // Two saves exist: the chat model mode, and the profile of the target this opening read. One
        // save is in flight at a time, also across a close, and nothing is sent for a value whose
        // last save has an unknown outcome.
        const auto serial = write;
        if (pendingWrite != 0) {
            sendSaveResult(serial, "busy");
            return;
        }
        if (!WRITE_AVAILABLE) {
            sendSaveResult(serial, "unavailable");
            return;
        }
        const auto kind = textOf(argCommand, "kind");
        const auto newMode = textOf(argCommand, "mode");
        const auto profile = recordId(member(argCommand, "profile"));
        const bool isModeSave = kind == "mode";
        std::string path;
        Json body;
        if (isModeSave && modeKnown && isMode(newMode)) {
            // The server changes the mode only while the value this opening read is still stored.
            path = std::string(EDIT_PATH) + "config/" + MODE_KEY;
            body = {{"present", true}, {"value", newMode}, {"expected", {{"present", modeStored}, {"value", modeStored ? Json(mode) : Json()}}}};
        } else if (kind == "assign" && targetKnown && !targetLocked && targetCharacter > 0 && profile && slotProfiles.contains(*profile)) {
            // Only the profile column is sent; the NPC's other values and metadata are not touched.
            // The server does not compare the previous profile: the last save wins.
            path = std::string(EDIT_PATH) + "npc/" + std::to_string(targetCharacter);
            body = {{"profile_id", *profile}};
        } else {
            sendSaveResult(serial, "invalid");
            return;
        }
        const auto owner = isModeSave ? std::string("mode") : targetOwner();
        if (isFenced(owner)) {
            sendSaveResult(serial, "unreconciled");
            return;
        }
        // Everything the answer is judged by is copied now; the worker reads these copies and
        // nothing else. The send check holds the admission number and page load of this moment.
        const auto token = ++lastWriteToken;
        const auto character = targetCharacter;
        const auto assigned = profile.value_or(0);
        const auto originPage = generation;
        const auto admitted = admission.load();
        pendingWrite = token;
        pendingOpening = opening;
        pendingSerial = serial;
        const bool queued = queueWrite(path, std::move(body),
            [token, owner, isModeSave, newMode, character, assigned](const ApiResponse& argResponse) {
                // The answer must be the record this save changed, holding the value it sent. The
                // setting answer has no owner besides its key; the NPC answer names the NPC.
                const auto& item = member(argResponse.body, "item");
                const bool acknowledged = isModeSave
                    ? textOf(item, "key") == MODE_KEY && member(item, "value") == newMode && textOf(item, "source") == "global"
                    : recordId(member(item, "character_id")) == character && recordId(member(item, "profile_id")) == assigned;
                const auto* outcome = outcomeOf(argResponse, acknowledged);
                const int status = argResponse.status;
                ViewSupport::onGameThread([token, owner, outcome, status, stored = isModeSave ? newMode : std::string()]() {
                    finishWrite(token, outcome, owner, stored, status);
                });
            },
            session.localEpoch,
            [admitted, originPage]() { return admission.load() == admitted && latestGeneration.load() == originPage; });
        if (!queued) {
            pendingWrite = 0;
            sendSaveResult(serial, "not_sent");
        }
    }

    void SettingsView::finishWrite(std::uint64_t argToken, const char* argOutcome, const std::string& argOwner,
        const std::string& argNewMode, int argStatus) {
        // The fence is set whether or not the menu is still there: an unconfirmed save stays
        // unconfirmed after a close. The page is told only in the opening the save was made in; a
        // close, a page reload and a load each end that opening, so one comparison covers them.
        if (argToken != pendingWrite) {
            return;
        }
        const auto serial = pendingSerial;
        const auto originOpening = pendingOpening;
        pendingWrite = 0;
        const std::string_view outcome = argOutcome;
        if (outcome == "unknown") {
            fence(argOwner, originOpening);
        }
        if (!isOpen || opening != originOpening || generation != latestGeneration.load() || !LoadEpoch::matches(session)) {
            spdlog::info("actions_menu_save_answer_unshown outcome={} status={}", argOutcome, argStatus);
            return;
        }
        if (outcome == "saved" && !argNewMode.empty()) {
            mode = argNewMode;
            modeStored = true;
        }
        sendSaveResult(serial, argOutcome);
    }

    bool SettingsView::queueWrite(const std::string& argPath, nlohmann::json argBody, ApiClient::Callback argCallback,
        std::uint64_t argEpoch, std::function<bool()> argCanSend) {
        // Close, record changes and load changes withdraw pending saves before they reach the server.
        return ApiClient::get().patch(argPath, std::move(argBody), std::move(argCallback), argEpoch, std::move(argCanSend));
    }

    void SettingsView::fence(const std::string& argOwner, std::uint64_t argOpening) {
        // Bounded: when the list is full, everything is fenced instead of forgetting one.
        if (!fences.contains(argOwner) && fences.size() >= MAX_FENCES) {
            fenceOverflow = true;
            spdlog::error("actions_menu_fence_overflow");
            return;
        }
        fences[argOwner] = argOpening;
        spdlog::warn("actions_menu_save_unconfirmed owner={}", argOwner);
    }

    bool SettingsView::isFenced(const std::string& argOwner) {
        return fenceOverflow || fences.contains(argOwner);
    }

    void SettingsView::reconcile(const std::string& argOwner) {
        // Requests are sent one at a time in order, so a read of a later opening was sent after the
        // fenced save was answered or given up. A read of the save's own opening proves nothing.
        const auto found = fences.find(argOwner);
        if (found != fences.end() && opening > found->second && pendingWrite == 0) {
            fences.erase(found);
        }
    }

    std::string SettingsView::targetOwner() {
        return targetCharacter > 0 ? "npc:" + std::to_string(targetCharacter) : std::string();
    }

    void SettingsView::sendState(const char* argStatus, const nlohmann::json& argData) {
        // Receipts travel as text, because JavaScript numbers lose precision above 2^53.
        if (!prisma || !view || !compatible || generation != latestGeneration.load()) {
            return;
        }
        // "write" lets a reloaded page continue the save numbers. "fenced" names what cannot be saved
        // until a later opening reads it well. "actions" says which handoffs this opening offers; they
        // do not depend on the server, so every state carries them.
        const auto owner = targetOwner();
        const bool offersSoulgaze = isOpen && openingListener && soulgazeProblem.empty();
        // Narrator and Director open the chat in that mode; Halt needs only the menu; Wait and Follow need
        // the registered NPC the menu opened on and companion orders in this game.
        const bool offersOrders = isOpen && static_cast<bool>(openingTarget) && CompanionOrders::get().isAvailable();
        const auto actions = Json{{"chat", isOpen}, {"soulgaze", offersSoulgaze}, {"soulgazeReason", soulgazeProblem},
            {"listener", offersSoulgaze ? Text::limit(openingListener->listenerName, MAX_LABEL_LENGTH) : std::string()},
            {"narrator", isOpen && narratorProblem.empty()}, {"narratorReason", narratorProblem}, {"director", isOpen}, {"halt", isOpen},
            {"orders", offersOrders},
            {"ordersReason", offersOrders ? std::string() : std::string("Companion orders are unavailable for this NPC in this game.")}};
        const auto state = Json{{"opening", std::to_string(opening)}, {"write", std::to_string(write)}, {"status", argStatus},
            {"canSave", WRITE_AVAILABLE}, {"fenced", {{"mode", isFenced("mode")}, {"target", !owner.empty() && isFenced(owner)}}},
            {"actions", actions}, {"data", argData}}
                               .dump(-1, ' ', false, Json::error_handler_t::replace);
        api(prisma)->InteropCall(view, SET_STATE_FUNCTION, state.c_str());
    }

    void SettingsView::sendSaveResult(std::uint64_t argWrite, const char* argOutcome) {
        // The page matches the answer to the save it sent by the opening and the save's number.
        if (!prisma || !view || !compatible || generation != latestGeneration.load()) {
            return;
        }
        const auto result = Json{{"opening", std::to_string(opening)}, {"write", std::to_string(argWrite)}, {"outcome", argOutcome}}.dump();
        api(prisma)->InteropCall(view, SAVE_RESULT_FUNCTION, result.c_str());
    }

    void SettingsView::close() {
        // The page's receipt is retired before it is hidden, so a late answer cannot fill it again.
        // A save still waiting in the queue is withdrawn by the new admission number. One already
        // sent cannot be recalled: it stays the save in flight, and finishWrite() fences its value
        // unless the answer confirms or refuses it.
        if (pendingWrite != 0) {
            spdlog::warn("actions_menu_closed_during_save");
        }
        sendState("closed");
        ++opening;
        admission.fetch_add(1);
        // A handoff still waiting belongs to an earlier close and is dropped here.
        handoff.fetch_add(1);
        if (prisma && view) {
            api(prisma)->Unfocus(view);
            api(prisma)->Hide(view);
        }
        isOpen = false;
        session = {};
        openingListener.reset();
        soulgazeProblem.clear();
        openingTarget = RE::ActorHandle();
        narratorProblem.clear();
        targetName.clear();
        targetCharacter = 0;
        modeKnown = false;
        modeStored = false;
        mode.clear();
        targetKnown = false;
        targetLocked = false;
        slotProfiles.clear();
    }

    void SettingsView::onGameEnding() {
        // Called through the existing save invalidation on the game thread.
        close();
    }
}
