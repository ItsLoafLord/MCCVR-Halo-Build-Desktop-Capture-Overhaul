#include "../src/common/grenade_throw_gesture_logic.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>

namespace
{
constexpr uint64_t kMsNs = 1'000'000ull;

bool Near(float a, float b, float eps = 1e-4f)
{
    return std::fabs(a - b) <= eps;
}

float Dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void TestDisabledPassthrough()
{
    grenade_throw::VelocityRingBuffer ring;
    const float vel[3]{0.0f, 0.0f, -4.0f};
    assert(ring.Push(100 * kMsNs, vel));

    grenade_throw::StateMachine sm;
    grenade_throw::StepInput in{};
    in.nowMs = 100;
    in.grenadePressed = true;
    in.hmdForwardValid = true;
    in.motionValid = true;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    in.ring = &ring;
    in.settings.enabled = false;

    const auto out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(!out.suppressGrenade);
    assert(!out.injectGrenade);
    assert(!out.suspendTwoHand);
    assert(!out.aimOverrideActive);
    assert(!out.primeHaptic);
    assert(!out.releaseHaptic);
}

void TestOnReleaseArmSwingCancelAndThrowWithCrispCutoff()
{
    grenade_throw::VelocityRingBuffer ring;
    grenade_throw::StateMachine sm;

    grenade_throw::Settings cfg{};
    cfg.enabled = true;
    cfg.triggerMode = grenade_throw::TriggerMode::OnRelease;
    cfg.aimMode = grenade_throw::AimMode::HmdAim;
    cfg.speedThresholdMps = 2.0f;
    cfg.aimLockMs = 280;
    cfg.pulseMs = 80;

    // Pre-arm fast swing MUST NOT carry over after arming.
    const float preSwing[3]{0.0f, 0.0f, -4.5f};
    assert(ring.Push(90 * kMsNs, preSwing));

    // Arm on press at t=100ms while hand is still.
    grenade_throw::StepInput in{};
    in.nowMs = 100;
    in.grenadePressed = true;
    in.hmdForwardValid = true;
    in.hmdForward[0] = 0.0f;
    in.hmdForward[1] = 0.25881904f;
    in.hmdForward[2] = -0.96592583f;
    in.motionValid = true;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    in.ring = &ring;
    in.settings = cfg;

    auto out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(out.suppressGrenade);
    assert(!out.injectGrenade);
    assert(out.suspendTwoHand);
    assert(out.primeHaptic);

    // Slow movement while armed -> release cancels silently.
    const float slow[3]{0.0f, 0.0f, -0.8f};
    assert(ring.Push(130 * kMsNs, slow));
    in.nowMs = 140;
    in.grenadePressed = false;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(!out.suppressGrenade);
    assert(!out.injectGrenade);
    assert(!out.suspendTwoHand);
    assert(out.cancelled);
    assert(!out.releaseHaptic);

    // Re-arm at t=200ms, swing fast at t=240ms, decelerate at release frame t=290ms.
    // Rolling 120ms peak lookback must catch the t=240ms peak!
    in.nowMs = 200;
    in.grenadePressed = true;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(out.primeHaptic);

    const float fastSwing[3]{0.0f, 0.5f, -3.2f};
    assert(ring.Push(240 * kMsNs, fastSwing));
    const float decelAtRelease[3]{0.0f, 0.1f, -0.9f};
    assert(ring.Push(290 * kMsNs, decelAtRelease));

    in.nowMs = 290;
    in.grenadePressed = false;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Throwing);
    assert(out.suppressGrenade);
    assert(out.injectGrenade);
    assert(out.suspendTwoHand);
    assert(out.releaseHaptic);
    assert(out.aimOverrideActive);
    assert(out.aimLockUntilMs == 290 + 280);
    assert(out.peakSpeed > 3.2f);
    assert(Near(out.aimDirection[1], 0.25881904f));
    assert(Near(out.aimDirection[2], -0.96592583f));

    // At t=350ms (60ms elapsed): grenade pulse still active and aim override still locked.
    in.nowMs = 350;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Throwing);
    assert(out.injectGrenade);
    assert(out.aimOverrideActive);

    // At t=375ms (85ms elapsed): pulse ends, aim override stays locked until 570ms.
    in.nowMs = 375;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Throwing);
    assert(!out.injectGrenade);
    assert(out.aimOverrideActive);
    assert(out.suspendTwoHand);

    // At t=569ms (1ms before aim-lock cutoff): full latched throw aim.
    in.nowMs = 569;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Throwing);
    assert(out.aimOverrideActive);
    assert(Near(out.aimDirection[1], 0.25881904f));

    // At t=570ms (exact aim-lock cutoff): crisp instant cut-off back to Idle with zero ramp.
    in.nowMs = 570;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(!out.aimOverrideActive);
    assert(!out.injectGrenade);
    assert(!out.suspendTwoHand);
    assert(out.aimLockUntilMs == 0);
}

