#pragma once

#include "dlss_logic.h"
#include "viewer_arm_mask.h"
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

enum class OutputResolution : int
{
    MatchWindow = 0,
    Res1080p = 1,
    Res1440p = 2,
    Res2160p = 3,
};

struct OutputDimensions
{
    uint32_t width = 0;
    uint32_t height = 0;
    bool dedicatedWindow = false;
};

inline constexpr int kResolutionMin = 0;
inline constexpr int kResolutionMax = 3;
inline constexpr int kResolutionDefault = 0;
inline constexpr float kAspect16By9 = 16.0f / 9.0f;

inline constexpr float kFovMinDeg = 50.0f;
inline constexpr float kFovMaxDeg = 120.0f;
inline constexpr float kFovDefaultDeg = 90.0f;
inline constexpr float kSmoothingMin = 0.0f;
inline constexpr float kSmoothingMax = 1.0f;
inline constexpr float kSmoothingDefault = 0.0f;
inline constexpr float kVerticalFramingMaxPercent = 25.0f;
inline constexpr float kMotionBlurMin = 0.0f;
inline constexpr float kMotionBlurMax = 1.0f;
inline constexpr float kMotionBlurDefault = 0.5f;
inline constexpr float kCoverSafetyScale = 0.995f;
inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;
inline constexpr float kSnapAngleRad = 25.0f * kDegToRad;
inline constexpr float kMaxDtSec = 0.1f;
inline constexpr float kMinTauSec = 0.04f;
inline constexpr float kMaxTauSec = 0.80f;
inline constexpr float kMotionBlurVelTauSec = 0.025f;
inline constexpr float kMotionBlurDeadbandRadPerSec = 0.03f;
inline constexpr float kMotionBlurRampSpanRadPerSec = 0.05f;
inline constexpr float kMotionBlurMaxShutterSec = 0.036f;
inline constexpr float kMotionBlurMaxHalfAngleRad = 4.5f * kDegToRad;
inline constexpr float kMotionBlurMaxHalfUv = 0.08f;

inline OutputDimensions ResolveOutputResolution(int preset) noexcept
{
    switch (preset)
    {
    case static_cast<int>(OutputResolution::Res1080p):
        return {1920u, 1080u, true};
    case static_cast<int>(OutputResolution::Res1440p):
        return {2560u, 1440u, true};
    case static_cast<int>(OutputResolution::Res2160p):
        return {3840u, 2160u, true};
    default:
        return {0u, 0u, false};
    }
}

struct TargetViewport
{
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    long frustumWidth = 0;
    long frustumHeight = 0;
    bool letterboxed = false;
};

inline bool ComputeTargetViewport(long windowWidth, long windowHeight, uint32_t backbufferWidth,
                                  uint32_t backbufferHeight, bool force16By9, TargetViewport& out) noexcept
{
    out = {};
    if (windowWidth <= 0 || windowHeight <= 0 || !backbufferWidth || !backbufferHeight ||
        backbufferWidth > 16384u || backbufferHeight > 16384u)
        return false;
    const double bbW = static_cast<double>(backbufferWidth);
    const double bbH = static_cast<double>(backbufferHeight);
    if (!force16By9)
    {
        out.left = 0.0f;
        out.top = 0.0f;
        out.width = static_cast<float>(bbW);
        out.height = static_cast<float>(bbH);
        out.frustumWidth = windowWidth;
        out.frustumHeight = windowHeight;
        out.letterboxed = false;
        return true;
    }

    const double winAspect = static_cast<double>(windowWidth) / static_cast<double>(windowHeight);
    constexpr double kTargetAspect = 16.0 / 9.0;
    double fracX = 1.0;
    double fracY = 1.0;
    if (std::fabs(winAspect - kTargetAspect) > 0.002)
    {
        if (winAspect > kTargetAspect)
            fracX = kTargetAspect / winAspect;
        else
            fracY = winAspect / kTargetAspect;
    }
    out.width = static_cast<float>(bbW * fracX);
    out.height = static_cast<float>(bbH * fracY);
    out.left = static_cast<float>((bbW - out.width) * 0.5);
    out.top = static_cast<float>((bbH - out.height) * 0.5);
    out.frustumWidth = 1600;
    out.frustumHeight = 900;
    out.letterboxed = (fracX < 0.999) || (fracY < 0.999);
    return std::isfinite(out.width) && std::isfinite(out.height) &&
        out.width > 0.0f && out.height > 0.0f;
}

