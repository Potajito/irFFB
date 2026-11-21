#include "config/settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace irffb {

namespace {

std::string trim(std::string_view sv)
{
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

bool parseBool(std::string_view val, bool fallback)
{
    std::string lower;
    lower.reserve(val.size());
    for (char c : val) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") {
        return false;
    }
    return fallback;
}

void applySettingKey(DspSettings& s, std::string_view key, std::string_view val)
{
    try {
        if (key == "mode") {
            std::string val_str(val);
            if (val_str == "360" || val_str == "direct360") {
                s.mode = FfbMode::DirectFilter360;
            } else if (val_str == "361" || val_str == "3600" || val_str == "predictive360" || val_str == "p360") {
                s.mode = FfbMode::Predictive360;
            } else if (val_str == "721" || val_str == "7200" || val_str == "predictive720" || val_str == "p720") {
                s.mode = FfbMode::Predictive720;
            } else {
                try {
                    const int m = std::stoi(val_str);
                    if (m == 360) s.mode = FfbMode::DirectFilter360;
                    else if (m == 361 || m == 3600) s.mode = FfbMode::Predictive360;
                    else if (m == 721 || m == 7200) s.mode = FfbMode::Predictive720;
                    else s.mode = FfbMode::DirectFilter720;
                } catch (...) {
                    s.mode = FfbMode::DirectFilter720;
                }
            }
        } else if (key == "max_force") {
            s.max_force = std::stoi(std::string(val));
        } else if (key == "min_force") {
            s.min_force = std::stoi(std::string(val));
        } else if (key == "bumps") {
            s.bumps = std::stof(std::string(val));
        } else if (key == "damping") {
            s.damping = std::stof(std::string(val));
        } else if (key == "sop") {
            s.sop = std::stof(std::string(val));
        } else if (key == "sop_offset") {
            s.sop_offset = std::stof(std::string(val));
        } else if (key == "understeer") {
            s.understeer = std::stof(std::string(val));
        } else if (key == "understeer_offset") {
            s.understeer_offset = std::stof(std::string(val));
        } else if (key == "use_360") {
            s.use_360 = parseBool(val, s.use_360);
        } else if (key == "reduce_when_parked") {
            s.reduce_when_parked = parseBool(val, s.reduce_when_parked);
        } else if (key == "soft_limiter_enabled") {
            s.soft_limiter_enabled = parseBool(val, s.soft_limiter_enabled);
        } else if (key == "soft_limiter_threshold") {
            s.soft_limiter_threshold = std::stof(std::string(val));
        } else if (key == "soft_limiter_knee") {
            s.soft_limiter_knee = std::stof(std::string(val));
        } else if (key == "soft_limiter_ratio") {
            s.soft_limiter_ratio = std::stof(std::string(val));
        } else if (key == "crash_protection_enabled") {
            s.crash_protection_enabled = parseBool(val, s.crash_protection_enabled);
        } else if (key == "crash_long_g") {
            s.crash_long_g = std::stof(std::string(val));
        } else if (key == "crash_lat_g") {
            s.crash_lat_g = std::stof(std::string(val));
        } else if (key == "crash_duration") {
            s.crash_duration = std::stof(std::string(val));
        } else if (key == "crash_recovery") {
            s.crash_recovery = std::stof(std::string(val));
        } else if (key == "crash_reduction") {
            s.crash_reduction = std::stof(std::string(val));
        } else if (key == "curb_protection_enabled") {
            s.curb_protection_enabled = parseBool(val, s.curb_protection_enabled);
        } else if (key == "curb_shock_vel") {
            s.curb_shock_vel = std::stof(std::string(val));
        } else if (key == "curb_duration") {
            s.curb_duration = std::stof(std::string(val));
        } else if (key == "curb_recovery") {
            s.curb_recovery = std::stof(std::string(val));
        } else if (key == "curb_reduction") {
            s.curb_reduction = std::stof(std::string(val));
        } else if (key == "adaptive_smoother_enabled") {
            s.adaptive_smoother_enabled = parseBool(val, s.adaptive_smoother_enabled);
        } else if (key == "adaptive_smoother_amount") {
            s.adaptive_smoother_amount = std::stof(std::string(val));
        } else if (key == "dynamic_damping_enabled") {
            s.dynamic_damping_enabled = parseBool(val, s.dynamic_damping_enabled);
        } else if (key == "dynamic_damping_strength") {
            s.dynamic_damping_strength = std::stof(std::string(val));
        } else if (key == "dynamic_damping_accel_thresh") {
            s.dynamic_damping_accel_thresh = std::stof(std::string(val));
        } else if (key == "dynamic_damping_max_torque") {
            s.dynamic_damping_max_torque = std::stof(std::string(val));
        } else if (key == "transient_enhancer_enabled") {
            s.transient_enhancer_enabled = parseBool(val, s.transient_enhancer_enabled);
        } else if (key == "transient_enhancer_cutoff") {
            s.transient_enhancer_cutoff = std::stof(std::string(val));
        } else if (key == "transient_enhancer_gain") {
            s.transient_enhancer_gain = std::stof(std::string(val));
        } else if (key == "slew_compressor_enabled") {
            s.slew_compressor_enabled = parseBool(val, s.slew_compressor_enabled);
        } else if (key == "slew_compressor_threshold") {
            s.slew_compressor_threshold = std::stof(std::string(val));
        } else if (key == "slew_compressor_knee") {
            s.slew_compressor_knee = std::stof(std::string(val));
        } else if (key == "slew_compressor_ratio") {
            s.slew_compressor_ratio = std::stof(std::string(val));
        } else if (key == "slew_compressor_peak_mode") {
            s.slew_compressor_peak_mode = parseBool(val, s.slew_compressor_peak_mode);
        } else if (key == "slew_limiter_enabled") {
            s.slew_limiter_enabled = parseBool(val, s.slew_limiter_enabled);
        } else if (key == "slew_limiter_limit") {
            s.slew_limiter_limit = std::stof(std::string(val));
        } else if (key == "prediction_enabled") {
            s.prediction_enabled = parseBool(val, s.prediction_enabled);
        } else if (key == "prediction_horizon") {
            s.prediction_horizon = std::stoi(std::string(val));
        } else if (key == "prediction_strength") {
            s.prediction_strength = std::stof(std::string(val));
        } else if (key == "prediction_limit") {
            s.prediction_limit = std::stof(std::string(val));
        } else if (key == "prediction_60hz") {
            s.prediction_60hz = parseBool(val, s.prediction_60hz);
        } else if (key == "prediction_60hz_horizon") {
            s.prediction_60hz_horizon = std::stoi(std::string(val));
        } else if (key == "prediction_60hz_strength") {
            s.prediction_60hz_strength = std::stof(std::string(val));
        } else if (key == "prediction_60hz_limit") {
            s.prediction_60hz_limit = std::stof(std::string(val));
        } else if (key == "car_calibration_profile") {
            s.setCalibrationProfile(trim(val));
        }
    } catch (...) {
        // Ignore malformed values and keep existing field.
    }
}

void writeProfileSection(std::ostream& out, std::string_view section, const DspSettings& s)
{
    out << '[' << section << "]\n";
    int mode_num = 720;
    if (s.mode == FfbMode::DirectFilter360) mode_num = 360;
    else if (s.mode == FfbMode::Predictive360) mode_num = 361;
    else if (s.mode == FfbMode::Predictive720) mode_num = 721;
    out << "mode=" << mode_num << '\n';
    out << "max_force=" << s.max_force << '\n';
    out << "min_force=" << s.min_force << '\n';
    out << std::fixed << std::setprecision(2);
    out << "bumps=" << s.bumps << '\n';
    out << "damping=" << s.damping << '\n';
    out << "sop=" << s.sop << '\n';
    out << "sop_offset=" << s.sop_offset << '\n';
    out << "understeer=" << s.understeer << '\n';
    out << "understeer_offset=" << s.understeer_offset << '\n';
    out << "use_360=" << (s.use_360 ? "true" : "false") << '\n';
    out << "reduce_when_parked=" << (s.reduce_when_parked ? "true" : "false") << '\n';
    out << "soft_limiter_enabled=" << (s.soft_limiter_enabled ? "true" : "false") << '\n';
    out << "soft_limiter_threshold=" << s.soft_limiter_threshold << '\n';
    out << "soft_limiter_knee=" << s.soft_limiter_knee << '\n';
    out << "soft_limiter_ratio=" << s.soft_limiter_ratio << '\n';
    out << "crash_protection_enabled=" << (s.crash_protection_enabled ? "true" : "false") << '\n';
    out << "crash_long_g=" << s.crash_long_g << '\n';
    out << "crash_lat_g=" << s.crash_lat_g << '\n';
    out << "crash_duration=" << s.crash_duration << '\n';
    out << "crash_recovery=" << s.crash_recovery << '\n';
    out << "crash_reduction=" << s.crash_reduction << '\n';
    out << "curb_protection_enabled=" << (s.curb_protection_enabled ? "true" : "false") << '\n';
    out << "curb_shock_vel=" << s.curb_shock_vel << '\n';
    out << "curb_duration=" << s.curb_duration << '\n';
    out << "curb_recovery=" << s.curb_recovery << '\n';
    out << "curb_reduction=" << s.curb_reduction << '\n';
    out << "adaptive_smoother_enabled=" << (s.adaptive_smoother_enabled ? "true" : "false") << '\n';
    out << "adaptive_smoother_amount=" << s.adaptive_smoother_amount << '\n';
    out << "dynamic_damping_enabled=" << (s.dynamic_damping_enabled ? "true" : "false") << '\n';
    out << "dynamic_damping_strength=" << s.dynamic_damping_strength << '\n';
    out << "dynamic_damping_accel_thresh=" << s.dynamic_damping_accel_thresh << '\n';
    out << "dynamic_damping_max_torque=" << s.dynamic_damping_max_torque << '\n';
    out << "transient_enhancer_enabled=" << (s.transient_enhancer_enabled ? "true" : "false") << '\n';
    out << "transient_enhancer_cutoff=" << s.transient_enhancer_cutoff << '\n';
    out << "transient_enhancer_gain=" << s.transient_enhancer_gain << '\n';
    out << "slew_compressor_enabled=" << (s.slew_compressor_enabled ? "true" : "false") << '\n';
    out << "slew_compressor_threshold=" << s.slew_compressor_threshold << '\n';
    out << "slew_compressor_knee=" << s.slew_compressor_knee << '\n';
    out << "slew_compressor_ratio=" << s.slew_compressor_ratio << '\n';
    out << "slew_compressor_peak_mode=" << (s.slew_compressor_peak_mode ? "true" : "false") << '\n';
    out << "slew_limiter_enabled=" << (s.slew_limiter_enabled ? "true" : "false") << '\n';
    out << "slew_limiter_limit=" << s.slew_limiter_limit << '\n';
    out << "prediction_enabled=" << (s.prediction_enabled ? "true" : "false") << '\n';
    out << "prediction_horizon=" << s.prediction_horizon << '\n';
    out << "prediction_strength=" << s.prediction_strength << '\n';
    out << "prediction_limit=" << s.prediction_limit << '\n';
    out << "prediction_60hz=" << (s.prediction_60hz ? "true" : "false") << '\n';
    out << "prediction_60hz_horizon=" << s.prediction_60hz_horizon << '\n';
    out << "prediction_60hz_strength=" << s.prediction_60hz_strength << '\n';
    out << "prediction_60hz_limit=" << s.prediction_60hz_limit << '\n';
    out << "car_calibration_profile=" << s.calibrationProfile() << "\n\n";
}

} // namespace

