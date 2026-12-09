#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace hidden_area_mesh
{
struct Rect
{
    float left, right, bottom, top;
};

template<class Point>
bool Valid(std::span<const Point> points, std::span<const uint32_t> indices)
{
    return !points.empty() && !indices.empty() && indices.size() % 3 == 0 &&
        std::all_of(points.begin(), points.end(), [](const Point& point) {
            return std::isfinite(point.x) && std::isfinite(point.y);
        }) &&
        std::all_of(indices.begin(), indices.end(), [&](uint32_t index) {
            return index < points.size();
        });
}

// Largest centered rectangle of this aspect which avoids every hidden
// triangle's bounding box. The bounds deliberately err on the visible side.
template<class Point>
float CenteredSafeHalfHeight(Rect view, float aspect, std::span<const Point> points,
                            std::span<const uint32_t> indices)
{
    if (!(view.right > view.left && view.top > view.bottom && aspect > 0) ||
        !Valid(points, indices))
        return 0.0f;
    const float centerX = (view.left + view.right) * .5f;
    const float centerY = (view.bottom + view.top) * .5f;
    float halfHeight = std::min((view.right - view.left) * .5f / aspect,
                                (view.top - view.bottom) * .5f);
    for (size_t i = 0; i < indices.size(); i += 3)
    {
        const auto& a = points[indices[i]];
        const auto& b = points[indices[i + 1]];
        const auto& c = points[indices[i + 2]];
        const float dx = std::max({0.0f, std::min({a.x,b.x,c.x}) - centerX,
                                        centerX - std::max({a.x,b.x,c.x})});
        const float dy = std::max({0.0f, std::min({a.y,b.y,c.y}) - centerY,
                                        centerY - std::max({a.y,b.y,c.y})});
        halfHeight = std::min(halfHeight, std::max(dx / aspect, dy));
    }
    return halfHeight * .99f;
}
}
