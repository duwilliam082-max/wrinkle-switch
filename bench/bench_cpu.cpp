// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// CPU 调度基准：测量"每条指令"的解释执行成本。
//
// 定位：M2-A 的解释器是"正确性优先"的参考实现（不是性能实现）。这个基准的价值
// 有两个：
//   1. 给出一个可复现的基线，作为 M2-B 引入 dynarmic/JIT 之后的对照组；
//   2. 在解释器被改坏（译码退化、访存路径变慢）时立刻报警。
//
// 预算阈值由构建系统按构建类型注入（见 bench/CMakeLists.txt）：
//   Release/RelWithDebInfo 50 ns/instr，Debug 2000 ns/instr。
#include <cstdio>
#include <vector>

#include "core/cpu/asm.hpp"
#include "core/cpu/cpu.hpp"
#include "core/memory/page_table_memory.hpp"
#include "platform/time.hpp"

#ifndef WRINKLE_CPU_BENCH_BUDGET_NS
#define WRINKLE_CPU_BENCH_BUDGET_NS 50.0
#endif

namespace {

using namespace wrinkle;
using namespace wrinkle::asm64;

constexpr VAddr kCodeBase = 0x1'0000'0000ULL;
constexpr VAddr kDataBase = 0x2'0000'0000ULL;

struct BenchResult {
    const char* name{};
    double ns_per_op{};
    u64 ops{};
};

void store_u32(std::byte* buffer, u32 value) noexcept {
    buffer[0] = static_cast<std::byte>(value & 0xFFu);
    buffer[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    buffer[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
    buffer[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
}

/// 搭建客户机内存并写入代码，返回执行到的指令条数
u64 run_program(const std::vector<u32>& code, u64 max_steps, double* ns_per_instr) {
    PageTableMemory memory;
    std::vector<std::byte> code_backing(PageTableMemory::kPageSize, std::byte{});
    std::vector<std::byte> data_backing(PageTableMemory::kPageSize, std::byte{});

    (void)memory.map(kCodeBase, code_backing.data(), code_backing.size(),
                     MemFlags::Read | MemFlags::Write | MemFlags::Execute, MemoryType::Code);
    (void)memory.map(kDataBase, data_backing.data(), data_backing.size(),
                     MemFlags::Read | MemFlags::Write, MemoryType::Normal);

    for (std::size_t i = 0; i < code.size(); ++i) {
        store_u32(code_backing.data() + i * 4, code[i]);
    }

    CpuBackend cpu{memory};
    cpu.regs().pc = kCodeBase;

    const auto start = platform::steady_nanoseconds();
    const auto result = cpu.run_slice(max_steps);
    const auto elapsed = platform::steady_nanoseconds() - start;

    if (!result.has_value()) {
        std::printf("[error] bench program failed: %.*s\n",
                    static_cast<int>(cpu.last_error().size()), cpu.last_error().data());
        *ns_per_instr = 0.0;
        return 0;
    }

    const u64 instructions = cpu.executed_ticks();
    *ns_per_instr = instructions == 0
                        ? 0.0
                        : static_cast<double>(elapsed) / static_cast<double>(instructions);
    return instructions;
}

BenchResult measure(const std::vector<u32>& code, u64 max_steps, const char* name) {
    BenchResult result{};
    result.name = name;
    result.ops = run_program(code, max_steps, &result.ns_per_op);
    return result;
}

void print_result(const BenchResult& result) {
    std::printf("bench.%-22s : %.3f ns/instr (%llu instr)\n", result.name, result.ns_per_op,
                static_cast<unsigned long long>(result.ops));
}

}  // namespace

int main() {
    constexpr u64 kLoopCount = 60'000;

    // 程序一：纯调度循环（ADD / ADD / CMP / B.LE）
    const std::vector<u32> dispatch_program{
        movz(0, 0),          // x0 = 累加器
        movz(1, 0),          // x1 = 计数器
        movz(2, 60000),      // x2 = 循环上限
        add_reg(0, 0, 1),    // loop: x0 += x1
        add_imm(1, 1, 1),    //       x1 += 1
        cmp_reg(1, 2),       //       比较 x1 与 x2
        b_cond(13, -3),      //       x1 <= x2 ? loop
        hlt(),
    };

    // 程序二：带访存的循环（STR / LDR）
    const std::vector<u32> memory_program{
        movz(0, 0),          // x0 = 累加器
        movz(1, 0),          // x1 = 计数器
        movz(2, 60000),      // x2 = 循环上限
        movz(3, 0x2, 2),     // x3 = 数据段基址 0x2'0000'0000
        str_imm(0, 3, 0),    // loop: [x3] = x0
        ldr_imm(4, 3, 0),    //       x4 = [x3]
        add_imm(1, 1, 1),    //       x1 += 1
        cmp_reg(1, 2),       //       比较 x1 与 x2
        b_cond(13, -4),      //       x1 <= x2 ? loop
        hlt(),
    };

    // 预热：把 icache/分支预测器/页表 TLB 拉到稳态
    (void)measure(dispatch_program, 64'000, "warmup");
    (void)measure(memory_program, 64'000, "warmup");

    const BenchResult dispatch = measure(dispatch_program, kLoopCount * 4 + 64, "cpu_dispatch_loop");
    const BenchResult memory = measure(memory_program, kLoopCount * 6 + 64, "cpu_load_store_loop");

    print_result(dispatch);
    print_result(memory);

    constexpr double kBudgetNs = WRINKLE_CPU_BENCH_BUDGET_NS;
    if (dispatch.ns_per_op > kBudgetNs) {
        std::printf("[warn] dispatch loop exceeds budget %.1f ns/instr\n", kBudgetNs);
        return 1;
    }
    return 0;
}
