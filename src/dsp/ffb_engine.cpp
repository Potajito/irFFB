#include "dsp/ffb_engine.h"

#include "device/evdev_wheel.h"
#include "device/uinput_wheel.h"

#include <cerrno>
#include <ctime>

namespace irffb {

uint64_t FfbEngine::monotonicNowNs() noexcept
{
    timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ULL +
           static_cast<uint64_t>(ts.tv_nsec);
}

void FfbEngine::sleepSpinUntilNs(uint64_t target_ns) noexcept
{
    constexpr uint64_t kSpinMarginNs = 150'000ULL; // 150 us spin-wait tail
    const uint64_t now = monotonicNowNs();
    if (now >= target_ns) {
        return;
    }

    if (target_ns - now > kSpinMarginNs) {
        const uint64_t wake_ns = target_ns - kSpinMarginNs;
        timespec req{};
        req.tv_sec = static_cast<time_t>(wake_ns / 1'000'000'000ULL);
        req.tv_nsec = static_cast<long>(wake_ns % 1'000'000'000ULL);
        while (::clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &req, nullptr) == EINTR) {
        }
    }

    while (monotonicNowNs() < target_ns) {
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#endif
    }
}

void FfbEngine::reset()
{
    effects_.reset();
    prod12_.fill(0.0f);
    prod6_.fill(0.0f);
    last_susp_force_ = 0.0f;
    last_yaw_force_ = 0.0f;
}

size_t FfbEngine::upsamplePacket(int32_t raw_force_di,
                                 const DspSettings& settings,
                                 std::array<int32_t, kDirect720Samples>& out_raw_samples) noexcept
{
    float s = static_cast<float>(raw_force_di);
    if (!settings.use_360) {
        s += static_cast<float>(effects_.scaleTorque(effects_.suspForce(), settings));
    }

    const auto& susp_st = effects_.suspForceST();
    const auto& yaw = effects_.yawForce();

    if (settings.mode == FfbMode::DirectFilter720) {
        prod12_[0] = s * kFirC12[0];
        int32_t r = static_cast<int32_t>(sum12(prod12_));
        if (settings.use_360) {
            r += effects_.scaleTorque(last_susp_force_ + (susp_st[0] - last_susp_force_) * 0.5f, settings);
        }
        r += effects_.scaleTorque(last_yaw_force_ + (yaw[0] - last_yaw_force_) * 0.5f, settings);
        out_raw_samples[0] = r;

        for (size_t i = 1; i < kDirect720Samples - 1; ++i) {
            prod12_[i] = s * kFirC12[i];
            r = static_cast<int32_t>(sum12(prod12_));

            const size_t idx = (i - 1) >> 1;
            const bool odd = (i & 1U) != 0;

            if (settings.use_360) {
                const float susp_interp = odd
                    ? susp_st[idx]
                    : (susp_st[idx] + (susp_st[idx + 1] - susp_st[idx]) * 0.5f);
                r += effects_.scaleTorque(susp_interp, settings);
            }

            const float yaw_interp = odd
                ? yaw[idx]
                : (yaw[idx] + (yaw[idx + 1] - yaw[idx]) * 0.5f);
            r += effects_.scaleTorque(yaw_interp, settings);

            out_raw_samples[i] = r;
        }

        prod12_[kDirect720Samples - 1] = s * kFirC12[kDirect720Samples - 1];
        r = static_cast<int32_t>(sum12(prod12_));
        if (settings.use_360) {
            r += effects_.scaleTorque(susp_st[kDirectInterpSamples - 1], settings);
        }
        r += effects_.scaleTorque(yaw[kDirectInterpSamples - 1], settings);
        out_raw_samples[kDirect720Samples - 1] = r;

        last_susp_force_ = susp_st[kDirectInterpSamples - 1];
        last_yaw_force_ = yaw[kDirectInterpSamples - 1];
        return kDirect720Samples;
    }

    // DirectFilter360 (6-tap)
    for (size_t i = 0; i < kDirectInterpSamples; ++i) {
        prod6_[i] = s * kFirC6[i];
        int32_t r = static_cast<int32_t>(sum6(prod6_)) + effects_.scaleTorque(yaw[i], settings);
        if (settings.use_360) {
            r += effects_.scaleTorque(susp_st[i], settings);
        }
        out_raw_samples[i] = r;
    }
    return kDirectInterpSamples;
}

void FfbEngine::processPacketRealtime(int32_t raw_force_di,
                                      const DspSettings& settings,
                                      const OutputCallback& on_output,
                                      const WheelPosCallback& get_wheel_x,
                                      const std::atomic<bool>* running)
{
    std::array<int32_t, kDirect720Samples> samples{};
    const uint64_t start_ns = monotonicNowNs();
    const size_t count = upsamplePacket(raw_force_di, settings, samples);
    const uint64_t step_ns = (settings.mode == FfbMode::DirectFilter720) ? kStepNs720 : kStepNs360;

    for (size_t i = 0; i < count; ++i) {
        if (running && !running->load(std::memory_order_relaxed)) {
            break;
        }
        if (i > 0) {
            sleepSpinUntilNs(start_ns + static_cast<uint64_t>(i) * step_ns);
            if (running && !running->load(std::memory_order_relaxed)) {
                break;
            }
        }

        const float dt_s = (step_ns == kStepNs720) ? (1.0f / 720.0f) : (1.0f / 360.0f);
        effects_.stepProtection(dt_s, settings);

        float damping_di = 0.0f;
        if (get_wheel_x) {
            const int32_t wheel_x = get_wheel_x();
            damping_di = effects_.computeDamping(wheel_x, monotonicNowNs(), settings);
        }

        bool clipped = false;
        const int32_t final_force = effects_.finalizeForce(samples[i], damping_di, settings, clipped, dt_s);
        ++total_samples_;
        if (clipped) {
            ++clipped_samples_;
        }

        if (on_output) {
            on_output(final_force, clipped);
        }
    }
}

int runDspBridgeLoop(UinputWheel& uinput_wheel,
                     EvdevWheel& evdev_wheel,
                     FfbEngine& engine,
                     const DspSettings& settings,
                     std::atomic<bool>& running)
{
    auto emit_force = [&evdev_wheel](int32_t final_force_di, bool) {
        evdev_wheel.setForceDi(final_force_di);
    };
    auto read_wheel_x = [&evdev_wheel]() -> int32_t {
        return evdev_wheel.pollPositionNormalized();
    };

    while (running.load(std::memory_order_relaxed)) {
        bool got_packet = false;
        int32_t latest_evdev_force = 0;

        uinput_wheel.pollEvents(
            10,
            [&](const FfPacket& pkt) {
                if (pkt.type == FF_CONSTANT) {
                    got_packet = true;
                    latest_evdev_force = pkt.playing ? pkt.signed_force : 0;
                }
            },
            nullptr);

        if (got_packet) {
            const int32_t raw_di = EvdevWheel::evdevToDi(latest_evdev_force);
            engine.processPacketRealtime(raw_di, settings, emit_force, read_wheel_x, &running);
        }
    }

    evdev_wheel.setForceDi(0);
    return 0;
}

} // namespace irffb
