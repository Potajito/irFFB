#include "test_helpers.h"
#include "dsp/car_profiles.h"
#include "dsp/effects.h"
#include "dsp/ffb_engine.h"

#include <cmath>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>

using namespace irffb;
using namespace irffb::test;

struct TelemetryRecord {
    float torque_60{0.0f};
    float torque_360{0.0f};
    float vy{0.0f};
    float steer_angle{0.0f};
    float steer_vel{0.0f};
    float yaw_rate{0.0f};
    float speed{0.0f};
    float lat_accel{0.0f};
    float pitch_rate{0.0f};
    float shock_vel{0.0f};
    float lf_defl{0.0f};
    float rf_defl{0.0f};
};

std::vector<TelemetryRecord> loadRecording(const std::string& path, size_t max_records = 3000)
{
    std::vector<TelemetryRecord> records;
    std::ifstream file(path);
    if (!file.is_open()) return records;

    std::string line;
    // Skip 3 header lines
    std::getline(file, line);
    std::getline(file, line);
    std::getline(file, line);

    while (std::getline(file, line) && records.size() < max_records) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string token;
        int col = 0;
        TelemetryRecord rec{};
        bool valid = true;

        while (std::getline(ss, token, ',')) {
            try {
                if (col == 0) rec.torque_60 = std::stof(token);
                else if (col == 1) rec.torque_360 = std::stof(token);
                else if (col == 17) rec.vy = std::stof(token);
                else if (col == 18) rec.steer_angle = std::stof(token);
                else if (col == 20) rec.steer_vel = std::stof(token);
                else if (col == 21) rec.yaw_rate = std::stof(token);
                else if (col == 25) rec.speed = std::stof(token);
                else if (col == 27) rec.lat_accel = std::stof(token);
                else if (col == 29) rec.pitch_rate = std::stof(token);
                else if (col == 5) rec.shock_vel = std::stof(token);
                else if (col == 32) rec.lf_defl = std::stof(token);
                else if (col == 33) rec.rf_defl = std::stof(token);
            } catch (...) {
                valid = false;
                break;
            }
            ++col;
        }
        if (valid && col >= 30) {
            records.push_back(rec);
        }
    }
    return records;
}

void testInSimReplayDirectFilter720(const std::vector<TelemetryRecord>& records,
                                   const CalibrationDatabase& db)
{
    std::printf("--- Testing In-Sim Replay: Direct Filter 720 Hz Mode ---\n");

    FfbEngine engine;
    DspSettings settings;
    settings.mode = FfbMode::DirectFilter720;
    settings.max_force = 25; // 25 Nm direct drive
    settings.min_force = 0;
    settings.sop = 40.0f;
    settings.understeer = 60.0f;
    settings.bumps = 15.0f;
    settings.soft_limiter_enabled = true;
    settings.adaptive_smoother_enabled = true;
    settings.adaptive_smoother_amount = 0.35f;
    settings.dynamic_damping_enabled = true;
    settings.dynamic_damping_strength = 0.20f;

    const auto* profile = db.findProfile("FIA F4");
    if (!profile) profile = db.findProfile("Formula 4");

    size_t total_frames = records.size() / 6;
    size_t total_samples_emitted = 0;
    size_t underrun_count = 0;
    size_t understeer_events = 0;
    size_t sop_events = 0;
    float max_output_force = 0.0f;

    float prev_pitch_rate = 0.0f;

    for (size_t f = 0; f < total_frames; ++f) {
        const auto& rec = records[f * 6 + 5];

        TelemetryFrame frame{};
        frame.is_on_track = true;
        frame.speed = rec.speed;
        frame.v_x = rec.speed;
        frame.v_y = rec.vy;
        frame.steer = rec.steer_angle;
        frame.steer_max = 8.0f;
        frame.yaw_rate = rec.yaw_rate;
        frame.lat_accel = rec.lat_accel;
        frame.sw_torque = rec.torque_60;
        frame.pitch_accel = (rec.pitch_rate - prev_pitch_rate) * 60.0f;
        prev_pitch_rate = rec.pitch_rate;

        frame.has_lf_rf_st = true;
        for (size_t s = 0; s < 6; ++s) {
            frame.lf_shock_defl_st[s] = records[f * 6 + s].lf_defl;
            frame.rf_shock_defl_st[s] = records[f * 6 + s].rf_defl;
        }

        // Process telemetry in effects processor
        engine.effects().processTelemetry(frame, settings, nullptr, profile);

        if (engine.effects().lastUndersteerEffect() > 0.05f) {
            ++understeer_events;
        }
        if (std::abs(engine.effects().yawForce()[5]) > 0.1f) {
            ++sop_events;
        }

        // Convert 60 Hz DI input torque (rec.torque_60) to DI units [-10000, 10000]
        const int32_t di_in = static_cast<int32_t>((rec.torque_60 / static_cast<float>(settings.max_force)) * 10000.0f);

        std::array<int32_t, kDirect720Samples> samples{};
        const size_t n = engine.upsamplePacket(di_in, settings, samples);
        if (n != 12) {
            ++underrun_count;
        }

        for (size_t i = 0; i < n; ++i) {
            bool clipped = false;
            const int32_t final_force = engine.effects().finalizeForce(samples[i], 0.0f, settings, clipped, 1.0f / 720.0f);
            max_output_force = std::max(max_output_force, static_cast<float>(std::abs(final_force)));
            ++total_samples_emitted;
        }
    }

    std::printf("  Direct Filter 720: Processed %zu frames -> Emitted %zu samples\n",
                total_frames, total_samples_emitted);
    std::printf("  Underruns: %zu | Understeer Cues: %zu | SOP Cues: %zu | Max DI: %.0f\n",
                underrun_count, understeer_events, sop_events, max_output_force);

    check(underrun_count == 0, "Zero underruns encountered during 720 Hz direct filter replay");
    check(total_samples_emitted == total_frames * 12, "Emitted exact expected 12 samples per frame");
    check(max_output_force <= kIrMax, "Output force never exceeds kIrMax (9996)");
    check(understeer_events > 0, "Accurate understeer cues triggered during cornering slip");
    check(sop_events > 0, "Accurate Seat-of-Pants (SOP) oversteer cues triggered");
}

