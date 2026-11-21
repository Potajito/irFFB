#pragma once

#include <algorithm>
#include <cmath>

namespace irffb::mathz {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kRadToDeg = 180.0f / kPi;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kMpSToKpH = 3.6f;
inline constexpr float kKpHToMpS = 1.0f / 3.6f;
inline constexpr float kOneG = 9.80665f;
inline constexpr float kOneOverG = 1.0f / kOneG;

// Clamps value to [0.0, 1.0]
[[nodiscard]] inline constexpr float saturate(float val) noexcept
{
    return std::clamp(val, 0.0f, 1.0f);
}

// Linear interpolation between a and b by factor t [0.0, 1.0]
[[nodiscard]] inline constexpr float lerp(float a, float b, float t) noexcept
{
    return a + t * (b - a);
}

// Inverse linear interpolation: returns fraction of val between start and end
[[nodiscard]] inline float inverseLerp(float start, float end, float val) noexcept
{
    const float range = end - start;
    if (std::abs(range) < 1e-7f) {
        return 0.0f;
    }
    return saturate((val - start) / range);
}

// Cubic Hermite smoothstep between start and end
[[nodiscard]] inline float smoothstep(float start, float end, float val) noexcept
{
    const float t = inverseLerp(start, end, val);
    return t * t * (3.0f - 2.0f * t);
}

// 4-point cubic Hermite (Catmull-Rom) interpolation across [v1, v2] at parameter t [0.0, 1.0]
// with boundary tangents defined by v0 and v3.
[[nodiscard]] inline constexpr float interpolateHermite(float v0, float v1, float v2, float v3, float t) noexcept
{
    const float a = 2.0f * v1;
    const float b = v2 - v0;
    const float c = 2.0f * v0 - 5.0f * v1 + 4.0f * v2 - v3;
    const float d = -v0 + 3.0f * v1 - 3.0f * v2 + v3;
    return 0.5f * (a + b * t + c * t * t + d * t * t * t);
}

// Convert audio-style compression ratio N:1 (N >= 1) to rate (1 - 1/N)
[[nodiscard]] inline constexpr float ratioToRate(float ratio) noexcept
{
    return (ratio > 1.0f) ? (1.0f - (1.0f / ratio)) : 0.0f;
}

/**
 * Continuous, sine-eased soft-knee compressor (ported from Marvin's AIRA MathZ.Compression).
 *
 * @param value      Input amplitude (scale-invariant, works with Nm, DI units, or normalized).
 * @param rate       Compression slope reduction rate [0.0, 1.0], where 0 = no compression (1:1),
 *                   and 1.0 = hard brickwall limiter (infinity:1). rate = 1 - 1/ratio.
 * @param threshold  Compression threshold (center of the knee transition).
 * @param width      Knee width. If <= 0, falls back to a hard knee.
 *
 * Properties:
 * - Region 1 (|x| <= threshold - width/2): Bit-exact pass-through (unity gain).
 * - Region 2 (threshold - width/2 < |x| < threshold + width/2): Sine-eased soft transition.
 *   Strictly C^1 continuous at both boundaries with zero derivative discontinuity.
 * - Region 3 (|x| >= threshold + width/2): Linear compression with slope (1 - rate).
 */
[[nodiscard]] inline float compression(float value, float rate, float threshold, float width) noexcept
{
    const float abs_val = std::abs(value);

    if (width <= 0.0f) {
        // Region 0: Hard-knee fallback
        const float mag = (abs_val <= threshold)
            ? abs_val
            : threshold + (abs_val - threshold) * (1.0f - rate);
        return std::copysign(mag, value);
    }

    const float half_width = 0.5f * width;

    if (abs_val <= threshold - half_width) {
        // Region 1: Pass-through (below knee start)
        return value;
    } else if (abs_val < threshold + half_width) {
        // Region 2: Soft knee (sine-eased)
        const float t = abs_val - threshold + half_width;
        const float delta = 0.5f * rate * (t - (width / kPi) * std::sin((kPi * t) / width));
        const float magnitude = abs_val - delta;
        return std::copysign(magnitude, value);
    } else {
        // Region 3: Above knee (linear compression)
        const float mag3 = threshold + (abs_val - threshold) * (1.0f - rate);
        return std::copysign(mag3, value);
    }
}

} // namespace irffb::mathz
