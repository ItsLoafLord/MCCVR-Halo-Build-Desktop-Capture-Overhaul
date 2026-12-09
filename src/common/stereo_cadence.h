#pragma once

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
