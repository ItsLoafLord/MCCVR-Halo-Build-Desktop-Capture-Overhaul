#pragma once
#include "runtime_types.h"

// Halo 3 (including Reclaimer), ODST and Reach already scale engine color.
// CE, H2 and H4 use their profile value once in the existing eye resolve.
constexpr float EyeResolveBrightness(GameTitle title, float value) noexcept
{
    if (title!=GameTitle::HaloCE && title!=GameTitle::Halo2 && title!=GameTitle::Halo4)
        return 1.0f;
    return value>=.5f && value<=2.f ? value : 1.0f;
}
