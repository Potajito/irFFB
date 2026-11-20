#include "config/settings.h"
#include "daemon/ipc_server.h"
#include "device/evdev_wheel.h"
#include "device/uinput_wheel.h"
#include "dsp/car_profiles.h"
#include "dsp/ffb_engine.h"
#include "telemetry/irsdk_linux.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace irffb;

std::atomic<bool> g_running{true};

void handleSignal(int)
{
    g_running.store(false, std::memory_order_relaxed);
}

// Lock-free seqlock for DspSettings: writer is serialized by config_mutex,
// reader is the 720 Hz RT thread (never blocks).
struct SharedDspConfig
{
    std::atomic<uint64_t> seq{0};
    DspSettings data{};

    void store(const DspSettings& s) noexcept
    {
        const uint64_t cur = seq.load(std::memory_order_relaxed);
        seq.store(cur + 1, std::memory_order_release); // odd = writing
        data = s;
        seq.store(cur + 2, std::memory_order_release); // even = committed
    }

    DspSettings load() const noexcept
    {
        for (;;) {
            const uint64_t s1 = seq.load(std::memory_order_acquire);
            if (s1 & 1ULL) {
                continue;
            }
            const DspSettings copy = data;
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint64_t s2 = seq.load(std::memory_order_relaxed);
            if (s1 == s2) {
                return copy;
            }
        }
    }
};

struct TelemetrySlot
{
    TelemetryFrame frame{};
    const UndersteerCoefs* us_coefs = nullptr;
};

// Single-producer (telemetry thread) / single-consumer (RT FFB thread) double buffer.
struct SharedTelemetryInput
{
    std::array<TelemetrySlot, 2> slots{};
    std::atomic<uint64_t> version{0};

    void publish(const TelemetryFrame& frame, const UndersteerCoefs* coefs) noexcept
    {
        const uint64_t next_ver = version.load(std::memory_order_relaxed) + 1;
        TelemetrySlot& dst = slots[next_ver & 1ULL];
        dst.frame = frame;
        dst.us_coefs = coefs;
        version.store(next_ver, std::memory_order_release);
    }

    bool consumeIfNew(uint64_t& last_ver, TelemetrySlot& out) noexcept
    {
        const uint64_t cur = version.load(std::memory_order_acquire);
        if (cur == last_ver) {
            return false;
        }
        out = slots[cur & 1ULL];
        last_ver = cur;
        return true;
    }
};

struct SharedRtMetrics
{
    std::atomic<int32_t> raw_di{0};
    std::atomic<int32_t> out_di{0};
    std::atomic<bool> clipped{false};
    std::atomic<uint64_t> clip_count{0};
    std::atomic<uint64_t> sample_count{0};
    std::atomic<bool> reset_clip_req{false};
};

struct SharedDisplayTelemetry
{
    std::mutex mtx;
    bool connected = false;
    bool on_track = false;
    std::string car;
    float rpm = 0.0f;
    float redline = 0.0f;
    float speed = 0.0f;
};

struct VarSlot
{
    int offset = -1;
    int count = 0;
};

VarSlot findVar(const IrsdkMirror& mirror, const char* name)
{
    VarSlot slot;
    const int idx = mirror.varNameToIndex(name);
    if (idx < 0) {
        return slot;
    }
    const irsdk_varHeader* vh = mirror.getVarHeaderEntry(idx);
    if (!vh) {
        return slot;
    }
    slot.offset = vh->offset;
    slot.count = vh->count;
    return slot;
}

float readFloat(const std::vector<char>& buf, const VarSlot& slot, float fallback = 0.0f)
{
    if (slot.offset < 0 || static_cast<size_t>(slot.offset) + sizeof(float) > buf.size()) {
        return fallback;
    }
    float v = fallback;
    std::memcpy(&v, buf.data() + slot.offset, sizeof(float));
    return v;
}

bool readBool(const std::vector<char>& buf, const VarSlot& slot, bool fallback = false)
{
    if (slot.offset < 0 || static_cast<size_t>(slot.offset) + 1 > buf.size()) {
        return fallback;
    }
    return buf[static_cast<size_t>(slot.offset)] != 0;
}

