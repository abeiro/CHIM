// Follower exchange, player equipment and gift facts. See ItemEvents.h.

#include "features/context/ItemEvents.h"

#include "core/LoadEpoch.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"
#include "skyrim/MenuTargets.h"
#include "core/Text.h"
#include "features/context/ContainerMenuPatch.h"
#include "features/context/ContextEvents.h"
#include "features/npcs/NpcRegistration.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "features/vision/BackgroundVision.h"
#include "features/vision/ItemPictures.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>

#include <Windows.h>

namespace chim {
    namespace {
        // The player's FormID.
        constexpr RE::FormID PLAYER_FORM_ID = 0x14;
        // ContainerMenu NPC mode and the Actor form type, as the engine compares them.
        constexpr std::uint32_t NPC_MODE = static_cast<std::uint32_t>(RE::ContainerMenu::ContainerMode::kNPCMode);
        constexpr std::uint8_t  ACTOR_FORM_TYPE = static_cast<std::uint8_t>(RE::FormType::ActorCharacter);

        // The current thread's ID as compared with ActiveCall.
        std::uint32_t currentThreadId() {
            return static_cast<std::uint32_t>(::GetCurrentThreadId());
        }
    }

    ItemEvents& ItemEvents::get() {
        // Constructed on first use; the plugin is never unloaded.
        static ItemEvents instance;
        return instance;
    }

    void ItemEvents::install() {
        // Without every patch no exchange window can ever be bound, so its menu and item events are
        // ignored. The GiftMenu window needs no patch and stays on.
        enabled = ContainerMenuPatch::install(&ItemEvents::onTransferCall);
        if (!enabled) {
            spdlog::warn("item_events_disabled reason=container_menu_patch_unavailable");
        }
    }

    void ItemEvents::onMenu(const RE::BSFixedString& argMenuName, bool argOpening) {
        // ContainerMenu and InventoryMenu open on a UI thread and close on the engine thread. A close
        // anywhere else cannot read the closing state, so its window is dropped. A loading screen ends
        // every window and waiting receipt of the game before it.
        if (argMenuName == RE::GiftMenu::MENU_NAME) {
            if (argOpening) {
                openGiftWindow();
            } else {
                closeGiftWindow();
            }
            return;
        }
        if (argMenuName == RE::LoadingMenu::MENU_NAME && argOpening) {
            std::lock_guard lock(stateMutex);
            gift = GiftWindow();
        }
        if (!enabled) {
            return;
        }
        if (argMenuName == RE::LoadingMenu::MENU_NAME) {
            if (argOpening) {
                std::lock_guard lock(stateMutex);
                window = Window();
                inventory = InventoryWindow();
                ContainerMenuPatch::discardReceipts();
            }
            return;
        }
        if (argMenuName == RE::InventoryMenu::MENU_NAME) {
            if (argOpening) {
                openInventoryWindow();
            } else {
                closeInventoryWindow();
            }
            return;
        }
        if (argMenuName != RE::ContainerMenu::MENU_NAME) {
            return;
        }
        if (argOpening) {
            openWindow();
        } else if (isEngineThread()) {
            closeWindow();
        } else {
            std::lock_guard lock(stateMutex);
            if (window.state == WindowState::Bound) {
                spdlog::warn("item_exchange_dropped token={} reason=close_off_engine_thread", window.token);
            }
            window = Window();
        }
    }

    void ItemEvents::onContainerChanged(const RE::TESContainerChangedEvent& argEvent) {
        // Only a move between the player and the window's partner, inside the engine's own transfer
        // call of that window on the same thread, is counted. A move of the partner outside such a call
        // is unexplained and ends the window; moves with any other container are not part of it. While a
        // GiftMenu is open, every move from the player to a container is kept until the receiver is known.
        if ((argEvent.oldContainer != PLAYER_FORM_ID && argEvent.newContainer != PLAYER_FORM_ID) || argEvent.itemCount <= 0) {
            return;
        }
        const bool      give = argEvent.oldContainer == PLAYER_FORM_ID;
        const auto      other = give ? argEvent.newContainer : argEvent.oldContainer;
        std::lock_guard lock(stateMutex);
        if (gift.open && give && other != 0) {
            if (gift.moves.size() < MAX_GIFT_MOVES) {
                gift.moves.push_back({other, argEvent.baseObj, argEvent.itemCount});
            } else {
                gift.truncated = true;
            }
        }
        if (!enabled) {
            return;
        }
        if (window.state == WindowState::None || window.state == WindowState::Rejected || other != window.partnerFormId) {
            return;
        }
        const bool inside = call.active && call.token == window.token && call.threadId == currentThreadId();
        if (!inside) {
            rejectLocked("transfer_outside_call");
            return;
        }
        if (window.state != WindowState::Bound) {
            rejectLocked("transfer_before_binding");
            return;
        }
        // Inside a bound window's call means the engine thread, which beginTransferCall checked.
        addTransfer(window, give, argEvent.baseObj, itemName(argEvent.baseObj), argEvent.itemCount);
    }

