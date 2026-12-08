#pragma once
#include "dlss_logic.h"
#include "reclaimer_host_logic.h"

namespace reclaimer_dlss
{
    // Published during D3D startup before installing the game hooks. A live settings
    // edit affects the next launch, never the dimensions of a running host window.
    inline dlss::RenderPlan launch{};
    inline dlss::RenderPlan QualityPlan(unsigned width, unsigned height) noexcept
    {
        if (!reclaimer_host::FitNativeRenderSize(width, height)) return {};
        // A multiple of six gives Quality an even, exact 2:3 input.
        auto align = [](unsigned value) { return (value + 3) / 6 * 6; };
        width = align(width);
        height = align(height);
        unsigned w = width / 3 * 2, h = height / 3 * 2;
        if (!reclaimer_host::FitNativeRenderSize(w,h) || w*3 != width*2 || h*3 != height*2) return {};
        dlss::RenderPlan plan{};
        plan.outputW = static_cast<int>(width); plan.outputH = static_cast<int>(height);
        plan.renderW = static_cast<int>(w); plan.renderH = static_cast<int>(h);
        plan.mode = dlss::Quality::MaxQuality;
        plan.dlss = true;
        return plan;
    }
}