// Fit the content in the viewer's display-space rectangle. Its
// drawing surface can have a different aspect from the physical window.
inline void ContainViewerContent(float aspect, TargetViewport& viewport) noexcept
{
    if (!std::isfinite(aspect) || aspect <= 0.0f ||
        viewport.frustumWidth <= 0 || viewport.frustumHeight <= 0)
        return;
    const float displayAspect =
        static_cast<float>(viewport.frustumWidth) / static_cast<float>(viewport.frustumHeight);
    const float width = viewport.width * std::min(1.0f, aspect / displayAspect);
    const float height = viewport.height * std::min(1.0f, displayAspect / aspect);
    viewport.letterboxed |= width < viewport.width || height < viewport.height;
    viewport.left += (viewport.width - width) * 0.5f;
    viewport.top += (viewport.height - height) * 0.5f;
    viewport.width = width;
    viewport.height = height;
}

inline bool ComputeContainViewport(uint32_t srcWidth, uint32_t srcHeight, uint32_t dstWidth,
                                   uint32_t dstHeight, TargetViewport& out) noexcept
{
    out = {};
    if (!srcWidth || !srcHeight || !dstWidth || !dstHeight ||
        srcWidth > 16384u || srcHeight > 16384u || dstWidth > 16384u || dstHeight > 16384u)
        return false;
    const double srcAspect = static_cast<double>(srcWidth) / static_cast<double>(srcHeight);
    const double dstAspect = static_cast<double>(dstWidth) / static_cast<double>(dstHeight);
    const double dW = static_cast<double>(dstWidth);
    const double dH = static_cast<double>(dstHeight);
    if (std::fabs(srcAspect - dstAspect) <= 0.002)
    {
        out.left = 0.0f;
        out.top = 0.0f;
        out.width = static_cast<float>(dW);
        out.height = static_cast<float>(dH);
        out.frustumWidth = static_cast<long>(dstWidth);
        out.frustumHeight = static_cast<long>(dstHeight);
        out.letterboxed = false;
        return true;
    }
    if (srcAspect > dstAspect)
    {
        out.width = static_cast<float>(dW);
        out.height = static_cast<float>(dW / srcAspect);
    }
    else
    {
        out.height = static_cast<float>(dH);
        out.width = static_cast<float>(dH * srcAspect);
    }
    out.left = static_cast<float>((dW - out.width) * 0.5);
    out.top = static_cast<float>((dH - out.height) * 0.5);
    out.frustumWidth = static_cast<long>(srcWidth);
    out.frustumHeight = static_cast<long>(srcHeight);
    out.letterboxed = true;
    return std::isfinite(out.width) && std::isfinite(out.height) &&
        out.width > 0.0f && out.height > 0.0f;
}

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