    void ItemEvents::onEquip(const RE::TESEquipEvent& argEvent) {
        // Only the FormIDs are copied; the item kind is looked up only on the engine thread, and a
        // receipt anywhere else cannot be trusted. Inside an exchange, a receipt of the player or the
        // partner counts only inside one of the window's transfer calls on the same thread, from the
        // first transfer on; any other makes that actor's equipment ambiguous. An open InventoryMenu
        // window follows a player receipt only on the engine thread, in its own load and while no
        // ContainerMenu is open; any other makes the whole window ambiguous.
        if (!enabled || !argEvent.actor) {
            return;
        }
        const auto actorId = argEvent.actor->GetFormID();
        const bool isPlayer = actorId == PLAYER_FORM_ID;
        const bool engineThread = isEngineThread();
        if (engineThread && !isWearable(argEvent.baseObject)) {
            // Drinking a potion or reading a book is no worn change and never in a worn set.
            return;
        }
        const bool instance = argEvent.originalRefr != 0 || argEvent.uniqueID != 0;
        const auto tid = currentThreadId();
        const auto epoch = LoadEpoch::current();

        std::lock_guard lock(stateMutex);
        const bool isPartner = !isPlayer && window.partnerFormId != 0 && actorId == window.partnerFormId;
        if ((isPlayer || isPartner) && (window.state == WindowState::Binding || window.state == WindowState::Bound)) {
            auto&      trail = isPlayer ? window.playerEquips : window.partnerEquips;
            const bool inside = window.state == WindowState::Bound && call.active && call.token == window.token && call.threadId == tid;
            if (!inside) {
                trail.ambiguous = trail.ambiguous ? trail.ambiguous : "equip_outside_call";
            } else {
                recordEquip(trail, argEvent.baseObject, argEvent.equipped, instance);
            }
        }
        if (isPlayer && inventory.open) {
            if (window.state != WindowState::None) {
                // A receipt while a ContainerMenu is open belongs to that exchange, not to this window.
                inventory.equips.ambiguous = inventory.equips.ambiguous ? inventory.equips.ambiguous : "container_menu_open";
            } else if (!engineThread) {
                inventory.equips.ambiguous = inventory.equips.ambiguous ? inventory.equips.ambiguous : "receipt_off_engine_thread";
            } else if (epoch != inventory.epoch) {
                inventory.equips.ambiguous = inventory.equips.ambiguous ? inventory.equips.ambiguous : "stale_window";
            } else {
                recordEquip(inventory.equips, argEvent.baseObject, argEvent.equipped, instance);
            }
        }
    }

    void ItemEvents::onTransferCall(bool argStarting) {
        // Runs inside the engine's call path, so a failure only ends the window and never escapes.
        auto& self = get();
        try {
            if (argStarting) {
                self.beginTransferCall();
            } else {
                self.endTransferCall();
            }
        } catch (...) {
            try {
                std::lock_guard lock(self.stateMutex);
                self.rejectLocked("transfer_handler_failed");
            } catch (...) {
            }
        }
    }

    void ItemEvents::openWindow() {
        // Every waiting receipt is claimed here, so it can never bind a later menu. A window that is
        // not a living follower in NPC mode is kept as rejected, so its transfers are ignored until it
        // closes. A transfer call after the receipt ran before this window existed, so the engine may
        // already have moved something: such a window has no trustworthy starting state.
        const char*   reason = nullptr;
        std::uint64_t recordedAtClaim = 0;
        const auto    receipt = ContainerMenuPatch::claimReceipt(reason, recordedAtClaim);
        const auto    epoch = LoadEpoch::current();

        std::lock_guard lock(stateMutex);
        if (window.state == WindowState::Bound) {
            spdlog::warn("item_exchange_dropped token={} reason=reopened", window.token);
        }
        window = Window();
        window.token = ++nextToken;
        window.epoch = epoch;
        window.receiptsAtClaim = recordedAtClaim;
        window.state = WindowState::Rejected;
        if (!receipt) {
            window.reason = reason;
        } else if (receipt->epoch != epoch) {
            window.reason = "stale_receipt";
        } else if (receipt->mode != NPC_MODE) {
            window.reason = "not_npc_mode";
        } else if (receipt->formType != ACTOR_FORM_TYPE || receipt->formId == PLAYER_FORM_ID) {
            window.reason = "not_npc";
        } else if (ContainerMenuPatch::lastCallSequence() > receipt->sequence) {
            window.reason = "transfer_before_open";
        } else {
            window.state = WindowState::Waiting;
            window.partnerHandle = receipt->handle;
            window.partnerFormId = receipt->formId;
        }
    }

