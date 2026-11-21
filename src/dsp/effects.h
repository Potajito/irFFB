#pragma once

#include "dsp/adaptive_smoother.h"
#include "dsp/car_profiles.h"
#include "dsp/dynamic_damping.h"
#include "dsp/fir_filters.h"
#include "dsp/mathz.h"
#include "dsp/transient_enhancer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace irffb {

inline constexpr int32_t kDiMax = 10000;
inline constexpr int32_t kIrMax = 9996;
inline constexpr int32_t kMinForceMultiplier = 100;
inline constexpr int32_t kMinMaxForce = 5;
inline constexpr int32_t kMaxMaxForce = 300;
inline constexpr float kBumpsForceMultiplier = 1.6f;
inline constexpr float kStopsMaxForceRad = 0.2618f; // 15 deg
inline constexpr float kDampingMultiplier = 800.0f;
inline constexpr float kDampingMultiplierStops = 150000.0f;
inline constexpr float kUsteerMinOffset = 0.175f;
inline constexpr float kUsteerMultiplier = 0.0075f;
inline constexpr float kShockDeflSentinel = -10000.0f;

enum class FfbMode
{
    DirectFilter360 = 0,
    DirectFilter720 = 1,
    Predictive360 = 2,
    Predictive720 = 3
};

inline constexpr bool isPredictiveMode(FfbMode mode) noexcept
{
    return mode == FfbMode::Predictive360 || mode == FfbMode::Predictive720;
}

inline constexpr bool is720HzMode(FfbMode mode) noexcept
{
    return mode == FfbMode::DirectFilter720 || mode == FfbMode::Predictive720;
}

struct DspSettings
{
    FfbMode mode = FfbMode::DirectFilter720;
    int32_t max_force = 45;          // Nm [5..300]
    int32_t min_force = 0;           // Slider [0..20] -> *100 DI units
    float bumps = 0.0f;              // Slider [0..100]
    float damping = 0.0f;            // Slider [0..100]
    float sop = 0.0f;                // Slider [0..100]
    float sop_offset = 0.0f;         // Slider [0..100] -> /572.958 rad
    float understeer = 0.0f;         // Slider [0..100]
    float understeer_offset = 0.0f;  // Slider [0..100] -> /250.0 rad
    bool use_360 = true;             // Use 360 Hz sub-ticks for bumps
    bool reduce_when_parked = true;  // Quarter force when speed <= 2 m/s

    // Step 1.1: Sine-Eased Soft-Knee Compressor (MathZ.Compression)
    bool soft_limiter_enabled = true;
    float soft_limiter_threshold = 0.85f; // Threshold fraction of kIrMax [0.5..1.0]
    float soft_limiter_knee = 0.20f;      // Knee width fraction of kIrMax [0.0..0.5]
    float soft_limiter_ratio = 4.0f;     // Compression ratio N:1 [1.0..20.0]

    // Step 1.2: Crash & Curb Protection
    bool crash_protection_enabled = true;
    float crash_long_g = 8.0f;          // Longitudinal G trigger threshold
    float crash_lat_g = 6.0f;           // Lateral G trigger threshold
    float crash_duration = 0.5f;        // Seconds to hold full attenuation
    float crash_recovery = 0.5f;        // Seconds to ramp linearly back to 1.0
    float crash_reduction = 0.80f;      // Attenuation fraction [0.0..1.0] (0.8 = 80% cut)

    bool curb_protection_enabled = true;
    float curb_shock_vel = 0.5f;        // Peak shock velocity trigger threshold (m/s)
    float curb_duration = 0.1f;         // Seconds to hold full attenuation
    float curb_recovery = 0.2f;         // Seconds to ramp linearly back to 1.0
    float curb_reduction = 0.75f;       // Attenuation fraction [0.0..1.0] (0.75 = 75% cut)

    // Phase 2: Step 2.1 Adaptive Smoother (One Euro filter)
    bool adaptive_smoother_enabled = false;
    float adaptive_smoother_amount = 0.0f; // [0.0..1.0] (0 = bypass, 1 = max smoothing)

    // Phase 2: Step 2.2 4-Quadrant Dynamic Damping
    bool dynamic_damping_enabled = false;
    float dynamic_damping_strength = 0.10f;       // [0.0..1.0] fraction of wheel force per rev/s
    float dynamic_damping_accel_thresh = 1000.0f; // deg/s^2
    float dynamic_damping_max_torque = 0.50f;     // [0.0..1.0] fraction of wheel force

    // Phase 2: Step 2.3 Transient Enhancer & Slew Control
    bool transient_enhancer_enabled = false;
    float transient_enhancer_cutoff = 7.2f; // Hz [0.1..180.0]
    float transient_enhancer_gain = 1.0f;   // [0.0..5.0]

