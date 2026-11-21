#pragma once

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <vector>
#include <string>
#include <ctime>

namespace irffb::test {

inline int g_failures = 0;

inline void check(bool cond, const char* msg)
{
    if (!cond) {
        std::fprintf(stderr, "  [FAIL] %s\n", msg);
        ++g_failures;
    } else {
        std::printf("  [PASS] %s\n", msg);
    }
}

inline void checkNear(double actual, double expected, double tol, const char* msg)
{
    const double diff = std::abs(actual - expected);
    if (diff > tol) {
        std::fprintf(stderr, "  [FAIL] %s (actual=%.6f, expected=%.6f, diff=%.6f, tol=%.6f)\n",
                     msg, actual, expected, diff, tol);
        ++g_failures;
    } else {
        std::printf("  [PASS] %s (actual=%.6f, expected=%.6f)\n", msg, actual, expected);
    }
}

inline void checkRange(double val, double min_val, double max_val, const char* msg)
{
    if (val < min_val || val > max_val) {
        std::fprintf(stderr, "  [FAIL] %s (val=%.6f, not in [%.6f, %.6f])\n",
                     msg, val, min_val, max_val);
        ++g_failures;
    } else {
        std::printf("  [PASS] %s (val=%.6f in [%.6f, %.6f])\n", msg, val, min_val, max_val);
    }
}

inline uint64_t monotonicNowNs() noexcept
{
    timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return (static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ULL) +
           static_cast<uint64_t>(ts.tv_nsec);
}

inline double percentile(std::vector<double>& sorted_data, double p)
{
    if (sorted_data.empty()) return 0.0;
    if (p <= 0.0) return sorted_data.front();
    if (p >= 1.0) return sorted_data.back();
    const double idx = p * (sorted_data.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(idx));
    const size_t hi = static_cast<size_t>(std::ceil(idx));
    const double frac = idx - lo;
    return sorted_data[lo] * (1.0 - frac) + sorted_data[hi] * frac;
}

} // namespace irffb::test
