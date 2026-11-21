#include "dsp/nlms_predictor.h"

#include <cmath>
#include <cstring>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace irffb {

// =========================================================================
// SIMD Vector Math Utilities (Aligned 64-byte buffers)
// =========================================================================

float NlmsPredictor::dotProduct(const float* a, const float* b, size_t n) noexcept
{
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    __m128 acc0 = _mm_setzero_ps();
    __m128 acc1 = _mm_setzero_ps();

    for (size_t i = 0; i < n; i += 8) {
        const __m128 va0 = _mm_load_ps(a + i);
        const __m128 vb0 = _mm_load_ps(b + i);
        acc0 = _mm_add_ps(acc0, _mm_mul_ps(va0, vb0));

        const __m128 va1 = _mm_load_ps(a + i + 4);
        const __m128 vb1 = _mm_load_ps(b + i + 4);
        acc1 = _mm_add_ps(acc1, _mm_mul_ps(va1, vb1));
    }

    __m128 sum = _mm_add_ps(acc0, acc1);
    __m128 shuf = _mm_shuffle_ps(sum, sum, _MM_SHUFFLE(2, 3, 0, 1));
    sum = _mm_add_ps(sum, shuf);
    shuf = _mm_movehl_ps(shuf, sum);
    sum = _mm_add_ss(sum, shuf);
    return _mm_cvtss_f32(sum);
#else
    float sum = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        sum += a[i] * b[i];
    }
    return sum;
#endif
}

float NlmsPredictor::sumSquares(const float* a, size_t n) noexcept
{
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    __m128 acc0 = _mm_setzero_ps();
    __m128 acc1 = _mm_setzero_ps();

    for (size_t i = 0; i < n; i += 8) {
        const __m128 va0 = _mm_load_ps(a + i);
        acc0 = _mm_add_ps(acc0, _mm_mul_ps(va0, va0));

        const __m128 va1 = _mm_load_ps(a + i + 4);
        acc1 = _mm_add_ps(acc1, _mm_mul_ps(va1, va1));
    }

    __m128 sum = _mm_add_ps(acc0, acc1);
    __m128 shuf = _mm_shuffle_ps(sum, sum, _MM_SHUFFLE(2, 3, 0, 1));
    sum = _mm_add_ps(sum, shuf);
    shuf = _mm_movehl_ps(shuf, sum);
    sum = _mm_add_ss(sum, shuf);
    return _mm_cvtss_f32(sum);
#else
    float sum = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        sum += a[i] * a[i];
    }
    return sum;
#endif
}

void NlmsPredictor::vectorSaxpy(float* dst, const float* x, float alpha, size_t n) noexcept
{
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    const __m128 valpha = _mm_set1_ps(alpha);

    for (size_t i = 0; i < n; i += 8) {
        const __m128 vd0 = _mm_load_ps(dst + i);
        const __m128 vx0 = _mm_load_ps(x + i);
        _mm_store_ps(dst + i, _mm_add_ps(vd0, _mm_mul_ps(valpha, vx0)));

        const __m128 vd1 = _mm_load_ps(dst + i + 4);
        const __m128 vx1 = _mm_load_ps(x + i + 4);
        _mm_store_ps(dst + i + 4, _mm_add_ps(vd1, _mm_mul_ps(valpha, vx1)));
    }
#else
    for (size_t i = 0; i < n; ++i) {
        dst[i] += alpha * x[i];
    }
#endif
}

// =========================================================================
// NlmsPredictor (360 Hz)
// =========================================================================

NlmsPredictor::NlmsPredictor() noexcept
{
    reset();
}

void NlmsPredictor::reset() noexcept
{
    history_.fill(0.0f);
    for (auto& aux_ring : aux_history_) {
        aux_ring.fill(0.0f);
    }
    sample_count_ = 0;
    previous_frame_pitch_rate_ = 0.0f;
    predictions_valid_ = false;

    for (auto& w : weights_) {
        w.fill(0.0f);
        w[0] = 1.0f; // Start at persistence: predict "no change"
    }
    features_.fill(0.0f);
    predicted_.fill(0.0f);
}

void NlmsPredictor::setHorizon(int horizon_ticks) noexcept
{
    const int h = std::clamp(horizon_ticks, 0, 12);
    if (h != horizon_ticks_) {
        horizon_ticks_ = h;
        predictions_valid_ = false;
        for (auto& w : weights_) {
            w.fill(0.0f);
            w[0] = 1.0f;
        }
        predicted_.fill(0.0f);
    }
}

float NlmsPredictor::weight(size_t depth_idx, size_t feature_idx) const noexcept
{
    if (depth_idx < kSamplesPerFrame && feature_idx < kPaddedFeatureCount) {
        return weights_[depth_idx][feature_idx];
    }
    return 0.0f;
}