    bool slew_compressor_enabled = false;
    float slew_compressor_threshold = 75.0f; // Nm/s [1.0..1000.0]
    float slew_compressor_knee = 30.0f;      // Nm/s [0.0..200.0]
    float slew_compressor_ratio = 3.0f;      // [1.0..20.0]
    bool slew_compressor_peak_mode = true;

    bool slew_limiter_enabled = false;
    float slew_limiter_limit = 360.0f;       // Nm/s [1.0..1500.0]

    // Phase 3: Step 3.1 & 3.2 NLMS Predictor & 360 Hz Telemetry
    bool prediction_enabled = false;
    int32_t prediction_horizon = 6;       // 360 Hz sub-ticks [0..12], default K6 (~16.7 ms)
    float prediction_strength = 1.5f;     // [0.0..3.0], default 1.5 (150%)
    float prediction_limit = 5.0f;        // Nm [0.5..30.0], default 5.0 Nm
    bool prediction_60hz = false;         // 60 Hz predictor toggle for Direct Filter mode
    int32_t prediction_60hz_horizon = 2;  // 60 Hz frames [1..4], default 2 (~33.3 ms)
    float prediction_60hz_strength = 1.0f;// default 1.0 (100%)
    float prediction_60hz_limit = 5.0f;   // default 5.0 Nm

    // Phase 4: Vehicle Calibration profile override (empty string for auto-detection)
    std::array<char, 64> car_calibration_profile{};

    std::string_view calibrationProfile() const noexcept
    {
        return std::string_view(car_calibration_profile.data(),
                                ::strnlen(car_calibration_profile.data(), car_calibration_profile.size()));
    }

    void setCalibrationProfile(std::string_view name) noexcept
    {
        car_calibration_profile.fill(0);
        const size_t len = std::min(name.size(), car_calibration_profile.size() - 1);
        std::copy_n(name.data(), len, car_calibration_profile.data());
    }

    bool isPredictive() const noexcept { return isPredictiveMode(mode); }
    bool is720Hz() const noexcept { return is720HzMode(mode); }

    float scaleFactor() const noexcept;
    int32_t minForceDi() const noexcept;
    float bumpsFactor() const noexcept;
    float sopOffsetRad() const noexcept;
    float understeerOffsetRad() const noexcept;
};

struct TelemetryFrame
{
    float speed = 0.0f;      // m/s
    float v_x = 0.0f;        // m/s
    float v_y = 0.0f;        // m/s
    float yaw_rate = 0.0f;   // rad/s
    float lat_accel = 0.0f;  // m/s^2
    float long_accel = 0.0f; // m/s^2
    float steer = 0.0f;      // rad
    float steer_max = 0.0f;  // rad
    float sw_torque = 0.0f;  // Nm
    bool is_on_track = false;

    // Phase 3: 360 Hz Steering shaft torque array (SteeringWheelTorque_ST[6])
    bool has_sw_torque_st = false;
    std::array<float, kDirectInterpSamples> sw_torque_st{};

    // Phase 3: Auxiliary kinematics for NLMS prediction
    float pitch_rate = 0.0f;     // rad/s (newest sample of PitchRate_ST or PitchRate)
    float pitch_accel = 0.0f;    // rad/s^2 (Pitch acceleration = (PitchRate - PrevPitchRate) * 60)
    float steer_vel = 0.0f;      // rad/s (Steering wheel velocity)
    float wheel_position = 0.0f; // normalized to car half-lock [-1.0..1.0]
    float wheel_velocity = 0.0f; // half-locks per second

    bool has_lf_rf_st = false;
    std::array<float, kDirectInterpSamples> lf_shock_defl_st{};
    std::array<float, kDirectInterpSamples> rf_shock_defl_st{};

    bool has_cf_st = false;
    std::array<float, kDirectInterpSamples> cf_shock_defl_st{};

    bool has_shock_vel = false;
    std::array<float, kDirectInterpSamples> lf_shock_vel_st{};
    std::array<float, kDirectInterpSamples> rf_shock_vel_st{};
    float max_shock_velocity = 0.0f; // m/s
};

class EffectsProcessor
{
public:
    EffectsProcessor() = default;

    void reset();

    // Processes a 60 Hz telemetry tick: computes SOP, understeer, suspension bumps,
    // yaw FIR state, protection triggers, and steering stop proximity.
    void processTelemetry(const TelemetryFrame& frame,
                          const DspSettings& settings,
                          const UndersteerCoefs* us_coefs,
                          const EmpiricalCalibrationProfile* empirical_profile = nullptr);

    // Advances protection timers (called at 720 Hz / 360 Hz sample cadence).
    void stepProtection(float delta_s, const DspSettings& settings) noexcept;

