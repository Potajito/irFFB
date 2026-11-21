#pragma once

#include "dsp/effects.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace irffb {

inline constexpr const char* kDefaultIpcSocketPath = "/tmp/irffb.sock";

struct IpcTelemetryState
{
    bool connected = false;
    bool on_track = false;
    std::string car;
    float rpm = 0.0f;
    float redline = 0.0f;
    float speed = 0.0f;
    float force_pct = 0.0f;
    bool clipped = false;
    uint64_t clip_count = 0;
    uint64_t sample_count = 0;
    int32_t raw_di = 0;
    int32_t out_di = 0;

    // Phase 4 additions: Live diagnostics & vehicle calibration
    float yaw_rate_norm = 0.0f;
    float expected_yaw_rate = 0.0f;
    float delta_yaw_rate = 0.0f;
    float understeer_pct = 0.0f;
    bool crash_active = false;
    bool curb_active = false;
    float protection_scale = 1.0f;
    bool calibrated = false;
    std::string calibration_profile;
    float lead_ms = 0.0f;
};

struct IpcStatusState
{
    bool uinput_ready = false;
    std::string uinput_path;
    bool evdev_ready = false;
    std::string evdev_path;
    std::string evdev_name;
};

struct IpcCallbacks
{
    std::function<void(int client_fd)> on_client_connected;
    std::function<void(int client_fd)> on_get_state;
    std::function<void(const DspSettings& updated)> on_set_settings;
    std::function<void()> on_reset_clip;
    std::function<DspSettings()> get_current_settings;
    std::function<void(int client_fd)> on_get_calibrations;
    std::function<void(int client_fd)> on_reload_calibrations;
};

class IpcServer
{
public:
    IpcServer() = default;
    ~IpcServer();

    IpcServer(const IpcServer&) = delete;
    IpcServer& operator=(const IpcServer&) = delete;

    bool start(const std::string& socket_path = kDefaultIpcSocketPath);
    void stop();

    bool isRunning() const noexcept { return listen_fd_ >= 0; }
    const std::string& socketPath() const noexcept { return socket_path_; }
    size_t clientCount() const noexcept { return clients_.size(); }

    // Polls for new connections and incoming client messages up to timeout_ms.
    void poll(int timeout_ms, const IpcCallbacks& callbacks);

    void sendToClient(int client_fd, std::string_view line);
    void broadcast(std::string_view line);

    void sendTelemetry(int client_fd, const IpcTelemetryState& state);
    void broadcastTelemetry(const IpcTelemetryState& state);

    void sendSettings(int client_fd, std::string_view car, const DspSettings& settings);
    void broadcastSettings(std::string_view car, const DspSettings& settings);

    void sendStatus(int client_fd, const IpcStatusState& status);
    void broadcastStatus(const IpcStatusState& status);

    void sendCalibrations(int client_fd, const std::vector<std::string>& profiles);
    void broadcastCalibrations(const std::vector<std::string>& profiles);

    static std::string serializeTelemetry(const IpcTelemetryState& state);
    static std::string serializeSettings(std::string_view car, const DspSettings& settings);
    static std::string serializeStatus(const IpcStatusState& status);
    static std::string serializeCalibrations(const std::vector<std::string>& profiles);

    // Parses a JSON command line. Exposed for unit testing.
    static bool extractJsonString(std::string_view json, std::string_view key, std::string& out);
    static bool extractJsonNumber(std::string_view json, std::string_view key, double& out);
    static bool extractJsonBool(std::string_view json, std::string_view key, bool& out);
    static DspSettings applySettingsPatch(const DspSettings& base, std::string_view json);

private:
    struct Client
    {
        int fd = -1;
        std::string rx_buf;
    };

    void acceptPending(const IpcCallbacks& callbacks);
    void handleClientData(size_t index, const IpcCallbacks& callbacks);
    void handleLine(int client_fd, std::string_view line, const IpcCallbacks& callbacks);
    void removeClient(size_t index);

    int listen_fd_ = -1;
    std::string socket_path_;
    std::vector<Client> clients_;
};

} // namespace irffb