// Convert the rasterized Halo eye basis (X forward, Y left, Z up) into
// viewer yaw, pitch and roll. Pitch comes from the forward axis; the up
// vector preserves roll even when looking almost straight up or down.
inline bool RasterEyeOrientation(const float f[3], const float u[3], Quat& result) noexcept
{
    const Vec3 forward{f[0],f[1],f[2]}, up{u[0],u[1],u[2]};
    if (!(std::fabs(Dot(forward,forward)-1.f)<.02f &&
          std::fabs(Dot(up,up)-1.f)<.02f && std::fabs(Dot(forward,up))<.02f)) return false;
    const float horizontal=std::hypot(f[0],f[1]);
    const float yaw=horizontal>1.e-6f ? std::atan2(f[1],f[0]) : 0.f;
    const float pitch=std::atan2(f[2],horizontal);
    const float c=std::cos(yaw), s=std::sin(yaw);
    const float roll=std::atan2(c*u[1]-s*u[0],
        horizontal*u[2]-f[2]*(c*u[0]+s*u[1]));
    result=FromYawPitchRoll(yaw,pitch,roll);
    return true;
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

struct SubmittedEyeCrop
{
    float scaleX = 1.0f, scaleY = 1.0f;
    float offsetX = 0.0f, offsetY = 0.0f;
    float aspect = 0.0f;
    float horizontalFovDeg = 0.0f, verticalFovDeg = 0.0f;
};

inline SubmittedEyeCrop SubmittedCrop(int x, int y, int w, int h, int textureW, int textureH,
                                      float left, float right, float down, float up) noexcept
{
    if (w <= 0 || h <= 0 || w > textureW || h > textureH || x < 0 || y < 0 ||
        x > textureW - w || y > textureH - h || !(right > left && up > down))
        return {};
    const float aspect = (std::tan(right) - std::tan(left)) / (std::tan(up) - std::tan(down));
    if (!std::isfinite(aspect) || aspect <= 0.0f)
        return {};
    return {float(w) / textureW, float(h) / textureH, float(x) / textureW, float(y) / textureH,
            aspect, (right - left) * kRadToDeg, (up - down) * kRadToDeg};
}

struct ViewerParams
{
    int eye = 0;
    float horizontalFovDeg = kFovDefaultDeg;
    float smoothing = kSmoothingDefault;
    bool levelHorizon = false;
    bool motionBlur = false;
    float motionBlurStrength = kMotionBlurDefault;
    float verticalFramingPercent = 0.0f;
    SubmittedEyeCrop submittedEye{};
    float haloStrength = 0.0f;
    dlss::CameraSample motionCamera{};
    uint64_t motionSerial = 0, motionSpace = 0;
};

inline float ClampVerticalFramingPercent(float percent) noexcept
{
    return std::isfinite(percent) ? Clamp(percent, -kVerticalFramingMaxPercent, kVerticalFramingMaxPercent) : 0.0f;
}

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

inline bool FitsInCover(const Quat& qRel, float outTanX, float outTanY, float coverTanX, float coverTanY,
                        float verticalOffsetUv = 0.0f) noexcept
{
    if (!IsFiniteQuat(qRel) || !(outTanX > 0.0f) || !(outTanY > 0.0f) ||
        !(coverTanX > 0.0f) || !(coverTanY > 0.0f))
        return false;
    const float safeTanX = coverTanX * kCoverSafetyScale;
    const float safeTanY = coverTanY * kCoverSafetyScale;
    const Quat n = Normalize(qRel);
    const float top = ((0.5f + verticalOffsetUv) * 2.0f) * outTanY;
    const float bottom = ((-0.5f + verticalOffsetUv) * 2.0f) * outTanY;
    const Vec3 corners[4] = {
        {-outTanX, top, -1.0f},
        {+outTanX, top, -1.0f},
        {-outTanX, bottom, -1.0f},
        {+outTanX, bottom, -1.0f},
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

inline float FitVerticalFraming(const Quat& view, const FrustumResult& frustum, float percent) noexcept
{
    const float requested = ClampVerticalFramingPercent(percent) * 0.01f;
    if (requested == 0.0f)
        return 0.0f;
    const auto fits = [&](float offset) {
        return FitsInCover(view, frustum.outTanX, frustum.outTanY,
                           frustum.coverTanX, frustum.coverTanY, offset);
    };
    if (fits(requested))
        return requested;
    float safe = 0.0f;
    float outside = 1.0f;
    for (int i = 0; i < 16; ++i)
    {
        const float fraction = (safe + outside) * 0.5f;
        if (fits(fraction * requested))
            safe = fraction;
        else
            outside = fraction;
    }
    return safe * requested;
}

inline Quat ClampRelativeRotationToCover(const Quat& baseQ, const Quat& desiredQ, float outTanX, float outTanY,
                                         float coverTanX, float coverTanY, float verticalOffsetUv = 0.0f) noexcept
{
    const Quat desired = Normalize(desiredQ);
    if (FitsInCover(desired, outTanX, outTanY, coverTanX, coverTanY, verticalOffsetUv))
        return desired;

    Quat loQ = Normalize(baseQ);
    if (!FitsInCover(loQ, outTanX, outTanY, coverTanX, coverTanY, verticalOffsetUv))
    {
        loQ = Quat{};
        if (!FitsInCover(loQ, outTanX, outTanY, coverTanX, coverTanY, verticalOffsetUv))
            return Quat{};
    }

    float lo = 0.0f;
    float hi = 1.0f;
    Quat best = loQ;
    for (int iter = 0; iter < 16; ++iter)
    {
        const float mid = 0.5f * (lo + hi);
        const Quat candidate = Slerp(loQ, desired, mid);
        if (FitsInCover(candidate, outTanX, outTanY, coverTanX, coverTanY, verticalOffsetUv))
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
                                  float coverTanY, float verticalOffsetUv = 0.0f) noexcept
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
    return ClampRelativeRotationToCover(Quat{}, q1d, outTanX, outTanY, coverTanX, coverTanY, verticalOffsetUv);
}

struct alignas(16) ShaderConstants
{
    float rotRow0[4] = {1.0f, 0.0f, 0.0f, 0.0f}; // w = vertical crop shift in viewer UV
    float rotRow1[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    float rotRow2[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    float frustum[4] = {1.0f, 1.0f, 0.5f, 0.5f}; // {outTanX, outTanY, 0.5/coverTanX, 0.5/coverTanY}
    float blurRow0[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    float blurRow1[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    float blurRow2[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    float blurParams[4] = {0.0f, kMotionBlurMaxHalfUv, 0.0f, 0.0f}; // {enabled, maxHalfUv, halfAngleRad, 0}
    float historyRow0[4]{}; // xyz = rotation row, w = 0.5 / previous coverTanX
    float historyRow1[4]{}; // xyz = rotation row, w = 0.5 / previous coverTanY
    float sourceUv[4] = {1, 1, 0, 0}; // scale.xy, offset.xy within the captured eye
    // Quad origin in its own basis relative to the eye, and axes in eye space.
    struct ReticlePlane
    {
        float right[4]{}, up[4]{};
        float normal[4]{0, 0, 0, 1}; // w = opacity
        float origin[4]{0, 0, 0, 1}; // w = brightness
    };
    float historyRow2[4]{}; // xyz = rotation row, w = exposure weight
    ReticlePlane reticles[2]{};
    float overlays[4]{}; // z, w = HUD sampling scales X and Y
    float translation[4]{}; // right, up, forward in world units and movement exposure
    float motionProjection[4]{}; // tangents and off-centre terms
    float motionDepth[4]{}; // depth A, B, object exposure, valid depth geometry
    float sceneViewport[4]{1.f, 1.f, 0.f, 0.f}; // output UV to scene viewport UV
    viewer_arms::Mask foreground{};
    float priorBasis[3][4]{}; // current eye axes expressed in the previous game camera
};
static_assert(sizeof(ShaderConstants) == 768, "Desktop viewer constant buffer must match HLSL layout");

struct RotationSmootherState
{
    bool valid = false;
    bool prevViewValid = false;
    int64_t lastTimeNs = 0;
    int lastEye = -1;
    uint64_t lastContextEpoch = 0;
    Quat rotationTarget{};
    Quat smoothed{};
    Quat horizonCorrection{};
    Quat prevViewOrientation{};
    Vec3 filteredAngularVel{};
    Quat prevSourceOrientation{};
    dlss::CameraSample lastMotionCamera{};
    uint64_t lastMotionSerial = 0, lastMotionSpace = 0;
    float prevCoverScaleX = 0.0f;
    float prevCoverScaleY = 0.0f;

    void Reset() noexcept
    {
        valid = false;
        prevViewValid = false;
        lastTimeNs = 0;
        prevViewOrientation = {};
        filteredAngularVel = {};
    }
};

inline bool StepDesktopViewer(RotationSmootherState& state, int64_t displayTimeNs, uint64_t contextEpoch,
                              const Quat& actualOrientation, float coverHalfXRad, float coverHalfYRad,
                              long windowWidth, long windowHeight, const ViewerParams& params,
                              ShaderConstants& outConstants, FrustumResult& outFrustum,
                              int64_t historyTimeNs = 0) noexcept
{
    outConstants = {};
    if (!ComputeDesktopFrustum(coverHalfXRad, coverHalfYRad, windowWidth, windowHeight,
                               params.horizontalFovDeg, params.smoothing, params.levelHorizon, outFrustum))
        return false;

    const auto& crop = params.submittedEye;
    if (crop.aspect > 0.0f)
    {
        // The input UV now addresses the complete eye texture before reprojection.
        outFrustum.outTanX = outFrustum.coverTanX;
        outFrustum.outTanY = outFrustum.coverTanY;
        outFrustum.effectiveHorizontalFovDeg = crop.horizontalFovDeg;
        outFrustum.effectiveVerticalFovDeg = crop.verticalFovDeg;
        outConstants.sourceUv[0] = crop.scaleX;
        outConstants.sourceUv[1] = crop.scaleY;
        outConstants.sourceUv[2] = crop.offsetX;
        outConstants.sourceUv[3] = crop.offsetY;
    }

    const auto writeRotRows = [&](const Mat3& m, float row0[4], float row1[4], float row2[4]) {
        row0[0] = m.m[0]; row0[1] = m.m[1]; row0[2] = m.m[2]; row0[3] = 0.0f;
        row1[0] = m.m[3]; row1[1] = m.m[4]; row1[2] = m.m[5]; row1[3] = 0.0f;
        row2[0] = m.m[6]; row2[1] = m.m[7]; row2[2] = m.m[8]; row2[3] = 0.0f;
    };

    // Reserve the selected crop before allocating any cover to head motion.
    const float verticalOffset = FitVerticalFraming(Quat{}, outFrustum, params.verticalFramingPercent);
    const auto writeBaseConstants = [&](const Quat& qRel) {
        const Mat3 m = ToMat3(qRel);
        writeRotRows(m, outConstants.rotRow0, outConstants.rotRow1, outConstants.rotRow2);
        writeRotRows(m, outConstants.blurRow0, outConstants.blurRow1, outConstants.blurRow2);
        outConstants.rotRow0[3] = verticalOffset;
        outConstants.frustum[0] = outFrustum.outTanX;
        outConstants.frustum[1] = outFrustum.outTanY;
        outConstants.frustum[2] = 0.5f / outFrustum.coverTanX;
        outConstants.frustum[3] = 0.5f / outFrustum.coverTanY;
        outConstants.blurParams[0] = 0.0f;
        outConstants.blurParams[1] = kMotionBlurMaxHalfUv;
        outConstants.blurParams[2] = 0.0f;
        outConstants.blurParams[3] = 0.0f;
    };

    if (!IsFiniteUnit(actualOrientation))
    {
        state.Reset();
        writeBaseConstants(Quat{});
        return true;
    }

    const Quat qActual = Normalize(actualOrientation);
    const float s = std::isfinite(params.smoothing) ? Clamp(params.smoothing, kSmoothingMin, kSmoothingMax) : 0.0f;
    const bool smoothingOn = s > 0.005f;

    bool snap = !state.valid || state.lastEye != params.eye || state.lastContextEpoch != contextEpoch ||
                displayTimeNs < state.lastTimeNs;
    const bool historyMatchesSource = historyTimeNs > 0 && historyTimeNs == state.lastTimeNs;
    float dt = 0.0f;
    if (!snap)
    {
        dt = static_cast<float>(displayTimeNs - state.lastTimeNs) * 1.0e-9f;
        if (!std::isfinite(dt) || dt < 0.0f || dt > kMaxDtSec ||
            AngleBetween(state.prevSourceOrientation, qActual) > kSnapAngleRad)
            snap = true;
    }

    state.lastTimeNs = displayTimeNs;
    state.lastEye = params.eye;
    state.lastContextEpoch = contextEpoch;

    Quat qRelSmooth{};
    if (!smoothingOn || snap)
    {
        state.rotationTarget = qActual;
        state.smoothed = qActual;
        state.valid = true;
        qRelSmooth = Quat{};
    }
    else
    {
        const float tau = kMinTauSec + s * s * (kMaxTauSec - kMinTauSec);
        const float leadTau = tau * 0.20f;
        const float leadAlpha = 1.0f - std::exp(-dt / leadTau);
        const Quat target = Slerp(state.rotationTarget, qActual, leadAlpha);
        const Quat relativeTarget = ClampRelativeSmooth1D(
            Normalize(Mul(Conjugate(qActual), target)), outFrustum.outTanX, outFrustum.outTanY,
            outFrustum.coverTanX, outFrustum.coverTanY, verticalOffset);
        state.rotationTarget = Normalize(Mul(qActual, relativeTarget));

        // The short first stage eases in and out of a pan. Keep both stages
        // inside the eye cover so a turn cannot build up hidden lag.
        const float alpha = 1.0f - std::exp(-dt / (tau - leadTau));
        const Quat qDesired = Slerp(state.smoothed, state.rotationTarget, alpha);
        const Quat qRelRaw = Normalize(Mul(Conjugate(qActual), qDesired));
        qRelSmooth = ClampRelativeSmooth1D(qRelRaw, outFrustum.outTanX, outFrustum.outTanY,
                                           outFrustum.coverTanX, outFrustum.coverTanY, verticalOffset);
        state.smoothed = Normalize(Mul(qActual, qRelSmooth));
        state.valid = true;
    }

    Quat qRelFinal = qRelSmooth;
    if (params.levelHorizon)
    {
        const auto fitLevel = [&](const Quat& relative) {
            return ClampRelativeRotationToCover(qRelSmooth, relative, outFrustum.outTanX,
                outFrustum.outTanY, outFrustum.coverTanX, outFrustum.coverTanY, verticalOffset);
        };
        const Quat leveled = Normalize(Mul(Conjugate(qActual), StripRoll(state.smoothed)));
        const Quat available = fitLevel(leveled);
        const Quat targetCorrection = Normalize(Mul(Conjugate(qRelSmooth), available));
        // Return to level gradually when the crop has room again. If cover
        // shrinks, keep only the correction that fits the current eye.
        constexpr float kHorizonTauSec = 0.085f;
        const Quat correction = snap ? targetCorrection : Slerp(state.horizonCorrection,
            targetCorrection, 1.0f - std::exp(-dt / kHorizonTauSec));
        qRelFinal = fitLevel(Normalize(Mul(qRelSmooth, correction)));
        state.horizonCorrection = Normalize(Mul(Conjugate(qRelSmooth), qRelFinal));
    }
    else if (!FitsInCover(qRelFinal, outFrustum.outTanX, outFrustum.outTanY,
                          outFrustum.coverTanX, outFrustum.coverTanY, verticalOffset))
    {
        qRelFinal = ClampRelativeRotationToCover(Quat{}, qRelFinal, outFrustum.outTanX, outFrustum.outTanY,
                                                 outFrustum.coverTanX, outFrustum.coverTanY, verticalOffset);
    }

    if (!params.levelHorizon)
        state.horizonCorrection = {};

    writeBaseConstants(qRelFinal);

    const Quat qViewCurrent = Normalize(Mul(qActual, qRelFinal));
    const float blurStrength = std::isfinite(params.motionBlurStrength)
        ? Clamp(params.motionBlurStrength, kMotionBlurMin, kMotionBlurMax)
        : 0.0f;

    // Reproject the previous complete eye into the current viewer. This aligns
    // stationary scenery under camera rotation while preserving motion in the
    // composed image, including moving first-person arms and their occlusion.
    if ((params.haloStrength > 0.0f) && !snap && historyMatchesSource && dt > 1.0e-4f &&
        dt < kMotionBlurMaxShutterSec && AngleBetween(state.prevSourceOrientation, qActual) <= kSnapAngleRad)
    {
        const Quat previousFromViewer = Normalize(Mul(Conjugate(state.prevSourceOrientation), qViewCurrent));
        writeRotRows(ToMat3(previousFromViewer), outConstants.historyRow0,
                     outConstants.historyRow1, outConstants.historyRow2);
        outConstants.historyRow0[3] = state.prevCoverScaleX;
        outConstants.historyRow1[3] = state.prevCoverScaleY;
    }

    // Use the displacement of the actual in-game eye between real renders. A
    // shorter render interval produces a shorter streak at the same speed.
    const auto& camera = params.motionCamera;
    const auto& previous = state.lastMotionCamera;
    const bool continuous = !snap && dt > 0.0001f && dt < 0.05f &&
        params.motionSerial && state.lastMotionSerial + 1 == params.motionSerial &&
        params.motionSpace == state.lastMotionSpace;
    if (continuous)
    {
        const float exposure = 1.f; // per-real-frame displacement naturally shortens with higher frame rates
        if (historyMatchesSource && dt < kMotionBlurMaxShutterSec)
            outConstants.motionDepth[2] = exposure * Clamp(params.haloStrength, 0.f, 1.f);
        if (camera.valid && previous.valid)
        {
            const float delta[3]{camera.position[0] - previous.position[0],
                                 camera.position[1] - previous.position[1],
                                 camera.position[2] - previous.position[2]};
            // Reject teleports, camera cuts and projection changes. Native Halo positions use world units.
            if (dlss::Dot(delta, delta) < 1.f && dlss::Dot(camera.forward, previous.forward) > 0.95f &&
                std::fabs(camera.projection.tanX - previous.projection.tanX) < 0.01f &&
                std::fabs(camera.projection.tanY - previous.projection.tanY) < 0.01f)
            {
                outConstants.translation[0] = dlss::Dot(delta, camera.right);
                outConstants.translation[1] = dlss::Dot(delta, camera.up);
                outConstants.translation[2] = dlss::Dot(delta, camera.forward);
                outConstants.translation[3] = exposure * Clamp(params.haloStrength, 0.f, 1.f);
                const float* axes[]{camera.right,camera.up,camera.forward};
                const float* oldAxes[]{previous.right,previous.up,previous.forward};
                for (int i=0;i<3;++i)
                    for (int j=0;j<3;++j)
                        outConstants.priorBasis[i][j]=dlss::Dot(oldAxes[i],axes[j]);
                outConstants.priorBasis[0][3]=1.f;
                const auto& p = camera.projection;
                outConstants.motionProjection[0] = p.tanX;
                outConstants.motionProjection[1] = p.tanY;
                outConstants.motionProjection[2] = p.centerX;
                outConstants.motionProjection[3] = p.centerY;
                outConstants.motionDepth[0] = p.depthA;
                outConstants.motionDepth[1] = p.depthB;
                outConstants.motionDepth[3] = 1.f;
            }
            else
                outConstants.motionDepth[2] = 0.f;
        }
    }
    state.lastMotionCamera = camera;
    state.lastMotionSerial = params.motionSerial;
    state.lastMotionSpace = params.motionSpace;

    if (!params.motionBlur || blurStrength <= 0.001f || snap || !state.prevViewValid)
    {
        state.filteredAngularVel = {};
    }
    else
    {
        bool blurDiscontinuity = false;
        if (dt > 1.0e-4f)
        {
            Quat qDelta = Normalize(Mul(Conjugate(qViewCurrent), state.prevViewOrientation));
            if (qDelta.w < 0.0f)
                qDelta = {-qDelta.x, -qDelta.y, -qDelta.z, -qDelta.w};
            const Vec3 v{qDelta.x, qDelta.y, qDelta.z};
            const float vecLen = std::sqrt(Dot(v, v));
            const float angle = 2.0f * std::atan2(vecLen, Clamp(qDelta.w, 0.0f, 1.0f));
            if (!std::isfinite(angle) || angle > kSnapAngleRad)
            {
                state.filteredAngularVel = {};
                blurDiscontinuity = true;
            }
            else
            {
                Vec3 instVel{};
                if (angle > 1.0e-6f && vecLen > 1.0e-6f)
                {
                    const float scale = (angle / dt) / vecLen;
                    instVel = {v.x * scale, v.y * scale, v.z * scale};
                }
                const float alphaW = 1.0f - std::exp(-dt / kMotionBlurVelTauSec);
                state.filteredAngularVel.x += alphaW * (instVel.x - state.filteredAngularVel.x);
                state.filteredAngularVel.y += alphaW * (instVel.y - state.filteredAngularVel.y);
                state.filteredAngularVel.z += alphaW * (instVel.z - state.filteredAngularVel.z);
            }
        }

        if (!blurDiscontinuity)
        {
            const float omega = std::sqrt(Dot(state.filteredAngularVel, state.filteredAngularVel));
            if (std::isfinite(omega) && omega > kMotionBlurDeadbandRadPerSec)
            {
                const Vec3 axis{
                    state.filteredAngularVel.x / omega,
                    state.filteredAngularVel.y / omega,
                    state.filteredAngularVel.z / omega,
                };
                const float ramp = Clamp(
                    (omega - kMotionBlurDeadbandRadPerSec) / kMotionBlurRampSpanRadPerSec, 0.0f, 1.0f);
                const float halfAngle = std::min(
                    0.5f * omega * ramp * blurStrength * kMotionBlurMaxShutterSec,
                    kMotionBlurMaxHalfAngleRad);
                if (std::isfinite(halfAngle) && halfAngle > 1.0e-4f)
                {
                    const Quat qRelBlurEnd = Normalize(Mul(qRelFinal, FromAxisAngle(axis, halfAngle)));
                    writeRotRows(ToMat3(qRelBlurEnd),
                                 outConstants.blurRow0, outConstants.blurRow1, outConstants.blurRow2);
                    outConstants.blurParams[0] = 1.0f;
                    outConstants.blurParams[1] = kMotionBlurMaxHalfUv;
                    outConstants.blurParams[2] = halfAngle;
                    outConstants.blurParams[3] = 0.0f;
                }
            }
        }
    }

    state.prevViewOrientation = qViewCurrent;
    state.prevViewValid = true;
    state.prevSourceOrientation = qActual;
    state.prevCoverScaleX = outConstants.frustum[2];
    state.prevCoverScaleY = outConstants.frustum[3];
    return true;
}

inline bool ProjectDesktopUvRows(const float r0[4], const float r1[4], const float r2[4],
                                 const float frustum[4], float u, float v, float& eyeU, float& eyeV) noexcept
{
    const float dx = (2.0f * u - 1.0f) * frustum[0];
    const float dy = (1.0f - 2.0f * v) * frustum[1];
    const float dz = -1.0f;
    const float rx = r0[0] * dx + r0[1] * dy + r0[2] * dz;
    const float ry = r1[0] * dx + r1[1] * dy + r1[2] * dz;
    const float rz = r2[0] * dx + r2[1] * dy + r2[2] * dz;
    if (!(rz < -1.0e-5f))
        return false;
    const float invNegZ = -1.0f / rz;
    eyeU = 0.5f + (rx * invNegZ) * frustum[2];
    eyeV = 0.5f - (ry * invNegZ) * frustum[3];
    return std::isfinite(eyeU) && std::isfinite(eyeV);
}

inline bool ProjectDesktopUv(const ShaderConstants& c, float u, float v, float& eyeU, float& eyeV) noexcept
{
    u = u * c.sourceUv[0] + c.sourceUv[2];
    v = v * c.sourceUv[1] + c.sourceUv[3];
    return ProjectDesktopUvRows(c.rotRow0, c.rotRow1, c.rotRow2, c.frustum, u, v - c.rotRow0[3], eyeU, eyeV);
}

inline bool ProjectDesktopBlurHalfDeltaUv(const ShaderConstants& c, float u, float v,
                                          float& du, float& dv) noexcept
{
    du = 0.0f;
    dv = 0.0f;
    if (!(c.blurParams[0] > 0.5f))
        return true;
    u = u * c.sourceUv[0] + c.sourceUv[2];
    v = v * c.sourceUv[1] + c.sourceUv[3] - c.rotRow0[3];
    float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    if (!ProjectDesktopUvRows(c.rotRow0, c.rotRow1, c.rotRow2, c.frustum, u, v, u0, v0) ||
        !ProjectDesktopUvRows(c.blurRow0, c.blurRow1, c.blurRow2, c.frustum, u, v, u1, v1))
        return false;
    du = u1 - u0;
    dv = v1 - v0;
    const float len = std::sqrt(du * du + dv * dv);
    if (!std::isfinite(len))
        return false;
    const float maxHalf = (std::isfinite(c.blurParams[1]) && c.blurParams[1] > 0.0f)
        ? c.blurParams[1]
        : kMotionBlurMaxHalfUv;
    if (len > maxHalf)
    {
        const float scale = maxHalf / len;
        du *= scale;
        dv *= scale;
    }
    return true;
}
} // namespace vr_desktop_mirror

