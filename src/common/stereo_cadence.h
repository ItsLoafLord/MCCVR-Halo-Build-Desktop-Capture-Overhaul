#pragma once

// These indices are saved in existing player configs. Append new choices.
namespace stereo_fg {
inline constexpr int Off=0, Adaptive=1, Validate=2, Fixed=3, Nvidia=4;
inline constexpr int Mode(int value) noexcept {
    return value>=Off && value<=Nvidia ? value : Off;
}
// The legacy interpolation profiles belong to Reclaimer only.
inline constexpr int Selection(bool reclaimer, bool mccNvidia, int reclaimerMode) noexcept {
    return reclaimer ? Mode(reclaimerMode) : (mccNvidia ? Nvidia : Off);
}
inline constexpr const char* Name(int mode) noexcept {
    return mode==Nvidia ? "NVIDIA DLSS-G 2x" : mode==Fixed ? "Fixed 2x" : mode==Adaptive ? "Adaptive 2x" :
        mode==Validate ? "Measure" : "Off";
}
inline constexpr bool Generates(int mode) noexcept {
    return mode==Nvidia || mode==Fixed || mode==Adaptive;
}
}

// A midpoint consumes a second OpenXR display slot. Only opt in after a
// sustained native run near or below half refresh. Never use the cadence
// imposed by our own extra WaitFrame as evidence of native performance.
struct StereoCadence {
    unsigned samples{}, slow{}, remaining{};
    double total{}, baseline{};
    // Do not put a synthetic view in front of a real one unless the
    // runtime has already offered two adjacent display opportunities.
    static bool Adjacent(bool render, double beforeMs, double afterMs, double periodMs) noexcept {
        return render && periodMs > 0 &&
            beforeMs >= .8*periodMs && beforeMs <= 1.2*periodMs &&
            afterMs >= .8*periodMs && afterMs <= 1.2*periodMs;
    }
    // Fixed never enters the measurement / cool-down cycle. Quality
    // measurement also needs consecutive samples, but never submits them.
    bool CaptureMode(int mode, double elapsedMs, double periodMs) noexcept {
        if (mode==stereo_fg::Adaptive) return Allow(elapsedMs,periodMs);
        return mode==stereo_fg::Nvidia || mode==stereo_fg::Fixed || mode==stereo_fg::Validate;
    }
    bool Allow(double elapsedMs, double periodMs) noexcept {
        if (!(periodMs > 0 && elapsedMs > 0 && elapsedMs <= 3.5*periodMs)) {
            *this = {};
            return false;
        }
        const double slots = elapsedMs / periodMs;
        if (remaining) {
            total += slots;
            if (++samples == 12) {
                // Drop back to native if extra submissions cost real frames.
                if (total > 12*(baseline + .12)) remaining = 1;
                samples = 0;
                total = 0;
            }
            if (--remaining) return true;
            *this = {};
            return false;
        }
        total += slots;
        if (slots >= 1.7) ++slow;
        if (++samples < 24) return false;
        baseline = total/24;
        if (slow >= 18 && baseline >= 1.95 && baseline <= 2.8)
            remaining = 96; // periodically remeasure without synthetic frames
        samples = slow = 0;
        total = 0;
        return remaining != 0;
    }
};

// Count only consecutive gameplay submissions. The first endpoint anchors
// time and is excluded from the following interval. F1 holds the last result.
struct StereoRateWindow {
    int mode=-1;
    unsigned real{}, generated{};
    unsigned long long start{};
    float realFps{}, generatedFps{};
    bool Add(int selected, unsigned long long now, bool midpoint) noexcept {
        if (mode!=selected || now<start) {
            *this={}; mode=selected; start=now;
            return false;
        }
        ++real;
        if (midpoint) ++generated;
        const auto elapsed=now-start;
        if (elapsed<1000) return false;
        realFps=static_cast<float>(1000.0*real/elapsed);
        generatedFps=static_cast<float>(1000.0*generated/elapsed);
        start=now;
        real=generated=0;
        return true;
    }
};
