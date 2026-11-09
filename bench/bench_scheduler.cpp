// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 虚拟时钟基准：测量 advance(tick) 在空队列与 N 个 pending 时的开销。
#include <atomic>
#include <cstdio>
#include <vector>

#include "core/kernel/virtual_scheduler.hpp"
#include "platform/time.hpp"

namespace {

using namespace wrinkle;

void noop_callback(void* /*ctx*/) {}

double measure_advance_ns(VirtualScheduler& s, u64 iterations) {
    const auto start = platform::steady_nanoseconds();
    for (u64 i = 0; i < iterations; ++i) {
        (void)s.advance(1);
    }
    const auto elapsed = platform::steady_nanoseconds() - start;
    return static_cast<double>(elapsed) / static_cast<double>(iterations);
}

}  // namespace

int main() {
    constexpr u64 kIterations = 1'000'000;

    VirtualScheduler empty{RunMode::Deterministic};
    // 预热
    (void)empty.advance(1);
    const double empty_ns = measure_advance_ns(empty, kIterations);

    VirtualScheduler with_pending{RunMode::Deterministic};
    // 排入 100 个远期回调（不会触发），测量“空扫描堆顶”的开销
    for (int i = 0; i < 100; ++i) {
        (void)with_pending.schedule(1'000'000'000ULL, noop_callback, nullptr);
    }
    const double pending_ns = measure_advance_ns(with_pending, kIterations);

    std::printf("bench.advance_empty    : %.3f ns/op (%llu ops)\n", empty_ns,
                static_cast<unsigned long long>(kIterations));
    std::printf("bench.advance_100pend   : %.3f ns/op (%llu ops)\n", pending_ns,
                static_cast<unsigned long long>(kIterations));
    return 0;
}
