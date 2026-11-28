// The NPC activation choice box. See NpcActivationChoice.h.

#include "features/npcs/NpcActivationChoice.h"
#include "skyrim/GameTask.h"

#include "core/Text.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "ui/ConfirmationView.h"
#include "ui/InteractView.h"

#include <format>

namespace chim {
    namespace {
        constexpr auto BUTTON_AUTOMATIC = "Automatic";
        constexpr auto BUTTON_ALWAYS = "Always enabled";
        constexpr auto BUTTON_EXCLUDED = "Excluded";
        constexpr auto BUTTON_CANCEL = "Cancel";

        // Receives the box's answer on whatever thread the menu uses and only passes it on as plain data.
        class ChoiceBoxCallback final : public RE::IMessageBoxCallback {
        public:
            // Remembers which choice this box belongs to.
            explicit ChoiceBoxCallback(std::uint64_t argToken) : token(argToken) {
                unk0C = 0;
            }

            // SDK override: argMessage is the index of the pressed button.
            void Run(Message argMessage) override {
                NpcActivationChoice::queueAnswer(token, static_cast<std::int32_t>(argMessage));
            }

        private:
            std::uint64_t token;
        };

        // Shows argText as a HUD notice. Game thread.
        void notify(const std::string& argText) {
            spdlog::info("npc_activation_notice text=\"{}\"", argText);
            RE::DebugNotification(argText.c_str(), nullptr, false);
        }

        // Plain words for a definite refusal of a write; the server's own reason is only logged.
        std::string refusalText(const std::string& argReason) {
            if (argReason == "stale_load" || argReason == "stale_session" || argReason == "inactive_playthrough") {
                return "the game was saved or loaded after the box opened; press the choice key again";
            }
            if (argReason == "unsupported") {
                return "this server cannot save activation choices";
            }
            if (argReason == "runtime_reference") {
                return "it was created during play";
            }
            return "the server refused it";
        }

        // The NPC's readiness in this game, as a line of the box, without guessing the saved choice from it.
        // The reason is put in plain words; its log name and the server's detail are only logged.
        std::string readinessLine(RE::Actor* argActor) {
            const auto readiness = NpcRegistration::readiness(argActor);
            spdlog::info("npc_activation_box_readiness rid={} reason={} detail={}", readiness.rid, NpcRegistration::reasonName(readiness.reason),
                readiness.detail);
            switch (readiness.reason) {
                case NpcReadiness::Reason::READY:
                    return "This game: active and ready to talk";
                case NpcReadiness::Reason::EXCLUDED:
                    return "This game: excluded";
                case NpcReadiness::Reason::PREFERENCE_UNKNOWN:
                    return "This game: waiting for the saved choice to be confirmed";
                case NpcReadiness::Reason::NOT_REGISTERED:
                case NpcReadiness::Reason::NOT_SENT:
                case NpcReadiness::Reason::OTHER_SESSION:
                    return "This game: not registered yet";
                case NpcReadiness::Reason::WAITING:
                    return "This game: waiting for the server";
                case NpcReadiness::Reason::DISCONNECTED:
                    return "This game: not connected to the server";
                case NpcReadiness::Reason::REFUSED:
                case NpcReadiness::Reason::FAILED:
                case NpcReadiness::Reason::NOT_ACTIVE:
                    return "This game: not active";
                default:
                    return "This game: not ready";
            }
        }

