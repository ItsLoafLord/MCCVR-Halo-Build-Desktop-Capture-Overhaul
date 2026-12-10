#pragma once
#include <atomic>
#include <cstdint>

namespace reclaimer_voice
{
// The host reads keyboard actions independently of the VR pad. Cover the native
// input tick that consumes key-up too. A stopped XR input loop expires on its own.
inline std::atomic<uint64_t> suppressSwitchUntil{0};
inline std::atomic<unsigned> blockedPressReads{0};
inline void TalkKeySample(uint64_t now, bool held) noexcept
{
    suppressSwitchUntil.store(now + (held ? 250u : 40u), std::memory_order_release);
}
inline bool OwnsSwitch(uint64_t now) noexcept
{
    return now < suppressSwitchUntil.load(std::memory_order_acquire);
}
}
