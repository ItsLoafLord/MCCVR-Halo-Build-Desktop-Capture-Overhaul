#pragma once
#include "../common/reclaimer_stereo_profile.h"

// Only the presenting thread is armed, from one draw-counter exchange to
// the next. No clocks, context calls or logging on an ordinary eye pass.
namespace stereo_profile
{
inline thread_local Frame current{};
inline std::atomic<Frame*> owner{nullptr};
inline bool Active() noexcept
{
    // A previous presenting thread may still have its own partially filled frame.
    return current.phase != Phase::Inactive && owner.load(std::memory_order_relaxed) == &current &&
           state.load(std::memory_order_relaxed) == State::Running;
}
Stamp ReadStamp() noexcept;
void PublishReport() noexcept;

inline Phase Enter(Phase phase) noexcept
{
    if (!Active() || current.bad) return Phase::Inactive;
    return current.enter(phase, ReadStamp());
}

inline void Leave(Phase parent) noexcept
{
    if (parent != Phase::Inactive) current.leave(parent, ReadStamp());
}
} // namespace stereo_profile
