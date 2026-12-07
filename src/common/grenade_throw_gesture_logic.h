#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// Pure logic for the optional physical grenade throw gesture.
// Operates strictly in shared input / OpenXR tracking coordinates (+X right, +Y up, -Z forward)
// with zero engine hooks or projectile-physics changes, preserving vanilla throw arcs and
// speeds across MCC multiplayer, co-op, customs, Project Reclaimer, and all six Halo titles.
namespace grenade_throw
{
inline constexpr float kMinSpeedMps = 0.8f;
inline constexpr float kMaxSpeedMps = 5.0f;
inline constexpr float kDefaultSpeedMps = 2.0f;

inline constexpr int kMinAimLockMs = 100;
inline constexpr int kMaxAimLockMs = 500;
inline constexpr int kDefaultAimLockMs = 280;

inline constexpr float kMinSwingConeDeg = 15.0f;
inline constexpr float kMaxSwingConeDeg = 90.0f;
inline constexpr float kDefaultSwingConeDeg = 45.0f;

inline constexpr float kMinPitchBiasDeg = -15.0f;
inline constexpr float kMaxPitchBiasDeg = 15.0f;
inline constexpr float kDefaultPitchBiasDeg = 0.0f;

inline constexpr uint64_t kRingWindowNs = 120'000'000ull; // 120 ms rolling lookback
inline constexpr uint32_t kRingCapacity = 64;
inline constexpr uint64_t kDefaultPulseMs = 80;
inline constexpr uint64_t kMeleeVetoMs = 350;
inline constexpr float kMaxSaneSpeedMps = 20.0f;
inline constexpr float kMaxPitchRad = 1.45f;
inline constexpr uint64_t kMaxGapNs = 250'000'000ull;

enum class TriggerMode : int
{
    OnRelease = 0,
    OnVelocityThreshold = 1
};

enum class AimMode : int
{
    HmdAim = 0,
    SwingDirection = 1,
    WeaponAim = 2
};

enum class Phase : uint8_t
{
    Idle = 0,
    Armed = 1,
    Throwing = 2
};

struct Settings
{
    bool enabled = false;
    TriggerMode triggerMode = TriggerMode::OnRelease;
    AimMode aimMode = AimMode::HmdAim;
    float speedThresholdMps = kDefaultSpeedMps;
    uint64_t aimLockMs = kDefaultAimLockMs;
    uint64_t pulseMs = kDefaultPulseMs;
    float swingConeDeg = kDefaultSwingConeDeg;
    float pitchBiasDeg = kDefaultPitchBiasDeg;
    uint64_t windowNs = kRingWindowNs;
};

inline bool Finite3(const float v[3]) noexcept
{
    return v && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

inline bool Normalize3(const float in[3], float out[3]) noexcept
{
    if (!Finite3(in) || !out)
        return false;
    const float lenSq = in[0] * in[0] + in[1] * in[1] + in[2] * in[2];
    if (!std::isfinite(lenSq) || lenSq <= 1.0e-10f)
        return false;
    const float invLen = 1.0f / std::sqrt(lenSq);
    if (!std::isfinite(invLen))
        return false;
    out[0] = in[0] * invLen;
    out[1] = in[1] * invLen;
    out[2] = in[2] * invLen;
    return Finite3(out);
}

inline bool ForwardFromQuat(const float q[4], float out[3]) noexcept
{
    if (!q || !out)
        return false;
    if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2]) || !std::isfinite(q[3]))
        return false;
    const float nSq = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (!std::isfinite(nSq) || nSq <= 1.0e-10f)
        return false;
    const float invN = 1.0f / std::sqrt(nSq);
    const float x = q[0] * invN;
    const float y = q[1] * invN;
    const float z = q[2] * invN;
    const float w = q[3] * invN;
    // Rotate local forward {0, 0, -1} by unit quaternion (x, y, z, w).
    const float dir[3]{
        -2.0f * (x * z + w * y),
        -2.0f * (y * z - w * x),
        -(1.0f - 2.0f * (x * x + y * y))
    };
    return Normalize3(dir, out);
}

