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

using namespace irffb;
using namespace irffb::mathz;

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

// -------------------------------------------------------------------------
// Phase 2: Step 2.1 One Euro Adaptive Smoother
// -------------------------------------------------------------------------
void testAdaptiveSmoother()
{
    // 1. Amount = 0.0: Bit-exact pass-through
    irffb::AdaptiveSmoother smoother(720.0f, 0.0f, 20.0f);
    check(!smoother.isEnabled(), "Amount 0.0 is disabled/bypass");
    checkNear(smoother.floorHz(), 180.0, 1e-3, "Amount 0.0 floor is 180 Hz");

    for (float v : {0.0f, 5.0f, -12.5f, 20.0f, -8.0f}) {
        const float out = smoother.process(v);
        checkNear(out, v, 1e-4, "Amount 0.0 passes input bit-exact");
    }

    // 2. Amount = 0.5: Cutoff floor ~ 13.4 Hz
    smoother.reset();
    smoother.setAmount(0.5f);
    check(smoother.isEnabled(), "Amount 0.5 is enabled");
    const float expected_floor = std::pow(180.0f, 0.5f);
    checkNear(smoother.floorHz(), expected_floor, 0.1, "Amount 0.5 floor is sqrt(180) ~ 13.4 Hz");

    // Feed calm signal with 720 Hz alternating jitter: constant 10.0 Nm + 1.0 Nm ripple
    // At 720 Hz, a ~13.4 Hz low-pass filter should attenuate the ripple by > 80%
    float min_out = 100.0f;
    float max_out = -100.0f;
    for (int i = 0; i < 200; ++i) {
        const float jitter = (i % 2 == 0) ? 1.0f : -1.0f;
        const float out = smoother.process(10.0f + jitter);
        if (i > 50) { // allow initial settling
            min_out = std::min(min_out, out);
            max_out = std::max(max_out, out);
        }
    }
    const float ripple = (max_out - min_out) * 0.5f;
    check(ripple < 0.25f, "AdaptiveSmoother attenuates high-frequency hash by >75% when quiet");
    checkNear((min_out + max_out) * 0.5f, 10.0, 0.1, "Mean DC level is preserved at 10 Nm");

    // 3. Fast transient response: cutoff adapts up to ~180 Hz on rapid movements
    smoother.reset();
    smoother.setAmount(0.8f);
    // Steady at 0
    for (int i = 0; i < 20; ++i) {
        smoother.process(0.0f);
    }
    // Step to 20 Nm
    const float step_out1 = smoother.process(20.0f);
    const float step_cutoff = smoother.currentCutoffHz();
    check(step_cutoff > smoother.floorHz() * 2.0f, "Cutoff opens dramatically during fast transient");
    check(step_out1 > 0.0f, "First step sample responds immediately");

    // 4. Reset cleans state
    smoother.reset();
    checkNear(smoother.currentSpeed(), 0.0, 1e-4, "Reset clears speed LPF");
}

