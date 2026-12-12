#pragma once

#include "weapon_interaction_logic.h"
#include <algorithm>

namespace halo3_death_camera
{
using weapon_interaction::Quat;
using weapon_interaction::Vec;
using weapon_interaction::Dot;
using weapon_interaction::Rotate;

inline constexpr int kStock = 0;
inline constexpr int kFree = 1;
inline constexpr int kBody = 2;
inline constexpr int kDeadDirectorMode = 4;

inline bool FollowCountdown(bool alreadyFollowing, uint32_t lastUnit, uint32_t local,
                            bool directorKnown, int directorMode) noexcept
{
    if (lastUnit == UINT32_MAX || (local != UINT32_MAX && local != lastUnit)) return false;
    const bool following = directorKnown && (directorMode == 0 || directorMode == 1);
    return (local == UINT32_MAX && following) ||
           (alreadyFollowing && (local == UINT32_MAX || following || !directorKnown));
}

inline Vec Cross(Vec a, Vec b) noexcept
{
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

inline bool Normalize(Vec& v) noexcept
{
    const float lengthSquared = Dot(v, v);
    if (!std::isfinite(lengthSquared) || lengthSquared < .0001f) return false;
    v = v * (1.f / std::sqrt(lengthSquared));
    return true;
}

inline bool HeadBasis(Vec cameraForward, Vec cameraUp, Quat head, float entryYaw,
                      Vec& forward, Vec& up) noexcept
{
    if (!weapon_interaction::Normal(head) || !std::isfinite(entryYaw) ||
        !Normalize(cameraForward)) return false;
    Vec right = Cross(cameraForward, cameraUp);
    if (!Normalize(right)) return false;
    cameraUp = Cross(right, cameraForward);
    const Quat yawOrigin{0.f, std::sin(.5f*entryYaw), 0.f, std::cos(.5f*entryYaw)};
    const auto toCamera = [&](Vec axis) {
        const Vec local = Rotate(yawOrigin, Rotate(head, axis));
        return right*local.x + cameraUp*local.y - cameraForward*local.z;
    };
    forward = toCamera({0.f,0.f,-1.f});
    up = toCamera({0.f,1.f,0.f});
    return true;
}

// Offset along the fallen head's visor axis, never along the downturned
// gaze. Filter this point once so rotation cannot feed back into tracking.
inline Vec VisorPoint(Vec head,Vec outward,float scale,int forwardCm) noexcept
{
    if(!(scale>=.01f && scale<=10.f) || !Normalize(outward)) return head;
    return head+outward*(scale*.01f*std::clamp(forwardCm,0,25));
}

// Keep the local body's motion continuous across repeats of the same
// animation sample. Cap the lag in world space during fast ragdoll travel.
struct HeadFilter {
    uint64_t owner=UINT64_MAX, atUs=0;
    Vec position{}, previousSample{};
    uint64_t changedUs = 0;
    float samplePeriodUs = 30000.f;

    Vec Step(uint64_t key, uint64_t nowUs, Vec target, float unitsPerMetre) noexcept {
        if (key==owner && nowUs>atUs && nowUs-atUs<80000 && unitsPerMetre>0.f) {
            // Estimate the animation period from distinct poses, ignoring repeated render samples.
            const Vec movement = target - previousSample;
            if (Dot(movement, movement) > 1.e-10f) {
                const auto elapsed = nowUs - changedUs;
                if (elapsed >= 6000 && elapsed <= 60000)
                    samplePeriodUs += .25f * (float(elapsed) - samplePeriodUs);
                changedUs = nowUs;
                previousSample = target;
            }
            const Vec delta=target-position;
            const float distance=std::sqrt(Dot(delta,delta));
            if (distance>0.f && distance<unitsPerMetre) {
                const float lag=std::min(distance*std::exp(-float(nowUs-atUs)/std::clamp(samplePeriodUs * .8f, 12000.f, 32000.f)),
                                         .045f*unitsPerMetre);
                target=target-delta*(lag/distance);
            }
        } else {
            previousSample = target;
            changedUs = nowUs;
            samplePeriodUs = 30000.f;
        }
        owner=key;
        atUs=nowUs;
        position=target;
        return position;
    }
};

inline Vec Dolly(Vec offset, Vec forward, float stick, float dt, float unitsPerMetre) noexcept
{
    forward.z = 0.f;
    if (!Normalize(forward) || !std::isfinite(stick) || !std::isfinite(unitsPerMetre) ||
        unitsPerMetre <= 0.f || std::abs(stick) <= .2f) return offset;
    const float speed = std::copysign((std::min(std::abs(stick), 1.f)-.2f)/.8f, stick);
    const Vec next = offset + forward*(speed * std::clamp(dt, 0.f, .05f) * unitsPerMetre * 2.f);
    const float radius = unitsPerMetre * 8.f;
    const float distance = std::sqrt(Dot(next, next));
    return distance > radius ? next * (radius / distance) : next;
}
}
