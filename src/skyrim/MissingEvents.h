// Definitions of game events that CommonLibSSE-NG only declares. The game sends them through
// ScriptEventSourceHolder. The layouts are the ones in the CommonLibSSE-NG copy the previous CHIM
// plugin was built and tested with. TESSleepStartEvent and TESWaitStartEvent stay declared only:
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

    // The player reads a book.
    struct TESBookReadEvent {
    public:
        // members
        NiPointer<TESObjectREFR> ref;         // 00
        FormID                   baseFormID;  // 08
        std::uint16_t            uniqueID;    // 0C
        std::uint16_t            pad0E;       // 0E
    };
    static_assert(sizeof(TESBookReadEvent) == 0x10);
}
