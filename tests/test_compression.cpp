#include "test_helpers.h"
#include "dsp/mathz.h"
#include "dsp/effects.h"

#include <cmath>
#include <vector>

using namespace irffb;
using namespace irffb::mathz;
using namespace irffb::test;

void testBasicPassThroughAndSymmetry()
{
    std::printf("--- Testing Compression Basic Pass-Through & Symmetry ---\n");
    const float threshold = 8500.0f;
    const float knee_width = 2000.0f;
    const float ratio = 4.0f;
    const float rate = ratioToRate(ratio); // 0.75

    // Zero
    checkNear(compression(0.0f, rate, threshold, knee_width), 0.0, 1e-6, "compression(0) is 0");

    // Pass-through below knee start (threshold - width/2 = 7500)
    for (float v : {100.0f, 1000.0f, 3500.0f, 5000.0f, 7499.0f, 7500.0f}) {
        checkNear(compression(v, rate, threshold, knee_width), v, 1e-5, "Pass-through region below knee");
        // Symmetry
        checkNear(compression(-v, rate, threshold, knee_width), -v, 1e-5, "Symmetric negative pass-through");
    }

    // Inside knee symmetry
    for (float v : {7600.0f, 8000.0f, 8500.0f, 9000.0f, 9400.0f}) {
        const float pos = compression(v, rate, threshold, knee_width);
        const float neg = compression(-v, rate, threshold, knee_width);
        checkNear(pos, -neg, 1e-4, "Inside knee symmetry: f(-x) == -f(x)");
        check(pos < v, "Inside knee value is compressed below identity");
    }

    // Above knee symmetry
    for (float v : {9600.0f, 12000.0f, 20000.0f}) {
        const float pos = compression(v, rate, threshold, knee_width);
        const float neg = compression(-v, rate, threshold, knee_width);
        checkNear(pos, -neg, 1e-4, "Above knee symmetry: f(-x) == -f(x)");
    }
}

void testContinuityAndSmoothness()
{
    std::printf("--- Testing Compression C1 Smoothness & Derivatives ---\n");
    const float threshold = 8500.0f;
    const float width = 2000.0f;
    const float ratio = 4.0f;
    const float rate = ratioToRate(ratio); // 0.75
    const float knee_start = threshold - width * 0.5f; // 7500
    const float knee_end = threshold + width * 0.5f;   // 9500

    // 1. Value continuity at knee_start
    const float val_left_start = compression(knee_start - 0.01f, rate, threshold, width);
    const float val_at_start   = compression(knee_start, rate, threshold, width);
    const float val_right_start = compression(knee_start + 0.01f, rate, threshold, width);
    checkNear(val_left_start, val_at_start, 0.02, "Value continuous across knee start (left)");
    checkNear(val_right_start, val_at_start, 0.02, "Value continuous across knee start (right)");

    // Numerical derivative at knee start (must be 1.0)
    const float h = 0.5f;
    const float d_start_left = (compression(knee_start, rate, threshold, width) -
                                compression(knee_start - h, rate, threshold, width)) / h;
    const float d_start_right = (compression(knee_start + h, rate, threshold, width) -
                                 compression(knee_start, rate, threshold, width)) / h;
    checkNear(d_start_left, 1.0, 1e-3, "First derivative left of knee start is 1.0 (unity gain)");
    checkNear(d_start_right, 1.0, 0.02, "First derivative right of knee start converges to 1.0 (C1 continuity)");

    // 2. Value continuity at knee_end
    const float val_left_end = compression(knee_end - 0.01f, rate, threshold, width);
    const float val_at_end   = compression(knee_end, rate, threshold, width);
    const float val_right_end = compression(knee_end + 0.01f, rate, threshold, width);
    checkNear(val_left_end, val_at_end, 0.02, "Value continuous across knee end (left)");
    checkNear(val_right_end, val_at_end, 0.02, "Value continuous across knee end (right)");

    // Numerical derivative at knee end (must match 1 - rate = 0.25)
    const float expected_slope = 1.0f - rate; // 0.25
    const float d_end_left = (compression(knee_end, rate, threshold, width) -
                              compression(knee_end - h, rate, threshold, width)) / h;
    const float d_end_right = (compression(knee_end + h, rate, threshold, width) -
                               compression(knee_end, rate, threshold, width)) / h;
    checkNear(d_end_left, expected_slope, 0.02, "First derivative left of knee end converges to 1/ratio");
    checkNear(d_end_right, expected_slope, 1e-4, "First derivative right of knee end is exactly 1/ratio (C1 continuity)");

    // 3. Strict Monotonicity: slope must be strictly positive everywhere
    for (float x = 0.0f; x <= 20000.0f; x += 10.0f) {
        const float y1 = compression(x, rate, threshold, width);
        const float y2 = compression(x + 10.0f, rate, threshold, width);
        check(y2 > y1, "Compression is strictly monotonically increasing (no flat-topping/inversion)");
    }
}

