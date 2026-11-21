#include "config/settings.h"
#include "daemon/ipc_server.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace irffb;

namespace {

int connectUnixClient(const std::string& path)
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    assert(fd >= 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    const int rc = ::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    assert(rc == 0);
    return fd;
}

std::string readAvailableLines(int fd, int timeout_ms = 200)
{
    pollfd pfd{ fd, POLLIN, 0 };
    std::string out;
    while (::poll(&pfd, 1, timeout_ms) > 0 && (pfd.revents & POLLIN)) {
        char buf[2048];
        const ssize_t n = ::recv(fd, buf, sizeof(buf), MSG_DONTWAIT);
        if (n <= 0) {
            break;
        }
        out.append(buf, static_cast<size_t>(n));
        timeout_ms = 20;
    }
    return out;
}

void testSettingsPersistence()
{
    const std::string tmp_ini = "/tmp/irffb_test_profiles.ini";
    std::filesystem::remove(tmp_ini);

    SettingsManager mgr;
    DspSettings def;
    def.max_force = 55;
    def.min_force = 4;
    def.bumps = 35.5f;
    def.damping = 12.0f;
    def.sop = 28.0f;
    def.sop_offset = 6.0f;
    def.understeer = 42.0f;
    def.understeer_offset = 10.0f;
    def.use_360 = true;
    def.reduce_when_parked = false;
    def.soft_limiter_enabled = true;
    def.soft_limiter_threshold = 0.85f;
    def.soft_limiter_knee = 0.15f;
    def.soft_limiter_ratio = 8.0f;
    def.crash_protection_enabled = true;
    def.crash_long_g = 6.0f;
    def.crash_lat_g = 7.0f;
    def.crash_duration = 0.25f;
    def.crash_recovery = 0.50f;
    def.crash_reduction = 0.90f;
    def.curb_protection_enabled = true;
    def.curb_shock_vel = 1.8f;
    def.curb_duration = 0.12f;
    def.curb_recovery = 0.20f;
    def.curb_reduction = 0.60f;

    def.adaptive_smoother_enabled = true;
    def.adaptive_smoother_amount = 0.35f;

    def.dynamic_damping_enabled = true;
    def.dynamic_damping_strength = 0.25f;
    def.dynamic_damping_accel_thresh = 1500.0f;
    def.dynamic_damping_max_torque = 0.40f;

    def.transient_enhancer_enabled = true;
    def.transient_enhancer_cutoff = 8.5f;
    def.transient_enhancer_gain = 1.75f;

    def.slew_compressor_enabled = true;
    def.slew_compressor_threshold = 85.0f;
    def.slew_compressor_knee = 25.0f;
    def.slew_compressor_ratio = 4.5f;
    def.slew_compressor_peak_mode = true;

    def.slew_limiter_enabled = true;
    def.slew_limiter_limit = 450.0f;

    def.prediction_enabled = true;
    def.prediction_horizon = 8;
    def.prediction_strength = 1.75f;
    def.prediction_limit = 6.5f;
    def.prediction_60hz = true;
    def.prediction_60hz_horizon = 3;
    def.prediction_60hz_strength = 1.25f;
    def.prediction_60hz_limit = 4.0f;
    def.setCalibrationProfile("Dallara P217 LMP2");

    mgr.setDefaultProfile(def);

    DspSettings mx5 = def;
    mx5.max_force = 32;
    mx5.mode = FfbMode::DirectFilter360;
    mx5.understeer = 60.0f;
    mgr.setProfile("mx5 mx52016", mx5);
    mgr.setDevicePath("/dev/input/event99");

    // Verify clamping
    DspSettings extreme;
    extreme.max_force = 999;
    extreme.min_force = -5;
    extreme.bumps = 150.0f;
    mgr.setProfile("extreme_car", extreme);
    assert(mgr.getProfile("extreme_car").max_force == kMaxMaxForce);
    assert(mgr.getProfile("extreme_car").min_force == 0);
    assert(std::fabs(mgr.getProfile("extreme_car").bumps - 100.0f) < 1e-4f);

    assert(mgr.save(tmp_ini));

    SettingsManager loaded;
    assert(loaded.load(tmp_ini));
    assert(loaded.devicePath() == "/dev/input/event99");
    assert(loaded.defaultProfile().max_force == 55);
    assert(loaded.defaultProfile().reduce_when_parked == false);
    assert(loaded.hasProfile("mx5 mx52016"));
    assert(loaded.getProfile("mx5 mx52016").max_force == 32);
    assert(loaded.getProfile("mx5 mx52016").mode == FfbMode::DirectFilter360);
    assert(std::fabs(loaded.getProfile("mx5 mx52016").understeer - 60.0f) < 1e-4f);
    assert(loaded.getProfile("unknown_car").max_force == 55);

    assert(loaded.defaultProfile().soft_limiter_enabled == true);
    assert(std::fabs(loaded.defaultProfile().soft_limiter_threshold - 0.85f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().soft_limiter_knee - 0.15f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().soft_limiter_ratio - 8.0f) < 1e-4f);
    assert(loaded.defaultProfile().crash_protection_enabled == true);
    assert(std::fabs(loaded.defaultProfile().crash_long_g - 6.0f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().crash_lat_g - 7.0f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().crash_duration - 0.25f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().crash_recovery - 0.50f) < 1e-4f);
    assert(loaded.defaultProfile().calibrationProfile() == "Dallara P217 LMP2");
    assert(std::fabs(loaded.defaultProfile().crash_reduction - 0.90f) < 1e-4f);
    assert(loaded.defaultProfile().curb_protection_enabled == true);
    assert(std::fabs(loaded.defaultProfile().curb_shock_vel - 1.8f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().curb_duration - 0.12f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().curb_recovery - 0.20f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().curb_reduction - 0.60f) < 1e-4f);

    assert(loaded.defaultProfile().adaptive_smoother_enabled == true);
    assert(std::fabs(loaded.defaultProfile().adaptive_smoother_amount - 0.35f) < 1e-4f);

    assert(loaded.defaultProfile().dynamic_damping_enabled == true);
    assert(std::fabs(loaded.defaultProfile().dynamic_damping_strength - 0.25f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().dynamic_damping_accel_thresh - 1500.0f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().dynamic_damping_max_torque - 0.40f) < 1e-4f);

    assert(loaded.defaultProfile().transient_enhancer_enabled == true);
    assert(std::fabs(loaded.defaultProfile().transient_enhancer_cutoff - 8.5f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().transient_enhancer_gain - 1.75f) < 1e-4f);

    assert(loaded.defaultProfile().slew_compressor_enabled == true);
    assert(std::fabs(loaded.defaultProfile().slew_compressor_threshold - 85.0f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().slew_compressor_knee - 25.0f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().slew_compressor_ratio - 4.5f) < 1e-4f);
    assert(loaded.defaultProfile().slew_compressor_peak_mode == true);

    assert(loaded.defaultProfile().slew_limiter_enabled == true);
    assert(std::fabs(loaded.defaultProfile().slew_limiter_limit - 450.0f) < 1e-4f);

    assert(loaded.defaultProfile().prediction_enabled == true);
    assert(loaded.defaultProfile().prediction_horizon == 8);
    assert(std::fabs(loaded.defaultProfile().prediction_strength - 1.75f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().prediction_limit - 6.5f) < 1e-4f);
    assert(loaded.defaultProfile().prediction_60hz == true);
    assert(loaded.defaultProfile().prediction_60hz_horizon == 3);
    assert(std::fabs(loaded.defaultProfile().prediction_60hz_strength - 1.25f) < 1e-4f);
    assert(std::fabs(loaded.defaultProfile().prediction_60hz_limit - 4.0f) < 1e-4f);

    std::filesystem::remove(tmp_ini);
    std::printf("  [PASS] SettingsManager INI persistence & clamping\n");
}

void testIpcRoundTrip()
{
    const std::string sock_path = "/tmp/irffb_test.sock";
    std::filesystem::remove(sock_path);

    IpcServer server;
    assert(server.start(sock_path));

    DspSettings active_settings;
    active_settings.max_force = 45;
    bool reset_clip_called = false;

    IpcCallbacks cb;
    cb.get_current_settings = [&]() { return active_settings; };
    cb.on_client_connected = [&](int fd) {
        server.sendSettings(fd, "porsche992cup", active_settings);
    };
    cb.on_get_state = [&](int fd) {
        IpcTelemetryState t;
        t.connected = true;
        t.on_track = true;
        t.car = "porsche992cup";
        t.rpm = 7200.0f;
        t.redline = 8500.0f;
        t.force_pct = 50.0f;
        t.yaw_rate_norm = 1.25f;
        t.expected_yaw_rate = 1.30f;
        t.delta_yaw_rate = -0.05f;
        t.understeer_pct = 15.0f;
        t.crash_active = false;
        t.curb_active = true;
        t.protection_scale = 0.75f;
        t.calibrated = true;
        t.calibration_profile = "Porsche 992 GT3 R";
        t.lead_ms = 16.67f;
        server.sendTelemetry(fd, t);
    };
    cb.on_set_settings = [&](const DspSettings& updated) {
        active_settings = updated;
        server.broadcastSettings("porsche992cup", active_settings);
    };
    cb.on_reset_clip = [&]() {
        reset_clip_called = true;
    };
    bool get_cals_called = false;
    bool reload_cals_called = false;
    cb.on_get_calibrations = [&](int cfd) {
        get_cals_called = true;
        server.sendCalibrations(cfd, {"Dallara P217 LMP2", "Porsche 992 GT3 R"});
    };
    cb.on_reload_calibrations = [&](int cfd) {
        reload_cals_called = true;
        server.sendCalibrations(cfd, {"Dallara P217 LMP2", "Porsche 992 GT3 R", "Ferrari 296 GT3"});
    };

    const int client = connectUnixClient(sock_path);
    server.poll(50, cb);

    // Client should receive initial settings snapshot on connect
    std::string rx = readAvailableLines(client);
    assert(rx.find("\"type\":\"settings\"") != std::string::npos);
    assert(rx.find("\"car\":\"porsche992cup\"") != std::string::npos);

    // Send ping + set_settings + get_state + reset_clip
    const char* cmds =
        "{\"type\":\"ping\"}\n"
        "{\"type\":\"set_settings\",\"max_force\":65,\"sop\":42.5,\"use_360\":false,\"soft_limiter_enabled\":true,\"soft_limiter_threshold\":0.80,\"crash_protection_enabled\":true,\"crash_reduction\":0.75,"
        "\"adaptive_smoother_enabled\":true,\"adaptive_smoother_amount\":0.40,"
        "\"dynamic_damping_enabled\":true,\"dynamic_damping_strength\":0.30,\"dynamic_damping_accel_thresh\":1200.0,"
        "\"transient_enhancer_enabled\":true,\"transient_enhancer_gain\":2.0,"
        "\"slew_compressor_enabled\":true,\"slew_compressor_threshold\":90.0,"
        "\"slew_limiter_enabled\":true,\"slew_limiter_limit\":400.0,"
        "\"prediction_enabled\":true,\"prediction_horizon\":7,\"prediction_strength\":1.80,\"prediction_limit\":6.0,"
        "\"prediction_60hz\":true,\"prediction_60hz_horizon\":2,\"prediction_60hz_strength\":1.10,\"prediction_60hz_limit\":4.5,"
        "\"car_calibration_profile\":\"Porsche 992 GT3 R\",\"crash_protection_threshold\":8.5,\"curb_protection_threshold\":1.25}\n"
        "{\"type\":\"get_state\"}\n"
        "{\"type\":\"reset_clip\"}\n"
        "{\"type\":\"get_calibrations\"}\n"
        "{\"type\":\"reload_calibrations\"}\n";
    const ssize_t wn = ::send(client, cmds, std::strlen(cmds), 0);
    assert(wn == static_cast<ssize_t>(std::strlen(cmds)));

    for (int i = 0; i < 5; ++i) {
        server.poll(20, cb);
    }

    rx = readAvailableLines(client);
    assert(rx.find("\"type\":\"pong\"") != std::string::npos);
    assert(rx.find("\"max_force\":65") != std::string::npos);
    assert(rx.find("\"sop\":42.50") != std::string::npos);
    assert(rx.find("\"use_360\":false") != std::string::npos);
    assert(rx.find("\"soft_limiter_enabled\":true") != std::string::npos);
    assert(rx.find("\"crash_protection_enabled\":true") != std::string::npos);
    assert(rx.find("\"adaptive_smoother_enabled\":true") != std::string::npos);
    assert(rx.find("\"dynamic_damping_enabled\":true") != std::string::npos);
    assert(rx.find("\"transient_enhancer_enabled\":true") != std::string::npos);
    assert(rx.find("\"slew_compressor_enabled\":true") != std::string::npos);
    assert(rx.find("\"slew_limiter_enabled\":true") != std::string::npos);
    assert(rx.find("\"type\":\"telemetry\"") != std::string::npos);
    assert(rx.find("\"rpm\":7200.0") != std::string::npos);
    assert(rx.find("\"yaw_rate_norm\":1.250") != std::string::npos);
    assert(rx.find("\"delta_yaw_rate\":-0.050") != std::string::npos);
    assert(rx.find("\"understeer_pct\":15.0") != std::string::npos);
    assert(rx.find("\"curb_active\":true") != std::string::npos);
    assert(rx.find("\"calibrated\":true") != std::string::npos);
    assert(rx.find("\"lead_ms\":16.67") != std::string::npos);
    assert(rx.find("\"type\":\"calibrations\"") != std::string::npos);
    assert(rx.find("Ferrari 296 GT3") != std::string::npos);
    assert(active_settings.calibrationProfile() == "Porsche 992 GT3 R");
    assert(std::fabs(active_settings.crash_long_g - 8.5f) < 1e-4f);
    assert(std::fabs(active_settings.curb_shock_vel - 1.25f) < 1e-4f);
    assert(get_cals_called);
    assert(reload_cals_called);
    assert(active_settings.max_force == 65);
    assert(std::fabs(active_settings.sop - 42.5f) < 1e-4f);
    assert(active_settings.use_360 == false);
    assert(active_settings.soft_limiter_enabled == true);
    assert(std::fabs(active_settings.soft_limiter_threshold - 0.80f) < 1e-4f);
    assert(active_settings.crash_protection_enabled == true);
    assert(std::fabs(active_settings.crash_reduction - 0.75f) < 1e-4f);
    assert(active_settings.adaptive_smoother_enabled == true);
    assert(std::fabs(active_settings.adaptive_smoother_amount - 0.40f) < 1e-4f);
    assert(active_settings.dynamic_damping_enabled == true);
    assert(std::fabs(active_settings.dynamic_damping_strength - 0.30f) < 1e-4f);
    assert(std::fabs(active_settings.dynamic_damping_accel_thresh - 1200.0f) < 1e-4f);
    assert(active_settings.transient_enhancer_enabled == true);
    assert(std::fabs(active_settings.transient_enhancer_gain - 2.0f) < 1e-4f);
    assert(active_settings.slew_compressor_enabled == true);
    assert(std::fabs(active_settings.slew_compressor_threshold - 90.0f) < 1e-4f);
    assert(active_settings.slew_limiter_enabled == true);
    assert(std::fabs(active_settings.slew_limiter_limit - 400.0f) < 1e-4f);
    assert(active_settings.prediction_enabled == true);
    assert(active_settings.prediction_horizon == 7);
    assert(std::fabs(active_settings.prediction_strength - 1.80f) < 1e-4f);
    assert(std::fabs(active_settings.prediction_limit - 6.0f) < 1e-4f);
    assert(active_settings.prediction_60hz == true);
    assert(active_settings.prediction_60hz_horizon == 2);
    assert(std::fabs(active_settings.prediction_60hz_strength - 1.10f) < 1e-4f);
    assert(std::fabs(active_settings.prediction_60hz_limit - 4.5f) < 1e-4f);
    assert(reset_clip_called);

    ::close(client);
    server.stop();
    assert(!std::filesystem::exists(sock_path));
    std::printf("  [PASS] IpcServer UNIX socket round-trip\n");
}

} // namespace

int main()
{
    std::printf("Running irFFB Phase 4 Daemon & IPC unit tests...\n");
    testSettingsPersistence();
    testIpcRoundTrip();
    std::printf("ALL PHASE 4 TESTS PASSED!\n");
    return 0;
}
