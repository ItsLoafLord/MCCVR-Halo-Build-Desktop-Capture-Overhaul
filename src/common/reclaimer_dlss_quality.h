#pragma once
#include <atomic>
#include "dlss_logic.h"
#include "reclaimer_host_logic.h"

namespace reclaimer_dlss
{
    // The host's input dimensions are chosen before its swapchain exists.
    inline dlss::RenderPlan launch{};
    inline dlss::RenderPlan nativeCanvas{};

    inline dlss::RenderPlan NativeCanvas(unsigned width, unsigned height) noexcept
    {
        if (!reclaimer_host::FitNativeRenderSize(width, height))
            return {};
        const int w = static_cast<int>(width);
        const int h = static_cast<int>(height);
        return {w, h, w, h, dlss::Quality::Dlaa, false};
    }

    inline bool MatchesCanvas(const dlss::RenderPlan& plan, unsigned width, unsigned height) noexcept
    {
        return width && height && width == static_cast<unsigned>(plan.renderW) &&
            height == static_cast<unsigned>(plan.renderH);
    }
    // The render and window threads exchange one complete plan after DXGI
    // confirms the resize. The host's maximum dimensions both fit in 13 bits.
    inline constexpr unsigned kDimensionBits = 13;
    inline constexpr uint64_t kDimensionMask = (uint64_t{1} << kDimensionBits) - 1;
    static_assert(reclaimer_host::kNativeRenderMaxWidth <= kDimensionMask &&
                  reclaimer_host::kNativeRenderMaxHeight <= kDimensionMask);

    inline uint64_t Pack(const dlss::RenderPlan& plan) noexcept
    {
        return uint64_t(plan.renderW) | (uint64_t(plan.renderH) << kDimensionBits) |
            (uint64_t(plan.outputW) << (2 * kDimensionBits)) |
            (uint64_t(plan.outputH) << (3 * kDimensionBits)) |
            (uint64_t(plan.mode) << (4 * kDimensionBits)) |
            (uint64_t(plan.dlss) << (4 * kDimensionBits + 3));
    }

    inline dlss::RenderPlan Unpack(uint64_t value) noexcept
    {
        const auto dimension = [value](unsigned index) {
            return static_cast<int>((value >> (index * kDimensionBits)) & kDimensionMask);
        };
        return {dimension(2), dimension(3), dimension(0), dimension(1),
            static_cast<dlss::Quality>((value >> (4 * kDimensionBits)) & 7),
            ((value >> (4 * kDimensionBits + 3)) & 1) != 0};
    }

    inline std::atomic<uint64_t> activeCanvas{0};
    inline dlss::RenderPlan ActiveCanvas() noexcept
    {
        return Unpack(activeCanvas.load(std::memory_order_acquire));
    }

    inline unsigned AlignedOutput(unsigned output, unsigned maximum, dlss::Quality mode) noexcept
    {
        // Reclaimer requires even input dimensions; NGX can require the exact
        // rounded input for an output size, especially in Ultra Performance.
        constexpr int offsets[]{0, 2, -2, 4, -4};
        for (int offset : offsets)
        {
            const int candidate = static_cast<int>(output) + offset;
            if (candidate <= 0 || static_cast<unsigned>(candidate) > maximum)
                continue;
            const int input = dlss::ScaleRender(candidate, 1.0f / dlss::ModeRatio(mode));
            if (input > 0 && input % 2 == 0)
                return static_cast<unsigned>(candidate);
        }
        return 0;
    }

    inline dlss::RenderPlan Plan(unsigned width, unsigned height, dlss::Quality mode,
                                 unsigned headsetWidth = 0, unsigned headsetHeight = 0) noexcept
    {
        if (!reclaimer_host::FitNativeRenderSize(width, height))
            return {};

        unsigned maxWidth = reclaimer_host::kNativeRenderMaxWidth;
        unsigned maxHeight = reclaimer_host::kNativeRenderMaxHeight;
        const double headsetPixels = static_cast<double>(headsetWidth) * headsetHeight;
        const double outputPixels = static_cast<double>(width) * height;
        if (headsetPixels > 0 && headsetPixels < outputPixels)
        {
            // The game uses a landscape raster and stretches into the XR eye.
            // Cap total pixels while preserving the game's raster aspect.
            const double scale = std::sqrt(headsetPixels / outputPixels);
            maxWidth = width = static_cast<unsigned>(width * scale) & ~1u;
            maxHeight = height = static_cast<unsigned>(height * scale) & ~1u;
        }

        width = AlignedOutput(width, maxWidth, mode);
        height = AlignedOutput(height, maxHeight, mode);
        const float scale = 1.0f / dlss::ModeRatio(mode);
        const unsigned inputWidth = dlss::ScaleRender(static_cast<int>(width), scale);
        const unsigned inputHeight = dlss::ScaleRender(static_cast<int>(height), scale);
        if (inputWidth < reclaimer_host::kNativeRenderMinWidth ||
            inputHeight < reclaimer_host::kNativeRenderMinHeight)
            return {};

        return {static_cast<int>(width), static_cast<int>(height),
                static_cast<int>(inputWidth), static_cast<int>(inputHeight), mode, true};
    }
}
