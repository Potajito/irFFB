#include "dsp/car_profiles.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unistd.h>

namespace irffb {

std::string CalibrationDatabase::normalizeName(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out;
}

bool CalibrationDatabase::loadBinary(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    char magic[4]{};
    uint32_t version = 0;
    uint32_t num_profiles = 0;
    int32_t min_angle = 0;
    int32_t max_angle = 0;
    uint32_t num_points = 0;

    file.read(magic, 4);
    file.read(reinterpret_cast<char*>(&version), sizeof(version));
    file.read(reinterpret_cast<char*>(&num_profiles), sizeof(num_profiles));
    file.read(reinterpret_cast<char*>(&min_angle), sizeof(min_angle));
    file.read(reinterpret_cast<char*>(&max_angle), sizeof(max_angle));
    file.read(reinterpret_cast<char*>(&num_points), sizeof(num_points));

    if (!file.good() || std::memcmp(magic, "MCAL", 4) != 0 || version != 1) {
        return false;
    }

    if (num_points != EmpiricalCalibrationProfile::kNumPoints) {
        return false;
    }

    std::vector<EmpiricalCalibrationProfile> loaded;
    loaded.reserve(num_profiles);

    for (uint32_t i = 0; i < num_profiles; ++i) {
        char car_buf[64]{};
        char setup_buf[64]{};
        file.read(car_buf, 64);
        file.read(setup_buf, 64);

        EmpiricalCalibrationProfile p;
        p.car_name = std::string(car_buf, ::strnlen(car_buf, 64));
        p.setup_name = std::string(setup_buf, ::strnlen(setup_buf, 64));
        p.normalized_name = normalizeName(p.car_name);

        file.read(reinterpret_cast<char*>(p.expected_yaw_rates.data()),
                  sizeof(float) * EmpiricalCalibrationProfile::kNumPoints);

        if (!file.good()) {
            return false;
        }

        loaded.push_back(std::move(p));
    }

    profiles_ = std::move(loaded);
    return true;
}

bool CalibrationDatabase::autoLoad()
{
    if (const char* env_path = std::getenv("IRFFB_CALIBRATIONS_PATH")) {
        if (loadBinary(env_path)) {
            return true;
        }
    }

    static const char* kSearchPaths[] = {
        "data/car_calibrations.bin",
        "../data/car_calibrations.bin",
        "/usr/share/irffb/car_calibrations.bin",
        "/usr/local/share/irffb/car_calibrations.bin",
    };

    for (const char* candidate : kSearchPaths) {
        if (::access(candidate, R_OK) == 0 && loadBinary(candidate)) {
            return true;
        }
    }

    if (const char* home = std::getenv("HOME")) {
        std::string user_path = std::string(home) + "/.config/irffb/car_calibrations.bin";
        if (::access(user_path.c_str(), R_OK) == 0 && loadBinary(user_path)) {
            return true;
        }
    }

    return false;
}

const EmpiricalCalibrationProfile* CalibrationDatabase::findProfile(std::string_view car_name) const noexcept
{
    if (profiles_.empty() || car_name.empty()) {
        return nullptr;
    }

    const std::string norm_query = normalizeName(car_name);
    if (norm_query.empty()) {
        return nullptr;
    }

    // 1. Try exact normalized match
    for (const auto& p : profiles_) {
        if (p.normalized_name == norm_query) {
            return &p;
        }
    }

    // 2. Try substring match (e.g. query contains car name or vice versa)
    for (const auto& p : profiles_) {
        if (!p.normalized_name.empty()) {
            if (norm_query.find(p.normalized_name) != std::string::npos ||
                p.normalized_name.find(norm_query) != std::string::npos) {
                return &p;
            }
        }
    }

    return nullptr;
}

std::vector<std::string> CalibrationDatabase::profileNames() const
{
    std::vector<std::string> names;
    names.reserve(profiles_.size());
    for (const auto& p : profiles_) {
        names.push_back(p.car_name);
    }
    return names;
}

} // namespace irffb
