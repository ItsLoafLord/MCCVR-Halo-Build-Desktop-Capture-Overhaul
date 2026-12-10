#pragma once
#include "runtime_types.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace halo3_presentation {
inline std::atomic<float> magnification{1.0f};
inline constexpr bool SupportsRecordingHud(GameTitle title) noexcept {
    return title == GameTitle::Halo3 || title == GameTitle::Halo3ODST;
}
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
// Headset customisation scales each region around its native eye-space pivot.
struct Point { float x, y; };
inline constexpr Point headsetPivots[] = {
    {.27f,.46f}, {.50f,.46f}, {.73f,.46f}, {.27f,.78f}, {.73f,.78f},
    {.30f,.68f}, {.30f,.62f}, {.72f,.50f}, {.50f,.60f}, {.50f,.65f}
};
inline constexpr float width=1920, height=1080;
struct Transform { float sx, sy, dx, dy; };
inline Transform HeadsetLayout(int group, float w, float h, float scale, float x, float y) {
    const Point a = group >= 0 && group < int(std::size(headsetPivots)) ? headsetPivots[group] : Point{.5f,.5f};
    return {scale,scale,w*(a.x*(1-scale)+x),h*(a.y*(1-scale)+y)};
}

// The native aim frame already contains the zoom HUD laid out for its flat picture.
// Replay its geometry in the same normalized bounds as the captured zoomed scene.
inline Transform RecordingZoomFrame(float eyeWidth, float eyeHeight) noexcept {
    return {width / eyeWidth, height / eyeHeight, 0.f, 0.f};
}

// Undo the eye's horizontal and vertical safe-frame scales before restoring
// Halo 3's stock widescreen margins. The viewport can be offset within the eye.
// At 100% all widgets share this map, preserving their authored relative placement.
inline constexpr float stockSafeFrame = .87f;
inline Transform RecordingLayout(int group, float left, float top, float w, float h,
                                 float safeX, float safeY, float scale,
                                 float drawShiftY = 0.f, float canvasHeight = 720.f) noexcept {
    const float sx = width * stockSafeFrame / (w * safeX);
    const float sy = height * stockSafeFrame / (h * safeY);
    const float dx = width * .5f - (left + w * .5f) * sx;
    // Undo the per-element height adjustment in native canvas units, before zoom.
    const float dy = height * .5f - (top + h * .5f) * sy
                     - drawShiftY * (height * stockSafeFrame / canvasHeight);
    // Zoom region art in place. The tracker origin is (55,661) on the
    // authored 1280x720 HUD canvas. Its rings, blips and label share this pivot.
    constexpr Point pivots[]{
        {.085f,.11f}, {.50f,.11f}, {.915f,.11f},
        {.5f + (55.f/1280.f-.5f)*stockSafeFrame, .5f + (661.f/720.f-.5f)*stockSafeFrame},
        {.90f,.865f}
    };
    const Point pivot = group >= 0 && group < int(std::size(pivots)) ? pivots[group] : Point{.5f,.5f};
    return {sx*scale, sy*scale, dx*scale + width*pivot.x*(1-scale),
                                dy*scale + height*pivot.y*(1-scale)};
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
