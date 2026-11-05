// Book reads. See BookReads.h.

#include "features/books/BookReads.h"

#include "core/Text.h"
#include "features/context/ActionEvents.h"
#include "features/context/ContextEvents.h"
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
        if (title.empty() || !SaveState::isTimelineReady() || SaveState::playthroughId().empty()) {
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
            {"gametm", ContextEvents::currentGametm()}, {"read_from", fromWorld ? "world" : "inventory"}, {"book", std::move(details)}};
        if (ApiClient::get().post(READ_PATH, std::move(body), onRecorded)) {
            spdlog::info("book_read_queued title=\"{}\" read_from={}", title, fromWorld ? "world" : "inventory");
        }

        // The context only needs the title; the text stays on the server.
        ActionEvents::onBookRead(book, fromWorld);
    }

    void BookReads::onRecorded(const ApiResponse& argResponse) {
        // Nothing waits for the answer: a lost read only means the server does not know the text.
        if (argResponse.status != 200 || !argResponse.body.is_object()) {
            spdlog::warn("book_read_failed status={} error={} answer={}", argResponse.status, argResponse.error, argResponse.body.dump());
            return;
        }
        spdlog::info("book_read_recorded book_id={} first_read={}", argResponse.body.value("book_id", nlohmann::json()).dump(),
            argResponse.body.value("first_read", nlohmann::json()).dump());
    }
}
