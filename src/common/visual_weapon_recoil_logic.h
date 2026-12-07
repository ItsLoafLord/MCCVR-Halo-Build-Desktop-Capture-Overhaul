#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace visual_weapon_recoil
{
    inline constexpr float kStrengthMin = 0.0f;
    inline constexpr float kStrengthMax = 2.0f;
    inline constexpr float kStrengthDefault = 1.0f;

    inline constexpr float kMaxSubStepSec = 0.004f;
    inline constexpr float kMaxDtSec = 0.05f;

    // Hard physical safety envelopes (metres / degrees).
    inline constexpr float kMaxKickBackM = 0.085f;
    inline constexpr float kMaxPitchDeg = 22.0f;
    inline constexpr float kMinPitchDeg = -4.0f;
    inline constexpr float kMaxYawDeg = 5.0f;
    inline constexpr float kMaxRollDeg = 8.0f;
    inline constexpr float kMaxUpM = 0.030f;
    inline constexpr float kMinUpM = -0.006f;

    // Underdamped spring frequencies (rad/s) & damping ratios (zeta).
    inline constexpr float kKickWn = 28.0f;
    inline constexpr float kKickZeta = 0.78f;
    inline constexpr float kPitchWn = 22.0f;
    inline constexpr float kPitchZeta = 0.72f;
    inline constexpr float kUpWn = 24.0f;
    inline constexpr float kUpZeta = 0.80f;
    inline constexpr float kYawWn = 26.0f;
    inline constexpr float kYawZeta = 0.75f;
    inline constexpr float kRollWn = 26.0f;
    inline constexpr float kRollZeta = 0.75f;

    // Base velocity impulses at intensity = 1.0, strength = 1.0, one-handed.
    inline constexpr float kBaseKickBackVel = 1.43f;  // ~2.2 cm peak backward kick
    inline constexpr float kBasePitchVel = 185.0f;    // ~3.8 deg peak muzzle rise
    inline constexpr float kBaseUpVel = 0.31f;        // ~5.5 mm peak upward hop
    inline constexpr float kBaseYawVel = 44.0f;       // ~0.75 deg alternating yaw jitter
    inline constexpr float kBaseRollVel = 85.0f;      // ~1.45 deg slight roll torque

    inline constexpr float kMaxKickBackVel = 4.5f;
    inline constexpr float kMaxPitchVel = 520.0f;
    inline constexpr float kMaxUpVel = 0.95f;
    inline constexpr float kMaxYawVel = 160.0f;
    inline constexpr float kMaxRollVel = 260.0f;

    // Two-handed support grip damps muzzle rise/twist more strongly than shoulder kick.
    inline constexpr float kTwoHandRotationScale = 0.58f;
    inline constexpr float kTwoHandKickBackScale = 0.82f;
    inline constexpr float kTwoHandUpScale = 0.65f;

    struct VisualRecoilOffset
    {
        float pitchDeg = 0.0f; // + = muzzle pitches up
        float yawDeg = 0.0f;
        float rollDeg = 0.0f;
        float forwardM = 0.0f; // - = kicks backward toward shooter
        float upM = 0.0f;      // + = kicks upward
        bool active = false;
    };

    struct SpringAxis
    {
        float pos = 0.0f;
        float vel = 0.0f;
    };

    inline float ClampStrength(float strength) noexcept
    {
        if (!std::isfinite(strength))
            return kStrengthDefault;
        return std::clamp(strength, kStrengthMin, kStrengthMax);
    }

    inline float NormalizeIntensity(float rawIntensity) noexcept
    {
        if (!std::isfinite(rawIntensity) || rawIntensity <= 0.0f)
            return 0.75f;
        return std::clamp(rawIntensity, 0.35f, 1.35f);
    }

    struct HandRecoilState
    {
        SpringAxis kickBack{};
        SpringAxis pitch{};
        SpringAxis up{};
        SpringAxis yaw{};
        SpringAxis roll{};
        uint32_t shotIndex = 0;
        bool pendingEnvelopeRefine = false;
        float pendingRefineScale = 0.0f;
        bool pendingRefineSupported = false;

        void Reset() noexcept
        {
            kickBack = {};
            pitch = {};
            up = {};
            yaw = {};
            roll = {};
            shotIndex = 0;
            pendingEnvelopeRefine = false;
            pendingRefineScale = 0.0f;
            pendingRefineSupported = false;
        }

        void ApplyShotImpulse(float rawIntensity, float strength, bool supported) noexcept
        {
            const float clampedStrength = ClampStrength(strength);
            if (clampedStrength <= 0.0f)
                return;

            const float scale = NormalizeIntensity(rawIntensity) * clampedStrength;
            const float rotMul = supported ? kTwoHandRotationScale : 1.0f;
            const float kickMul = supported ? kTwoHandKickBackScale : 1.0f;
            const float upMul = supported ? kTwoHandUpScale : 1.0f;

            const float yawSign = (shotIndex & 1u) ? 1.0f : -1.0f;
            const float rollSign = (shotIndex % 3u) == 0u ? 1.0f
                : ((shotIndex & 1u) ? -0.85f : 0.75f);

            kickBack.vel = std::clamp(
                kickBack.vel + kBaseKickBackVel * scale * kickMul,
                -kMaxKickBackVel, kMaxKickBackVel);
            pitch.vel = std::clamp(
                pitch.vel + kBasePitchVel * scale * rotMul,
                -kMaxPitchVel, kMaxPitchVel);
            up.vel = std::clamp(
                up.vel + kBaseUpVel * scale * upMul,
                -kMaxUpVel, kMaxUpVel);
            yaw.vel = std::clamp(
                yaw.vel + kBaseYawVel * scale * rotMul * yawSign,
                -kMaxYawVel, kMaxYawVel);
            roll.vel = std::clamp(
                roll.vel + kBaseRollVel * scale * rotMul * rollSign,
                -kMaxRollVel, kMaxRollVel);

            ++shotIndex;
            pendingEnvelopeRefine = true;
            pendingRefineScale = clampedStrength;
            pendingRefineSupported = supported;
        }

        // Optional once-per-shot boost from tag-authored haptic motor envelope so
        // heavy weapons (Shotgun, Sniper, Rocket) kick harder than SMGs.
        void ApplyEnvelopeRefinement(float envelopeAmp) noexcept
        {
            if (!pendingEnvelopeRefine || !std::isfinite(envelopeAmp) || envelopeAmp <= 0.05f)
                return;

            pendingEnvelopeRefine = false;
            if (envelopeAmp <= 0.55f || pendingRefineScale <= 0.0f)
                return;

            const float extra = std::clamp((envelopeAmp - 0.55f) / 0.45f, 0.0f, 1.0f)
                * 0.55f * pendingRefineScale;
            const float rotMul = pendingRefineSupported ? kTwoHandRotationScale : 1.0f;
            const float kickMul = pendingRefineSupported ? kTwoHandKickBackScale : 1.0f;
            const float upMul = pendingRefineSupported ? kTwoHandUpScale : 1.0f;

            kickBack.vel = std::clamp(
                kickBack.vel + kBaseKickBackVel * extra * kickMul,
                -kMaxKickBackVel, kMaxKickBackVel);
            pitch.vel = std::clamp(
                pitch.vel + kBasePitchVel * extra * rotMul,
                -kMaxPitchVel, kMaxPitchVel);
            up.vel = std::clamp(
                up.vel + kBaseUpVel * extra * upMul,
                -kMaxUpVel, kMaxUpVel);
        }

        void Step(float dtSec, VisualRecoilOffset& out) noexcept
        {
            out = {};
            auto isFiniteState = [this]() noexcept {
                return std::isfinite(kickBack.pos) && std::isfinite(kickBack.vel) &&
                    std::isfinite(pitch.pos) && std::isfinite(pitch.vel) &&
                    std::isfinite(up.pos) && std::isfinite(up.vel) &&
                    std::isfinite(yaw.pos) && std::isfinite(yaw.vel) &&
                    std::isfinite(roll.pos) && std::isfinite(roll.vel);
            };
            if (!isFiniteState())
            {
                Reset();
                return;
            }

            if (std::isfinite(dtSec) && dtSec > 0.0f)
            {
                const float dt = (std::min)(dtSec, kMaxDtSec);
                const int steps = (std::max)(1, static_cast<int>(std::ceil(dt / kMaxSubStepSec)));
                const float h = dt / static_cast<float>(steps);

                auto stepAxis = [h](SpringAxis& axis, float wn, float zeta,
                                    float minPos, float maxPos) noexcept {
                    const float accel = -(wn * wn) * axis.pos - (2.0f * zeta * wn) * axis.vel;
                    axis.vel += accel * h;
                    axis.pos += axis.vel * h;
                    if (axis.pos > maxPos)
                    {
                        axis.pos = maxPos;
                        if (axis.vel > 0.0f)
                            axis.vel = 0.0f;
                    }
                    else if (axis.pos < minPos)
                    {
                        axis.pos = minPos;
                        if (axis.vel < 0.0f)
                            axis.vel = 0.0f;
                    }
                };

                for (int i = 0; i < steps; ++i)
                {
                    stepAxis(kickBack, kKickWn, kKickZeta, 0.0f, kMaxKickBackM);
                    stepAxis(pitch, kPitchWn, kPitchZeta, kMinPitchDeg, kMaxPitchDeg);
                    stepAxis(up, kUpWn, kUpZeta, kMinUpM, kMaxUpM);
                    stepAxis(yaw, kYawWn, kYawZeta, -kMaxYawDeg, kMaxYawDeg);
                    stepAxis(roll, kRollWn, kRollZeta, -kMaxRollDeg, kMaxRollDeg);
                }

                if (!isFiniteState())
                {
                    Reset();
                    return;
                }
            }

            const bool settled =
                std::fabs(kickBack.pos) < 1e-4f && std::fabs(kickBack.vel) < 1e-3f &&
                std::fabs(up.pos) < 1e-4f && std::fabs(up.vel) < 1e-3f &&
                std::fabs(pitch.pos) < 1e-3f && std::fabs(pitch.vel) < 1e-2f &&
                std::fabs(yaw.pos) < 1e-3f && std::fabs(yaw.vel) < 1e-2f &&
                std::fabs(roll.pos) < 1e-3f && std::fabs(roll.vel) < 1e-2f;
            if (settled)
            {
                kickBack = {};
                pitch = {};
                up = {};
                yaw = {};
                roll = {};
                pendingEnvelopeRefine = false;
                pendingRefineScale = 0.0f;
                pendingRefineSupported = false;
                return;
            }

            out.pitchDeg = std::clamp(pitch.pos, kMinPitchDeg, kMaxPitchDeg);
            out.yawDeg = std::clamp(yaw.pos, -kMaxYawDeg, kMaxYawDeg);
            out.rollDeg = std::clamp(roll.pos, -kMaxRollDeg, kMaxRollDeg);
            out.forwardM = -std::clamp(kickBack.pos, 0.0f, kMaxKickBackM);
            out.upM = std::clamp(up.pos, kMinUpM, kMaxUpM);
            out.active = true;
        }
    };

    // Fallback detector for titles or hosts (such as Project Reclaimer when
    // weapon haptics fall back to StockFallback) that have not observed native
    // per-shot callbacks in the current title generation.
    struct FallbackRumbleDetector
    {
        static constexpr float kMinTriggerAmp = 0.12f;
        static constexpr float kRisingDelta = 0.08f;
        static constexpr float kSustainedAmp = 0.25f;
        static constexpr float kCooldownSec = 0.075f;

        float prevAmp = 0.0f;
        float cooldownSec = 0.0f;

        void Reset() noexcept
        {
            prevAmp = 0.0f;
            cooldownSec = 0.0f;
        }

        float Sample(float currAmp, bool fireHeld, float dtSec) noexcept
        {
            const float cleanDt = (std::isfinite(dtSec) && dtSec > 0.0f)
                ? (std::min)(dtSec, kMaxDtSec)
                : 0.0f;
            cooldownSec = (std::max)(0.0f, cooldownSec - cleanDt);

            if (!std::isfinite(currAmp) || currAmp < 0.0f)
                currAmp = 0.0f;
            currAmp = std::clamp(currAmp, 0.0f, 1.0f);

            float impulse = 0.0f;
            if (fireHeld && currAmp >= kMinTriggerAmp)
            {
                const bool risingEdge = (currAmp - prevAmp) >= kRisingDelta;
                const bool sustainedPulse = (currAmp >= kSustainedAmp) && (cooldownSec <= 0.0f);
                if ((risingEdge && cooldownSec <= 0.03f) || sustainedPulse)
                {
                    impulse = std::clamp(currAmp, 0.35f, 1.15f);
                    cooldownSec = kCooldownSec;
                }
            }
            prevAmp = currAmp;
            return impulse;
        }
    };
} // namespace visual_weapon_recoil
