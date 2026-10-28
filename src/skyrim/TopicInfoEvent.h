// Definition of RE::TESTopicInfoEvent, which CommonLibSSE-NG only declares. The game sends it
// through ScriptEventSourceHolder when an actor starts or finishes saying a dialogue line. The
// layout is the one in the CommonLibSSE-NG copy the previous CHIM plugin was built and tested with.

#pragma once

namespace RE {
    namespace REFREventCallbacks {
        class IEventCallback;
    }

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
}
