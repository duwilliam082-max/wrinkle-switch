// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// AArch64 子集解释器。仅实现 M2-A 所需指令，足以跑自制 homebrew 与指令 fixture。
// 解码依据 ARM Architecture Reference Manual 的固定 32-bit 编码。
#pragma once

#include "core/cpu/registers.hpp"
#include "core/interface/imemory.hpp"

namespace wrinkle {

class AArch64Interpreter {
public:
    enum class StepResult {
        Ok,
        Halted,    // 执行了 HLT 伪指令
        Svc,       // SVC 指令：陷入宿主侧（M2-A 暂停执行）
        Unknown,   // 未实现的指令
        Fault,     // 取指/访存故障（例如跳到未映射地址）
    };

    AArch64Interpreter(IMemory& memory, Regs& regs) : memory_(memory), regs_(regs) {}

    // 执行当前 PC 处的一条指令；返回该条指令的执行结果。
    [[nodiscard]] StepResult step() noexcept;

    [[nodiscard]] u64 svc_imm() const noexcept { return svc_imm_; }
    [[nodiscard]] StepResult last_result() const noexcept { return last_result_; }

private:
    [[nodiscard]] u32 fetch_() noexcept;
    void execute_(u32 inst) noexcept;

    // 工具
    [[nodiscard]] bool cond_pass(unsigned cond) const noexcept;
    void set_sub_flags(u64 a, u64 b) noexcept;
    void set_add_flags(u64 a, u64 b, u64 result) noexcept;

    IMemory& memory_;
    Regs& regs_;
    u64 svc_imm_{0};
    StepResult last_result_{StepResult::Ok};
    bool pc_dirty_{false};  // execute_ 内的分支已写 pc（含偏移 0 的自旋分支）
};

}  // namespace wrinkle
