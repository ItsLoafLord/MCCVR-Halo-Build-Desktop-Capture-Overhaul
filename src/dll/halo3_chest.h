#pragma once
#include <atomic>
#include <cstdint>

namespace halo3_chest {
// The menu sees only selectable, non-head regions of the last on-foot model.
inline std::atomic<uint16_t> selectable{0};

// Diagnostic only. The most recent OM bind on the render thread during this
// pair is evidence about an upload, never proof of a draw or a visible pixel.
enum class Target { Idle, Unknown, Color, DepthOnly };
inline thread_local Target target = Target::Idle;
inline void NoteTargets(bool color, bool depth) noexcept {
    if (target != Target::Idle)
        target = color ? Target::Color : depth ? Target::DepthOnly : Target::Unknown;
}
}
