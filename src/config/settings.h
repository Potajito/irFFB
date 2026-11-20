#pragma once

#include "dsp/effects.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace irffb {

class SettingsManager
{
public:
    static std::string defaultProfilesPath();
    static DspSettings clampSettings(DspSettings s) noexcept;

    SettingsManager();

    bool load(const std::string& path);
    bool save(const std::string& path) const;

    const DspSettings& defaultProfile() const noexcept { return default_profile_; }
    void setDefaultProfile(const DspSettings& settings);

    DspSettings getProfile(std::string_view car) const;
    void setProfile(std::string_view car, const DspSettings& settings);
    bool hasProfile(std::string_view car) const;
    std::vector<std::string> listProfiles() const;

    const std::string& devicePath() const noexcept { return device_path_; }
    void setDevicePath(std::string path) { device_path_ = std::move(path); }

    bool useCarProfiles() const noexcept { return use_car_profiles_; }
    void setUseCarProfiles(bool enabled) noexcept { use_car_profiles_ = enabled; }

private:
    DspSettings default_profile_{};
    std::unordered_map<std::string, DspSettings> car_profiles_;
    std::string device_path_;
    bool use_car_profiles_ = true;
};

} // namespace irffb
