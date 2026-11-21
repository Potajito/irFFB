#include "telemetry/irsdk_linux.h"
#include "telemetry/yaml_parser.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

IrsdkMirror::~IrsdkMirror()
{
    close();
}

bool IrsdkMirror::open(const char* path)
{
    close();
    if (!path) {
        return false;
    }
    path_ = path;

    fd_ = ::open(path, O_RDONLY);
    if (fd_ < 0) {
        return false;
    }

    struct stat st {};
    if (::fstat(fd_, &st) < 0 || st.st_size < static_cast<off_t>(sizeof(irsdk_header))) {
        close();
        return false;
    }

    const size_t size = static_cast<size_t>(st.st_size);
    void* ptr = ::mmap(nullptr, size, PROT_READ, MAP_SHARED, fd_, 0);
    if (ptr == MAP_FAILED) {
        close();
        return false;
    }

    mapped_ = static_cast<const char*>(ptr);
    mapped_size_ = size;
    last_tick_count_ = -1;
    last_tick_time_ = {};
    return true;
}

void IrsdkMirror::close()
{
    if (mapped_ != nullptr) {
        ::munmap(const_cast<char*>(mapped_), mapped_size_);
        mapped_ = nullptr;
        mapped_size_ = 0;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    last_tick_count_ = -1;
    last_tick_time_ = {};
}

const irsdk_header* IrsdkMirror::getHeader() const
{
    if (!mapped_ || mapped_size_ < sizeof(irsdk_header)) {
        return nullptr;
    }
    return reinterpret_cast<const irsdk_header*>(mapped_);
}

bool IrsdkMirror::isConnected(int timeout_ms) const
{
    const irsdk_header* hdr = getHeader();
    if (!hdr || !(hdr->status & irsdk_stConnected)) {
        return false;
    }
    if (last_tick_time_ != std::chrono::steady_clock::time_point{}) {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_tick_time_).count();
        if (elapsed > timeout_ms) {
            return false;
        }
    }
    return true;
}

bool IrsdkMirror::pollNewData(std::vector<char>& out_buf, int32_t* out_tick)
{
    const irsdk_header* hdr = getHeader();
    if (!hdr || !(hdr->status & irsdk_stConnected)) {
        last_tick_count_ = -1;
        last_tick_time_ = {};
        return false;
    }

    const int num_buf = std::min(hdr->numBuf, IRSDK_MAX_BUFS);
    if (num_buf <= 0 || hdr->bufLen <= 0) {
        return false;
    }

    int latest = 0;
    for (int i = 1; i < num_buf; ++i) {
        if (hdr->varBuf[latest].tickCount < hdr->varBuf[i].tickCount) {
            latest = i;
        }
    }

    const int32_t latest_tick = hdr->varBuf[latest].tickCount;
    if (latest_tick == last_tick_count_ || latest_tick < 0) {
        return false;
    }
    // Note: if the sim restarted and tickCount wrapped/reset below last_tick_count_,
    // we accept the new tick rather than stalling.

    const size_t offset = static_cast<size_t>(hdr->varBuf[latest].bufOffset);
    const size_t len = static_cast<size_t>(hdr->bufLen);
    if (hdr->varBuf[latest].bufOffset < 0 || offset + len > mapped_size_) {
        return false;
    }

    if (out_buf.size() < len) {
        out_buf.resize(len);
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        const int32_t cur_tick = hdr->varBuf[latest].tickCount;
        std::memcpy(out_buf.data(), mapped_ + offset, len);
        if (cur_tick == hdr->varBuf[latest].tickCount) {
            last_tick_count_ = cur_tick;
            last_tick_time_ = std::chrono::steady_clock::now();
            if (out_tick) {
                *out_tick = cur_tick;
            }
            return true;
        }
    }

    return false;
}

const char* IrsdkMirror::getSessionInfoStr() const
{
    const irsdk_header* hdr = getHeader();
    if (!hdr || hdr->sessionInfoOffset < 0 || hdr->sessionInfoLen <= 0) {
        return nullptr;
    }
    const size_t off = static_cast<size_t>(hdr->sessionInfoOffset);
    const size_t len = static_cast<size_t>(hdr->sessionInfoLen);
    if (off >= mapped_size_ || off + len > mapped_size_) {
        return nullptr;
    }
    return mapped_ + off;
}