inline bool QuatFromForward(const float forward[3], float outQuat[4]) noexcept
{
    if (!outQuat)
        return false;
    float f[3]{};
    if (!Normalize3(forward, f))
        return false;

    const float zAxis[3]{-f[0], -f[1], -f[2]};
    const float refUp[3]{
        0.0f,
        std::fabs(f[1]) < 0.99f ? 1.0f : 0.0f,
        std::fabs(f[1]) < 0.99f ? 0.0f : 1.0f
    };
    const float rawX[3]{
        refUp[1] * zAxis[2] - refUp[2] * zAxis[1],
        refUp[2] * zAxis[0] - refUp[0] * zAxis[2],
        refUp[0] * zAxis[1] - refUp[1] * zAxis[0]
    };
    float xAxis[3]{};
    if (!Normalize3(rawX, xAxis))
        return false;
    const float rawY[3]{
        zAxis[1] * xAxis[2] - zAxis[2] * xAxis[1],
        zAxis[2] * xAxis[0] - zAxis[0] * xAxis[2],
        zAxis[0] * xAxis[1] - zAxis[1] * xAxis[0]
    };
    float yAxis[3]{};
    if (!Normalize3(rawY, yAxis))
        return false;

    // Rotation matrix M = [xAxis | yAxis | zAxis] -> quaternion (x, y, z, w).
    const float m00 = xAxis[0], m01 = yAxis[0], m02 = zAxis[0];
    const float m10 = xAxis[1], m11 = yAxis[1], m12 = zAxis[1];
    const float m20 = xAxis[2], m21 = yAxis[2], m22 = zAxis[2];
    const float trace = m00 + m11 + m22;
    float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
    if (trace > 0.0f)
    {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        qw = 0.25f * s;
        qx = (m21 - m12) / s;
        qy = (m02 - m20) / s;
        qz = (m10 - m01) / s;
    }
    else if (m00 > m11 && m00 > m22)
    {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        qw = (m21 - m12) / s;
        qx = 0.25f * s;
        qy = (m01 + m10) / s;
        qz = (m02 + m20) / s;
    }
    else if (m11 > m22)
    {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        qw = (m02 - m20) / s;
        qx = (m01 + m10) / s;
        qy = 0.25f * s;
        qz = (m12 + m21) / s;
    }
    else
    {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        qw = (m10 - m01) / s;
        qx = (m02 + m20) / s;
        qy = (m12 + m21) / s;
        qz = 0.25f * s;
    }
    const float nSq = qx * qx + qy * qy + qz * qz + qw * qw;
    if (!std::isfinite(nSq) || nSq <= 1.0e-10f)
        return false;
    const float invN = 1.0f / std::sqrt(nSq);
    outQuat[0] = qx * invN;
    outQuat[1] = qy * invN;
    outQuat[2] = qz * invN;
    outQuat[3] = qw * invN;
    return true;
}

inline bool ClampDirectionToCone(const float dir[3], const float ref[3], float maxAngleDeg, float out[3]) noexcept
{
    float d[3]{}, r[3]{};
    if (!Normalize3(dir, d) || !Normalize3(ref, r) || !out || !std::isfinite(maxAngleDeg))
        return false;
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float maxRad = std::clamp(maxAngleDeg, 0.0f, 180.0f) * kDegToRad;
    const float dot = std::clamp(d[0] * r[0] + d[1] * r[1] + d[2] * r[2], -1.0f, 1.0f);
    const float angle = std::acos(dot);
    if (angle <= maxRad)
    {
        std::memcpy(out, d, sizeof(d));
        return true;
    }
    const float perpRaw[3]{
        d[0] - r[0] * dot,
        d[1] - r[1] * dot,
        d[2] - r[2] * dot
    };
    float perp[3]{};
    if (!Normalize3(perpRaw, perp))
    {
        std::memcpy(out, r, sizeof(r));
        return true;
    }
    const float c = std::cos(maxRad);
    const float s = std::sin(maxRad);
    const float candidate[3]{
        r[0] * c + perp[0] * s,
        r[1] * c + perp[1] * s,
        r[2] * c + perp[2] * s
    };
    return Normalize3(candidate, out);
}