    void ItemEvents::beginTransferCall() {
        // Every call of a followed window must run on the engine thread. The first one checks, in the
        // window's own load and with no other menu opened since, that the partner is still a loaded,
        // living follower, then reads the audience and both worn sets before the engine moves anything.
        // Every later call checks the partner again, so an unloaded or reused reference adds nothing.
        // The lock is released for those reads, and their result applies only to the same window.
        const auto tid = currentThreadId();
        const bool engineThread = isEngineThread();
        std::uint32_t handle = 0;
        RE::FormID    formId = 0;
        std::uint64_t token = 0;
        std::uint64_t readyEpoch = 0;
        bool          recheck = false;
        {
            std::lock_guard lock(stateMutex);
            if (call.active) {
                rejectLocked("nested_transfer_call");
            }
            call = {true, window.token, tid};
            if (window.state != WindowState::Waiting && window.state != WindowState::Bound) {
                return;
            }
            if (!engineThread) {
                rejectLocked("transfer_off_engine_thread");
                return;
            }
            handle = window.partnerHandle;
            formId = window.partnerFormId;
            token = window.token;
            recheck = window.state == WindowState::Bound;
            if (!recheck) {
                readyEpoch = LoadEpoch::ready();
                if (window.epoch != LoadEpoch::current() || readyEpoch != window.epoch) {
                    rejectLocked("stale_window");
                    return;
                }
                if (ContainerMenuPatch::receiptsRecorded() != window.receiptsAtClaim) {
                    rejectLocked("menu_opened_during_window");
                    return;
                }
                window.state = WindowState::Binding;
            }
        }
        if (recheck) {
            RE::NiPointer<RE::TESObjectREFR> partnerRef;
            const char*                      checked = verifyPartner(handle, formId, partnerRef);
            partnerRef.reset();
            std::lock_guard lock(stateMutex);
            if (window.token == token && window.state == WindowState::Bound && std::string_view(checked) != "verified") {
                rejectLocked(checked);
            }
            return;
        }

        RE::NiPointer<RE::TESObjectREFR> partnerRef;
        const char*                      checked = verifyPartner(handle, formId, partnerRef);
        const bool                       verified = std::string_view(checked) == "verified";
        WornSet                          playerBefore;
        WornSet                          partnerBefore;
        nlohmann::json                   party;
        if (verified) {
            playerBefore = readWorn(RE::PlayerCharacter::GetSingleton());
            partnerBefore = readWorn(partnerRef->As<RE::Actor>());
            party = ContextEvents::party();
        }
        partnerRef.reset();

        std::lock_guard lock(stateMutex);
        if (window.token != token || window.state != WindowState::Binding) {
            return;
        }
        if (!verified) {
            rejectLocked(checked);
            return;
        }
        window.state = WindowState::Bound;
        window.readyEpoch = readyEpoch;
        window.party = std::move(party);
        window.playerBefore = std::move(playerBefore);
        window.partnerBefore = std::move(partnerBefore);
    }

    void ItemEvents::endTransferCall() {
        // Only the call this thread started is ended; a nested call already rejected its window.
        std::lock_guard lock(stateMutex);
        if (call.active && call.threadId == currentThreadId()) {
            call = ActiveCall();
        }
    }

    void ItemEvents::closeWindow() {
        // The window is taken under the lock, so a late event can never join a later window. It is
        // sent only when it is still of the ready load, no other menu was opened meanwhile, no transfer
        // call is still running and the same follower is still behind the handle.
        Window closed;
        bool   closedDuringCall = false;
        {
            std::lock_guard lock(stateMutex);
            closed = std::move(window);
            window = Window();
            closedDuringCall = call.active && call.token == closed.token;
        }
        if (closed.state == WindowState::Rejected) {
            if (closed.reason && std::string_view(closed.reason) != "not_npc_mode") {
                spdlog::info("item_exchange_ignored token={} reason={}", closed.token, closed.reason);
            }
            return;
        }
        if (closed.state != WindowState::Bound) {
            // Nothing was moved.
            return;
        }

        const char* dropReason = nullptr;
        if (closedDuringCall) {
            dropReason = "closed_during_transfer";
        } else if (closed.epoch != LoadEpoch::current() || !LoadEpoch::isReady(closed.readyEpoch)) {
            dropReason = "stale_window";
        } else if (ContainerMenuPatch::receiptsRecorded() != closed.receiptsAtClaim) {
            dropReason = "menu_opened_during_window";
        }
        RE::NiPointer<RE::TESObjectREFR> partnerRef;
        if (!dropReason) {
            const char* checked = verifyPartner(closed.partnerHandle, closed.partnerFormId, partnerRef);
            if (std::string_view(checked) != "verified") {
                dropReason = checked;
            }
        }
        if (dropReason) {
            spdlog::warn("item_exchange_dropped token={} reason={}", closed.token, dropReason);
            return;
        }
        auto*      partner = partnerRef->As<RE::Actor>();
        const auto playerAfter = readWorn(RE::PlayerCharacter::GetSingleton());
        const auto partnerAfter = readWorn(partner);
        // Registering first (idempotent) queues a new follower's npc.add on the same API queue ahead of
        // the facts. The server accepts npc.add asynchronously, so it may still store a fact with the
        // follower unresolved; it links that fact once the follower is added.
        NpcRegistration::registerActor(partner);
        sendFacts(closed, playerAfter, partnerAfter);
    }

