#include "dsp/transient_enhancer.h"

namespace irffb {

// ----------------------------------------------------------------------------
// TransientEnhancer Implementation
// ----------------------------------------------------------------------------

TransientEnhancer::TransientEnhancer(float cutoff_hz,
                                     float gain,
                                     float sample_rate_hz) noexcept
{
    configure(cutoff_hz, gain, sample_rate_hz);
    reset();
}

void TransientEnhancer::reset() noexcept
{
    initialized_ = false;
    last_input_ = 0.0f;
    last_lpf_ = 0.0f;
    last_output_ = 0.0f;
}

void TransientEnhancer::configure(float cutoff_hz, float gain, float sample_rate_hz) noexcept
{
    cutoff_hz_ = std::clamp(cutoff_hz, 0.1f, 180.0f);
    gain_ = std::clamp(gain, 0.0f, 10.0f);
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void TransientEnhancer::setCutoff(float cutoff_hz) noexcept
{
    cutoff_hz_ = std::clamp(cutoff_hz, 0.1f, 180.0f);
    updateParameters();
}

void TransientEnhancer::setGain(float gain) noexcept
{
    gain_ = std::clamp(gain, 0.0f, 10.0f);
}

void TransientEnhancer::setSampleRate(float sample_rate_hz) noexcept
{
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void TransientEnhancer::updateParameters() noexcept
{
    alpha_ = 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * cutoff_hz_ / sample_rate_hz_);
}

float TransientEnhancer::processDetail(float input, float dt_s) noexcept
{
    const float alpha = (dt_s > 0.0f)
        ? (1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * cutoff_hz_ * dt_s))
        : alpha_;

    if (!initialized_) {
        initialized_ = true;
        last_input_ = input;
        last_lpf_ = input;
        last_output_ = 0.0f;
        return 0.0f;
    }

    const float lpf = mathz::lerp(last_lpf_, input, alpha);
    const float current_deviation = input - lpf;
    const float last_deviation = last_input_ - lpf;
    const float prior_deviation = last_input_ - last_lpf_;

    float output_deviation = 0.0f;

    // Fast attack or zero-crossing or singularity guard -> boost by Gain
    if (std::abs(current_deviation) > std::abs(last_deviation) ||
        (current_deviation > 0.0f) != (prior_deviation > 0.0f) ||
        std::abs(last_deviation) < kEpsilonGuard)
    {
        output_deviation = current_deviation * gain_;
    }
    else
    {
        // Decay: scale previous output (re-anchored to current body reference)
        // by deviation ratio so boosted peak rides down proportionally without ringing
        output_deviation = (current_deviation / last_deviation) * (last_output_ + last_lpf_ - lpf);
    }

    // Never cross to the other side of the body reference
    output_deviation = (current_deviation > 0.0f)
        ? std::max(output_deviation, 0.0f)
        : std::min(output_deviation, 0.0f);

    last_input_ = input;
    last_lpf_ = lpf;
    last_output_ = output_deviation;

    return output_deviation;
}

float TransientEnhancer::process(float input, float dt_s) noexcept
{
    const float detail = processDetail(input, dt_s);
    return last_lpf_ + detail;
}

// ----------------------------------------------------------------------------
// SlewCompressor Implementation
// ----------------------------------------------------------------------------

SlewCompressor::SlewCompressor(float threshold,
                               float knee,
                               float ratio,
                               bool peak_mode,
                               float sample_rate_hz) noexcept
{
    configure(threshold, knee, ratio, peak_mode, sample_rate_hz);
    reset();
}

void SlewCompressor::reset() noexcept
{
    initialized_ = false;
    last_input_ = 0.0f;
    y_ = 0.0f;
}

void SlewCompressor::configure(float threshold,
                              float knee,
                              float ratio,
                              bool peak_mode,
                              float sample_rate_hz) noexcept
{
    threshold_ = std::max(threshold, 0.0f);
    knee_ = std::max(knee, 0.0f);
    ratio_ = std::max(ratio, 1.0f);
    peak_mode_ = peak_mode;
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void SlewCompressor::setThreshold(float threshold) noexcept
{
    threshold_ = std::max(threshold, 0.0f);
    updateParameters();
}

void SlewCompressor::setKnee(float knee) noexcept
{
    knee_ = std::max(knee, 0.0f);
    updateParameters();
}

void SlewCompressor::setRatio(float ratio) noexcept
{
    ratio_ = std::max(ratio, 1.0f);
    updateParameters();
}

void SlewCompressor::setPeakMode(bool peak_mode) noexcept
{
    peak_mode_ = peak_mode;
}

void SlewCompressor::setSampleRate(float sample_rate_hz) noexcept
{
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void SlewCompressor::updateParameters() noexcept
{
    rate_ = mathz::ratioToRate(ratio_);
    per_tick_threshold_ = threshold_ / sample_rate_hz_;
    per_tick_knee_ = knee_ / sample_rate_hz_;
}

float SlewCompressor::process(float input, float dt_s) noexcept
{
    if (!initialized_) {
        initialized_ = true;
        last_input_ = input;
        y_ = input;
        return input;
    }

    const float effective_rate = (dt_s > 0.0f) ? (1.0f / dt_s) : sample_rate_hz_;
    const float per_tick_thresh = (dt_s > 0.0f) ? (threshold_ / effective_rate) : per_tick_threshold_;
    const float per_tick_k = (dt_s > 0.0f) ? (knee_ / effective_rate) : per_tick_knee_;

    if (peak_mode_ && (std::abs(input) < std::abs(last_input_)) && (last_input_ != 0.0f)) {
        // Falling peak: ride the input down proportionally (scale-invariant)
        const float target_scaled = y_ * input / last_input_;
        const float target_blended = 0.5f * target_scaled + 0.5f * input;
        y_ = (std::abs(target_blended) < std::abs(y_)) ? target_blended : target_scaled;
    } else {
        const float delta = input - y_;
        y_ += mathz::compression(delta, rate_, per_tick_thresh, per_tick_k);
    }

    last_input_ = input;
    return y_;
}

// ----------------------------------------------------------------------------
// SlewLimiter Implementation
// ----------------------------------------------------------------------------

SlewLimiter::SlewLimiter(float limit, float sample_rate_hz) noexcept
{
    configure(limit, sample_rate_hz);
    reset();
}

void SlewLimiter::reset() noexcept
{
    initialized_ = false;
    y_ = 0.0f;
}

void SlewLimiter::configure(float limit, float sample_rate_hz) noexcept
{
    limit_ = std::max(limit, 0.0f);
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void SlewLimiter::setLimit(float limit) noexcept
{
    limit_ = std::max(limit, 0.0f);
    updateParameters();
}

void SlewLimiter::setSampleRate(float sample_rate_hz) noexcept
{
    sample_rate_hz_ = std::max(sample_rate_hz, 1.0f);
    updateParameters();
}

void SlewLimiter::updateParameters() noexcept
{
    per_tick_limit_ = limit_ / sample_rate_hz_;
}

float SlewLimiter::process(float input, float dt_s) noexcept
{
    if (!initialized_) {
        initialized_ = true;
        y_ = input;
        return input;
    }

    const float per_tick_lim = (dt_s > 0.0f) ? (limit_ * dt_s) : per_tick_limit_;
    const float delta = input - y_;
    y_ += std::clamp(delta, -per_tick_lim, per_tick_lim);
    return y_;
}

} // namespace irffb