std::string SettingsManager::defaultProfilesPath()
{
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0] != '\0') {
        return std::string(xdg) + "/irffb/profiles.ini";
    }
    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0') {
        return std::string(home) + "/.config/irffb/profiles.ini";
    }
    return "/tmp/irffb_profiles.ini";
}

DspSettings SettingsManager::clampSettings(DspSettings s) noexcept
{
    s.max_force = std::clamp(s.max_force, kMinMaxForce, kMaxMaxForce);
    s.min_force = std::clamp(s.min_force, 0, 20);
    s.bumps = std::clamp(s.bumps, 0.0f, 100.0f);
    s.damping = std::clamp(s.damping, 0.0f, 100.0f);
    s.sop = std::clamp(s.sop, 0.0f, 100.0f);
    s.sop_offset = std::clamp(s.sop_offset, 0.0f, 100.0f);
    s.understeer = std::clamp(s.understeer, 0.0f, 100.0f);
    s.understeer_offset = std::clamp(s.understeer_offset, 0.0f, 100.0f);

    s.soft_limiter_threshold = std::clamp(s.soft_limiter_threshold, 0.1f, 1.0f);
    s.soft_limiter_knee = std::clamp(s.soft_limiter_knee, 0.0f, 1.0f);
    s.soft_limiter_ratio = std::clamp(s.soft_limiter_ratio, 1.0f, 50.0f);

    s.crash_long_g = std::clamp(s.crash_long_g, 1.0f, 30.0f);
    s.crash_lat_g = std::clamp(s.crash_lat_g, 1.0f, 30.0f);
    s.crash_duration = std::clamp(s.crash_duration, 0.0f, 10.0f);
    s.crash_recovery = std::clamp(s.crash_recovery, 0.0f, 10.0f);
    s.crash_reduction = std::clamp(s.crash_reduction, 0.0f, 1.0f);

    s.curb_shock_vel = std::clamp(s.curb_shock_vel, 0.05f, 10.0f);
    s.curb_duration = std::clamp(s.curb_duration, 0.0f, 5.0f);
    s.curb_recovery = std::clamp(s.curb_recovery, 0.0f, 5.0f);
    s.curb_reduction = std::clamp(s.curb_reduction, 0.0f, 1.0f);

    s.adaptive_smoother_amount = std::clamp(s.adaptive_smoother_amount, 0.0f, 1.0f);

    s.dynamic_damping_strength = std::clamp(s.dynamic_damping_strength, 0.0f, 1.0f);
    s.dynamic_damping_accel_thresh = std::clamp(s.dynamic_damping_accel_thresh, 0.0f, 10000.0f);
    s.dynamic_damping_max_torque = std::clamp(s.dynamic_damping_max_torque, 0.0f, 1.0f);

    s.transient_enhancer_cutoff = std::clamp(s.transient_enhancer_cutoff, 0.1f, 180.0f);
    s.transient_enhancer_gain = std::clamp(s.transient_enhancer_gain, 0.0f, 5.0f);

    s.slew_compressor_threshold = std::clamp(s.slew_compressor_threshold, 0.0f, 1000.0f);
    s.slew_compressor_knee = std::clamp(s.slew_compressor_knee, 0.0f, 200.0f);
    s.slew_compressor_ratio = std::clamp(s.slew_compressor_ratio, 1.0f, 20.0f);

    s.slew_limiter_limit = std::clamp(s.slew_limiter_limit, 1.0f, 1500.0f);

    s.prediction_horizon = std::clamp(s.prediction_horizon, 0, 12);
    s.prediction_strength = std::clamp(s.prediction_strength, 0.0f, 5.0f);
    s.prediction_limit = std::clamp(s.prediction_limit, 0.1f, 50.0f);
    s.prediction_60hz_horizon = std::clamp(s.prediction_60hz_horizon, 0, 6);
    s.prediction_60hz_strength = std::clamp(s.prediction_60hz_strength, 0.0f, 5.0f);
    s.prediction_60hz_limit = std::clamp(s.prediction_60hz_limit, 0.1f, 50.0f);

    return s;
}

