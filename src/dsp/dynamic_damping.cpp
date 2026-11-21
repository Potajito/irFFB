#include "dsp/dynamic_damping.h"
#include "dsp/mathz.h"

namespace irffb {

DynamicDamping::DynamicDamping(float strength,
                               float accel_threshold_deg,
                               float max_damping_fraction) noexcept
{
    configure(strength, accel_threshold_deg, max_damping_fraction);
    reset();
}

void DynamicDamping::reset() noexcept
{
    state_valid_ = false;
    anchor_ = 0.0f;
    velocity_ = 0.0f;
    acceleration_ = 0.0f;
    torque_ = 0.0f;
    weight_ = 0.0f;
    damping_output_ = 0.0f;
}

void DynamicDamping::configure(float strength,
                              float accel_threshold_deg,
                              float max_damping_fraction) noexcept
{
    setStrength(strength);
    setAccelThreshold(accel_threshold_deg);
    setMaxDampingFraction(max_damping_fraction);
}

void DynamicDamping::setStrength(float strength) noexcept
{
    strength_ = std::clamp(strength, 0.0f, 1.0f);
}

void DynamicDamping::setAccelThreshold(float accel_threshold_deg) noexcept
{
    accel_threshold_deg_ = std::clamp(accel_threshold_deg, 0.0f, 10000.0f);
    accel_threshold_rad_ = accel_threshold_deg_ * (std::numbers::pi_v<float> / 180.0f);
}

void DynamicDamping::setMaxDampingFraction(float max_fraction) noexcept
{
    max_damping_fraction_ = std::clamp(max_fraction, 0.0f, 1.0f);
}

float DynamicDamping::onePoleAlpha(float time_ms, float step_s) noexcept
{
    if (time_ms <= 0.0f || step_s <= 0.0f) {
        return 1.0f;
    }
    return 1.0f - std::exp(-step_s / (time_ms * 0.001f));
}

void DynamicDamping::stepFrame(float steer_angle_rad, bool is_on_track, float frame_dt_s) noexcept
{
    if (!is_on_track) {
        state_valid_ = false;
        velocity_ = 0.0f;
        acceleration_ = 0.0f;
        weight_ = 0.0f;
        damping_output_ = 0.0f;
        return;
    }

    const float dt = (frame_dt_s > 0.0f) ? frame_dt_s : (1.0f / 60.0f);

    if (!state_valid_) {
        anchor_ = steer_angle_rad;
        velocity_ = 0.0f;
        acceleration_ = 0.0f;
        weight_ = 0.0f;
        damping_output_ = 0.0f;
        state_valid_ = true;
        return;
    }

    // Anchor trails the wheel angle exponentially:
    // lag = Delta_theta * r / (1 - r), so velocity = lag * (1 - r) / (r * dt)
    const float anchor_retain = std::exp(-dt / (kVelocitySmoothingMs * 0.001f));
    const float anchor_follow = 1.0f - anchor_retain;
    const float velocity_scale = (anchor_retain > 0.0f)
        ? (anchor_follow / (anchor_retain * dt))
        : (1.0f / dt);

    anchor_ += (steer_angle_rad - anchor_) * anchor_follow;

    const float previous_velocity = velocity_;
    velocity_ = (steer_angle_rad - anchor_) * velocity_scale;

    const float frame_acceleration = (velocity_ - previous_velocity) / dt;
    const float accel_alpha = onePoleAlpha(kAccelerationSmoothingMs, dt);
    acceleration_ += (frame_acceleration - acceleration_) * accel_alpha;
}

float DynamicDamping::computeDampingTorque(float torque_nm, float max_force_nm, float tick_dt_s) noexcept
{
    if (!state_valid_ || strength_ <= 0.0f) {
        return 0.0f;
    }

    const float dt = (tick_dt_s > 0.0f) ? tick_dt_s : (1.0f / 720.0f);

    // Smooth incoming torque before situation classification
    const float torque_alpha = onePoleAlpha(kTorqueSmoothingMs, dt);
    torque_ += (torque_nm - torque_) * torque_alpha;

    const float velocity_sign = (velocity_ > 0.0f) ? 1.0f : ((velocity_ < 0.0f) ? -1.0f : 0.0f);

    // positive while the wheel is speeding up, negative while it is slowing down
    const float speeding_up = acceleration_ * velocity_sign;

    const float accelerating_factor = (accel_threshold_rad_ > 0.0f)
        ? std::clamp(speeding_up / accel_threshold_rad_, 0.0f, 1.0f)
        : ((speeding_up > 0.0f) ? 1.0f : 0.0f);

    // positive while aligning torque pushes wheel the way it is already moving
    const float alignment = torque_ * velocity_sign;

    const float with_torque_factor = (kTorqueBandNm > 0.0f)
        ? std::clamp(0.5f + alignment / (2.0f * kTorqueBandNm), 0.0f, 1.0f)
        : ((alignment > 0.0f) ? 1.0f : 0.0f);

    const float with_torque_weight = mathz::lerp(
        kDeceleratingWithTorqueWeight,
        kAcceleratingWithTorqueWeight,
        accelerating_factor
    );
    const float against_torque_weight = mathz::lerp(
        kDeceleratingAgainstTorqueWeight,
        kAcceleratingAgainstTorqueWeight,
        accelerating_factor
    );

    const float target_weight = mathz::lerp(against_torque_weight, with_torque_weight, with_torque_factor);

    // Envelope follower (fast attack, slow release)
    const float attack_alpha = onePoleAlpha(kAttackMs, dt);
    const float release_alpha = onePoleAlpha(kReleaseMs, dt);
    const float env_alpha = (target_weight > weight_) ? attack_alpha : release_alpha;

    weight_ += (target_weight - weight_) * env_alpha;

    // Convert rad/s to revolutions per second (velocity / 2*pi)
    const float rev_per_s = velocity_ / (2.0f * std::numbers::pi_v<float>);

    const float damping_fraction = std::clamp(
        rev_per_s * strength_ * weight_,
        -max_damping_fraction_,
        max_damping_fraction_
    );

    // Damping opposes velocity (hence negative sign). Scaled by max force Nm.
    const float target_damping_output = -damping_fraction * max_force_nm;

    const float output_alpha = onePoleAlpha(kOutputSmoothingMs, dt);
    damping_output_ += (target_damping_output - damping_output_) * output_alpha;

    return damping_output_;
}

} // namespace irffb
