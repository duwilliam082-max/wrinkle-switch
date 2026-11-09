// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// AArch64 机器码编码器（constexpr）。
//
// 为什么需要它：手写十六进制机器码极易把 bit 位数错，而 ARMv8 A64 的编码
// 规则又高度结构化。用 constexpr 编码器把"位域"表达出来，可以让编译期就
// 把非法参数挡住（越界掩码），并让 fixture / 基准 / 冒烟程序共用同一份真相。
//
// 依据：ARM Architecture Reference Manual for A-profile, A64 指令编码章节。
// 覆盖范围与 core/cpu/aarch64_interpreter.hpp 的解释器子集一一对应。
#pragma once

#include <cstdint>

#include "core/interface/types.hpp"

namespace wrinkle::asm64 {

// ============================================================ 立即数搬移
// MOVZ/MOVK/MOVN (64-bit)：sf=1, opc=10/11/00, 100101, hw, imm16, Rd
// 注意：shift 参数是 hw（半字数），实际左移量 = 16 * hw。
//   hw=0 → <<0，hw=1 → <<16，hw=2 → <<32，hw=3 → <<48。
//   例：0x2'0000'0000 必须写成 movz(x, 0x2, 2)；写成 (0x20, 1) 得到的是 0x20'0000。
constexpr u32 movz(unsigned rd, u16 imm16, unsigned shift = 0) noexcept {
    return 0xD2800000u | ((shift & 0x3u) << 21) | (static_cast<u32>(imm16) << 5) | (rd & 0x1Fu);
}

constexpr u32 movk(unsigned rd, u16 imm16, unsigned shift = 0) noexcept {
    return 0xF2800000u | ((shift & 0x3u) << 21) | (static_cast<u32>(imm16) << 5) | (rd & 0x1Fu);
}

constexpr u32 movn(unsigned rd, u16 imm16, unsigned shift = 0) noexcept {
    return 0x92800000u | ((shift & 0x3u) << 21) | (static_cast<u32>(imm16) << 5) | (rd & 0x1Fu);
}

// ============================================================ 加减（立即数）
// sf op S 10001 0 sh imm12 Rn Rd
constexpr u32 add_imm(unsigned rd, unsigned rn, u32 imm12, bool shift12 = false) noexcept {
    return 0x91000000u | ((shift12 ? 1u : 0u) << 22) | ((imm12 & 0xFFFu) << 10) |
           ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
}

constexpr u32 adds_imm(unsigned rd, unsigned rn, u32 imm12, bool shift12 = false) noexcept {
    return add_imm(rd, rn, imm12, shift12) | 0x20000000u;  // S = bit29
}

constexpr u32 sub_imm(unsigned rd, unsigned rn, u32 imm12, bool shift12 = false) noexcept {
    return add_imm(rd, rn, imm12, shift12) | 0x40000000u;  // op = bit30
}

constexpr u32 subs_imm(unsigned rd, unsigned rn, u32 imm12, bool shift12 = false) noexcept {
    return sub_imm(rd, rn, imm12, shift12) | 0x20000000u;
}

/// CMP (immediate)：等价于 SUBS xzr, xn, #imm
constexpr u32 cmp_imm(unsigned rn, u32 imm12) noexcept { return subs_imm(31, rn, imm12); }

// ============================================================ 加减（移位寄存器）
// sf op S 01011 shift(2) 0 Rm imm6 Rn Rd（本编码器只产出 LSL #0 形式）
constexpr u32 add_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return 0x8B000000u | ((rm & 0x1Fu) << 16) | ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
}

constexpr u32 adds_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return add_reg(rd, rn, rm) | 0x20000000u;
}

constexpr u32 sub_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return add_reg(rd, rn, rm) | 0x40000000u;
}

constexpr u32 subs_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return sub_reg(rd, rn, rm) | 0x20000000u;
}

/// CMP (register)：等价于 SUBS xzr, xn, xm
constexpr u32 cmp_reg(unsigned rn, unsigned rm) noexcept { return subs_reg(31, rn, rm); }

// ============================================================ 逻辑（移位寄存器）
// sf opc(2) 01010 shift(2) 1 Rm imm6 Rn Rd
// 注意：bit28-24 = 01010 且 bit21 = 1，因此基址是 0x0A200000 族，
// 而不是 0x0A000000 族（后者会被译成"逻辑立即数"）。
constexpr u32 and_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return 0x8A200000u | ((rm & 0x1Fu) << 16) | ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
}

constexpr u32 orr_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return 0xAA200000u | ((rm & 0x1Fu) << 16) | ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
}

constexpr u32 eor_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return 0xCA200000u | ((rm & 0x1Fu) << 16) | ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
}

constexpr u32 ands_reg(unsigned rd, unsigned rn, unsigned rm) noexcept {
    return 0xEA200000u | ((rm & 0x1Fu) << 16) | ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
}

// ============================================================ 访存（无符号偏移，64-bit）
// size=11, 111, V=0, 01, opc=01/00, imm12, Rn, Rt（imm12 以 8 字节为单位）
constexpr u32 ldr_imm(unsigned rt, unsigned rn, u32 imm12) noexcept {
    return 0xF9400000u | ((imm12 & 0xFFFu) << 10) | ((rn & 0x1Fu) << 5) | (rt & 0x1Fu);
}

constexpr u32 str_imm(unsigned rt, unsigned rn, u32 imm12) noexcept {
    return 0xF9000000u | ((imm12 & 0xFFFu) << 10) | ((rn & 0x1Fu) << 5) | (rt & 0x1Fu);
}

