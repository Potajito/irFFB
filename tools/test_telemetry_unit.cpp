#include "telemetry/irsdk_defines.h"
#include "telemetry/irsdk_linux.h"
#include "telemetry/yaml_parser.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

struct MockShmLayout {
    int fd = -1;
    std::string path;
    std::vector<char> backing;

    static constexpr int kSessionOffset = sizeof(irsdk_header);
    static constexpr int kSessionMaxLen = 2048;
    static constexpr int kVarHeaderOffset = kSessionOffset + kSessionMaxLen;
    static constexpr int kNumVars = 4;
    static constexpr int kBufLen = 64;
    static constexpr int kBuf0Offset =
        kVarHeaderOffset + kNumVars * static_cast<int>(sizeof(irsdk_varHeader));
    static constexpr int kBuf1Offset = kBuf0Offset + kBufLen;
    static constexpr size_t kTotalSize = kBuf1Offset + kBufLen;

    MockShmLayout()
    {
        char tmpl[] = "/tmp/irffb_test_shm_XXXXXX";
        fd = ::mkstemp(tmpl);
        assert(fd >= 0);
        path = tmpl;
        backing.assign(kTotalSize, 0);
        flush();
    }

    ~MockShmLayout()
    {
        if (fd >= 0) {
            ::close(fd);
        }
        if (!path.empty()) {
            ::unlink(path.c_str());
        }
    }

    irsdk_header* header()
    {
        return reinterpret_cast<irsdk_header*>(backing.data());
    }

    irsdk_varHeader* varHeader(int idx)
    {
        return reinterpret_cast<irsdk_varHeader*>(
            backing.data() + kVarHeaderOffset + idx * sizeof(irsdk_varHeader));
    }

    void setSessionYaml(const std::string& yaml)
    {
        assert(yaml.size() + 1 <= kSessionMaxLen);
        std::memset(backing.data() + kSessionOffset, 0, kSessionMaxLen);
        std::memcpy(backing.data() + kSessionOffset, yaml.data(), yaml.size());
        header()->sessionInfoOffset = kSessionOffset;
        header()->sessionInfoLen = static_cast<int32_t>(yaml.size());
    }

    void setVar(int idx, irsdk_VarType type, int offset, int count, const char* name)
    {
        irsdk_varHeader* vh = varHeader(idx);
        vh->clear();
        vh->type = type;
        vh->offset = offset;
        vh->count = count;
        std::strncpy(vh->name, name, IRSDK_MAX_STRING - 1);
    }

    template <typename T>
    void writeBufValue(int buf_idx, int offset, const T& val)
    {
        const int base = (buf_idx == 0) ? kBuf0Offset : kBuf1Offset;
        std::memcpy(backing.data() + base + offset, &val, sizeof(T));
    }

    void flush()
    {
        assert(::lseek(fd, 0, SEEK_SET) == 0);
        const ssize_t written = ::write(fd, backing.data(), backing.size());
        assert(written == static_cast<ssize_t>(backing.size()));
    }
};

void testYamlParser()
{
    const char* sample =
        "---\n"
        "DriverInfo:\n"
        " DriverCarIdx: 2\n"
        " DriverCarRedLine: 8450.5\n"
        " Drivers:\n"
        " - CarIdx: 0\n"
        "   CarPath: mx5 mx52016\n"
        " - CarIdx: 1\n"
        "   CarPath: ferrari488gt3\n"
        " - CarIdx: 2\n"
        "   CarPath: dallarap217\n"
        "...\n";

    const char* val = nullptr;
    int len = 0;

    assert(parseYaml(sample, "DriverInfo:DriverCarIdx:", &val, &len));
    assert(std::string(val, len) == "2");

    assert(parseYaml(sample, "DriverInfo:DriverCarRedLine:", &val, &len));
    assert(std::string(val, len) == "8450.5");

    assert(parseYaml(sample, "DriverInfo:Drivers:CarIdx:{2}CarPath:", &val, &len));
    assert(std::string(val, len) == "dallarap217");

    assert(parseYaml(sample, "DriverInfo:Drivers:CarIdx:{0}CarPath:", &val, &len));
    assert(std::string(val, len) == "mx5 mx52016");

    assert(!parseYaml(sample, "DriverInfo:Drivers:CarIdx:{99}CarPath:", &val, &len));
    assert(!parseYaml(sample, "NonExistent:Key:", &val, &len));
    assert(!parseYaml(nullptr, "DriverInfo:DriverCarIdx:", &val, &len));
}

void testIrsdkMirrorOpenErrors()
{
    IrsdkMirror mirror;
    assert(!mirror.open(nullptr));
    assert(!mirror.open("/tmp/irffb_definitely_does_not_exist_12345"));
    assert(!mirror.isOpen());
    assert(!mirror.isConnected());

    // Truncated file (< sizeof(irsdk_header)) must fail to open.
    char tmpl[] = "/tmp/irffb_trunc_XXXXXX";
    const int fd = ::mkstemp(tmpl);
    assert(fd >= 0);
    const char tiny[16]{};
    assert(::write(fd, tiny, sizeof(tiny)) == sizeof(tiny));
    ::close(fd);

    assert(!mirror.open(tmpl));
    ::unlink(tmpl);
}