inline bool ApplyPitchBias(const float dir[3], float pitchBiasDeg, float out[3]) noexcept
{
    float d[3]{};
    if (!Normalize3(dir, d) || !out || !std::isfinite(pitchBiasDeg))
        return false;
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float yaw = std::atan2(d[0], -d[2]);
    const float pitch = std::asin(std::clamp(d[1], -1.0f, 1.0f));
    const float biasedPitch = std::clamp(pitch + pitchBiasDeg * kDegToRad, -kMaxPitchRad, kMaxPitchRad);
    const float cosP = std::cos(biasedPitch);
    const float candidate[3]{
        std::sin(yaw) * cosP,
        std::sin(biasedPitch),
        -std::cos(yaw) * cosP
    };
    return Normalize3(candidate, out);
}

inline bool ComputeThrowAimDirection(AimMode mode, const float hmdForward[3], bool hasSwingDir,
                                     const float swingDir[3], float coneDeg, float pitchBiasDeg,
                                     float outDir[3]) noexcept
{
    if (!outDir || mode == AimMode::WeaponAim)
        return false;
    float hmd[3]{};
    if (!Normalize3(hmdForward, hmd))
        return false;
    if (mode == AimMode::HmdAim)
    {
        std::memcpy(outDir, hmd, sizeof(hmd));
        return true;
    }
    float clamped[3]{};
    if (hasSwingDir && ClampDirectionToCone(swingDir, hmd, coneDeg, clamped))
        return ApplyPitchBias(clamped, pitchBiasDeg, outDir);
    return ApplyPitchBias(hmd, pitchBiasDeg, outDir);
}

struct VelocitySample
{
    uint64_t timeNs = 0;
    float velocity[3]{};
    float speed = 0.0f;
};

class VelocityRingBuffer
{
public:
    void Clear() noexcept
    {
        for (auto& sample : samples_)
            sample = {};
        head_ = 0;
        count_ = 0;
        latestTimeNs_ = 0;
    }

    uint64_t LatestTimeNs() const noexcept { return latestTimeNs_; }

    bool Push(uint64_t timeNs, const float velocity[3]) noexcept
    {
        if (timeNs == 0 || !Finite3(velocity))
            return false;
        const float speed = std::sqrt(velocity[0] * velocity[0] +
                                      velocity[1] * velocity[1] +
                                      velocity[2] * velocity[2]);
        if (!std::isfinite(speed) || speed > kMaxSaneSpeedMps)
            return false;
        if (latestTimeNs_ != 0)
        {
            if (timeNs == latestTimeNs_)
                return false;
            if (timeNs < latestTimeNs_ || timeNs - latestTimeNs_ > kMaxGapNs)
                Clear();
        }
        VelocitySample& dst = samples_[head_];
        dst.timeNs = timeNs;
        dst.velocity[0] = velocity[0];
        dst.velocity[1] = velocity[1];
        dst.velocity[2] = velocity[2];
        dst.speed = speed;
        head_ = (head_ + 1u) % kRingCapacity;
        if (count_ < kRingCapacity)
            ++count_;
        latestTimeNs_ = timeNs;
        return true;
    }