void TestOnVelocityThresholdTriggerAndSuppressUntilRelease()
{
    grenade_throw::VelocityRingBuffer ring;
    grenade_throw::StateMachine sm;

    grenade_throw::Settings cfg{};
    cfg.enabled = true;
    cfg.triggerMode = grenade_throw::TriggerMode::OnVelocityThreshold;
    cfg.aimMode = grenade_throw::AimMode::WeaponAim;
    cfg.speedThresholdMps = 2.2f;
    cfg.aimLockMs = 280;
    cfg.pulseMs = 80;

    // Pre-arm high velocity before press at t=100ms.
    const float preFast[3]{0.0f, 0.0f, -4.0f};
    assert(ring.Push(95 * kMsNs, preFast));

    grenade_throw::StepInput in{};
    in.nowMs = 100;
    in.grenadePressed = true;
    in.hmdForwardValid = true;
    in.motionValid = true;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    in.ring = &ring;
    in.settings = cfg;

    auto out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(out.suppressGrenade);
    assert(!out.injectGrenade);

    // Sub-threshold movement keeps Armed while trigger held.
    const float mild[3]{0.0f, 0.0f, -1.5f};
    assert(ring.Push(130 * kMsNs, mild));
    in.nowMs = 130;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(!out.injectGrenade);

    // Cross velocity threshold at t=160ms WHILE trigger is still held -> throws immediately!
    const float fast[3]{0.0f, 0.0f, -2.5f};
    assert(ring.Push(160 * kMsNs, fast));
    in.nowMs = 160;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Throwing);
    assert(out.suppressGrenade);
    assert(out.injectGrenade);
    assert(out.releaseHaptic);
    assert(!out.aimOverrideActive); // WeaponAim never overrides aim

    // After pulse finishes (t=245ms) while trigger is STILL held -> returns to Idle,
    // suppresses held trigger, and does NOT re-arm or throw a second grenade.
    in.nowMs = 245;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(out.suppressGrenade);
    assert(!out.injectGrenade);
    assert(!out.primeHaptic);

    // Next fast frame while still held remains suppressed cleanly.
    const float fast2[3]{0.0f, 0.0f, -3.5f};
    assert(ring.Push(260 * kMsNs, fast2));
    in.nowMs = 260;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(out.suppressGrenade);
    assert(!out.injectGrenade);

    // Releasing trigger clears waitForReleaseSuppress_, and next press can arm normally.
    in.nowMs = 300;
    in.grenadePressed = false;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(!out.suppressGrenade);

    in.nowMs = 320;
    in.grenadePressed = true;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(out.primeHaptic);

    // Releasing below threshold cancels in OnVelocityThreshold mode too.
    in.nowMs = 350;
    in.grenadePressed = false;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(out.cancelled);
    assert(!out.injectGrenade);
}

void TestAimModesConeClampPitchBiasAndQuatRoundTrip()
{
    const float hmd[3]{0.0f, 0.0f, -1.0f};
    // 70 deg right of forward should clamp to 30 deg cone around HMD forward.
    const float rad70 = 70.0f * (3.14159265f / 180.0f);
    const float wideSwing[3]{std::sin(rad70), 0.0f, -std::cos(rad70)};
    float dir[3]{};
    assert(grenade_throw::ComputeThrowAimDirection(
        grenade_throw::AimMode::SwingDirection, hmd, true, wideSwing, 30.0f, 10.0f, dir));

    const float rad30 = 30.0f * (3.14159265f / 180.0f);
    const float rad10 = 10.0f * (3.14159265f / 180.0f);
    assert(Near(std::atan2(dir[0], -dir[2]), rad30, 1e-3f));
    assert(Near(std::asin(dir[1]), rad10, 1e-3f));

    // QuatFromForward -> ForwardFromQuat round trip across arbitrary directions.
    const float testDirs[4][3]{
        {0.0f, 0.0f, -1.0f},
        {0.0f, 0.0f, 1.0f}, // exact 180 deg edge case
        {0.4f, 0.7f, -0.5f},
        {-0.6f, -0.5f, 0.2f},
    };
    for (const auto& raw : testDirs)
    {
        float unit[3]{};
        assert(grenade_throw::Normalize3(raw, unit));
        float q[4]{};
        assert(grenade_throw::QuatFromForward(unit, q));
        float back[3]{};
        assert(grenade_throw::ForwardFromQuat(q, back));
        assert(Dot3(unit, back) > 0.9999f);
    }

    // Degenerate swing falls back cleanly to pitched HMD forward.
    float fallbackDir[3]{};
    assert(grenade_throw::ComputeThrowAimDirection(
        grenade_throw::AimMode::SwingDirection, hmd, false, nullptr, 30.0f, 5.0f, fallbackDir));
    assert(Near(std::asin(fallbackDir[1]), 5.0f * (3.14159265f / 180.0f), 1e-3f));
}

