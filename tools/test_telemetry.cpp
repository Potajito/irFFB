#include "telemetry/irsdk_linux.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_running{true};

void handleSignal(int)
{
    g_running.store(false, std::memory_order_relaxed);
}

struct VarSlot
{
    int offset = -1;
    int count = 0;
    int type = -1;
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
    slot.type = vh->type;
    return slot;
}

void printUsage(const char* prog)
{
    std::printf(
        "Usage: %s [options]\n"
        "  --path <file>      Shared memory path (default: %s)\n"
        "  --duration <sec>   Stop after N seconds (default: run until Ctrl+C)\n"
        "  --no-wait          Exit immediately if shared memory is unavailable\n"
        "  -h, --help         Show this help\n",
        prog, IRSDK_MIRROR_PATH);
}

} // namespace

int main(int argc, char** argv)
{
    const char* shm_path = IRSDK_MIRROR_PATH;
    double max_duration_sec = 0.0;
    bool wait_for_shm = true;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--path") == 0 && i + 1 < argc) {
            shm_path = argv[++i];
        } else if (std::strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            max_duration_sec = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--no-wait") == 0) {
            wait_for_shm = false;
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

    IrsdkMirror mirror;
    std::printf("Opening %s...\n", shm_path);
    while (g_running.load(std::memory_order_relaxed) && !mirror.open(shm_path)) {
        if (!wait_for_shm) {
            std::fprintf(stderr, "Failed to open %s\n", shm_path);
            return 1;
        }
        static bool printed_wait = false;
        if (!printed_wait) {
            std::printf("Waiting for %s (start iRacing under Winecarte)...\n", shm_path);
            printed_wait = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    if (!g_running.load(std::memory_order_relaxed)) {
        return 0;
    }

    const auto start_time = std::chrono::steady_clock::now();
    std::vector<char> row_buf;

    int32_t last_session_update = -1;
    int32_t prev_tick = -1;
    bool vars_resolved = false;
    VarSlot rpm_slot;
    VarSlot lf_shock_slot;
    VarSlot rf_shock_slot;

    std::string car_name = "<unknown>";
    float car_redline = 0.0f;

    using Clock = std::chrono::steady_clock;
    auto prev_tick_time = Clock::now();
    auto last_report_time = Clock::now();

    uint64_t total_ticks = 0;
    uint64_t skipped_ticks = 0;
    uint64_t window_ticks = 0;
    double window_dt_sum_ms = 0.0;
    double window_dt_min_ms = std::numeric_limits<double>::max();
    double window_dt_max_ms = 0.0;

    bool printed_waiting_conn = false;

    while (g_running.load(std::memory_order_relaxed)) {
        if (max_duration_sec > 0.0) {
            const double elapsed =
                std::chrono::duration<double>(Clock::now() - start_time).count();
            if (elapsed >= max_duration_sec) {
                break;
            }
        }

        if (!mirror.isConnected()) {
            if (!printed_waiting_conn) {
                std::printf("Mapped %s, waiting for iRacing connection (status & irsdk_stConnected)...\n",
                            shm_path);
                printed_waiting_conn = true;
            }
            vars_resolved = false;
            prev_tick = -1;
            last_session_update = -1;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        printed_waiting_conn = false;

        const irsdk_header* hdr = mirror.getHeader();
        if (hdr && hdr->sessionInfoUpdate != last_session_update) {
            last_session_update = hdr->sessionInfoUpdate;
            if (!mirror.parseCarPath(car_name)) {
                car_name = "<unknown>";
            }
            if (!mirror.parseCarRedline(car_redline)) {
                car_redline = 0.0f;
            }
            std::printf("[SessionInfo #%d] ver=%d tickRate=%d Hz numVars=%d bufLen=%d | Car: %s | Redline: %.0f RPM\n",
                        last_session_update, hdr->ver, hdr->tickRate, hdr->numVars, hdr->bufLen,
                        car_name.c_str(), car_redline);
        }

        if (!vars_resolved) {
            rpm_slot = findVar(mirror, "RPM");
            lf_shock_slot = findVar(mirror, "LFshockDefl_ST");
            rf_shock_slot = findVar(mirror, "RFshockDefl_ST");
            std::printf("Vars: RPM(off=%d,cnt=%d) LFshockDefl_ST(off=%d,cnt=%d) RFshockDefl_ST(off=%d,cnt=%d)\n",
                        rpm_slot.offset, rpm_slot.count,
                        lf_shock_slot.offset, lf_shock_slot.count,
                        rf_shock_slot.offset, rf_shock_slot.count);
            vars_resolved = true;
        }

        int32_t tick = -1;
        if (mirror.pollNewData(row_buf, &tick)) {
            const auto now = Clock::now();
            if (prev_tick >= 0) {
                const double dt_ms = std::chrono::duration<double, std::milli>(now - prev_tick_time).count();
                window_dt_sum_ms += dt_ms;
                window_dt_min_ms = std::min(window_dt_min_ms, dt_ms);
                window_dt_max_ms = std::max(window_dt_max_ms, dt_ms);
                if (tick > prev_tick + 1) {
                    skipped_ticks += static_cast<uint64_t>(tick - prev_tick - 1);
                }
            }
            prev_tick = tick;
            prev_tick_time = now;
            total_ticks++;
            window_ticks++;

            const double since_report = std::chrono::duration<double>(now - last_report_time).count();
            if (since_report >= 1.0) {
                const double hz = static_cast<double>(window_ticks) / since_report;
                const double avg_ms = window_ticks > 1 ? (window_dt_sum_ms / static_cast<double>(window_ticks)) : 0.0;
                const double min_ms = window_dt_min_ms < 1e9 ? window_dt_min_ms : 0.0;

                float rpm = 0.0f;
                if (rpm_slot.offset >= 0 &&
                    static_cast<size_t>(rpm_slot.offset) + sizeof(float) <= row_buf.size()) {
                    std::memcpy(&rpm, row_buf.data() + rpm_slot.offset, sizeof(float));
                }

                auto read_shock = [&](const VarSlot& slot, float* dst, int max_n) -> int {
                    if (slot.offset < 0 || slot.count <= 0) {
                        return 0;
                    }
                    const int n = std::min(slot.count, max_n);
                    const size_t bytes = static_cast<size_t>(n) * sizeof(float);
                    if (static_cast<size_t>(slot.offset) + bytes > row_buf.size()) {
                        return 0;
                    }
                    std::memcpy(dst, row_buf.data() + slot.offset, bytes);
                    return n;
                };

                float lf[8]{};
                float rf[8]{};
                const int lf_n = read_shock(lf_shock_slot, lf, 8);
                const int rf_n = read_shock(rf_shock_slot, rf, 8);

                std::printf("tick=%d | %.2f Hz (dt avg=%.2f min=%.2f max=%.2f ms, skipped=%llu) | Car=%s | RPM=%.0f",
                            tick, hz, avg_ms, min_ms, window_dt_max_ms,
                            static_cast<unsigned long long>(skipped_ticks),
                            car_name.c_str(), rpm);
                if (lf_n > 0) {
                    std::printf(" | LF_ST[%d]=(%.5f..%.5f)", lf_n, lf[0], lf[lf_n - 1]);
                }
                if (rf_n > 0) {
                    std::printf(" | RF_ST[%d]=(%.5f..%.5f)", rf_n, rf[0], rf[rf_n - 1]);
                }
                std::printf("\n");

                last_report_time = now;
                window_ticks = 0;
                window_dt_sum_ms = 0.0;
                window_dt_min_ms = std::numeric_limits<double>::max();
                window_dt_max_ms = 0.0;
            }
        } else {
            // Sleep briefly (~500 us) so we catch 60 Hz (16.67 ms) ticks with low CPU overhead.
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    }

    std::printf("Stopped. Total ticks observed: %llu, skipped: %llu\n",
                static_cast<unsigned long long>(total_ticks),
                static_cast<unsigned long long>(skipped_ticks));
    return 0;
}
