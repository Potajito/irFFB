#include "test_helpers.h"
#include "dsp/adaptive_smoother.h"

#include <cmath>
#include <vector>

using namespace irffb;
using namespace irffb::test;

void testParameterizationAndFloorMapping()
{
    std::printf("--- Testing One Euro Cutoff Floor Mapping & Knobs ---\n");
    AdaptiveSmoother smoother(720.0f, 0.0f, 20.0f);

    // Amount 0.0 -> Floor 180 Hz, disabled/bypass
    smoother.setAmount(0.0f);
    check(!smoother.isEnabled(), "Amount 0.0 is disabled (bypass mode)");
    checkNear(smoother.floorHz(), 180.0, 1e-4, "Amount 0.0 maps to 180.0 Hz");

    // Test logarithmic floor equation: floor = 180^(1 - Amount)
    smoother.setAmount(0.25f);
    check(smoother.isEnabled(), "Amount 0.25 is enabled");
    const float floor25 = std::pow(180.0f, 0.75f);
    checkNear(smoother.floorHz(), floor25, 0.05, "Amount 0.25 maps to ~49.0 Hz");

    smoother.setAmount(0.50f);
    const float floor50 = std::pow(180.0f, 0.50f); // sqrt(180) ~ 13.416
    checkNear(smoother.floorHz(), floor50, 0.05, "Amount 0.50 maps to ~13.4 Hz");

    smoother.setAmount(0.75f);
    const float floor75 = std::pow(180.0f, 0.25f);
    checkNear(smoother.floorHz(), floor75, 0.05, "Amount 0.75 maps to ~3.66 Hz");

    smoother.setAmount(1.0f);
    checkNear(smoother.floorHz(), 1.0, 1e-4, "Amount 1.0 maps to exactly 1.0 Hz floor");

    // Pass-through at Amount 0.0 for various values
    smoother.setAmount(0.0f);
    for (float val : {0.0f, 1.25f, -15.0f, 35.8f, -42.0f}) {
        checkNear(smoother.process(val), val, 1e-5, "Amount 0.0 is bit-exact pass-through");
    }
}

void testQuietRippleAttenuation()
{
    std::printf("--- Testing Quiet State Hash & Jitter Attenuation ---\n");
    AdaptiveSmoother smoother(720.0f, 0.5f, 20.0f);

    // Constant DC 12.0 Nm with 720 Hz alternating hash (+/- 1.5 Nm)
    // Simulated road hash / sensor jitter
    const float dc_level = 12.0f;
    const float hash_amplitude = 1.5f;

    float min_out = 1e6f;
    float max_out = -1e6f;
    double sum_out = 0.0;
    const int N = 300;

    for (int i = 0; i < N; ++i) {
        const float noise = (i % 2 == 0) ? hash_amplitude : -hash_amplitude;
        const float out = smoother.process(dc_level + noise);
        if (i >= 50) { // allow settling of one-pole filter
            min_out = std::min(min_out, out);
            max_out = std::max(max_out, out);
            sum_out += out;
        }
    }

    const float residual_ripple = (max_out - min_out) * 0.5f;
    const double mean_dc = sum_out / static_cast<double>(N - 50);

    std::printf("  Quiet hash test: Input ripple +/-%.2f Nm -> Residual ripple +/-%.3f Nm\n",
                hash_amplitude, residual_ripple);
    std::printf("  Input DC=%.2f Nm -> Output Mean DC=%.4f Nm\n", dc_level, mean_dc);

    check(residual_ripple < hash_amplitude * 0.20f,
          "AdaptiveSmoother attenuates stationary 720 Hz jitter by > 80%");
    checkNear(mean_dc, dc_level, 0.05, "Mean DC level is preserved without bias drift");
    check(smoother.currentCutoffHz() < 65.0f,
          "Cutoff frequency stays controlled under 720 Hz hash");

    // Pure calm steady signal pins cutoff at floor
    smoother.reset();
    for (int i = 0; i < 50; ++i) {
        smoother.process(dc_level);
    }
    checkNear(smoother.currentCutoffHz(), smoother.floorHz(), 0.05,
              "Calm steady signal keeps cutoff pinned exactly at floor");
}

