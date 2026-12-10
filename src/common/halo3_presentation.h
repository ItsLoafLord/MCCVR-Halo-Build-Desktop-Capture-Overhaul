#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace halo3_presentation {
inline std::atomic<float> magnification{1.0f};
// chdt placement anchors (Halo 3). Child placement resolves through anchor 12.
inline int Group(int anchor) {
    switch (anchor) {
    case 0: case 6: case 7: case 8: case 9: return 0;
    case 5: return 1;
    case 1: case 14: return 2;
    case 3: case 42: return 3;
    case 2: case 10: case 11: case 29: case 30: return 4;
    default: return -1;
    }
}
// Reference points in normalized native eye space and in the 1920x1080 recording.
// Every pixel of a widget uses the same transform, including its engine scissor.
struct Anchor { float x, y, screenX, screenY; };
inline constexpr Anchor anchors[] = {
    {.27f,.46f,.085f,.11f}, {.50f,.46f,.50f,.11f}, {.73f,.46f,.915f,.11f},
    {.27f,.78f,.085f,.865f}, {.73f,.78f,.90f,.865f}
};
inline constexpr float width=1920, height=1080;
struct Transform { float sx, sy, dx, dy; };
inline Transform Layout(int group, float w, float h, bool capture, float scale, float x, float y) {
    const Anchor a = group >= 0 && group < 5 ? anchors[group] : Anchor{.5f,.5f,.5f,.5f};
    if (capture) {
        const float s = (height / h) * scale;
        return {s,s,a.screenX*width-a.x*w*s,a.screenY*height-a.y*h*s};
    }
    return {scale,scale,w*(a.x*(1-scale)+x),h*(a.y*(1-scale)+y)};
}
// Map the native visor viewport, including its origin, onto the recording frame.
inline Transform RecordingVisor(float left, float top, float w, float h, float scale) noexcept {
    const float sx = width * scale / w;
    const float sy = height * scale / h;
    return {sx, sy, width * .5f * (1.f - scale) - left * sx,
                    height * .5f * (1.f - scale) - top * sy};
}
inline float CaptureScale(int group, bool visor, float master, const float (&regions)[5],
                          float visorScale) noexcept
{
    if (visor) return std::clamp(.01f * visorScale, .5f, 3.f);
    const float element = group >= 0 && group < 5 ? regions[group] : 100.0f;
    return std::min(0.0001f * master * element, 3.0f);
}

inline float ZoomTime(float factor, float msAt2x, float maxMs) {
    return .001f*std::min(maxMs, msAt2x*std::log2(std::clamp(factor,1.f,32.f)));
}
// Visor artwork can differ between HUD tag sets. The picker discovers actual draws.
// Include native anchor, widget index, and atlas size. Zero means an empty slot.
inline std::atomic<uint64_t> seen[256]{};
inline int WidgetKey(int anchor, int widget, unsigned w, unsigned h) {
    unsigned hash=2166136261u;
    for (unsigned value : {static_cast<unsigned>(anchor),static_cast<unsigned>(widget),w,h})
        hash=(hash^value)*16777619u;
    return int(hash%2147483646u)+1;
}
inline void Observe(int key, int anchor, int widget) {
    const uint64_t entry=(uint64_t(static_cast<uint16_t>(anchor+1))<<48) |
                         (uint64_t(static_cast<uint16_t>(widget))<<32) | static_cast<unsigned>(key);
    for (auto& slot : seen) {
        uint64_t found=slot.load(std::memory_order_relaxed);
        if (found==entry) return;
        if (found==0 && (slot.compare_exchange_strong(found,entry) || found==entry)) return;
    }
}
}
