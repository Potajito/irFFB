#include "device/evdev_wheel.h"
#include "dsp/effects.h"
#include "dsp/ffb_engine.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <string>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::atomic<bool> g_running{true};

void handleSignal(int)
{
    g_running.store(false, std::memory_order_relaxed);
}

constexpr bool testBit(unsigned long bit, const unsigned long* array)
{
    const size_t bits_per_long = sizeof(unsigned long) * 8;
    return (array[bit / bits_per_long] >> (bit % bits_per_long)) & 1UL;
}

template <size_t MaxBit>
using BitArray = unsigned long[(MaxBit / (sizeof(unsigned long) * 8)) + 1];

struct FfDeviceInfo
{
    int event_num = -1;
    std::string path;
    std::string name;
    uint16_t vendor = 0;
    uint16_t product = 0;
    uint16_t version = 0;
    int max_effects = 0;
    bool has_constant = false;
    bool has_spring = false;
    bool has_damper = false;
    bool has_gain = false;
    bool has_autocenter = false;
};

int parseEventNumber(const char* name)
{
    if (std::strncmp(name, "event", 5) != 0) {
        return -1;
    }
    char* end = nullptr;
    long val = std::strtol(name + 5, &end, 10);
    if (end == name + 5 || *end != '\0' || val < 0) {
        return -1;
    }
    return static_cast<int>(val);
}

std::vector<FfDeviceInfo> enumerateFfDevices(bool verbose)
{
    std::vector<FfDeviceInfo> devices;
    DIR* dir = ::opendir("/dev/input");
    if (!dir) {
        std::perror("opendir(/dev/input)");
        return devices;
    }

    struct Entry {
        int num;
        std::string path;
    };
    std::vector<Entry> entries;

    while (const dirent* ent = ::readdir(dir)) {
        const int num = parseEventNumber(ent->d_name);
        if (num >= 0) {
            entries.push_back({num, std::string("/dev/input/") + ent->d_name});
        }
    }
    ::closedir(dir);

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.num < b.num;
    });

    for (const auto& entry : entries) {
        const int fd = ::open(entry.path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) {
            if (verbose) {
                std::fprintf(stderr, "Skip %s: %s\n", entry.path.c_str(), std::strerror(errno));
            }
            continue;
        }

        BitArray<EV_MAX> ev_bits{};
        BitArray<FF_MAX> ff_bits{};
        if (::ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) >= 0 &&
            testBit(EV_FF, ev_bits) &&
            ::ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff_bits)), ff_bits) >= 0 &&
            testBit(FF_CONSTANT, ff_bits)) {

            FfDeviceInfo info;
            info.event_num = entry.num;
            info.path = entry.path;

            char name_buf[256] = "Unknown";
            if (::ioctl(fd, EVIOCGNAME(sizeof(name_buf)), name_buf) >= 0) {
                info.name = name_buf;
            } else {
                info.name = "Unknown";
            }

            input_id id{};
            if (::ioctl(fd, EVIOCGID, &id) >= 0) {
                info.vendor = id.vendor;
                info.product = id.product;
                info.version = id.version;
            }

            int max_fx = 0;
            if (::ioctl(fd, EVIOCGEFFECTS, &max_fx) >= 0) {
                info.max_effects = max_fx;
            }

            info.has_constant = testBit(FF_CONSTANT, ff_bits);
            info.has_spring = testBit(FF_SPRING, ff_bits);
            info.has_damper = testBit(FF_DAMPER, ff_bits);
            info.has_gain = testBit(FF_GAIN, ff_bits);
            info.has_autocenter = testBit(FF_AUTOCENTER, ff_bits);

            devices.push_back(std::move(info));
        }

        ::close(fd);
    }

    return devices;
}

bool uploadConstantForce(int fd, ff_effect& effect, int16_t level)
{
    effect.u.constant.level = level;
    if (::ioctl(fd, EVIOCSFF, &effect) < 0) {
        std::perror("ioctl(EVIOCSFF)");
        return false;
    }
    return true;
}

bool playEffect(int fd, int16_t effect_id, int value)
{
    input_event ev{};
    ev.type = EV_FF;
    ev.code = static_cast<uint16_t>(effect_id);
    ev.value = value;
    if (::write(fd, &ev, sizeof(ev)) != sizeof(ev)) {
        std::perror("write(EV_FF)");
        return false;
    }
    return true;
}

