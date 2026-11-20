#include "device/uinput_wheel.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

namespace {

std::atomic<bool> g_running{true};

void handleSignal(int)
{
    g_running.store(false, std::memory_order_relaxed);
}

void printUsage(const char* prog)
{
    std::printf(
        "Usage: %s [options]\n"
        "  --name <str>       Virtual device name (default: \"irFFB Virtual Wheel\")\n"
        "  --duration <sec>   Run for N seconds then exit (default: until Ctrl+C)\n"
        "  --verbose          Print every received FFB packet\n"
        "  --self-test        Run 60 Hz loopback test against the created event device\n"
        "  --help             Show this help\n",
        prog);
}

int runSelfTest(irffb::UinputWheel& wheel)
{
    const std::string& path = wheel.eventDevicePath();
    if (path.empty()) {
        std::fprintf(stderr, "Self-test failed: could not resolve /dev/input/event* path\n");
        return 1;
    }

    // Give udev/kernel a brief moment to settle the node permissions
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    const int ev_fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
    if (ev_fd < 0) {
        std::fprintf(stderr, "Self-test failed: open(%s): %s\n", path.c_str(), std::strerror(errno));
        return 1;
    }

    std::atomic<int> packets_received{0};
    std::atomic<int32_t> last_force{0};
    std::atomic<bool> sender_done{false};

    std::thread sender([&]() {
        struct ff_effect effect {};
        effect.type = FF_CONSTANT;
        effect.id = -1;
        effect.direction = 0x4000;
        effect.replay.length = 0;
        effect.replay.delay = 0;
        effect.u.constant.level = 0;

        if (::ioctl(ev_fd, EVIOCSFF, &effect) < 0) {
            std::perror("Self-test EVIOCSFF (create)");
            sender_done.store(true);
            return;
        }

        struct input_event play {};
        play.type = EV_FF;
        play.code = static_cast<uint16_t>(effect.id);
        play.value = 1;
        if (::write(ev_fd, &play, sizeof(play)) < 0) {
            std::perror("Self-test write(EV_FF play)");
        }

        constexpr int kFrames = 60;
        for (int i = 0; i < kFrames; ++i) {
            const double phase = (2.0 * 3.14159265358979323846 * i) / kFrames;
            effect.u.constant.level = static_cast<int16_t>(std::lround(std::sin(phase) * 16000.0));
            if (::ioctl(ev_fd, EVIOCSFF, &effect) < 0) {
                std::perror("Self-test EVIOCSFF (update)");
                break;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(16667));
        }

        play.value = 0;
        ::write(ev_fd, &play, sizeof(play));
        ::ioctl(ev_fd, EVIOCRMFF, effect.id);
        sender_done.store(true);
    });

    while (!sender_done.load()) {
        wheel.pollEvents(50, [&](const irffb::FfPacket& pkt) {
            packets_received.fetch_add(1, std::memory_order_relaxed);
            last_force.store(pkt.signed_force, std::memory_order_relaxed);
        });
    }
    // Drain any trailing events
    wheel.pollEvents(20, [&](const irffb::FfPacket& pkt) {
        packets_received.fetch_add(1, std::memory_order_relaxed);
        last_force.store(pkt.signed_force, std::memory_order_relaxed);
    });

    sender.join();
    ::close(ev_fd);

    const int count = packets_received.load();
    std::printf("Self-test complete: received %d FFB events (expected ~63: upload+play+60 updates+stop/erase)\n", count);
    return (count >= 60) ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    irffb::UinputWheel::Config cfg;
    int duration_sec = 0;
    bool verbose = false;
    bool self_test = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            cfg.name = argv[++i];
        } else if (std::strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            duration_sec = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        } else if (std::strcmp(argv[i], "--self-test") == 0) {
            self_test = true;
        } else if (std::strcmp(argv[i], "--help") == 0) {
            printUsage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "Unknown option: %s\n", argv[i]);
            printUsage(argv[0]);
            return 1;
        }
    }

    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    irffb::UinputWheel wheel;
    if (!wheel.create(cfg)) {
        std::fprintf(stderr, "Failed to create virtual wheel via /dev/uinput\n");
        return 1;
    }

    std::printf("Created virtual wheel: \"%s\" (VID:PID=%04x:%04x)\n",
                cfg.name.c_str(), cfg.vendor_id, cfg.product_id);
    std::printf("  sysfs: %s\n", wheel.sysname().empty() ? "<unknown>" : wheel.sysname().c_str());
    std::printf("  evdev: %s\n", wheel.eventDevicePath().empty() ? "<unknown>" : wheel.eventDevicePath().c_str());

    if (self_test) {
        return runSelfTest(wheel);
    }

    std::printf("Listening for FFB packets (Ctrl+C to stop)...\n");

    using Clock = std::chrono::steady_clock;
    const auto start_time = Clock::now();
    auto last_report = start_time;

    uint64_t total_packets = 0;
    uint64_t window_packets = 0;
    uint64_t prev_pkt_ns = 0;
    double min_dt_ms = 1e9;
    double max_dt_ms = 0.0;
    irffb::FfPacket last_pkt{};
    bool has_pkt = false;

    while (g_running.load(std::memory_order_relaxed)) {
        if (duration_sec > 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - start_time).count();
            if (elapsed >= duration_sec) {
                break;
            }
        }

        wheel.pollEvents(
            100,
            [&](const irffb::FfPacket& pkt) {
                ++total_packets;
                ++window_packets;
                if (prev_pkt_ns != 0 && pkt.timestamp_ns > prev_pkt_ns) {
                    const double dt_ms = static_cast<double>(pkt.timestamp_ns - prev_pkt_ns) / 1e6;
                    if (dt_ms < min_dt_ms) min_dt_ms = dt_ms;
                    if (dt_ms > max_dt_ms) max_dt_ms = dt_ms;
                }
                prev_pkt_ns = pkt.timestamp_ns;
                last_pkt = pkt;
                has_pkt = true;

                if (verbose) {
                    std::printf(
                        "[pkt #%llu] id=%u type=%u playing=%d level=%d dir=0x%04x force=%d\n",
                        static_cast<unsigned long long>(total_packets),
                        pkt.effect_id, pkt.type, pkt.playing ? 1 : 0,
                        pkt.level, pkt.direction, pkt.signed_force);
                }
            },
            [&](uint16_t gain) {
                std::printf("[gain] 0x%04x (%.1f%%)\n", gain, (gain * 100.0) / 65535.0);
            });

        const auto now = Clock::now();
        const double window_sec = std::chrono::duration<double>(now - last_report).count();
        if (window_sec >= 1.0) {
            const double hz = static_cast<double>(window_packets) / window_sec;
            if (has_pkt && window_packets > 0) {
                std::printf(
                    "Rate: %5.1f Hz | dt=[%.2f, %.2f] ms | id=%u play=%d level=%6d dir=0x%04x force=%6d | total=%llu\n",
                    hz,
                    (min_dt_ms < 1e8) ? min_dt_ms : 0.0,
                    max_dt_ms,
                    last_pkt.effect_id,
                    last_pkt.playing ? 1 : 0,
                    last_pkt.level,
                    last_pkt.direction,
                    last_pkt.signed_force,
                    static_cast<unsigned long long>(total_packets));
            } else {
                std::printf("Rate:   0.0 Hz | waiting for FFB packets... (total=%llu)\n",
                            static_cast<unsigned long long>(total_packets));
            }
            std::fflush(stdout);
            window_packets = 0;
            min_dt_ms = 1e9;
            max_dt_ms = 0.0;
            last_report = now;
        }
    }

    std::printf("Stopped. Total FFB packets received: %llu\n",
                static_cast<unsigned long long>(total_packets));
    return 0;
}