void NlmsPredictor::buildFeatures(int64_t anchor, float bias) noexcept
{
    for (size_t j = 0; j < kTapCount; ++j) {
        features_[j] = history_[static_cast<size_t>((anchor - static_cast<int64_t>(j)) & static_cast<int64_t>(kHistoryMask))];
    }

    size_t idx = kTapCount;
    for (size_t aux = 0; aux < kAuxCount; ++aux) {
        const auto& aux_buf = aux_history_[aux];
        for (size_t j = 0; j < kAuxTapCount; ++j) {
            const int64_t lookback = anchor - static_cast<int64_t>(j * kSamplesPerFrame);
            features_[idx++] = aux_buf[static_cast<size_t>(lookback & static_cast<int64_t>(kHistoryMask))];
        }
    }

    features_[idx] = bias; // index 48

    // Clear padding up to kPaddedFeatureCount for SIMD dotProduct / sumSquares
    for (size_t j = kFeatureCount; j < kPaddedFeatureCount; ++j) {
        features_[j] = 0.0f;
    }
}

void NlmsPredictor::ingestFrameAndPredict(const std::array<float, kSamplesPerFrame>& torque_frame,
                                         float wheel_position,
                                         float wheel_velocity,
                                         float velocity_y,
                                         float pitch_rate,
                                         float max_force,
                                         int horizon_ticks) noexcept
{
    setHorizon(horizon_ticks);
    if (horizon_ticks_ <= 0) {
        predictions_valid_ = false;
        return;
    }

    // Pitch acceleration = frame difference of pitch rate (rad/s^2)
    const float pitch_accel = (pitch_rate - previous_frame_pitch_rate_) * 60.0f;
    previous_frame_pitch_rate_ = pitch_rate;

    // Aux channels scaled to torque range (* max_force)
    const std::array<float, kAuxCount> aux_values = {
        wheel_position * max_force,
        wheel_velocity * max_force,
        velocity_y * max_force,
        pitch_accel * max_force
    };

    // Ingest the 6 raw 360 Hz samples into ring buffer
    for (size_t i = 0; i < kSamplesPerFrame; ++i) {
        const size_t slot = static_cast<size_t>(sample_count_ & static_cast<int64_t>(kHistoryMask));
        history_[slot] = torque_frame[i];
        for (size_t aux = 0; aux < kAuxCount; ++aux) {
            aux_history_[aux][slot] = aux_values[aux];
        }
        sample_count_++;
    }

    // Check lookback capacity
    if (sample_count_ < static_cast<int64_t>(horizon_ticks_ + kTapCount + (kAuxTapCount * kSamplesPerFrame))) {
        return;
    }

    const int64_t newest = sample_count_ - 1;
    const float newest_torque = history_[static_cast<size_t>(newest & static_cast<int64_t>(kHistoryMask))];
    const float bias = max_force;
    const int min_depth = std::max(1, horizon_ticks_ - (static_cast<int>(kSamplesPerFrame) - 1));

    for (int depth = min_depth; depth <= horizon_ticks_; ++depth) {
        const size_t depth_idx = static_cast<size_t>(depth - min_depth);
        float* weights = weights_[depth_idx].data();

        // NLMS update: score the prediction the filter would have made from anchor (newest - depth)
        // against the newest arrived truth sample, then step weights toward it.
        buildFeatures(newest - static_cast<int64_t>(depth), bias);
        const float dot = dotProduct(weights, features_.data(), kPaddedFeatureCount);
        const float norm = kEpsilon + sumSquares(features_.data(), kPaddedFeatureCount);
        const float scale = kStepSize * (newest_torque - dot) / norm;
        vectorSaxpy(weights, features_.data(), scale, kPaddedFeatureCount);

        // Precompute depth prediction anchored at newest known sample
        buildFeatures(newest, bias);
        const float prediction = dotProduct(weights, features_.data(), kPaddedFeatureCount);
        predicted_[depth_idx] = prediction;
    }

    predictions_valid_ = true;
}

float NlmsPredictor::process(size_t sample_index,
                             float input_torque,
                             float current_torque,
                             const std::array<float, kSamplesPerFrame>& torque_frame,
                             float strength,
                             float limit) const noexcept
{
    if (horizon_ticks_ <= 0) {
        return input_torque;
    }

    const int target_index = static_cast<int>(sample_index) + horizon_ticks_;
    float delta = 0.0f;

    if (target_index < static_cast<int>(kSamplesPerFrame)) {
        // Target sample is inside already-known frame: exact data, Strength only fades it in
        delta = (torque_frame[static_cast<size_t>(target_index)] - current_torque) * std::min(strength, 1.0f);
    } else if (predictions_valid_) {
        const int depth_idx = target_index - static_cast<int>(kSamplesPerFrame) -
                              std::max(0, horizon_ticks_ - static_cast<int>(kSamplesPerFrame));
        if (depth_idx >= 0 && depth_idx < static_cast<int>(kSamplesPerFrame)) {
            delta = (predicted_[static_cast<size_t>(depth_idx)] - current_torque) * strength;
        }
    }

    delta = std::clamp(delta, -limit, limit);
    return input_torque + delta;
}

