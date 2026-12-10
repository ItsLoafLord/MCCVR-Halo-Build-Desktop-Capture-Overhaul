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
// Additional native chdt anchors only affect the headset. Keep the original
// recording classification independent of the number of configurable regions.
inline int HeadsetGroup(int anchor) noexcept {
    switch (anchor) {
    case 22: return 5; // messaging (multiplayer event feed)
    case 39: case 40: return 6; // medals
    case 15: return 7; // equipment
    case 17: case 18: case 19: case 20: case 21: return 8; // territories
    case 25: case 26: case 27: case 28: case 37: return 9; // state messages and prompts
    default: return Group(anchor);
    }
}
// Reference points in normalized native eye space and in the 1920x1080 recording.
// Every pixel of a widget uses the same transform, including its engine scissor.
struct Anchor { float x, y, screenX, screenY; };
inline constexpr Anchor anchors[] = {
    {.27f,.46f,.085f,.11f}, {.50f,.46f,.50f,.11f}, {.73f,.46f,.915f,.11f},
    {.27f,.78f,.085f,.865f}, {.73f,.78f,.90f,.865f},
    {.30f,.68f,0,0}, {.30f,.62f,0,0}, {.72f,.50f,0,0}, {.50f,.60f,0,0}, {.50f,.65f,0,0}
};
inline constexpr float width=1920, height=1080;
struct Transform { float sx, sy, dx, dy; };
inline Transform Layout(int group, float w, float h, bool capture, float scale, float x, float y) {
    const Anchor a = group >= 0 && group < int(std::size(anchors)) ? anchors[group] : Anchor{.5f,.5f,.5f,.5f};
    if (capture) {
        const float s = (height / h) * scale;
        return {s,s,a.screenX*width-a.x*w*s,a.screenY*height-a.y*h*s};
    }
    return {scale,scale,w*(a.x*(1-scale)+x),h*(a.y*(1-scale)+y)};
}
// The native visor has already been inset by the engine's horizontal and
// vertical safe frame. Fit that rectangle to the recording before applying zoom.
inline Transform RecordingVisor(float left, float top, float w, float h, float scale,
                                float safeX = 1.f, float safeY = 1.f) noexcept {
    const float sx = width * scale / (w * safeX);
    const float sy = height * scale / (h * safeY);
    return {sx, sy, width * .5f - (left + w * .5f) * sx,
                    height * .5f - (top + h * .5f) * sy};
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
// Host UI quads can share an atlas or a draw site. Bind the combination.
inline std::atomic<uint64_t> hostArtwork[64]{};
inline constexpr int hostRegions[]{5, 10, 11};
inline int HostRegion(int key, unsigned w, unsigned h, const int (&assigned)[3][4]) noexcept {
    for (int group=0;group<3;++group)
        for (const int id : assigned[group])
            if (id && id==key) return hostRegions[group];
    return w==720 && h==92 ? 10 : -1; // measured Reclaimer chat texture
}
inline void ObserveHostArtwork(int key, unsigned w, unsigned h) noexcept {
    const uint64_t entry=(uint64_t(w)<<48)|(uint64_t(h)<<32)|unsigned(key);
    for (auto& slot : hostArtwork) {
        uint64_t old=slot.load(std::memory_order_relaxed);
        if (old==entry || (!old && slot.compare_exchange_strong(old,entry))) return;
    }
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