void testInSimReplayPredictive720(const std::vector<TelemetryRecord>& records,
                                 const CalibrationDatabase& db)
{
    std::printf("--- Testing In-Sim Replay: Predictive 360 Hz / 720 Hz Mode ---\n");

    FfbEngine engine;
    DspSettings settings;
    settings.mode = FfbMode::Predictive720;
    settings.max_force = 25;
    settings.prediction_enabled = true;
    settings.prediction_horizon = 6;     // 16.7 ms lead
    settings.prediction_strength = 1.5f; // 150% strength re-expansion
    settings.prediction_limit = 5.0f;    // 5.0 Nm correction cap
    settings.soft_limiter_enabled = true;
    settings.adaptive_smoother_enabled = true;
    settings.adaptive_smoother_amount = 0.35f;
    settings.dynamic_damping_enabled = true;
    settings.dynamic_damping_strength = 0.20f;

    const auto* profile = db.findProfile("FIA F4");
    if (!profile) profile = db.findProfile("Formula 4");

    size_t total_frames = records.size() / 6;
    size_t total_samples_emitted = 0;
    size_t underrun_count = 0;
    float max_output_force = 0.0f;
    float prev_pitch_rate = 0.0f;

    for (size_t f = 0; f < total_frames; ++f) {
        const auto& rec = records[f * 6 + 5];

        TelemetryFrame frame{};
        frame.is_on_track = true;
        frame.speed = rec.speed;
        frame.v_x = rec.speed;
        frame.v_y = rec.vy;
        frame.steer = rec.steer_angle;
        frame.steer_max = 8.0f;
        frame.yaw_rate = rec.yaw_rate;
        frame.lat_accel = rec.lat_accel;
        frame.sw_torque = rec.torque_60;
        frame.pitch_accel = (rec.pitch_rate - prev_pitch_rate) * 60.0f;
        prev_pitch_rate = rec.pitch_rate;

        frame.has_sw_torque_st = true;
        for (size_t s = 0; s < 6; ++s) {
            frame.sw_torque_st[s] = records[f * 6 + s].torque_360;
        }

        // Upsample via Hermite interpolation and NLMS prediction
        std::array<int32_t, kDirect720Samples> samples{};
        const size_t n = engine.upsampleTelemetryFrame(frame, settings, samples);
        if (n != 12) {
            ++underrun_count;
        }

        for (size_t i = 0; i < n; ++i) {
            bool clipped = false;
            const int32_t final_force = engine.effects().finalizeForce(samples[i], 0.0f, settings, clipped, 1.0f / 720.0f);
            max_output_force = std::max(max_output_force, static_cast<float>(std::abs(final_force)));
            ++total_samples_emitted;
        }
    }

    std::printf("  Predictive 720: Processed %zu frames -> Emitted %zu samples\n",
                total_frames, total_samples_emitted);
    std::printf("  Underruns: %zu | Max DI: %.0f\n", underrun_count, max_output_force);

    check(underrun_count == 0, "Zero underruns encountered during 720 Hz predictive replay");
    check(total_samples_emitted == total_frames * 12, "Emitted exact 12 Hermite upsampled samples per frame");
    check(max_output_force <= kIrMax, "Output force never exceeds kIrMax");
}

int main()
{
    std::printf("=== Running test_insim_telemetry_replay (MAIRA Step 5.3 Verification) ===\n");

    CalibrationDatabase db;
    check(db.autoLoad(), "CalibrationDatabase successfully loaded");

    const char* path = "tests/data/iracing_f4_excerpt.csv";
    auto records = loadRecording(path);
    if (records.empty()) {
        records = loadRecording("/var/mnt/crucial/irFFB/tests/data/iracing_f4_excerpt.csv");
    }
    if (records.empty()) {
        records = loadRecording("/var/mnt/crucial/MarvinsAIRARefactored/InnoSetup/Recordings/iRacing - FIA F4 @ Watkins Glen - Boot (116s).csv", 1500);
    }

    check(!records.empty(), "Loaded real telemetry records for in-sim replay validation");
    if (records.empty()) {
        std::fprintf(stderr, "Cannot proceed without telemetry records.\n");
        return 1;
    }

    testInSimReplayDirectFilter720(records, db);
    testInSimReplayPredictive720(records, db);

    if (g_failures == 0) {
        std::printf(">>> ALL IN-SIM TELEMETRY REPLAY TESTS PASSED! <<<\n");
        return 0;
    }
    std::fprintf(stderr, ">>> %d IN-SIM TEST(S) FAILED! <<<\n", g_failures);
    return 1;
}
