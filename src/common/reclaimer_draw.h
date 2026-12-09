#pragma once
#include "runtime_types.h"
#include "hook_cost_logic.h"
#include "hud_visibility.h"
#include <atomic>

namespace reclaimer_draw
{
    // The caller checks the host before doing any title or HUD work.
    constexpr bool Eligible(bool reclaimer, GameTitle title, bool original) noexcept
    {
        return reclaimer && title == GameTitle::Halo3 && !original;
    }

    constexpr bool Ordinary(bool hostUi, bool hidden, hud_visibility::DrawSource source) noexcept
    {
        return !hostUi && !hidden && source == hud_visibility::DrawSource::None;
    }

    // Alternate sparse reference and optimized samples in ABBA order to
    // reduce drift when the number of players in view changes during a run.
    constexpr unsigned kSpacing = 31, kSamples = 24;
    constexpr bool Original(unsigned sample) noexcept
    {
        return sample % 4 == 0 || sample % 4 == 3;
    }

    struct Series
    {
        hook_cost::Totals totals[hook_cost::kSites]{};
        uint64_t frames{}, ticks{};
        void add(const hook_cost::Totals* sample, uint64_t elapsed) noexcept
        {
            ++frames;
            ticks += elapsed;
            for (size_t i = 0; i < hook_cost::kSites; ++i) {
                totals[i].calls += sample[i].calls;
                totals[i].ownTicks += sample[i].ownTicks;
                totals[i].nativeTicks += sample[i].nativeTicks;
            }
        }
    };

    // Production stays optimized outside of the twelve reference samples.
    inline std::atomic<bool> reference{false};
    enum class State { Idle, Requested, Running, Cancel, Complete, Unavailable };
    inline std::atomic<State> state{State::Idle};
    inline std::atomic<unsigned> progress{};
    struct Result { double ms{}, calls{}; };
    inline Result results[2]{}; // published by the render thread via Complete
}