bool readShockArray(const std::vector<char>& buf,
                    const VarSlot& slot,
                    std::array<float, kDirectInterpSamples>& dst)
{
    if (slot.offset < 0 || slot.count < static_cast<int>(kDirectInterpSamples)) {
        return false;
    }
    const size_t bytes = kDirectInterpSamples * sizeof(float);
    if (static_cast<size_t>(slot.offset) + bytes > buf.size()) {
        return false;
    }
    std::memcpy(dst.data(), buf.data() + slot.offset, bytes);
    return true;
}

void tryEnableRealtimePriority()
{
    sched_param param{};
    param.sched_priority = 50;
    const int rc = ::pthread_setschedparam(::pthread_self(), SCHED_FIFO, &param);
    if (rc == 0) {
        std::printf("[irffbd] FFB thread running with SCHED_FIFO priority %d\n", param.sched_priority);
    } else {
        std::printf("[irffbd] SCHED_FIFO unavailable (%s); continuing with standard scheduling\n",
                    std::strerror(rc));
    }
}

void printUsage(const char* prog)
{
    std::printf(
        "Usage: %s [options]\n"
        "  -d, --device <path>   Physical evdev wheel path (auto-detected if omitted)\n"
        "  -s, --socket <path>   UNIX domain socket path (default: %s)\n"
        "  -c, --config <path>   Profiles INI path (default: %s)\n"
        "      --shm <path>      Winecarte shared memory path (default: %s)\n"
        "      --no-evdev        Run without opening a physical wheel device\n"
        "      --list-devices    List available FF evdev devices and exit\n"
        "  -h, --help            Show this help\n",
        prog,
        kDefaultIpcSocketPath,
        SettingsManager::defaultProfilesPath().c_str(),
        IRSDK_MIRROR_PATH);
}

void listDevices()
{
    const auto devs = EvdevWheel::enumerateFfDevices();
    if (devs.empty()) {
        std::printf("No FF_CONSTANT evdev devices found.\n");
        return;
    }
    for (const auto& d : devs) {
        std::printf("%s  [%04x:%04x]  %s (effects=%d, gain=%s)\n",
                    d.path.c_str(),
                    d.vendor,
                    d.product,
                    d.name.c_str(),
                    d.max_effects,
                    d.has_gain ? "yes" : "no");
    }
}

std::string autoSelectPhysicalDevice(const std::string& preferred)
{
    if (!preferred.empty()) {
        return preferred;
    }
    const auto devs = EvdevWheel::enumerateFfDevices();
    for (const auto& d : devs) {
        if (d.name.find("irFFB") != std::string::npos) {
            continue;
        }
        return d.path;
    }
    return {};
}

} // namespace

