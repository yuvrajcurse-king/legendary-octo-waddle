#pragma once
// QUADREST Phase 5 - built-in A/B benchmark. It measures how much raw CPU and memory throughput a program gets WHILE everything
// else on the PC keeps running, so running it before and after an optimization shows whether background apps were really in the way.
//   * CPU kernel: independent 64-bit mixing chains on every logical processor.   * Memory kernel: streaming read-modify-write over a buffer sized from RAM.
// It is not a game benchmark and says nothing about FPS. Results are reported as the MEDIAN of several runs with a noise band (MAD);
// a change is only called a change when it exceeds both the noise and 3 %.
#include "adaptive/policy.h"
#include "adaptive/session_report.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

namespace quadrest::bench {

struct BenchSpec { unsigned threads = 1; double secondsPerRun = 2.0; unsigned runs = 3; size_t memBytes = 32u << 20; };

struct BenchPlan { bool allowed = false; std::string reason; BenchSpec spec; };

// Adapts the benchmark to the PC: shorter on weak PCs, sized from RAM, refused on battery or when the CPU is already hot.
inline BenchPlan planBenchmark(const adapt::HardwareProfile& h, const adapt::AdaptivePolicy& p, const adapt::PowerContext& pw, bool cpuHot) {
    BenchPlan b;
    if (pw.onBattery) { b.reason = "Not on battery: a benchmark drains the battery and heats the laptop. Plug in first."; return b; }
    if (cpuHot) { b.reason = "The CPU is already hot. Let it cool down first so the benchmark is not skewed by throttling."; return b; }
    if (p.monitorOnly && h.virtualMachine) { b.reason = "Inside a virtual machine results mostly reflect the host's scheduling, so the benchmark is not offered."; return b; }
    b.allowed = true;
    b.spec.threads = std::max(1u, h.logicalCores);
    b.spec.secondsPerRun = p.tier == adapt::Tier::Entry ? 1.5 : 2.0;
    b.spec.runs = 3;
    const double ram = h.ramGb();
    b.spec.memBytes = (size_t)std::clamp(ram * 1024.0 * 1048576.0 / 64.0, 16.0 * 1048576.0, 128.0 * 1048576.0);   // 1/64 of RAM, 16..128 MB
    return b;
}

struct BenchResult {
    std::vector<double> cpu, mem;      // per run: CPU in Mops/s, memory in MB/s
    bool cancelled = false;
    static double median(std::vector<double> v) { if (v.empty()) return 0; std::sort(v.begin(), v.end()); const size_t n = v.size(); return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]); }
    static double mad(const std::vector<double>& v) { if (v.empty()) return 0; const double m = median(v); std::vector<double> d; for (double x : v) d.push_back(std::fabs(x - m)); return median(d); }
    double cpuMedian() const { return median(cpu); }
    double memMedian() const { return median(mem); }
    bool ok() const { return !cancelled && cpu.size() >= 3 && mem.size() >= 3; }
};

