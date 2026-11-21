#include "daemon/ipc_server.h"

#include "config/settings.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace irffb {

namespace {

constexpr size_t kMaxLineBytes = 16384;

std::string jsonEscape(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                out += buf;
            } else {
                out += c;
            }
            break;
        }
    }
    return out;
}

bool setNonBlocking(int fd)
{
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// Finds `"key"` followed by optional whitespace and `:`, returning the position
// of the first non-whitespace character of the value.
size_t findJsonValueStart(std::string_view json, std::string_view key)
{
    std::string needle = "\"";
    needle.append(key);
    needle.push_back('"');

    size_t pos = 0;
    while (true) {
        pos = json.find(needle, pos);
        if (pos == std::string_view::npos) {
            return std::string_view::npos;
        }
        // Make sure it's not escaped.
        if (pos > 0 && json[pos - 1] == '\\') {
            pos += needle.size();
            continue;
        }
        size_t after = pos + needle.size();
        while (after < json.size() && std::isspace(static_cast<unsigned char>(json[after]))) {
            ++after;
        }
        if (after < json.size() && json[after] == ':') {
            ++after;
            while (after < json.size() && std::isspace(static_cast<unsigned char>(json[after]))) {
                ++after;
            }
            return (after < json.size()) ? after : std::string_view::npos;
        }
        pos += needle.size();
    }
}

} // namespace

IpcServer::~IpcServer()
{
    stop();
}

bool IpcServer::start(const std::string& socket_path)
{
    stop();

    if (socket_path.empty() || socket_path.size() >= sizeof(sockaddr_un::sun_path)) {
        return false;
    }

    ::unlink(socket_path.c_str());

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }

    if (!setNonBlocking(fd)) {
        ::close(fd);
        return false;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, socket_path.c_str(), sizeof(addr.sun_path) - 1);

    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return false;
    }

    ::chmod(socket_path.c_str(), 0660);

    if (::listen(fd, 8) < 0) {
        ::close(fd);
        ::unlink(socket_path.c_str());
        return false;
    }

    listen_fd_ = fd;
    socket_path_ = socket_path;
    return true;
}

void IpcServer::stop()
{
    for (auto& c : clients_) {
        if (c.fd >= 0) {
            ::close(c.fd);
        }
    }
    clients_.clear();

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }

    if (!socket_path_.empty()) {
        ::unlink(socket_path_.c_str());
        socket_path_.clear();
    }
}

void IpcServer::poll(int timeout_ms, const IpcCallbacks& callbacks)
{
    if (listen_fd_ < 0) {
        return;
    }

    std::vector<pollfd> fds;
    fds.reserve(1 + clients_.size());
    fds.push_back(pollfd{ listen_fd_, POLLIN, 0 });
    for (const auto& c : clients_) {
        fds.push_back(pollfd{ c.fd, POLLIN, 0 });
    }

    const int rc = ::poll(fds.data(), static_cast<nfds_t>(fds.size()), timeout_ms);
    if (rc <= 0) {
        return;
    }

    if (fds[0].revents & POLLIN) {
        acceptPending(callbacks);
    }

    // Iterate backwards so removals don't shift unvisited indices.
    for (size_t i = clients_.size(); i > 0; --i) {
        const size_t client_idx = i - 1;
        // fds[1 + client_idx] corresponds to clients_[client_idx] prior to acceptPending
        if (1 + client_idx >= fds.size()) {
            continue;
        }
        const short revents = fds[1 + client_idx].revents;
        if (revents & (POLLERR | POLLHUP | POLLNVAL)) {
            if (revents & POLLIN) {
                handleClientData(client_idx, callbacks);
            } else {
                removeClient(client_idx);
            }
        } else if (revents & POLLIN) {
            handleClientData(client_idx, callbacks);
        }
    }
}

void IpcServer::acceptPending(const IpcCallbacks& callbacks)
{
    while (true) {
        const int cfd = ::accept(listen_fd_, nullptr, nullptr);
        if (cfd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            break;
        }
        if (!setNonBlocking(cfd)) {
            ::close(cfd);
            continue;
        }
        clients_.push_back(Client{ cfd, {} });
        if (callbacks.on_client_connected) {
            callbacks.on_client_connected(cfd);
        }
    }
}

