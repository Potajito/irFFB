#include "test_helpers.h"
#include "dsp/nlms_predictor.h"

#include <cmath>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>

using namespace irffb;
using namespace irffb::test;

void testVectorMathSIMD()
{
    std::printf("--- Testing SIMD Vector Math Helpers vs Double-Precision Scalar ---\n");

    alignas(64) std::array<float, NlmsPredictor::kPaddedFeatureCount> a{};
    alignas(64) std::array<float, NlmsPredictor::kPaddedFeatureCount> b{};
    alignas(64) std::array<float, NlmsPredictor::kPaddedFeatureCount> dst{};

    double scalar_dot = 0.0;
    double scalar_norm = 0.0;

    for (size_t i = 0; i < NlmsPredictor::kPaddedFeatureCount; ++i) {
        a[i] = static_cast<float>(i + 1) * 0.125f - 2.0f;
        b[i] = static_cast<float>(64 - i) * 0.0625f + 1.5f;
        dst[i] = 3.0f;
        scalar_dot += static_cast<double>(a[i]) * static_cast<double>(b[i]);
        scalar_norm += static_cast<double>(a[i]) * static_cast<double>(a[i]);
    }

    const float simd_dot = NlmsPredictor::dotProduct(a.data(), b.data(), NlmsPredictor::kPaddedFeatureCount);
    const float simd_norm = NlmsPredictor::sumSquares(a.data(), NlmsPredictor::kPaddedFeatureCount);

    checkNear(simd_dot, scalar_dot, 1e-3, "SIMD dotProduct matches double precision reference");
    checkNear(simd_norm, scalar_norm, 1e-3, "SIMD sumSquares matches double precision reference");

    NlmsPredictor::vectorSaxpy(dst.data(), a.data(), 1.75f, NlmsPredictor::kPaddedFeatureCount);
    for (size_t i = 0; i < NlmsPredictor::kPaddedFeatureCount; ++i) {
        const float expected = 3.0f + 1.75f * a[i];
        checkNear(dst[i], expected, 1e-4, "SIMD vectorSaxpy matches expected output");
    }
}

void testSyntheticWaveformsConvergence()
{
    std::printf("--- Testing Synthetic Multi-Tone Sinusoid Prediction ---\n");

    NlmsPredictor pred;
    pred.setHorizon(6); // 16.7 ms lead horizon

    // Multi-tone signal: 1.0 Hz + 2.5 Hz sampled at 360 Hz
    // 60 Hz frames with 6 samples each
    const float sample_rate = 360.0f;
    const size_t total_frames = 200; // ~3.33 seconds
    const float max_force = 25.0f;

    std::vector<float> ground_truth;
    ground_truth.reserve(total_frames * 6);
    for (size_t f = 0; f < total_frames; ++f) {
        for (size_t s = 0; s < 6; ++s) {
            const float t = static_cast<float>(f * 6 + s) / sample_rate;
            const float val = 10.0f * std::sin(2.0f * static_cast<float>(M_PI) * 1.0f * t) +
                               4.0f * std::sin(2.0f * static_cast<float>(M_PI) * 2.5f * t);
            ground_truth.push_back(val);
        }
    }

    double mse_persist = 0.0;
    double mse_pred = 0.0;
    size_t evaluated_samples = 0;

    for (size_t f = 0; f < total_frames - 2; ++f) {
        std::array<float, 6> frame{};
        for (size_t s = 0; s < 6; ++s) {
            frame[s] = ground_truth[f * 6 + s];
        }

        const float angle = frame[5] * 0.05f;
        const float vel   = (frame[5] - frame[4]) * sample_rate;
        const float vy    = frame[5] * 0.01f;
        const float pitch_acc = 0.0f;

        pred.ingestFrameAndPredict(frame, angle, vel, vy, pitch_acc, max_force, 6);

        // After initial convergence (> 50 frames = 300 samples)
        if (f > 50 && pred.predictionsValid()) {
            for (size_t s = 0; s < 6; ++s) {
                const float out = pred.process(s, frame[s], frame[5], frame, 1.5f, 5.0f);
                const size_t target_idx = f * 6 + s + 6; // horizon 6 ticks ahead
                if (target_idx < ground_truth.size()) {
                    const float future_truth = ground_truth[target_idx];
                    const float err_persist  = frame[s] - future_truth;
                    const float err_pred     = out - future_truth;
                    mse_persist += err_persist * err_persist;
                    mse_pred    += err_pred * err_pred;
                    ++evaluated_samples;
                }
            }
        }
    }

    const double rmse_persist = std::sqrt(mse_persist / static_cast<double>(evaluated_samples));
    const double rmse_pred    = std::sqrt(mse_pred / static_cast<double>(evaluated_samples));
    const double ratio        = rmse_pred / rmse_persist;

    std::printf("  Synthetic multi-tone: RMSE persist=%.3f, RMSE pred=%.3f, Ratio=%.3f\n",
                rmse_persist, rmse_pred, ratio);

    check(ratio < 0.95, "NLMS Predictor beats persistence on synthetic sinusoidal waveforms (ratio < 0.95)");
}

