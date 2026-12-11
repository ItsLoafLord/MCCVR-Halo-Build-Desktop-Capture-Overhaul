#include "../src/common/vr_desktop_mirror_logic.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

namespace
{
unsigned g_failures = 0;

void Check(bool cond, const char* msg)
{
    if (!cond)
    {
        ++g_failures;
        std::fprintf(stderr, "vr_desktop_mirror_tests FAIL: %s\n", msg);
    }
}

bool Near(float a, float b, float eps = 1.0e-4f)
{
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= eps;
}

uint32_t NextRand(uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

float RandRange(uint32_t& state, float lo, float hi)
{
    const float u = static_cast<float>(NextRand(state) & 0xFFFFFFu) / static_cast<float>(0x1000000u);
    return lo + (hi - lo) * u;
}

void TestArmProjection()
{
    dlss::CameraSample eye{};
    eye.valid = eye.projection.valid = true;
    eye.projection.tanX = eye.projection.tanY = 1;
    eye.projection.centerX = .25f;
    eye.right[0] = eye.up[1] = eye.forward[2] = 1;
    viewer_arms::Frame frame{};
    frame.unitsPerMetre = 1;
    auto& arm = frame.arms[0];
    arm.valid = arm.showSleeve = true;
    arm.shoulder = {{.1f, 0, -.2f}};
    arm.elbow = {{.2f, 0, .5f}};
    arm.wrist = {{.3f, 0, 1}};
    auto mask = viewer_arms::Project(frame, eye);
    Check(Near(mask.uvToTangent[2], -1.25f) && Near(mask.segments[1].b[0], .3f),
          "arm projection follows the rendered asymmetric eye");
    Check(mask.segments[0].a[2] > 0 && mask.segments[0].a[2] < arm.elbow.xyz[2] &&
          mask.bounds[0] < .3f && mask.bounds[2] > .3f, "arm crossing the eye plane is clipped and bounded");
    arm.showSleeve = false;
    mask = viewer_arms::Project(frame, eye);
    Check(mask.segments[0].a[3] == 0 && mask.segments[1].a[3] == 0 && mask.segments[2].a[3] > 0,
          "floating hands spare the palm without masking the hidden sleeve");
    eye.position[2] = 5;
    Check(viewer_arms::Project(frame, eye).uvToTangent[0] == 0, "arms behind the eye leave no mask");
    eye.position[2] = 0;
    arm.wrist.xyz[0] = std::numeric_limits<float>::quiet_NaN();
    Check(viewer_arms::Project(frame, eye).uvToTangent[0] == 0, "invalid palm leaves no mask");
}

void TestCropViewport()
{
    float left = 0.0f, top = 0.0f, w = 0.0f, h = 0.0f;
    Check(vr_desktop_mirror::CropViewport(1.0f, 1.0f, 1920, 1080, 2912, 2100, left, top, w, h),
          "CropViewport accepts valid 16:9 window on square eye");
    Check(Near(w, 2912.0f, 0.1f) && h > 2100.0f && Near(left, 0.0f, 0.1f) && top < 0.0f,
          "CropViewport overscans height when eye is squarer than 16:9 window");
    Check(!vr_desktop_mirror::CropViewport(0.0f, 1.0f, 1920, 1080, 2912, 2100, left, top, w, h),
          "CropViewport rejects zero tanX");
    Check(!vr_desktop_mirror::CropViewport(std::numeric_limits<float>::quiet_NaN(), 1.0f, 1920, 1080, 2912, 2100,
                                           left, top, w, h),
          "CropViewport rejects NaN tanX");
}

void TestComputeDesktopFrustum()
{
    using namespace vr_desktop_mirror;
    // Quest-3-like symmetric cover (~54 deg horizontal half-angle, ~55 deg vertical half-angle).
    const float coverHalfX = std::atan(1.376f);
    const float coverHalfY = std::atan(1.428f);
    FrustumResult res{};

    Check(ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 90.0f, 0.0f, false, res),
          "ComputeDesktopFrustum succeeds on 16:9");
    Check(Near(res.effectiveHorizontalFovDeg, 90.0f, 0.02f),
          "90 deg HFOV fits uncropped inside ~108 deg cover");
    const float expectedVfov = 2.0f * std::atan(std::tan(45.0f * kDegToRad) / (1920.0f / 1080.0f)) * kRadToDeg;
    Check(Near(res.effectiveVerticalFovDeg, expectedVfov, 0.02f),
          "Vertical FOV matches 16:9 window aspect exactly");

    // Requesting 120 deg HFOV clamps to cover ceiling.
    Check(ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 120.0f, 0.0f, false, res),
          "ComputeDesktopFrustum clamps oversized HFOV");
    Check(res.effectiveHorizontalFovDeg <= res.maxCoverHorizontalFovDeg + 1.0e-3f &&
              res.effectiveHorizontalFovDeg > 100.0f,
          "Clamped 120 deg HFOV hits cover ceiling cleanly");

    // When requested FOV is maxed out, active smoothing or horizon leveling reserves pan headroom.
    FrustumResult unsmoothed{}, smoothed{}, leveled{};
    ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 120.0f, 0.0f, false, unsmoothed);
    ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 120.0f, 0.5f, false, smoothed);
    ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 120.0f, 0.0f, true, leveled);
    Check(smoothed.outTanX < unsmoothed.outTanX && leveled.outTanX < unsmoothed.outTanX,
          "Active smoothing or horizon leveling reserves margin when FOV is maxed");

    // When requested FOV is narrow (65 deg), smoothing does not shrink the requested FOV.
    FrustumResult narrowPlain{}, narrowSmooth{};
    ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 65.0f, 0.0f, false, narrowPlain);
    ComputeDesktopFrustum(coverHalfX, coverHalfY, 1920, 1080, 65.0f, 0.8f, true, narrowSmooth);
    Check(Near(narrowPlain.outTanX, narrowSmooth.outTanX, 1.0e-5f),
          "Narrow FOV keeps exact requested HFOV even with smoothing and leveling enabled");

    // Invalid inputs rejected.
    Check(!ComputeDesktopFrustum(0.0f, coverHalfY, 1920, 1080, 90.0f, 0.0f, false, res), "Reject zero halfX");
    Check(!ComputeDesktopFrustum(coverHalfX, 1.60f, 1920, 1080, 90.0f, 0.0f, false, res), "Reject >=1.55 halfY");
    Check(!ComputeDesktopFrustum(coverHalfX, coverHalfY, 0, 1080, 90.0f, 0.0f, false, res), "Reject zero width");
    Check(!ComputeDesktopFrustum(std::numeric_limits<float>::quiet_NaN(), coverHalfY, 1920, 1080, 90.0f, 0.0f, false, res),
          "Reject NaN cover");
}

