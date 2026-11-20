#pragma once

#include <array>
#include <cstddef>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace irffb {

inline constexpr size_t kDirectInterpSamples = 6;
inline constexpr size_t kDirect720Samples = kDirectInterpSamples * 2; // 12

// 6-tap low-latency FIR filter coefficients for 360 Hz Direct Filter (sum = 1.0)
inline constexpr std::array<float, kDirectInterpSamples> kFirC6 = {
    0.1295867f, 0.2311436f, 0.2582509f, 0.1923936f, 0.1156718f, 0.0729534f
};

// 12-tap low-latency FIR filter coefficients for 720 Hz Direct Filter (sum = 1.0)
inline constexpr std::array<float, kDirect720Samples> kFirC12 = {
    0.0322661f, 0.0696877f, 0.0967984f, 0.1243019f, 0.1317534f, 0.1388793f,
    0.1129315f, 0.0844297f, 0.0699100f, 0.0567884f, 0.0430215f, 0.0392321f
};

// Sums 12 aligned floats using SSE when available, or portable C++20 otherwise.
inline float sum12(const std::array<float, kDirect720Samples>& prod) noexcept
{
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
    const __m128 v0 = _mm_loadu_ps(&prod[0]);
    const __m128 v1 = _mm_loadu_ps(&prod[4]);
    const __m128 v2 = _mm_loadu_ps(&prod[8]);
    __m128 s = _mm_add_ps(_mm_add_ps(v0, v1), v2);
    // Horizontal sum of 4 floats in s
    __m128 shuf = _mm_shuffle_ps(s, s, _MM_SHUFFLE(2, 3, 0, 1));
    s = _mm_add_ps(s, shuf);
    shuf = _mm_movehl_ps(shuf, s);
    s = _mm_add_ss(s, shuf);
    return _mm_cvtss_f32(s);
#else
    float total = 0.0f;
    for (float v : prod) {
        total += v;
    }
    return total;
#endif
}

// Sums 6 floats cleanly.
inline float sum6(const std::array<float, kDirectInterpSamples>& prod) noexcept
{
    return prod[0] + prod[1] + prod[2] + prod[3] + prod[4] + prod[5];
}

} // namespace irffb
