#include "dsp/effects.h"
#include "dsp/mathz.h"

#include <algorithm>
#include <cmath>

namespace irffb {

float DspSettings::scaleFactor() const noexcept
{
    const int32_t clamped = std::clamp(max_force, kMinMaxForce, kMaxMaxForce);
    return static_cast<float>(kDiMax) / static_cast<float>(clamped);
}

int32_t DspSettings::minForceDi() const noexcept
{
    return std::clamp(min_force, 0, 20) * kMinForceMultiplier;
}

float DspSettings::bumpsFactor() const noexcept
{
    const float clamped = std::clamp(bumps, 0.0f, 100.0f);
    return clamped * clamped * kBumpsForceMultiplier;
}

float DspSettings::sopOffsetRad() const noexcept
{
    return std::clamp(sop_offset, 0.0f, 100.0f) / 572.958f;
}

float DspSettings::understeerOffsetRad() const noexcept
{
    return std::clamp(understeer_offset, 0.0f, 100.0f) / 250.0f;
}

void EffectsProcessor::reset()
{
    lf_shock_defl_last_ = kShockDeflSentinel;
    rf_shock_defl_last_ = kShockDeflSentinel;
    cf_shock_defl_last_ = kShockDeflSentinel;

    susp_force_ = 0.0f;
    susp_force_st_.fill(0.0f);
    yaw_filter_.fill(0.0f);
    yaw_force_.fill(0.0f);

    stopped_ = true;
    near_stops_ = false;
    half_steer_max_ = 0.0f;

    crash_timer_s_ = 0.0f;
    crash_recovery_s_ = 0.0f;
    crash_scale_ = 1.0f;
    crash_active_ = false;

    curb_timer_s_ = 0.0f;
    curb_recovery_s_ = 0.0f;
    curb_scale_ = 1.0f;
    curb_active_ = false;

    protection_scale_ = 1.0f;

    last_yaw_rate_norm_ = 0.0f;
    last_expected_yaw_rate_ = 0.0f;
    last_delta_yaw_rate_ = 0.0f;
    last_understeer_effect_ = 0.0f;

    adaptive_smoother_.reset();
    dynamic_damping_.reset();
    transient_enhancer_.reset();
    slew_compressor_.reset();
    slew_limiter_.reset();
    last_force_nm_ = 0.0f;

    vel_.fill(0.0f);
    fd_.fill(0.0f);
    vel_idx_ = 0;
    fd_idx_ = 0;
    last_wheel_x_ = 0;
    last_damping_ns_ = 0;
}

void EffectsProcessor::stepProtection(float delta_s, const DspSettings& settings) noexcept
{
    // 1. Crash protection attenuation
    if (crash_timer_s_ > 0.0f && settings.crash_protection_enabled) {
        crash_timer_s_ -= delta_s;
        if (crash_timer_s_ <= 0.0f) {
            crash_timer_s_ = 0.0f;
            crash_scale_ = 1.0f;
            crash_active_ = false;
        } else if (crash_recovery_s_ > 0.0f && crash_timer_s_ <= crash_recovery_s_) {
            // Linear recovery ramp back to 1.0
            crash_scale_ = 1.0f - settings.crash_reduction * (crash_timer_s_ / crash_recovery_s_);
            crash_active_ = true;
        } else {
            // Full attenuation during hold duration
            crash_scale_ = 1.0f - settings.crash_reduction;
            crash_active_ = true;
        }
    } else {
        crash_timer_s_ = 0.0f;
        crash_scale_ = 1.0f;
        crash_active_ = false;
    }

    // 2. Curb protection attenuation
    if (curb_timer_s_ > 0.0f && settings.curb_protection_enabled) {
        curb_timer_s_ -= delta_s;
        if (curb_timer_s_ <= 0.0f) {
            curb_timer_s_ = 0.0f;
            curb_scale_ = 1.0f;
            curb_active_ = false;
        } else if (curb_recovery_s_ > 0.0f && curb_timer_s_ <= curb_recovery_s_) {
            // Linear recovery ramp back to 1.0
            curb_scale_ = 1.0f - settings.curb_reduction * (curb_timer_s_ / curb_recovery_s_);
            curb_active_ = true;
        } else {
            // Full attenuation during hold duration
            curb_scale_ = 1.0f - settings.curb_reduction;
            curb_active_ = true;
        }
    } else {
        curb_timer_s_ = 0.0f;
        curb_scale_ = 1.0f;
        curb_active_ = false;
    }

    protection_scale_ = std::clamp(crash_scale_ * curb_scale_, 0.0f, 1.0f);
}

void EffectsProcessor::processTelemetry(const TelemetryFrame& frame,
                                        const DspSettings& settings,
                                        const UndersteerCoefs* us_coefs,
                                        const EmpiricalCalibrationProfile* empirical_profile)
{
    float yaw = 0.0f;

    // Step 2.2: 4-Quadrant Dynamic Damping frame kinematics tracking
    dynamic_damping_.stepFrame(frame.steer, frame.is_on_track);

    // Protection trigger checks (latched on incoming 60 Hz frame)
    if (frame.is_on_track) {
        const float long_g = std::abs(frame.long_accel) * mathz::kOneOverG;
        const float lat_g = std::abs(frame.lat_accel) * mathz::kOneOverG;

        if (settings.crash_protection_enabled && settings.crash_reduction > 0.0f &&
            (long_g >= settings.crash_long_g || lat_g >= settings.crash_lat_g)) {
            crash_timer_s_ = settings.crash_duration + settings.crash_recovery;
            crash_recovery_s_ = settings.crash_recovery;
            crash_active_ = true;
        }

        float max_shock_vel = frame.max_shock_velocity;
        if (!frame.has_shock_vel && frame.has_lf_rf_st && lf_shock_defl_last_ != kShockDeflSentinel) {
            float lf_p = lf_shock_defl_last_;
            float rf_p = rf_shock_defl_last_;
            for (size_t i = 0; i < kDirectInterpSamples; ++i) {
                const float lf_vel = std::abs(frame.lf_shock_defl_st[i] - lf_p) * 360.0f;
                const float rf_vel = std::abs(frame.rf_shock_defl_st[i] - rf_p) * 360.0f;
                max_shock_vel = std::max({max_shock_vel, lf_vel, rf_vel});
                lf_p = frame.lf_shock_defl_st[i];
                rf_p = frame.rf_shock_defl_st[i];
            }
        }

        if (settings.curb_protection_enabled && settings.curb_reduction > 0.0f &&
            settings.curb_shock_vel > 0.0f && max_shock_vel >= settings.curb_shock_vel) {
            curb_timer_s_ = settings.curb_duration + settings.curb_recovery;
            curb_recovery_s_ = settings.curb_recovery;
            curb_active_ = true;
        }
    }

    if (frame.speed > 2.0f) {
        const float bumps_factor = settings.bumpsFactor();
        const float sop_factor = std::clamp(settings.sop, 0.0f, 100.0f);
        const float sop_offset = settings.sopOffsetRad();
        const float usteer_factor = std::clamp(settings.understeer, 0.0f, 100.0f);
        const float usteer_offset = settings.understeerOffsetRad();

        if (frame.speed > 5.0f) {
            const float half_max_force = static_cast<float>(std::clamp(settings.max_force, kMinMaxForce, kMaxMaxForce) >> 1);
            float r = (frame.v_x != 0.0f) ? (frame.v_y / frame.v_x) : std::copysign(2.0f, frame.v_y);
            if (frame.v_x < 0.0f) {
                r = -r;
            }

            const float ar = std::abs(r);
            float sa = 0.0f;
            float asa = 0.0f;

            if (ar > 1.0f) {
                sa = std::copysign(0.785f, r);
                asa = 0.785f;
                yaw = std::clamp(sa * sop_factor, -half_max_force, half_max_force);
            } else {
                sa = 0.78539816339745f * r + 0.273f * r * (1.0f - ar);
                asa = std::abs(sa);
                if (asa > sop_offset) {
                    sa -= std::copysign(sop_offset, sa);
                    yaw = std::clamp(sa * (2.0f - asa) * sop_factor, -half_max_force, half_max_force);
                }
            }

            // Step 1.3: Empirical Yaw-Rate Understeer
            if (usteer_factor > 0.0f) {
                const float speed_kph = std::max(frame.speed * mathz::kMpSToKpH, 1.0f);
                const float yaw_rate_norm = (std::abs(frame.yaw_rate) * mathz::kRadToDeg) / speed_kph;
                const float steer_deg = frame.steer * mathz::kRadToDeg;

                last_yaw_rate_norm_ = yaw_rate_norm;

                if (empirical_profile != nullptr) {
                    const float expected_yaw = empirical_profile->getExpectedYawRate(steer_deg);
                    const float delta_yaw_rate = yaw_rate_norm - expected_yaw;

                    last_expected_yaw_rate_ = expected_yaw;
                    last_delta_yaw_rate_ = delta_yaw_rate;

                    // Negative deviation from expected yaw rate indicates understeer
                    if (delta_yaw_rate < 0.0f) {
                        const float abs_dev = std::abs(delta_yaw_rate);
                        const float min_thresh = 0.05f + usteer_offset * 0.1f;
                        const float max_thresh = min_thresh + 0.40f;

                        if (abs_dev > min_thresh) {
                            const float u_steer = mathz::inverseLerp(min_thresh, max_thresh, abs_dev);
                            const float speed_fade = mathz::smoothstep(1.0f, 20.0f, speed_kph);
                            const float eff = u_steer * speed_fade;
                            last_understeer_effect_ = eff;
                            yaw -= eff * usteer_factor * kUsteerMultiplier * frame.sw_torque;
                        } else {
                            last_understeer_effect_ = 0.0f;
                        }
                    } else {
                        last_understeer_effect_ = 0.0f;
                    }
                } else if (us_coefs != nullptr) {
                    // Legacy coefficient fallback
                    const float req_steer = std::abs(
                        (frame.yaw_rate * us_coefs->yaw_rate_mult) / frame.speed +
                        frame.lat_accel / us_coefs->lat_accel_div
                    );
                    const float u_steer = std::min(
                        std::abs(frame.steer) - req_steer - kUsteerMinOffset - usteer_offset,
                        1.0f
                    );
                    if (u_steer > 0.0f) {
                        last_understeer_effect_ = u_steer;
                        yaw -= u_steer * usteer_factor * kUsteerMultiplier * frame.sw_torque;
                    } else {
                        last_understeer_effect_ = 0.0f;
                    }
                } else {
                    // Kinematic bicycle model fallback for uncalibrated cars
                    const float expected_yaw = CalibrationDatabase::fallbackExpectedYawRate(steer_deg);
                    const float delta_yaw_rate = yaw_rate_norm - expected_yaw;

                    last_expected_yaw_rate_ = expected_yaw;
                    last_delta_yaw_rate_ = delta_yaw_rate;

                    if (delta_yaw_rate < 0.0f) {
                        const float abs_dev = std::abs(delta_yaw_rate);
                        const float min_thresh = 0.05f + usteer_offset * 0.1f;
                        const float max_thresh = min_thresh + 0.40f;
                        if (abs_dev > min_thresh) {
                            const float u_steer = mathz::inverseLerp(min_thresh, max_thresh, abs_dev);
                            const float speed_fade = mathz::smoothstep(1.0f, 20.0f, speed_kph);
                            const float eff = u_steer * speed_fade;
                            last_understeer_effect_ = eff;
                            yaw -= eff * usteer_factor * kUsteerMultiplier * frame.sw_torque;
                        } else {
                            last_understeer_effect_ = 0.0f;
                        }
                    } else {
                        last_understeer_effect_ = 0.0f;
                    }
                }
            }
        }

        // Suspension bumps (finite difference over 360 Hz sub-ticks)
        if (frame.has_lf_rf_st && bumps_factor != 0.0f) {
            if (lf_shock_defl_last_ != kShockDeflSentinel) {
                if (settings.mode != FfbMode::DirectFilter360 || settings.use_360) {
                    float lf_prev = lf_shock_defl_last_;
                    float rf_prev = rf_shock_defl_last_;
                    for (size_t i = 0; i < kDirectInterpSamples; ++i) {
                        const float lf_cur = frame.lf_shock_defl_st[i];
                        const float rf_cur = frame.rf_shock_defl_st[i];
                        const float delta = (lf_cur - lf_prev) - (rf_cur - rf_prev);
                        susp_force_st_[i] = delta * bumps_factor;
                        lf_prev = lf_cur;
                        rf_prev = rf_cur;
                    }
                } else {
                    const float lf_d = frame.lf_shock_defl_st[kDirectInterpSamples - 1] - lf_shock_defl_last_;
                    const float rf_d = frame.rf_shock_defl_st[kDirectInterpSamples - 1] - rf_shock_defl_last_;
                    susp_force_ = (lf_d - rf_d) * bumps_factor * 0.25f;
                }
            }
            lf_shock_defl_last_ = frame.lf_shock_defl_st[kDirectInterpSamples - 1];
            rf_shock_defl_last_ = frame.rf_shock_defl_st[kDirectInterpSamples - 1];
        } else if (frame.has_cf_st && bumps_factor != 0.0f) {
            if (cf_shock_defl_last_ != kShockDeflSentinel) {
                if (settings.mode != FfbMode::DirectFilter360 || settings.use_360) {
                    float cf_prev = cf_shock_defl_last_;
                    for (size_t i = 0; i < kDirectInterpSamples; ++i) {
                        const float cf_cur = frame.cf_shock_defl_st[i];
                        susp_force_st_[i] = (cf_cur - cf_prev) * bumps_factor;
                        cf_prev = cf_cur;
                    }
                } else {
                    const float cf_d = frame.cf_shock_defl_st[kDirectInterpSamples - 1] - cf_shock_defl_last_;
                    susp_force_ = cf_d * bumps_factor * 0.25f;
                }
            }
            cf_shock_defl_last_ = frame.cf_shock_defl_st[kDirectInterpSamples - 1];
        }

        stopped_ = false;
    } else {
        stopped_ = true;
    }

    // Smooth yaw force across the 6 sub-ticks using kFirC6
    for (size_t i = 0; i < kDirectInterpSamples; ++i) {
        yaw_filter_[i] = yaw * kFirC6[i];
        yaw_force_[i] = sum6(yaw_filter_);
    }

    half_steer_max_ = frame.steer_max * 0.5f;
    near_stops_ = (std::abs(half_steer_max_) < 8.0f &&
                   std::abs(frame.steer) > (half_steer_max_ - kStopsMaxForceRad * 2.0f));
}

float EffectsProcessor::computeDamping(int32_t wheel_x,
                                       uint64_t timestamp_ns,
                                       const DspSettings& settings)
{
    float dt_s = 1.0f / 720.0f;
    if (last_damping_ns_ != 0 && timestamp_ns > last_damping_ns_) {
        const double dt_us = static_cast<double>(timestamp_ns - last_damping_ns_) / 1000.0;
        if (dt_us > 0.0) {
            vel_[vel_idx_] = static_cast<float>(wheel_x - last_wheel_x_) / static_cast<float>(dt_us);
            dt_s = static_cast<float>(dt_us * 1e-6);
        }
    }

    last_damping_ns_ = timestamp_ns;
    last_wheel_x_ = wheel_x;

    size_t vi = vel_idx_;
    if (++vel_idx_ >= kDirectInterpSamples) {
        vel_idx_ = 0;
    }

    float filtered = vel_[vi++] * kFirC6[0];
    for (size_t i = 1; i < kDirectInterpSamples; ++i) {
        if (vi >= kDirectInterpSamples) {
            vi = 0;
        }
        filtered += vel_[vi++] * kFirC6[i];
    }
    fd_[fd_idx_] = filtered;

    if (++fd_idx_ >= 4) {
        fd_idx_ = 0;
    }

    const float d = (fd_[0] + fd_[1] + fd_[2] + fd_[3]) * 0.25f;
    const float stops_d = near_stops_ ? (d * kDampingMultiplierStops) : 0.0f;

    // Step 2.2: 4-Quadrant Dynamic Damping
    if (settings.dynamic_damping_enabled) {
        dynamic_damping_.configure(
            settings.dynamic_damping_strength,
            settings.dynamic_damping_accel_thresh,
            settings.dynamic_damping_max_torque
        );
        const float max_force_nm = static_cast<float>(settings.max_force);
        const float dyn_d_nm = dynamic_damping_.computeDampingTorque(
            last_force_nm_,
            max_force_nm,
            dt_s
        );
        const float dyn_d_di = dyn_d_nm * settings.scaleFactor();
        return dyn_d_di + stops_d;
    }

    if (near_stops_) {
        return stops_d;
    }
    return d * kDampingMultiplier * std::clamp(settings.damping, 0.0f, 100.0f);
}

int32_t EffectsProcessor::finalizeForce(int32_t mag_di,
                                        float damping_di,
                                        const DspSettings& settings,
                                        bool& out_clipped,
                                        float dt_s) noexcept
{
    out_clipped = false;
    if (dt_s <= 0.0f) {
        dt_s = (settings.mode == FfbMode::DirectFilter720) ? (1.0f / 720.0f) : (1.0f / 360.0f);
    }
    const float scale_factor = settings.scaleFactor();
    float torque_nm = (scale_factor > 0.0f) ? (static_cast<float>(mag_di) / scale_factor) : 0.0f;

    // Step 2.3: Transient Enhancer (extracts and accentuates attacks without ringing decay)
    if (settings.transient_enhancer_enabled) {
        transient_enhancer_.setCutoff(settings.transient_enhancer_cutoff);
        transient_enhancer_.setGain(settings.transient_enhancer_gain);
        torque_nm = transient_enhancer_.process(torque_nm, dt_s);
    }

    // Step 2.1: Adaptive Smoother (One Euro filter)
    if (settings.adaptive_smoother_enabled && settings.adaptive_smoother_amount > 0.0f) {
        adaptive_smoother_.setAmount(settings.adaptive_smoother_amount);
        torque_nm = adaptive_smoother_.process(torque_nm, dt_s);
    }

    // Step 2.3: Slew Compressor
    if (settings.slew_compressor_enabled) {
        slew_compressor_.configure(
            settings.slew_compressor_threshold,
            settings.slew_compressor_knee,
            settings.slew_compressor_ratio,
            settings.slew_compressor_peak_mode
        );
        torque_nm = slew_compressor_.process(torque_nm, dt_s);
    }

    // Step 2.3: Slew Limiter
    if (settings.slew_limiter_enabled) {
        slew_limiter_.setLimit(settings.slew_limiter_limit);
        torque_nm = slew_limiter_.process(torque_nm, dt_s);
    }

    last_force_nm_ = torque_nm;
    mag_di = static_cast<int32_t>(std::round(torque_nm * scale_factor));

    // Step 1.2: Apply crash & curb protection attenuation
    if (protection_scale_ < 1.0f) {
        mag_di = static_cast<int32_t>(std::round(static_cast<float>(mag_di) * protection_scale_));
    }

    // Step 1.1: Continuous Soft-Knee Compressor (MathZ.Compression)
    if (settings.soft_limiter_enabled) {
        const float threshold = settings.soft_limiter_threshold * static_cast<float>(kIrMax);
        const float width = settings.soft_limiter_knee * static_cast<float>(kIrMax);
        const float rate = mathz::ratioToRate(settings.soft_limiter_ratio);
        const float compressed = mathz::compression(static_cast<float>(mag_di), rate, threshold, width);
        mag_di = static_cast<int32_t>(std::round(compressed));
    }

    // Hard ceiling clamping / clipping flag detection
    if (mag_di <= -kIrMax) {
        mag_di = -kIrMax;
        out_clipped = true;
    } else if (mag_di >= kIrMax) {
        mag_di = kIrMax;
        out_clipped = true;
    }

    const int32_t min_force = settings.minForceDi();
    if (stopped_ && settings.reduce_when_parked) {
        mag_di /= 4;
    } else if (min_force > 0) {
        if (mag_di > 0 && mag_di < min_force) {
            mag_di = min_force;
        } else if (mag_di < 0 && mag_di > -min_force) {
            mag_di = -min_force;
        }
    }

    const int32_t total = mag_di + static_cast<int32_t>(damping_di);
    return std::clamp(total, -kDiMax, kDiMax);
}

int32_t EffectsProcessor::scaleTorque(float torque_nm, const DspSettings& settings) const noexcept
{
    return static_cast<int32_t>(torque_nm * settings.scaleFactor());
}

} // namespace irffb
