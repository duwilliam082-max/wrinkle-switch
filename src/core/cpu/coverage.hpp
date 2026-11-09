// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// AArch64 编码空间覆盖表（地基线 G2）。
//
// 目的：把"38 条 fixture"从模糊计数升级为**可编译、可门禁、防漂移**的覆盖事实。
//   * 表项 = 解释器 `aarch64_interpreter.cpp::execute_` 的编码类判定条件
//     （mask/value 直接重述该文件的判定式；sample 由 asm.hpp 编码器给出）；
//   * `fixture_tag` 与测试侧 `check_fixture` 登记的已执行 fixture 名前缀联动：
//     标为 Implemented 的类若没有对应 fixture，门禁失败（声明不会漂移）；
//   * Gap 项是**已知未实现**的 AArch64 编码大类——只列名字与范围，不虚构 mask/value。
//     它们是指令集扩容的路线图，不计入覆盖率分母。
//
// 维护约定：往解释器新增一个 encode 判定分支 → 必须同步加一行 Implemented 表项 +
// 一个 `cov_<tag>...` fixture，否则测试门禁失败。
#pragma once

#include <cstdint>
#include <string_view>

#include "core/cpu/asm.hpp"

namespace wrinkle::cpu {

enum class CoverageState : std::uint8_t {
    Implemented,  // 解释器已实现（须有 fixture 覆盖）
    Gap,          // 已知未实现（路线图，mask/value/sample 恒为 0）
};

struct CoverageEntry {
    std::string_view name{};
    u32 mask{0};
    u32 value{0};
    u32 sample{0};                 // 代表编码字（asm 编码器产出）
    std::string_view fixture_tag{};  // 覆盖该类的 fixture 名前缀
    CoverageState state{CoverageState::Gap};
};

inline constexpr CoverageEntry kCoverageTable[]{
    // ---- 解释器已实现的 15 个编码类（顺序 = execute_ 的判定顺序）----
    {"B / BL", 0x7C000000u, 0x14000000u, asm64::b(2), "cov_branch_b",
     CoverageState::Implemented},
    {"B.cond", 0xFF000010u, 0x54000000u, asm64::b_cond(0, 2), "cov_branch_cond",
     CoverageState::Implemented},
    {"CBZ / CBNZ", 0xFE000000u, 0xB4000000u, asm64::cbz(0, 2), "cov_cbz_cbnz",
     CoverageState::Implemented},
    {"RET", 0xFFFFFC1Fu, 0xD65F0000u, asm64::ret(), "cov_ret",
     CoverageState::Implemented},
    {"BR", 0xFFFFFC1Fu, 0xD61F0000u, asm64::br(1), "cov_br",
     CoverageState::Implemented},
    {"BLR", 0xFFFFFC1Fu, 0xD63F0000u, asm64::blr(1), "cov_blr",
     CoverageState::Implemented},
    {"SVC", 0xFFE0001Fu, 0xD4000001u, asm64::svc(1), "cov_svc",
     CoverageState::Implemented},
    {"HLT", 0xFFE0001Fu, 0xD4400001u, asm64::hlt(1), "cov_hlt",
     CoverageState::Implemented},
    {"NOP", 0xFFFFFFFFu, 0xD503201Fu, asm64::nop(), "cov_nop",
     CoverageState::Implemented},
    {"MOVZ / MOVK / MOVN", 0x1F800000u, 0x12800000u, asm64::movz(0, 1), "cov_mov",
     CoverageState::Implemented},
    {"ADD / SUB (immediate)", 0x1F800000u, 0x11000000u, asm64::add_imm(1, 0, 1),
     "cov_addsub_imm", CoverageState::Implemented},
    {"ADD / SUB (shifted register)", 0x1F200000u, 0x0B000000u,
     asm64::add_sub_shifted(2, 0, 1), "cov_addsub_reg", CoverageState::Implemented},
    {"AND / ORR / EOR / ANDS (shifted register)", 0x1F200000u, 0x0A200000u,
     asm64::logical_shifted(2, 0, 1, 0), "cov_logic_reg", CoverageState::Implemented},
    {"LDR (unsigned offset, 64-bit)", 0xFFC00000u, 0xF9400000u,
     asm64::ldr_imm(0, 1, 0), "cov_ldr", CoverageState::Implemented},
    {"STR (unsigned offset, 64-bit)", 0xFFC00000u, 0xF9000000u,
     asm64::str_imm(0, 1, 0), "cov_str", CoverageState::Implemented},

    // ---- 已知 Gap（AArch64 主要编码大类；按真实游戏需求增量解锁）----
    {"Logical (immediate bitmask)", 0, 0, 0, {}, CoverageState::Gap},
    {"Multiply / Divide (MADD, MUL, UDIV, SDIV)", 0, 0, 0, {}, CoverageState::Gap},
    {"Bitfield / Extract (SBFM, UBFM, BFM, EXTR)", 0, 0, 0, {}, CoverageState::Gap},
    {"Conditional select / compare (CSEL, CCMP, CCMN)", 0, 0, 0, {}, CoverageState::Gap},
    {"ADR / ADRP", 0, 0, 0, {}, CoverageState::Gap},
    {"Load/Store other addressing & widths (LDUR/STUR, LDP/STP, reg offset)", 0, 0, 0, {},
     CoverageState::Gap},
    {"Atomics / Exclusives (CAS, LDXR/STXR)", 0, 0, 0, {}, CoverageState::Gap},
    {"System (MRS/MSR, BRK, SYS, cache/TLB maintenance)", 0, 0, 0, {}, CoverageState::Gap},
    {"FP / SIMD (scalar, vector, NEON)", 0, 0, 0, {}, CoverageState::Gap},
};

/// 编译期计数（测试门禁据此断言"实现类全部被 fixture 覆盖"）。
[[nodiscard]] consteval std::uint32_t implemented_count() noexcept {
    std::uint32_t count = 0;
    for (const CoverageEntry& entry : kCoverageTable) {
        if (entry.state == CoverageState::Implemented) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] consteval std::uint32_t gap_count() noexcept {
    std::uint32_t count = 0;
    for (const CoverageEntry& entry : kCoverageTable) {
        if (entry.state == CoverageState::Gap) {
            ++count;
        }
    }
    return count;
}

// 解释器 execute_ 的判定分支数（事实：15 个编码类）；增删分支须同步改表。
static_assert(implemented_count() == 15);
static_assert(gap_count() == 9);

}  // namespace wrinkle::cpu