void testIntraFrameAnchoringAndClamping()
{
    std::printf("--- Testing Intra-Frame Anchoring & Strength/Limit Knobs ---\n");
    NlmsPredictor pred;

    // Frame with distinct step ramp: [10, 11, 12, 13, 14, 15]
    std::array<float, 6> frame = {10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f};

    // Horizon = 2 ticks ahead
    pred.ingestFrameAndPredict(frame, 0.1f, 0.05f, 0.0f, 0.0f, 30.0f, 2);

    // Intra-frame sub-ticks:
    // Sub-tick 0 target is 0 + 2 = 2 -> ground truth in frame is frame[2] = 12.0
    const float out0 = pred.process(0, frame[0], frame[0], frame, 1.0f, 5.0f);
    checkNear(out0, 12.0, 1e-4, "Sub-tick 0 (horizon 2) reads exact intra-frame sample 2 (12.0 Nm)");

    // Sub-tick 2 target is 2 + 2 = 4 -> ground truth in frame is frame[4] = 14.0
    const float out2 = pred.process(2, frame[2], frame[2], frame, 1.0f, 5.0f);
    checkNear(out2, 14.0, 1e-4, "Sub-tick 2 (horizon 2) reads exact intra-frame sample 4 (14.0 Nm)");

    // Test Correction Limit Clamping:
    // With extreme strength 10.0 and tight limit 0.75 Nm
    const float clamped_out = pred.process(0, frame[0], frame[0], frame, 10.0f, 0.75f);
    const float correction = clamped_out - frame[0];
    check(std::abs(correction) <= 0.7501f, "Predictor correction is strictly bounded by prediction_limit (0.75 Nm)");
}