SettingsManager::SettingsManager()
{
    default_profile_ = clampSettings(DspSettings{});
}

bool SettingsManager::load(const std::string& path)
{
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }

    car_profiles_.clear();
    default_profile_ = clampSettings(DspSettings{});
    device_path_.clear();
    use_car_profiles_ = true;

    std::string current_section;
    std::string line;
    while (std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') {
            continue;
        }
        if (t.front() == '[' && t.back() == ']') {
            current_section = trim(std::string_view(t).substr(1, t.size() - 2));
            if (current_section != "global" && current_section != "default" && !current_section.empty()) {
                if (car_profiles_.find(current_section) == car_profiles_.end()) {
                    car_profiles_[current_section] = default_profile_;
                }
            }
            continue;
        }

        const size_t eq = t.find('=');
        if (eq == std::string::npos || current_section.empty()) {
            continue;
        }
        const std::string key = trim(std::string_view(t).substr(0, eq));
        const std::string val = trim(std::string_view(t).substr(eq + 1));

        if (current_section == "global") {
            if (key == "device_path") {
                device_path_ = val;
            } else if (key == "use_car_profiles") {
                use_car_profiles_ = parseBool(val, use_car_profiles_);
            }
        } else if (current_section == "default") {
            applySettingKey(default_profile_, key, val);
            default_profile_ = clampSettings(default_profile_);
        } else {
            auto& prof = car_profiles_[current_section];
            applySettingKey(prof, key, val);
            prof = clampSettings(prof);
        }
    }

    return true;
}