    bool QueryWindow(uint64_t refTimeNs, uint64_t windowNs, uint64_t minTimeNs,
                     float& outPeakSpeed, float outWeightedDir[3], bool& outHasDir) const noexcept
    {
        outPeakSpeed = 0.0f;
        outHasDir = false;
        if (outWeightedDir)
            outWeightedDir[0] = outWeightedDir[1] = outWeightedDir[2] = 0.0f;
        if (count_ == 0 || refTimeNs == 0)
            return false;

        bool found = false;
        float peak = 0.0f;
        for (uint32_t i = 0; i < count_; ++i)
        {
            const VelocitySample& s = samples_[i];
            if (s.timeNs < minTimeNs || s.timeNs > refTimeNs)
                continue;
            if (refTimeNs - s.timeNs > windowNs)
                continue;
            found = true;
            if (s.speed > peak)
                peak = s.speed;
        }
        if (!found)
            return false;
        outPeakSpeed = peak;
        if (peak <= 1.0e-4f || !outWeightedDir)
            return true;

        float accum[3]{};
        const float minIncludedSpeed = peak * 0.5f;
        for (uint32_t i = 0; i < count_; ++i)
        {
            const VelocitySample& s = samples_[i];
            if (s.timeNs < minTimeNs || s.timeNs > refTimeNs)
                continue;
            if (refTimeNs - s.timeNs > windowNs)
                continue;
            if (s.speed < minIncludedSpeed || s.speed <= 1.0e-4f)
                continue;
            // Weight by speed so near-peak frames dominate direction (weight * unit_dir == speed^2 * dir_unit).
            accum[0] += s.velocity[0] * s.speed;
            accum[1] += s.velocity[1] * s.speed;
            accum[2] += s.velocity[2] * s.speed;
        }
        outHasDir = Normalize3(accum, outWeightedDir);
        return true;
    }

private:
    VelocitySample samples_[kRingCapacity]{};
    uint32_t head_ = 0;
    uint32_t count_ = 0;
    uint64_t latestTimeNs_ = 0;
};

struct StepInput
{
    uint64_t nowMs = 0;
    bool bypass = false;
    bool grenadePressed = false;
    bool hmdForwardValid = false;
    float hmdForward[3]{0.0f, 0.0f, -1.0f};
    bool motionValid = false;
    uint64_t latestSampleTimeNs = 0;
    const VelocityRingBuffer* ring = nullptr;
    Settings settings{};
};

struct StepOutput
{
    Phase phase = Phase::Idle;
    bool suppressGrenade = false;
    bool injectGrenade = false;
    bool suspendTwoHand = false;
    bool aimOverrideActive = false;
    uint64_t aimLockUntilMs = 0;
    float aimDirection[3]{};
    bool primeHaptic = false;
    bool releaseHaptic = false;
    bool cancelled = false;
    float peakSpeed = 0.0f;
};

class StateMachine
{
public:
    void Reset() noexcept { *this = StateMachine{}; }
    Phase CurrentPhase() const noexcept { return phase_; }