void testRecordedTelemetryReplay()
{
    std::printf("--- Testing Real Recorded iRacing Telemetry Convergence ---\n");

    const char* csv_paths[] = {
        "tests/data/iracing_f4_excerpt.csv",
        "/var/mnt/crucial/irFFB/tests/data/iracing_f4_excerpt.csv",
        "/var/mnt/crucial/MarvinsAIRARefactored/InnoSetup/Recordings/iRacing - FIA F4 @ Watkins Glen - Boot (116s).csv"
    };

    std::ifstream file;
    for (const char* path : csv_paths) {
        file.open(path);
        if (file.is_open()) {
            std::printf("  Loaded recording from: %s\n", path);
            break;
        }
    }

    if (!file.is_open()) {
        std::fprintf(stderr, "  [WARN] Recording file not found. Skipping recorded telemetry test.\n");
        return;
    }

    std::string line;
    // Skip line 1 (Title), line 2 (Car/Track), line 3 (Headers)
    std::getline(file, line);
    std::getline(file, line);
    std::getline(file, line);

    struct Sample {
        float torque_60;
        float torque_360;
        float angle;
        float velocity;
        float vy;
        float pitch_rate;
    };

    std::vector<Sample> samples;
    samples.reserve(2000);

    while (std::getline(file, line) && samples.size() < 1200) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string token;
        int col = 0;
        Sample s{};
        bool valid = true;

        while (std::getline(ss, token, ',')) {
            try {
                if (col == 0) s.torque_60 = std::stof(token);
                else if (col == 1) s.torque_360 = std::stof(token);
                else if (col == 17) s.vy = std::stof(token);
                else if (col == 18) s.angle = std::stof(token);
                else if (col == 20) s.velocity = std::stof(token);
                else if (col == 29) s.pitch_rate = std::stof(token);
            } catch (...) {
                valid = false;
                break;
            }
            ++col;
        }
        if (valid && col >= 30) {
            samples.push_back(s);
        }
    }

    check(samples.size() >= 300, "Successfully parsed at least 300 real 360 Hz telemetry samples");
    std::printf("  Parsed %zu real telemetry samples from iRacing recording\n", samples.size());

    NlmsPredictor pred;
    pred.setHorizon(6);

    const size_t total_frames = samples.size() / 6;
    float prev_pitch_rate = 0.0f;
    double sum_error_sq = 0.0;
    size_t count = 0;

    for (size_t f = 0; f < total_frames; ++f) {
        std::array<float, 6> st_torque{};
        for (size_t s = 0; s < 6; ++s) {
            st_torque[s] = samples[f * 6 + s].torque_360;
        }

        const auto& last_s = samples[f * 6 + 5];
        const float pitch_acc = (last_s.pitch_rate - prev_pitch_rate) * 60.0f;
        prev_pitch_rate = last_s.pitch_rate;

        pred.ingestFrameAndPredict(st_torque, last_s.angle, last_s.velocity, last_s.vy,
                                  pitch_acc, 30.0f, 6);

        if (f > 20 && pred.predictionsValid()) {
            for (size_t s = 0; s < 6; ++s) {
                const float out = pred.process(s, st_torque[s], st_torque[5], st_torque, 1.5f, 5.0f);
                check(!std::isnan(out) && !std::isinf(out), "Real telemetry prediction is finite");
                const float diff = out - st_torque[s];
                sum_error_sq += diff * diff;
                ++count;
            }
        }
    }

    const double rms_correction = std::sqrt(sum_error_sq / static_cast<double>(count));
    std::printf("  Real telemetry: %zu predictions evaluated, RMS correction magnitude = %.3f Nm\n",
                count, rms_correction);
    check(rms_correction > 0.01 && rms_correction < 4.0,
          "Real telemetry predictor produces stable, non-zero, bounded corrections");
}

void testNlmsPredictor60Hz()
{
    std::printf("--- Testing 60 Hz NLMS Predictor (Prediction60HzModule) ---\n");

    NlmsPredictor60Hz pred60;
    check(!pred60.initialized(), "Predictor starts uninitialized");

    // Ingest constant torque
    for (int i = 0; i < 30; ++i) {
        pred60.ingestFrameAndPredict(15.0f, 0.0f, 0.0f, 0.0f, 30.0f, 2, 1.0f, 5.0f);
    }
    check(pred60.initialized(), "Predictor becomes initialized after filling history");
    const float out = pred60.process(15.0f);
    checkNear(out, 15.0, 0.2, "60 Hz predictor output tracks constant input (15 Nm)");
}

int main()
{
    std::printf("=== Running test_nlms_predictor (MAIRA Step 5.1 Verification) ===\n");
    testVectorMathSIMD();
    testSyntheticWaveformsConvergence();
    testIntraFrameAnchoringAndClamping();
    testRecordedTelemetryReplay();
    testNlmsPredictor60Hz();

    if (g_failures == 0) {
        std::printf(">>> ALL NLMS PREDICTOR TESTS PASSED! <<<\n");
        return 0;
    }
    std::fprintf(stderr, ">>> %d NLMS PREDICTOR TEST(S) FAILED! <<<\n", g_failures);
    return 1;
}
