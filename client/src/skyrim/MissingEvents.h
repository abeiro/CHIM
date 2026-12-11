// Definitions of game events that CommonLibSSE-NG only declares. The game sends them through
// ScriptEventSourceHolder. The layouts are the ones in the CommonLibSSE-NG copy the previous CHIM
// plugin was built and tested with, except TESPackageEvent, which follows powerof3's
// CommonLibSSE. TESSleepStartEvent and TESWaitStartEvent stay declared only:
// the plugin listens to them as signals and never reads their fields.

#pragma once

namespace RE {
    namespace REFREventCallbacks {
        class IEventCallback;
    }

    // An actor starts or finishes saying a dialogue line.
    struct TESTopicInfoEvent {
    public:
        enum class TopicInfoEventType : std::uint32_t {
            kTopicBegin = 0,
            kTopicEnd = 1,
        };

        // members
        BSTSmartPointer<REFREventCallbacks::IEventCallback> callback;         // 00
        NiPointer<TESObjectREFR>                            speakerRef;       // 08
        FormID                                              topicInfoFormID;  // 10
        stl::enumeration<TopicInfoEventType, std::uint32_t> type;             // 14
        std::uint16_t                                       stage;            // 18
    };
    static_assert(sizeof(TESTopicInfoEvent) == 0x20);

    // An actor's AI package started, changed or ended. Fired very often (sandboxing NPCs change
    // package all the time), so a listener must filter by actor before doing any other work. The
    // layout is the one powerof3's CommonLibSSE defines (0x10 bytes).
    struct TESPackageEvent {
    public:
        enum class EventType : std::uint32_t {
            kStart = 0,
            kChange = 1,
            kEnd = 2,
        };

        // members
        NiPointer<TESObjectREFR>                   actor;    // 00
        FormID                                     package;  // 08
        stl::enumeration<EventType, std::uint32_t> type;     // 0C
    };
    static_assert(sizeof(TESPackageEvent) == 0x10);
}