int main(int argc, char** argv)
{
    std::string device_arg;
    std::string socket_path = kDefaultIpcSocketPath;
    std::string config_path = SettingsManager::defaultProfilesPath();
    std::string shm_path = IRSDK_MIRROR_PATH;
    bool no_evdev = false;

    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "-d") == 0 || std::strcmp(argv[i], "--device") == 0) && i + 1 < argc) {
            device_arg = argv[++i];
        } else if ((std::strcmp(argv[i], "-s") == 0 || std::strcmp(argv[i], "--socket") == 0) && i + 1 < argc) {
            socket_path = argv[++i];
        } else if ((std::strcmp(argv[i], "-c") == 0 || std::strcmp(argv[i], "--config") == 0) && i + 1 < argc) {
            config_path = argv[++i];
        } else if (std::strcmp(argv[i], "--shm") == 0 && i + 1 < argc) {
            shm_path = argv[++i];
        } else if (std::strcmp(argv[i], "--no-evdev") == 0) {
            no_evdev = true;
        } else if (std::strcmp(argv[i], "--list-devices") == 0) {
            listDevices();
            return 0;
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
    std::signal(SIGHUP, handleSignal);

    std::mutex config_mutex;
    SettingsManager settings_mgr;
    if (settings_mgr.load(config_path)) {
        std::printf("[irffbd] Loaded profiles from %s\n", config_path.c_str());
    } else {
        std::printf("[irffbd] No existing profiles at %s; using defaults\n", config_path.c_str());
        settings_mgr.save(config_path);
    }

    SharedDspConfig shared_config;
    shared_config.store(settings_mgr.defaultProfile());

    SharedTelemetryInput shared_telem_in;
    SharedRtMetrics rt_metrics;
    SharedDisplayTelemetry display_telem;

    std::atomic<bool> settings_dirty{false};
    std::atomic<bool> broadcast_settings_req{false};
    std::chrono::steady_clock::time_point last_settings_change{};

    // Initialize virtual wheel (/dev/uinput)
    UinputWheel uinput_wheel;
    if (!uinput_wheel.create()) {
        std::fprintf(stderr, "[irffbd] Failed to create virtual wheel via /dev/uinput\n");
        return 1;
    }
    std::printf("[irffbd] Virtual wheel ready: %s\n", uinput_wheel.eventDevicePath().c_str());

    // Initialize physical wheel (evdev)
    EvdevWheel evdev_wheel;
    if (!no_evdev) {
        const std::string chosen = autoSelectPhysicalDevice(
            !device_arg.empty() ? device_arg : settings_mgr.devicePath());
        if (!chosen.empty() && evdev_wheel.open(chosen)) {
            std::printf("[irffbd] Physical wheel ready: %s (%s)\n",
                        evdev_wheel.path().c_str(), evdev_wheel.name().c_str());
        } else if (!chosen.empty()) {
            std::fprintf(stderr, "[irffbd] Warning: could not open physical wheel %s\n", chosen.c_str());
        } else {
            std::printf("[irffbd] No physical FF wheel found; running virtual-only\n");
        }
    }

    // Start UNIX socket IPC server
    IpcServer ipc;
    if (!ipc.start(socket_path)) {
        std::fprintf(stderr, "[irffbd] Failed to start IPC server on %s\n", socket_path.c_str());
        return 1;
    }
    std::printf("[irffbd] IPC listening on %s\n", ipc.socketPath().c_str());

    const IpcStatusState status_state{
        uinput_wheel.isOpen(),
        uinput_wheel.eventDevicePath(),
        evdev_wheel.isOpen(),
        evdev_wheel.path(),
        evdev_wheel.name()
    };

    // Thread 1: Real-Time 720 Hz FFB DSP Thread (no locks, no disk I/O, no socket I/O)
    std::thread ffb_thread([&]() {
        tryEnableRealtimePriority();

        FfbEngine engine;
        uint64_t last_telem_ver = 0;
        TelemetrySlot telem_slot{};

        auto emit_force = [&](int32_t final_force_di, bool clipped) {
            if (evdev_wheel.isOpen()) {
                evdev_wheel.setForceDi(final_force_di);
            }
            rt_metrics.out_di.store(final_force_di, std::memory_order_relaxed);
            rt_metrics.clipped.store(clipped, std::memory_order_relaxed);
            rt_metrics.sample_count.fetch_add(1, std::memory_order_relaxed);
            if (clipped) {
                rt_metrics.clip_count.fetch_add(1, std::memory_order_relaxed);
            }
        };

        auto read_wheel_x = [&]() -> int32_t {
            if (evdev_wheel.isOpen()) {
                return evdev_wheel.pollPositionNormalized();
            }
            return 0;
        };

        while (g_running.load(std::memory_order_relaxed)) {
            if (rt_metrics.reset_clip_req.exchange(false, std::memory_order_relaxed)) {
                rt_metrics.clip_count.store(0, std::memory_order_relaxed);
                engine.resetStats();
            }

            const DspSettings cur_settings = shared_config.load();
            if (shared_telem_in.consumeIfNew(last_telem_ver, telem_slot)) {
                engine.effects().processTelemetry(telem_slot.frame, cur_settings, telem_slot.us_coefs);
            }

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
                rt_metrics.raw_di.store(raw_di, std::memory_order_relaxed);
                engine.processPacketRealtime(raw_di, cur_settings, emit_force, read_wheel_x, &g_running);
            }
        }

        if (evdev_wheel.isOpen()) {
            evdev_wheel.setForceDi(0);
        }
    });

    // Thread 2: Telemetry Ingestion Thread (/dev/shm/irsdk_mirror)
    std::thread telemetry_thread([&]() {
        IrsdkMirror mirror;
        std::vector<char> row_buf;
        int32_t last_session_update = -1;
        bool vars_resolved = false;

        VarSlot s_speed, s_vx, s_vy, s_yaw_rate, s_lat_accel;
        VarSlot s_steer, s_steer_max, s_sw_torque, s_on_track, s_rpm;
        VarSlot s_lf_st, s_rf_st, s_cf_st;

        std::string active_car;
        float car_redline = 0.0f;
        const UndersteerCoefs* active_us_coefs = nullptr;
        bool was_connected = false;

        while (g_running.load(std::memory_order_relaxed)) {
            if (!mirror.isOpen()) {
                if (!mirror.open(shm_path.c_str())) {
                    if (was_connected) {
                        was_connected = false;
                        std::lock_guard<std::mutex> lk(display_telem.mtx);
                        display_telem.connected = false;
                        display_telem.on_track = false;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    continue;
                }
            }

            if (!mirror.isConnected()) {
                if (was_connected) {
                    was_connected = false;
                    vars_resolved = false;
                    last_session_update = -1;
                    std::lock_guard<std::mutex> lk(display_telem.mtx);
                    display_telem.connected = false;
                    display_telem.on_track = false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            was_connected = true;

            const irsdk_header* hdr = mirror.getHeader();
            if (hdr && hdr->sessionInfoUpdate != last_session_update) {
                last_session_update = hdr->sessionInfoUpdate;
                std::string parsed_car;
                if (mirror.parseCarPath(parsed_car) && parsed_car != active_car) {
                    active_car = parsed_car;
                    active_us_coefs = findUndersteerCoefs(active_car);
                    {
                        std::lock_guard<std::mutex> lk(config_mutex);
                        const DspSettings prof = settings_mgr.getProfile(active_car);
                        shared_config.store(prof);
                    }
                    broadcast_settings_req.store(true, std::memory_order_relaxed);
                    std::printf("[irffbd] Active car: %s (understeer table: %s)\n",
                                active_car.c_str(),
                                active_us_coefs ? "matched" : "default");
                }
                if (!mirror.parseCarRedline(car_redline)) {
                    car_redline = 0.0f;
                }
            }

            if (!vars_resolved) {
                s_speed = findVar(mirror, "Speed");
                s_vx = findVar(mirror, "VelocityX");
                s_vy = findVar(mirror, "VelocityY");
                s_yaw_rate = findVar(mirror, "YawRate");
                s_lat_accel = findVar(mirror, "LatAccel");
                s_steer = findVar(mirror, "SteeringWheelAngle");
                s_steer_max = findVar(mirror, "SteeringWheelAngleMax");
                s_sw_torque = findVar(mirror, "SteeringWheelTorque");
                s_on_track = findVar(mirror, "IsOnTrack");
                s_rpm = findVar(mirror, "RPM");
                s_lf_st = findVar(mirror, "LFshockDefl_ST");
                s_rf_st = findVar(mirror, "RFshockDefl_ST");
                s_cf_st = findVar(mirror, "CFshockDefl_ST");
                vars_resolved = true;
            }

            if (mirror.pollNewData(row_buf)) {
                TelemetryFrame frame;
                frame.speed = readFloat(row_buf, s_speed);
                frame.v_x = readFloat(row_buf, s_vx);
                frame.v_y = readFloat(row_buf, s_vy);
                frame.yaw_rate = readFloat(row_buf, s_yaw_rate);
                frame.lat_accel = readFloat(row_buf, s_lat_accel);
                frame.steer = readFloat(row_buf, s_steer);
                frame.steer_max = readFloat(row_buf, s_steer_max);
                frame.sw_torque = readFloat(row_buf, s_sw_torque);
                frame.is_on_track = readBool(row_buf, s_on_track);
                frame.has_lf_rf_st =
                    readShockArray(row_buf, s_lf_st, frame.lf_shock_defl_st) &&
                    readShockArray(row_buf, s_rf_st, frame.rf_shock_defl_st);
                if (!frame.has_lf_rf_st) {
                    frame.has_cf_st = readShockArray(row_buf, s_cf_st, frame.cf_shock_defl_st);
                }

                shared_telem_in.publish(frame, active_us_coefs);

                const float rpm = readFloat(row_buf, s_rpm);
                {
                    std::lock_guard<std::mutex> lk(display_telem.mtx);
                    display_telem.connected = true;
                    display_telem.on_track = frame.is_on_track;
                    display_telem.car = active_car;
                    display_telem.rpm = rpm;
                    display_telem.redline = car_redline;
                    display_telem.speed = frame.speed;
                }
            } else {
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
        }
    });

    // Main Thread: IPC Server & Profile Persistence Loop (~25-30 Hz telemetry stream)
    auto snapshotTelemetry = [&]() -> IpcTelemetryState {
        IpcTelemetryState st;
        {
            std::lock_guard<std::mutex> lk(display_telem.mtx);
            st.connected = display_telem.connected;
            st.on_track = display_telem.on_track;
            st.car = display_telem.car;
            st.rpm = display_telem.rpm;
            st.redline = display_telem.redline;
            st.speed = display_telem.speed;
        }
        st.raw_di = rt_metrics.raw_di.load(std::memory_order_relaxed);
        st.out_di = rt_metrics.out_di.load(std::memory_order_relaxed);
        st.force_pct = (static_cast<float>(std::abs(st.out_di)) / static_cast<float>(kDiMax)) * 100.0f;
        st.clipped = rt_metrics.clipped.load(std::memory_order_relaxed);
        st.clip_count = rt_metrics.clip_count.load(std::memory_order_relaxed);
        st.sample_count = rt_metrics.sample_count.load(std::memory_order_relaxed);
        return st;
    };

    auto snapshotCar = [&]() -> std::string {
        std::lock_guard<std::mutex> lk(display_telem.mtx);
        return display_telem.car;
    };

    IpcCallbacks callbacks;
    callbacks.get_current_settings = [&]() -> DspSettings {
        return shared_config.load();
    };
    callbacks.on_client_connected = [&](int client_fd) {
        ipc.sendStatus(client_fd, status_state);
        ipc.sendSettings(client_fd, snapshotCar(), shared_config.load());
        ipc.sendTelemetry(client_fd, snapshotTelemetry());
    };
    callbacks.on_get_state = [&](int client_fd) {
        ipc.sendStatus(client_fd, status_state);
        ipc.sendSettings(client_fd, snapshotCar(), shared_config.load());
        ipc.sendTelemetry(client_fd, snapshotTelemetry());
    };
    callbacks.on_set_settings = [&](const DspSettings& updated) {
        const std::string car = snapshotCar();
        {
            std::lock_guard<std::mutex> lk(config_mutex);
            settings_mgr.setProfile(car, updated);
            shared_config.store(updated);
        }
        last_settings_change = std::chrono::steady_clock::now();
        settings_dirty.store(true, std::memory_order_relaxed);
        ipc.broadcastSettings(car, updated);
    };
    callbacks.on_reset_clip = [&]() {
        rt_metrics.reset_clip_req.store(true, std::memory_order_relaxed);
    };

    auto last_telem_broadcast = std::chrono::steady_clock::now();
    constexpr auto kTelemInterval = std::chrono::milliseconds(33); // ~30 Hz
    constexpr auto kSaveDebounce = std::chrono::milliseconds(500);

    while (g_running.load(std::memory_order_relaxed)) {
        ipc.poll(15, callbacks);

        const auto now = std::chrono::steady_clock::now();

        if (broadcast_settings_req.exchange(false, std::memory_order_relaxed)) {
            ipc.broadcastSettings(snapshotCar(), shared_config.load());
        }

        if (now - last_telem_broadcast >= kTelemInterval) {
            ipc.broadcastTelemetry(snapshotTelemetry());
            last_telem_broadcast = now;
        }

        if (settings_dirty.load(std::memory_order_relaxed) &&
            (now - last_settings_change >= kSaveDebounce)) {
            std::lock_guard<std::mutex> lk(config_mutex);
            settings_mgr.save(config_path);
            settings_dirty.store(false, std::memory_order_relaxed);
        }
    }

    std::printf("\n[irffbd] Shutting down...\n");
    if (settings_dirty.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(config_mutex);
        settings_mgr.save(config_path);
    }

    ipc.stop();
    if (telemetry_thread.joinable()) {
        telemetry_thread.join();
    }
    if (ffb_thread.joinable()) {
        ffb_thread.join();
    }
    uinput_wheel.destroy();
    evdev_wheel.close();

    return 0;
}