// ============================================================ 控制流
// 分支偏移以"指令条数"为单位（imm26 / imm19 的单位是 4 字节）。
// 负偏移用补码表示，掩码会自动截断到有效位宽。

constexpr u32 b(std::int32_t offset_words) noexcept {
    return 0x14000000u | (static_cast<u32>(offset_words) & 0x03FF'FFFFu);
}

constexpr u32 bl(std::int32_t offset_words) noexcept {
    return 0x94000000u | (static_cast<u32>(offset_words) & 0x03FF'FFFFu);
}

/// 条件码：0=EQ 1=NE 2=CS/HS 3=CC/LO 4=MI 5=PL 6=VS 7=VC
///        8=HI 9=LS 10=GE 11=LT 12=GT 13=LE 14=AL 15=NV
constexpr u32 b_cond(unsigned cond, std::int32_t offset_words) noexcept {
    return 0x54000000u | ((static_cast<u32>(offset_words) & 0x0007'FFFFu) << 5) | (cond & 0xFu);
}

constexpr u32 cbz(unsigned rt, std::int32_t offset_words) noexcept {
    return 0xB4000000u | ((static_cast<u32>(offset_words) & 0x0007'FFFFu) << 5) | (rt & 0x1Fu);
}

constexpr u32 cbnz(unsigned rt, std::int32_t offset_words) noexcept {
    return 0xB5000000u | ((static_cast<u32>(offset_words) & 0x0007'FFFFu) << 5) | (rt & 0x1Fu);
}

constexpr u32 ret(unsigned rn = 30) noexcept { return 0xD65F0000u | ((rn & 0x1Fu) << 5); }
constexpr u32 br(unsigned rn) noexcept { return 0xD61F0000u | ((rn & 0x1Fu) << 5); }
constexpr u32 blr(unsigned rn) noexcept { return 0xD63F0000u | ((rn & 0x1Fu) << 5); }

/// SVC #imm16：陷入宿主侧
constexpr u32 svc(u16 imm16 = 0) noexcept {
    return 0xD4000001u | (static_cast<u32>(imm16) << 5);
}

/// HLT #imm16：M2-A 的"程序结束"伪指令
constexpr u32 hlt(u16 imm16 = 0) noexcept {
    return 0xD4400001u | (static_cast<u32>(imm16) << 5);
}

constexpr u32 nop() noexcept { return 0xD503201Fu; }

// ============================================================ G2：通用变体编码器
// 解释器支持"移位寄存器"与 32 位变体，但上面的便捷编码器只产出 LSL #0 / 64 位。
// G2 补通用编码器，让变体也能走"编码器 ↔ 译码器"互验（与既有编码器 static_assert 互锁）。

/// 加减（移位寄存器）通用：shift_type 0=LSL 1=LSR 2=ASR，amount ∈ [0,63]。
constexpr u32 add_sub_shifted(unsigned rd, unsigned rn, unsigned rm,
                              unsigned shift_type = 0, unsigned amount = 0,
                              bool subtract = false, bool set_flags = false,
                              bool w32 = false) noexcept {
    u32 inst = 0x0B000000u | ((shift_type & 0x3u) << 22) | ((amount & 0x3Fu) << 10) |
               ((rm & 0x1Fu) << 16) | ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
    if (!w32) inst |= 0x80000000u;   // sf
    if (subtract) inst |= 0x40000000u;  // op
    if (set_flags) inst |= 0x20000000u; // S
    return inst;
}

/// 逻辑（移位寄存器）通用：opc 0=AND 1=ORR 2=EOR 3=ANDS。
constexpr u32 logical_shifted(unsigned rd, unsigned rn, unsigned rm, unsigned opc,
                              unsigned shift_type = 0, unsigned amount = 0,
                              bool w32 = false) noexcept {
    u32 inst = 0x0A200000u | ((opc & 0x3u) << 29) | ((shift_type & 0x3u) << 22) |
               ((amount & 0x3Fu) << 10) | ((rm & 0x1Fu) << 16) |
               ((rn & 0x1Fu) << 5) | (rd & 0x1Fu);
    if (!w32) inst |= 0x80000000u;
    return inst;
}

/// 加减（立即数）32 位变体：清 sf 位，其余字段同 64 位。
constexpr u32 add_imm_w32(unsigned rd, unsigned rn, u32 imm12,
                          bool shift12 = false) noexcept {
    return add_imm(rd, rn, imm12, shift12) & ~0x80000000u;
}
constexpr u32 sub_imm_w32(unsigned rd, unsigned rn, u32 imm12,
                          bool shift12 = false) noexcept {
    return sub_imm(rd, rn, imm12, shift12) & ~0x80000000u;
}

// 与既有编码器的位域互锁（任何一方位域写错都会编译失败）。
static_assert(add_sub_shifted(2, 0, 1) == add_reg(2, 0, 1));
static_assert(add_sub_shifted(2, 0, 1, 0, 0, true) == sub_reg(2, 0, 1));
static_assert(add_sub_shifted(2, 0, 1, 0, 0, false, true) == adds_reg(2, 0, 1));
static_assert(logical_shifted(2, 0, 1, 0) == and_reg(2, 0, 1));
static_assert(logical_shifted(2, 0, 1, 1) == orr_reg(2, 0, 1));
static_assert(logical_shifted(2, 0, 1, 2) == eor_reg(2, 0, 1));
static_assert(logical_shifted(2, 0, 1, 3) == ands_reg(2, 0, 1));

}  // namespace wrinkle::asm64
