#pragma once
#include "runtime_types.h"

namespace stereo_fg {
// Each renderer proves that both color images belong to this prepared view
// differently. Success uploading a texture alone also includes replay frames.
struct Sources {
    uint64_t serial{}, ceSerial{}, leftRaster{}, rightRaster{};
    bool halo2Exact{}, reachExact{}, halo4Exact{};
};
constexpr bool CurrentPair(GameTitle title, const Sources& s) noexcept {
    if (!s.serial) return false;
    switch (title) {
    case GameTitle::HaloCE: return s.ceSerial==s.serial;
    case GameTitle::Halo2: return s.halo2Exact;
    case GameTitle::HaloReach: return s.reachExact;
    case GameTitle::Halo4: return s.halo4Exact;
    case GameTitle::Halo3:
    case GameTitle::Halo3ODST: return s.leftRaster==s.serial && s.rightRaster==s.serial;
    default: return false;
    }
}
constexpr bool CurrentGeometry(GameTitle title, uint64_t serial, uint64_t depthSerial,
                               bool camera, bool depth, bool direct, bool copied, bool leased) noexcept {
    if (!camera || !depth || !serial || serial!=depthSerial) return false;
    // CE holds both views until the presentation lease ends. Other renderers
    // must retain a copy per eye, never the engine's recycled depth surface.
    return title==GameTitle::HaloCE ? leased : copied && !direct && !leased;
}
constexpr bool MatchingColor(bool upscaling, unsigned reconstructedEyes, bool diagnostic) noexcept {
    return !diagnostic && reconstructedEyes==(upscaling ? 2u : 0u);
}
}