void IpcServer::handleClientData(size_t index, const IpcCallbacks& callbacks)
{
    if (index >= clients_.size()) {
        return;
    }

    char buf[4096];
    while (index < clients_.size()) {
        const ssize_t n = ::recv(clients_[index].fd, buf, sizeof(buf), 0);
        if (n > 0) {
            clients_[index].rx_buf.append(buf, static_cast<size_t>(n));
            if (clients_[index].rx_buf.size() > kMaxLineBytes * 2) {
                removeClient(index);
                return;
            }

            size_t nl = std::string::npos;
            while (index < clients_.size() &&
                   (nl = clients_[index].rx_buf.find('\n')) != std::string::npos) {
                std::string line = clients_[index].rx_buf.substr(0, nl);
                clients_[index].rx_buf.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (!line.empty()) {
                    handleLine(clients_[index].fd, line, callbacks);
                }
            }
        } else if (n == 0) {
            removeClient(index);
            return;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            removeClient(index);
            return;
        }
    }
}

void IpcServer::handleLine(int client_fd, std::string_view line, const IpcCallbacks& callbacks)
{
    std::string cmd;
    if (!extractJsonString(line, "type", cmd)) {
        return;
    }

    if (cmd == "ping") {
        sendToClient(client_fd, "{\"type\":\"pong\"}\n");
    } else if (cmd == "get_state") {
        if (callbacks.on_get_state) {
            callbacks.on_get_state(client_fd);
        }
    } else if (cmd == "set_settings") {
        if (callbacks.get_current_settings && callbacks.on_set_settings) {
            const DspSettings cur = callbacks.get_current_settings();
            const DspSettings updated = applySettingsPatch(cur, line);
            callbacks.on_set_settings(updated);
        }
    } else if (cmd == "reset_clip") {
        if (callbacks.on_reset_clip) {
            callbacks.on_reset_clip();
        }
    } else if (cmd == "get_calibrations") {
        if (callbacks.on_get_calibrations) {
            callbacks.on_get_calibrations(client_fd);
        }
    } else if (cmd == "reload_calibrations") {
        if (callbacks.on_reload_calibrations) {
            callbacks.on_reload_calibrations(client_fd);
        }
    }
}

void IpcServer::removeClient(size_t index)
{
    if (index >= clients_.size()) {
        return;
    }
    if (clients_[index].fd >= 0) {
        ::close(clients_[index].fd);
    }
    clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(index));
}