    StepOutput Step(const StepInput& in) noexcept
    {
        StepOutput out{};
        if (in.bypass || !in.settings.enabled)
        {
            phase_ = Phase::Idle;
            pulseUntilMs_ = 0;
            aimLockUntilMs_ = 0;
            aimOverrideLatched_ = false;
            std::memset(latchedAimDir_, 0, sizeof(latchedAimDir_));
            armedAtSampleNs_ = 0;
            waitForReleaseSuppress_ = false;
            waitForReleasePassthrough_ = in.grenadePressed;
            return out;
        }

        if (!in.grenadePressed)
        {
            waitForReleaseSuppress_ = false;
            waitForReleasePassthrough_ = false;
        }

        const auto startThrow = [&](float peakSpeed, bool hasSwingDir, const float swingDir[3]) noexcept
        {
            phase_ = Phase::Throwing;
            pulseUntilMs_ = in.nowMs + in.settings.pulseMs;
            aimOverrideLatched_ = (in.settings.aimMode != AimMode::WeaponAim) && in.hmdForwardValid &&
                ComputeThrowAimDirection(in.settings.aimMode, in.hmdForward, hasSwingDir, swingDir,
                                         in.settings.swingConeDeg, in.settings.pitchBiasDeg, latchedAimDir_);
            aimLockUntilMs_ = aimOverrideLatched_ ? (in.nowMs + in.settings.aimLockMs) : 0;

            out.phase = Phase::Throwing;
            out.suppressGrenade = true;
            out.injectGrenade = in.settings.pulseMs > 0;
            out.suspendTwoHand = true;
            out.releaseHaptic = true;
            out.peakSpeed = peakSpeed;
            out.aimOverrideActive = aimOverrideLatched_ && (in.settings.aimLockMs > 0);
            out.aimLockUntilMs = out.aimOverrideActive ? aimLockUntilMs_ : 0;
            if (out.aimOverrideActive)
                std::memcpy(out.aimDirection, latchedAimDir_, sizeof(latchedAimDir_));
        };

        if (phase_ == Phase::Throwing)
        {
            const bool pulseActive = in.nowMs < pulseUntilMs_;
            const bool aimActive = aimOverrideLatched_ && in.nowMs < aimLockUntilMs_;
            if (!pulseActive && !aimActive)
            {
                phase_ = Phase::Idle;
                pulseUntilMs_ = 0;
                aimLockUntilMs_ = 0;
                aimOverrideLatched_ = false;
                if (waitForReleaseSuppress_ && in.grenadePressed)
                    out.suppressGrenade = true;
                return out;
            }
            out.phase = Phase::Throwing;
            out.suppressGrenade = true;
            out.injectGrenade = pulseActive;
            out.suspendTwoHand = true;
            out.aimOverrideActive = aimActive;
            out.aimLockUntilMs = aimActive ? aimLockUntilMs_ : 0;
            if (aimActive)
                std::memcpy(out.aimDirection, latchedAimDir_, sizeof(latchedAimDir_));
            return out;
        }

        if (phase_ == Phase::Idle)
        {
            if (waitForReleaseSuppress_)
            {
                out.suppressGrenade = true;
                return out;
            }
            if (waitForReleasePassthrough_)
                return out;
            if (in.grenadePressed)
            {
                phase_ = Phase::Armed;
                armedAtSampleNs_ = in.latestSampleTimeNs;
                out.phase = Phase::Armed;
                out.suppressGrenade = true;
                out.suspendTwoHand = true;
                out.primeHaptic = true;
            }
            return out;
        }

        // Phase::Armed
        float peakSpeed = 0.0f;
        float swingDir[3]{};
        bool hasSwingDir = false;
        if (in.ring && in.motionValid && in.latestSampleTimeNs > armedAtSampleNs_)
        {
            (void)in.ring->QueryWindow(in.latestSampleTimeNs, in.settings.windowNs,
                                       armedAtSampleNs_ + 1, peakSpeed, swingDir, hasSwingDir);
        }
        out.peakSpeed = peakSpeed;

        if (in.settings.triggerMode == TriggerMode::OnVelocityThreshold)
        {
            if (in.grenadePressed)
            {
                if (peakSpeed >= in.settings.speedThresholdMps)
                {
                    waitForReleaseSuppress_ = true;
                    startThrow(peakSpeed, hasSwingDir, swingDir);
                    return out;
                }
                out.phase = Phase::Armed;
                out.suppressGrenade = true;
                out.suspendTwoHand = true;
                return out;
            }
            phase_ = Phase::Idle;
            out.cancelled = true;
            return out;
        }

        // TriggerMode::OnRelease
        if (in.grenadePressed)
        {
            out.phase = Phase::Armed;
            out.suppressGrenade = true;
            out.suspendTwoHand = true;
            return out;
        }
        if (peakSpeed >= in.settings.speedThresholdMps)
        {
            startThrow(peakSpeed, hasSwingDir, swingDir);
            return out;
        }
        phase_ = Phase::Idle;
        out.cancelled = true;
        return out;
    }

private:
    Phase phase_ = Phase::Idle;
    uint64_t armedAtSampleNs_ = 0;
    uint64_t pulseUntilMs_ = 0;
    uint64_t aimLockUntilMs_ = 0;
    bool aimOverrideLatched_ = false;
    float latchedAimDir_[3]{};
    bool waitForReleaseSuppress_ = false;
    bool waitForReleasePassthrough_ = false;
};
}
