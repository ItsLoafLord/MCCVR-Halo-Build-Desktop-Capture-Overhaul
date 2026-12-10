#pragma once
#include "dlss_logic.h"
#include <algorithm>
#include <cmath>

namespace viewer_arms
{
struct Point { float xyz[3]{}; };

struct Arm
{
    Point shoulder{}, elbow{}, wrist{};
    bool valid{}, showSleeve{};
};

struct Frame
{
    GameTitle title{};
    uint32_t generation{};
    uint64_t serial{};
    float unitsPerMetre{};
    Arm arms[2]{};
};

// GPU layout. Each endpoint contains tangent-plane XY, forward depth and angular radius.
struct Segment { float a[4]{}, b[4]{}; };
struct Mask { float uvToTangent[4]{}, bounds[4]{}; Segment segments[6]{}; };

inline void ProjectSegment(const Point& a, const Point& b, float radius,
                           const dlss::CameraSample& camera, Segment& out)
{
    float view[2][3]{};
    for (int i = 0; i < 2; ++i)
    {
        const float* p = i == 0 ? a.xyz : b.xyz;
        float delta[3]{p[0] - camera.position[0], p[1] - camera.position[1], p[2] - camera.position[2]};
        view[i][0] = dlss::Dot(delta, camera.right);
        view[i][1] = dlss::Dot(delta, camera.up);
        view[i][2] = dlss::Dot(delta, camera.forward);
        if (!dlss::Finite3(view[i])) return;
    }
    // Clip a segment crossing the eye plane before the perspective divide.
    const float nearZ = radius * .75f;
    if (view[0][2] < nearZ && view[1][2] < nearZ) return;
    for (int i = 0; i < 2; ++i)
    {
        if (view[i][2] < nearZ)
        {
            const auto& other = view[1 - i];
            const float t = (nearZ - view[i][2]) / (other[2] - view[i][2]);
            for (int axis = 0; axis < 2; ++axis)
                view[i][axis] += t * (other[axis] - view[i][axis]);
            view[i][2] = nearZ;
        }
        float* endpoint = i == 0 ? out.a : out.b;
        const float z = view[i][2];
        endpoint[0] = view[i][0] / z;
        endpoint[1] = view[i][1] / z;
        endpoint[2] = z;
        endpoint[3] = radius / z;
    }
}

inline Mask Project(const Frame& frame, const dlss::CameraSample& camera)
{
    Mask mask{};
    const auto& p = camera.projection;
    const float scale = frame.unitsPerMetre;
    if (!camera.valid || !p.valid || !(scale > 0) || !std::isfinite(scale) ||
        !(p.tanX > 0 && p.tanY > 0)) return mask;

    for (int i = 0; i < 2; ++i)
    {
        const auto& arm = frame.arms[i];
        if (!arm.valid) continue;
        auto* segments = mask.segments + i * 3;
        if (arm.showSleeve)
        {
            ProjectSegment(arm.shoulder, arm.elbow, .095f * scale, camera, segments[0]);
            ProjectSegment(arm.elbow, arm.wrist, .078f * scale, camera, segments[1]);
        }
        Point palm = arm.wrist;
        float direction[3]{};
        for (int axis = 0; axis < 3; ++axis)
            direction[axis] = arm.wrist.xyz[axis] - arm.elbow.xyz[axis];
        const float length = std::sqrt(dlss::Dot(direction, direction));
        if (length > .001f)
            for (int axis = 0; axis < 3; ++axis)
                palm.xyz[axis] += .115f * scale * direction[axis] / length;
        ProjectSegment(arm.wrist, palm, .10f * scale, camera, segments[2]);
    }

    bool first = true;
    for (const auto& segment : mask.segments)
    {
        if (!(segment.a[3] > 0 && segment.b[3] > 0)) continue;
        for (const float* v : {segment.a, segment.b})
        {
            for (int axis = 0; axis < 2; ++axis)
            {
                const float lo = v[axis] - v[3], hi = v[axis] + v[3];
                mask.bounds[axis] = first ? lo : std::min(mask.bounds[axis], lo);
                mask.bounds[axis + 2] = first ? hi : std::max(mask.bounds[axis + 2], hi);
            }
            first = false;
        }
    }
    if (!first)
    {
        mask.uvToTangent[0] = 2 * p.tanX;
        mask.uvToTangent[1] = -2 * p.tanY;
        mask.uvToTangent[2] = (-1 - p.centerX) * p.tanX;
        mask.uvToTangent[3] = (1 - p.centerY) * p.tanY;
    }
    return mask;
}
}
