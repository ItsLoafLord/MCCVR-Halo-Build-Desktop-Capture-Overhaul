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

// Sum the areas inside the actual eye rectangle. This is an upper bound
// when triangles overlap. A degenerate placeholder has no usable coverage.
template<class Point>
double HiddenFractionBound(Rect view, std::span<const Point> points,
                           std::span<const uint32_t> indices)
{
    if (!(view.right > view.left && view.top > view.bottom) || !Valid(points, indices))
        return 0;
    struct XY { double x, y; };
    double area = 0;
    for (size_t i = 0; i < indices.size(); i += 3)
    {
        XY polygon[8]{}, clipped[8]{};
        int count = 3;
        for (int j = 0; j < count; ++j) {
            const auto& p = points[indices[i+j]];
            polygon[j] = {p.x, p.y};
        }
        // Each half-plane adds at most one vertex to a convex polygon.
        for (int edge = 0; edge < 4 && count; ++edge) {
            const auto distance = [&](XY p) {
                if (edge == 0) return p.x - view.left;
                if (edge == 1) return view.right - p.x;
                return edge == 2 ? p.y - view.bottom : view.top - p.y;
            };
            int n = 0;
            XY a = polygon[count-1];
            for (int j = 0; j < count; ++j) {
                XY b = polygon[j];
                double da = distance(a), db = distance(b);
                if ((da < 0) != (db < 0)) {
                    double t = da / (da-db);
                    clipped[n++] = {a.x + t*(b.x-a.x), a.y + t*(b.y-a.y)};
                }
                if (db >= 0) clipped[n++] = b;
                a = b;
            }
            std::copy_n(clipped, n, polygon);
            count = n;
        }
        double twice = 0;
        for (int j = 0; j < count; ++j) {
            auto a = polygon[j], b = polygon[(j+1)%count];
            twice += a.x*b.y - a.y*b.x;
        }
        area += .5*std::abs(twice);
    }
    return std::min(1.0, area/((view.right-view.left)*(view.top-view.bottom)));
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