    void ItemEvents::openInventoryWindow() {
        // Off the engine thread nothing is read: the window only notes its load and starts collecting
        // receipts. An earlier window that never closed is dropped, so its receipts never join this one.
        const auto    epoch = LoadEpoch::current();
        std::uint64_t replaced = 0;
        {
            std::lock_guard lock(stateMutex);
            replaced = inventory.open && !inventory.equips.records.empty() ? inventory.token : 0;
            inventory = InventoryWindow();
            inventory.open = true;
            inventory.token = ++nextToken;
            inventory.epoch = epoch;
        }
        if (replaced) {
            spdlog::warn("item_equipment_dropped token={} reason=reopened", replaced);
        }
    }

    void ItemEvents::closeInventoryWindow() {
        // The window is taken under the lock, so a later receipt never joins it. It is read only on the
        // engine thread, in the load it opened in, and only when it followed something; the one worn
        // read then has to confirm every followed item.
        InventoryWindow closed;
        {
            std::lock_guard lock(stateMutex);
            closed = std::move(inventory);
            inventory = InventoryWindow();
        }
        if (!closed.open || (closed.equips.records.empty() && !closed.equips.ambiguous)) {
            return;
        }
        const char* dropReason = closed.equips.ambiguous;
        if (!dropReason && !isEngineThread()) {
            dropReason = "close_off_engine_thread";
        } else if (!dropReason && (closed.epoch != LoadEpoch::current() || !LoadEpoch::isReady(closed.epoch))) {
            dropReason = "stale_window";
        }
        std::vector<EquipChange> changes;
        if (!dropReason) {
            dropReason = reconcile(closed.equips, nullptr, readWorn(RE::PlayerCharacter::GetSingleton()), changes);
        }
        if (dropReason) {
            spdlog::warn("item_equipment_dropped token={} reason={}", closed.token, dropReason);
            return;
        }
        if (changes.empty()) {
            // Every followed item was put back as it was.
            return;
        }
        const auto  characters = nlohmann::json::array({{{"rid", ReferenceResolver::toRid(PLAYER_FORM_ID)}, {"role", "actor"}}});
        std::size_t sent = 0;
        std::size_t dropped = 0;
        std::uint32_t unnamed = 0;
        queueEquipment(changes, characters, ContextEvents::party(), closed.epoch, ContextEvents::currentGametm(), sent, dropped, unnamed);
        if (dropped) {
            spdlog::warn("item_equipment_truncated token={} limit_facts={} dropped_facts={}", closed.token, MAX_FACTS_PER_EXCHANGE, dropped);
        }
        spdlog::info("item_equipment_closed token={} facts={} changes={} unnamed_items={}", closed.token, sent, changes.size(), unnamed);
    }

    void ItemEvents::openGiftWindow() {
        // The engine sets the receiver before it opens the menu. Only the handle value is copied here.
        const auto      receiver = MenuTargets::giftReceiver();
        const auto      epoch = LoadEpoch::current();
        std::lock_guard lock(stateMutex);
        gift = GiftWindow();
        gift.open = true;
        gift.token = ++nextToken;
        gift.epoch = epoch;
        gift.receiverHandle = receiver;
    }

    void ItemEvents::closeGiftWindow() {
        // The window is taken under the lock, so a later move never joins it. On the engine thread it is
        // sent at once, ahead of any later dialogue request; anywhere else the next game task sends it.
        GiftWindow closed;
        {
            std::lock_guard lock(stateMutex);
            closed = std::move(gift);
            gift = GiftWindow();
        }
        if (!closed.open) {
            return;
        }
        if (isEngineThread()) {
            sendGift(closed);
            return;
        }
        GameTask::add(SKSE::GetTaskInterface(), [closed = std::move(closed)]() { sendGift(closed); });
    }

