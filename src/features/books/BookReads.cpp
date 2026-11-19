// Book reads. See BookReads.h.

#include "features/books/BookReads.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/context/ContextEvents.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace chim {
    void BookReads::onBookMenuOpened() {
        // The UI event only says the menu opened; the book is read in a task so the menu's target is set.
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            spdlog::error("book_read_skipped reason=no_task_interface");
            return;
        }
        tasks->AddTask([]() { reportOpenBook(); });
    }

    bool BookReads::onChatKey() {
        // The key belongs to the book while its menu is open, even when the summary cannot be sent: the
        // chat never opens over a book. The book itself was already sent when the menu opened, on the
        // same ordered queue, so the server knows its text before this request arrives.
        auto* ui = RE::UI::GetSingleton();
        if (!ui || !ui->IsMenuOpen(RE::BookMenu::MENU_NAME)) {
            return false;
        }
        const auto* book = RE::BookMenu::GetTargetForm();
        if (!book) {
            spdlog::warn("book_summary_skipped reason=no_target_book");
            return true;
        }
        if (DialogueRequests::sendBookSummary(ReferenceResolver::toRid(book->GetFormID()))) {
            spdlog::info("book_summary_queued title=\"{}\"", Text::from(book->GetName()));
        }
        return true;
    }

    void BookReads::reportOpenBook() {
        // The menu has a target reference only for a book read where it lies; from the inventory there is
        // none. The server only accepts reads for the playthrough it follows, so nothing is sent while a
        // save is still loading.
        auto* book = RE::BookMenu::GetTargetForm();
        if (!book) {
            spdlog::warn("book_read_skipped reason=no_target_book");
            return;
        }
        const bool fromWorld = RE::BookMenu::GetTargetReference() != nullptr;
        const auto title = Text::from(book->GetName());
        // Read once: a revoke after this check must still withdraw the queued read.
        const auto originEpoch = LoadEpoch::ready();
        if (title.empty() || originEpoch == 0 || SaveState::playthroughId().empty()) {
            return;
        }

        RE::BSString content;
        book->GetDescription(content, book);
        nlohmann::json details = {{"rid", ReferenceResolver::toRid(book->GetFormID())}, {"kind", book->IsNoteScroll() ? "note" : "book"},
            {"title", title}, {"content", Text::limit(Text::from(content.c_str()), MAX_CONTENT_LENGTH)}};
        if (book->TeachesSpell()) {
            if (const auto* spell = book->GetSpell()) {
                details["teaches_spell"] = Text::from(spell->GetName());
            }
        } else if (book->TeachesSkill()) {
            details["teaches_skill"] = std::to_string(book->GetSkill());
        }
        nlohmann::json body = {{"type", "book.read"}, {"playthrough_id", SaveState::playthroughId()}, {"gamets", SaveState::currentGamets()},
            {"gametm", ContextEvents::currentGametm()}, {"read_from", fromWorld ? "world" : "inventory"}, {"party", ContextEvents::party()},
            {"book", std::move(details)}};
        if (ApiClient::get().post(READ_PATH, std::move(body), onRecorded, originEpoch)) {
            spdlog::info("book_read_queued title=\"{}\" read_from={}", title, fromWorld ? "world" : "inventory");
        }
    }

    void BookReads::onRecorded(const ApiResponse& argResponse) {
        // Nothing waits for the answer: a lost read is only missing from the server and the NPCs' context.
        if (argResponse.withdrawn) {
            return;
        }
        if (argResponse.status != 200 || !argResponse.body.is_object()) {
            spdlog::warn("book_read_failed status={} error={} answer={}", argResponse.status, argResponse.error, argResponse.body.dump());
            return;
        }
        spdlog::info("book_read_recorded book_id={} event_id={}", argResponse.body.value("book_id", nlohmann::json()).dump(),
            argResponse.body.value("event_id", nlohmann::json()).dump());
    }
}