void IpcServer::sendToClient(int client_fd, std::string_view line)
{
    if (client_fd < 0 || line.empty()) {
        return;
    }

    size_t sent = 0;
    while (sent < line.size()) {
        const ssize_t n = ::send(
            client_fd,
            line.data() + sent,
            line.size() - sent,
            MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else {
            break;
        }
    }
}

void IpcServer::broadcast(std::string_view line)
{
    for (const auto& c : clients_) {
        sendToClient(c.fd, line);
    }
}

void IpcServer::sendTelemetry(int client_fd, const IpcTelemetryState& state)
{
    sendToClient(client_fd, serializeTelemetry(state));
}

void IpcServer::broadcastTelemetry(const IpcTelemetryState& state)
{
    if (!clients_.empty()) {
        broadcast(serializeTelemetry(state));
    }
}

void IpcServer::sendSettings(int client_fd, std::string_view car, const DspSettings& settings)
{
    sendToClient(client_fd, serializeSettings(car, settings));
}

void IpcServer::broadcastSettings(std::string_view car, const DspSettings& settings)
{
    if (!clients_.empty()) {
        broadcast(serializeSettings(car, settings));
    }
}

void IpcServer::sendStatus(int client_fd, const IpcStatusState& status)
{
    sendToClient(client_fd, serializeStatus(status));
}

void IpcServer::broadcastStatus(const IpcStatusState& status)
{
    if (!clients_.empty()) {
        broadcast(serializeStatus(status));
    }
}

void IpcServer::sendCalibrations(int client_fd, const std::vector<std::string>& profiles)
{
    sendToClient(client_fd, serializeCalibrations(profiles));
}

void IpcServer::broadcastCalibrations(const std::vector<std::string>& profiles)
{
    if (!clients_.empty()) {
        broadcast(serializeCalibrations(profiles));
    }
}

std::string IpcServer::serializeTelemetry(const IpcTelemetryState& state)
{
    char buf[2048];
    const std::string car_esc = jsonEscape(state.car);
    const std::string cal_prof_esc = jsonEscape(state.calibration_profile);
    std::snprintf(
        buf,
        sizeof(buf),
        "{\"type\":\"telemetry\",\"connected\":%s,\"on_track\":%s,\"car\":\"%s\","
        "\"rpm\":%.1f,\"redline\":%.1f,\"speed\":%.2f,\"force_pct\":%.2f,"
        "\"clipped\":%s,\"clip_count\":%llu,\"sample_count\":%llu,"
        "\"raw_di\":%d,\"out_di\":%d,"
        "\"yaw_rate_norm\":%.3f,\"expected_yaw_rate\":%.3f,\"delta_yaw_rate\":%.3f,\"understeer_pct\":%.1f,"
        "\"crash_active\":%s,\"curb_active\":%s,\"protection_scale\":%.2f,"
        "\"calibrated\":%s,\"calibration_profile\":\"%s\",\"lead_ms\":%.2f}\n",
        state.connected ? "true" : "false",
        state.on_track ? "true" : "false",
        car_esc.c_str(),
        static_cast<double>(state.rpm),
        static_cast<double>(state.redline),
        static_cast<double>(state.speed),
        static_cast<double>(state.force_pct),
        state.clipped ? "true" : "false",
        static_cast<unsigned long long>(state.clip_count),
        static_cast<unsigned long long>(state.sample_count),
        state.raw_di,
        state.out_di,
        static_cast<double>(state.yaw_rate_norm),
        static_cast<double>(state.expected_yaw_rate),
        static_cast<double>(state.delta_yaw_rate),
        static_cast<double>(state.understeer_pct),
        state.crash_active ? "true" : "false",
        state.curb_active ? "true" : "false",
        static_cast<double>(state.protection_scale),
        state.calibrated ? "true" : "false",
        cal_prof_esc.c_str(),
        static_cast<double>(state.lead_ms));
    return std::string(buf);
}

std::string IpcServer::serializeSettings(std::string_view car, const DspSettings& s)
{
    char buf[4096];
    const std::string car_esc = jsonEscape(car);
    const std::string cal_esc = jsonEscape(s.calibrationProfile());
    std::snprintf(
        buf,
        sizeof(buf),
        "{\"type\":\"settings\",\"car\":\"%s\",\"mode\":%d,\"max_force\":%d,\"min_force\":%d,"
        "\"bumps\":%.2f,\"damping\":%.2f,\"sop\":%.2f,\"sop_offset\":%.2f,"
        "\"understeer\":%.2f,\"understeer_offset\":%.2f,"
        "\"use_360\":%s,\"reduce_when_parked\":%s,"
        "\"soft_limiter_enabled\":%s,\"soft_limiter_threshold\":%.2f,\"soft_limiter_knee\":%.2f,\"soft_limiter_ratio\":%.2f,"
        "\"crash_protection_enabled\":%s,\"crash_long_g\":%.2f,\"crash_lat_g\":%.2f,"
        "\"crash_duration\":%.2f,\"crash_recovery\":%.2f,\"crash_reduction\":%.2f,"
        "\"curb_protection_enabled\":%s,\"curb_shock_vel\":%.2f,\"curb_duration\":%.2f,"
        "\"curb_recovery\":%.2f,\"curb_reduction\":%.2f,"
        "\"adaptive_smoother_enabled\":%s,\"adaptive_smoother_amount\":%.2f,"
        "\"dynamic_damping_enabled\":%s,\"dynamic_damping_strength\":%.2f,"
        "\"dynamic_damping_accel_thresh\":%.2f,\"dynamic_damping_max_torque\":%.2f,"
        "\"transient_enhancer_enabled\":%s,\"transient_enhancer_cutoff\":%.2f,\"transient_enhancer_gain\":%.2f,"
        "\"slew_compressor_enabled\":%s,\"slew_compressor_threshold\":%.2f,\"slew_compressor_knee\":%.2f,"
        "\"slew_compressor_ratio\":%.2f,\"slew_compressor_peak_mode\":%s,"
        "\"slew_limiter_enabled\":%s,\"slew_limiter_limit\":%.2f,"
        "\"prediction_enabled\":%s,\"prediction_horizon\":%d,\"prediction_strength\":%.2f,\"prediction_limit\":%.2f,"
        "\"prediction_60hz\":%s,\"prediction_60hz_horizon\":%d,\"prediction_60hz_strength\":%.2f,\"prediction_60hz_limit\":%.2f,"
        "\"car_calibration_profile\":\"%s\"}\n",
        car_esc.c_str(),
        (s.mode == FfbMode::DirectFilter360) ? 360 : ((s.mode == FfbMode::Predictive360) ? 361 : ((s.mode == FfbMode::Predictive720) ? 721 : 720)),
        s.max_force,
        s.min_force,
        static_cast<double>(s.bumps),
        static_cast<double>(s.damping),
        static_cast<double>(s.sop),
        static_cast<double>(s.sop_offset),
        static_cast<double>(s.understeer),
        static_cast<double>(s.understeer_offset),
        s.use_360 ? "true" : "false",
        s.reduce_when_parked ? "true" : "false",
        s.soft_limiter_enabled ? "true" : "false",
        static_cast<double>(s.soft_limiter_threshold),
        static_cast<double>(s.soft_limiter_knee),
        static_cast<double>(s.soft_limiter_ratio),
        s.crash_protection_enabled ? "true" : "false",
        static_cast<double>(s.crash_long_g),
        static_cast<double>(s.crash_lat_g),
        static_cast<double>(s.crash_duration),
        static_cast<double>(s.crash_recovery),
        static_cast<double>(s.crash_reduction),
        s.curb_protection_enabled ? "true" : "false",
        static_cast<double>(s.curb_shock_vel),
        static_cast<double>(s.curb_duration),
        static_cast<double>(s.curb_recovery),
        static_cast<double>(s.curb_reduction),
        s.adaptive_smoother_enabled ? "true" : "false",
        static_cast<double>(s.adaptive_smoother_amount),
        s.dynamic_damping_enabled ? "true" : "false",
        static_cast<double>(s.dynamic_damping_strength),
        static_cast<double>(s.dynamic_damping_accel_thresh),
        static_cast<double>(s.dynamic_damping_max_torque),
        s.transient_enhancer_enabled ? "true" : "false",
        static_cast<double>(s.transient_enhancer_cutoff),
        static_cast<double>(s.transient_enhancer_gain),
        s.slew_compressor_enabled ? "true" : "false",
        static_cast<double>(s.slew_compressor_threshold),
        static_cast<double>(s.slew_compressor_knee),
        static_cast<double>(s.slew_compressor_ratio),
        s.slew_compressor_peak_mode ? "true" : "false",
        s.slew_limiter_enabled ? "true" : "false",
        static_cast<double>(s.slew_limiter_limit),
        s.prediction_enabled ? "true" : "false",
        s.prediction_horizon,
        static_cast<double>(s.prediction_strength),
        static_cast<double>(s.prediction_limit),
        s.prediction_60hz ? "true" : "false",
        s.prediction_60hz_horizon,
        static_cast<double>(s.prediction_60hz_strength),
        static_cast<double>(s.prediction_60hz_limit),
        cal_esc.c_str());
    return std::string(buf);
}

std::string IpcServer::serializeCalibrations(const std::vector<std::string>& profiles)
{
    std::string json = "{\"type\":\"calibrations\",\"profiles\":[";
    for (size_t i = 0; i < profiles.size(); ++i) {
        if (i > 0) {
            json.push_back(',');
        }
        json.push_back('"');
        json.append(jsonEscape(profiles[i]));
        json.push_back('"');
    }
    json.append("]}\n");
    return json;
}

std::string IpcServer::serializeStatus(const IpcStatusState& st)
{
    char buf[1024];
    const std::string uin = jsonEscape(st.uinput_path);
    const std::string evp = jsonEscape(st.evdev_path);
    const std::string evn = jsonEscape(st.evdev_name);
    std::snprintf(
        buf,
        sizeof(buf),
        "{\"type\":\"status\",\"uinput_ready\":%s,\"uinput_path\":\"%s\","
        "\"evdev_ready\":%s,\"evdev_path\":\"%s\",\"evdev_name\":\"%s\"}\n",
        st.uinput_ready ? "true" : "false",
        uin.c_str(),
        st.evdev_ready ? "true" : "false",
        evp.c_str(),
        evn.c_str());
    return std::string(buf);
}

bool IpcServer::extractJsonString(std::string_view json, std::string_view key, std::string& out)
{
    const size_t pos = findJsonValueStart(json, key);
    if (pos == std::string_view::npos || json[pos] != '"') {
        return false;
    }

    std::string result;
    for (size_t i = pos + 1; i < json.size(); ++i) {
        const char c = json[i];
        if (c == '\\' && i + 1 < json.size()) {
            const char next = json[++i];
            switch (next) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            default: result.push_back(next); break;
            }
        } else if (c == '"') {
            out = std::move(result);
            return true;
        } else {
            result.push_back(c);
        }
    }
    return false;
}

