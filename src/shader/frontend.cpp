// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "shader/frontend.hpp"

#include "shader/isa.hpp"

namespace wrinkle::shader {

Result<ir::Instruction> decode(u64 insn) noexcept {
    auto opcode = decode_opcode(insn);
    if (!opcode.has_value()) {
        return std::unexpected(opcode.error());
    }

    ir::Instruction out{};
    // 操作数字段抽取（位事实见 isa.hpp）：
    //   dst bits 0:7；src_a bits 8:15；src_b bits 20:27；imm32 bits 20:51。
    out.dst = static_cast<u8>(insn & 0xFFu);
    out.src_a = static_cast<u8>((insn >> kSrcAShift) & 0xFFu);
    out.src_b = static_cast<u8>((insn >> kSrcBShift) & 0xFFu);
    const auto imm32 = static_cast<u32>((insn >> kImm32Shift) & 0xFFFFFFFFu);

    switch (*opcode) {
    case Opcode::Exit:
        out.op = ir::Op::Exit;
        break;
    case Opcode::Nop:
        out.op = ir::Op::Nop;
        break;
    case Opcode::MovReg:
        out.op = ir::Op::Mov;
        break;
    case Opcode::Mov32I:
        out.op = ir::Op::Mov;
        out.imm = imm32;
        out.use_imm = true;
        break;
    case Opcode::FaddReg:
        out.op = ir::Op::FAdd;
        break;
    case Opcode::Fadd32I:
        out.op = ir::Op::FAdd;
        out.imm = imm32;
        out.use_imm = true;
        break;
    case Opcode::FmulReg:
        out.op = ir::Op::FMul;
        break;
    case Opcode::IaddReg:
        out.op = ir::Op::IAdd;
        break;
    case Opcode::Iadd32I:
        out.op = ir::Op::IAdd;
        out.imm = imm32;
        out.use_imm = true;
        break;
    }
    return out;
}

}  // namespace wrinkle::shader