void TestRingBufferWraparoundWindowExpiryAndJumpGuard()
{
    grenade_throw::VelocityRingBuffer ring;
    // Tracking spike above kMaxSaneSpeedMps (20 m/s) must be rejected.
    const float spike[3]{25.0f, 0.0f, 0.0f};
    assert(!ring.Push(10 * kMsNs, spike));
    assert(ring.LatestTimeNs() == 0);

    // Push 100 samples (> kRingCapacity=64) spaced by 5ms (500ms total).
    for (uint64_t i = 1; i <= 100; ++i)
    {
        // First 70 samples are very fast (4.5 m/s) up to t=350ms, then calm (1.0 m/s) from 355..500ms.
        const float v[3]{0.0f, 0.0f, (i <= 70) ? -4.5f : -1.0f};
        assert(ring.Push(i * 5 * kMsNs, v));
    }
    float peak = 0.0f;
    float dir[3]{};
    bool hasDir = false;
    // At refTime = 500ms with 120ms window -> [380ms, 500ms], fast samples at <=350ms expired!
    assert(ring.QueryWindow(500 * kMsNs, 120 * kMsNs, 1, peak, dir, hasDir));
    assert(Near(peak, 1.0f));
    assert(hasDir);
    assert(Near(dir[2], -1.0f));

    // Gap > kMaxGapNs (250ms) resets stale samples cleanly.
    const float gentle[3]{0.0f, 0.0f, -0.5f};
    assert(ring.Push(900 * kMsNs, gentle));
    assert(ring.QueryWindow(900 * kMsNs, 500 * kMsNs, 1, peak, dir, hasDir));
    assert(Near(peak, 0.5f));
}

void TestBypassPassthroughRecovery()
{
    grenade_throw::VelocityRingBuffer ring;
    grenade_throw::StateMachine sm;
    grenade_throw::Settings cfg{};
    cfg.enabled = true;

    const float fast[3]{0.0f, 0.0f, -3.5f};
    assert(ring.Push(50 * kMsNs, fast));

    grenade_throw::StepInput in{};
    in.nowMs = 50;
    in.grenadePressed = true;
    in.hmdForwardValid = true;
    in.motionValid = true;
    in.latestSampleTimeNs = ring.LatestTimeNs();
    in.ring = &ring;
    in.settings = cfg;

    // Enter Armed.
    auto out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(out.suppressGrenade);

    // Mid-hold bypass (e.g. entered vehicle or dual-wield): must cancel and pass trigger through.
    in.nowMs = 60;
    in.bypass = true;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(!out.suppressGrenade);
    assert(!out.suspendTwoHand);

    // Exiting bypass while trigger is still held must wait for release before re-arming.
    in.nowMs = 70;
    in.bypass = false;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);
    assert(!out.suppressGrenade);
    assert(!out.primeHaptic);

    // Release clears passthrough wait; subsequent press arms normally.
    in.nowMs = 80;
    in.grenadePressed = false;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Idle);

    in.nowMs = 90;
    in.grenadePressed = true;
    out = sm.Step(in);
    assert(out.phase == grenade_throw::Phase::Armed);
    assert(out.suppressGrenade);
    assert(out.primeHaptic);
}
} // namespace

int main()
{
    TestDisabledPassthrough();
    TestOnReleaseArmSwingCancelAndThrowWithCrispCutoff();
    TestOnVelocityThresholdTriggerAndSuppressUntilRelease();
    TestAimModesConeClampPitchBiasAndQuatRoundTrip();
    TestRingBufferWraparoundWindowExpiryAndJumpGuard();
    TestBypassPassthroughRecovery();
    std::cout << "grenade_throw_gesture_tests passed\n";
    return 0;
}
