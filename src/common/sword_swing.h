#pragma once
#include "weapon_animation_motion.h"
#include <algorithm>

namespace sword_swing
{
using weapon_animation::Pose;

// The trigger admits an actual animated pose. A tap keeps the native follow-through;
// the wrist returning to rest removes the overlay even when the trigger stays down.
inline float Weight(const Pose& rest, const Pose& current, float unitsPerMetre, uint64_t sinceFire, uint64_t durationMs = 1000)
{
    if (sinceFire >= durationMs || !std::isfinite(unitsPerMetre) || unitsPerMetre <= 0.f) return 0;
    const Pose delta = weapon_animation::Relative(rest, current);
    float distanceSquared = 0;
    for (float x : delta.translation) distanceSquared += x*x;
    const float metres = std::sqrt(distanceSquared) / unitsPerMetre;
    if (!std::isfinite(metres) || metres > 1.6f) return 0;
    const float angle = 1.f - .5f*(delta.rotation[0]+delta.rotation[4]+delta.rotation[8]-1.f);
    const float amount = std::clamp(std::max(metres/.12f, angle/.18f), 0.f, 1.f);
    const float fadeMs = std::min(180.f, float(durationMs) * .3f);
    const float fade = std::min(1.f, float(durationMs - sinceFire) / fadeMs);
    return amount*amount*(3.f-2.f*amount)*fade;
}

// Both poses are in the same local palette space. Preserve the user's mesh scaling separately.
inline bool Mix(const Pose& tracked, const Pose& native, float weight, Pose& out)
{
    if (!weapon_animation::Valid(tracked) || !weapon_animation::Valid(native)) return false;
    if (weight >= 1.f) {out=native;return true;}
    if (!weapon_animation::BlendRotation(tracked,native,weight,out)) return false;
    for (int i=0;i<3;++i)
        out.translation[i]=tracked.translation[i]+weight*(native.translation[i]-tracked.translation[i]);
    return weapon_animation::Valid(out);
}
}
