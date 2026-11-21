#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace irffb {

/// Adaptive one-pole smoother (One Euro filter, Casiez et al. 2012).
///
/// Ported from Marvin's AIRA AdaptiveSmootherModule.
/// Smooths signal jitter and high-frequency hash during quiet/calm periods while
/// adapting its cutoff frequency up to 180 Hz on rapid transients to eliminate
/// phase lag.
///
/// Amount in [0.0, 1.0] maps the floor cutoff logarithmically from 180 Hz (0 = bypass)
/// down to 1 Hz (1 = maximum smoothing).
class AdaptiveSmoother
{
public:
    static constexpr float kDefaultSampleRateHz = 720.0f;
    static constexpr float kFloorMaxHz = 180.0f;
    static constexpr float kSpeedToCutoffHz = 10.0f;
    static constexpr float kDefaultReferenceNm = 20.0f;
    static constexpr float kDerivativeCutoffHz = 5.0f;

    explicit AdaptiveSmoother(float sample_rate_hz = kDefaultSampleRateHz,
                             float amount = 0.0f,
                             float reference_nm = kDefaultReferenceNm) noexcept;

    void reset() noexcept;

    void setAmount(float amount) noexcept;
    void setSampleRate(float sample_rate_hz) noexcept;
    void setReference(float reference_nm) noexcept;

    float amount() const noexcept { return amount_; }
    float sampleRate() const noexcept { return sample_rate_hz_; }
    float reference() const noexcept { return reference_nm_; }
    float floorHz() const noexcept { return floor_hz_; }
    float currentCutoffHz() const noexcept { return current_cutoff_hz_; }
    float currentSpeed() const noexcept { return speed_lpf_; }
    bool isEnabled() const noexcept { return amount_ > 0.0f; }

    /// Processes one sample. Returns the smoothed signal.
    /// If dt_s <= 0, uses the internal sample_rate_hz.
    float process(float input, float dt_s = 0.0f) noexcept;

private:
    void updateParameters() noexcept;
    static float cutoffToAlpha(float cutoff_hz, float rate_hz) noexcept;

    float sample_rate_hz_{kDefaultSampleRateHz};
    float amount_{0.0f};
    float reference_nm_{kDefaultReferenceNm};

    float floor_hz_{kFloorMaxHz};
    float derivative_alpha_{0.0f};

    bool initialized_{false};
    float last_input_{0.0f};
    float speed_lpf_{0.0f};
    float y_{0.0f};
    float current_cutoff_hz_{kFloorMaxHz};
};

} // namespace irffb
