#include "dsp/effects.h"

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

    vel_.fill(0.0f);
    fd_.fill(0.0f);
    vel_idx_ = 0;
    fd_idx_ = 0;
    last_wheel_x_ = 0;
    last_damping_ns_ = 0;
}

void EffectsProcessor::processTelemetry(const TelemetryFrame& frame,
                                        const DspSettings& settings,
                                        const UndersteerCoefs* us_coefs)
{
    float yaw = 0.0f;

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

            if (us_coefs != nullptr && usteer_factor > 0.0f) {
                const float req_steer = std::abs(
                    (frame.yaw_rate * us_coefs->yaw_rate_mult) / frame.speed +
                    frame.lat_accel / us_coefs->lat_accel_div
                );
                const float u_steer = std::min(
                    std::abs(frame.steer) - req_steer - kUsteerMinOffset - usteer_offset,
                    1.0f
                );
                if (u_steer > 0.0f) {
                    yaw -= u_steer * usteer_factor * kUsteerMultiplier * frame.sw_torque;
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
    if (settings.damping == 0.0f && !near_stops_) {
        last_damping_ns_ = timestamp_ns;
        last_wheel_x_ = wheel_x;
        return 0.0f;
    }

    if (last_damping_ns_ != 0 && timestamp_ns > last_damping_ns_) {
        const double dt_us = static_cast<double>(timestamp_ns - last_damping_ns_) / 1000.0;
        if (dt_us > 0.0) {
            vel_[vel_idx_] = static_cast<float>(wheel_x - last_wheel_x_) / static_cast<float>(dt_us);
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

    float d = (fd_[0] + fd_[1] + fd_[2] + fd_[3]) * 0.25f;
    if (near_stops_) {
        d *= kDampingMultiplierStops;
    } else {
        d *= kDampingMultiplier * std::clamp(settings.damping, 0.0f, 100.0f);
    }
    return d;
}

int32_t EffectsProcessor::finalizeForce(int32_t mag_di,
                                        float damping_di,
                                        const DspSettings& settings,
                                        bool& out_clipped) const noexcept
{
    out_clipped = false;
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
