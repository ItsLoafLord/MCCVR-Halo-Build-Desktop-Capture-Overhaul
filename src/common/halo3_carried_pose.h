#pragma once
#include "halo3_avatar_logic.h"

namespace halo3_avatar {
// Packed world-space skinning rows. Follow the native pose between animation
// updates, carrying the previous sample with the eye during locomotion.
inline GpuMatrix SmoothCarriedBone(const GpuMatrix& previous, const GpuMatrix& target,
                                    const float eyeDelta[3], float alpha) noexcept
{
    GpuMatrix out{};
    float scale[3]{};
    for (int r = 0; r < 3; ++r) {
        const int i = r * 4;
        scale[r] = std::sqrt(math::Dot(&target[i], &target[i]));
        if (!std::isfinite(scale[r]) || scale[r] < .0001f ||
            math::Dot(&target[i], &previous[i]) <= 0.f) return target;
        for (int c = 0; c < 3; ++c)
            out[i+c] = previous[i+c] + alpha * (target[i+c] - previous[i+c]);
        const float last = previous[i+3] + eyeDelta[r];
        if (!std::isfinite(last) || std::abs(target[i+3] - last) > .75f) return target;
        out[i+3] = last + alpha * (target[i+3] - last);
    }
    // Keep the interpolated frame orthogonal so the gun retains its shape.
    if (!math::Normalize(out.data())) return target;
    const float projection = math::Dot(out.data(), &out[4]);
    for (int c = 0; c < 3; ++c) out[4+c] -= projection * out[c];
    if (!math::Normalize(&out[4])) return target;
    math::Cross(out.data(), &out[4], &out[8]);
    const float handedness = math::Dot(&out[8], &target[8]) < 0.f ? -1.f : 1.f;
    scale[2] *= handedness;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out[r*4+c] *= scale[r];
    return out;
}
}
