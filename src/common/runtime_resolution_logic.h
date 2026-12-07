#pragma once

#include <algorithm>
#include <cmath>

namespace runtime_resolution
{
// Keep Halo's canvas aspect. Round the required scale up to a hundredth
// so the tighter axis has enough source pixels for the visible eye crop.
inline unsigned MatchPercent(unsigned eyeW, unsigned eyeH,
                             unsigned cropW, unsigned cropH,
                             unsigned canvasW, unsigned canvasH) noexcept
{
    if (!eyeW || !eyeH || !cropW || !cropH || !canvasW || !canvasH ||
        cropW > eyeW || cropH > eyeH)
        return 0;
    const double width = double(eyeW) * eyeW / (double(cropW) * canvasW);
    const double height = double(eyeH) * eyeH / (double(cropH) * canvasH);
    return static_cast<unsigned>(std::min(275.0, std::ceil(100.0 * std::max(width, height))));
}
}
