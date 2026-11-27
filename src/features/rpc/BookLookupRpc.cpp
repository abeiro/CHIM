// Resolves an already-held book and copies its text for the server on the game thread.
// An optional base FormID narrows that search to one held book or note.
#include "features/rpc/BookLookupRpc.h"

#include "core/LoadEpoch.h"
#include "core/Text.h"
#include "features/references/ReferenceResolver.h"
#include "features/rpc/RpcDispatcher.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace chim {
    namespace {
        constexpr std::size_t MAX_TITLE_BYTES = 512;
        constexpr std::size_t MAX_CONTENT_BYTES = 200000;
        constexpr std::size_t MAX_INVENTORY_ENTRIES = 4096;

        struct Match {
            RE::TESObjectBOOK* book = nullptr;
            bool               ambiguous = false;
            bool               nonbook = false;
            bool               incomplete = false;
        };

        // The server's canonical base FormID: eight uppercase hex digits, never zero.
        std::optional<RE::FormID> canonicalBaseRid(std::string_view argText) {
            if (argText.size() != 8) {
                return std::nullopt;
            }
            for (const char byte : argText) {
                if ((byte < '0' || byte > '9') && (byte < 'A' || byte > 'F')) {
                    return std::nullopt;
                }
            }
            const auto formId = ReferenceResolver::parseRid(argText);
            if (!formId || *formId == 0) {
                return std::nullopt;
            }
            return formId;
        }

        // Match ASCII case without changing any bytes in localized titles.
        bool sameTitle(std::string_view argLeft, std::string_view argRight) {
            const auto fold = [](char argByte) {
                return argByte >= 'A' && argByte <= 'Z' ? argByte + ('a' - 'A') : argByte;
            };
            return std::ranges::equal(argLeft, argRight, [&](char argA, char argB) { return fold(argA) == fold(argB); });
        }

        // GetInventory supplies live counts. The limit bounds this walk, not the engine's inventory construction.
        // A base FormID, when given, keeps only that held book or note, and the title is compared after that.
        Match findBook(RE::Actor& argHolder, std::string_view argTitle, std::optional<RE::FormID> argBaseFormId) {
            Match result;
            const auto inventory = argHolder.GetInventory();
            if (inventory.size() > MAX_INVENTORY_ENTRIES) {
                result.incomplete = true;
                return result;
            }
            for (const auto& [object, data] : inventory) {
                if (!object || data.first <= 0 || object->IsDeleted()) {
                    continue;
                }
                if (argBaseFormId && (object->GetFormID() != *argBaseFormId || !object->As<RE::TESObjectBOOK>())) {
                    continue;
                }
                const auto* name = object->GetName();
                if (!name || !sameTitle(name, argTitle)) {
                    continue;
                }
                if (auto* book = object->As<RE::TESObjectBOOK>()) {
                    if (result.book && result.book != book) {
                        result.ambiguous = true;
                        return result;
                    }
                    result.book = book;
                } else {
                    result.nonbook = true;
                }
            }
            return result;
        }

        // Runs on the game thread and never opens the book menu or changes held items.
        // A base FormID never selects a form the holder does not have, or a different form when it misses.
        RpcOutcome lookup(const nlohmann::json& argParams) {
            const auto session = argParams.value("session_id", nlohmann::json());
            const auto readerRef = argParams.value("reader", nlohmann::json());
            const auto title = argParams.value("title", nlohmann::json());
            if (!session.is_string() || session.get_ref<const std::string&>().empty() ||
                session.get_ref<const std::string&>().size() > 128 || !readerRef.is_object() || !title.is_string() ||
                title.get_ref<const std::string&>().empty() || title.get_ref<const std::string&>().size() > MAX_TITLE_BYTES) {
                return RpcOutcome::failure("bad_params", "A session, reader and book title are required.");
            }
            const auto rid = readerRef.value("rid", nlohmann::json());
            const auto readerId = rid.is_string() ? ReferenceResolver::parseRid(rid.get_ref<const std::string&>()) : std::nullopt;
            if (!readerId || *readerId == 0) {
                return RpcOutcome::failure("bad_params", "The reader RID is invalid.");
            }
            std::optional<RE::FormID> baseFormId;
            if (argParams.contains("base_rid")) {
                const auto& baseRid = argParams.at("base_rid");
                baseFormId = baseRid.is_string() ? canonicalBaseRid(baseRid.get_ref<const std::string&>()) : std::nullopt;
                if (!baseFormId) {
                    return RpcOutcome::failure("bad_params", "The book base RID is invalid.");
                }
            }
            const auto epoch = LoadEpoch::ready();
            const auto& sessionId = session.get_ref<const std::string&>();
            if (!LoadEpoch::matches(epoch, sessionId)) {
                return RpcOutcome::failure("stale_session", "The requested game session is no longer active.");
            }
            auto* reader = ReferenceResolver::findActor(*readerId);
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!reader || !player || reader == player || reader->IsDeleted() || reader->IsDisabled() ||
                reader->IsDead() || !reader->Is3DLoaded()) {
                return RpcOutcome::failure("invalid_reader", "The reader must be a loaded living NPC.");
            }

            const auto& requestedTitle = title.get_ref<const std::string&>();
            auto match = findBook(*reader, requestedTitle, baseFormId);
            const char* holder = "reader";
            if (!match.book && !match.incomplete) {
                const bool readerNonbook = match.nonbook;
                match = findBook(*player, requestedTitle, baseFormId);
                match.nonbook = match.nonbook || readerNonbook;
                holder = "player";
            }
            nlohmann::json result = {
                {"session_id", sessionId}, {"reader", {{"rid", ReferenceResolver::toRid(*readerId)}}}, {"holder", nullptr}
            };
            if (match.incomplete) {
                result["outcome"] = "incomplete";
            } else if (match.ambiguous) {
                result["outcome"] = "ambiguous";
            } else if (!match.book) {
                result["outcome"] = match.nonbook ? "nonbook" : "missing";
            } else {
                RE::BSString description;
                match.book->GetDescription(description, match.book);
                auto content = Text::from(description.c_str());
                if (content.size() > MAX_CONTENT_BYTES) {
                    return RpcOutcome::failure("content_too_large", "The book is too long to read.");
                }
                const auto formId = match.book->GetFormID();
                result["outcome"] = "found";
                result["holder"] = holder;
                result["book"] = {{"rid", ReferenceResolver::toRid(formId)}, {"plugin", ReferenceResolver::owningPlugin(formId)},
                    {"title", Text::from(match.book->GetName())}, {"kind", match.book->IsNoteScroll() ? "note" : "book"},
                    {"content", std::move(content)}};
            }
            if (!LoadEpoch::matches(epoch, sessionId)) {
                return RpcOutcome::failure("stale_session", "The requested game session is no longer active.");
            }
            return RpcOutcome::success(std::move(result));
        }
    }

    // Installs the lookup before the socket begins dispatching game calls.
    void BookLookupRpc::install() {
        RpcDispatcher::get().add("book.lookup", RpcDispatcher::Thread::Game, lookup);
    }
}