// -------------------------------------------------------------------------
// Phase 2: Step 2.2 4-Quadrant Dynamic Damping
// -------------------------------------------------------------------------
void testDynamicDamping()
{
    irffb::DynamicDamping dd(0.20f, 1000.0f, 0.50f);
    checkNear(dd.strength(), 0.20, 1e-4, "Strength initialized to 0.20");
    checkNear(dd.accelThreshold(), 1000.0, 1e-2, "Acceleration threshold initialized to 1000 deg/s^2");
    checkNear(dd.maxDampingFraction(), 0.50, 1e-4, "Max damping fraction initialized to 0.50");

    // 1. Off-track returns 0 damping
    dd.stepFrame(0.5f, false);
    check(!dd.isValid(), "Off track leaves state invalid");
    checkNear(dd.computeDampingTorque(10.0f, 20.0f), 0.0, 1e-5, "Off track damping is zero");

    // 2. Initialize on track
    dd.stepFrame(0.0f, true);
    check(dd.isValid(), "First on-track frame validates state");

    // Case A: Driver turning against aligning torque (Quadrant 3: Accelerating against torque)
    // Wheel moving CCW (steer increases), torque aligns CW (negative Nm)
    // Frame step: steer goes from 0.0 to 0.1 rad in 1/60s -> vel ~ +6.0 rad/s
    dd.stepFrame(0.10f, true);
    check(dd.velocity() > 0.0f, "Wheel velocity is positive (turning CCW)");
    // Feed opposing aligning torque (-10.0 Nm) at 720 Hz
    for (int i = 0; i < 15; ++i) {
        dd.computeDampingTorque(-10.0f, 20.0f);
    }
    checkNear(dd.situationalWeight(), 0.0, 0.05,
              "Driver turning against torque has near-zero situational weight (Quadrant 3)");
    checkNear(dd.dampingOutput(), 0.0, 0.1,
              "Driver turning against torque experiences zero damping impediment");

    // Case B: Hands-off snap-back (Quadrant 1: Accelerating with torque)
    // Wheel moving CCW (velocity > 0), torque pushing CCW (+15.0 Nm > 0), acceleration > 0
    dd.reset();
    dd.stepFrame(0.0f, true);
    dd.stepFrame(0.05f, true); // initial vel ~ 3.0 rad/s
    dd.stepFrame(0.15f, true); // vel ~ 6.0 rad/s -> acceleration > 0 (speeding up)
    check(dd.velocity() > 0.0f, "Wheel velocity positive");
    check(dd.acceleration() > 0.0f, "Wheel accelerating positive");

    // Aligning torque pushing along with velocity (+15.0 Nm)
    for (int i = 0; i < 30; ++i) {
        dd.computeDampingTorque(15.0f, 20.0f);
    }
    check(dd.situationalWeight() > 0.70f,
          "Hands-off wheel flinging triggers full damping weight (Quadrant 1)");
    check(dd.dampingOutput() < 0.0f,
          "Damping torque strictly opposes wheel velocity (< 0 when vel > 0)");

    // Case C: Driver catching wheel (Quadrant 2: Decelerating with torque)
    // Wheel moving CCW (vel > 0), but slowing down (acceleration < 0), torque still +15 Nm
    dd.stepFrame(0.16f, true); // vel drops -> acceleration < 0
    for (int i = 0; i < 60; ++i) {
        dd.computeDampingTorque(15.0f, 20.0f);
    }
    check(dd.situationalWeight() > 0.35f && dd.situationalWeight() < 0.85f,
          "Catching wheel transitions toward moderate 0.60 weight (Quadrant 2)");

    // Case D: Max damping torque clamping
    // Huge wheel speed: 100 rad/s (~16 rev/s)
    dd.reset();
    dd.stepFrame(0.0f, true);
    dd.stepFrame(2.0f, true); // 120 rad/s
    for (int i = 0; i < 50; ++i) {
        dd.computeDampingTorque(10.0f, 20.0f);
    }
    // Cap is max_damping_fraction * max_force = 0.50 * 20.0 = 10.0 Nm
    check(std::abs(dd.dampingOutput()) <= 10.05f,
          "Dynamic damping torque is capped at max_damping_fraction * max_force");
}

// -------------------------------------------------------------------------
// Phase 2: Step 2.3 Transient Enhancer & Slew Control
// -------------------------------------------------------------------------
void testTransientEnhancer()
{
    // 1. Gain = 1.0: Output is bit-exact with input (body LPF + detail deviation)
    irffb::TransientEnhancer te(7.2f, 1.0f, 720.0f);
    checkNear(te.cutoff(), 7.2, 1e-4, "Cutoff initialized to 7.2 Hz");
    checkNear(te.gain(), 1.0, 1e-4, "Gain initialized to 1.0");

    for (int i = 0; i < 100; ++i) {
        const float in = std::sin(static_cast<float>(i) * 0.1f) * 10.0f;
        const float out = te.process(in);
        checkNear(out, in, 1e-4, "TransientEnhancer with Gain 1.0 reconstructs input exactly");
    }

    // 2. Gain > 1.0 (e.g. 2.0): Attack is amplified
    te.reset();
    te.setGain(2.0f);
    // Calm baseline at 5.0 Nm
    for (int i = 0; i < 50; ++i) {
        te.process(5.0f);
    }
    // Sudden attack impulse (bump/curb): rises to 15.0 Nm, then returns to 5.0 Nm
    const float attack_out = te.process(15.0f);
    check(attack_out > 15.0f, "Attack transient is amplified beyond input magnitude (> 15 Nm)");

    // Trailing pulse edge returns back to 5.0 Nm
    float prev = attack_out;
    for (int i = 1; i <= 10; ++i) {
        const float ramp_down = 15.0f - (10.0f * (static_cast<float>(i) / 10.0f)); // ramps back down to 5.0
        const float out = te.process(ramp_down);
        check(out <= prev + 1e-4, "Decay is monotonic towards body reference");
        prev = out;
    }
    // Settle at baseline (7.2 Hz cutoff converges to DC)
    for (int i = 0; i < 500; ++i) {
        prev = te.process(5.0f);
    }
    checkNear(prev, 5.0, 0.05, "Transient decay converges cleanly back to 5 Nm baseline");
}

