#include "device/evdev_wheel.h"
#include "dsp/car_profiles.h"
#include "dsp/effects.h"
#include "dsp/ffb_engine.h"
#include "dsp/fir_filters.h"
#include "dsp/mathz.h"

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

    // First frame establishes baseline (no delta)
    fx.processTelemetry(frame, settings, nullptr);
    for (float f : fx.suspForceST()) {
        checkNear(f, 0.0, 1e-4, "Initial suspension force is 0");
    }

    // Second frame with 5mm differential deflection on LF
    frame.lf_shock_defl_st = {0.011f, 0.012f, 0.013f, 0.014f, 0.015f, 0.015f};
    frame.rf_shock_defl_st = {0.010f, 0.010f, 0.010f, 0.010f, 0.010f, 0.010f};
    fx.processTelemetry(frame, settings, nullptr);

    // Each sub-tick has 0.001 delta * 160 = 0.16 force
    checkNear(fx.suspForceST()[0], 0.16, 1e-3, "Suspension sub-tick 0 force matches delta*bumpsFactor");
    checkNear(fx.suspForceST()[1], 0.16, 1e-3, "Suspension sub-tick 1 force matches delta*bumpsFactor");
    checkNear(fx.suspForceST()[5], 0.0,  1e-3, "Zero delta on sub-tick 5 yields zero bump force");
}

