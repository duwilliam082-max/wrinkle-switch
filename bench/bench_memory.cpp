// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 内存快路径基准（对应性能预算：单次 try_resolve_fast ≤ 3ns）。
// M1 阶段只用来证明"这套 bench 框架已经在 CI 里跑"，阈值将在 bench 基线标定后写入。
#include <cstdio>

#include "core/interface/imemory.hpp"
#include "core/memory/linear_memory.hpp"
#include "platform/time.hpp"

namespace {

using namespace wrinkle;

struct BenchResult {
    double ns_per_op{};
    u64 ops{};
};

BenchResult measure_resolve(LinearMapMemory& memory, u64 iterations) {
    BenchResult result{};

    const auto start = platform::steady_nanoseconds();
    u64 hits = 0;
    for (u64 i = 0; i < iterations; ++i) {
        // 在窗口内循环访问，保证全部命中快路径
        const VAddr address = 0x8000'0000ULL + (i & 0xFFF);
        hits += memory.try_resolve_fast(address) != nullptr ? 1 : 0;
    }
    const auto elapsed = platform::steady_nanoseconds() - start;

    result.ops = hits;
    result.ns_per_op = hits == 0 ? 0.0
                                 : static_cast<double>(elapsed) / static_cast<double>(hits);
    return result;
}

}  // namespace

int main() {
    constexpr u64 kIterations = 5'000'000;
    LinearMapMemory memory{0x8000'0000ULL, 0x1000};

    // 预热一次，避免首次调用的冷启动噪声
    (void)measure_resolve(memory, 1000);

    const BenchResult result = measure_resolve(memory, kIterations);

    std::printf("bench.try_resolve_fast: %.3f ns/op (%llu ops)\n", result.ns_per_op,
                static_cast<unsigned long long>(result.ops));

    // 预算阈值按构建类型由 CMake 注入：Debug（含 ASan/TSan）慢一个量级，
    // Release/RelWithDebInfo 保持严格阈值。见 bench/CMakeLists.txt。
#ifndef WRINKLE_MEMORY_BENCH_BUDGET_NS
#define WRINKLE_MEMORY_BENCH_BUDGET_NS 3.0   // 直接编译时的保守默认值
#endif
    constexpr double kCurrentBudgetNs = WRINKLE_MEMORY_BENCH_BUDGET_NS;
    if (result.ns_per_op > kCurrentBudgetNs) {
        std::printf("[warn] exceeds budget %.1f ns/op\n", kCurrentBudgetNs);
        return 1;
    }
    return 0;
}