void testSlewCompressorAndLimiter()
{
    // 1. SlewLimiter
    irffb::SlewLimiter sl(360.0f, 720.0f); // 360 Nm/s at 720 Hz = 0.50 Nm/tick
    // Initial sample
    checkNear(sl.process(0.0f), 0.0, 1e-5, "First sample initializes output");
    // Step to 10.0 Nm
    const float s1 = sl.process(10.0f);
    checkNear(s1, 0.50, 1e-4, "SlewLimiter step 1 rate capped at 0.50 Nm/tick");
    const float s2 = sl.process(10.0f);
    checkNear(s2, 1.00, 1e-4, "SlewLimiter step 2 rate capped at 1.00 Nm");

    // Converges after 20 ticks to 10.0 Nm
    for (int i = 0; i < 25; ++i) {
        sl.process(10.0f);
    }
    checkNear(sl.currentOutput(), 10.0, 1e-4, "SlewLimiter converges exactly to target");

    // 2. SlewCompressor
    irffb::SlewCompressor sc(75.0f, 30.0f, 4.0f, true, 720.0f);
    sc.process(0.0f);
    // Small delta: 0.02 Nm/tick (below 75 / 720 ~ 0.104 Nm/tick threshold)
    const float small_out = sc.process(0.02f);
    checkNear(small_out, 0.02, 1e-4, "Small delta passes under threshold bit-exact");

    // Fast step from 0.02 to 10.0 Nm
    const float big_out = sc.process(10.0f);
    check(big_out < 4.0f, "Huge rate of change is compressed significantly across soft knee");

    // Peak mode: falling from peak rides down cleanly
    sc.process(10.0f);
    sc.process(10.0f);
    const float fall_out = sc.process(5.0f);
    check(fall_out < 10.0f, "Falling peak releases immediately without slew lag");
}

