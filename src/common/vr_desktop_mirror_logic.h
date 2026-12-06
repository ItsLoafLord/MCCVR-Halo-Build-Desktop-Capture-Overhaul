#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// Where one headset eye goes in the game's backbuffer so the window shows it with its true proportions. The window
// stretches the backbuffer to its own shape (Project Reclaimer's 2912x2100 onto a 3840x2160 window), so the crop is
// worked out against the window's aspect and then expressed in backbuffer pixels. The eye covers the window, centred;
// the overflow on one axis is cropped.
namespace vr_desktop_mirror
{
inline bool CropViewport(float tanX, float tanY, long windowWidth, long windowHeight, unsigned backbufferWidth,
                         unsigned backbufferHeight, float& left, float& top, float& width, float& height) noexcept
{
    if (!std::isfinite(tanX) || !std::isfinite(tanY) || tanX <= 0.0f || tanY <= 0.0f || windowWidth <= 0 ||
        windowHeight <= 0 || !backbufferWidth || !backbufferHeight)
        return false;
    const float eyeAspect = tanX / tanY;
    const float windowAspect = static_cast<float>(windowWidth) / static_cast<float>(windowHeight);
    width = static_cast<float>(backbufferWidth);
    height = static_cast<float>(backbufferHeight);
    if (eyeAspect >= windowAspect)
        width *= eyeAspect / windowAspect;
    else
        height *= windowAspect / eyeAspect;
    left = (static_cast<float>(backbufferWidth) - width) * 0.5f;
    top = (static_cast<float>(backbufferHeight) - height) * 0.5f;
    return std::isfinite(width) && std::isfinite(height) && width <= 32767.0f && height <= 32767.0f;
}

enum class EyeSelection : int
{
    Left = 0,
    Right = 1,
};

inline constexpr float kFovMinDeg = 50.0f;
inline constexpr float kFovMaxDeg = 120.0f;
inline constexpr float kFovDefaultDeg = 90.0f;
inline constexpr float kSmoothingMin = 0.0f;
inline constexpr float kSmoothingMax = 1.0f;
inline constexpr float kSmoothingDefault = 0.0f;
inline constexpr float kCoverSafetyScale = 0.995f;
inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;
inline constexpr float kSnapAngleRad = 25.0f * kDegToRad;
inline constexpr float kMaxDtSec = 0.1f;
inline constexpr float kMinTauSec = 0.04f;
inline constexpr float kMaxTauSec = 0.80f;

struct Quat
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Mat3
{
    float m[9] = {
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,
    };
};

inline float Clamp(float value, float low, float high) noexcept
{
    return value < low ? low : (value > high ? high : value);
}

inline bool IsFiniteQuat(const Quat& q) noexcept
{
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

inline bool IsFiniteUnit(const Quat& q) noexcept
{
    if (!IsFiniteQuat(q))
        return false;
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return std::isfinite(lenSq) && lenSq > 0.5f && lenSq < 1.5f;
}

inline Quat Normalize(const Quat& q) noexcept
{
    if (!IsFiniteQuat(q))
        return {};
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(lenSq > 1.0e-8f))
        return {};
    const float inv = 1.0f / std::sqrt(lenSq);
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline Quat Conjugate(const Quat& q) noexcept
{
    return {-q.x, -q.y, -q.z, q.w};
}

inline Quat Mul(const Quat& a, const Quat& b) noexcept
{
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

inline Vec3 Cross(const Vec3& a, const Vec3& b) noexcept
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline float Dot(const Vec3& a, const Vec3& b) noexcept
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 NormalizeVec3(const Vec3& v) noexcept
{
    const float lenSq = Dot(v, v);
    if (!std::isfinite(lenSq) || !(lenSq > 1.0e-12f))
        return {};
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3 Rotate(const Quat& q, const Vec3& v) noexcept
{
    const Vec3 u{q.x, q.y, q.z};
    Vec3 c1 = Cross(u, v);
    c1.x += q.w * v.x;
    c1.y += q.w * v.y;
    c1.z += q.w * v.z;
    const Vec3 c2 = Cross(u, c1);
    return {v.x + 2.0f * c2.x, v.y + 2.0f * c2.y, v.z + 2.0f * c2.z};
}

inline float AngleBetween(const Quat& a, const Quat& b) noexcept
{
    const Quat na = Normalize(a);
    Quat nb = Normalize(b);
    const float dot = na.x * nb.x + na.y * nb.y + na.z * nb.z + na.w * nb.w;
    if (dot < 0.0f)
        nb = {-nb.x, -nb.y, -nb.z, -nb.w};
    const float dx = na.x - nb.x, dy = na.y - nb.y, dz = na.z - nb.z, dw = na.w - nb.w;
    const float sx = na.x + nb.x, sy = na.y + nb.y, sz = na.z + nb.z, sw = na.w + nb.w;
    const float diff = std::sqrt(dx * dx + dy * dy + dz * dz + dw * dw);
    const float sum = std::sqrt(sx * sx + sy * sy + sz * sz + sw * sw);
    return 4.0f * std::atan2(diff, sum);
}

inline Quat Slerp(const Quat& a, const Quat& b, float t) noexcept
{
    const float u = Clamp(t, 0.0f, 1.0f);
    const Quat na = Normalize(a);
    Quat nb = Normalize(b);
    float dot = na.x * nb.x + na.y * nb.y + na.z * nb.z + na.w * nb.w;
    if (dot < 0.0f)
    {
        nb = {-nb.x, -nb.y, -nb.z, -nb.w};
        dot = -dot;
    }
    if (dot > 0.9995f)
    {
        return Normalize({
            na.x + u * (nb.x - na.x),
            na.y + u * (nb.y - na.y),
            na.z + u * (nb.z - na.z),
            na.w + u * (nb.w - na.w),
        });
    }
    const float theta0 = std::acos(Clamp(dot, 0.0f, 1.0f));
    const float theta = theta0 * u;
    const float sinTheta0 = std::sin(theta0);
    const float sinTheta = std::sin(theta);
    const float s0 = std::cos(theta) - dot * sinTheta / sinTheta0;
    const float s1 = sinTheta / sinTheta0;
    return Normalize({
        s0 * na.x + s1 * nb.x,
        s0 * na.y + s1 * nb.y,
        s0 * na.z + s1 * nb.z,
        s0 * na.w + s1 * nb.w,
    });
}

inline Quat FromAxisAngle(const Vec3& axis, float angleRad) noexcept
{
    const Vec3 n = NormalizeVec3(axis);
    if (Dot(n, n) < 0.5f || !std::isfinite(angleRad))
        return {};
    const float half = angleRad * 0.5f;
    const float s = std::sin(half);
    return Normalize({n.x * s, n.y * s, n.z * s, std::cos(half)});
}

// OpenXR right-handed Y-up, -Z-forward intrinsic Yaw -> Pitch -> Roll: RotY(yaw) * RotX(pitch) * RotZ(roll).
inline Quat FromYawPitchRoll(float yawRad, float pitchRad, float rollRad) noexcept
{
    const Quat qYaw = FromAxisAngle({0.0f, 1.0f, 0.0f}, yawRad);
    const Quat qPitch = FromAxisAngle({1.0f, 0.0f, 0.0f}, pitchRad);
    const Quat qRoll = FromAxisAngle({0.0f, 0.0f, 1.0f}, rollRad);
    return Normalize(Mul(Mul(qYaw, qPitch), qRoll));
}

inline Mat3 ToMat3(const Quat& q) noexcept
{
    const Quat n = Normalize(q);
    const float xx = n.x * n.x;
    const float yy = n.y * n.y;
    const float zz = n.z * n.z;
    const float xy = n.x * n.y;
    const float xz = n.x * n.z;
    const float yz = n.y * n.z;
    const float wx = n.w * n.x;
    const float wy = n.w * n.y;
    const float wz = n.w * n.z;
    return {{
        1.0f - 2.0f * (yy + zz), 2.0f * (xy - wz),        2.0f * (xz + wy),
        2.0f * (xy + wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz - wx),
        2.0f * (xz - wy),        2.0f * (yz + wx),        1.0f - 2.0f * (xx + yy),
    }};
}

// Cancels head roll while keeping the forward gaze direction identical; smoothly fades out near zenith/nadir.
inline Quat StripRoll(const Quat& q) noexcept
{
    const Quat n = Normalize(q);
    const Vec3 fwd = Rotate(n, {0.0f, 0.0f, -1.0f});
    const Vec3 curRight = Rotate(n, {1.0f, 0.0f, 0.0f});
    const float absY = std::fabs(fwd.y);
    if (absY >= 0.98f)
        return n;
    const Vec3 levelRight = NormalizeVec3(Cross(fwd, {0.0f, 1.0f, 0.0f}));
    if (Dot(levelRight, levelRight) < 0.5f)
        return n;
    const Vec3 levelUp = Cross(levelRight, fwd);
    const float roll = std::atan2(Dot(curRight, levelUp), Dot(curRight, levelRight));
    const float weight = Clamp((0.98f - absY) / 0.08f, 0.0f, 1.0f);
    return Normalize(Mul(n, FromAxisAngle({0.0f, 0.0f, 1.0f}, -roll * weight)));
}

struct ViewerParams
{
    int eye = 0;
    float horizontalFovDeg = kFovDefaultDeg;
    float smoothing = kSmoothingDefault;
    bool levelHorizon = false;
};

struct FrustumResult
{
    float outTanX = 0.0f;
    float outTanY = 0.0f;
    float coverTanX = 0.0f;
    float coverTanY = 0.0f;
    float effectiveHorizontalFovDeg = 0.0f;
    float effectiveVerticalFovDeg = 0.0f;
    float maxCoverHorizontalFovDeg = 0.0f;
    bool valid = false;
};

inline bool ComputeDesktopFrustum(float coverHalfXRad, float coverHalfYRad, long windowWidth, long windowHeight,
                                  float requestedHorizontalFovDeg, float smoothing, bool levelHorizon,
                                  FrustumResult& out) noexcept
{
    out = {};
    if (!std::isfinite(coverHalfXRad) || !std::isfinite(coverHalfYRad) ||
        coverHalfXRad <= 0.0f || coverHalfXRad >= 1.55f ||
        coverHalfYRad <= 0.0f || coverHalfYRad >= 1.55f ||
        windowWidth <= 0 || windowHeight <= 0)
        return false;

    const double coverTanXd = std::tan(static_cast<double>(coverHalfXRad));
    const double coverTanYd = std::tan(static_cast<double>(coverHalfYRad));
    const double windowAspect = static_cast<double>(windowWidth) / static_cast<double>(windowHeight);
    if (!std::isfinite(coverTanXd) || !std::isfinite(coverTanYd) || !std::isfinite(windowAspect) ||
        coverTanXd <= 0.0 || coverTanYd <= 0.0 || windowAspect <= 0.0)
        return false;

    const float s = std::isfinite(smoothing) ? Clamp(smoothing, kSmoothingMin, kSmoothingMax) : 0.0f;
    const float reserve = (s > 0.005f) ? (0.04f + 0.06f * s) : (levelHorizon ? 0.05f : 0.0f);

    const double maxTanX = coverTanXd * static_cast<double>(kCoverSafetyScale) * static_cast<double>(1.0f - reserve);
    const double maxTanY = coverTanYd * static_cast<double>(kCoverSafetyScale) * static_cast<double>(1.0f - reserve);
    const float clampedReqDeg = std::isfinite(requestedHorizontalFovDeg)
        ? Clamp(requestedHorizontalFovDeg, kFovMinDeg, kFovMaxDeg)
        : kFovDefaultDeg;
    const double reqTanX = std::tan(0.5 * static_cast<double>(clampedReqDeg) * static_cast<double>(kDegToRad));
    const double reqTanY = reqTanX / windowAspect;
    if (!(reqTanX > 0.0) || !(reqTanY > 0.0))
        return false;

    const double fit = std::min(1.0, std::min(maxTanX / reqTanX, maxTanY / reqTanY));
    const double outTanX = reqTanX * fit;
    const double outTanY = reqTanY * fit;
    const double maxCoverTanX = std::min(coverTanXd, coverTanYd * windowAspect) * static_cast<double>(kCoverSafetyScale);

    out.outTanX = static_cast<float>(outTanX);
    out.outTanY = static_cast<float>(outTanY);
    out.coverTanX = static_cast<float>(coverTanXd);
    out.coverTanY = static_cast<float>(coverTanYd);
    out.effectiveHorizontalFovDeg = static_cast<float>(2.0 * std::atan(outTanX)) * kRadToDeg;
    out.effectiveVerticalFovDeg = static_cast<float>(2.0 * std::atan(outTanY)) * kRadToDeg;
    out.maxCoverHorizontalFovDeg = static_cast<float>(2.0 * std::atan(maxCoverTanX)) * kRadToDeg;
    out.valid = std::isfinite(out.outTanX) && std::isfinite(out.outTanY) &&
        out.outTanX > 0.0f && out.outTanY > 0.0f;
    return out.valid;
}

inline bool FitsInCover(const Quat& qRel, float outTanX, float outTanY, float coverTanX, float coverTanY) noexcept
{
    if (!IsFiniteQuat(qRel) || !(outTanX > 0.0f) || !(outTanY > 0.0f) ||
        !(coverTanX > 0.0f) || !(coverTanY > 0.0f))
        return false;
    const float safeTanX = coverTanX * kCoverSafetyScale;
    const float safeTanY = coverTanY * kCoverSafetyScale;
    const Quat n = Normalize(qRel);
    const Vec3 corners[4] = {
        {-outTanX, +outTanY, -1.0f},
        {+outTanX, +outTanY, -1.0f},
        {-outTanX, -outTanY, -1.0f},
        {+outTanX, -outTanY, -1.0f},
    };
    for (const Vec3& c : corners)
    {
        const Vec3 r = Rotate(n, c);
        if (!(r.z < -1.0e-4f))
            return false;
        const float invNegZ = -1.0f / r.z;
        if (std::fabs(r.x * invNegZ) > safeTanX || std::fabs(r.y * invNegZ) > safeTanY)
            return false;
    }
    return true;
}

inline Quat ClampRelativeRotationToCover(const Quat& baseQ, const Quat& desiredQ, float outTanX, float outTanY,
                                         float coverTanX, float coverTanY) noexcept
{
    const Quat desired = Normalize(desiredQ);
    if (FitsInCover(desired, outTanX, outTanY, coverTanX, coverTanY))
        return desired;

    Quat loQ = Normalize(baseQ);
    if (!FitsInCover(loQ, outTanX, outTanY, coverTanX, coverTanY))
    {
        loQ = Quat{};
        if (!FitsInCover(loQ, outTanX, outTanY, coverTanX, coverTanY))
            return Quat{};
    }

    float lo = 0.0f;
    float hi = 1.0f;
    Quat best = loQ;
    for (int iter = 0; iter < 16; ++iter)
    {
        const float mid = 0.5f * (lo + hi);
        const Quat candidate = Slerp(loQ, desired, mid);
        if (FitsInCover(candidate, outTanX, outTanY, coverTanX, coverTanY))
        {
            lo = mid;
            best = candidate;
        }
        else
        {
            hi = mid;
        }
    }
    return best;
}

inline Quat ClampRelativeSmooth1D(const Quat& qRel, float outTanX, float outTanY, float coverTanX,
                                  float coverTanY) noexcept
{
    const Quat n = Normalize(qRel);
    const Vec3 fwd = Rotate(n, {0.0f, 0.0f, -1.0f});
    const float yaw = std::atan2(-fwd.x, -fwd.z);
    const float pitch = std::asin(Clamp(fwd.y, -1.0f, 1.0f));
    const Quat qNoRoll = Normalize(Mul(FromAxisAngle({0.0f, 1.0f, 0.0f}, yaw),
                                       FromAxisAngle({1.0f, 0.0f, 0.0f}, pitch)));
    const Quat qRollOnly = Normalize(Mul(Conjugate(qNoRoll), n));
    const Vec3 rightRoll = Rotate(qRollOnly, {1.0f, 0.0f, 0.0f});
    const float roll = std::atan2(rightRoll.y, rightRoll.x);

    const float safeTanX = coverTanX * kCoverSafetyScale;
    const float safeTanY = coverTanY * kCoverSafetyScale;
    const float marginH = std::max(0.0f, std::atan(safeTanX) - std::atan(outTanX));
    const float marginV = std::max(0.0f, std::atan(safeTanY) - std::atan(outTanY));
    const float marginR = std::min(marginH, marginV) * 0.5f;

    const Quat q1d = FromYawPitchRoll(
        Clamp(yaw, -marginH, marginH),
        Clamp(pitch, -marginV, marginV),
        Clamp(roll, -marginR, marginR));
    return ClampRelativeRotationToCover(Quat{}, q1d, outTanX, outTanY, coverTanX, coverTanY);
}

struct alignas(16) ShaderConstants
{
    float rotRow0[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    float rotRow1[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    float rotRow2[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    float frustum[4] = {1.0f, 1.0f, 0.5f, 0.5f}; // {outTanX, outTanY, 0.5/coverTanX, 0.5/coverTanY}
};
static_assert(sizeof(ShaderConstants) == 64, "Desktop viewer constant buffer must match HLSL layout");

struct RotationSmootherState
{
    bool valid = false;
    int64_t lastTimeNs = 0;
    int lastEye = -1;
    uint64_t lastContextEpoch = 0;
    Quat smoothed{};

    void Reset() noexcept
    {
        valid = false;
        lastTimeNs = 0;
    }
};

inline bool StepDesktopViewer(RotationSmootherState& state, int64_t displayTimeNs, uint64_t contextEpoch,
                              const Quat& actualOrientation, float coverHalfXRad, float coverHalfYRad,
                              long windowWidth, long windowHeight, const ViewerParams& params,
                              ShaderConstants& outConstants, FrustumResult& outFrustum) noexcept
{
    outConstants = {};
    if (!ComputeDesktopFrustum(coverHalfXRad, coverHalfYRad, windowWidth, windowHeight,
                               params.horizontalFovDeg, params.smoothing, params.levelHorizon, outFrustum))
        return false;

    const auto writeConstants = [&](const Quat& qRel) {
        const Mat3 m = ToMat3(qRel);
        outConstants.rotRow0[0] = m.m[0];
        outConstants.rotRow0[1] = m.m[1];
        outConstants.rotRow0[2] = m.m[2];
        outConstants.rotRow0[3] = 0.0f;
        outConstants.rotRow1[0] = m.m[3];
        outConstants.rotRow1[1] = m.m[4];
        outConstants.rotRow1[2] = m.m[5];
        outConstants.rotRow1[3] = 0.0f;
        outConstants.rotRow2[0] = m.m[6];
        outConstants.rotRow2[1] = m.m[7];
        outConstants.rotRow2[2] = m.m[8];
        outConstants.rotRow2[3] = 0.0f;
        outConstants.frustum[0] = outFrustum.outTanX;
        outConstants.frustum[1] = outFrustum.outTanY;
        outConstants.frustum[2] = 0.5f / outFrustum.coverTanX;
        outConstants.frustum[3] = 0.5f / outFrustum.coverTanY;
    };

    if (!IsFiniteUnit(actualOrientation))
    {
        state.Reset();
        writeConstants(Quat{});
        return true;
    }

    const Quat qActual = Normalize(actualOrientation);
    const float s = std::isfinite(params.smoothing) ? Clamp(params.smoothing, kSmoothingMin, kSmoothingMax) : 0.0f;
    const bool smoothingOn = s > 0.005f;

    bool snap = !state.valid || state.lastEye != params.eye || state.lastContextEpoch != contextEpoch ||
                displayTimeNs < state.lastTimeNs;
    float dt = 0.0f;
    if (!snap)
    {
        dt = static_cast<float>(displayTimeNs - state.lastTimeNs) * 1.0e-9f;
        if (!std::isfinite(dt) || dt < 0.0f || dt > kMaxDtSec ||
            AngleBetween(state.smoothed, qActual) > kSnapAngleRad)
            snap = true;
    }

    state.lastTimeNs = displayTimeNs;
    state.lastEye = params.eye;
    state.lastContextEpoch = contextEpoch;

    Quat qRelSmooth{};
    if (!smoothingOn || snap)
    {
        state.smoothed = qActual;
        state.valid = true;
        qRelSmooth = Quat{};
    }
    else
    {
        const float tau = kMinTauSec + s * s * (kMaxTauSec - kMinTauSec);
        const float alpha = 1.0f - std::exp(-dt / tau);
        const Quat qDesired = Slerp(state.smoothed, qActual, alpha);
        const Quat qRelRaw = Normalize(Mul(Conjugate(qActual), qDesired));
        qRelSmooth = ClampRelativeSmooth1D(qRelRaw, outFrustum.outTanX, outFrustum.outTanY,
                                           outFrustum.coverTanX, outFrustum.coverTanY);
        state.smoothed = Normalize(Mul(qActual, qRelSmooth));
        state.valid = true;
    }

    Quat qRelFinal = qRelSmooth;
    if (params.levelHorizon)
    {
        const Quat qTarget = StripRoll(state.smoothed);
        const Quat qRelLeveled = Normalize(Mul(Conjugate(qActual), qTarget));
        qRelFinal = ClampRelativeRotationToCover(qRelSmooth, qRelLeveled, outFrustum.outTanX, outFrustum.outTanY,
                                                 outFrustum.coverTanX, outFrustum.coverTanY);
    }
    else if (!FitsInCover(qRelFinal, outFrustum.outTanX, outFrustum.outTanY,
                          outFrustum.coverTanX, outFrustum.coverTanY))
    {
        qRelFinal = ClampRelativeRotationToCover(Quat{}, qRelFinal, outFrustum.outTanX, outFrustum.outTanY,
                                                 outFrustum.coverTanX, outFrustum.coverTanY);
    }

    writeConstants(qRelFinal);
    return true;
}

inline bool ProjectDesktopUv(const ShaderConstants& c, float u, float v, float& eyeU, float& eyeV) noexcept
{
    const float dx = (2.0f * u - 1.0f) * c.frustum[0];
    const float dy = (1.0f - 2.0f * v) * c.frustum[1];
    const float dz = -1.0f;
    const float rx = c.rotRow0[0] * dx + c.rotRow0[1] * dy + c.rotRow0[2] * dz;
    const float ry = c.rotRow1[0] * dx + c.rotRow1[1] * dy + c.rotRow1[2] * dz;
    const float rz = c.rotRow2[0] * dx + c.rotRow2[1] * dy + c.rotRow2[2] * dz;
    if (!(rz < -1.0e-5f))
        return false;
    const float invNegZ = -1.0f / rz;
    eyeU = 0.5f + (rx * invNegZ) * c.frustum[2];
    eyeV = 0.5f - (ry * invNegZ) * c.frustum[3];
    return std::isfinite(eyeU) && std::isfinite(eyeV);
}
} // namespace vr_desktop_mirror

