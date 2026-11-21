#include "dsp/adaptive_smoother.h"
#include "dsp/mathz.h"

namespace irffb {

AdaptiveSmoother::AdaptiveSmoother(float sample_rate_hz,
                                   float amount,
                                   float reference_nm) noexcept
    : sample_rate_hz_(std::max(sample_rate_hz, 1.0f)),
      amount_(std::clamp(amount, 0.0f, 1.0f)),
      reference_nm_(std::max(reference_nm, 0.001f))
{
    updateParameters();
    reset();
}

void AdaptiveSmoother::reset() noexcept
{
    initialized_ = false;
    last_input_ = 0.0f;
    speed_lpf_ = 0.0f;
    y_ = 0.0f;
    current_cutoff_hz_ = floor_hz_;
}

void AdaptiveSmoother::setAmount(float amount) noexcept
{
    amount_ = std::clamp(amount, 0.0f, 1.0f);
    updateParameters();
}

void AdaptiveSmoother::setSampleRate(float sample_rate_hz) noexcept
{
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void AdaptiveSmoother::setReference(float reference_nm) noexcept
{
    reference_nm_ = std::max(reference_nm, 0.001f);
}

void AdaptiveSmoother::updateParameters() noexcept
{
    floor_hz_ = std::pow(kFloorMaxHz, 1.0f - amount_);
    derivative_alpha_ = cutoffToAlpha(kDerivativeCutoffHz, sample_rate_hz_);
}

float AdaptiveSmoother::cutoffToAlpha(float cutoff_hz, float rate_hz) noexcept
{
    // One Euro alpha form: alpha = r / (r + 1), where r = 2 * pi * fc / fs
    const float r = (2.0f * std::numbers::pi_v<float> * cutoff_hz) / rate_hz;
    return r / (r + 1.0f);
}

float AdaptiveSmoother::process(float input, float dt_s) noexcept
{
    const float effective_rate = (dt_s > 0.0f) ? (1.0f / dt_s) : sample_rate_hz_;
    const float x = input / reference_nm_;

    if (!initialized_) {
        initialized_ = true;
        last_input_ = x;
        speed_lpf_ = 0.0f;
        y_ = x;
        current_cutoff_hz_ = floor_hz_;
        return input;
    }

    const float deriv_alpha = (dt_s > 0.0f)
        ? cutoffToAlpha(kDerivativeCutoffHz, effective_rate)
        : derivative_alpha_;

    const float speed = (x - last_input_) * effective_rate;
    speed_lpf_ = mathz::lerp(speed_lpf_, speed, deriv_alpha);
    last_input_ = x;

    if (amount_ <= 0.0f) {
        y_ = x;
        current_cutoff_hz_ = kFloorMaxHz;
        return input;
    }

    current_cutoff_hz_ = std::min(floor_hz_ + kSpeedToCutoffHz * std::abs(speed_lpf_), kFloorMaxHz);
    const float alpha = cutoffToAlpha(current_cutoff_hz_, effective_rate);
    y_ = mathz::lerp(y_, x, alpha);

    return y_ * reference_nm_;
}

} // namespace irffb