int testConstantForceDevice(const std::string& path, int strength_pct)
{
    const int fd = ::open(path.c_str(), O_RDWR);
    if (fd < 0) {
        std::fprintf(stderr, "Failed to open %s for O_RDWR: %s\n", path.c_str(), std::strerror(errno));
        return 1;
    }

    char name_buf[256] = "Unknown";
    ::ioctl(fd, EVIOCGNAME(sizeof(name_buf)), name_buf);
    int max_fx = 0;
    ::ioctl(fd, EVIOCGEFFECTS, &max_fx);

    std::printf("Testing FF_CONSTANT on %s (%s), max_effects=%d, strength=%d%%\n",
                path.c_str(), name_buf, max_fx, strength_pct);

    ff_effect effect{};
    effect.type = FF_CONSTANT;
    effect.id = -1;
    // 0x4000 (90 deg) maps signed level [-32767, 32767] directly to horizontal steering axis.
    effect.direction = 0x4000;
    effect.trigger.button = 0;
    effect.trigger.interval = 0;
    effect.replay.length = 0;
    effect.replay.delay = 0;
    effect.u.constant.level = 0;

    if (::ioctl(fd, EVIOCSFF, &effect) < 0) {
        std::perror("Initial ioctl(EVIOCSFF) failed");
        ::close(fd);
        return 1;
    }

    std::printf("Uploaded FF_CONSTANT effect id=%d\n", effect.id);

    auto cleanup = [&]() {
        uploadConstantForce(fd, effect, 0);
        playEffect(fd, effect.id, 0);
        if (::ioctl(fd, EVIOCRMFF, effect.id) < 0) {
            std::perror("ioctl(EVIOCRMFF)");
        }
        ::close(fd);
    };

    if (!playEffect(fd, effect.id, 1)) {
        cleanup();
        return 1;
    }

    const int16_t level = static_cast<int16_t>((32767 * strength_pct) / 100);

    struct Step {
        const char* label;
        int16_t lvl;
        int ms;
    };
    const Step steps[] = {
        {"+Right", level, 350},
        {"Zero  ", 0, 250},
        {"-Left ", static_cast<int16_t>(-level), 350},
        {"Zero  ", 0, 250},
    };

    for (const auto& step : steps) {
        if (!g_running.load(std::memory_order_relaxed)) {
            break;
        }
        std::printf("  Applying %s (level=%d)...\n", step.label, step.lvl);
        if (!uploadConstantForce(fd, effect, step.lvl)) {
            cleanup();
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(step.ms));
    }

    // Also benchmark 720 Hz EVIOCSFF update latency for 250 ms (~180 updates) at zero force.
    if (g_running.load(std::memory_order_relaxed)) {
        using Clock = std::chrono::steady_clock;
        constexpr int kSamples = 180;
        double sum_us = 0.0;
        double max_us = 0.0;
        for (int i = 0; i < kSamples && g_running.load(std::memory_order_relaxed); ++i) {
            const auto t0 = Clock::now();
            if (!uploadConstantForce(fd, effect, 0)) {
                cleanup();
                return 1;
            }
            const auto t1 = Clock::now();
            const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
            sum_us += us;
            max_us = std::max(max_us, us);
            std::this_thread::sleep_for(std::chrono::microseconds(1380));
        }
        std::printf("  720 Hz EVIOCSFF latency over %d updates: avg=%.1f us, max=%.1f us\n",
                    kSamples, sum_us / kSamples, max_us);
    }

    cleanup();
    std::printf("FF_CONSTANT test complete.\n");
    return 0;
}

