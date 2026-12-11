#pragma once
#include <cstdint>

namespace spectator_clock {
// Absolute deadlines avoid rounding each 1/60 s period to a whole millisecond.
// Skip missed deadlines instead of issuing a burst of presents.
inline int64_t Next(int64_t elapsed, int64_t frequency, int fps) noexcept {
    const auto seconds=elapsed/frequency, remainder=elapsed%frequency;
    const auto tick=remainder*fps/frequency+1;
    return seconds*frequency+(tick*frequency+fps-1)/fps;
}
inline float Weight(int64_t previous,int64_t latest,int64_t target,int64_t frequency) noexcept {
    if (!previous || latest<=previous || latest-previous>frequency/20 || target>=latest) return 1.f;
    return target<=previous ? 0.f : float(target-previous)/float(latest-previous);
}
}