void testHighSlewTransientResponse()
{
    std::printf("--- Testing High-Slew Rate Dynamic Cutoff Opening ---\n");
    AdaptiveSmoother smoother(720.0f, 0.8f, 20.0f); // strong smoothing when quiet

    // Settle at 0 Nm
    for (int i = 0; i < 40; ++i) {
        smoother.process(0.0f);
    }
    const float quiet_cutoff = smoother.currentCutoffHz();
    checkNear(quiet_cutoff, smoother.floorHz(), 0.1, "Quiet cutoff is pinned at floor");

    // Sudden transient spike: step to 25 Nm (simulating curb or snap)
    const float step_target = 25.0f;
    const float out1 = smoother.process(step_target);
    const float transient_cutoff1 = smoother.currentCutoffHz();

    std::printf("  Transient step: quiet_cutoff=%.1f Hz -> transient_cutoff=%.1f Hz (first sample out=%.2f Nm)\n",
                quiet_cutoff, transient_cutoff1, out1);

    check(transient_cutoff1 > quiet_cutoff * 3.0f,
          "Cutoff frequency opens dramatically (> 3x) during rapid transient");
    check(out1 > 0.0f, "Filter responds on the very first sample without delay");

    // Continue high slew motion: rapid slope
    float last_cutoff = transient_cutoff1;
    for (int i = 1; i < 10; ++i) {
        const float out = smoother.process(step_target + static_cast<float>(i) * 2.0f);
        (void)out;
        last_cutoff = smoother.currentCutoffHz();
    }
    check(last_cutoff > 50.0f, "Cutoff remains wide open during sustained high slew movement");

    // Settle at constant level: cutoff drops back down to floor
    for (int i = 0; i < 300; ++i) {
        smoother.process(40.0f);
    }
    checkNear(smoother.currentCutoffHz(), smoother.floorHz(), 0.3,
              "Cutoff frequency smoothly relaxes back down to floor once signal stabilizes");
}

void testSineWaveTrackingAndPhaseLag()
{
    std::printf("--- Testing Sine Wave Tracking: Low Frequency vs High Frequency ---\n");
    // At 1.5 Hz (steering input rate), the smoother should have nearly 100% transmission and minimal lag
    AdaptiveSmoother smoother(720.0f, 0.5f, 20.0f);
    const float sample_rate = 720.0f;
    const float freq = 1.5f;
    const float amp = 15.0f;
    const size_t N = 720 * 2; // 2 seconds

    std::vector<float> input(N);
    std::vector<float> output(N);

    for (size_t i = 0; i < N; ++i) {
        const float t = static_cast<float>(i) / sample_rate;
        input[i] = amp * std::sin(2.0f * static_cast<float>(M_PI) * freq * t);
        output[i] = smoother.process(input[i]);
    }

    // Find peak amplitudes in second second
    float in_peak = 0.0f;
    float out_peak = 0.0f;
    for (size_t i = 720; i < N; ++i) {
        in_peak = std::max(in_peak, std::abs(input[i]));
        out_peak = std::max(out_peak, std::abs(output[i]));
    }

    const float gain_1_5hz = out_peak / in_peak;
    std::printf("  1.5 Hz Steering sine: input peak=%.2f, output peak=%.2f, gain=%.3f\n",
                in_peak, out_peak, gain_1_5hz);
    check(gain_1_5hz > 0.95f, "1.5 Hz body steering motion preserves > 95% amplitude");
}

void testResetAndExtremeInputs()
{
    std::printf("--- Testing Reset and Edge Cases ---\n");
    AdaptiveSmoother smoother(720.0f, 0.5f, 20.0f);

    // Prime with state
    for (int i = 0; i < 20; ++i) {
        smoother.process(static_cast<float>(i) * 5.0f);
    }
    check(smoother.currentSpeed() > 0.0f, "Speed is non-zero after prime");

    smoother.reset();
    checkNear(smoother.currentSpeed(), 0.0, 1e-6, "Reset clears speed LPF");

    // Extreme values
    const float out_neg = smoother.process(-80.0f);
    check(!std::isnan(out_neg) && !std::isinf(out_neg), "Handles large negative input safely");

    const float out_pos = smoother.process(100.0f);
    check(!std::isnan(out_pos) && !std::isinf(out_pos), "Handles large positive input safely");
}

int main()
{
    std::printf("=== Running test_one_euro (MAIRA Step 5.1 Verification) ===\n");
    testParameterizationAndFloorMapping();
    testQuietRippleAttenuation();
    testHighSlewTransientResponse();
    testSineWaveTrackingAndPhaseLag();
    testResetAndExtremeInputs();

    if (g_failures == 0) {
        std::printf(">>> ALL ONE EURO TESTS PASSED! <<<\n");
        return 0;
    }
    std::fprintf(stderr, ">>> %d ONE EURO TEST(S) FAILED! <<<\n", g_failures);
    return 1;
}
