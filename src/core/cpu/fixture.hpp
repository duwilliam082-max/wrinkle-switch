// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 指令级 fixture 框架。
//
// 为什么需要它：解释器最怕"某条指令的边界条件写错了"。纯手写单条测试
// 无法覆盖寄存器组合、标志位、内存副作用的交叉。fixture 把
//   输入（初始寄存器 + 指令序列 + 初始内存）
//   期望（寄存器 / PC / NZCV / 内存 / 停止原因）
// 变成一份声明式数据，测试只负责比对，失败信息由框架统一生成。
//
// 约束：M2-A 的 fixture 解释器与 core/cpu/aarch64_interpreter.cpp 是同一份实现，
// 因此这里验证的是"解释器自洽 + 编码器与译码器一致"，而不是与真实硬件一致。
// 真实硬件一致性要等 M2-B 引入 dynarmic 之后用交叉编译产物做差分测试。
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/cpu/cpu.hpp"
#include "core/interface/types.hpp"
#include "core/memory/page_table_memory.hpp"

namespace wrinkle {

// ---------------------------------------------------------------- 客户机地址布局
// 三段互不重叠的 4KiB 页：代码 / 数据 / 栈（M2-A 未实现 SP，栈段仅占位）
inline constexpr VAddr kFixtureCodeBase = 0x1'0000'0000ULL;
inline constexpr VAddr kFixtureDataBase = 0x2'0000'0000ULL;
inline constexpr VAddr kFixtureStackBase = 0x3'0000'0000ULL;

/// 通用寄存器期望（index 0..30，31 表示 XZR）
struct RegisterExpect {
    unsigned index{};
    u64 value{};
};

/// 8 字节内存期望（地址必须是 8 字节对齐）
struct MemoryExpect {
    VAddr addr{};
    u64 value{};
};

/// 一条 fixture：完整的输入 + 完整的期望
struct CpuFixture {
    std::string_view name{};

    /// 指令序列（按序放在 kFixtureCodeBase 起的连续地址上）
    std::vector<u32> code{};

    /// 初始寄存器值
    std::vector<RegisterExpect> initial_x{};

    /// 初始内存（写入数据段）
    std::vector<MemoryExpect> init_mem{};

    /// 最多执行多少条指令（防止死循环把测试挂死）
    u64 max_steps{64};

    /// 期望的寄存器值
    std::vector<RegisterExpect> expect_x{};

    std::optional<u64> expect_pc{};
    std::optional<u64> expect_nzcv{};
    std::optional<u64> expect_svc_count{};

    /// 期望的内存值
    std::vector<MemoryExpect> expect_mem{};

    /// 程序是否以 HLT 正常结束
    bool expect_halted{false};

    /// 是否预期遇到未实现指令（执行应当报错返回）
    bool expect_unknown{false};

    /// 是否预期遇到访存故障（例如 STR 到未映射地址）
    bool expect_fault{false};
};

/// fixture 运行结果（失败时 message 里带具体差异）
struct FixtureResult {
    bool ok{true};
    std::string message{};

    u64 steps{0};        ///< 实际执行的指令条数
    u64 svc_count{0};    ///< 触发的 SVC 次数
    u64 pc{0};           ///< 结束时的 PC
    u64 nzcv{0};         ///< 结束时的标志位
    bool halted{false};  ///< 是否以 HLT 结束
    bool faulted{false}; ///< 是否以故障（未映射取指）结束
    bool fell_off_end{false}; ///< 是否跑到了代码段末尾之外（正常结束）
    std::vector<u64> x{};///< 结束时的 x0..x31
};

/// 执行一条 fixture 并逐项比对期望
[[nodiscard]] FixtureResult run_cpu_fixture(const CpuFixture& fixture);

}  // namespace wrinkle