    // Computes dynamic wheel velocity damping in DI units [-10000, 10000] scale.
    // wheel_x should be normalized to 16-bit signed range [-32768, 32767].
    float computeDamping(int32_t wheel_x,
                         uint64_t timestamp_ns,
                         const DspSettings& settings);

    // Applies protection attenuation, transient enhancement, adaptive smoothing,
    // slew compression/limiting, soft-knee compression (MathZ.Compression),
    // IR_MAX clamping, parked reduction, min_force deadzone boost,
    // adds damping, and clamps final output to [-kDiMax, kDiMax].
    int32_t finalizeForce(int32_t mag_di,
                          float damping_di,
                          const DspSettings& settings,
                          bool& out_clipped,
                          float dt_s = 0.0f) noexcept;

    int32_t scaleTorque(float torque_nm, const DspSettings& settings) const noexcept;

    float suspForce() const noexcept { return susp_force_; }
    const std::array<float, kDirectInterpSamples>& suspForceST() const noexcept { return susp_force_st_; }
    const std::array<float, kDirectInterpSamples>& yawForce() const noexcept { return yaw_force_; }
    bool isStopped() const noexcept { return stopped_; }
    bool isNearStops() const noexcept { return near_stops_; }

    // Protection telemetry & metrics
    bool isCrashActive() const noexcept { return crash_active_; }
    bool isCurbActive() const noexcept { return curb_active_; }
    float protectionScale() const noexcept { return protection_scale_; }
    float crashScale() const noexcept { return crash_scale_; }
    float curbScale() const noexcept { return curb_scale_; }

    // Diagnostics for empirical understeer
    float lastNormalizedYawRate() const noexcept { return last_yaw_rate_norm_; }
    float lastExpectedYawRate() const noexcept { return last_expected_yaw_rate_; }
    float lastDeltaYawRate() const noexcept { return last_delta_yaw_rate_; }
    float lastUndersteerEffect() const noexcept { return last_understeer_effect_; }

    // Phase 2 module accessors
    AdaptiveSmoother& adaptiveSmoother() noexcept { return adaptive_smoother_; }
    const AdaptiveSmoother& adaptiveSmoother() const noexcept { return adaptive_smoother_; }

    DynamicDamping& dynamicDamping() noexcept { return dynamic_damping_; }
    const DynamicDamping& dynamicDamping() const noexcept { return dynamic_damping_; }

    TransientEnhancer& transientEnhancer() noexcept { return transient_enhancer_; }
    const TransientEnhancer& transientEnhancer() const noexcept { return transient_enhancer_; }

    SlewCompressor& slewCompressor() noexcept { return slew_compressor_; }
    const SlewCompressor& slewCompressor() const noexcept { return slew_compressor_; }

    SlewLimiter& slewLimiter() noexcept { return slew_limiter_; }
    const SlewLimiter& slewLimiter() const noexcept { return slew_limiter_; }

private:
    float lf_shock_defl_last_ = kShockDeflSentinel;
    float rf_shock_defl_last_ = kShockDeflSentinel;
    float cf_shock_defl_last_ = kShockDeflSentinel;

    float susp_force_ = 0.0f;
    std::array<float, kDirectInterpSamples> susp_force_st_{};
    std::array<float, kDirectInterpSamples> yaw_filter_{};
    std::array<float, kDirectInterpSamples> yaw_force_{};

    bool stopped_ = true;
    bool near_stops_ = false;
    float half_steer_max_ = 0.0f;

    // Protection state (Crash & Curb)
    float crash_timer_s_ = 0.0f;
    float crash_recovery_s_ = 0.0f;
    float crash_scale_ = 1.0f;
    bool crash_active_ = false;

    float curb_timer_s_ = 0.0f;
    float curb_recovery_s_ = 0.0f;
    float curb_scale_ = 1.0f;
    bool curb_active_ = false;

    float protection_scale_ = 1.0f;

    // Empirical understeer metrics
    float last_yaw_rate_norm_ = 0.0f;
    float last_expected_yaw_rate_ = 0.0f;
    float last_delta_yaw_rate_ = 0.0f;
    float last_understeer_effect_ = 0.0f;

    // Phase 2 DSP modules
    AdaptiveSmoother adaptive_smoother_{};
    DynamicDamping dynamic_damping_{};
    TransientEnhancer transient_enhancer_{};
    SlewCompressor slew_compressor_{};
    SlewLimiter slew_limiter_{};

    // Damping state
    float last_force_nm_ = 0.0f;
    std::array<float, kDirectInterpSamples> vel_{};
    std::array<float, 4> fd_{};
    size_t vel_idx_ = 0;
    size_t fd_idx_ = 0;
    int32_t last_wheel_x_ = 0;
    uint64_t last_damping_ns_ = 0;
};

} // namespace irffb
