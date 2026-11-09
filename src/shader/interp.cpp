// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "shader/interp.hpp"

#include <bit>

namespace wrinkle::shader {

Status Interp::run(std::span<const ir::Instruction> program) noexcept {
    exited_ = false;
    executed_ = 0;
    for (const ir::Instruction& insn : program) {
        ++executed_;
        switch (insn.op) {
        case ir::Op::Nop:
            break;
        case ir::Op::Exit:
            exited_ = true;
            return {};
        case ir::Op::Mov:
            regs_[insn.dst] = insn.use_imm ? insn.imm : regs_[insn.src_a];
            break;
        case ir::Op::FAdd: {
            const float a = std::bit_cast<float>(regs_[insn.src_a]);
            const float b = insn.use_imm ? std::bit_cast<float>(insn.imm)
                                         : std::bit_cast<float>(regs_[insn.src_b]);
            regs_[insn.dst] = std::bit_cast<u32>(a + b);
            break;
        }
        case ir::Op::FMul: {
            const float a = std::bit_cast<float>(regs_[insn.src_a]);
            const float b = insn.use_imm ? std::bit_cast<float>(insn.imm)
                                         : std::bit_cast<float>(regs_[insn.src_b]);
            regs_[insn.dst] = std::bit_cast<u32>(a * b);
            break;
        }
        case ir::Op::IAdd:
            // u32 加法回绕是定义良好的行为（i32 位型与 u32 同构）。
            regs_[insn.dst] =
                regs_[insn.src_a] + (insn.use_imm ? insn.imm : regs_[insn.src_b]);
            break;
        }
    }
    return {};
}

}  // namespace wrinkle::shader
