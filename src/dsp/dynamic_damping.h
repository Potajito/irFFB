#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace irffb {

/// 4-Quadrant Situational Dynamic Damping.
///
/// Ported from Marvin's AIRA DynamicDampingModule.
/// Analyzes wheel kinematics (velocity & acceleration) against aligning torque across
/// four distinct behavioral quadrants:
///
///   Quadrant 1: Accelerating with torque  -> FFB flinging wheel (hands-off/snap-back) -> Weight 1.0 (Full Damping)
///   Quadrant 2: Decelerating with torque  -> Driver catching rotating wheel            -> Weight 0.6 (Moderate Damping)
///   Quadrant 3: Accelerating against torque -> Driver turning into corner              -> Weight 0.0 (Zero Damping)
///   Quadrant 4: Decelerating against torque -> FFB already resisting steering          -> Weight 0.0 (Zero Damping)
///
/// Smooth quadrant blending across a small torque band (0.75 Nm) and attack/release
/// envelopes (10 ms attack / 150 ms release) ensures completely transparent feel.
class DynamicDamping
{
public:
    static constexpr float kDefaultStrength = 0.10f;             // Fraction of wheel force per rev/s
    static constexpr float kDefaultAccelThresholdDeg = 1000.0f;  // deg/s^2
    static constexpr float kDefaultMaxDampingTorque = 0.50f;     // Fraction of wheel force cap

    // Fixed tuning constants from MAIRA
    static constexpr float kAcceleratingWithTorqueWeight = 1.0f;
    static constexpr float kDeceleratingWithTorqueWeight = 0.6f;
    static constexpr float kAcceleratingAgainstTorqueWeight = 0.0f;
    static constexpr float kDeceleratingAgainstTorqueWeight = 0.0f;

    static constexpr float kVelocitySmoothingMs = 15.0f;
    static constexpr float kOutputSmoothingMs = 5.0f;
    static constexpr float kTorqueSmoothingMs = 20.0f;
    static constexpr float kTorqueBandNm = 0.75f;
    static constexpr float kAccelerationSmoothingMs = 30.0f;
    static constexpr float kAttackMs = 10.0f;
    static constexpr float kReleaseMs = 150.0f;

    explicit DynamicDamping(float strength = kDefaultStrength,
                           float accel_threshold_deg = kDefaultAccelThresholdDeg,
                           float max_damping_fraction = kDefaultMaxDampingTorque) noexcept;

    void reset() noexcept;

    void configure(float strength,
                   float accel_threshold_deg,
                   float max_damping_fraction) noexcept;

    void setStrength(float strength) noexcept;
    void setAccelThreshold(float accel_threshold_deg) noexcept;
    void setMaxDampingFraction(float max_fraction) noexcept;

    float strength() const noexcept { return strength_; }
    float accelThreshold() const noexcept { return accel_threshold_deg_; }
    float maxDampingFraction() const noexcept { return max_damping_fraction_; }

    /// Advances 60 Hz telemetry frame: tracks anchor lag to estimate wheel velocity
    /// and frame-to-frame acceleration without 60 Hz differentiation noise.
    void stepFrame(float steer_angle_rad, bool is_on_track, float frame_dt_s = (1.0f / 60.0f)) noexcept;

    /// Computes situational damping torque in Nm at the high-frequency tick (e.g. 720 Hz).
    /// Damping torque opposes velocity: returns a torque in Nm to add to input.
    float computeDampingTorque(float torque_nm, float max_force_nm, float tick_dt_s = (1.0f / 720.0f)) noexcept;

    // Diagnostics & telemetry accessors
    bool isValid() const noexcept { return state_valid_; }
    float velocity() const noexcept { return velocity_; }             // rad/s
    float velocityRps() const noexcept { return velocity_ / (2.0f * std::numbers::pi_v<float>); } // rev/s
    float acceleration() const noexcept { return acceleration_; }     // rad/s^2
    float smoothedTorque() const noexcept { return torque_; }         // Nm
    float situationalWeight() const noexcept { return weight_; }      // [0.0..1.0]
    float dampingOutput() const noexcept { return damping_output_; }  // Nm

private:
    static float onePoleAlpha(float time_ms, float step_s) noexcept;

    float strength_{kDefaultStrength};
    float accel_threshold_deg_{kDefaultAccelThresholdDeg};
    float accel_threshold_rad_{0.0f};
    float max_damping_fraction_{kDefaultMaxDampingTorque};

    bool state_valid_{false};
    float anchor_{0.0f};
    float velocity_{0.0f};
    float acceleration_{0.0f};
    float torque_{0.0f};
    float weight_{0.0f};
    float damping_output_{0.0f};
};

} // namespace irffb
