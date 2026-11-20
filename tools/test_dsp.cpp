#include "device/evdev_wheel.h"
#include "dsp/car_profiles.h"
#include "dsp/effects.h"
#include "dsp/ffb_engine.h"
#include "dsp/fir_filters.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int g_failures = 0;

void check(bool cond, const char* msg)
{
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

void checkNear(double actual, double expected, double tol, const char* msg)
{
    if (std::abs(actual - expected) > tol) {
        std::fprintf(stderr, "FAIL: %s (actual=%.6f, expected=%.6f, tol=%.6f)\n",
                     msg, actual, expected, tol);
        ++g_failures;
    }
}

void testFirCoefficients()
{
    float s6 = 0.0f;
    for (float c : irffb::kFirC6) {
        s6 += c;
    }
    checkNear(s6, 1.0, 1e-5, "kFirC6 sums to 1.0");

    float s12 = 0.0f;
    for (float c : irffb::kFirC12) {
        s12 += c;
    }
    checkNear(s12, 1.0, 1e-5, "kFirC12 sums to 1.0");

    std::array<float, irffb::kDirect720Samples> vals{};
    for (size_t i = 0; i < vals.size(); ++i) {
        vals[i] = static_cast<float>(i + 1) * 1.5f;
    }
    float scalar12 = 0.0f;
    for (float v : vals) {
        scalar12 += v;
    }
    checkNear(irffb::sum12(vals), scalar12, 1e-4, "sum12 matches scalar sum");
}

void testFirUpsampling()
{
    irffb::FfbEngine engine;
    irffb::DspSettings settings;
    settings.mode = irffb::FfbMode::DirectFilter720;
    settings.use_360 = true;

    std::array<int32_t, irffb::kDirect720Samples> out{};
    const size_t n720 = engine.upsamplePacket(5000, settings, out);
    check(n720 == 12, "720 Hz upsample produces 12 samples");

    // Step response must be strictly non-decreasing and end near 5000
    for (size_t i = 1; i < n720; ++i) {
        check(out[i] >= out[i - 1], "720 Hz step response is monotonic");
    }
    check(out[0] > 0 && out[0] < 300, "720 Hz first tap is ~3.2% of step");
    checkNear(out[11], 5000.0, 2.0, "720 Hz final tap converges to 5000");

    // 360 Hz mode
    engine.reset();
    settings.mode = irffb::FfbMode::DirectFilter360;
    const size_t n360 = engine.upsamplePacket(4000, settings, out);
    check(n360 == 6, "360 Hz upsample produces 6 samples");
    for (size_t i = 1; i < n360; ++i) {
        check(out[i] >= out[i - 1], "360 Hz step response is monotonic");
    }
    checkNear(out[5], 4000.0, 2.0, "360 Hz final tap converges to 4000");
}

void testSuspensionBumps()
{
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.mode = irffb::FfbMode::DirectFilter720;
    settings.use_360 = true;
    settings.bumps = 10.0f; // bumpsFactor = 100 * 1.6 = 160.0

    irffb::TelemetryFrame frame;
    frame.speed = 30.0f;
    frame.v_x = 30.0f;
    frame.has_lf_rf_st = true;
    frame.lf_shock_defl_st = {0.010f, 0.010f, 0.010f, 0.010f, 0.010f, 0.010f};
    frame.rf_shock_defl_st = {0.010f, 0.010f, 0.010f, 0.010f, 0.010f, 0.010f};

    // First tick initializes last values, so suspForceST remains 0
    fx.processTelemetry(frame, settings, nullptr);
    checkNear(fx.suspForceST()[0], 0.0, 1e-5, "First tick initializes shock baseline");

    // Second tick: LF deflects +0.002 per sub-tick while RF stays flat
    frame.lf_shock_defl_st = {0.012f, 0.014f, 0.016f, 0.018f, 0.020f, 0.022f};
    fx.processTelemetry(frame, settings, nullptr);
    const float expected = 0.002f * settings.bumpsFactor(); // 0.32
    for (size_t i = 0; i < irffb::kDirectInterpSamples; ++i) {
        checkNear(fx.suspForceST()[i], expected, 1e-4, "LF-RF bump finite difference matches");
    }
}

void testSopAndUndersteer()
{
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.max_force = 40; // halfMaxForce = 20
    settings.sop = 50.0f;
    settings.sop_offset = 0.0f;
    settings.understeer = 0.0f;

    irffb::TelemetryFrame frame;
    frame.speed = 30.0f;
    frame.v_x = 30.0f;
    frame.v_y = 6.0f; // r = 0.2 -> positive slip angle -> positive yaw force

    // Run 6 ticks to fill kFirC6 yaw filter
    for (int t = 0; t < 2; ++t) {
        fx.processTelemetry(frame, settings, nullptr);
    }
    check(fx.yawForce()[5] > 0.0f && fx.yawForce()[5] <= 20.0f,
          "SOP produces positive yaw force within halfMaxForce");

    // Test car lookup & understeer attenuation
    const auto* gt3 = irffb::findUndersteerCoefs("ferrari488gt3");
    check(gt3 != nullptr, "findUndersteerCoefs finds ferrari488gt3");
    check(irffb::findUndersteerCoefs("nonexistent_car") == nullptr, "unknown car returns nullptr");

    irffb::EffectsProcessor fx_us;
    settings.sop = 0.0f;
    settings.understeer = 100.0f;
    settings.understeer_offset = 0.0f;
    frame.v_y = 0.0f;
    frame.yaw_rate = 0.1f;
    frame.lat_accel = 5.0f;
    frame.steer = 0.8f;     // high steering angle -> understeer
    frame.sw_torque = 15.0f;
    fx_us.processTelemetry(frame, settings, gt3);
    check(fx_us.yawForce()[5] < 0.0f, "Understeer subtracts torque proportional to sw_torque");
}

void testDampingAndFinalize()
{
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.damping = 50.0f;
    settings.min_force = 5; // 500 DI
    settings.reduce_when_parked = true;

    // Simulate moving car (not stopped)
    irffb::TelemetryFrame frame;
    frame.speed = 20.0f;
    frame.v_x = 20.0f;
    frame.steer_max = 15.7f; // ~900 deg
    frame.steer = 0.0f;
    fx.processTelemetry(frame, settings, nullptr);
    check(!fx.isStopped(), "Car at 20 m/s is not stopped");
    check(!fx.isNearStops(), "Car at 0 rad is not near stops");

    // Feed wheel motion to damping
    uint64_t t = 1'000'000'000ULL;
    float damp = 0.0f;
    for (int i = 0; i < 10; ++i) {
        t += 1'380'000ULL;
        damp = fx.computeDamping(i * 100, t, settings);
    }
    check(damp > 0.0f, "Positive wheel velocity yields positive damping");

    // Min force boost
    bool clipped = false;
    const int32_t boosted = fx.finalizeForce(100, 0.0f, settings, clipped);
    check(!clipped, "100 DI is not clipped");
    check(boosted == 500, "100 DI is boosted to min_force (500 DI)");

    // Clipping at IR_MAX (9996)
    const int32_t clamped = fx.finalizeForce(12000, 0.0f, settings, clipped);
    check(clipped, "12000 DI triggers clipping flag");
    check(clamped == irffb::kIrMax, "12000 DI clamps to kIrMax (9996)");

    // Evdev scaling round-trip
    check(irffb::EvdevWheel::diToEvdev(10000) == 32767, "10000 DI -> 32767 evdev");
    check(irffb::EvdevWheel::diToEvdev(-10000) == -32767, "-10000 DI -> -32767 evdev");
    check(irffb::EvdevWheel::evdevToDi(32767) == 10000, "32767 evdev -> 10000 DI");
}

void testRealtime720HzCadence()
{
    irffb::FfbEngine engine;
    irffb::DspSettings settings;
    settings.mode = irffb::FfbMode::DirectFilter720;

    std::vector<uint64_t> timestamps;
    timestamps.reserve(12);

    const uint64_t t0 = irffb::FfbEngine::monotonicNowNs();
    engine.processPacketRealtime(6000, settings, [&](int32_t, bool) {
        timestamps.push_back(irffb::FfbEngine::monotonicNowNs());
    });
    const uint64_t elapsed_us = (timestamps.back() - t0) / 1000ULL;

    check(timestamps.size() == 12, "Realtime 720 Hz emits 12 samples");
    // 11 intervals of 1380 us = 15180 us; allow +/- 1500 us for non-RT container scheduling
    check(elapsed_us >= 14500 && elapsed_us <= 17500,
          "Realtime 720 Hz frame completes in ~15.18 ms");

    std::printf("  720 Hz frame elapsed: %llu us (%zu samples)\n",
                static_cast<unsigned long long>(elapsed_us), timestamps.size());
}

} // namespace

int main()
{
    std::printf("Running irFFB Phase 3 DSP unit tests...\n");
    testFirCoefficients();
    testFirUpsampling();
    testSuspensionBumps();
    testSopAndUndersteer();
    testDampingAndFinalize();
    testRealtime720HzCadence();

    if (g_failures == 0) {
        std::printf("ALL DSP TESTS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED.\n", g_failures);
    return 1;
}
