#include "test_helpers.h"
#include "dsp/adaptive_smoother.h"
#include "dsp/car_profiles.h"
#include "dsp/dynamic_damping.h"
#include "dsp/effects.h"
#include "dsp/ffb_engine.h"
#include "dsp/nlms_predictor.h"
#include "dsp/transient_enhancer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <new>
#include <thread>
#include <vector>

// -----------------------------------------------------------------------------
// Global heap allocation hook for real-time verification
// -----------------------------------------------------------------------------
static std::atomic<bool> g_track_allocations{false};
static std::atomic<uint64_t> g_allocation_count{0};
static std::atomic<size_t> g_allocated_bytes{0};

void* operator new(size_t size)
{
    if (g_track_allocations.load(std::memory_order_relaxed)) {
        g_allocation_count.fetch_add(1, std::memory_order_relaxed);
        g_allocated_bytes.fetch_add(size, std::memory_order_relaxed);
    }
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}

void* operator new[](size_t size)
{
    if (g_track_allocations.load(std::memory_order_relaxed)) {
        g_allocation_count.fetch_add(1, std::memory_order_relaxed);
        g_allocated_bytes.fetch_add(size, std::memory_order_relaxed);
    }
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete[](void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, size_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, size_t) noexcept
{
    std::free(p);
}

using namespace irffb;
using namespace irffb::test;

void testCadence720Hz()
{
    std::printf("--- Benchmark 1: 720 Hz Output Cadence (1,380 us) Monotonic Timing ---\n");

    constexpr size_t kIterations = 1440; // 2.0 seconds at 720 Hz
    constexpr uint64_t kTargetIntervalNs = 1'380'000ULL; // 1,380 us

    std::vector<double> intervals_us;
    intervals_us.reserve(kIterations);

    uint64_t next_tick = monotonicNowNs() + kTargetIntervalNs;

    for (size_t i = 0; i < kIterations; ++i) {
        // Sleep until shortly before deadline, then spin-wait for sub-microsecond precision
        const uint64_t now_pre = monotonicNowNs();
        if (next_tick > now_pre) {
            const uint64_t remaining_ns = next_tick - now_pre;
            if (remaining_ns > 200'000ULL) { // > 200 us: sleep for coarse portion
                const timespec req{0, static_cast<long>(remaining_ns - 150'000ULL)};
                ::nanosleep(&req, nullptr);
            }
            while (monotonicNowNs() < next_tick) {
                #if defined(__x86_64__) || defined(_M_X64)
                __builtin_ia32_pause();
                #endif
            }
        }

        const uint64_t tick_now = monotonicNowNs();
        if (i > 0) {
            const double dt = static_cast<double>(tick_now - (next_tick - kTargetIntervalNs)) / 1000.0;
            intervals_us.push_back(dt);
        }
        next_tick += kTargetIntervalNs;
    }

    std::sort(intervals_us.begin(), intervals_us.end());
    double sum = 0.0;
    for (double dt : intervals_us) sum += dt;
    const double mean = sum / static_cast<double>(intervals_us.size());
    const double p50 = percentile(intervals_us, 0.50);
    const double p95 = percentile(intervals_us, 0.95);
    const double p99 = percentile(intervals_us, 0.99);
    const double min_dt = intervals_us.front();
    const double max_dt = intervals_us.back();

    std::printf("  720 Hz Cadence over %zu ticks:\n", intervals_us.size());
    std::printf("    Target: 1380.0 us | Mean: %.2f us | Min: %.1f us | P50: %.1f us | P95: %.1f us | P99: %.1f us | Max: %.1f us\n",
                mean, min_dt, p50, p95, p99, max_dt);

    checkNear(mean, 1380.0, 50.0, "Mean 720 Hz loop interval is within 50 us of 1,380 us target");
    check(p95 < 1600.0, "95th percentile cadence is < 1600 us (strict real-time stability)");
}

void testNlmsPredictionLoopBenchmark()
{
    std::printf("--- Benchmark 2: SIMD NLMS Prediction Loop (< 50 us on x86_64) ---\n");

    NlmsPredictor pred;
    pred.setHorizon(6);

    std::array<float, 6> frame = {12.0f, 12.5f, 13.0f, 13.2f, 13.6f, 14.0f};
    constexpr int kWarmup = 100;
    constexpr int kBenchmarkIterations = 20000;

    for (int i = 0; i < kWarmup; ++i) {
        pred.ingestFrameAndPredict(frame, 0.1f, 0.5f, -0.02f, 0.01f, 30.0f, 6);
        for (size_t s = 0; s < 6; ++s) {
            pred.process(s, frame[s], frame[5], frame, 1.5f, 5.0f);
        }
    }

    const uint64_t t0 = monotonicNowNs();

    for (int i = 0; i < kBenchmarkIterations; ++i) {
        pred.ingestFrameAndPredict(frame, 0.1f + static_cast<float>(i % 10) * 0.001f,
                                  0.5f, -0.02f, 0.01f, 30.0f, 6);
        for (size_t s = 0; s < 6; ++s) {
            pred.process(s, frame[s], frame[5], frame, 1.5f, 5.0f);
        }
    }

    const uint64_t t1 = monotonicNowNs();
    const double total_us = static_cast<double>(t1 - t0) / 1000.0;
    const double us_per_frame = total_us / static_cast<double>(kBenchmarkIterations);

    std::printf("  SIMD NLMS loop: %d frames (including 6 sub-ticks per frame) executed in %.1f us\n",
                kBenchmarkIterations, total_us);
    std::printf("  Execution time per frame: %.3f us (Target: < 50.0 us)\n", us_per_frame);

    check(us_per_frame < 50.0, "SIMD NLMS prediction loop takes < 50 us per frame on x86_64");
    check(us_per_frame < 5.0,  "SIMD NLMS prediction loop is highly optimized (< 5 us per frame)");
}

void testIntegratedFullDspPipelineBenchmark()
{
    std::printf("--- Benchmark 3: Full Integrated 720 Hz DSP Pipeline Per-Tick Budget ---\n");

    FfbEngine engine;
    DspSettings settings;
    settings.mode = FfbMode::Predictive720;
    settings.max_force = 30;
    settings.prediction_enabled = true;
    settings.soft_limiter_enabled = true;
    settings.adaptive_smoother_enabled = true;
    settings.adaptive_smoother_amount = 0.5f;
    settings.dynamic_damping_enabled = true;
    settings.transient_enhancer_enabled = true;
    settings.slew_compressor_enabled = true;
    settings.slew_limiter_enabled = true;

    TelemetryFrame frame;
    frame.is_on_track = true;
    frame.speed = 35.0f;
    frame.steer = 0.25f;
    frame.steer_max = 8.0f;
    frame.has_sw_torque_st = true;
    frame.sw_torque_st = {15.0f, 15.2f, 15.5f, 15.8f, 16.0f, 16.3f};

    constexpr int kFrames = 2000; // 24,000 720 Hz ticks
    const uint64_t t0 = monotonicNowNs();

    for (int f = 0; f < kFrames; ++f) {
        std::array<int32_t, kDirect720Samples> samples{};
        const size_t n = engine.upsampleTelemetryFrame(frame, settings, samples);
        for (size_t i = 0; i < n; ++i) {
            bool clipped = false;
            engine.effects().finalizeForce(samples[i], 0.0f, settings, clipped, 1.0f / 720.0f);
        }
    }

    const uint64_t t1 = monotonicNowNs();
    const double total_us = static_cast<double>(t1 - t0) / 1000.0;
    const double total_ticks = static_cast<double>(kFrames * 12);
    const double us_per_tick = total_us / total_ticks;

    std::printf("  Integrated 720 Hz DSP: %.0f ticks in %.1f us (%.3f us/tick | budget: 1,380 us)\n",
                total_ticks, total_us, us_per_tick);

    check(us_per_tick < 50.0, "Per-tick execution time of full DSP chain is < 50 us");
    check(us_per_tick < 5.0,  "Per-tick execution overhead is < 0.4% of total real-time budget");
}

void testZeroHeapAllocationsDuringRealtimeLoop()
{
    std::printf("--- Benchmark 4: Strict Zero-Heap Allocation Verification ---\n");

    FfbEngine engine;
    DspSettings settings;
    settings.mode = FfbMode::Predictive720;
    settings.max_force = 30;
    settings.prediction_enabled = true;
    settings.soft_limiter_enabled = true;
    settings.adaptive_smoother_enabled = true;
    settings.dynamic_damping_enabled = true;
    settings.transient_enhancer_enabled = true;
    settings.slew_compressor_enabled = true;
    settings.slew_limiter_enabled = true;

    TelemetryFrame frame;
    frame.is_on_track = true;
    frame.speed = 30.0f;
    frame.steer = 0.20f;
    frame.steer_max = 8.0f;
    frame.has_sw_torque_st = true;
    frame.sw_torque_st = {14.0f, 14.2f, 14.5f, 14.8f, 15.0f, 15.2f};

    // Warm up structures
    std::array<int32_t, kDirect720Samples> warmup_samples{};
    engine.upsampleTelemetryFrame(frame, settings, warmup_samples);

    // ACTIVATE HEAP ALLOCATION TRACKING
    g_allocation_count.store(0);
    g_allocated_bytes.store(0);
    g_track_allocations.store(true);

    // Run 500 frames = 6,000 real-time ticks
    constexpr int kTestFrames = 500;
    for (int f = 0; f < kTestFrames; ++f) {
        std::array<int32_t, kDirect720Samples> samples{};
        const size_t n = engine.upsampleTelemetryFrame(frame, settings, samples);
        for (size_t i = 0; i < n; ++i) {
            bool clipped = false;
            const int32_t out = engine.effects().finalizeForce(samples[i], 0.0f, settings, clipped, 1.0f / 720.0f);
            (void)out;
        }
        engine.effects().stepProtection(1.0f / 60.0f, settings);
    }

    g_track_allocations.store(false);

    const uint64_t allocs = g_allocation_count.load();
    const size_t bytes = g_allocated_bytes.load();

    std::printf("  Live Real-Time Processing Allocations over %d frames (6000 ticks): %llu allocs (%zu bytes)\n",
                kTestFrames, static_cast<unsigned long long>(allocs), bytes);

    check(allocs == 0, "Zero heap allocations during live real-time FFB processing (strict real-time safety)");
}

int main()
{
    std::printf("=== Running test_realtime_benchmarks (MAIRA Step 5.2 Verification) ===\n");
    testCadence720Hz();
    testNlmsPredictionLoopBenchmark();
    testIntegratedFullDspPipelineBenchmark();
    testZeroHeapAllocationsDuringRealtimeLoop();

    if (g_failures == 0) {
        std::printf(">>> ALL REAL-TIME BENCHMARKS PASSED! <<<\n");
        return 0;
    }
    std::fprintf(stderr, ">>> %d REAL-TIME BENCHMARK(S) FAILED! <<<\n", g_failures);
    return 1;
}
