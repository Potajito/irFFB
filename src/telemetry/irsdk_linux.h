#pragma once

#include "telemetry/irsdk_defines.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class IrsdkMirror
{
public:
    IrsdkMirror() = default;
    ~IrsdkMirror();

    IrsdkMirror(const IrsdkMirror&) = delete;
    IrsdkMirror& operator=(const IrsdkMirror&) = delete;

    bool open(const char* path = IRSDK_MIRROR_PATH);
    void close();

    bool isOpen() const { return mapped_ != nullptr; }
    bool isConnected(int timeout_ms = 1500) const;

    // Polls for a newer telemetry tick and copies the row into out_buf.
    // Returns true if a new tick was copied.
    bool pollNewData(std::vector<char>& out_buf, int32_t* out_tick = nullptr);

    const irsdk_header* getHeader() const;
    const char* getSessionInfoStr() const;
    const irsdk_varHeader* getVarHeaderEntry(int index) const;

    int varNameToIndex(const char* name) const;
    int varNameToOffset(const char* name) const;

    bool parseCarPath(std::string& out_car) const;
    bool parseCarScreenName(std::string& out_name) const;
    bool parseCarRedline(float& out_redline) const;

    int32_t lastTickCount() const { return last_tick_count_; }
    std::chrono::steady_clock::time_point lastTickTime() const { return last_tick_time_; }

private:
    int fd_ = -1;
    const char* mapped_ = nullptr;
    size_t mapped_size_ = 0;
    int32_t last_tick_count_ = -1;
    std::chrono::steady_clock::time_point last_tick_time_{};
    std::string path_;
};
