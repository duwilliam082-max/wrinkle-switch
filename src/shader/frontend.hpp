// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Maxwell 着色器前端 v0：64 位指令 → IR 的表驱动译码器。
#pragma once

#include "core/interface/result.hpp"
#include "shader/ir.hpp"

namespace wrinkle::shader {

/// 译码一条 64 位 Maxwell 指令。未知编码 → Unsupported（断言式，不静默跳过）。
[[nodiscard]] Result<ir::Instruction> decode(u64 insn) noexcept;

}  // namespace wrinkle::shader