// =========================================================================
// NlmsPredictor60Hz (60 Hz Sibling)
// =========================================================================

NlmsPredictor60Hz::NlmsPredictor60Hz() noexcept
{
    reset();
}

void NlmsPredictor60Hz::reset() noexcept
{
    history_.fill(0.0f);
    for (auto& aux_ring : aux_history_) {
        aux_ring.fill(0.0f);
    }
    frame_count_ = 0;
    weights_.fill(0.0f);
    weights_[0] = 1.0f; // Persistence: predict "no change"
    features_.fill(0.0f);
    held_correction_ = 0.0f;
    initialized_ = false;
}

void NlmsPredictor60Hz::setHorizon(int horizon_frames) noexcept
{
    const int h = std::clamp(horizon_frames, 0, 4);
    if (h != horizon_frames_) {
        horizon_frames_ = h;
        reset();
    }
}

void NlmsPredictor60Hz::buildFeatures(int64_t anchor, float bias) noexcept
{
    for (size_t j = 0; j < kTapCount60; ++j) {
        features_[j] = history_[static_cast<size_t>((anchor - static_cast<int64_t>(j)) & static_cast<int64_t>(kHistoryMask60))];
    }

    size_t idx = kTapCount60;
    for (size_t aux = 0; aux < kAuxCount60; ++aux) {
        const auto& aux_buf = aux_history_[aux];
        for (size_t j = 0; j < kAuxTapCount60; ++j) {
            features_[idx++] = aux_buf[static_cast<size_t>((anchor - static_cast<int64_t>(j)) & static_cast<int64_t>(kHistoryMask60))];
        }
    }

    features_[idx] = bias; // index 30

    for (size_t j = kFeatureCount60; j < kPaddedFeatureCount60; ++j) {
        features_[j] = 0.0f;
    }
}

void NlmsPredictor60Hz::ingestFrameAndPredict(float torque_60hz,
                                             float wheel_position,
                                             float wheel_velocity,
                                             float velocity_y,
                                             float max_force,
                                             int horizon_frames,
                                             float strength,
                                             float limit) noexcept
{
    setHorizon(horizon_frames);
    if (horizon_frames_ <= 0) {
        held_correction_ = 0.0f;
        return;
    }

    const std::array<float, kAuxCount60> aux_values = {
        wheel_position * max_force,
        wheel_velocity * max_force,
        velocity_y * max_force
    };

    const size_t slot = static_cast<size_t>(frame_count_ & static_cast<int64_t>(kHistoryMask60));
    history_[slot] = torque_60hz;
    for (size_t aux = 0; aux < kAuxCount60; ++aux) {
        aux_history_[aux][slot] = aux_values[aux];
    }
    frame_count_++;

    if (frame_count_ < static_cast<int64_t>(horizon_frames_ + kTapCount60 + kAuxTapCount60)) {
        held_correction_ = 0.0f;
        return;
    }

    const int64_t newest = frame_count_ - 1;
    const float newest_torque = history_[static_cast<size_t>(newest & static_cast<int64_t>(kHistoryMask60))];
    const float bias = max_force;

    // NLMS update: score prediction from anchor (newest - horizon_frames_) against newest sample
    buildFeatures(newest - static_cast<int64_t>(horizon_frames_), bias);
    const float dot = NlmsPredictor::dotProduct(weights_.data(), features_.data(), kPaddedFeatureCount60);
    const float norm = kEpsilon60 + NlmsPredictor::sumSquares(features_.data(), kPaddedFeatureCount60);
    const float scale = kStepSize60 * (newest_torque - dot) / norm;
    NlmsPredictor::vectorSaxpy(weights_.data(), features_.data(), scale, kPaddedFeatureCount60);

    // Predict sample horizon_frames_ ahead, anchored at newest known sample
    buildFeatures(newest, bias);
    const float prediction = NlmsPredictor::dotProduct(weights_.data(), features_.data(), kPaddedFeatureCount60);

    held_correction_ = std::clamp((prediction - newest_torque) * strength, -limit, limit);
    initialized_ = true;
}

float NlmsPredictor60Hz::process(float input_torque) const noexcept
{
    return input_torque + held_correction_;
}

} // namespace irffb
