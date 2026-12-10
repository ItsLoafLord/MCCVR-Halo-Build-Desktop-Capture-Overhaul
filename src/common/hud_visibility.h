#pragma once
#include <cstdint>

// Owned native gameplay HUD callbacks still execute their complete engine
// work. Only their GPU draws are omitted. Never use this around menu or world
// rendering. Nesting and exception cleanup belong to each native callback.
namespace hud_visibility
{
inline thread_local unsigned depth=0;
inline bool Hidden() noexcept { return depth!=0; }
enum class DrawSource : unsigned char { None, Widget, MotionTracker };
// Signed displacement actually applied to this draw, in native HUD units (Y grows down).
inline thread_local float drawShiftY=0;

// Snapshot the record selected by native frame setup on the render thread.
// It can differ from scanner settings during a level transition or on a custom map.
struct CaptureFrame
{
    uint64_t serial{};
    float canvasHeight{}, safeX{}, safeY{};
    static CaptureFrame FromRecord(uint64_t serial, uint32_t h, float x, float y) noexcept {
        if (!serial || h < 64 || h > 8192) return {};
        if (x == 0 && y == 0) x = y = 1; // native frame setup bypasses safe-frame scaling
        if (!(x >= .15f && x <= 1.05f && y >= .15f && y <= 1.05f)) return {};
        return {serial, static_cast<float>(h), x, y};
    }
};
inline thread_local CaptureFrame captureFrame{};
inline thread_local int anchor=-1, widget=-1;
inline thread_local DrawSource drawSource = DrawSource::None;

}
