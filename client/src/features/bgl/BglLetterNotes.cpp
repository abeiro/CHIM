// Letters from Background Life NPCs to the player, carried by the vanilla courier. See BglLetterNotes.h.

#include "features/bgl/BglLetterNotes.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "skyrim/GameTask.h"
#include "skyrim/Papyrus.h"

#include <format>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace chim {
    namespace {
        // The string field argKey of argParams when it is 1 to argMax bytes long, else empty.
        std::string textOf(const nlohmann::json& argParams, const char* argKey, std::size_t argMax) {
            const auto found = argParams.find(argKey);
            if (found == argParams.end() || !found->is_string()) {
                return {};
            }
            auto value = found->get<std::string>();
            return value.size() <= argMax ? value : std::string();
        }

        // The positive letter_id of argParams, or 0.
        std::int64_t letterIdOf(const nlohmann::json& argParams) {
            const auto found = argParams.find("letter_id");
            if (found == argParams.end() || !found->is_number_integer()) {
                return 0;
            }
            const auto value = found->get<std::int64_t>();
            return value > 0 ? value : 0;
        }

        // True when argParams names the load being played.
        bool currentLoad(const nlohmann::json& argParams) {
            const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
            return session && session->sessionId == textOf(argParams, "session_id", BglLetterNotes::MAX_ID) &&
                   session->playthroughId == textOf(argParams, "playthrough_id", BglLetterNotes::MAX_ID);
        }

        // The Skyrim.esm form argLocalId as type T, or nullptr.
        template <class T>
        T* skyrimForm(RE::FormID argLocalId) {
            auto* data = RE::TESDataHandler::GetSingleton();
            return data ? data->LookupForm<T>(argLocalId, "Skyrim.esm") : nullptr;
        }

        // A stable file name for a title: FNV-1a of its folded form, as 16 hex digits.
        std::string titleKey(const std::string& argTitle) {
            std::uint64_t hash = 14695981039346656037ULL;
            for (const unsigned char character : Text::folded(argTitle)) {
                hash = (hash ^ character) * 1099511628211ULL;
            }
            return std::format("{:016x}", hash);
        }
    }

    BglLetterNotes& BglLetterNotes::get() {
        // Heap allocated and never deleted: game tasks and Papyrus may still reference it while the process ends.
        static auto* instance = new BglLetterNotes();
        return *instance;
    }

    void BglLetterNotes::install() {
        // Notes and inventories are engine data, so both calls run on the game thread and keep their connection.
        RpcDispatcher::get().add(QUEUE_METHOD, RpcDispatcher::Thread::BoundTask, queue);
        RpcDispatcher::get().add(STATUS_METHOD, RpcDispatcher::Thread::BoundTask, status);
    }

    RpcOutcome BglLetterNotes::queue(const nlohmann::json& argParams) {
        // 1. The call is checked whole, and only the load being played may send a letter.
        // 2. The text is stored first, so the note can always be read once the player has it.
        // 3. A note already with the player or the courier, or one being handed over, is never placed again.
        const auto letterId = letterIdOf(argParams);
        const auto title = textOf(argParams, "title", MAX_TITLE_BYTES);
        const auto body = textOf(argParams, "body", MAX_BODY_BYTES);
        if (letterId == 0 || title.empty() || body.empty() || Text::folded(title).empty()) {
            return RpcOutcome::failure("bad_params", "The call needs letter_id, title and body.");
        }
        if (!currentLoad(argParams)) {
            return RpcOutcome::failure("wrong_session", "The call is for another load than the one being played.");
        }
        if (!writeFile(textPath(title), body) || !writeFile(titlePath(letterId), title)) {
            return RpcOutcome::failure("storage_failed", "The letter's text could not be stored.");
        }

        auto&      notes = get();
        const auto sessionId = textOf(argParams, "session_id", MAX_ID);
        auto*      container = skyrimForm<RE::TESObjectREFR>(COURIER_CONTAINER);
        const bool placed = holds(RE::PlayerCharacter::GetSingleton(), title) || holds(container, title);
        std::string token;
        {
            std::lock_guard lock(notes.lettersMutex);
            auto&           letter = notes.letters[letterId];
            const bool      sent = letter.sessionId == sessionId && !letter.failed;
            if (!placed && !sent) {
                letter = Letter{sessionId, title, std::format("letter-note-{}", notes.nextToken++), false, false};
                token = letter.token;
            }
        }
        auto* note = skyrimForm<RE::TESObjectBOOK>(NOTE_BOOK);
        if (!token.empty() && (!note || !Papyrus::letterNoteToCourier(note, title, token))) {
            notes.onHandOffFailed(token, note ? "helper_not_queued" : "no_note_book");
        } else if (!token.empty()) {
            spdlog::info("bgl_letter_note_queued letter={} token={}", letterId, token);
        }
        return RpcOutcome::success(answer(argParams, letterId, title));
    }

    RpcOutcome BglLetterNotes::status(const nlohmann::json& argParams) {
        // The title comes from this process, or from the file written when the letter was queued.
        const auto letterId = letterIdOf(argParams);
        if (letterId == 0) {
            return RpcOutcome::failure("bad_params", "The call needs letter_id.");
        }
        if (!currentLoad(argParams)) {
            return RpcOutcome::failure("wrong_session", "The call is for another load than the one being played.");
        }
        std::string title;
        {
            auto&           notes = get();
            std::lock_guard lock(notes.lettersMutex);
            const auto      found = notes.letters.find(letterId);
            title = found == notes.letters.end() ? std::string() : found->second.title;
        }
        if (title.empty()) {
            title = readFile(titlePath(letterId)).value_or(std::string());
        }
        return RpcOutcome::success(answer(argParams, letterId, title));
    }

    nlohmann::json BglLetterNotes::answer(const nlohmann::json& argParams, std::int64_t argLetterId, const std::string& argTitle) {
        // Only what the inventories show now is claimed: the player holding the note is the delivery,
        // the courier's container holding it is the handoff. An unknown title claims neither.
        const bool playerHolding = !argTitle.empty() && holds(RE::PlayerCharacter::GetSingleton(), argTitle);
        const bool courierHolding = !playerHolding && !argTitle.empty() && holds(skyrimForm<RE::TESObjectREFR>(COURIER_CONTAINER), argTitle);
        return {{"playthrough_id", argParams.value("playthrough_id", "")}, {"session_id", argParams.value("session_id", "")}, {"letter_id", argLetterId},
            {"receipt", playerHolding ? "observed" : "queued"}, {"observed_delivery", playerHolding}, {"player_holding", playerHolding},
            {"courier_holding", courierHolding}};
    }

    bool BglLetterNotes::holds(RE::TESObjectREFR* argReference, const std::string& argTitle) {
        // Every stack of the note is compared by its own name, so several letters in one inventory stay apart.
        auto* note = skyrimForm<RE::TESObjectBOOK>(NOTE_BOOK);
        if (!argReference || !note) {
            return false;
        }
        const auto wanted = Text::folded(argTitle);
        auto       inventory = argReference->GetInventory([note](RE::TESBoundObject& argObject) { return &argObject == note; });
        const auto found = inventory.find(note);
        if (found == inventory.end() || found->second.first <= 0 || !found->second.second || !found->second.second->extraLists) {
            return false;
        }
        for (auto* extraList : *found->second.second->extraLists) {
            const char* name = extraList ? extraList->GetDisplayName(note) : nullptr;
            if (name && Text::folded(name) == wanted) {
                return true;
            }
        }
        return false;
    }

    bool BglLetterNotes::storeText(const std::string& argTitle, const std::string& argBody) {
        // The same file a Background Life letter of that title uses, so the read path shows it unchanged.
        return !argBody.empty() && !Text::folded(argTitle).empty() && writeFile(textPath(argTitle), argBody);
    }

    std::string BglLetterNotes::openBookTitle(RE::TESObjectBOOK& argBook) {
        // From the world the reference carries the name; from the inventory, the entry selected when the
        // book was opened does. Any other source falls back to the book's own name.
        if (const auto reference = RE::BookMenu::GetTargetReference()) {
            return Text::from(reference->GetDisplayFullName());
        }
        auto* ui = RE::UI::GetSingleton();
        auto  menu = ui && ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME) ? ui->GetMenu<RE::InventoryMenu>() : RE::GPtr<RE::InventoryMenu>{};
        auto* list = menu ? menu->GetRuntimeData().itemList : nullptr;
        auto* item = list ? list->GetSelectedItem() : nullptr;
        auto* entry = item ? item->data.objDesc : nullptr;
        if (entry && entry->object == &argBook) {
            if (const char* name = entry->GetDisplayName()) {
                return Text::from(name);
            }
        }
        return Text::from(argBook.GetName());
    }

    BglLetterNotes::Opening BglLetterNotes::onBookOpened(RE::TESObjectBOOK& argBook, const std::string& argTitle, std::string& argBody) {
        // The reopen this plugin asked for shows the letter: it is the read to report. A first opening of
        // a letter note closes the menu and waits for onBookMenuClosed().
        const auto* note = skyrimForm<RE::TESObjectBOOK>(NOTE_BOOK);
        if (!note || &argBook != note) {
            reopening = false;
            return Opening::OTHER;
        }
        const auto body = readFile(textPath(argTitle));
        if (!body) {
            reopening = false;
            return Opening::OTHER;
        }
        if (reopening) {
            reopening = false;
            argBody = *body;
            return Opening::LETTER;
        }
        const auto reference = RE::BookMenu::GetTargetReference();
        pendingReopen = Reopen{reference ? reference->GetFormID() : 0, argBook.GetFormID(), bookText(argTitle, *body)};
        if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
            queue->AddMessage(RE::BookMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
        }
        spdlog::info("bgl_letter_note_reopening title=\"{}\"", argTitle);
        return Opening::REPLACING;
    }

    void BglLetterNotes::onBookMenuClosed() {
        // The menu must be fully closed before it can open again, so the reopen runs as a game task.
        if (!pendingReopen) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            pendingReopen.reset();
            return;
        }
        GameTask::add(tasks, [this]() {
            if (!pendingReopen) {
                return;
            }
            const auto reopen = std::move(*pendingReopen);
            pendingReopen.reset();
            auto* book = RE::TESForm::LookupByID<RE::TESObjectBOOK>(reopen.bookId);
            auto* reference = reopen.referenceId ? RE::TESForm::LookupByID<RE::TESObjectREFR>(reopen.referenceId) : nullptr;
            if (!book) {
                return;
            }
            const RE::NiPoint3  position = reference ? reference->GetPosition() : RE::NiPoint3{};
            const RE::NiMatrix3 rotation = reference ? RE::NiMatrix3(reference->GetAngle()) : RE::NiMatrix3{};
            const float         scale = reference ? reference->GetScale() : 1.0f;
            // The engine keeps a reference to the description while the menu is open, so it outlives this task.
            shownDescription = std::make_unique<RE::BSString>(reopen.description.c_str());
            reopening = true;
            // CommonLibSSE-NG 20.1.0 declares BookMenu::OpenBookMenu without defining it, so the engine function is called here.
            using OpenBookMenu = void(const RE::BSString&, const RE::ExtraDataList*, RE::TESObjectREFR*, RE::TESObjectBOOK*,
                const RE::NiPoint3&, const RE::NiMatrix3&, float, bool);
            static REL::Relocation<OpenBookMenu> openBookMenu{RELOCATION_ID(50122, 51053)};
            openBookMenu(*shownDescription, nullptr, reference, book, position, rotation, scale, true);
        });
    }

    void BglLetterNotes::onHandedOff(const std::string& argToken) {
        // Only the token's own letter is marked; the answer itself is read from the inventories.
        std::lock_guard lock(lettersMutex);
        for (auto& [letterId, letter] : letters) {
            if (letter.token == argToken) {
                letter.handedOff = true;
                spdlog::info("bgl_letter_note_handed_off letter={} token={}", letterId, argToken);
            }
        }
    }

    void BglLetterNotes::onHandOffFailed(const std::string& argToken, const std::string& argReason) {
        // A failed handoff lets the server's next queue call place the note again.
        std::lock_guard lock(lettersMutex);
        for (auto& [letterId, letter] : letters) {
            if (letter.token == argToken) {
                letter.failed = true;
                spdlog::warn("bgl_letter_note_failed letter={} token={} reason={}", letterId, argToken, argReason);
            }
        }
    }

    std::filesystem::path BglLetterNotes::folder() {
        // Next to the plugin's other data, so it survives loads and restarts.
        return std::filesystem::path("Data") / "SKSE" / "Plugins" / "CHIM" / "letters";
    }

    std::filesystem::path BglLetterNotes::textPath(const std::string& argTitle) {
        // One file per title: the note carries only its name.
        return folder() / (titleKey(argTitle) + ".txt");
    }

    std::filesystem::path BglLetterNotes::titlePath(std::int64_t argLetterId) {
        // One file per letter, so a status read after a restart still knows which note to look for.
        return folder() / std::format("id-{}.txt", argLetterId);
    }

    bool BglLetterNotes::writeFile(const std::filesystem::path& argPath, const std::string& argText) {
        // The folder is created on first use; an error is logged and reported to the caller.
        std::error_code error;
        std::filesystem::create_directories(argPath.parent_path(), error);
        std::ofstream output(argPath, std::ios::binary | std::ios::trunc);
        if (error || !output) {
            spdlog::warn("bgl_letter_note_store_failed path={} error={}", argPath.string(), error.message());
            return false;
        }
        output.write(argText.data(), static_cast<std::streamsize>(argText.size()));
        return static_cast<bool>(output);
    }

    std::optional<std::string> BglLetterNotes::readFile(const std::filesystem::path& argPath) {
        // A missing or empty file reads as nothing.
        std::ifstream input(argPath, std::ios::binary);
        if (!input) {
            return std::nullopt;
        }
        std::ostringstream content;
        content << input.rdbuf();
        auto text = content.str();
        return text.empty() ? std::nullopt : std::optional(std::move(text));
    }

    std::string BglLetterNotes::bookText(const std::string& argTitle, const std::string& argBody) {
        // The book menu reads its own markup, so the letter's characters that start markup are escaped.
        const auto escape = [](const std::string& argText) {
            std::string result;
            result.reserve(argText.size());
            for (const char character : argText) {
                switch (character) {
                    case '<': result += "&lt;"; break;
                    case '>': result += "&gt;"; break;
                    case '&': result += "&amp;"; break;
                    case '\r': break;
                    default: result += character;
                }
            }
            return result;
        };
        return "<p align='center'>" + escape(argTitle) + "</p>\n\n" + escape(argBody);
    }
}