void testIrsdkMirrorPollingAndVars()
{
    MockShmLayout shm;
    irsdk_header* hdr = shm.header();
    hdr->ver = IRSDK_VER;
    hdr->status = irsdk_stConnected;
    hdr->tickRate = 60;
    hdr->sessionInfoUpdate = 1;
    hdr->numVars = MockShmLayout::kNumVars;
    hdr->varHeaderOffset = MockShmLayout::kVarHeaderOffset;
    hdr->numBuf = 2;
    hdr->bufLen = MockShmLayout::kBufLen;
    hdr->varBuf[0].tickCount = 10;
    hdr->varBuf[0].bufOffset = MockShmLayout::kBuf0Offset;
    hdr->varBuf[1].tickCount = 9;
    hdr->varBuf[1].bufOffset = MockShmLayout::kBuf1Offset;

    shm.setVar(0, irsdk_float, 0, 1, "Speed");
    shm.setVar(1, irsdk_float, 4, 1, "RPM");
    shm.setVar(2, irsdk_bool, 8, 1, "IsOnTrack");
    shm.setVar(3, irsdk_float, 12, 6, "LFshockDefl_ST");

    shm.setSessionYaml(
        "---\n"
        "DriverInfo:\n"
        " DriverCarIdx: 1\n"
        " DriverCarRedLine: 7800.0\n"
        " Drivers:\n"
        " - CarIdx: 0\n"
        "   CarPath: mx5 mx52016\n"
        " - CarIdx: 1\n"
        "   CarPath: porsche992cup\n"
        "...\n");

    const float speed0 = 42.5f;
    const float rpm0 = 6100.0f;
    const uint8_t on_track0 = 1;
    shm.writeBufValue(0, 0, speed0);
    shm.writeBufValue(0, 4, rpm0);
    shm.writeBufValue(0, 8, on_track0);
    for (int i = 0; i < 6; ++i) {
        const float shock = 0.01f * static_cast<float>(i + 1);
        shm.writeBufValue(0, 12 + i * 4, shock);
    }
    shm.flush();

    IrsdkMirror mirror;
    assert(mirror.open(shm.path.c_str()));
    assert(mirror.isOpen());
    assert(mirror.isConnected());

    assert(mirror.varNameToIndex("Speed") == 0);
    assert(mirror.varNameToOffset("Speed") == 0);
    assert(mirror.varNameToOffset("RPM") == 4);
    assert(mirror.varNameToOffset("IsOnTrack") == 8);
    assert(mirror.varNameToOffset("LFshockDefl_ST") == 12);
    assert(mirror.varNameToIndex("MissingVar") == -1);
    assert(mirror.varNameToOffset("MissingVar") == -1);

    std::string car;
    assert(mirror.parseCarPath(car));
    assert(car == "porsche992cup");

    float redline = 0.0f;
    assert(mirror.parseCarRedline(redline));
    assert(redline > 7799.0f && redline < 7801.0f);

    std::vector<char> row;
    int32_t tick = -1;
    assert(mirror.pollNewData(row, &tick));
    assert(tick == 10);
    float read_speed = 0.0f;
    std::memcpy(&read_speed, row.data() + 0, sizeof(float));
    assert(read_speed == 42.5f);

    // Same tick must not trigger another update.
    assert(!mirror.pollNewData(row, &tick));

    // Newer tick in buf 1 must be picked up.
    const float speed1 = 55.25f;
    shm.writeBufValue(1, 0, speed1);
    hdr->varBuf[1].tickCount = 11;
    shm.flush();

    assert(mirror.pollNewData(row, &tick));
    assert(tick == 11);
    std::memcpy(&read_speed, row.data() + 0, sizeof(float));
    assert(read_speed == 55.25f);

    // Sim restart: tick resets to 1 (lower than 11) -> must still accept.
    const float speed_restart = 12.0f;
    shm.writeBufValue(0, 0, speed_restart);
    hdr->varBuf[0].tickCount = 1;
    hdr->varBuf[1].tickCount = 0;
    shm.flush();

    assert(mirror.pollNewData(row, &tick));
    assert(tick == 1);
    std::memcpy(&read_speed, row.data() + 0, sizeof(float));
    assert(read_speed == 12.0f);

    // Disconnected status -> isConnected() false and pollNewData() false.
    hdr->status = 0;
    hdr->varBuf[0].tickCount = 2;
    shm.flush();
    assert(!mirror.isConnected());
    assert(!mirror.pollNewData(row, &tick));

    // Telemetry tick timeout behavior
    hdr->status = irsdk_stConnected;
    hdr->varBuf[0].tickCount = 3;
    shm.flush();
    assert(mirror.pollNewData(row, &tick));
    assert(mirror.isConnected(1000));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(!mirror.isConnected(2)); // Timed out with 2ms timeout
    assert(mirror.isConnected(1000)); // Still alive within 1000ms timeout

    // Out-of-bounds sessionInfoOffset must safely return nullptr.
    hdr->status = irsdk_stConnected;
    hdr->sessionInfoOffset = static_cast<int32_t>(MockShmLayout::kTotalSize);
    shm.flush();
    assert(mirror.getSessionInfoStr() == nullptr);
    assert(!mirror.parseCarPath(car));
}

} // namespace

int main()
{
    std::printf("Running irFFB offline telemetry & YAML unit tests...\n");
    testYamlParser();
    std::printf("  [PASS] parseYaml multi-driver & edge cases\n");
    testIrsdkMirrorOpenErrors();
    std::printf("  [PASS] IrsdkMirror open/truncation error handling\n");
    testIrsdkMirrorPollingAndVars();
    std::printf("  [PASS] IrsdkMirror polling, variables, restart, bounds safety\n");
    std::printf("ALL TELEMETRY UNIT TESTS PASSED!\n");
    return 0;
}