    void ItemEvents::sendGift(const GiftWindow& argGift) {
        // Sent only in the load the menu opened in and while the receiver is still a loaded, living NPC.
        // A move to anyone else is not part of the gift.
        if (argGift.moves.empty()) {
            spdlog::info("item_gift_closed token={} facts=0", argGift.token);
            return;
        }
        RE::NiPointer<RE::TESObjectREFR> receiverRef;
        const bool                       stale = argGift.epoch != LoadEpoch::current() || !LoadEpoch::isReady(argGift.epoch);
        const char*                      checked = stale ? "stale_window" : verifyNpc(argGift.receiverHandle, receiverRef);
        if (std::string_view(checked) != "verified") {
            spdlog::warn("item_gift_dropped token={} reason={}", argGift.token, checked);
            return;
        }
        Window given;
        given.token = argGift.token;
        given.partnerFormId = receiverRef->GetFormID();
        given.readyEpoch = argGift.epoch;
        for (const auto& move : argGift.moves) {
            if (move.receiver == given.partnerFormId) {
                addTransfer(given, true, move.base, itemName(move.base), move.count);
            }
        }
        std::size_t sent = 0;
        std::size_t dropped = 0;
        if (!given.batches.empty()) {
            // Registering first queues a new NPC's npc.add ahead of the facts, as for an exchange.
            NpcRegistration::registerActor(receiverRef->As<RE::Actor>());
            given.party = ContextEvents::party();
            queueTransfers(given, ContextEvents::currentGametm(), sent, dropped);
            // The chat shows one line per named item given, in the order given, each with the item's picture.
            std::vector<std::pair<RE::FormID, std::int32_t>> items;
            for (const auto& move : argGift.moves) {
                if (move.receiver != given.partnerFormId || move.count <= 0) {
                    continue;
                }
                const auto known = std::ranges::find(items, move.base, &std::pair<RE::FormID, std::int32_t>::first);
                if (known != items.end()) {
                    known->second += move.count;
                } else if (items.size() < MAX_GIFT_LINES) {
                    items.emplace_back(move.base, move.count);
                }
            }
            const auto receiverName = Text::limit(Text::from(receiverRef->GetDisplayFullName()), MAX_NAME_LENGTH);
            for (const auto& [base, count] : items) {
                const auto name = itemName(base);
                if (!name.empty()) {
                    ItemPictures::addChatLine(std::format("You give {} {} to {}.", count, name, receiverName), base);
                }
            }
        }
        spdlog::info("item_gift_closed token={} receiver={:08X} facts={} moves={} unnamed_items={} truncated={}", given.token, given.partnerFormId, sent,
            argGift.moves.size(), given.unnamedItems, argGift.truncated || given.truncated || dropped > 0);
    }

    void ItemEvents::reportGiven(RE::Actor& argNpc, RE::FormID argBase, const std::string& argName, std::int32_t argCount) {
        // The same fact and witnesses as a gift given in the GiftMenu.
        const auto epoch = LoadEpoch::current();
        if (!LoadEpoch::isReady(epoch)) {
            return;
        }
        Window given;
        given.partnerFormId = argNpc.GetFormID();
        given.readyEpoch = epoch;
        // Held item names may be longer than the server accepts here.
        addTransfer(given, true, argBase, Text::limit(argName, MAX_NAME_LENGTH), argCount);
        if (given.batches.empty()) {
            return;
        }
        NpcRegistration::registerActor(&argNpc);
        given.party = ContextEvents::party();
        std::size_t sent = 0;
        std::size_t dropped = 0;
        queueTransfers(given, ContextEvents::currentGametm(), sent, dropped);
        spdlog::info("item_given_reported receiver={:08X} item={:08X} facts={}", given.partnerFormId, argBase, sent);
    }

    void ItemEvents::rejectLocked(const char* argReason) {
        // The first reason is kept; the window then ignores everything until it closes.
        if (window.state == WindowState::None || window.state == WindowState::Rejected) {
            return;
        }
        if (window.state == WindowState::Bound) {
            spdlog::warn("item_exchange_rejected token={} reason={}", window.token, argReason);
        }
        window.state = WindowState::Rejected;
        window.reason = argReason;
    }

    void ItemEvents::addTransfer(Window& argWindow, bool argGive, RE::FormID argBase, const std::string& argName, std::int32_t argCount) {
        // Order and direction are kept: a change of direction starts a new batch, and an equal item
        // given again in the same batch is added up, never compared or dropped. A count that would pass
        // the server's maximum continues in a new item, and a full batch continues in a new one of the
        // same direction. Past MAX_FACTS_PER_EXCHANGE batches the rest is dropped with one warning, and
        // so is every later transfer: one joining the last batch would put it before a dropped one.
        if (argWindow.truncated) {
            return;
        }
        if (argName.empty()) {
            ++argWindow.unnamedItems;
            return;
        }
        auto remaining = argCount;
        while (remaining > 0) {
            auto* batch = argWindow.batches.empty() ? nullptr : &argWindow.batches.back();
            if (batch && batch->give == argGive) {
                const auto same = std::find_if(batch->items.begin(), batch->items.end(),
                    [argBase](const TransferItem& argItem) { return argItem.base == argBase && argItem.count < MAX_ITEM_COUNT; });
                if (same != batch->items.end()) {
                    const auto added = (std::min)(remaining, MAX_ITEM_COUNT - same->count);
                    same->count += added;
                    remaining -= added;
                    continue;
                }
                if (batch->items.size() < MAX_ITEMS_PER_FACT) {
                    const auto added = (std::min)(remaining, MAX_ITEM_COUNT);
                    batch->items.push_back({argBase, argName, added});
                    remaining -= added;
                    continue;
                }
            }
            if (argWindow.batches.size() >= MAX_FACTS_PER_EXCHANGE) {
                if (!argWindow.truncated) {
                    spdlog::warn("item_exchange_truncated token={} limit_facts={}", argWindow.token, MAX_FACTS_PER_EXCHANGE);
                }
                argWindow.truncated = true;
                return;
            }
            argWindow.batches.push_back({argGive, {}});
        }
    }