int testDampingDevice(const std::string& path, int damping_pct, int duration_sec)
{
    irffb::EvdevWheel wheel;
    if (!wheel.open(path)) {
        std::fprintf(stderr, "Failed to open %s via EvdevWheel: %s\n", path.c_str(), std::strerror(errno));
        return 1;
    }

    irffb::EffectsProcessor effects;
    irffb::DspSettings settings;
    settings.damping = static_cast<float>(std::clamp(damping_pct, 1, 100));
    settings.reduce_when_parked = false;

    irffb::TelemetryFrame frame;
    frame.speed = 20.0f;
    frame.steer_max = 1.57f; // ~90 deg half-lock representative for bump-stop feel
    frame.is_on_track = true;

    std::printf("Testing 720 Hz damping + bump-stop feel on %s (%s) for %d s (damping=%.0f%%)...\n",
                wheel.path().c_str(), wheel.name().c_str(), duration_sec, settings.damping);
    std::printf("  Turn the wheel by hand to feel velocity damping and outer bump-stops.\n");

    const uint64_t start_ns = irffb::FfbEngine::monotonicNowNs();
    const uint64_t end_ns = start_ns + static_cast<uint64_t>(duration_sec) * 1'000'000'000ULL;
    uint64_t next_tick_ns = start_ns;
    int32_t max_abs_force = 0;
    uint64_t ticks = 0;

    while (g_running.load(std::memory_order_relaxed)) {
        const uint64_t now_ns = irffb::FfbEngine::monotonicNowNs();
        if (now_ns >= end_ns) {
            break;
        }

        const int32_t wheel_x = wheel.pollPositionNormalized();
        frame.steer = (static_cast<float>(wheel_x) / 32768.0f) * (frame.steer_max * 0.5f);
        effects.processTelemetry(frame, settings, nullptr);

        const float damping_di = effects.computeDamping(wheel_x, now_ns, settings);
        bool clipped = false;
        const int32_t force_di = effects.finalizeForce(0, damping_di, settings, clipped);
        max_abs_force = std::max(max_abs_force, std::abs(force_di));
        wheel.setForceDi(force_di);
        ++ticks;

        next_tick_ns += irffb::FfbEngine::kStepNs720;
        irffb::FfbEngine::sleepSpinUntilNs(next_tick_ns);
    }

    wheel.setForceDi(0);
    wheel.close();
    std::printf("Damping test complete (%llu ticks at 720 Hz, peak |force_di|=%d).\n",
                static_cast<unsigned long long>(ticks), max_abs_force);
    return 0;
}

void printUsage(const char* prog)
{
    std::printf(
        "Usage: %s [options]\n"
        "  --list                 Enumerate /dev/input/event* devices with FF_CONSTANT (default)\n"
        "  --device <path>        Run constant-force test on device (e.g. /dev/input/event12)\n"
        "  --strength <percent>   Constant force percentage 1..100 (default: 15)\n"
        "  --damping              Run 720 Hz ABS_X damping & bump-stop feel test instead of step force\n"
        "  --damping-sec <sec>    Duration for --damping in seconds (default: 4)\n"
        "  -v, --verbose          Print unreadable/skipped event nodes during enumeration\n"
        "  -h, --help             Show this help\n",
        prog);
}

} // namespace

int main(int argc, char** argv)
{
    bool list_only = true;
    bool verbose = false;
    bool damping_mode = false;
    std::string device_path;
    int strength_pct = 15;
    int damping_sec = 4;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--list") == 0) {
            list_only = true;
        } else if (std::strcmp(argv[i], "--device") == 0 && i + 1 < argc) {
            device_path = argv[++i];
            list_only = false;
        } else if (std::strcmp(argv[i], "--strength") == 0 && i + 1 < argc) {
            strength_pct = std::clamp(std::atoi(argv[++i]), 1, 100);
        } else if (std::strcmp(argv[i], "--damping") == 0) {
            damping_mode = true;
        } else if (std::strcmp(argv[i], "--damping-sec") == 0 && i + 1 < argc) {
            damping_sec = std::clamp(std::atoi(argv[++i]), 1, 30);
        } else if (std::strcmp(argv[i], "-v") == 0 || std::strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        } else if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
            printUsage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            printUsage(argv[0]);
            return 1;
        }
    }

    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    const auto devices = enumerateFfDevices(verbose);
    std::printf("Found %zu FF_CONSTANT-capable device(s):\n", devices.size());
    for (const auto& d : devices) {
        std::printf("  %-22s | %s (VID:PID=%04x:%04x, effects=%d) [const=%d spring=%d damper=%d gain=%d]\n",
                    d.path.c_str(), d.name.c_str(), d.vendor, d.product, d.max_effects,
                    d.has_constant ? 1 : 0, d.has_spring ? 1 : 0,
                    d.has_damper ? 1 : 0, d.has_gain ? 1 : 0);
    }

    if (list_only || device_path.empty()) {
        if (!devices.empty() && list_only) {
            std::printf("\nRun with --device %s to test constant force output.\n",
                        devices.front().path.c_str());
        }
        return 0;
    }

    if (damping_mode) {
        return testDampingDevice(device_path, strength_pct, damping_sec);
    }

    return testConstantForceDevice(device_path, strength_pct);
}
