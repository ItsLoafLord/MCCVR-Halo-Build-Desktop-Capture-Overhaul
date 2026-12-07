#pragma once

// Effective mode only: never overwrite the user's saved on-foot preference.
inline bool UseSmoothVrTurn(bool savedSmooth,bool vehicleSmooth,bool seated) noexcept
{
    return savedSmooth||(vehicleSmooth&&seated);
}

// Disable right-stick turning on foot while keeping vehicle/seat turning working.
inline bool VrTurnAllowed(bool disableOnFoot,bool seated) noexcept
{
    return !disableOnFoot||seated;
}
