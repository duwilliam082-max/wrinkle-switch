// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Maxwell 着色器 ISA 译码表 v0.5（M3 前端骨架）。
//
// 指令编码事实（重述自公开的 Maxwell SM53 编码；参考实现仅用于核对模式，未搬运代码）：
//   1. 指令是 64 位；
//   2. 主操作码以"MSB 起的 16 位模式"描述（覆盖 bits 63:48）：'0'/'1' 为固定位，
//      '-' 为任意位——模式从 bit 63 向 bit 48 逐字符对应；
//   3. 表按"首个命中"匹配，未命中即未知指令（显式报错）。
//   4. "32I" 变体（MOV32I/FADD32I/IADD32I）的 32 位立即数位于 bits 20:51。
//
// v0.5 收录 9 条指令（EXIT/NOP/MOV×2/FADD×2/FMUL/IADD×2），
// 覆盖"标量 ALU + 立即数"两类操作数形态；全量 ISA 表由后续切片按同一数据表形式增量填充。
#pragma once

#include <array>
#include <cstddef>
#include <utility>

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle::shader {

enum class Opcode : u16 {
    Exit,
    Mov32I,
    MovReg,
    FaddReg,
    FmulReg,
    IaddReg,
    Fadd32I,
    Iadd32I,
    Nop,
};

/// 原始表条目：人类可读的 16 位模式串（bits 63:48）。
struct RawOpcodeEntry {
    Opcode opcode;
    const char* name;
    const char* pattern;
};

inline constexpr std::size_t kRawOpcodeCount = 9;
inline constexpr RawOpcodeEntry kRawOpcodes[kRawOpcodeCount]{
    {Opcode::Exit, "EXIT", "111000110000----"},
    {Opcode::Mov32I, "MOV32I", "000000010000----"},
    {Opcode::MovReg, "MOV (reg)", "0101110010011---"},
    {Opcode::FaddReg, "FADD (reg)", "0101110001011---"},
    {Opcode::FmulReg, "FMUL (reg)", "0101110001101---"},
    {Opcode::IaddReg, "IADD (reg)", "0101110000010---"},
    {Opcode::Fadd32I, "FADD32I", "000010----------"},
    {Opcode::Iadd32I, "IADD32I", "0001110---------"},
    {Opcode::Nop, "NOP", "0101000010110---"},
};

/// 编译期表条目：模式串 → (mask, value)。与手工核对的事实值做 static_assert 自检。
struct OpcodeEntry {
    Opcode opcode;
    const char* name;
    u64 mask;
    u64 value;
};

constexpr OpcodeEntry make_opcode_entry(const RawOpcodeEntry& raw) {
    u64 mask = 0;
    u64 value = 0;
    u64 bit = 1ULL << 63;
    for (std::size_t i = 0; i < 16; ++i) {
        switch (raw.pattern[i]) {
        case '0':
            mask |= bit;
            break;
        case '1':
            mask |= bit;
            value |= bit;
            break;
        case '-':
            break;
        default:
            // P2-5：模式串只允许 '0' / '1' / '-'。写错一个字符会静默缩小 mask
            //（匹配范围变宽）→ 误译码且极难定位；consteval 求值中 throw 即
            // **编译期失败**（扩表到数百条时的防呆）。去掉 noexcept：运行期
            // 被调用时抛出异常，而不是 terminate。
            throw "shader: invalid opcode pattern character";
        }
        bit >>= 1;
    }
    return OpcodeEntry{raw.opcode, raw.name, mask, value};
}

consteval std::array<OpcodeEntry, kRawOpcodeCount> build_opcode_table() noexcept {
    std::array<OpcodeEntry, kRawOpcodeCount> table{};
    for (std::size_t i = 0; i < kRawOpcodeCount; ++i) {
        table[i] = make_opcode_entry(kRawOpcodes[i]);
    }
    return table;
}

inline constexpr auto kOpcodeTable = build_opcode_table();

// ---- 事实自检：模式串解析结果必须等于手工核对值 ----
static_assert(kOpcodeTable[0].value == 0xE30ULL << 52, "EXIT encoding mismatch");
static_assert(kOpcodeTable[0].mask == 0xFFFULL << 52, "EXIT mask mismatch");
static_assert(kOpcodeTable[1].value == 0x10ULL << 52, "MOV32I encoding mismatch");
static_assert(kOpcodeTable[2].value == 0xB93ULL << 51, "MOV (reg) encoding mismatch");
static_assert(kOpcodeTable[3].value == 0xB8BULL << 51, "FADD (reg) encoding mismatch");
static_assert(kOpcodeTable[4].value == 0xB8DULL << 51, "FMUL (reg) encoding mismatch");
static_assert(kOpcodeTable[5].value == 0xB82ULL << 51, "IADD (reg) encoding mismatch");
static_assert(kOpcodeTable[6].value == 1ULL << 59, "FADD32I encoding mismatch");
static_assert(kOpcodeTable[6].mask == 0x3FULL << 58, "FADD32I mask mismatch");
static_assert(kOpcodeTable[7].value == 0xEULL << 57, "IADD32I encoding mismatch");
static_assert(kOpcodeTable[7].mask == 0x7FULL << 57, "IADD32I mask mismatch");
static_assert(kOpcodeTable[8].value == 0xA16ULL << 51, "NOP encoding mismatch");

/// 操作数字段位事实（重述自公开编码；详见 frontend.cpp 的抽取）。
inline constexpr u32 kDstShift = 0;    // bits 0:7   —— 目标寄存器
inline constexpr u32 kSrcAShift = 8;   // bits 8:15  —— 源 A 寄存器
inline constexpr u32 kPredShift = 16;  // bits 16:19 —— 谓词（v0 解码不消费）
inline constexpr u32 kSrcBShift = 20;  // bits 20:27 —— 源 B 寄存器（reg 变体）
inline constexpr u32 kImm32Shift = 20; // bits 20:51 —— 32 位立即数（32I 变体）

/// 表驱动译码：首个 (insn & mask) == value 的条目即命中；未知 → Unsupported。
[[nodiscard]] inline Result<Opcode> decode_opcode(u64 insn) noexcept {
    for (const OpcodeEntry& entry : kOpcodeTable) {
        if ((insn & entry.mask) == entry.value) {
            return entry.opcode;
        }
    }
    return std::unexpected(
        make_error(StatusCode::Unsupported, "shader: unknown instruction encoding"));
}

}  // namespace wrinkle::shader