// -------------------------------------------------------------------------
// Phase 2: Integrated Pipeline & Cadence Verification
// -------------------------------------------------------------------------
void testPhase2IntegratedPipeline()
{
    irffb::EffectsProcessor fx;
    irffb::DspSettings settings;
    settings.mode = irffb::FfbMode::DirectFilter720;
    settings.max_force = 20;

    // Enable ALL Phase 2 DSP features simultaneously
    settings.adaptive_smoother_enabled = true;
    settings.adaptive_smoother_amount = 0.5f;

    settings.dynamic_damping_enabled = true;
    settings.dynamic_damping_strength = 0.15f;
    settings.dynamic_damping_accel_thresh = 1000.0f;
    settings.dynamic_damping_max_torque = 0.50f;

    settings.transient_enhancer_enabled = true;
    settings.transient_enhancer_cutoff = 7.2f;
    settings.transient_enhancer_gain = 1.5f;

    settings.slew_compressor_enabled = true;
    settings.slew_compressor_threshold = 75.0f;
    settings.slew_compressor_ratio = 3.0f;

    settings.slew_limiter_enabled = true;
    settings.slew_limiter_limit = 500.0f;

    settings.soft_limiter_enabled = true;
    settings.soft_limiter_threshold = 0.85f;

    // Simulate 60 Hz telemetry update
    irffb::TelemetryFrame frame;
    frame.speed = 25.0f;
    frame.v_x = 25.0f;
    frame.steer = 0.20f;
    frame.steer_max = 8.0f;
    frame.is_on_track = true;
    fx.processTelemetry(frame, settings, nullptr);

    // Run 720 ticks (1 full second at 720 Hz)
    timespec t0{};
    timespec t1{};
    ::clock_gettime(CLOCK_MONOTONIC, &t0);

    bool any_clipped = false;
    for (int tick = 0; tick < 720; ++tick) {
        if (tick % 12 == 0) {
            frame.steer += 0.005f;
            fx.processTelemetry(frame, settings, nullptr);
        }

        const float dt_s = 1.0f / 720.0f;
        const int32_t wheel_x = static_cast<int32_t>(tick * 10);
        const float damping = fx.computeDamping(wheel_x, 1000000ULL + tick * 1388888ULL, settings);

        const int32_t raw_di = 3000 + static_cast<int32_t>(std::sin(tick * 0.05f) * 4000.0f);
        bool clipped = false;
        const int32_t out = fx.finalizeForce(raw_di, damping, settings, clipped, dt_s);

        check(out >= -irffb::kDiMax && out <= irffb::kDiMax, "Final force bounded in [-kDiMax, kDiMax]");
        if (clipped) any_clipped = true;
    }
    (void)any_clipped;

    ::clock_gettime(CLOCK_MONOTONIC, &t1);
    const uint64_t elapsed_ns = (static_cast<uint64_t>(t1.tv_sec - t0.tv_sec) * 1000000000ULL) +
                                (t1.tv_nsec - t0.tv_nsec);
    const double elapsed_us = static_cast<double>(elapsed_ns) / 1000.0;
    const double us_per_tick = elapsed_us / 720.0;

    std::printf("  Phase 2 pipeline: 720 ticks in %.1f us (%.2f us/tick, real-time limit 1380 us)\n",
                elapsed_us, us_per_tick);
    check(us_per_tick < 50.0, "Per-tick DSP pipeline execution takes < 50 us (real-time safe)");
}

void testInterpolateHermite()
{
    std::printf("Testing cubic Hermite interpolation (MathZ.InterpolateHermite)...\n");

    const float y0 = mathz::interpolateHermite(0.0f, 1.0f, 2.0f, 3.0f, 0.0f);
    const float y_mid = mathz::interpolateHermite(0.0f, 1.0f, 2.0f, 3.0f, 0.5f);
    const float y1 = mathz::interpolateHermite(0.0f, 1.0f, 2.0f, 3.0f, 1.0f);

    check(std::fabs(y0 - 1.0f) < 1e-5f, "Hermite t=0 returns v1");
    check(std::fabs(y_mid - 1.5f) < 1e-5f, "Hermite linear mid-point is exact");
    check(std::fabs(y1 - 2.0f) < 1e-5f, "Hermite t=1 returns v2");

    const float peak = mathz::interpolateHermite(0.0f, 5.0f, 5.0f, 0.0f, 0.5f);
    check(peak > 5.0f, "Hermite curve overshoots slightly for curvature preserving peak");
    check(std::fabs(peak - 5.625f) < 1e-4f, "Hermite Catmull-Rom peak value matches analytical 5.625");
}

void testNlmsVectorMath()
{
    std::printf("Testing SIMD NLMS vector operations (dotProduct, sumSquares, vectorSaxpy)...\n");

    alignas(64) std::array<float, NlmsPredictor::kPaddedFeatureCount> a{};
    alignas(64) std::array<float, NlmsPredictor::kPaddedFeatureCount> b{};
    alignas(64) std::array<float, NlmsPredictor::kPaddedFeatureCount> dst{};

    float scalar_dot = 0.0f;
    float scalar_norm = 0.0f;

    for (size_t i = 0; i < NlmsPredictor::kPaddedFeatureCount; ++i) {
        a[i] = static_cast<float>(i + 1) * 0.1f;
        b[i] = static_cast<float>(64 - i) * 0.05f;
        dst[i] = 1.0f;
        scalar_dot += a[i] * b[i];
        scalar_norm += a[i] * a[i];
    }

    const float simd_dot = NlmsPredictor::dotProduct(a.data(), b.data(), NlmsPredictor::kPaddedFeatureCount);
    const float simd_norm = NlmsPredictor::sumSquares(a.data(), NlmsPredictor::kPaddedFeatureCount);

    check(std::fabs(simd_dot - scalar_dot) < 1e-4f, "SIMD dot product matches scalar reference within 1e-4");
    check(std::fabs(simd_norm - scalar_norm) < 1e-4f, "SIMD sum-of-squares matches scalar reference within 1e-4");

    NlmsPredictor::vectorSaxpy(dst.data(), a.data(), 2.5f, NlmsPredictor::kPaddedFeatureCount);
    for (size_t i = 0; i < NlmsPredictor::kPaddedFeatureCount; ++i) {
        const float expected = 1.0f + 2.5f * a[i];
        check(std::fabs(dst[i] - expected) < 1e-4f, "vectorSaxpy matches scalar reference");
    }
}

