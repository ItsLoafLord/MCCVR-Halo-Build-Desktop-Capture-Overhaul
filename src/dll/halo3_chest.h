#pragma once
#include <atomic>
#include <cstdint>

namespace halo3_chest {
// Keep the IDs map-local. The caller also verifies 51 nodes, the complete
// parent table, exactly three regions and a unique named legs permutation.
inline unsigned LowerMask(uint32_t checksum,unsigned legs,uint32_t first,uint32_t last,
                          uint32_t body,uint32_t shared) noexcept {
    return checksum==0x10090C0Eu && legs==2 && body && shared && body!=shared &&
        body!=UINT32_MAX && shared!=UINT32_MAX && first==body && last==shared ?
        (legs | 1u) : legs;
}

// Session-only comparison. Freeze at the start of a pair so both eyes agree.
enum class BodyMode : unsigned { Separate, FilterBoth, Native };
inline std::atomic<BodyMode> bodyMode{BodyMode::Separate};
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