void testHardKneeFallbackAndRatios()
{
    std::printf("--- Testing Hard Knee Fallback & Ratios ---\n");
    const float threshold = 8000.0f;

    // Hard knee with ratio 2:1 (rate = 0.5)
    const float rate2 = ratioToRate(2.0f);
    checkNear(rate2, 0.5, 1e-5, "Ratio 2:1 gives rate 0.5");
    checkNear(compression(7000.0f, rate2, threshold, 0.0f), 7000.0, 1e-5, "Hard knee passes < threshold");
    checkNear(compression(10000.0f, rate2, threshold, 0.0f), 8000.0f + 2000.0f * 0.5f, 1e-4, "Hard knee compresses > threshold");

    // Negative width should also fall back safely to hard knee
    checkNear(compression(10000.0f, rate2, threshold, -500.0f), 9000.0, 1e-4, "Negative width falls back to hard knee");

    // Ratio 1:1 (rate = 0.0) -> pass-through everywhere
    checkNear(compression(15000.0f, 0.0f, threshold, 2000.0f), 15000.0, 1e-4, "Ratio 1:1 passes through entirely");

    // Infinity ratio (rate = 1.0) -> ceiling above knee
    const float inf_above = compression(15000.0f, 1.0f, threshold, 2000.0f);
    checkNear(inf_above, threshold, 0.1, "Infinite ratio clamps above knee at threshold level");
}

void testHarmonicDistortionComparison()
{
    std::printf("--- Testing Harmonic Distortion: Soft Knee vs Hard Brickwall ---\n");
    // Generate a 10 Hz sine wave sampled at 720 Hz (N = 720 samples for 1 second)
    const size_t N = 720;
    const float freq = 10.0f;
    const float sample_rate = 720.0f;
    const float threshold = 8000.0f;
    const float knee_width = 3000.0f;
    const float amplitude = 12000.0f; // 150% of threshold -> substantial clipping/compression

    std::vector<float> input(N);
    std::vector<float> hard_clipped(N);
    std::vector<float> soft_compressed(N);

    const float rate = ratioToRate(4.0f);

    for (size_t i = 0; i < N; ++i) {
        const float t = static_cast<float>(i) / sample_rate;
        const float s = amplitude * std::sin(2.0f * static_cast<float>(M_PI) * freq * t);
        input[i] = s;

        // Hard brickwall clipping at threshold
        if (s > threshold) hard_clipped[i] = threshold;
        else if (s < -threshold) hard_clipped[i] = -threshold;
        else hard_clipped[i] = s;

        // Sine-eased soft knee compression
        soft_compressed[i] = compression(s, rate, threshold, knee_width);
    }

    // Compute harmonic powers using single-bin Fourier transform at harmonics:
    // f_k = k * freq for k = 1, 3, 5, 7, 9
    auto compute_harmonic_amp = [&](const std::vector<float>& sig, int harmonic) -> double {
        double real = 0.0;
        double imag = 0.0;
        const double target_freq = freq * harmonic;
        for (size_t i = 0; i < N; ++i) {
            const double t = static_cast<double>(i) / sample_rate;
            const double angle = 2.0 * M_PI * target_freq * t;
            real += sig[i] * std::cos(angle);
            imag -= sig[i] * std::sin(angle);
        }
        return (2.0 / static_cast<double>(N)) * std::sqrt(real * real + imag * imag);
    };

    const double hard_fund = compute_harmonic_amp(hard_clipped, 1);
    const double hard_h3   = compute_harmonic_amp(hard_clipped, 3);
    const double hard_h5   = compute_harmonic_amp(hard_clipped, 5);
    const double hard_h7   = compute_harmonic_amp(hard_clipped, 7);
    const double hard_thd  = std::sqrt(hard_h3 * hard_h3 + hard_h5 * hard_h5 + hard_h7 * hard_h7) / hard_fund;

    const double soft_fund = compute_harmonic_amp(soft_compressed, 1);
    const double soft_h3   = compute_harmonic_amp(soft_compressed, 3);
    const double soft_h5   = compute_harmonic_amp(soft_compressed, 5);
    const double soft_h7   = compute_harmonic_amp(soft_compressed, 7);
    const double soft_thd  = std::sqrt(soft_h3 * soft_h3 + soft_h5 * soft_h5 + soft_h7 * soft_h7) / soft_fund;

    std::printf("  Harmonic distortion comparison (10 Hz sine @ 12000 peak vs 8000 threshold):\n");
    std::printf("    Hard Clipping:   Fund=%.1f, H3=%.1f, H5=%.1f, H7=%.1f | THD=%.2f%%\n",
                hard_fund, hard_h3, hard_h5, hard_h7, hard_thd * 100.0);
    std::printf("    Soft Knee (4:1): Fund=%.1f, H3=%.1f, H5=%.1f, H7=%.1f | THD=%.2f%%\n",
                soft_fund, soft_h3, soft_h5, soft_h7, soft_thd * 100.0);

    check(soft_thd < hard_thd * 0.70, "Soft-knee compression achieves >30% reduction in THD compared to hard clipping");
    check(soft_h3 < hard_h3, "Soft knee substantially reduces harsh 3rd harmonic");
    check(soft_h5 < hard_h5, "Soft knee substantially reduces harsh 5th harmonic");
}

