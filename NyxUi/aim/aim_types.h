#pragma once
// Minimal target record consumed by the ported mode-5 controller.
#include <cstdint>

namespace aimx {

constexpr int kMaxTargets = 128;

struct TargetRec {
    uintptr_t entity;     // host entity address (used as identity / dictionary-key analogue)
    uint32_t key;         // entity +0x28 id
    uintptr_t headNode;   // unused on host
    float head[3];        // world head position
    float root[3];        // host layout exposes head only; kept for log format parity
    float neck[3];
    float dist;           // camera -> head
    uint64_t atUs;        // QPC microseconds when head[] was read
    unsigned char dead, team, bot, onScreen;
    unsigned char knocked;
};

} // namespace aimx