    void ItemEvents::sendFacts(Window& argWindow, const WornSet& argPlayerAfter, const WornSet& argPartnerAfter) {
        // Every fact of the exchange shares the close time and the audience captured at its first
        // transfer, and is queued in order on the one API worker, before any later dialogue request.
        // An actor's equipment is the difference between the worn sets read before the first transfer
        // and now, sent only when its receipts inside the window's calls explain exactly that
        // difference. Otherwise only that actor's equipment is dropped; the transfers are still sent.
        const auto  gametm = ContextEvents::currentGametm();
        const auto  player = nlohmann::json::object({{"rid", ReferenceResolver::toRid(PLAYER_FORM_ID)}});
        const auto  partner = nlohmann::json::object({{"rid", ReferenceResolver::toRid(argWindow.partnerFormId)}});
        const auto  withRole = [](nlohmann::json argCharacter, const char* argRole) {
            argCharacter["role"] = argRole;
            return argCharacter;
        };
        std::size_t sent = 0;
        std::size_t dropped = 0;

        queueTransfers(argWindow, gametm, sent, dropped);

        // True when the actor's reconciled change was built and passed to ContextEvents::sendCaptured whole:
        // at least one fact and none dropped at the limit. sendCaptured returns nothing, so whether the API
        // queue took a fact is not known here. Items without a name do not matter here.
        const auto equipment = [&](const char* argWhat, const EquipTrail& argTrail, const WornSet& argBefore, const WornSet& argAfter,
                                   const nlohmann::json& argCharacters) {
            std::vector<EquipChange> changes;
            if (const char* reason = reconcile(argTrail, &argBefore, argAfter, changes)) {
                spdlog::info("item_exchange_equipment_dropped token={} actor={} reason={}", argWindow.token, argWhat, reason);
                return false;
            }
            const auto sentBefore = sent;
            const auto droppedBefore = dropped;
            queueEquipment(changes, argCharacters, argWindow.party, argWindow.readyEpoch, gametm, sent, dropped, argWindow.unnamedItems);
            return sent > sentBefore && dropped == droppedBefore;
        };
        equipment("player", argWindow.playerEquips, argWindow.playerBefore, argPlayerAfter,
            nlohmann::json::array({withRole(player, "actor"), withRole(partner, "witness")}));
        // Only the follower's proven change makes its stored look out of date; the player's never does.
        // sendCaptured sends nothing unless the window's load is still ready and a playthrough is known,
        // so the report is made only under the same two conditions, for the same load and close time.
        if (equipment("partner", argWindow.partnerEquips, argWindow.partnerBefore, argPartnerAfter, nlohmann::json::array({withRole(partner, "actor")})) &&
            LoadEpoch::isReady(argWindow.readyEpoch) && !SaveState::playthroughId().empty()) {
            BackgroundVision::get().onPartnerEquipmentChanged(argWindow.partnerFormId, argWindow.readyEpoch, gametm);
        }

        // addTransfer already warned once when the transfers alone passed the limit.
        if (dropped && !argWindow.truncated) {
            spdlog::warn("item_exchange_truncated token={} limit_facts={} dropped_facts={}", argWindow.token, MAX_FACTS_PER_EXCHANGE, dropped);
        }
        spdlog::info("item_exchange_closed token={} partner={:08X} facts={} transfer_batches={} unnamed_items={} truncated={}", argWindow.token,
            argWindow.partnerFormId, sent, argWindow.batches.size(), argWindow.unnamedItems, argWindow.truncated || dropped > 0);
    }

    void ItemEvents::queueTransfers(const Window& argWindow, std::int64_t argGametm, std::size_t& argSent, std::size_t& argDropped) {
        // One fact per batch. The player is always the actor; the direction says who ended up with the items.
        const auto characters = nlohmann::json::array({{{"rid", ReferenceResolver::toRid(PLAYER_FORM_ID)}, {"role", "actor"}},
            {{"rid", ReferenceResolver::toRid(argWindow.partnerFormId)}, {"role", "target"}}});
        for (const auto& batch : argWindow.batches) {
            auto items = nlohmann::json::array();
            for (const auto& item : batch.items) {
                items.push_back({{"name", item.name}, {"count", item.count}, {"form_id", ReferenceResolver::toRid(item.base)}});
            }
            if (items.empty()) {
                continue;
            }
            if (argSent >= MAX_FACTS_PER_EXCHANGE) {
                ++argDropped;
                continue;
            }
            ContextEvents::sendCaptured("npc.action", characters, argWindow.party,
                {{"action", "items_transferred"}, {"direction", batch.give ? "give" : "take"}, {"items", std::move(items)}}, argWindow.readyEpoch, argGametm);
            ++argSent;
        }
    }

