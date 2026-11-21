#pragma once

#include "dsp/fir_filters.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace irffb {

/// SIMD-accelerated Normalized Least Mean Squares (NLMS) Adaptive Predictor Bank.
/// Ported from Marvin's AIRA PredictionModule.
///
/// Shifts 360 Hz physics FFB forward in time to counteract driver-to-wheelbase latency
/// by learning dynamic vehicle torque trajectories online at real-time speeds (< 1 us execution).
/// Features:
/// - 24 torque lags over 360 Hz history.
/// - 4 auxiliary channels x 6 frame-spaced lags (Steering Angle, Wheel Velocity, Lateral Velocity, Pitch Accel).
/// - 1 adaptive bias term.
/// - Ring buffer history with power-of-two mask.
/// - Frame anchoring: exact intra-frame lookahead + NLMS depth extrapolation.
class NlmsPredictor
{
public:
    static constexpr size_t kTapCount = 24;
    static constexpr size_t kAuxCount = 4;
    static constexpr size_t kAuxTapCount = 6;
    static constexpr size_t kFeatureCount = kTapCount + (kAuxCount * kAuxTapCount) + 1; // 49
    static constexpr size_t kPaddedFeatureCount = 64; // SIMD 64-byte alignment
    static constexpr size_t kHistorySize = 64;
    static constexpr size_t kHistoryMask = kHistorySize - 1;
    static constexpr size_t kSamplesPerFrame = kDirectInterpSamples; // 6
    static constexpr float kStepSize = 0.25f; // NLMS step size mu
    static constexpr float kEpsilon = 1e-3f;  // Normalization guard

    NlmsPredictor() noexcept;

    void reset() noexcept;

    void setHorizon(int horizon_ticks) noexcept;
    int horizon() const noexcept { return horizon_ticks_; }

    /// Ingests a new 60 Hz frame's six 360 Hz torque samples and kinematics,
    /// performs online NLMS updates for exercised extrapolation depths, and computes
    /// predictions for the frame.
    void ingestFrameAndPredict(const std::array<float, kSamplesPerFrame>& torque_frame,
                               float wheel_position,
                               float wheel_velocity,
                               float velocity_y,
                               float pitch_rate,
                               float max_force,
                               int horizon_ticks) noexcept;

    /// Evaluates the predicted torque for sub-tick sample_index [0..5] within the frame.
    float process(size_t sample_index,
                  float input_torque,
                  float current_torque,
                  const std::array<float, kSamplesPerFrame>& torque_frame,
                  float strength,
                  float limit) const noexcept;

    bool predictionsValid() const noexcept { return predictions_valid_; }
    const std::array<float, kSamplesPerFrame>& predicted() const noexcept { return predicted_; }
    float weight(size_t depth_idx, size_t feature_idx) const noexcept;

    // SIMD vectorized math helpers
    static float dotProduct(const float* a, const float* b, size_t n) noexcept;
    static float sumSquares(const float* a, size_t n) noexcept;
    static void vectorSaxpy(float* dst, const float* x, float alpha, size_t n) noexcept;

private:
    void buildFeatures(int64_t anchor, float bias) noexcept;

    alignas(64) std::array<float, kHistorySize> history_{};
    alignas(64) std::array<std::array<float, kHistorySize>, kAuxCount> aux_history_{};
    int64_t sample_count_ = 0;
    float previous_frame_pitch_rate_ = 0.0f;

    alignas(64) std::array<std::array<float, kPaddedFeatureCount>, kSamplesPerFrame> weights_{};
    alignas(64) std::array<float, kPaddedFeatureCount> features_{};
    std::array<float, kSamplesPerFrame> predicted_{};
    bool predictions_valid_ = false;
    int horizon_ticks_ = 6;
};

/// 60 Hz Sibling NLMS Predictor for Direct Filter Mode.
/// Ported from Marvin's AIRA Prediction60HzModule.
///
/// Shifts 60 Hz DirectInput FFB forward in time (default 2 frames / ~33 ms) using
/// 12 torque frame lags and 3 auxiliary kinematics channels.
class NlmsPredictor60Hz
{
public:
    static constexpr size_t kTapCount60 = 12;
    static constexpr size_t kAuxCount60 = 3;
    static constexpr size_t kAuxTapCount60 = 6;
    static constexpr size_t kFeatureCount60 = kTapCount60 + (kAuxCount60 * kAuxTapCount60) + 1; // 31
    static constexpr size_t kPaddedFeatureCount60 = 32;
    static constexpr size_t kHistorySize60 = 32;
    static constexpr size_t kHistoryMask60 = kHistorySize60 - 1;
    static constexpr float kStepSize60 = 0.25f;
    static constexpr float kEpsilon60 = 1e-3f;

    NlmsPredictor60Hz() noexcept;

    void reset() noexcept;

    void setHorizon(int horizon_frames) noexcept;
    int horizon() const noexcept { return horizon_frames_; }

    void ingestFrameAndPredict(float torque_60hz,
                               float wheel_position,
                               float wheel_velocity,
                               float velocity_y,
                               float max_force,
                               int horizon_frames,
                               float strength,
                               float limit) noexcept;

    float process(float input_torque) const noexcept;
    float heldCorrection() const noexcept { return held_correction_; }
    bool initialized() const noexcept { return initialized_; }

private:
    void buildFeatures(int64_t anchor, float bias) noexcept;

    alignas(64) std::array<float, kHistorySize60> history_{};
    alignas(64) std::array<std::array<float, kHistorySize60>, kAuxCount60> aux_history_{};
    int64_t frame_count_ = 0;

    alignas(64) std::array<float, kPaddedFeatureCount60> weights_{};
    alignas(64) std::array<float, kPaddedFeatureCount60> features_{};
    float held_correction_ = 0.0f;
    int horizon_frames_ = 2;
    bool initialized_ = false;
};

} // namespace irffb
