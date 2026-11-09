// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// CpuBackend：ICpuBackend 的实现。M2-A 用解释器跑指令子集；
// 后续 M2-B 会把 ICpuBackend 的另一实现挂到 dynarmic（V0）或自研 JIT（V1）。
#pragma once

#include <cstdint>
#include <string_view>

#include "core/cpu/aarch64_interpreter.hpp"
#include "core/cpu/registers.hpp"
#include "core/interface/imemory.hpp"
#include "core/interface/subsystems.hpp"

namespace wrinkle {

class CpuBackend final : public ICpuBackend {
public:
    explicit CpuBackend(IMemory& memory) : memory_(memory), interp_(memory, regs_) {}

    CpuBackend(const CpuBackend&) = delete;
    CpuBackend& operator=(const CpuBackend&) = delete;

    [[nodiscard]] Result<u64> run_slice(u64 max_ticks) noexcept final;

    void invalidate_code_range(VAddr /*begin*/, VAddr /*end*/) noexcept final {
        // 解释器无代码缓存，无需失效；M2-B 引入 JIT 后此函数才有实质作用
    }

    void pause() noexcept final { paused_ = true; }
    [[nodiscard]] bool paused() const noexcept final { return paused_; }

    /// 解除暂停（M2-A 只用于测试与冒烟：SVC 陷入后由宿主决定是否继续）
    void resume() noexcept final { paused_ = false; }

    /// 上一个 run_slice 的结束原因。内核（M2-B）据此区分"SVC 陷入"与"预算耗尽"，
    /// 避免 SVC 恰好落在片尾时被误当作预算耗尽而丢失陷入。
    [[nodiscard]] StopReason stop_reason() const noexcept final { return stop_; }

    /// 最近一次 SVC 的 imm16（SVC 号）。仅当 stop_reason() == Svc 时有意义。
    [[nodiscard]] u64 svc_imm() const noexcept final { return interp_.svc_imm(); }

    // ---- 观测点（ICpuBackend 接缝） ----
    [[nodiscard]] Regs& regs() noexcept final { return regs_; }
    [[nodiscard]] const Regs& regs() const noexcept final { return regs_; }
    [[nodiscard]] bool halted() const noexcept final { return halted_; }
    [[nodiscard]] std::string_view last_error() const noexcept final { return last_error_; }

    // ---- 观测点（实现专属，非接口） ----
    [[nodiscard]] u64 executed_ticks() const noexcept { return executed_ticks_; }
    [[nodiscard]] u64 svc_count() const noexcept { return svc_count_; }

private:
    IMemory& memory_;
    Regs regs_{};
    AArch64Interpreter interp_;
    bool paused_{false};
    bool halted_{false};
    StopReason stop_{StopReason::Budget};
    u64 executed_ticks_{0};
    u64 svc_count_{0};
    std::string_view last_error_{};
};

}  // namespace wrinkle