void testSopAndUndersteer()
{
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.max_force = 40;
    settings.sop = 50.0f;
    settings.sop_offset = 5.0f;
    settings.understeer = 0.0f;

    irffb::TelemetryFrame frame;
    frame.speed = 25.0f;
    frame.v_x = 25.0f;
    frame.v_y = 2.0f; // slip angle vy/vx = 0.08 rad
    frame.steer = 0.1f;
    frame.sw_torque = 10.0f;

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
    settings.soft_limiter_enabled = false; // Test legacy brickwall clamping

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

    // Clipping at IR_MAX (9996) when soft limiter is off
    const int32_t clamped = fx.finalizeForce(12000, 0.0f, settings, clipped);
    check(clipped, "12000 DI triggers clipping flag when soft limiter is off");
    check(clamped == irffb::kIrMax, "12000 DI clamps to kIrMax (9996) when soft limiter is off");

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

// -------------------------------------------------------------------------
// Step 1.1: Continuous Soft-Knee Compressor (MathZ.Compression)
// -------------------------------------------------------------------------
void testSoftKneeCompressor()
{
    using namespace irffb::mathz;

    const float threshold = 8500.0f;
    const float knee_width = 2000.0f;
    const float ratio = 4.0f;
    const float rate = ratioToRate(ratio); // 0.75

    checkNear(rate, 0.75, 1e-5, "Ratio 4:1 translates to rate 0.75");

    // 1. Bit-exact pass-through below knee start (8500 - 1000 = 7500)
    checkNear(compression(0.0f, rate, threshold, knee_width), 0.0, 1e-6, "0 pass-through");
    checkNear(compression(5000.0f, rate, threshold, knee_width), 5000.0, 1e-6, "5000 pass-through");
    checkNear(compression(7500.0f, rate, threshold, knee_width), 7500.0, 1e-6, "7500 exactly on knee start");
    checkNear(compression(-5000.0f, rate, threshold, knee_width), -5000.0, 1e-6, "-5000 pass-through (symmetric)");

    // 2. C^1 continuity at knee start (threshold - width/2 = 7500)
    const float eps = 1.0f;
    const float y_below = compression(7500.0f - eps, rate, threshold, knee_width);
    const float y_inside = compression(7500.0f + eps, rate, threshold, knee_width);
    checkNear(y_below, 7500.0f - eps, 1e-5, "Value below knee start");
    checkNear(y_inside, 7500.0f + eps, 0.05, "Value inside knee start is continuous");

    // Numerical derivative at knee start should be 1.0 (unity gain) from both sides
    const float d_left = (compression(7500.0f, rate, threshold, knee_width) - compression(7500.0f - eps, rate, threshold, knee_width)) / eps;
    const float d_right = (compression(7500.0f + eps, rate, threshold, knee_width) - compression(7500.0f, rate, threshold, knee_width)) / eps;
    checkNear(d_left, 1.0, 1e-4, "Slope left of knee start is 1.0");
    checkNear(d_right, 1.0, 0.01, "Slope right of knee start is 1.0 (C^1 continuous)");

    // 3. C^1 continuity at knee end (threshold + width/2 = 9500)
    const float y_knee_end_left = compression(9500.0f - eps, rate, threshold, knee_width);
    const float y_knee_end_right = compression(9500.0f + eps, rate, threshold, knee_width);
    checkNear(y_knee_end_left, y_knee_end_right, 0.5, "Value continuous across knee end");

    // Slope above knee should match 1 - rate = 1 - 0.75 = 0.25 (1/ratio)
    const float d_end_left = (compression(9500.0f, rate, threshold, knee_width) - compression(9500.0f - eps, rate, threshold, knee_width)) / eps;
    const float d_end_right = (compression(9500.0f + eps, rate, threshold, knee_width) - compression(9500.0f, rate, threshold, knee_width)) / eps;
    checkNear(d_end_left, 0.25, 0.01, "Slope inside knee end converges to 1/ratio");
    checkNear(d_end_right, 0.25, 1e-4, "Slope outside knee end is exactly 1/ratio (C^1 continuous)");

    // 4. Hard-knee fallback when width <= 0
    checkNear(compression(8000.0f, rate, threshold, 0.0f), 8000.0, 1e-5, "Hard knee below threshold pass-through");
    checkNear(compression(9000.0f, rate, threshold, 0.0f), 8500.0f + 500.0f * 0.25f, 1e-4, "Hard knee above threshold compressed");

    // 5. Test soft limiting in finalizeForce: eliminate flat-topping
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.soft_limiter_enabled = true;
    settings.soft_limiter_threshold = 0.85f;
    settings.soft_limiter_knee = 0.20f;
    settings.soft_limiter_ratio = 4.0f;
    settings.reduce_when_parked = false;

    bool clipped = false;
    const int32_t out_under = fx.finalizeForce(7000, 0.0f, settings, clipped);
    check(!clipped, "7000 DI is unclipped");
    check(out_under == 7000, "7000 DI is bit-exact pass-through");

    // At 10000 input, hard knee would clip at 9996 flat. Soft limiter smoothly compresses to ~8872!
    const int32_t out_10k = fx.finalizeForce(10000, 0.0f, settings, clipped);
    check(!clipped, "10000 DI is smoothly compressed below kIrMax, preserving gradient");
    check(out_10k > 8500 && out_10k < 9900, "10000 DI compressed inside soft knee");

    // Gradients are preserved: out(10500) > out(10000) instead of flat-topping!
    const int32_t out_10500 = fx.finalizeForce(10500, 0.0f, settings, clipped);
    check(out_10500 > out_10k, "Gradient is preserved across peak loads (no digital flat-topping)");

    // Only extreme forces saturate at kIrMax
    const int32_t out_huge = fx.finalizeForce(20000, 0.0f, settings, clipped);
    check(clipped, "Extreme 20000 DI eventually clips");
    check(out_huge == irffb::kIrMax, "Clamped to kIrMax");
}

// -------------------------------------------------------------------------
// Step 1.2: Crash & Curb Protection Attenuation
// -------------------------------------------------------------------------
void testCrashAndCurbProtection()
{
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.crash_protection_enabled = true;
    settings.crash_long_g = 8.0f;
    settings.crash_lat_g = 6.0f;
    settings.crash_duration = 0.20f; // 200 ms hold
    settings.crash_recovery = 0.20f; // 200 ms recovery ramp
    settings.crash_reduction = 0.80f; // 80% reduction (scale = 0.20)

    settings.curb_protection_enabled = true;
    settings.curb_shock_vel = 0.50f; // 0.5 m/s threshold
    settings.curb_duration = 0.10f;
    settings.curb_recovery = 0.10f;
    settings.curb_reduction = 0.75f; // 75% reduction

    irffb::TelemetryFrame frame;
    frame.is_on_track = true;
    frame.speed = 40.0f;

    // Normal driving (no G spikes, normal shock velocities)
    frame.long_accel = 2.0f * 9.80665f; // 2G
    frame.lat_accel = 2.5f * 9.80665f;  // 2.5G
    frame.max_shock_velocity = 0.1f;
    fx.processTelemetry(frame, settings, nullptr);
    fx.stepProtection(0.00138f, settings);
    check(!fx.isCrashActive(), "Normal driving does not trigger crash protection");
    check(!fx.isCurbActive(), "Normal driving does not trigger curb protection");
    checkNear(fx.protectionScale(), 1.0, 1e-4, "Protection scale is 1.0 under normal load");

    // 1. Crash Spike Trigger (e.g. 10G longitudinal collision)
    frame.long_accel = 10.0f * 9.80665f; // 10G > 8G threshold
    fx.processTelemetry(frame, settings, nullptr);
    fx.stepProtection(0.00138f, settings);
    check(fx.isCrashActive(), "10G collision triggers crash protection");
    checkNear(fx.crashScale(), 0.20, 1e-3, "Crash attenuation holds at 1.0 - 0.80 = 0.20");
    checkNear(fx.protectionScale(), 0.20, 1e-3, "Combined protection scale drops to 0.20");

    // Hold duration: step 100 ms (still inside 200 ms hold window)
    fx.stepProtection(0.100f, settings);
    check(fx.isCrashActive(), "Still inside hold window");
    checkNear(fx.crashScale(), 0.20, 1e-3, "Crash attenuation remains at 0.20 during hold");

    // Recovery ramp: step another 150 ms (into recovery window)
    // Remaining time is 0.15s out of 0.20s recovery -> scale = 1.0 - 0.80 * (0.15/0.20) = 1.0 - 0.60 = 0.40
    fx.stepProtection(0.150f, settings);
    check(fx.isCrashActive(), "In recovery ramp");
    check(fx.crashScale() > 0.20f && fx.crashScale() < 1.0f, "Crash attenuation ramps up smoothly");

    // Complete recovery: step 200 ms
    fx.stepProtection(0.200f, settings);
    check(!fx.isCrashActive(), "Crash protection deactivates after recovery ramp");
    checkNear(fx.crashScale(), 1.0, 1e-3, "Crash scale returns to 1.0");

    // 2. Curb Strike Trigger (shock velocity = 0.8 m/s > 0.5 m/s threshold)
    frame.long_accel = 0.0f;
    frame.lat_accel = 0.0f;
    frame.has_shock_vel = true;
    frame.max_shock_velocity = 0.85f;
    fx.processTelemetry(frame, settings, nullptr);
    fx.stepProtection(0.00138f, settings);
    check(fx.isCurbActive(), "0.85 m/s shock velocity triggers curb protection");
    checkNear(fx.curbScale(), 0.25, 1e-3, "Curb attenuation holds at 1.0 - 0.75 = 0.25");
    checkNear(fx.protectionScale(), 0.25, 1e-3, "Output torque attenuated by 75%");

    // Step through curb recovery
    fx.stepProtection(0.250f, settings);
    check(!fx.isCurbActive(), "Curb protection deactivated after duration + recovery");
    checkNear(fx.protectionScale(), 1.0, 1e-3, "Full torque restored");
}

// -------------------------------------------------------------------------
// Step 1.3: Empirical Yaw-Rate Understeer & Calibration Importer
// -------------------------------------------------------------------------
void testEmpiricalYawRateUndersteer()
{
    irffb::CalibrationDatabase db;
    check(db.autoLoad(), "CalibrationDatabase autoLoad loads car_calibrations.bin");
    check(db.profileCount() >= 100, "Loaded at least 100+ car calibration profiles");

    // Look up known GT3 car
    const auto* ferrari = db.findProfile("Ferrari 296 GT3");
    check(ferrari != nullptr, "findProfile finds Ferrari 296 GT3");

    if (ferrari) {
        // Dead center yaw rate should be virtually zero
        const float yaw_center = ferrari->getExpectedYawRate(0.0f);
        checkNear(yaw_center, 0.0, 0.05, "Center expected yaw rate is near zero");

        // Turning 60 degrees should yield expected yaw rate ~ 0.35 - 0.45 deg/s per kph
        const float yaw_60 = ferrari->getExpectedYawRate(60.0f);
        const float yaw_neg60 = ferrari->getExpectedYawRate(-60.0f);
        check(yaw_60 > 0.25f && yaw_60 < 0.60f, "Expected yaw rate at 60 deg is realistic");
        checkNear(yaw_60, yaw_neg60, 0.05, "Expected yaw rate curve is symmetric");
    }

    // Fuzzy / substring lookup
    const auto* m4 = db.findProfile("bmwm4gt3");
    check(m4 != nullptr, "findProfile finds 'bmwm4gt3' via normalized name");

    // Understeer detection:
    // Speed = 20 m/s = 72 kph
    // Steer = 60 deg = 1.047 rad
    // Expected yaw rate for 60 deg is ~0.38 deg/s per kph
    // Total expected yaw rate at 72 kph is ~ 0.38 * 72 = 27.36 deg/s = 0.477 rad/s
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.understeer = 100.0f;
    settings.understeer_offset = 0.0f;
    settings.soft_limiter_enabled = false;

    irffb::TelemetryFrame frame;
    frame.speed = 20.0f; // 72 kph
    frame.v_x = 20.0f;
    frame.steer = 60.0f * irffb::mathz::kDegToRad; // 60 deg
    frame.sw_torque = 10.0f;

    // Case A: Grip is normal -> actual yaw rate matches expected (~0.48 rad/s)
    frame.yaw_rate = 0.48f;
    fx.processTelemetry(frame, settings, nullptr, ferrari);
    check(fx.lastDeltaYawRate() >= -0.05f, "Normal cornering has no understeer deviation");
    checkNear(fx.lastUndersteerEffect(), 0.0, 1e-4, "Understeer effect is zero when grip is normal");

    // Case B: Severe Understeer -> front slides, yaw rate is only 0.10 rad/s (< 0.48 rad/s)
    frame.yaw_rate = 0.10f;
    fx.processTelemetry(frame, settings, nullptr, ferrari);
    check(fx.lastDeltaYawRate() < -0.15f, "Negative delta yaw rate detected under front tire slip");
    check(fx.lastUndersteerEffect() > 0.3f, "Understeer effect activates and attenuates force");

    // Case C: Uncalibrated car fallback
    const float fallback_yaw = irffb::CalibrationDatabase::fallbackExpectedYawRate(60.0f);
    check(fallback_yaw > 0.20f && fallback_yaw < 0.60f, "Analytical fallback yields realistic yaw rate");
}

} // namespace

int main()
{
    std::printf("Running irFFB Phase 1 & DSP unit tests...\n");
    testFirCoefficients();
    testFirUpsampling();
    testSuspensionBumps();
    testSopAndUndersteer();
    testDampingAndFinalize();
    testRealtime720HzCadence();

    // Marvin's Algorithms (Phase 1)
    testSoftKneeCompressor();
    testCrashAndCurbProtection();
    testEmpiricalYawRateUndersteer();

    if (g_failures == 0) {
        std::printf("ALL DSP & MARVIN PHASE 1 TESTS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED.\n", g_failures);
    return 1;
}