bool SettingsManager::save(const std::string& path) const
{
    std::error_code ec;
    const std::filesystem::path target(path);
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            return false;
        }
    }

    const std::filesystem::path tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }

        out << "# irFFB Linux Profiles\n\n";
        out << "[global]\n";
        out << "device_path=" << device_path_ << '\n';
        out << "use_car_profiles=" << (use_car_profiles_ ? "true" : "false") << "\n\n";

        writeProfileSection(out, "default", default_profile_);

        std::vector<std::string> cars = listProfiles();
        std::sort(cars.begin(), cars.end());
        for (const auto& car : cars) {
            auto it = car_profiles_.find(car);
            if (it != car_profiles_.end()) {
                writeProfileSection(out, car, it->second);
            }
        }

        out.flush();
        if (!out.good()) {
            return false;
        }
    }

    std::filesystem::rename(tmp, target, ec);
    return !ec;
}

void SettingsManager::setDefaultProfile(const DspSettings& settings)
{
    default_profile_ = clampSettings(settings);
}

DspSettings SettingsManager::getProfile(std::string_view car) const
{
    if (use_car_profiles_ && !car.empty()) {
        auto it = car_profiles_.find(std::string(car));
        if (it != car_profiles_.end()) {
            return it->second;
        }
    }
    return default_profile_;
}

void SettingsManager::setProfile(std::string_view car, const DspSettings& settings)
{
    const DspSettings clamped = clampSettings(settings);
    if (!use_car_profiles_ || car.empty() || car == "default") {
        default_profile_ = clamped;
        return;
    }
    car_profiles_[std::string(car)] = clamped;
}

bool SettingsManager::hasProfile(std::string_view car) const
{
    return car_profiles_.find(std::string(car)) != car_profiles_.end();
}

std::vector<std::string> SettingsManager::listProfiles() const
{
    std::vector<std::string> names;
    names.reserve(car_profiles_.size());
    for (const auto& kv : car_profiles_) {
        names.push_back(kv.first);
    }
    return names;
}

} // namespace irffb