void testNlmsPredictor360Hz()
{
    std::printf("Testing 360 Hz NLMS Predictor bank (PredictionModule)...\n");

    NlmsPredictor pred;
    check(!pred.predictionsValid(), "Predictor starts with predictions invalid (filling ring)");
    check(pred.weight(0, 0) == 1.0f, "Predictor initializes with persistence (weight 0 = 1.0)");

    std::array<float, 6> const_frame = {10.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f};
    for (int f = 0; f < 15; ++f) {
        pred.ingestFrameAndPredict(const_frame, 0.0f, 0.0f, 0.0f, 0.0f, 45.0f, 6);
    }
    check(pred.predictionsValid(), "Predictor becomes valid after filling history ring (> 66 samples)");

    for (size_t i = 0; i < 6; ++i) {
        const float out = pred.process(i, 10.0f, 10.0f, const_frame, 1.5f, 5.0f);
        check(std::fabs(out - 10.0f) < 0.1f, "Predictor output on constant input matches truth");
    }

    std::array<float, 6> ramp_frame = {10.0f, 10.5f, 11.0f, 11.5f, 12.0f, 12.5f};
    pred.ingestFrameAndPredict(ramp_frame, 0.1f, 0.05f, 0.2f, 0.01f, 45.0f, 2);
    const float ramp_out0 = pred.process(0, 10.0f, 10.0f, ramp_frame, 1.0f, 5.0f);
    check(std::fabs(ramp_out0 - 11.0f) < 1e-4f, "Exact intra-frame anchoring returns ground truth for horizon 2");

    const float clamped_out = pred.process(0, 10.0f, 10.0f, ramp_frame, 10.0f, 0.5f);
    check(clamped_out <= 10.5001f, "Correction is clamped to limit");

    pred.setHorizon(12);
    check(!pred.predictionsValid(), "Setting a new horizon resets filters and invalidates predictions");
}

void testNlmsPredictor60Hz()
{
    std::printf("Testing 60 Hz NLMS Predictor (Prediction60HzModule)...\n");

    NlmsPredictor60Hz pred60;
    check(!pred60.initialized(), "60 Hz predictor starts uninitialized");

    for (int f = 0; f < 25; ++f) {
        pred60.ingestFrameAndPredict(15.0f, 0.0f, 0.0f, 0.0f, 45.0f, 2, 1.0f, 5.0f);
    }
    check(pred60.initialized(), "60 Hz predictor becomes initialized after lookback fills (> 20 frames)");

    const float out = pred60.process(15.0f);
    check(std::fabs(out - 15.0f) < 0.2f, "60 Hz predictor matches steady torque");
}

