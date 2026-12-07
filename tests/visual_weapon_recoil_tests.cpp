#include "../src/common/visual_weapon_recoil_logic.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace
{
using namespace visual_weapon_recoil;

void TestDisabledAndZeroStrength()
{
    HandRecoilState state{};
    state.ApplyShotImpulse(1.0f, 0.0f, false);
    VisualRecoilOffset out{};
    state.Step(1.0f / 90.0f, out);
    assert(!out.active);
    assert(out.pitchDeg == 0.0f);
    assert(out.yawDeg == 0.0f);
    assert(out.rollDeg == 0.0f);
    assert(out.forwardM == 0.0f);
    assert(out.upM == 0.0f);

    state.ApplyShotImpulse(1.0f, -0.5f, false);
    state.Step(1.0f / 90.0f, out);
    assert(!out.active);
}

void TestSingleShotPeakAndCleanSettle()
{
    HandRecoilState state{};
    state.ApplyShotImpulse(1.0f, 1.0f, false);

    float maxPitch = 0.0f;
    float minForward = 0.0f;
    float maxUp = 0.0f;
    VisualRecoilOffset out{};

    const float dt = 1.0f / 90.0f;
    for (int f = 0; f < 60; ++f) // ~667 ms
    {
        state.Step(dt, out);
        maxPitch = (std::max)(maxPitch, out.pitchDeg);
        minForward = (std::min)(minForward, out.forwardM);
        maxUp = (std::max)(maxUp, out.upM);
    }

    assert(maxPitch > 2.5f && maxPitch < 6.0f);
    assert(minForward < -0.015f && minForward > -0.035f);
    assert(maxUp > 0.003f && maxUp < 0.012f);

    // Must settle completely to exact zero within ~550 ms.
    assert(!out.active);
    assert(out.pitchDeg == 0.0f);
    assert(out.forwardM == 0.0f);
    assert(out.upM == 0.0f);
}

void TestBattleRifleThreeRoundBurst()
{
    // Halo 2/3 BR fires 3 rounds ~67 ms apart in a burst; ensure each shot
    // creates a distinct upward impulse even on 90 Hz frames.
    HandRecoilState state{};
    const float dt = 1.0f / 90.0f; // 11.11 ms
    std::vector<float> pitchHistory;

    for (int f = 0; f < 90; ++f)
    {
        if (f == 0 || f == 6 || f == 12) // 0 ms, ~66.7 ms, ~133.3 ms
            state.ApplyShotImpulse(0.95f, 1.0f, false);
        VisualRecoilOffset out{};
        state.Step(dt, out);
        pitchHistory.push_back(out.pitchDeg);
    }

    // Detect 3 rising impulses (either positive delta jump or reversal after dipping).
    // Right after each shot frame, velocity should jump upward relative to previous frame.
    int risingOnsets = 0;
    for (int shotFrame : {0, 6, 12})
    {
        const float preSlope = shotFrame >= 2
            ? (pitchHistory[shotFrame - 1] - pitchHistory[shotFrame - 2])
            : 0.0f;
        const float postSlope = pitchHistory[shotFrame + 1] - pitchHistory[shotFrame];
        if (postSlope > preSlope + 0.1f)
            ++risingOnsets;
    }
    assert(risingOnsets == 3);

    // Ends cleanly at rest after burst cooldown.
    assert(pitchHistory.back() == 0.0f);
}

void TestFullAutoBoundedWithinCaps()
{
    HandRecoilState state{};
    const float dt = 1.0f / 120.0f; // 8.33 ms
    for (int f = 0; f < 240; ++f)
    {
        if (f % 8 == 0) // ~900 RPM sustained fire
            state.ApplyShotImpulse(1.5f, 2.0f, false); // Max 200% strength
        VisualRecoilOffset out{};
        state.Step(dt, out);
        assert(std::isfinite(out.pitchDeg));
        assert(std::isfinite(out.yawDeg));
        assert(std::isfinite(out.rollDeg));
        assert(std::isfinite(out.forwardM));
        assert(std::isfinite(out.upM));
        assert(out.pitchDeg <= kMaxPitchDeg && out.pitchDeg >= kMinPitchDeg);
        assert(out.forwardM >= -kMaxKickBackM && out.forwardM <= 0.0f);
        assert(out.upM <= kMaxUpM && out.upM >= kMinUpM);
        assert(out.yawDeg <= kMaxYawDeg && out.yawDeg >= -kMaxYawDeg);
        assert(out.rollDeg <= kMaxRollDeg && out.rollDeg >= -kMaxRollDeg);
    }
}

void TestFramerateInvariance()
{
    const float rates[] = {30.0f, 60.0f, 90.0f, 120.0f, 144.0f};
    float posAt66Ms30Hz = 0.0f;
    float minPeak60Plus = 1e9f, maxPeak60Plus = -1e9f;
    float minKick60Plus = 1e9f, maxKick60Plus = -1e9f;

    for (float hz : rates)
    {
        HandRecoilState state{};
        state.ApplyShotImpulse(1.0f, 1.0f, false);
        const float dt = 1.0f / hz;
        const int totalFrames = static_cast<int>(std::ceil(0.35f * hz));
        float peakPitch = 0.0f;
        float peakKick = 0.0f;
        VisualRecoilOffset at66Ms{};
        for (int f = 1; f <= totalFrames; ++f)
        {
            VisualRecoilOffset out{};
            state.Step(dt, out);
            peakPitch = (std::max)(peakPitch, out.pitchDeg);
            peakKick = (std::max)(peakKick, -out.forwardM);
            const float elapsed = static_cast<float>(f) * dt;
            if (std::fabs(elapsed - (2.0f / 30.0f)) < (0.5f / hz))
                at66Ms = out;
        }
        if (hz == 30.0f)
        {
            posAt66Ms30Hz = at66Ms.pitchDeg;
            assert(peakPitch > 2.5f && peakKick > 0.015f);
        }
        else
        {
            if (hz == 60.0f || hz == 90.0f || hz == 120.0f)
            {
                assert(std::fabs(at66Ms.pitchDeg - posAt66Ms30Hz) < 0.15f);
            }
            minPeak60Plus = (std::min)(minPeak60Plus, peakPitch);
            maxPeak60Plus = (std::max)(maxPeak60Plus, peakPitch);
            minKick60Plus = (std::min)(minKick60Plus, peakKick);
            maxKick60Plus = (std::max)(maxKick60Plus, peakKick);
        }
    }

    assert((maxPeak60Plus - minPeak60Plus) / maxPeak60Plus < 0.05f);
    assert((maxKick60Plus - minKick60Plus) / maxKick60Plus < 0.05f);
}

void TestTwoHandedSupportDamping()
{
    auto measurePeak = [](bool supported) {
        HandRecoilState state{};
        state.ApplyShotImpulse(1.0f, 1.0f, supported);
        float peakPitch = 0.0f, peakKick = 0.0f, peakRoll = 0.0f;
        const float dt = 1.0f / 90.0f;
        for (int f = 0; f < 30; ++f)
        {
            VisualRecoilOffset out{};
            state.Step(dt, out);
            peakPitch = (std::max)(peakPitch, out.pitchDeg);
            peakKick = (std::max)(peakKick, -out.forwardM);
            peakRoll = (std::max)(peakRoll, std::fabs(out.rollDeg));
        }
        return std::tuple{peakPitch, peakKick, peakRoll};
    };

    const auto [onePitch, oneKick, oneRoll] = measurePeak(false);
    const auto [twoPitch, twoKick, twoRoll] = measurePeak(true);
    assert(twoPitch < onePitch * 0.65f);
    assert(twoKick < oneKick * 0.86f);
    assert(twoRoll < oneRoll * 0.65f);
}

void TestEnvelopeRefinementHeavyVsLight()
{
    auto measureWithEnvelope = [](float envAmp) {
        HandRecoilState state{};
        state.ApplyShotImpulse(1.0f, 1.0f, false);
        state.ApplyEnvelopeRefinement(envAmp);
        // Second call in the same shot must be a no-op!
        state.ApplyEnvelopeRefinement(1.0f);
        float peakPitch = 0.0f;
        for (int f = 0; f < 30; ++f)
        {
            VisualRecoilOffset out{};
            state.Step(1.0f / 90.0f, out);
            peakPitch = (std::max)(peakPitch, out.pitchDeg);
        }
        return peakPitch;
    };

    const float lightPitch = measureWithEnvelope(0.35f);
    const float heavyPitch = measureWithEnvelope(1.00f);
    assert(heavyPitch > lightPitch * 1.35f);

    // Calling refinement twice after a light envelope must NOT secretly upgrade
    // the already-refined shot into a heavy one.
    HandRecoilState onceCheck{};
    onceCheck.ApplyShotImpulse(1.0f, 1.0f, false);
    onceCheck.ApplyEnvelopeRefinement(0.40f);
    onceCheck.ApplyEnvelopeRefinement(1.00f);
    float checkPeak = 0.0f;
    for (int f = 0; f < 30; ++f)
    {
        VisualRecoilOffset out{};
        onceCheck.Step(1.0f / 90.0f, out);
        checkPeak = (std::max)(checkPeak, out.pitchDeg);
    }
    assert(std::fabs(checkPeak - lightPitch) < 1e-4f);
}

void TestFallbackRumbleDetector()
{
    FallbackRumbleDetector detector{};
    const float dt = 1.0f / 90.0f;

    // Rumble while fire trigger is NOT held (damage/explosion) must not trigger recoil.
    assert(detector.Sample(0.8f, false, dt) == 0.0f);
    detector.Reset();

    // Rising edge while fire trigger IS held triggers once.
    const float first = detector.Sample(0.45f, true, dt);
    assert(first > 0.35f);

    // Immediate next frame stays silent because cooldown hasn't expired.
    assert(detector.Sample(0.45f, true, dt) == 0.0f);

    // After >75 ms of sustained rumble with trigger still held, emits another pulse.
    float triggeredAgain = 0.0f;
    for (int i = 0; i < 8; ++i)
        triggeredAgain = (std::max)(triggeredAgain, detector.Sample(0.45f, true, dt));
    assert(triggeredAgain > 0.35f);
}

void TestNanInfAndNegativeDtResilience()
{
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    assert(ClampStrength(qnan) == kStrengthDefault);
    assert(ClampStrength(inf) == kStrengthDefault);
    assert(NormalizeIntensity(qnan) > 0.0f);
    assert(NormalizeIntensity(inf) > 0.0f);

    HandRecoilState state{};
    state.ApplyShotImpulse(qnan, qnan, false);
    VisualRecoilOffset out{};
    state.Step(-0.02f, out);
    assert(std::isfinite(out.pitchDeg));
    state.Step(qnan, out);
    assert(std::isfinite(out.pitchDeg));
    state.Step(inf, out);
    assert(std::isfinite(out.pitchDeg));

    // Poisoning internal state resets safely to zero.
    state.pitch.pos = qnan;
    state.Step(1.0f / 90.0f, out);
    assert(!out.active);
    assert(out.pitchDeg == 0.0f);
}
} // namespace

int main()
{
    TestDisabledAndZeroStrength();
    TestSingleShotPeakAndCleanSettle();
    TestBattleRifleThreeRoundBurst();
    TestFullAutoBoundedWithinCaps();
    TestFramerateInvariance();
    TestTwoHandedSupportDamping();
    TestEnvelopeRefinementHeavyVsLight();
    TestFallbackRumbleDetector();
    TestNanInfAndNegativeDtResilience();
    std::printf("visual_weapon_recoil_tests: all checks passed\n");
    return 0;
}
