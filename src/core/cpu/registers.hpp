// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// AArch64 CPU 状态。M2-A 阶段只支持 64-bit 通用寄存器子集与 NZCV。
// 这是"性能优先"原则下的最小可用集：足够跑自制 homebrew 与指令 fixture，
// 但远不是完整 ARMv8（缺浮点/SIMD/异常级/原子等，后续 M2-B 再补）。
#pragma once

#include <cstdint>

#include "core/interface/types.hpp"

namespace wrinkle {

struct Regs {
    // x0..x30；x[31] 暂按 XZR 语义处理（读 0、写丢弃）。
    // 说明：ARMv8 里 31 号在多数整数指令中是 XZR，但在"加/减立即数"类指令里是 SP。
    // M2-A 只实现 XZR 语义；SP 支持推迟到 M2-B（届时需要按指令类型区分两种寻址）。
    u64 x[32]{};

    u64 pc{};

    // NZCV：N 在 bit31，Z 在 bit30，C 在 bit29，V 在 bit28
    u32 nzcv{};

    bool halted{false};

    [[nodiscard]] bool flag_n() const noexcept { return (nzcv >> 31) & 1u; }
    [[nodiscard]] bool flag_z() const noexcept { return (nzcv >> 30) & 1u; }
    [[nodiscard]] bool flag_c() const noexcept { return (nzcv >> 29) & 1u; }
    [[nodiscard]] bool flag_v() const noexcept { return (nzcv >> 28) & 1u; }

    void set_nzcv(bool n, bool z, bool c, bool v) noexcept {
        nzcv = (n ? (1u << 31) : 0u) | (z ? (1u << 30) : 0u) | (c ? (1u << 29) : 0u) |
               (v ? (1u << 28) : 0u);
    }

    // 整数寄存器读写：编号 31 在算术指令里是 XZR（读返回 0、写丢弃）
    [[nodiscard]] u64 read(unsigned r) const noexcept { return r == 31 ? 0 : x[r]; }
    void write(unsigned r, u64 value) noexcept {
        if (r != 31) x[r] = value;
    }
};

}  // namespace wrinkle