void testDualModeEngineTelemetryUpsampling()
{
    std::printf("Testing Dual-Mode FfbEngine telemetry upsampling & Hermite interpolation...\n");

    FfbEngine engine;
    DspSettings settings;
    settings.mode = FfbMode::Predictive720;
    settings.max_force = 40;
    settings.prediction_enabled = true;
    settings.prediction_horizon = 6;
    settings.prediction_strength = 1.5f;

    TelemetryFrame frame;
    frame.is_on_track = true;
    frame.speed = 25.0f;
    frame.steer = 0.1f;
    frame.steer_max = 0.5f;
    frame.has_sw_torque_st = true;
    frame.sw_torque_st = {12.0f, 12.2f, 12.5f, 12.8f, 13.0f, 13.2f};
    frame.wheel_position = 0.2f;
    frame.wheel_velocity = 0.01f;

    std::array<int32_t, kDirect720Samples> samples720{};
    const size_t count720 = engine.upsampleTelemetryFrame(frame, settings, samples720);

    check(count720 == 12, "Predictive720 generates exactly 12 Hermite upsampled samples");
    for (size_t i = 0; i < 12; ++i) {
        check(samples720[i] > 0, "Upsampled torque samples are positive non-zero");
    }

    settings.mode = FfbMode::Predictive360;
    std::array<int32_t, kDirect720Samples> samples360{};
    const size_t count360 = engine.upsampleTelemetryFrame(frame, settings, samples360);
    check(count360 == 6, "Predictive360 generates exactly 6 direct telemetry samples");
}

void testPhase3IntegratedPlayout()
{
    std::printf("Testing Phase 3 integrated telemetry predictive playout performance...\n");

    FfbEngine engine;
    DspSettings settings;
    settings.mode = FfbMode::Predictive720;
    settings.max_force = 45;
    settings.prediction_enabled = true;
    settings.soft_limiter_enabled = true;
    settings.adaptive_smoother_enabled = true;
    settings.adaptive_smoother_amount = 0.3f;
    settings.dynamic_damping_enabled = true;
    settings.transient_enhancer_enabled = true;
    settings.slew_compressor_enabled = true;

    TelemetryFrame frame;
    frame.is_on_track = true;
    frame.speed = 30.0f;
    frame.steer = 0.15f;
    frame.steer_max = 0.55f;
    frame.has_sw_torque_st = true;

    timespec t0{}, t1{};
    ::clock_gettime(CLOCK_MONOTONIC, &t0);

    constexpr int kFrames = 100;
    for (int f = 0; f < kFrames; ++f) {
        for (size_t s = 0; s < 6; ++s) {
            frame.sw_torque_st[s] = 15.0f + std::sin(static_cast<float>(f * 6 + s) * 0.05f) * 10.0f;
        }
        std::array<int32_t, kDirect720Samples> samples{};
        const size_t n = engine.upsampleTelemetryFrame(frame, settings, samples);
        for (size_t i = 0; i < n; ++i) {
            bool clipped = false;
            engine.effects().finalizeForce(samples[i], 0.0f, settings, clipped, 1.0f / 720.0f);
        }
    }

    ::clock_gettime(CLOCK_MONOTONIC, &t1);
    const uint64_t elapsed_ns = (static_cast<uint64_t>(t1.tv_sec - t0.tv_sec) * 1000000000ULL) +
                                (t1.tv_nsec - t0.tv_nsec);
    const double elapsed_us = static_cast<double>(elapsed_ns) / 1000.0;
    const double us_per_frame = elapsed_us / static_cast<double>(kFrames);

    std::printf("  Phase 3 pipeline: %d frames (1200 720Hz ticks) in %.1f us (%.2f us/frame, budget 16666 us)\n",
                kFrames, elapsed_us, us_per_frame);
    check(us_per_frame < 100.0, "Integrated 360 Hz NLMS prediction + 720 Hz playout takes < 100 us per frame");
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

    // Marvin's Algorithms (Phase 2)
    std::printf("Running irFFB Marvin Phase 2 unit tests...\n");
    testAdaptiveSmoother();
    testDynamicDamping();
    testTransientEnhancer();
    testSlewCompressorAndLimiter();
    testPhase2IntegratedPipeline();

    // Marvin's Algorithms (Phase 3)
    std::printf("Running irFFB Marvin Phase 3 unit tests...\n");
    testInterpolateHermite();
    testNlmsVectorMath();
    testNlmsPredictor360Hz();
    testNlmsPredictor60Hz();
    testDualModeEngineTelemetryUpsampling();
    testPhase3IntegratedPlayout();

    if (g_failures == 0) {
        std::printf("ALL DSP & MARVIN PHASE 1, 2 & 3 TESTS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED.\n", g_failures);
    return 1;
}
