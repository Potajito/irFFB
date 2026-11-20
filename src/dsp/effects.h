#pragma once

#include "dsp/car_profiles.h"
#include "dsp/fir_filters.h"

#include <array>
#include <cstdint>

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
    DirectFilter360,
    DirectFilter720
};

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
    float steer = 0.0f;      // rad
    float steer_max = 0.0f;  // rad
    float sw_torque = 0.0f;  // Nm
    bool is_on_track = false;

    bool has_lf_rf_st = false;
    std::array<float, kDirectInterpSamples> lf_shock_defl_st{};
    std::array<float, kDirectInterpSamples> rf_shock_defl_st{};

    bool has_cf_st = false;
    std::array<float, kDirectInterpSamples> cf_shock_defl_st{};
};

class EffectsProcessor
{
public:
    EffectsProcessor() = default;

    void reset();

    // Processes a 60 Hz telemetry tick: computes SOP, understeer, suspension bumps,
    // yaw FIR state, and steering stop proximity.
    void processTelemetry(const TelemetryFrame& frame,
                          const DspSettings& settings,
                          const UndersteerCoefs* us_coefs);

    // Computes dynamic wheel velocity damping in DI units [-10000, 10000] scale.
    // wheel_x should be normalized to 16-bit signed range [-32768, 32767].
    float computeDamping(int32_t wheel_x,
                         uint64_t timestamp_ns,
                         const DspSettings& settings);

    // Applies IR_MAX clamping, parked reduction, min_force deadzone boost,
    // adds damping, and clamps final output to [-kDiMax, kDiMax].
    int32_t finalizeForce(int32_t mag_di,
                          float damping_di,
                          const DspSettings& settings,
                          bool& out_clipped) const noexcept;

    int32_t scaleTorque(float torque_nm, const DspSettings& settings) const noexcept;

    float suspForce() const noexcept { return susp_force_; }
    const std::array<float, kDirectInterpSamples>& suspForceST() const noexcept { return susp_force_st_; }
    const std::array<float, kDirectInterpSamples>& yawForce() const noexcept { return yaw_force_; }
    bool isStopped() const noexcept { return stopped_; }
    bool isNearStops() const noexcept { return near_stops_; }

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

    // Damping state
    std::array<float, kDirectInterpSamples> vel_{};
    std::array<float, 4> fd_{};
    size_t vel_idx_ = 0;
    size_t fd_idx_ = 0;
    int32_t last_wheel_x_ = 0;
    uint64_t last_damping_ns_ = 0;
};

} // namespace irffb
