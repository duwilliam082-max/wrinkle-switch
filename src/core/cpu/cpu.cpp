// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/cpu/cpu.hpp"

namespace wrinkle {

Result<u64> CpuBackend::run_slice(u64 max_ticks) noexcept {
    u64 ticks = 0;
    stop_ = StopReason::Budget;  // 默认值；Svc/Halted 分支会覆盖
    while (ticks < max_ticks && !paused_ && !regs_.halted) {
        const auto result = interp_.step();
        ++ticks;

        switch (result) {
            case AArch64Interpreter::StepResult::Ok:
                continue;
            case AArch64Interpreter::StepResult::Halted:
                halted_ = true;
                stop_ = StopReason::Halted;
                break;
            case AArch64Interpreter::StepResult::Svc:
                ++svc_count_;
                stop_ = StopReason::Svc;
                break;  // 陷入宿主：由上层决定如何处理（M2-A 暂停本时间片）
            case AArch64Interpreter::StepResult::Unknown:
                executed_ticks_ += ticks;
                last_error_ = "unknown instruction";
                return std::unexpected(
                    make_error(StatusCode::NotImplemented, "cpu: unknown instruction"));
            case AArch64Interpreter::StepResult::Fault:
                executed_ticks_ += ticks;
                last_error_ = "memory fault";
                return std::unexpected(
                    make_error(StatusCode::UnmappedAddress, "cpu: memory fault"));
        }
        break;
    }

    executed_ticks_ += ticks;
    return ticks;
}

}  // namespace wrinkle