void TestStripRoll()
{
    using namespace vr_desktop_mirror;
    const float yaws[] = {-150.0f, -45.0f, 0.0f, 35.0f, 125.0f};
    const float fullPitches[] = {-60.0f, -20.0f, 0.0f, 25.0f, 60.0f};
    const float rolls[] = {-40.0f, -12.0f, 0.0f, 15.0f, 40.0f};

    for (float y : yaws)
    {
        for (float p : fullPitches)
        {
            for (float r : rolls)
            {
                const Quat q = FromYawPitchRoll(y * kDegToRad, p * kDegToRad, r * kDegToRad);
                const Quat leveled = StripRoll(q);
                Check(IsFiniteUnit(leveled), "StripRoll produces unit quaternion");
                const Vec3 fwdBefore = Rotate(q, {0.0f, 0.0f, -1.0f});
                const Vec3 fwdAfter = Rotate(leveled, {0.0f, 0.0f, -1.0f});
                Check(Near(fwdBefore.x, fwdAfter.x, 1.0e-4f) &&
                          Near(fwdBefore.y, fwdAfter.y, 1.0e-4f) &&
                          Near(fwdBefore.z, fwdAfter.z, 1.0e-4f),
                      "StripRoll preserves gaze direction");
                const Vec3 rightAfter = Rotate(leveled, {1.0f, 0.0f, 0.0f});
                Check(Near(rightAfter.y, 0.0f, 1.0e-4f),
                      "StripRoll levels horizon completely within normal pitch range");
            }
        }
    }

    // In the fade band (absY in [0.90, 0.98], ~64..78 deg), StripRoll partially reduces roll smoothly.
    for (float fadePitch : {-70.0f, 70.0f})
    {
        const Quat q = FromYawPitchRoll(30.0f * kDegToRad, fadePitch * kDegToRad, 25.0f * kDegToRad);
        const Quat leveled = StripRoll(q);
        Check(IsFiniteUnit(leveled), "StripRoll fade band produces unit quaternion");
        const Vec3 rightBefore = Rotate(q, {1.0f, 0.0f, 0.0f});
        const Vec3 rightAfter = Rotate(leveled, {1.0f, 0.0f, 0.0f});
        Check(std::fabs(rightAfter.y) > 0.0f && std::fabs(rightAfter.y) < std::fabs(rightBefore.y),
              "StripRoll partially fades roll correction in 64..78 deg fade band");
    }

    // Zenith / nadir fade near +/-90 deg pitch must stay finite and preserve gaze without gimbal flip.
    for (float extremePitch : {86.0f, 89.5f, 90.0f, -86.0f, -89.5f, -90.0f})
    {
        const Quat q = FromYawPitchRoll(20.0f * kDegToRad, extremePitch * kDegToRad, 25.0f * kDegToRad);
        const Quat leveled = StripRoll(q);
        Check(IsFiniteUnit(leveled), "StripRoll stays finite unit near zenith/nadir");
        const Vec3 fwdBefore = Rotate(q, {0.0f, 0.0f, -1.0f});
        const Vec3 fwdAfter = Rotate(leveled, {0.0f, 0.0f, -1.0f});
        Check(Near(Dot(fwdBefore, fwdAfter), 1.0f, 1.0e-4f),
              "StripRoll preserves gaze near zenith/nadir");
    }
}

void TestAngleBetween()
{
    using namespace vr_desktop_mirror;
    const Quat id{};
    for (float deg : {0.0f, 5.0f, 24.9f, 25.1f, 90.0f, 180.0f})
    {
        const Quat q = FromAxisAngle({0.0f, 1.0f, 0.0f}, deg * kDegToRad);
        Check(Near(AngleBetween(id, q), deg * kDegToRad, 1.0e-4f),
              "AngleBetween matches exact 3D rotation angle");
        const Quat neg{-q.x, -q.y, -q.z, -q.w};
        Check(Near(AngleBetween(q, neg), 0.0f, 1.0e-5f),
              "AngleBetween treats q and -q as identical orientation");
    }
}