void testEffectsProcessorFinalizeForceIntegration()
{
    std::printf("--- Testing Finalize Force Soft Limiting vs Legacy Clamping ---\n");
    EffectsProcessor fx;
    DspSettings settings;

    // 1. Soft Limiter Enabled
    settings.soft_limiter_enabled = true;
    settings.soft_limiter_threshold = 0.80f; // 8000 DI threshold
    settings.soft_limiter_knee = 0.20f;      // 2000 DI knee width
    settings.soft_limiter_ratio = 4.0f;
    settings.reduce_when_parked = false;

    bool clipped = false;
    const int32_t out_10000 = fx.finalizeForce(10000, 0.0f, settings, clipped);
    check(!clipped, "10000 DI does not latch clip flag under soft limiter");
    checkRange(out_10000, 8400, 9600, "10000 DI compressed smoothly below kIrMax");

    // Gradient preservation: 10500 > 10000 > 9500
    const int32_t out_9500  = fx.finalizeForce(9500, 0.0f, settings, clipped);
    const int32_t out_10500 = fx.finalizeForce(10500, 0.0f, settings, clipped);
    check(out_10500 > out_10000 && out_10000 > out_9500,
          "Peak cornering gradient is strictly preserved (no deadzone flat-topping)");

    // 2. Soft Limiter Disabled (legacy brickwall clamping at 9996)
    settings.soft_limiter_enabled = false;
    clipped = false;
    const int32_t out_legacy_10000 = fx.finalizeForce(10000, 0.0f, settings, clipped);
    check(clipped, "Legacy clamping flags clipping at 10000 DI");
    check(out_legacy_10000 == kIrMax, "Legacy clamping flat-tops at exactly kIrMax (9996)");

    clipped = false;
    const int32_t out_legacy_10500 = fx.finalizeForce(10500, 0.0f, settings, clipped);
    check(out_legacy_10500 == out_legacy_10000, "Legacy clamping creates flat-top (10500 == 10000 == 9996)");
}

int main()
{
    std::printf("=== Running test_compression (MAIRA Step 5.1 Verification) ===\n");
    testBasicPassThroughAndSymmetry();
    testContinuityAndSmoothness();
    testHardKneeFallbackAndRatios();
    testHarmonicDistortionComparison();
    testEffectsProcessorFinalizeForceIntegration();

    if (g_failures == 0) {
        std::printf(">>> ALL COMPRESSION TESTS PASSED! <<<\n");
        return 0;
    }
    std::fprintf(stderr, ">>> %d COMPRESSION TEST(S) FAILED! <<<\n", g_failures);
    return 1;
}