bool IpcServer::extractJsonNumber(std::string_view json, std::string_view key, double& out)
{
    const size_t pos = findJsonValueStart(json, key);
    if (pos == std::string_view::npos) {
        return false;
    }
    const char c = json[pos];
    if (c != '-' && !std::isdigit(static_cast<unsigned char>(c))) {
        return false;
    }

    std::string tmp(json.substr(pos, std::min<size_t>(64, json.size() - pos)));
    char* endptr = nullptr;
    const double val = std::strtod(tmp.c_str(), &endptr);
    if (endptr == tmp.c_str()) {
        return false;
    }
    out = val;
    return true;
}

bool IpcServer::extractJsonBool(std::string_view json, std::string_view key, bool& out)
{
    const size_t pos = findJsonValueStart(json, key);
    if (pos == std::string_view::npos) {
        return false;
    }
    if (json.substr(pos, 4) == "true") {
        out = true;
        return true;
    }
    if (json.substr(pos, 5) == "false") {
        out = false;
        return true;
    }
    return false;
}

DspSettings IpcServer::applySettingsPatch(const DspSettings& base, std::string_view json)
{
    DspSettings s = base;
    double num = 0.0;
    bool flag = false;

    if (extractJsonNumber(json, "mode", num)) {
        const int m = static_cast<int>(num);
        if (m == 360) {
            s.mode = FfbMode::DirectFilter360;
        } else if (m == 361 || m == 3600) {
            s.mode = FfbMode::Predictive360;
        } else if (m == 721 || m == 7200) {
            s.mode = FfbMode::Predictive720;
        } else {
            s.mode = FfbMode::DirectFilter720;
        }
    }
    if (extractJsonNumber(json, "max_force", num)) {
        s.max_force = static_cast<int32_t>(num);
    }
    if (extractJsonNumber(json, "min_force", num)) {
        s.min_force = static_cast<int32_t>(num);
    }
    if (extractJsonNumber(json, "bumps", num)) {
        s.bumps = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "damping", num)) {
        s.damping = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "sop", num)) {
        s.sop = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "sop_offset", num)) {
        s.sop_offset = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "understeer", num)) {
        s.understeer = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "understeer_offset", num)) {
        s.understeer_offset = static_cast<float>(num);
    }
    if (extractJsonBool(json, "use_360", flag)) {
        s.use_360 = flag;
    }
    if (extractJsonBool(json, "reduce_when_parked", flag)) {
        s.reduce_when_parked = flag;
    }
    if (extractJsonBool(json, "soft_limiter_enabled", flag)) {
        s.soft_limiter_enabled = flag;
    }
    if (extractJsonNumber(json, "soft_limiter_threshold", num)) {
        s.soft_limiter_threshold = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "soft_limiter_knee", num)) {
        s.soft_limiter_knee = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "soft_limiter_ratio", num)) {
        s.soft_limiter_ratio = static_cast<float>(num);
    }
    if (extractJsonBool(json, "crash_protection_enabled", flag)) {
        s.crash_protection_enabled = flag;
    }
    if (extractJsonNumber(json, "crash_long_g", num)) {
        s.crash_long_g = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "crash_lat_g", num)) {
        s.crash_lat_g = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "crash_duration", num)) {
        s.crash_duration = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "crash_recovery", num)) {
        s.crash_recovery = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "crash_reduction", num)) {
        s.crash_reduction = static_cast<float>(num);
    }
    if (extractJsonBool(json, "curb_protection_enabled", flag)) {
        s.curb_protection_enabled = flag;
    }
    if (extractJsonNumber(json, "curb_shock_vel", num)) {
        s.curb_shock_vel = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "curb_duration", num)) {
        s.curb_duration = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "curb_recovery", num)) {
        s.curb_recovery = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "curb_reduction", num)) {
        s.curb_reduction = static_cast<float>(num);
    }
    if (extractJsonBool(json, "adaptive_smoother_enabled", flag)) {
        s.adaptive_smoother_enabled = flag;
    }
    if (extractJsonNumber(json, "adaptive_smoother_amount", num)) {
        s.adaptive_smoother_amount = static_cast<float>(num);
    }
    if (extractJsonBool(json, "dynamic_damping_enabled", flag)) {
        s.dynamic_damping_enabled = flag;
    }
    if (extractJsonNumber(json, "dynamic_damping_strength", num)) {
        s.dynamic_damping_strength = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "dynamic_damping_accel_thresh", num)) {
        s.dynamic_damping_accel_thresh = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "dynamic_damping_max_torque", num)) {
        s.dynamic_damping_max_torque = static_cast<float>(num);
    }
    if (extractJsonBool(json, "transient_enhancer_enabled", flag)) {
        s.transient_enhancer_enabled = flag;
    }
    if (extractJsonNumber(json, "transient_enhancer_cutoff", num)) {
        s.transient_enhancer_cutoff = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "transient_enhancer_gain", num)) {
        s.transient_enhancer_gain = static_cast<float>(num);
    }
    if (extractJsonBool(json, "slew_compressor_enabled", flag)) {
        s.slew_compressor_enabled = flag;
    }
    if (extractJsonNumber(json, "slew_compressor_threshold", num)) {
        s.slew_compressor_threshold = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "slew_compressor_knee", num)) {
        s.slew_compressor_knee = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "slew_compressor_ratio", num)) {
        s.slew_compressor_ratio = static_cast<float>(num);
    }
    if (extractJsonBool(json, "slew_compressor_peak_mode", flag)) {
        s.slew_compressor_peak_mode = flag;
    }
    if (extractJsonBool(json, "slew_limiter_enabled", flag)) {
        s.slew_limiter_enabled = flag;
    }
    if (extractJsonNumber(json, "slew_limiter_limit", num)) {
        s.slew_limiter_limit = static_cast<float>(num);
    }
    if (extractJsonBool(json, "prediction_enabled", flag)) {
        s.prediction_enabled = flag;
    }
    if (extractJsonNumber(json, "prediction_horizon", num)) {
        s.prediction_horizon = static_cast<int32_t>(num);
    }
    if (extractJsonNumber(json, "prediction_strength", num)) {
        s.prediction_strength = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "prediction_limit", num)) {
        s.prediction_limit = static_cast<float>(num);
    }
    if (extractJsonBool(json, "prediction_60hz", flag)) {
        s.prediction_60hz = flag;
    }
    if (extractJsonNumber(json, "prediction_60hz_horizon", num)) {
        s.prediction_60hz_horizon = static_cast<int32_t>(num);
    }
    if (extractJsonNumber(json, "prediction_60hz_strength", num)) {
        s.prediction_60hz_strength = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "prediction_60hz_limit", num)) {
        s.prediction_60hz_limit = static_cast<float>(num);
    }
    if (extractJsonNumber(json, "crash_protection_threshold", num)) {
        s.crash_long_g = static_cast<float>(num);
        s.crash_lat_g = static_cast<float>(num * 0.75);
    }
    if (extractJsonNumber(json, "curb_protection_threshold", num)) {
        s.curb_shock_vel = static_cast<float>(num);
    }

    std::string cal_prof;
    if (extractJsonString(json, "car_calibration_profile", cal_prof)) {
        s.setCalibrationProfile(cal_prof);
    }

    return SettingsManager::clampSettings(s);
}

} // namespace irffb