void TestStepDesktopViewerBehavior()
{
    using namespace vr_desktop_mirror;
    const float coverHalfX = std::atan(1.376f);
    const float coverHalfY = std::atan(1.428f);
    ShaderConstants c{};
    FrustumResult f{};

    // 1. Zero smoothing passes through identity matrix.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 90.0f, 0.0f, false};
        const Quat q = FromYawPitchRoll(0.3f, -0.2f, 0.1f);
        Check(StepDesktopViewer(state, 1'000'000'000, 1, q, coverHalfX, coverHalfY, 1920, 1080, params, c, f),
              "Unsmoothed StepDesktopViewer succeeds");
        Check(Near(c.rotRow0[0], 1.0f) && Near(c.rotRow1[1], 1.0f) && Near(c.rotRow2[2], 1.0f),
              "Unsmoothed viewer outputs identity rotation");
        float eu = 0.0f, ev = 0.0f;
        Check(ProjectDesktopUv(c, 0.5f, 0.5f, eu, ev) && Near(eu, 0.5f) && Near(ev, 0.5f),
              "Center pixel maps to center of eye texture");
    }

    // 2. Exponential smoothing lags small step and converges monotonically, holds on duplicate timestamp.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 80.0f, 0.5f, false};
        const Quat q0 = FromYawPitchRoll(0.0f, 0.0f, 0.0f);
        const Quat q1 = FromYawPitchRoll(4.0f * kDegToRad, 0.0f, 0.0f);
        int64_t t = 1'000'000'000;
        StepDesktopViewer(state, t, 1, q0, coverHalfX, coverHalfY, 1920, 1080, params, c, f);

        t += 11'111'111; // ~90 Hz
        StepDesktopViewer(state, t, 1, q1, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        const float err1 = AngleBetween(state.smoothed, q1);
        Check(err1 > 0.5f * kDegToRad && err1 < 3.95f * kDegToRad,
              "Smoothing lags behind sudden small yaw step");

        // Duplicate timestamp does not snap or overshoot.
        const Quat beforeDup = state.smoothed;
        StepDesktopViewer(state, t, 1, q1, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(AngleBetween(state.smoothed, beforeDup) < 1.0e-5f,
              "Duplicate timestamp holds smoothed orientation cleanly");

        float prevErr = err1;
        for (int i = 0; i < 180; ++i)
        {
            t += 11'111'111;
            StepDesktopViewer(state, t, 1, q1, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
            const float curErr = AngleBetween(state.smoothed, q1);
            Check(curErr <= prevErr + 1.0e-5f, "Smoothing converges monotonically");
            prevErr = curErr;
        }
        Check(prevErr < 0.05f * kDegToRad, "Smoothing settles onto static target");

        // Backward timestamp snaps.
        StepDesktopViewer(state, t - 1, 1, q0, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(AngleBetween(state.smoothed, q0) < 1.0e-5f, "Backward timestamp snaps to live pose");

        // Snap turn (>25 deg) snaps.
        const Quat qSnap = FromYawPitchRoll(35.0f * kDegToRad, 0.0f, 0.0f);
        t += 11'111'111;
        StepDesktopViewer(state, t, 1, qSnap, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(AngleBetween(state.smoothed, qSnap) < 1.0e-5f, "Turn >25 deg snaps immediately");

        // Hitch (>100 ms) snaps.
        const Quat qHitch = FromYawPitchRoll(40.0f * kDegToRad, 0.0f, 0.0f);
        t += 150'000'000;
        StepDesktopViewer(state, t, 1, qHitch, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(AngleBetween(state.smoothed, qHitch) < 1.0e-5f, "Frame gap >100 ms snaps immediately");

        // Eye switch snaps.
        const Quat qEye = FromYawPitchRoll(45.0f * kDegToRad, 0.0f, 0.0f);
        t += 11'111'111;
        params.eye = 1;
        StepDesktopViewer(state, t, 1, qEye, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(AngleBetween(state.smoothed, qEye) < 1.0e-5f, "Eye switch snaps immediately");

        // Context epoch switch snaps.
        const Quat qCtx = FromYawPitchRoll(50.0f * kDegToRad, 0.0f, 0.0f);
        t += 11'111'111;
        StepDesktopViewer(state, t, 2, qCtx, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(AngleBetween(state.smoothed, qCtx) < 1.0e-5f, "Context epoch change snaps immediately");

        // NaN/zero orientation recovers cleanly without propagating NaN.
        t += 11'111'111;
        Check(StepDesktopViewer(state, t, 2, Quat{0, 0, 0, 0}, coverHalfX, coverHalfY, 1920, 1080, params, c, f),
              "Zero quaternion recovers gracefully");
        Check(!state.valid && Near(c.rotRow0[0], 1.0f), "Invalid quaternion resets state to identity");
    }

    // 3. Anti-windup: fast continuous turn clamps at boundary and reverses immediately on reversal.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 85.0f, 1.0f, false};
        int64_t t = 1'000'000'000;
        float yaw = 0.0f;
        for (int i = 0; i < 60; ++i)
        {
            yaw += 3.0f * kDegToRad; // 270 deg/s fast pan without triggering >25 deg single-frame snap
            t += 11'111'111;
            StepDesktopViewer(state, t, 1, FromYawPitchRoll(yaw, 0.0f, 0.0f),
                              coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        }
        // Reverse by 2 deg/frame; smoothed pose must stay near the head's reversal rather than lagging at the clamp.
        const Quat qReverse = FromYawPitchRoll(yaw - 2.0f * kDegToRad, 0.0f, 0.0f);
        const Quat beforeRev = state.smoothed;
        t += 11'111'111;
        StepDesktopViewer(state, t, 1, qReverse, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        const float maxAllowedLag = std::atan(f.coverTanX) - std::atan(f.outTanX) + 0.01f;
        Check(AngleBetween(state.smoothed, qReverse) <= maxAllowedLag,
              "Anti-windup prevents lag buildup beyond frustum margin");
        Check(AngleBetween(state.smoothed, beforeRev) > 0.0f,
              "Smoothed camera responds on reversal frame");
    }

    // 4. Horizon leveling works with smoothing=0 and smoothing>0, and stays inside cover on extreme roll.
    {
        for (float sm : {0.0f, 0.6f})
        {
            RotationSmootherState state{};
            ViewerParams params{0, 75.0f, sm, true};
            const Quat tilted = FromYawPitchRoll(0.2f, 0.1f, 8.0f * kDegToRad);
            StepDesktopViewer(state, 1'000'000'000, 1, tilted, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
            // Output right vector in world space = qActual * qRel * (1,0,0) should have smaller roll than 8 deg.
            const Vec3 desktopRightWorld = Rotate(tilted, {c.rotRow0[0], c.rotRow1[0], c.rotRow2[0]});
            Check(std::fabs(desktopRightWorld.y) < 0.02f,
                  "Horizon leveling cancels moderate head roll with or without smoothing");

            // Extreme 40 deg roll must clamp safely inside cover.
            const Quat extremeRoll = FromYawPitchRoll(0.0f, 0.0f, 40.0f * kDegToRad);
            StepDesktopViewer(state, 1'011'111'111, 1, extremeRoll, coverHalfX, coverHalfY, 1920, 1080, params, c, f);
            for (float u : {0.0f, 1.0f})
            {
                for (float v : {0.0f, 1.0f})
                {
                    float eu = -1.0f, ev = -1.0f;
                    Check(ProjectDesktopUv(c, u, v, eu, ev) &&
                              eu >= 0.0f && eu <= 1.0f && ev >= 0.0f && ev <= 1.0f,
                          "Extreme roll with horizon leveling stays strictly inside eye texture");
                }
            }
        }
    }
}

void TestRotationEasesAfterMotion()
{
    using namespace vr_desktop_mirror;
    RotationSmootherState state{};
    const ViewerParams params{0, 55.0f, 0.75f, false};
    ShaderConstants constants{};
    FrustumResult frustum{};
    int64_t time = 1'000'000'000;
    const auto step = [&](float degrees) {
        time += 13'888'889;
        StepDesktopViewer(state, time, 1, FromYawPitchRoll(degrees * kDegToRad, 0, 0),
                          54 * kDegToRad, 55 * kDegToRad, 1920, 1080, params, constants, frustum);
    };

    step(0);
    float maxStep = 0.0f;
    for (int frame = 1; frame <= 60; ++frame)
    {
        const Quat previous = state.smoothed;
        step(frame * 2.0f);
        maxStep = std::max(maxStep, AngleBetween(state.smoothed, previous));
    }
    Check(maxStep < 3.0f * kDegToRad,
          "Continuous fast turns at 75 percent smoothing do not snap as filter lag builds");
    const auto finalPose = FromYawPitchRoll(120 * kDegToRad, 0, 0);
    const float initialError = AngleBetween(state.smoothed, finalPose);
    step(120);
    Check(AngleBetween(state.smoothed, finalPose) > 0.85f * initialError,
          "The viewer eases toward the stopped head pose over several frames");
    for (int frame = 0; frame < 240; ++frame)
        step(120);
    Check(AngleBetween(state.smoothed, finalPose) < 0.05f * kDegToRad,
          "Rotation smoothing settles after the turn");
}

void TestHorizonEasesWhenCropAllows()
{
    using namespace vr_desktop_mirror;
    RotationSmootherState state{};
    ViewerParams params{0, 120.0f, 0.0f, true};
    const Quat tilted = FromYawPitchRoll(0, 0, 30 * kDegToRad);
    ShaderConstants constants{};
    FrustumResult frustum{};
    int64_t time = 1'000'000'000;
    const auto step = [&]() {
        time += 13'888'889;
        StepDesktopViewer(state, time, 1, tilted, 54 * kDegToRad, 55 * kDegToRad,
                          1920, 1080, params, constants, frustum);
        return Rotate(tilted, {constants.rotRow0[0], constants.rotRow1[0], constants.rotRow2[0]}).y;
    };
    const float limitedTilt = step();
    Check(limitedTilt > 0.15f, "Wide crop limits horizon correction");
    params.horizontalFovDeg = 65.0f;
    const float firstTilt = step();
    Check(firstTilt > 0.7f * limitedTilt && firstTilt < limitedTilt,
          "Horizon recovers gradually when the crop grants room for correction");
    for (int frame = 0; frame < 60; ++frame)
        step();
    Check(std::fabs(step()) < 0.01f, "Horizon settles after cover becomes available");
}

void TestResolveOutputResolution()
{
    using namespace vr_desktop_mirror;
    const auto m = ResolveOutputResolution(0);
    Check(!m.dedicatedWindow && m.width == 0 && m.height == 0, "Preset 0 matches MCC window");
    const auto fhd = ResolveOutputResolution(1);
    Check(fhd.dedicatedWindow && fhd.width == 1920 && fhd.height == 1080, "Preset 1 resolves 1080p");
    const auto qhd = ResolveOutputResolution(2);
    Check(qhd.dedicatedWindow && qhd.width == 2560 && qhd.height == 1440, "Preset 2 resolves 2K 1440p");
    const auto uhd = ResolveOutputResolution(3);
    Check(uhd.dedicatedWindow && uhd.width == 3840 && uhd.height == 2160, "Preset 3 resolves 4K 2160p");
    const auto badLo = ResolveOutputResolution(-1);
    const auto badHi = ResolveOutputResolution(99);
    Check(!badLo.dedicatedWindow && !badHi.dedicatedWindow, "Out-of-range resolution presets fall back safely");
}

void TestComputeTargetViewport()
{
    using namespace vr_desktop_mirror;
    TargetViewport vp{};

    // Off leaves backbuffer full-bleed with native window aspect.
    Check(ComputeTargetViewport(2560, 1080, 1920, 1080, false, vp) &&
              Near(vp.left, 0.0f) && Near(vp.top, 0.0f) &&
              Near(vp.width, 1920.0f) && Near(vp.height, 1080.0f) &&
              vp.frustumWidth == 2560 && vp.frustumHeight == 1080 && !vp.letterboxed,
          "Disabled 16:9 mode preserves native window framing");

    // Stretched 2912x2100 backbuffer in 16:9 window stays full-bleed 16:9.
    Check(ComputeTargetViewport(1920, 1080, 2912, 2100, true, vp) &&
              Near(vp.left, 0.0f) && Near(vp.top, 0.0f) &&
              Near(vp.width, 2912.0f) && Near(vp.height, 2100.0f) &&
              vp.frustumWidth == 1600 && vp.frustumHeight == 900 && !vp.letterboxed,
          "16:9 window remains full-bleed even when backbuffer pixel ratio differs");

    // 21:9 ultrawide window is pillarboxed to exact 16:9.
    Check(ComputeTargetViewport(3440, 1440, 3440, 1440, true, vp) &&
              vp.letterboxed && Near(vp.top, 0.0f) && Near(vp.height, 1440.0f) &&
              vp.left > 400.0f && Near(vp.width, 2560.0f, 1.0f) &&
              vp.frustumWidth == 1600 && vp.frustumHeight == 900,
          "21:9 ultrawide window is cleanly pillarboxed to 16:9");

    // 4:3, square, and portrait windows are letterboxed vertically to 16:9.
    Check(ComputeTargetViewport(1600, 1200, 1600, 1200, true, vp) &&
              vp.letterboxed && Near(vp.left, 0.0f) && Near(vp.width, 1600.0f) &&
              Near(vp.height, 900.0f, 0.5f) && Near(vp.top, 150.0f, 0.5f),
          "4:3 window is letterboxed to centered 16:9");
    Check(ComputeTargetViewport(1000, 1000, 1000, 1000, true, vp) &&
              vp.letterboxed && Near(vp.left, 0.0f) && Near(vp.width, 1000.0f) &&
              vp.height < 600.0f && vp.top > 200.0f,
          "Square window is letterboxed to centered 16:9");
    Check(ComputeTargetViewport(1080, 1920, 1080, 1920, true, vp) &&
              vp.letterboxed && Near(vp.width, 1080.0f) && vp.height < 620.0f,
          "Portrait window is letterboxed to centered 16:9");

    Check(!ComputeTargetViewport(0, 1080, 1920, 1080, true, vp), "Rejects zero window width");
    Check(!ComputeTargetViewport(1920, 1080, 20000, 1080, true, vp), "Rejects oversized backbuffer");
}

void TestComputeContainViewport()
{
    using namespace vr_desktop_mirror;
    TargetViewport vp{};
    Check(ComputeContainViewport(1920, 1080, 3840, 2160, vp) &&
              !vp.letterboxed && Near(vp.width, 3840.0f) && Near(vp.height, 2160.0f),
          "Matching 16:9 source fills spectator window without letterbox");
    Check(ComputeContainViewport(1600, 1200, 1920, 1080, vp) &&
              vp.letterboxed && Near(vp.top, 0.0f) && Near(vp.height, 1080.0f) &&
              Near(vp.width, 1440.0f, 0.5f) && Near(vp.left, 240.0f, 0.5f),
          "4:3 source pillarboxes inside 16:9 spectator window");
    Check(ComputeContainViewport(3440, 1440, 1920, 1080, vp) &&
              vp.letterboxed && Near(vp.left, 0.0f) && Near(vp.width, 1920.0f) &&
              vp.height < 1080.0f && vp.top > 100.0f,
          "21:9 source letterboxes inside 16:9 spectator window");
    Check(!ComputeContainViewport(0, 1080, 1920, 1080, vp), "Rejects zero source size");
}

void TestMotionBlur()
{
    using namespace vr_desktop_mirror;
    const float coverHalfX = std::atan(1.376f);
    const float coverHalfY = std::atan(1.428f);
    ShaderConstants c{};
    FrustumResult f{};

    // 1. Disabled motion blur produces zero blur even during fast rotation.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 90.0f, 0.0f, false, false, 1.0f};
        int64_t t = 1'000'000'000;
        for (int i = 0; i < 10; ++i)
        {
            t += 11'111'111;
            StepDesktopViewer(state, t, 1, FromYawPitchRoll(i * 2.0f * kDegToRad, 0.0f, 0.0f),
                              coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        }
        float du = 1.0f, dv = 1.0f;
        Check(c.blurParams[0] < 0.5f && Near(c.blurParams[2], 0.0f) &&
                  ProjectDesktopBlurHalfDeltaUv(c, 0.5f, 0.5f, du, dv) && Near(du, 0.0f) && Near(dv, 0.0f),
              "Motion blur toggle off emits zero blur");
    }

    // 2. Stationary head emits zero rotational blur even at 100% strength.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 90.0f, 0.0f, false, true, 1.0f};
        int64_t t = 1'000'000'000;
        for (int i = 0; i < 10; ++i)
        {
            t += 11'111'111;
            StepDesktopViewer(state, t, 1, FromYawPitchRoll(0.2f, 0.1f, 0.0f),
                              coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        }
        Check(c.blurParams[0] < 0.5f && Near(c.blurParams[2], 0.0f),
              "Stationary head emits zero rotational motion blur");
    }

    // 3. Steady yaw motion emits horizontal blur proportional to strength and framerate-independent.
    auto runSteadyYaw = [&](float degPerSec, int64_t dtNs, float strength, int steps) {
        RotationSmootherState state{};
        ViewerParams params{0, 90.0f, 0.0f, false, true, strength};
        int64_t t = 1'000'000'000;
        ShaderConstants outC{};
        FrustumResult outF{};
        for (int i = 0; i < steps; ++i)
        {
            const float sec = static_cast<float>(i) * (static_cast<float>(dtNs) * 1.0e-9f);
            StepDesktopViewer(state, t, 1, FromYawPitchRoll(degPerSec * kDegToRad * sec, 0.0f, 0.0f),
                              coverHalfX, coverHalfY, 1920, 1080, params, outC, outF);
            t += dtNs;
        }
        return outC;
    };

    const ShaderConstants c60 = runSteadyYaw(90.0f, 16'666'667, 0.6f, 20);
    const ShaderConstants c120 = runSteadyYaw(90.0f, 8'333'333, 0.6f, 40);
    const ShaderConstants cLow = runSteadyYaw(90.0f, 11'111'111, 0.25f, 30);
    const ShaderConstants cHigh = runSteadyYaw(90.0f, 11'111'111, 1.0f, 30);
    float du = 0.0f, dv = 0.0f;
    Check(c60.blurParams[0] > 0.5f && c60.blurParams[2] > 0.0f &&
              ProjectDesktopBlurHalfDeltaUv(c60, 0.5f, 0.5f, du, dv) &&
              std::fabs(du) > 0.005f && std::fabs(dv) < 1.0e-4f,
          "Yaw pan emits pure horizontal rotational shutter vector");
    Check(std::fabs(c60.blurParams[2] - c120.blurParams[2]) < 0.05f * c60.blurParams[2],
          "Motion blur half-angle is framerate-independent between 60 Hz and 120 Hz");
    Check(cHigh.blurParams[2] > cLow.blurParams[2] * 3.0f,
          "Higher motion blur slider strength yields proportionally stronger shutter angle");

    // 4. Pitch emits vertical blur; pure roll leaves center unblurred while corner streaks tangentially.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 90.0f, 0.0f, false, true, 1.0f};
        int64_t t = 1'000'000'000;
        for (int i = 0; i < 20; ++i)
        {
            t += 11'111'111;
            StepDesktopViewer(state, t, 1, FromYawPitchRoll(0.0f, i * 1.0f * kDegToRad, 0.0f),
                              coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        }
        Check(c.blurParams[0] > 0.5f && ProjectDesktopBlurHalfDeltaUv(c, 0.5f, 0.5f, du, dv) &&
                  std::fabs(dv) > 0.005f && std::fabs(du) < 1.0e-4f,
              "Pitch motion emits vertical blur vector at center");

        RotationSmootherState rollState{};
        t = 1'000'000'000;
        for (int i = 0; i < 20; ++i)
        {
            t += 11'111'111;
            StepDesktopViewer(rollState, t, 1, FromYawPitchRoll(0.0f, 0.0f, i * 1.2f * kDegToRad),
                              coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        }
        float cdu = 0.0f, cdv = 0.0f, kdu = 0.0f, kdv = 0.0f;
        Check(c.blurParams[0] > 0.5f &&
                  ProjectDesktopBlurHalfDeltaUv(c, 0.5f, 0.5f, cdu, cdv) &&
                  std::fabs(cdu) < 1.0e-4f && std::fabs(cdv) < 1.0e-4f &&
                  ProjectDesktopBlurHalfDeltaUv(c, 0.1f, 0.1f, kdu, kdv) &&
                  std::hypot(kdu, kdv) > 0.005f,
              "Head roll keeps center sharp while blurring peripheral corners rotationally");
    }

    // 5. Extreme speed caps at kMotionBlurMaxHalfAngleRad and snaps/context switches reset blur.
    {
        RotationSmootherState state{};
        ViewerParams params{0, 90.0f, 0.0f, false, true, 1.0f};
        int64_t t = 1'000'000'000;
        float yaw = 0.0f;
        for (int i = 0; i < 25; ++i)
        {
            yaw += 10.0f * kDegToRad; // ~900 deg/s fast pan without crossing 25 deg snap
            t += 11'111'111;
            StepDesktopViewer(state, t, 1, FromYawPitchRoll(yaw, 0.0f, 0.0f),
                              coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        }
        Check(c.blurParams[0] > 0.5f && c.blurParams[2] <= kMotionBlurMaxHalfAngleRad + 1.0e-5f,
              "Blur angle caps cleanly at kMotionBlurMaxHalfAngleRad");

        // Snap turn >25 deg resets blur cleanly.
        t += 11'111'111;
        StepDesktopViewer(state, t, 1, FromYawPitchRoll(yaw + 35.0f * kDegToRad, 0.0f, 0.0f),
                          coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(c.blurParams[0] < 0.5f, "Snap turn resets motion blur");

        // Context epoch switch resets blur cleanly.
        t += 11'111'111;
        StepDesktopViewer(state, t, 1, FromYawPitchRoll(yaw + 37.0f * kDegToRad, 0.0f, 0.0f),
                          coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        t += 11'111'111;
        StepDesktopViewer(state, t, 2, FromYawPitchRoll(yaw + 39.0f * kDegToRad, 0.0f, 0.0f),
                          coverHalfX, coverHalfY, 1920, 1080, params, c, f);
        Check(c.blurParams[0] < 0.5f, "Context epoch switch resets motion blur");
    }
}

void TestAimFrameContainment()
{
    using namespace vr_desktop_mirror;
    TargetViewport viewport{};
    Check(ComputeTargetViewport(1920, 1080, 1920, 1080, true, viewport),
          "Aim Frame has a valid 16:9 target");
    ContainViewerContent(4.0f / 3.0f, viewport);
    Check(viewport.letterboxed && Near(viewport.left, 240.0f) &&
              Near(viewport.width, 1440.0f) && Near(viewport.height, 1080.0f),
          "A 4:3 zoom frame fits in 16:9 without cropping scope art");
    Check(ComputeTargetViewport(1920, 1080, 2560, 1440, false, viewport),
          "Aim Frame has a valid scaled window target");
    ContainViewerContent(0.0f, viewport);
    Check(!viewport.letterboxed && Near(viewport.width, 2560.0f),
          "An ordinary frame keeps the full viewport");
    ContainViewerContent(2.0f, viewport);
    Check(viewport.letterboxed && Near(viewport.top, 80.0f) &&
              Near(viewport.width, 2560.0f) && Near(viewport.height, 1280.0f),
          "A wide zoom frame gets top and bottom bars");
}

void TestVerticalFraming()
{
    using namespace vr_desktop_mirror;
    const float coverX = std::atan(1.35f), coverY = std::atan(1.15f);
    RotationSmootherState state{};
    FrustumResult f{};
    ShaderConstants c{};
    ViewerParams params{0, 65.0f, 0.0f, false, true, 1.0f};
    int64_t time = 1'000'000'000;
    auto step = [&](float framing) {
        params.verticalFramingPercent = framing;
        time += 11'111'111;
        return StepDesktopViewer(state, time, 1, {}, coverX, coverY, 1920, 1080, params, c, f);
    };
    float u = 0.0f, v = 0.0f;
    Check(step(0.0f) && ProjectDesktopUv(c, 0.5f, 0.5f, u, v) && Near(v, 0.5f),
          "Zero vertical framing keeps the crop centered");
    const float horizontalFov = f.effectiveHorizontalFovDeg;
    const float verticalFov = f.effectiveVerticalFovDeg;
    Check(step(12.0f) && ProjectDesktopUv(c, 0.5f, 0.5f, u, v) && Near(u, 0.5f) && v < 0.5f &&
              c.blurParams[0] == 0.0f,
          "Positive framing moves the crop up without generating camera blur");
    Check(step(-12.0f) && ProjectDesktopUv(c, 0.5f, 0.5f, u, v) && Near(u, 0.5f) && v > 0.5f,
          "Negative framing moves the crop down");
    Check(Near(f.effectiveHorizontalFovDeg, horizontalFov) && Near(f.effectiveVerticalFovDeg, verticalFov),
          "Changing vertical framing does not change the FOV");

    // Under an existing smoothed/leveled projection the shifted view must
    // equal sampling that same view at a vertically translated coordinate.
    // A pitch rotation cannot satisfy this across the whole view.
    const Quat tilted = FromYawPitchRoll(0.04f, 0.03f, -0.1f);
    params.smoothing = 0.6f;
    params.levelHorizon = true;
    params.verticalFramingPercent = 0.0f;
    auto centeredState = state;
    ShaderConstants centered{};
    StepDesktopViewer(centeredState, time + 11'111'111, 1, tilted, coverX, coverY,
                      1920, 1080, params, centered, f);
    params.verticalFramingPercent = 12.0f;
    StepDesktopViewer(state, time + 11'111'111, 1, tilted, coverX, coverY,
                      1920, 1080, params, c, f);
    Check(Near(c.rotRow0[3], 0.12f), "The available cover admits the full requested offset");
    for (const float x : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        for (const float y : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            float expectedU = 0.0f, expectedV = 0.0f;
            Check(ProjectDesktopUv(centered, x, y - 0.12f, expectedU, expectedV) &&
                  ProjectDesktopUv(c, x, y, u, v) && Near(u, expectedU) && Near(v, expectedV),
                  "The framing slider translates the projected image without warping it");
        }
    time += 11'111'111;
    params.horizontalFovDeg = 120.0f;
    for (const float offset : {-kVerticalFramingMaxPercent, kVerticalFramingMaxPercent})
    {
        Check(step(offset), "Maximum FOV admits a bounded vertical offset");
        for (const float x : {0.0f, 1.0f})
            for (const float y : {0.0f, 1.0f})
                Check(ProjectDesktopUv(c, x, y, u, v) && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f,
                      "Vertical framing never samples past the rendered eye");
    }
    // Head turns must spend only the cover left after placing the crop.
    for (float percent : {-25.0f, 25.0f})
    {
        state.Reset();
        params.smoothing = 1.0f;
        params.verticalFramingPercent = percent;
        step(percent);
        const float expected = c.rotRow0[3];
        for (int frame = 1; frame <= 48; ++frame)
        {
            time += 13'888'889;
            const float angle = 0.04f * static_cast<float>(frame <= 24 ? frame : 48 - frame);
            const auto pose = FromYawPitchRoll(angle * 0.5f, angle, -angle * 0.3f);
            Check(StepDesktopViewer(state, time, 1, pose, coverX, coverY, 1920, 1080, params, c, f) &&
                      Near(c.rotRow0[3], expected),
                  "Head turns and leveling preserve the selected crop");
            for (float x : {0.0f, 1.0f})
                for (float y : {0.0f, 1.0f})
                    Check(ProjectDesktopUv(c, x, y, u, v) && u >= 0 && u <= 1 && v >= 0 && v <= 1,
                          "The moving offset crop stays inside the eye");
        }
        time += 13'888'889;
        StepDesktopViewer(state, time, 1, {0, 0, 0, 0}, coverX, coverY, 1920, 1080, params, c, f);
        Check(Near(c.rotRow0[3], expected), "Tracking fallback preserves the selected crop");
    }
}

void TestComposedFrameMotionBlur()
{
    using namespace vr_desktop_mirror;
    const float coverX = std::atan(1.35f);
    const float coverY = std::atan(1.15f);
    const float yaw = 0.05f;
    const int64_t start = 1'000'000'000;
    const int64_t interval = 11'111'111;
    RotationSmootherState state{};
    ViewerParams params{0, 80.0f, 0.0f, false, true, 1.0f};
    params.haloStrength=1;
    ShaderConstants c{};
    FrustumResult f{};
    auto step = [&](int64_t time, uint64_t epoch, float angle, int64_t historyTime) {
        return StepDesktopViewer(state, time, epoch, FromYawPitchRoll(angle, 0.0f, 0.0f),
                                 coverX, coverY, 1920, 1080, params, c, f, historyTime);
    };
    Check(step(start, 1, 0.0f, 0) && c.historyRow0[3] == 0.0f,
          "First frame has no temporal exposure");
    Check(step(start + interval, 1, 0.0f, start) && c.historyRow0[3] > 0.0f && c.blurParams[0] == 0.0f,
          "Composed history has exposure with a stationary camera");
    Check(step(start + interval, 1, 0.0f, start) && c.historyRow0[3] == 0.0f &&
              state.lastTimeNs == start + interval,
          "Presenting the same rendered frame again adds no exposure and does not advance source time");
    Check(step(start + 2 * interval, 1, yaw, start + interval) && c.historyRow0[3] > 0.0f,
          "A small camera turn retains composed history");
    const float previousFrustum[]{c.frustum[0], c.frustum[1], c.historyRow0[3], c.historyRow1[3]};
    const Mat3 expected = ToMat3(FromYawPitchRoll(yaw, 0.0f, 0.0f));
    const float expectedX = 0.5f - expected.m[2] * previousFrustum[2] / expected.m[8];
    float u = 0.0f, v = 0.0f;
    Check(ProjectDesktopUvRows(c.historyRow0, c.historyRow1, c.historyRow2, previousFrustum,
                               0.5f, 0.5f, u, v) && Near(u, expectedX) && Near(v, 0.5f),
          "History maps the current viewer ray into the preceding eye orientation");

    Check(step(start + 3 * interval, 1, yaw, start + interval) && c.historyRow0[3] == 0.0f,
          "History for a mismatched capture cannot be sampled");
    Check(step(start + 4 * interval, 2, yaw, start + 3 * interval) && c.historyRow0[3] == 0.0f,
          "A context change resets the exposure");
    Check(step(start + 5 * interval, 2, yaw + kSnapAngleRad * 2.0f, start + 4 * interval) &&
              c.historyRow0[3] == 0.0f,
          "A snap turn discards composed history");
    Check(step(start + 10 * interval, 2, yaw + kSnapAngleRad * 2.0f, start + 5 * interval) &&
              c.historyRow0[3] == 0.0f,
          "A missed frame longer than the shutter interval has no temporal exposure");
    params.motionBlur = false;
    params.haloStrength = 0;
    Check(step(start + 11 * interval, 2, yaw + kSnapAngleRad * 2.0f, start + 10 * interval) &&
              c.historyRow0[3] == 0.0f,
          "Turning blur off suppresses composed history");
}

void TestExhaustiveNoBlackBorders()
{
    using namespace vr_desktop_mirror;
    uint32_t rng = 0x13572468u;
    const struct { float hx; float hy; } covers[] = {
        {std::atan(1.376f), std::atan(1.428f)},
        {std::atan(1.091f), std::atan(1.114f)},
        {std::atan(0.95f),  std::atan(1.20f)},
        {std::atan(1.30f),  std::atan(0.85f)},
    };
    const struct { long w; long h; } windows[] = {
        {1920, 1080},
        {3440, 1440},
        {1600, 1200},
        {1080, 1920},
    };

    RotationSmootherState state{};
    int64_t t = 1'000'000'000;
    float yaw = 0.0f, pitch = 0.0f, roll = 0.0f;

    for (int step = 0; step < 1500; ++step)
    {
        if (step % 50 == 0)
            state.Reset();
        const auto cov = covers[(step / 120) % 4];
        const auto win = windows[(step / 60) % 4];
        const float reqFov = RandRange(rng, kFovMinDeg, kFovMaxDeg);
        const float smoothing = (step % 5 == 0) ? 0.0f : RandRange(rng, 0.05f, 1.0f);
        const bool levelHorizon = (step % 3) != 0;
        const bool force16By9 = (step % 3) == 0;
        const bool motionBlur = (step % 2) == 0;
        const float blurStrength = RandRange(rng, 0.0f, 1.0f);

        yaw += RandRange(rng, -12.0f, 12.0f) * kDegToRad;
        pitch = Clamp(pitch + RandRange(rng, -10.0f, 10.0f) * kDegToRad, -88.0f * kDegToRad, 88.0f * kDegToRad);
        roll = Clamp(roll + RandRange(rng, -12.0f, 12.0f) * kDegToRad, -50.0f * kDegToRad, 50.0f * kDegToRad);
        t += static_cast<int64_t>(RandRange(rng, 4.0f, 25.0f) * 1.0e6f);

        TargetViewport vp{};
        if (!ComputeTargetViewport(win.w, win.h, 2912, 2100, force16By9, vp))
        {
            Check(false, "Exhaustive ComputeTargetViewport failed");
            break;
        }

        const Quat qActual = FromYawPitchRoll(yaw, pitch, roll);
        ViewerParams params{step % 2, reqFov, smoothing, levelHorizon, motionBlur, blurStrength};
        ShaderConstants c{};
        FrustumResult f{};
        if (!StepDesktopViewer(state, t, 1, qActual, cov.hx, cov.hy, vp.frustumWidth, vp.frustumHeight,
                               params, c, f))
        {
            Check(false, "Exhaustive StepDesktopViewer failed");
            break;
        }

        for (int iy = 0; iy <= 4; ++iy)
        {
            const float v = static_cast<float>(iy) * 0.25f;
            for (int ix = 0; ix <= 4; ++ix)
            {
                const float u = static_cast<float>(ix) * 0.25f;
                float eu = -1.0f, ev = -1.0f, du = 0.0f, dv = 0.0f;
                const bool ok = ProjectDesktopUv(c, u, v, eu, ev) &&
                    eu >= -1.0e-5f && eu <= 1.0f + 1.0e-5f &&
                    ev >= -1.0e-5f && ev <= 1.0f + 1.0e-5f &&
                    ProjectDesktopBlurHalfDeltaUv(c, u, v, du, dv) &&
                    std::hypot(du, dv) <= kMotionBlurMaxHalfUv + 1.0e-5f;
                if (!ok)
                {
                    std::fprintf(stderr,
                                 "Out-of-bounds UV at step %d (u=%.2f v=%.2f -> eu=%.6f ev=%.6f du=%.6f dv=%.6f)\n",
                                 step, u, v, eu, ev, du, dv);
                    Check(false, "Exhaustive grid sample fell outside bounds");
                    return;
                }
            }
        }
    }
}
} // namespace

#include "../src/common/spectator_clock.h"
int main()
{
    for(int fps : {30,60,72,90}) {
        constexpr int64_t hz=10000000;
        int64_t at=0;
        for(int n=0;n<fps*120;++n) at=spectator_clock::Next(at,hz,fps);
        Check(at==120*hz,"capture deadlines never drift over two minutes");
        Check(spectator_clock::Next(at+hz/2,hz,fps)>at+hz/2,"stall skips old deadlines");
    }
    Check(Near(spectator_clock::Weight(100,120,105,1000),.25f),"interpolate at capture time");
    Check(spectator_clock::Weight(100,200,115,1000)==1.f,"ignore pre-pause image");
    Check(spectator_clock::Weight(0,120,105,1000)==1.f,"first output has no stale history");
    {
        using namespace vr_desktop_mirror;
        for (float pitch : {-.6f, .4f, 1.57f}) {
            const auto wanted = FromYawPitchRoll(.8f, pitch, -.25f);
            const auto f=Rotate(wanted,{0,0,-1}), u=Rotate(wanted,{0,1,0});
            const float forward[]{-f.z,-f.x,f.y}, up[]{-u.z,-u.x,u.y};
            Quat actual{};
            Check(RasterEyeOrientation(forward,up,actual) &&
                  Near(std::fabs(actual.x*wanted.x+actual.y*wanted.y+actual.z*wanted.z+actual.w*wanted.w),1.f),
                  "viewer follows the yaw, pitch and roll of the rasterized eye");
        }
    }
    {
        using namespace vr_desktop_mirror;
        ViewerParams p{};
        p.haloStrength=1;
        p.submittedEye = SubmittedCrop(487, 435, 2009, 2253, 2496, 2688,
            -40*kDegToRad, 54*kDegToRad, -55*kDegToRad, 44*kDegToRad);
        RotationSmootherState state{};
        ShaderConstants c{};
        FrustumResult f{};
        p.motionBlur = true;
        Check(StepDesktopViewer(state, 1000000000, 1, {}, 54*kDegToRad, 55*kDegToRad,
                                1920, 1080, p, c, f), "Submitted eye frame accepted");
        for (float u : {0.0f, 0.5f, 1.0f})
            for (float v : {0.0f, 0.5f, 1.0f})
            {
                float eyeU, eyeV;
                Check(ProjectDesktopUv(c, u, v, eyeU, eyeV) &&
                      Near(eyeU, (487+2009*u)/2496) && Near(eyeV, (435+2253*v)/2688),
                      "Submitted eye preserves off-center source coordinates");
            }
        Check(StepDesktopViewer(state, 1013888889, 1, {}, 54*kDegToRad, 55*kDegToRad,
                                2560, 1440, p, c, f, 1000000000) && c.historyRow0[3] > 0,
              "Submitted eye retains composed motion blur");
    }
    TestArmProjection();
    TestCropViewport();
    TestResolveOutputResolution();
    TestComputeTargetViewport();
    TestComputeContainViewport();
    TestComputeDesktopFrustum();
    TestStripRoll();
    TestAngleBetween();
    TestStepDesktopViewerBehavior();
    TestRotationEasesAfterMotion();
    TestHorizonEasesWhenCropAllows();
    TestMotionBlur();
    TestAimFrameContainment();
    TestVerticalFraming();
    {
        using namespace vr_desktop_mirror;
        ViewerParams p{};
        p.haloStrength = 1;
        p.motionCamera.valid = true;
        p.motionCamera.right[0] = p.motionCamera.forward[1] = p.motionCamera.up[2] = 1;
        p.motionCamera.projection.tanX = p.motionCamera.projection.tanY = 1;
        RotationSmootherState state{};
        ShaderConstants c{};
        FrustumResult f{};
        auto step = [&](int n) {
            p.motionSerial = n;
            return StepDesktopViewer(state,1000000000LL + n*12000000LL,1,{},.9f,.9f,1280,720,p,c,f,
                                     1000000000LL + (n-1)*12000000LL);
        };
        Check(step(1) && c.motionDepth[3]==0,"fresh eye seeds movement");
        p.motionCamera.position[0]=.025f;
        Check(step(2) && c.motionDepth[3]==1 && c.translation[0]==.025f && c.motionDepth[2]>0,
              "translation and object motion have independent exposure");
        Check(step(2) && c.motionDepth[3]==0,"duplicate image cannot supply travel");
        p.motionCamera.position[0]=30;
        Check(step(3) && c.motionDepth[3]==0 && c.motionDepth[2]==0,"teleport resets exposure");
        p.motionSpace=2;
        Check(step(4) && c.motionDepth[3]==0,"tracking reset interrupts exposure");
    }
    TestComposedFrameMotionBlur();
    TestExhaustiveNoBlackBorders();
    if (!g_failures)
        std::puts("vr_desktop_mirror_tests passed");
    return g_failures ? 1 : 0;
}
