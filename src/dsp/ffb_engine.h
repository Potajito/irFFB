#pragma once

#include "dsp/effects.h"
#include "dsp/fir_filters.h"
#include "dsp/nlms_predictor.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace irffb {

class UinputWheel;
class EvdevWheel;

class FfbEngine
{
public:
    static constexpr uint64_t kStepNs720 = 1'380'000ULL; // 1,380 us (~720 Hz)
    static constexpr uint64_t kStepNs360 = 2'760'000ULL; // 2,760 us (~360 Hz)

    using OutputCallback = std::function<void(int32_t final_force_di, bool clipped)>;
    using WheelPosCallback = std::function<int32_t()>;

    FfbEngine() = default;

    void reset();

    EffectsProcessor& effects() noexcept { return effects_; }
    const EffectsProcessor& effects() const noexcept { return effects_; }

    NlmsPredictor& predictor() noexcept { return predictor_; }
    const NlmsPredictor& predictor() const noexcept { return predictor_; }

    NlmsPredictor60Hz& predictor60Hz() noexcept { return predictor_60hz_; }
    const NlmsPredictor60Hz& predictor60Hz() const noexcept { return predictor_60hz_; }

    // Deterministic upsampling of a single 60 Hz packet (Direct Filter mode).
    // Returns number of generated sub-samples (12 for 720 Hz, 6 for 360 Hz).
    size_t upsamplePacket(int32_t raw_force_di,
                          const DspSettings& settings,
                          std::array<int32_t, kDirect720Samples>& out_raw_samples) noexcept;

    // Real-time 720 Hz / 360 Hz packet emission with CLOCK_MONOTONIC sleep-spin,
    // wheel velocity damping, min/max scaling, and clipping detection.
    void processPacketRealtime(int32_t raw_force_di,
                               const DspSettings& settings,
                               const OutputCallback& on_output,
                               const WheelPosCallback& get_wheel_x = nullptr,
                               const std::atomic<bool>* running = nullptr);

    // Deterministic upsampling of a 60 Hz telemetry frame (Predictive 360/720 Hz mode).
    // Applies 360 Hz NLMS predictor, mixes yaw & suspension effects, and upsamples
    // to 720 Hz via cubic Hermite interpolation (or 360 Hz direct).
    size_t upsampleTelemetryFrame(const TelemetryFrame& frame,
                                 const DspSettings& settings,
                                 std::array<int32_t, kDirect720Samples>& out_raw_samples) noexcept;

    // Real-time emission of a telemetry frame at 720 Hz / 360 Hz with CLOCK_MONOTONIC sleep-spin.
    void processTelemetryFrameRealtime(const TelemetryFrame& frame,
                                       const DspSettings& settings,
                                       const OutputCallback& on_output,
                                       const WheelPosCallback& get_wheel_x = nullptr,
                                       const std::atomic<bool>* running = nullptr);

    // High-precision CLOCK_MONOTONIC sleep + spin-wait until target_ns.
    static void sleepSpinUntilNs(uint64_t target_ns) noexcept;
    static uint64_t monotonicNowNs() noexcept;

    uint64_t totalSamples() const noexcept { return total_samples_; }
    uint64_t clippedSamples() const noexcept { return clipped_samples_; }
    void resetStats() noexcept { total_samples_ = 0; clipped_samples_ = 0; }

private:
    EffectsProcessor effects_;
    NlmsPredictor predictor_{};
    NlmsPredictor60Hz predictor_60hz_{};

    std::array<float, kDirect720Samples> prod12_{};
    std::array<float, kDirectInterpSamples> prod6_{};
    float last_susp_force_ = 0.0f;
    float last_yaw_force_ = 0.0f;
    float last_pred_torque_ = 0.0f;

    uint64_t total_samples_ = 0;
    uint64_t clipped_samples_ = 0;
};

// Runs the UinputWheel -> FfbEngine -> EvdevWheel 720 Hz loop until running becomes false.
// Note: Telemetry updates should be fed to engine.effects().processTelemetry() from
// the telemetry thread or before each packet.
int runDspBridgeLoop(UinputWheel& uinput_wheel,
                     EvdevWheel& evdev_wheel,
                     FfbEngine& engine,
                     const DspSettings& settings,
                     std::atomic<bool>& running);

} // namespace irffb