namespace detail {
inline double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

inline double cpuRun(unsigned threads, double seconds, const std::atomic<bool>& cancel) {
    std::vector<uint64_t> ops(threads, 0), sink(threads, 0);
    std::vector<std::thread> th;
    const double end = now() + seconds;
    for (unsigned t = 0; t < threads; ++t)
        th.emplace_back([&, t] {
            uint64_t a = 0x9E3779B97F4A7C15ull + t, b = 0xD1B54A32D192ED03ull, c = 12345 + t, d = 987654321;
            uint64_t n = 0;
            while (!cancel.load(std::memory_order_relaxed) && now() < end) {
                for (int i = 0; i < 200000; ++i) {                  // four independent chains: keeps a core's execution units busy
                    a = a * 6364136223846793005ull + 1442695040888963407ull; b ^= b << 13; b ^= b >> 7; b ^= b << 17;
                    c = (c ^ (c >> 29)) * 0xBF58476D1CE4E5B9ull; d += (d << 5) ^ (d >> 3) ^ a;
                }
                n += 200000;
            }
            ops[t] = n; sink[t] = a ^ b ^ c ^ d;
        });
    for (auto& x : th) x.join();
    uint64_t total = std::accumulate(ops.begin(), ops.end(), (uint64_t)0);
    volatile uint64_t keep = std::accumulate(sink.begin(), sink.end(), (uint64_t)0); (void)keep;
    return (double)total / seconds / 1e6;                                  // million loop iterations per second
}

inline double memRun(unsigned threads, size_t bytes, double seconds, const std::atomic<bool>& cancel) {
    const unsigned useThreads = std::max(1u, std::min(threads, 4u));     // a few threads already saturate memory bandwidth
    const size_t per = std::max<size_t>(1u << 20, bytes / useThreads) / 8;
    std::vector<uint64_t> moved(useThreads, 0);
    std::vector<std::thread> th;
    const double end = now() + seconds;
    for (unsigned t = 0; t < useThreads; ++t)
        th.emplace_back([&, t] {
            std::vector<uint64_t> buf(per, t + 1);
            uint64_t acc = 0, bytesDone = 0;
            while (!cancel.load(std::memory_order_relaxed) && now() < end) {
                for (size_t i = 0; i < per; ++i) { buf[i] = buf[i] * 3 + acc; acc += buf[i]; }
                bytesDone += per * 8 * 2;                                  // read + write
            }
            moved[t] = bytesDone; if (acc == 42) buf[0] = 0;
        });
    for (auto& x : th) x.join();
    uint64_t total = std::accumulate(moved.begin(), moved.end(), (uint64_t)0);
    return (double)total / seconds / 1048576.0;
}
} // namespace detail

// progress(done, total) is optional. Blocking: call it from a worker thread.
inline BenchResult runBenchmark(const BenchSpec& s, const std::atomic<bool>& cancel, const std::function<void(unsigned, unsigned)>& progress = {}) {
    BenchResult r;
    detail::cpuRun(s.threads, 0.1, cancel);            // warm-up (clocks, caches), result discarded
    for (unsigned i = 0; i < s.runs && !cancel.load(); ++i) {
        r.cpu.push_back(detail::cpuRun(s.threads, s.secondsPerRun, cancel));
        r.mem.push_back(detail::memRun(s.threads, s.memBytes, s.secondsPerRun, cancel));
        if (progress) progress(i + 1, s.runs);
    }
    r.cancelled = cancel.load();
    return r;
}

struct BenchCompare {
    bool valid = false;
    double cpuPct = 0, memPct = 0, cpuNoisePct = 0, memNoisePct = 0;
    adapt::Verdict cpu = adapt::Verdict::Insufficient, mem = adapt::Verdict::Insufficient, overall = adapt::Verdict::Insufficient;
};

inline adapt::Verdict judge(const std::vector<double>& a, const std::vector<double>& b, double& pct, double& noisePct) {
    const double ma = BenchResult::median(a), mb = BenchResult::median(b);
    if (ma <= 0) return adapt::Verdict::Insufficient;
    pct = 100.0 * (mb - ma) / ma;
    const double sa = 1.4826 * BenchResult::mad(a), sb = 1.4826 * BenchResult::mad(b);
    noisePct = 100.0 * 2.0 * std::sqrt(sa * sa / (double)a.size() + sb * sb / (double)b.size()) / ma;
    if (std::fabs(pct) <= noisePct || std::fabs(pct) < 3.0) return adapt::Verdict::NoChange;
    return pct > 0 ? adapt::Verdict::Better : adapt::Verdict::Worse;     // higher throughput = better
}

inline BenchCompare compareBench(const BenchResult& before, const BenchResult& after) {
    BenchCompare c;
    if (!before.ok() || !after.ok()) return c;
    c.valid = true;
    c.cpu = judge(before.cpu, after.cpu, c.cpuPct, c.cpuNoisePct);
    c.mem = judge(before.mem, after.mem, c.memPct, c.memNoisePct);
    c.overall = (c.cpu == adapt::Verdict::Worse || c.mem == adapt::Verdict::Worse) ? adapt::Verdict::Worse
              : (c.cpu == adapt::Verdict::Better || c.mem == adapt::Verdict::Better) ? adapt::Verdict::Better : adapt::Verdict::NoChange;
    return c;
}

} // namespace quadrest::bench