const irsdk_varHeader* IrsdkMirror::getVarHeaderEntry(int index) const
{
    const irsdk_header* hdr = getHeader();
    if (!hdr || index < 0 || index >= hdr->numVars || hdr->varHeaderOffset < 0) {
        return nullptr;
    }
    const size_t entry_offset =
        static_cast<size_t>(hdr->varHeaderOffset) +
        static_cast<size_t>(index) * sizeof(irsdk_varHeader);
    if (entry_offset + sizeof(irsdk_varHeader) > mapped_size_) {
        return nullptr;
    }
    return reinterpret_cast<const irsdk_varHeader*>(mapped_ + entry_offset);
}

int IrsdkMirror::varNameToIndex(const char* name) const
{
    const irsdk_header* hdr = getHeader();
    if (!hdr || !name) {
        return -1;
    }
    for (int i = 0; i < hdr->numVars; ++i) {
        const irsdk_varHeader* vh = getVarHeaderEntry(i);
        if (vh && std::strncmp(vh->name, name, IRSDK_MAX_STRING) == 0) {
            return i;
        }
    }
    return -1;
}

int IrsdkMirror::varNameToOffset(const char* name) const
{
    const int idx = varNameToIndex(name);
    if (idx < 0) {
        return -1;
    }
    const irsdk_varHeader* vh = getVarHeaderEntry(idx);
    return vh ? vh->offset : -1;
}

bool IrsdkMirror::parseCarPath(std::string& out_car) const
{
    const char* yaml = getSessionInfoStr();
    if (!yaml) {
        return false;
    }

    const char* ptr = nullptr;
    int len = 0;
    if (!parseYaml(yaml, "DriverInfo:DriverCarIdx:", &ptr, &len) || len <= 0 || len >= 64) {
        return false;
    }

    char idx_buf[64]{};
    std::memcpy(idx_buf, ptr, static_cast<size_t>(len));
    const int car_idx = std::atoi(idx_buf);

    char path_buf[128]{};
    std::snprintf(path_buf, sizeof(path_buf), "DriverInfo:Drivers:CarIdx:{%d}CarPath:", car_idx);
    if (!parseYaml(yaml, path_buf, &ptr, &len) || len <= 0) {
        return false;
    }

    out_car.assign(ptr, static_cast<size_t>(len));
    return true;
}

bool IrsdkMirror::parseCarScreenName(std::string& out_name) const
{
    const char* yaml = getSessionInfoStr();
    if (!yaml) {
        return false;
    }

    const char* ptr = nullptr;
    int len = 0;
    if (!parseYaml(yaml, "DriverInfo:DriverCarIdx:", &ptr, &len) || len <= 0 || len >= 64) {
        return false;
    }

    char idx_buf[64]{};
    std::memcpy(idx_buf, ptr, static_cast<size_t>(len));
    const int car_idx = std::atoi(idx_buf);

    char name_buf[128]{};
    std::snprintf(name_buf, sizeof(name_buf), "DriverInfo:Drivers:CarIdx:{%d}CarScreenName:", car_idx);
    if (!parseYaml(yaml, name_buf, &ptr, &len) || len <= 0) {
        return false;
    }

    out_name.assign(ptr, static_cast<size_t>(len));
    return true;
}

bool IrsdkMirror::parseCarRedline(float& out_redline) const
{
    const char* yaml = getSessionInfoStr();
    if (!yaml) {
        return false;
    }

    const char* ptr = nullptr;
    int len = 0;
    if (!parseYaml(yaml, "DriverInfo:DriverCarRedLine:", &ptr, &len) || len <= 0 || len >= 64) {
        return false;
    }

    char buf[64]{};
    std::memcpy(buf, ptr, static_cast<size_t>(len));
    out_redline = std::strtof(buf, nullptr);
    return true;
}
