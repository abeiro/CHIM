// Status bar state rules, JSON and de-duplication (see StatusModel.h).

#include "features/status/StatusModel.h"

#include "json_http.h"

#include <algorithm>

namespace chim {
    namespace {
        // Cuts argText to at most argMaxBytes without splitting a UTF-8 sequence.
        std::string boundedText(const std::string& argText, std::size_t argMaxBytes) {
            if (argText.size() <= argMaxBytes) {
                return argText;
            }
            std::size_t end = argMaxBytes;
            // Step back over continuation bytes (10xxxxxx) to the start of a character.
            while (end > 0 && (static_cast<unsigned char>(argText[end]) & 0xC0) == 0x80) {
                --end;
            }
            return argText.substr(0, end);
        }
    }

    // Hidden while switched off, unavailable, outside a ready game or under a blocking menu.
    // A session copied in another context revision or load generation, or any session while
    // disconnected, is treated as closed, so no earlier person or speech is ever shown.
    // Otherwise the open chat session decides the activity, from the most specific state:
    // speaking only after playback was observed, then preparing voice for a shown voiced
    // reply, then waiting once the server accepted the turn, then sending.
    StatusView StatusModel::derive(const StatusInputs& argInputs) {
        StatusView view;
        if (!argInputs.enabled || !argInputs.available || !argInputs.gameReady || argInputs.blockingMenu) {
            return view;
        }
        view.visible = true;
        view.connection = argInputs.connected ? "online" : "offline";
        const auto& chat = argInputs.chat;
        const bool chatCurrent = chat.open && argInputs.connected && chat.contextRevision == argInputs.contextRevision &&
                                 chat.loadGeneration == argInputs.loadGeneration;
        if (!chatCurrent) {
            view.activity = "none";
            return view;
        }
        view.target = boundedText(chat.target, MAX_TARGET_BYTES);
        if (chat.status == "sending") {
            if (chat.voicePending && chat.speaking) {
                view.activity = "speaking";
            } else if (chat.voicePending) {
                view.activity = "voice";
            } else if (chat.accepted) {
                view.activity = "waiting";
            } else {
                view.activity = "sending";
            }
        } else if (chat.status == "cancelling" || chat.status == "cancelled" || chat.status == "error") {
            view.activity = chat.status;
        } else {
            view.activity = "ready";
        }
        return view;
    }

    // dumpJson keeps invalid UTF-8 in the target name from throwing.
    std::string StatusModel::renderJson(const StatusView& argView) {
        return dumpJson({
            { "revision", argView.revision },
            { "visible", argView.visible },
            { "connection", argView.connection },
            { "activity", argView.activity },
            { "target", argView.target },
        });
    }

    // The revision is assigned only to a changed snapshot and recorded at once.
    bool StatusModel::accept(StatusView& argView) {
        if (!changed(argView)) {
            return false;
        }
        argView.revision = takeRevision();
        commit(argView);
        return true;
    }

    // Compares every shown field; the revision is not compared.
    bool StatusModel::changed(const StatusView& argView) const {
        return !memberHasLast || memberLast.visible != argView.visible || memberLast.connection != argView.connection ||
               memberLast.activity != argView.activity || memberLast.target != argView.target;
    }

    // Bounded to the JavaScript-safe integer range.
    std::uint64_t StatusModel::takeRevision() {
        memberRevision = (std::min)(memberRevision + 1, MAX_TOKEN);
        return memberRevision;
    }

    // The "has last" flag is cleared during the copy and set only after it, so a copy that
    // fails part-way leaves no snapshot to skip against.
    void StatusModel::commit(const StatusView& argView) {
        memberHasLast = false;
        memberLast = argView;
        memberHasLast = true;
    }

    // One bit per menu; an index outside the set is refused, not wrapped.
    bool BlockingMenuSet::update(std::size_t argIndex, bool argOpening) noexcept {
        if (argIndex >= CAPACITY) {
            return false;
        }
        const std::uint64_t bit = std::uint64_t{ 1 } << argIndex;
        if (argOpening) {
            memberOpen |= bit;
        } else {
            memberOpen &= ~bit;
        }
        return true;
    }
}
