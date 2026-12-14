#pragma once
#include <atomic>
#include <cstdint>

namespace halo3_chest {
// The menu sees only selectable, non-head regions of the last on-foot model.
inline std::atomic<uint16_t> selectable{0};

// A sampled square depth target is a shadow candidate, not proof of a draw.
enum class Target { Idle, Unknown, Color, DepthOnly, ShadowCandidate };
inline thread_local Target target = Target::Idle;
inline bool NativePass() noexcept { return target==Target::ShadowCandidate; }
inline bool ShadowSurface(unsigned width,unsigned height,unsigned samples,bool sampled,
                          bool color,bool scalar,bool sameSize) noexcept {
    return width>=128 && width==height && (width & (width-1))==0 && samples==1 &&
        sampled && (!color || (scalar && sameSize));
}
inline void NoteTargets(bool color, bool depth, bool shadow=false) noexcept {
    if (target != Target::Idle)
        target = depth && shadow ? Target::ShadowCandidate : color ? Target::Color : depth ? Target::DepthOnly : Target::Unknown;
}
}