        // True while the box may be shown: the game is not paused, and no confirmation or other message box
        // is open, as when the choice key was pressed. Game thread.
        bool boxAllowedNow() {
            auto* ui = RE::UI::GetSingleton();
            return ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) && !ConfirmationView::isVisible() && !InteractView::isVisible();
        }
    }

    void NpcActivationChoice::open(RE::Actor* argActor) {
        // 1. Refuse what cannot carry a lasting choice: no NPC, the player, an FF actor, an actor without a
        // plugin, a game build where the box was not qualified, or no ready session.
        // 2. One choice at a time: a choice of the ready session still open refuses a new one; one left
        // from an earlier session is forgotten.
        if (!argActor || argActor->IsPlayerRef()) {
            notify("CHIM: look at an NPC to choose how CHIM treats it.");
            return;
        }
        const auto name = Text::limit(Text::from(argActor->GetDisplayFullName()), NpcRegistration::MAX_NAME_LENGTH);
        if (ReferenceResolver::isRuntimeForm(argActor->GetFormID())) {
            notify(std::format("CHIM: {} was created during play, so no lasting choice can be saved for it. The activate key still works for this game.", name));
            return;
        }
        const auto key = NpcActivation::keyOf(argActor);
        if (!key) {
            notify(std::format("CHIM: {} is not from a loaded plugin whose file name CHIM can save choices for, so no lasting choice can be saved "
                               "for it.",
                name));
            return;
        }
        if (REL::Module::get().version() != BOX_RUNTIME) {
            notify("CHIM: the activation choice box is not available on this game version.");
            return;
        }
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session) {
            notify("CHIM is not connected to a game session yet.");
            return;
        }
        if (pending && LoadEpoch::matches(pending->session)) {
            notify("CHIM: finish the open activation choice first.");
            return;
        }
        pending.reset();

        Pending choice;
        choice.token = ++lastToken;
        choice.session = *session;
        choice.handle = argActor->GetHandle();
        choice.formId = argActor->GetFormID();
        choice.key = *key;
        choice.name = name;
        choice.resumeDiscovery = NpcActivation::savedFor(key->key).uncertain;
        const auto token = choice.token;
        pending = std::move(choice);
        if (!NpcActivation::readOne(*key, *session, [token](const NpcActivation::ReadResult& argResult) { onRead(token, argResult); })) {
            pending.reset();
            notify(std::format("CHIM: could not ask for the saved choice of {}. Nothing changed.", name));
            return;
        }
        spdlog::info("npc_activation_choice_opened token={} rid={}", token, key->rid);
    }

    void NpcActivationChoice::queueAnswer(std::uint64_t argToken, std::int32_t argButton) {
        // The box may answer on a UI thread; the choice state is only read on the game thread.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("npc_activation_answer_dropped token={} reason=no_task_interface", argToken);
            return;
        }
        GameTask::add(tasks, [argToken, argButton]() { onAnswer(argToken, argButton); });
    }

    void NpcActivationChoice::onRead(std::uint64_t argToken, const NpcActivation::ReadResult& argResult) {
        // The read belongs to this choice only while it is still waiting for it in the same session; the
        // box is shown only for the very actor the key was pressed on. A read that ends an uncertain choice
        // (a write whose answer never came, which may have saved Always enabled) lets the actor be found
        // again through the normal load path, which never repeats a SENT or failed attempt.
        if (!pending || pending->token != argToken || pending->stage != Stage::READING) {
            spdlog::info("npc_activation_read_dropped token={} reason=not_pending", argToken);
            return;
        }
        if (!LoadEpoch::matches(pending->session)) {
            spdlog::info("npc_activation_read_dropped token={} reason=load_changed", argToken);
            pending.reset();
            return;
        }
        const auto name = pending->name;
        const auto actor = liveActor(*pending);
        if (!actor) {
            pending.reset();
            notify(std::format("CHIM: {} is no longer here. Nothing changed.", name));
            return;
        }
        if (argResult.outcome != NpcActivation::ReadResult::Outcome::READ) {
            pending.reset();
            notify(argResult.outcome == NpcActivation::ReadResult::Outcome::UNSUPPORTED
                       ? std::string("CHIM: this server cannot save activation choices. Nothing changed.")
                       : std::format("CHIM: could not read the saved choice of {}. Nothing changed.", name));
            return;
        }
        pending->saved = argResult.value;
        pending->witness = argResult.witness;
        if (pending->resumeDiscovery && argResult.value != NpcActivation::Preference::EXCLUDED) {
            NpcRegistration::onActorLoaded(actor.get());
        }
        pending->stage = Stage::SHOWN;
        const auto body = std::format("{}\n\nSaved choice: {}\n{}\n\nAutomatic follows the CHIM settings. Always enabled lets CHIM manage this NPC in this "
                                      "playthrough. Excluded keeps it out of CHIM conversations in this playthrough.",
            name, label(argResult.value), readinessLine(actor.get()));
        // A menu may have opened while the read was on its way; the box is not put over it.
        if (!boxAllowedNow()) {
            pending.reset();
            notify("CHIM: a menu is open, so the activation choice box was not shown. Nothing changed.");
            return;
        }
        if (!showBox(body, argToken)) {
            pending.reset();
            notify("CHIM: the activation choice box could not be shown. Nothing changed.");
        }
    }

    void NpcActivationChoice::onAnswer(std::uint64_t argToken, std::int32_t argButton) {
        // 1. Only the box of the open choice counts, once: it moves on to WRITING before anything else, so
        // a second answer finds nothing to do.
        // 2. Cancel, the saved value itself, a newer session or another actor change nothing.
        if (!pending || pending->token != argToken || pending->stage != Stage::SHOWN) {
            spdlog::info("npc_activation_answer_dropped token={} button={} reason=not_pending", argToken, argButton);
            return;
        }
        pending->stage = Stage::WRITING;
        const auto name = pending->name;
        if (argButton != ANSWER_AUTOMATIC && argButton != ANSWER_ALWAYS && argButton != ANSWER_EXCLUDED) {
            pending.reset();
            notify("CHIM: nothing changed.");
            return;
        }
        if (!LoadEpoch::matches(pending->session)) {
            spdlog::info("npc_activation_answer_dropped token={} reason=load_changed", argToken);
            pending.reset();
            return;
        }
        if (!liveActor(*pending)) {
            pending.reset();
            notify(std::format("CHIM: {} is no longer here. Nothing changed.", name));
            return;
        }
        const auto value = argButton == ANSWER_ALWAYS     ? NpcActivation::Preference::ALWAYS
                           : argButton == ANSWER_EXCLUDED ? NpcActivation::Preference::EXCLUDED
                                                          : NpcActivation::Preference::AUTOMATIC;
        const auto previous = pending->saved;
        if (value == previous) {
            pending.reset();
            notify(std::format("CHIM: {} is already {}. Nothing changed.", name, label(value)));
            return;
        }
        const auto queued = NpcActivation::write(pending->key, pending->session, pending->witness, previous, value,
            [argToken, previous, value](const NpcActivation::WriteResult& argResult) { onWritten(argToken, previous, value, argResult); });
        if (!queued) {
            pending.reset();
            notify(std::format("CHIM: could not send the choice for {}. Nothing changed.", name));
        }
    }

    void NpcActivationChoice::onWritten(std::uint64_t argToken, NpcActivation::Preference argPrevious, NpcActivation::Preference argValue,
        const NpcActivation::WriteResult& argResult) {
        // The choice ends here whatever the answer. A saved change that may let the NPC register is passed
        // to NpcRegistration only for the same live actor in the same session; an actor that left registers
        // through the normal path when it loads again.
        if (!pending || pending->token != argToken || pending->stage != Stage::WRITING) {
            spdlog::info("npc_activation_write_dropped token={} reason=not_pending", argToken);
            return;
        }
        const auto choice = std::move(*pending);
        pending.reset();
        if (!LoadEpoch::matches(choice.session)) {
            spdlog::info("npc_activation_write_dropped token={} reason=load_changed", argToken);
            return;
        }
        switch (argResult.outcome) {
            case NpcActivation::WriteResult::Outcome::SAVED:
                notify(std::format("CHIM: {} is now {} in this playthrough.", choice.name, label(argValue)));
                if (const auto actor = liveActor(choice);
                    actor && (argValue == NpcActivation::Preference::ALWAYS || argPrevious == NpcActivation::Preference::EXCLUDED)) {
                    NpcRegistration::refreshRegistration(actor.get());
                }
                break;
            case NpcActivation::WriteResult::Outcome::NOT_CHANGED:
                notify(std::format("CHIM: the choice for {} was not saved ({}). Nothing changed.", choice.name, refusalText(argResult.reason)));
                break;
            case NpcActivation::WriteResult::Outcome::CONFLICT:
                notify(std::format("CHIM: the saved choice for {} changed meanwhile, so nothing was written. Press the choice key to see it.", choice.name));
                break;
            case NpcActivation::WriteResult::Outcome::UNKNOWN:
                notify(std::format("CHIM: could not confirm the choice for {}. It cannot talk through CHIM until you check it with the choice key.",
                    choice.name));
                break;
        }
    }

    RE::NiPointer<RE::Actor> NpcActivationChoice::liveActor(const Pending& argPending) {
        // The handle must still resolve to the same reference that owns the FormID, so a replaced or
        // deleted reference never receives the choice made for another. The actor must also be alive,
        // enabled and loaded, as for readiness(). The returned counted pointer keeps it alive while used.
        const auto reference = argPending.handle.get();
        auto*      actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (!actor || actor->GetFormID() != argPending.formId || RE::TESForm::LookupByID<RE::Actor>(argPending.formId) != actor || actor->IsDeleted() ||
            actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded()) {
            return {};
        }
        return RE::NiPointer<RE::Actor>(actor);
    }

    bool NpcActivationChoice::showBox(const std::string& argBody, std::uint64_t argToken) {
        // The same factory box as ConfirmedTrading: one handed out with buttons already set is not the
        // qualified one and is refused. Cancel is last, so the box's own cancel input lands on it.
        auto*       factory = RE::MessageDataFactoryManager::GetSingleton();
        const auto* strings = RE::InterfaceStrings::GetSingleton();
        const auto* creator = factory && strings ? factory->GetCreator<RE::MessageBoxData>(strings->messageBoxData) : nullptr;
        auto*       box = creator ? creator->Create() : nullptr;
        if (!box) {
            spdlog::error("npc_activation_box_refused token={} reason=factory_unavailable", argToken);
            return false;
        }
        if (!box->buttonText.empty()) {
            creator->Destroy(box);
            spdlog::error("npc_activation_box_refused token={} reason=default_buttons", argToken);
            return false;
        }
        box->bodyText = RE::BSString(argBody.c_str());
        box->buttonText.push_back(RE::BSString(BUTTON_AUTOMATIC));
        box->buttonText.push_back(RE::BSString(BUTTON_ALWAYS));
        box->buttonText.push_back(RE::BSString(BUTTON_EXCLUDED));
        box->buttonText.push_back(RE::BSString(BUTTON_CANCEL));
        box->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>(new ChoiceBoxCallback(argToken));
        box->QueueMessage();
        spdlog::info("npc_activation_box_shown token={}", argToken);
        return true;
    }

    const char* NpcActivationChoice::label(NpcActivation::Preference argValue) {
        // The same words as the box's buttons.
        switch (argValue) {
            case NpcActivation::Preference::ALWAYS:
                return BUTTON_ALWAYS;
            case NpcActivation::Preference::EXCLUDED:
                return BUTTON_EXCLUDED;
            case NpcActivation::Preference::AUTOMATIC:
                break;
        }
        return BUTTON_AUTOMATIC;
    }
}
