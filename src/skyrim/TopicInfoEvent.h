// Definition of RE::TESTopicInfoEvent, which CommonLibSSE-NG only declares. The game sends it
// through ScriptEventSourceHolder when an actor starts or finishes saying a dialogue line. The
// layout follows the one used by other CommonLibSSE forks (size 0x18); it has not been checked
// against every game version.

#pragma once

namespace RE {
    struct TESTopicInfoEvent {
    public:
        enum class TopicInfoEventType : std::uint32_t {
            kTopicBegin = 0,
            kTopicEnd = 1,
        };

        // members
        NiPointer<TESObjectREFR>                            speakerRef;       // 00
        FormID                                              topicInfoFormID;  // 08
        stl::enumeration<TopicInfoEventType, std::uint32_t> type;             // 0C
        std::uint16_t                                       stage;            // 10
    };
    static_assert(sizeof(TESTopicInfoEvent) == 0x18);
}
