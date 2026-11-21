#pragma once

#include "dsp/mathz.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace irffb {

/// Transient Enhancer: nonlinear high-frequency detail booster.
///
/// Ported from Marvin's AIRA TransientEnhancerModule.
/// Extracts high-frequency transient deviation from a one-pole body reference.
/// Growing or direction-flipping deviations (attacks) are scaled by Gain,
/// while shrinking deviations (decays) ride the previous output down
/// proportionally instead of ringing. Never crosses the body reference.
///
/// At Gain = 1.0, the reconstructed signal (body + detail) is bit-exact with the input.
class TransientEnhancer
{
public:
    static constexpr float kDefaultCutoffHz = 7.2f;
    static constexpr float kDefaultGain = 1.0f;
    static constexpr float kDefaultSampleRateHz = 720.0f;
    static constexpr float kEpsilonGuard = 1e-4f;

    explicit TransientEnhancer(float cutoff_hz = kDefaultCutoffHz,
                               float gain = kDefaultGain,
                               float sample_rate_hz = kDefaultSampleRateHz) noexcept;

    void reset() noexcept;

    void configure(float cutoff_hz, float gain, float sample_rate_hz = kDefaultSampleRateHz) noexcept;
    void setCutoff(float cutoff_hz) noexcept;
    void setGain(float gain) noexcept;
    void setSampleRate(float sample_rate_hz) noexcept;

    float cutoff() const noexcept { return cutoff_hz_; }
    float gain() const noexcept { return gain_; }
    float sampleRate() const noexcept { return sample_rate_hz_; }

    float lastLpf() const noexcept { return last_lpf_; }
    float lastDetail() const noexcept { return last_output_; }

    /// Processes one sample. Returns the enhanced signal (body + enhanced detail).
    float process(float input, float dt_s = 0.0f) noexcept;

    /// Processes one sample. Returns ONLY the enhanced detail deviation.
    float processDetail(float input, float dt_s = 0.0f) noexcept;

private:
    void updateParameters() noexcept;

    float cutoff_hz_{kDefaultCutoffHz};
    float gain_{kDefaultGain};
    float sample_rate_hz_{kDefaultSampleRateHz};

    float alpha_{0.0f};
    bool initialized_{false};
    float last_input_{0.0f};
    float last_lpf_{0.0f};
    float last_output_{0.0f}; // detail-only deviation
};

/// Slew-domain compressor.
///
/// Ported from Marvin's AIRA SlewCompressorModule.
/// Squeezes fast signal changes (rate of change in Nm/s) across a soft knee instead
/// of hard clamping. Excess rate is delayed so it smoothly converges back to the input.
/// In PeakMode, falling peaks ride down cleanly without slew compression.
class SlewCompressor
{
public:
    static constexpr float kDefaultThreshold = 75.0f;  // Nm/s
    static constexpr float kDefaultKnee = 30.0f;       // Nm/s
    static constexpr float kDefaultRatio = 3.0f;       // 3:1
    static constexpr float kDefaultSampleRateHz = 720.0f;

    explicit SlewCompressor(float threshold = kDefaultThreshold,
                           float knee = kDefaultKnee,
                           float ratio = kDefaultRatio,
                           bool peak_mode = true,
                           float sample_rate_hz = kDefaultSampleRateHz) noexcept;

    void reset() noexcept;

    void configure(float threshold,
                   float knee,
                   float ratio,
                   bool peak_mode = true,
                   float sample_rate_hz = kDefaultSampleRateHz) noexcept;

    void setThreshold(float threshold) noexcept;
    void setKnee(float knee) noexcept;
    void setRatio(float ratio) noexcept;
    void setPeakMode(bool peak_mode) noexcept;
    void setSampleRate(float sample_rate_hz) noexcept;

    float threshold() const noexcept { return threshold_; }
    float knee() const noexcept { return knee_; }
    float ratio() const noexcept { return ratio_; }
    bool peakMode() const noexcept { return peak_mode_; }
    float sampleRate() const noexcept { return sample_rate_hz_; }
    float currentOutput() const noexcept { return y_; }

    float process(float input, float dt_s = 0.0f) noexcept;

private:
    void updateParameters() noexcept;

    float threshold_{kDefaultThreshold};
    float knee_{kDefaultKnee};
    float ratio_{kDefaultRatio};
    bool peak_mode_{true};
    float sample_rate_hz_{kDefaultSampleRateHz};

    float rate_{0.0f};
    float per_tick_threshold_{0.0f};
    float per_tick_knee_{0.0f};

    bool initialized_{false};
    float last_input_{0.0f};
    float y_{0.0f};
};

/// True Slew Limiter.
///
/// Ported from Marvin's AIRA SlewLimiterModule.
/// Enforces an absolute maximum slope |dy/dt| <= Limit (Nm/s).
/// Signals whose rate stays under the limit pass through bit-exact with zero lag.
class SlewLimiter
{
public:
    static constexpr float kDefaultLimit = 360.0f; // Nm/s
    static constexpr float kDefaultSampleRateHz = 720.0f;

    explicit SlewLimiter(float limit = kDefaultLimit,
                         float sample_rate_hz = kDefaultSampleRateHz) noexcept;

    void reset() noexcept;

    void configure(float limit, float sample_rate_hz = kDefaultSampleRateHz) noexcept;
    void setLimit(float limit) noexcept;
    void setSampleRate(float sample_rate_hz) noexcept;

    float limit() const noexcept { return limit_; }
    float sampleRate() const noexcept { return sample_rate_hz_; }
    float currentOutput() const noexcept { return y_; }

    float process(float input, float dt_s = 0.0f) noexcept;

private:
    void updateParameters() noexcept;

    float limit_{kDefaultLimit};
    float sample_rate_hz_{kDefaultSampleRateHz};

    float per_tick_limit_{0.0f};
    bool initialized_{false};
    float y_{0.0f};
};

} // namespace irffb