    void ItemEvents::recordEquip(EquipTrail& argTrail, RE::FormID argBase, bool argEquipped, bool argInstance) {
        // An ambiguous trail stays ambiguous with its first reason; nothing it followed is used.
        if (argTrail.ambiguous) {
            return;
        }
        auto record = std::find_if(argTrail.records.begin(), argTrail.records.end(), [argBase](const EquipRecord& argRecord) {
            return argRecord.base == argBase;
        });
        if (argInstance) {
            argTrail.ambiguous = "instance_event";
        } else if (record != argTrail.records.end() && record->lastEquipped == argEquipped) {
            argTrail.ambiguous = "repeated_direction";
        } else if (record != argTrail.records.end()) {
            record->lastEquipped = argEquipped;
            ++record->events;
        } else if (argTrail.records.size() >= MAX_EQUIP_RECORDS) {
            argTrail.ambiguous = "equip_cap";
        } else {
            argTrail.records.push_back({argBase, argEquipped, 1});
        }
    }

    const char* ItemEvents::reconcile(const EquipTrail& argTrail, const WornSet* argBefore, const WornSet& argAfter, std::vector<EquipChange>& argChanges) {
        // An odd receipt count is a change in the last receipt's direction, an even one an undo. Without
        // argBefore (InventoryMenu) a worn change that sent no receipt cannot be seen; with it, every
        // difference between the two sets must be one of the followed changes.
        argChanges.clear();
        if (argTrail.ambiguous) {
            return argTrail.ambiguous;
        }
        if (!argAfter.complete || (argBefore && !argBefore->complete)) {
            return "worn_unknown";
        }
        const auto has = [](const std::vector<RE::FormID>& argBases, RE::FormID argBase) {
            return std::binary_search(argBases.begin(), argBases.end(), argBase);
        };
        std::vector<RE::FormID> followed;
        for (const auto& record : argTrail.records) {
            const bool changed = record.events % 2 == 1;
            if (has(argAfter.multiWorn, record.base) || (argBefore && has(argBefore->multiWorn, record.base))) {
                return "multi_instance_worn";
            }
            if (has(argAfter.bases, record.base) != record.lastEquipped) {
                return "close_mismatch";
            }
            if (argBefore && has(argBefore->bases, record.base) != (changed ? !record.lastEquipped : record.lastEquipped)) {
                return "open_mismatch";
            }
            if (changed) {
                argChanges.push_back({record.base, record.lastEquipped});
                followed.push_back(record.base);
            }
        }
        if (argBefore) {
            std::vector<RE::FormID> differences;
            std::set_symmetric_difference(argBefore->bases.begin(), argBefore->bases.end(), argAfter.bases.begin(), argAfter.bases.end(),
                std::back_inserter(differences));
            std::sort(followed.begin(), followed.end());
            if (differences != followed) {
                argChanges.clear();
                return "unreceipted_change";
            }
        }
        std::sort(argChanges.begin(), argChanges.end(), [](const EquipChange& argLeft, const EquipChange& argRight) {
            return argLeft.equipped != argRight.equipped ? !argLeft.equipped : argLeft.base < argRight.base;
        });
        return nullptr;
    }

    void ItemEvents::queueEquipment(const std::vector<EquipChange>& argChanges, const nlohmann::json& argCharacters, const nlohmann::json& argParty,
        std::uint64_t argEpoch, std::int64_t argGametm, std::size_t& argSent, std::size_t& argDropped, std::uint32_t& argUnnamed) {
        // The changes keep their order; an item without an accepted name is left out and counted.
        auto       items = nlohmann::json::array();
        const auto flush = [&]() {
            if (items.empty()) {
                return;
            }
            if (argSent >= MAX_FACTS_PER_EXCHANGE) {
                ++argDropped;
            } else {
                ContextEvents::sendCaptured("npc.action", argCharacters, argParty, {{"action", "equipment_changed"}, {"items", std::move(items)}}, argEpoch,
                    argGametm);
                ++argSent;
            }
            items = nlohmann::json::array();
        };
        for (const auto& change : argChanges) {
            const auto name = itemName(change.base);
            if (name.empty()) {
                ++argUnnamed;
                continue;
            }
            items.push_back({{"name", name}, {"equipped", change.equipped}, {"form_id", ReferenceResolver::toRid(change.base)}});
            if (items.size() >= MAX_ITEMS_PER_FACT) {
                flush();
            }
        }
        flush();
    }

