// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/cpu/aarch64_interpreter.hpp"

#include <cstdint>

namespace wrinkle {

namespace {

u32 read_le32(const std::byte* p) noexcept {
    return static_cast<u32>(static_cast<u8>(p[0])) |
           (static_cast<u32>(static_cast<u8>(p[1])) << 8) |
           (static_cast<u32>(static_cast<u8>(p[2])) << 16) |
           (static_cast<u32>(static_cast<u8>(p[3])) << 24);
}

constexpr u32 bits(u32 inst, int hi, int lo) noexcept {
    return (inst >> lo) & ((1u << (hi - lo + 1)) - 1u);
}

constexpr u32 bit(u32 inst, int n) noexcept { return (inst >> n) & 1u; }

constexpr u64 sign_extend(u64 value, int bits) noexcept {
    if (bits >= 64) return value;
    const u64 one = u64{1} << (bits - 1);
    if (value & one) {
        return value | ~((u64{1} << bits) - 1);
    }
    return value;
}

u64 shift_value(u64 value, unsigned type, unsigned amount) noexcept {
    switch (type) {
        case 0: return amount == 0 ? value : value << amount;
        case 1: return amount == 0 ? value : value >> amount;
        case 2: return amount == 0 ? value : static_cast<u64>(static_cast<s64>(value) >> amount);
        default: return value;
    }
}

}  // namespace

u32 AArch64Interpreter::fetch_() noexcept {
    if (std::byte* fast = memory_.try_resolve_fast(regs_.pc); fast != nullptr) {
        return read_le32(fast);
    }
    std::byte buf[4]{};
    if (!memory_.read(regs_.pc, ByteSpan{buf, 4}).has_value()) {
        last_result_ = StepResult::Fault;  // 取指落在未映射区域
        return 0;
    }
    return read_le32(buf);
}

bool AArch64Interpreter::cond_pass(unsigned cond) const noexcept {
    const bool n = regs_.flag_n();
    const bool z = regs_.flag_z();
    const bool c = regs_.flag_c();
    const bool v = regs_.flag_v();
    switch (cond & 0xFu) {
        case 0x0: return z;
        case 0x1: return !z;
        case 0x2: return c;
        case 0x3: return !c;
        case 0x4: return n;
        case 0x5: return !n;
        case 0x6: return v;
        case 0x7: return !v;
        case 0x8: return c && !z;
        case 0x9: return !c || z;
        case 0xA: return n == v;
        case 0xB: return n != v;
        case 0xC: return !z && (n == v);
        case 0xD: return z || (n != v);
        default: return true;
    }
}

void AArch64Interpreter::set_sub_flags(u64 a, u64 b) noexcept {
    const u64 result = a - b;
    const bool n = (result >> 63) & 1u;
    const bool z = (result == 0);
    const bool c = (a >= b);
    const bool v = (((a ^ b) & (a ^ result)) >> 63) & 1u;
    regs_.set_nzcv(n, z, c, v);
}

void AArch64Interpreter::set_add_flags(u64 a, u64 b, u64 result) noexcept {
    const bool n = (result >> 63) & 1u;
    const bool z = (result == 0);
    const bool c = (result < a);
    const bool v = (((~(a ^ b)) & (a ^ result)) >> 63) & 1u;
    regs_.set_nzcv(n, z, c, v);
}

void AArch64Interpreter::execute_(u32 inst) noexcept {
    // ============ 控制流 ============
    // B / BL：imm26，PC 相对，偏移 = imm26 * 4
    if ((inst & 0xFC000000u) == 0x14000000u || (inst & 0xFC000000u) == 0x94000000u) {
        const u64 offset = sign_extend(bits(inst, 25, 0), 26) << 2;
        const bool link = bit(inst, 31) == 1;
        const u64 target = regs_.pc + offset;
        // BL 的链接寄存器写入"下一条指令"的地址（PC 相对语义基于当前指令地址）
        if (link) regs_.write(30, regs_.pc + 4);
        regs_.pc = target;
        pc_dirty_ = true;  // 分支已写 pc：偏移可为 0（自旋），不能用"pc 未变"来推断非分支
        return;
    }
    // B.cond：imm19，PC 相对
    if ((inst & 0xFF000010u) == 0x54000000u) {
        const u64 offset = sign_extend(bits(inst, 23, 5), 19) << 2;
        const unsigned cond = bits(inst, 3, 0);
        if (cond_pass(cond)) {
            regs_.pc += offset;
            pc_dirty_ = true;  // 仅在跳转发生时置位；未跳转走顺序推进
        }
        return;
    }
    // CBZ / CBNZ：sf=1（64-bit）
    if ((inst & 0xFF000000u) == 0xB4000000u || (inst & 0xFF000000u) == 0xB5000000u) {
        const u64 offset = sign_extend(bits(inst, 23, 5), 19) << 2;
        const unsigned rt = bits(inst, 4, 0);
        const u64 value = regs_.read(rt);
        const bool is_nz = bit(inst, 24) == 1;
        const bool take = is_nz ? (value != 0) : (value == 0);
        if (take) {
            regs_.pc += offset;
            pc_dirty_ = true;  // 同上：仅在跳转时置位
        }
        return;
    }
    // RET / BR / BLR
    if ((inst & 0xFFFFFC1Fu) == 0xD65F0000u) {
        const unsigned rn = bits(inst, 9, 5);
        regs_.pc = regs_.read(rn);
        pc_dirty_ = true;
        return;
    }
    if ((inst & 0xFFFFFC1Fu) == 0xD61F0000u) {
        const unsigned rn = bits(inst, 9, 5);
        regs_.pc = regs_.read(rn);
        pc_dirty_ = true;
        return;
    }
    if ((inst & 0xFFFFFC1Fu) == 0xD63F0000u) {
        const unsigned rn = bits(inst, 9, 5);
        regs_.write(30, regs_.pc + 4);  // BLR：链接寄存器 = 下一条指令地址
        regs_.pc = regs_.read(rn);
        pc_dirty_ = true;
        return;
    }
    // SVC
    if ((inst & 0xFFE0001Fu) == 0xD4000001u) {
        svc_imm_ = bits(inst, 20, 5);
        last_result_ = StepResult::Svc;
        return;  // 不推进 PC；由上层暂停
    }
    // HLT：停止执行（M2-A 的"程序结束"伪指令）
    if ((inst & 0xFFE0001Fu) == 0xD4400001u) {
        regs_.halted = true;
        last_result_ = StepResult::Halted;
        return;
    }
    // NOP
    if (inst == 0xD503201Fu) {
        return;
    }

    // ============ 数据处理（立即数 MOVZ/MOVK/MOVN）============
    if ((inst & 0x1F800000u) == 0x12800000u) {
        const unsigned opc = bits(inst, 30, 29);
        const unsigned hw = bits(inst, 22, 21);
        const u16 imm16 = static_cast<u16>(bits(inst, 20, 5));
        const unsigned rd = bits(inst, 4, 0);
        const u64 shifted = static_cast<u64>(imm16) << (hw * 16);
        switch (opc) {
            case 0:  // MOVN
                regs_.write(rd, ~shifted);
                break;
            case 2:  // MOVZ
                regs_.write(rd, shifted);
                break;
            case 3: {  // MOVK
                const u64 old = regs_.read(rd);
                const u64 mask = static_cast<u64>(0xFFFF) << (hw * 16);
                regs_.write(rd, (old & ~mask) | shifted);
                break;
            }
            default:
                last_result_ = StepResult::Unknown;
                return;
        }
        return;
    }

    // ============ ADD/SUB 立即数 ============
    // 编码：sf op S 10001 0 sh imm12 Rn Rd
    if ((inst & 0x1F800000u) == 0x11000000u) {
        const bool sf = bit(inst, 31) == 1;
        const bool op = bit(inst, 30) == 1;
        const bool s = bit(inst, 29) == 1;
        const bool sh = bit(inst, 22) == 1;
        const u64 imm12 = bits(inst, 21, 10);
        const unsigned rn = bits(inst, 9, 5);
        const unsigned rd = bits(inst, 4, 0);
        const u64 raw_a = regs_.read(rn);
        const u64 raw_b = (sh ? (imm12 << 12) : imm12);
        const u64 a = sf ? raw_a : (raw_a & 0xFFFFFFFFull);
        const u64 b = sf ? raw_b : (raw_b & 0xFFFFFFFFull);
        u64 result = op ? (a - b) : (a + b);
        if (!sf) result &= 0xFFFFFFFFull;
        if (s) {
            if (op) set_sub_flags(a, b);
            else set_add_flags(a, b, result);
        }
        if (!(s && rd == 31)) {
            regs_.write(rd, result);
        }
        return;
    }

    // ============ ADD/SUB shifted register ============
    // 编码：sf op S 01011 shift(2) 0 Rm imm6 Rn Rd
    if ((inst & 0x1F200000u) == 0x0B000000u) {
        const bool sf = bit(inst, 31) == 1;
        const bool op = bit(inst, 30) == 1;
        const bool s = bit(inst, 29) == 1;
        const unsigned shift = bits(inst, 23, 22);
        const unsigned rm = bits(inst, 20, 16);
        const unsigned imm6 = bits(inst, 15, 10);
        const unsigned rn = bits(inst, 9, 5);
        const unsigned rd = bits(inst, 4, 0);
        const u64 raw_a = regs_.read(rn);
        const u64 raw_b = shift_value(regs_.read(rm), shift, imm6);
        const u64 a = sf ? raw_a : (raw_a & 0xFFFFFFFFull);
        const u64 b = sf ? raw_b : (raw_b & 0xFFFFFFFFull);
        u64 result = op ? (a - b) : (a + b);
        if (!sf) result &= 0xFFFFFFFFull;
        if (s) {
            if (op) set_sub_flags(a, b);
            else set_add_flags(a, b, result);
        }
        if (!(s && rd == 31)) {
            regs_.write(rd, result);
        }
        return;
    }

    // ============ AND/ORR/EOR/ANDS shifted register ============
    // 编码：sf opc(2) 01010 shift(2) 1 Rm imm6 Rn Rd
    // 掩码 0x1F200000 的期望值必须是 0x0A200000（bit28=0 且 bit21=1），
    // 这样才能与"逻辑立即数"（bit28=1）区分开。
    if ((inst & 0x1F200000u) == 0x0A200000u) {
        const bool sf = bit(inst, 31) == 1;
        const unsigned opc = bits(inst, 30, 29);
        const unsigned shift = bits(inst, 23, 22);
        const unsigned rm = bits(inst, 20, 16);
        const unsigned imm6 = bits(inst, 15, 10);
        const unsigned rn = bits(inst, 9, 5);
        const unsigned rd = bits(inst, 4, 0);
        const u64 raw_a = regs_.read(rn);
        const u64 raw_b = shift_value(regs_.read(rm), shift, imm6);
        const u64 a = sf ? raw_a : (raw_a & 0xFFFFFFFFull);
        const u64 b = sf ? raw_b : (raw_b & 0xFFFFFFFFull);
        u64 result = 0;
        switch (opc) {
            case 0: result = a & b; break;            // AND
            case 1: result = a | b; break;            // ORR
            case 2: result = a ^ b; break;            // EOR
            case 3: result = a & b; break;            // ANDS（设标志）
            default: last_result_ = StepResult::Unknown; return;
        }
        if (!sf) result &= 0xFFFFFFFFull;
        if (opc == 3) {
            const bool n = (result >> (sf ? 63 : 31)) & 1u;
            const bool z = (result == 0);
            regs_.set_nzcv(n, z, false, false);
        }
        if (!(opc == 3 && rd == 31)) {
            regs_.write(rd, result);
        }
        return;
    }

    // ============ Load/Store（无符号偏移，64-bit）============
    if ((inst & 0xFFC00000u) == 0xF9400000u) {  // LDR (64-bit, unsigned offset)
        const u64 imm12 = bits(inst, 21, 10);
        const unsigned rn = bits(inst, 9, 5);
        const unsigned rt = bits(inst, 4, 0);
        const VAddr addr = regs_.read(rn) + imm12 * 8;
        u64 value = 0;
        if (!memory_.read(addr, ByteSpan{reinterpret_cast<std::byte*>(&value), 8}).has_value()) {
            last_result_ = StepResult::Fault;  // 访存故障（未映射/权限）
            return;
        }
        regs_.write(rt, value);
        return;
    }
    if ((inst & 0xFFC00000u) == 0xF9000000u) {  // STR (64-bit, unsigned offset)
        const u64 imm12 = bits(inst, 21, 10);
        const unsigned rn = bits(inst, 9, 5);
        const unsigned rt = bits(inst, 4, 0);
        const VAddr addr = regs_.read(rn) + imm12 * 8;
        const u64 value = regs_.read(rt);
        if (!memory_.write(addr, ConstByteSpan{reinterpret_cast<const std::byte*>(&value), 8}).has_value()) {
            last_result_ = StepResult::Fault;  // 访存故障（未映射/权限）
            return;
        }
        return;
    }

    last_result_ = StepResult::Unknown;
}

AArch64Interpreter::StepResult AArch64Interpreter::step() noexcept {
    if (regs_.halted) return StepResult::Halted;

    last_result_ = StepResult::Ok;
    pc_dirty_ = false;  // 分支类指令在 execute_ 里置位
    const u32 inst = fetch_();
    if (last_result_ == StepResult::Fault) {
        return StepResult::Fault;  // PC 停在故障指令处，便于定位
    }

    const u64 prev_pc = regs_.pc;
    const u64 next_pc = prev_pc + 4;

    execute_(inst);

    switch (last_result_) {
        case StepResult::Unknown:
            regs_.pc = prev_pc;  // 故障处停下，便于定位
            return StepResult::Unknown;
        case StepResult::Fault:
            regs_.pc = prev_pc;  // 访存故障处停下，便于定位
            return StepResult::Fault;
        case StepResult::Svc:
            regs_.pc = next_pc;  // SVC 推进到下一条，便于"陷入返回"后继续
            return StepResult::Svc;
        case StepResult::Halted:
            return StepResult::Halted;  // PC 停在 HLT 指令处
        default:
            break;
    }

    // 非分支指令：execute_ 未写 pc，按序推进。
    // 用显式 pc_dirty_ 标志判断而不是"pc 是否变化"：
    // 分支偏移可以为 0（自旋等待 b .），那种情况下 pc 不变但绝不能顺序推进。
    if (!pc_dirty_ && regs_.pc == prev_pc) {
        regs_.pc = next_pc;
    }
    return last_result_;
}

}  // namespace wrinkle
