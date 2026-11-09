// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Shader IR v0.5 —— Maxwell 前端的最小中间表示（M3 骨架）。
//
// v0.5 表达"标量寄存器 mov / fadd / fmul / iadd / exit / nop"骨架，
// 以 use_imm 区分 reg-reg 与 reg-imm（32I 变体）两类操作数形态。
// 32 位寄存器按操作语义解释为 f32 或 i32（位型不动，由解释器 bit_cast）。
// 完整的 Raw/Typed SSA、谓词与半精度扩展由后续切片在同一结构方向上增量演化
// （见 project-plan.md 的 Shader 模块行）。
#pragma once

#include "core/interface/types.hpp"

namespace wrinkle::shader::ir {

inline constexpr u32 kRegCount = 256;  // R0..R255

enum class Op : u8 {
    Nop,
    Mov,   // dst <= use_imm ? imm : R[src_a]
    FAdd,  // dst <= f32(R[src_a]) + (use_imm ? f32(imm) : f32(R[src_b]))
    FMul,  // dst <= f32(R[src_a]) * (use_imm ? f32(imm) : f32(R[src_b]))
    IAdd,  // dst <= R[src_a] + (use_imm ? imm : R[src_b])（u32 回绕，定义良好）
    Exit,
};

/// 一条 IR 指令。寄存器号即 Maxwell 的 R0..R255 索引。
struct Instruction {
    Op op{Op::Nop};
    u8 dst{0};
    u8 src_a{0};
    u8 src_b{0};
    u32 imm{0};           // 32I 变体的 32 位立即数（bits 20:51）
    bool use_imm{false};  // true：第二操作数取 imm；Mov 则直接装载 imm
};

}  // namespace wrinkle::shader::ir