    const char* ItemEvents::verifyPartner(std::uint32_t argHandle, RE::FormID argFormId, RE::NiPointer<RE::TESObjectREFR>& argOut) {
        // The reference must still be the receipt's target and a follower, besides the checks of any NPC.
        argOut.reset();
        RE::NiPointer<RE::TESObjectREFR> ref;
        const char*                      checked = verifyNpc(argHandle, ref);
        if (ref && ref->GetFormID() != argFormId) {
            return "partner_changed";
        }
        if (std::string_view(checked) != "verified") {
            return checked;
        }
        if (!ref->As<RE::Actor>()->IsPlayerTeammate()) {
            return "not_follower";
        }
        argOut = std::move(ref);
        return "verified";
    }

    const char* ItemEvents::verifyNpc(std::uint32_t argHandle, RE::NiPointer<RE::TESObjectREFR>& argOut) {
        // A local copy of the handle is resolved, so the stored value is never changed.
        argOut.reset();
        RE::RefHandle                    handle = argHandle;
        RE::NiPointer<RE::TESObjectREFR> ref;
        if (!RE::LookupReferenceByHandle(handle, ref) || !ref) {
            return "partner_unresolved";
        }
        if (!ref->Is3DLoaded()) {
            return "partner_not_loaded";
        }
        auto* actor = ref->As<RE::Actor>();
        if (!actor || actor->IsPlayerRef()) {
            return "not_npc";
        }
        if (actor->IsDead()) {
            return "partner_dead";
        }
        argOut = std::move(ref);
        return "verified";
    }

    ItemEvents::WornSet ItemEvents::readWorn(RE::Actor* argActor) {
        // One walk per actor. IsWorn is read in this same call because the copied entries share the
        // live extra data; only base FormIDs are kept. ActorInventory is not used: it initialises the
        // inventory and caps at its stack limit, and either would make an unknown state look known.
        // A base worn as two instances (dual wield) is listed in multiWorn, because base presence
        // cannot tell its instances apart.
        WornSet worn;
        if (!argActor || !argActor->GetInventoryChanges(true)) {
            return worn;
        }
        const auto inventory = argActor->GetInventory(
            [](RE::TESBoundObject& argObject) { return argObject.IsArmor() || argObject.IsWeapon() || argObject.IsAmmo() || argObject.Is(RE::FormType::Light); },
            true);
        for (const auto& [object, data] : inventory) {
            if (!object || !data.second || !data.second->IsWorn()) {
                continue;
            }
            if (worn.bases.size() >= MAX_WORN_ITEMS) {
                return WornSet();
            }
            worn.bases.push_back(object->GetFormID());
            std::uint32_t instances = 0;
            if (data.second->extraLists) {
                for (const auto* list : *data.second->extraLists) {
                    instances += list && list->HasType<RE::ExtraWorn>() ? 1 : 0;
                    instances += list && list->HasType<RE::ExtraWornLeft>() ? 1 : 0;
                }
            }
            if (instances > 1) {
                worn.multiWorn.push_back(object->GetFormID());
            }
        }
        std::sort(worn.bases.begin(), worn.bases.end());
        worn.bases.erase(std::unique(worn.bases.begin(), worn.bases.end()), worn.bases.end());
        std::sort(worn.multiWorn.begin(), worn.multiWorn.end());
        worn.multiWorn.erase(std::unique(worn.multiWorn.begin(), worn.multiWorn.end()), worn.multiWorn.end());
        worn.complete = true;
        return worn;
    }

    bool ItemEvents::isWearable(RE::FormID argBase) {
        // The same kinds readWorn reads.
        const auto* form = RE::TESForm::LookupByID(argBase);
        return form && (form->IsArmor() || form->IsWeapon() || form->IsAmmo() || form->Is(RE::FormType::Light));
    }

    std::string ItemEvents::itemName(RE::FormID argBase) {
        // Control characters would make the server refuse the whole fact, so they become spaces; the
        // byte limit keeps the name within the server's character limit.
        const auto* form = RE::TESForm::LookupByID(argBase);
        auto        name = form ? Text::from(form->GetName()) : std::string();
        std::replace_if(name.begin(), name.end(), [](char argChar) { return static_cast<unsigned char>(argChar) < 0x20 || argChar == 0x7F; }, ' ');
        const auto first = name.find_first_not_of(' ');
        if (first == std::string::npos) {
            return {};
        }
        name = name.substr(first, name.find_last_not_of(' ') - first + 1);
        return Text::limit(std::move(name), MAX_NAME_LENGTH);
    }

    bool ItemEvents::isEngineThread() {
        // The same test as ActorCondition::onMainThread(), which also accepts a GameTask.
        return ActorCondition::onMainThread();
    }
}
