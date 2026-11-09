// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M3 着色器前端测试：译码表事实（模式串 → mask/value）、操作数字段抽取、
// 未知编码的断言式报错；M3.1 增补：FMUL/IADD/FADD32I/IADD32I 黄金用例、
// MOV32I 完整 32 位立即数（v0 曾按 20 位截断——已修复并以本用例钉死）、
// IR 软件解释器（标量程序黄金断言 + 前端→IR→执行全链）。
#include "check.hpp"

#include <vector>

#include "shader/frontend.hpp"
#include "shader/interp.hpp"
#include "shader/isa.hpp"

namespace {

using namespace wrinkle;

// 模式前缀常量（bits 63:48 中的固定位；与 isa.hpp 的 static_assert 同源互证）。
constexpr u64 kExitBase = 0xE30ULL << 52;    // EXIT:      1110 0011 0000 ----
constexpr u64 kMov32IBase = 0x10ULL << 52;   // MOV32I:    0000 0001 0000 ----
constexpr u64 kMovRegBase = 0xB93ULL << 51;  // MOV (reg): 0101 1100 1001 1---
constexpr u64 kFaddRegBase = 0xB8BULL << 51; // FADD (reg):0101 1100 0101 1---
constexpr u64 kFmulRegBase = 0xB8DULL << 51; // FMUL (reg):0101 1100 0110 1---
constexpr u64 kIaddRegBase = 0xB82ULL << 51; // IADD (reg):0101 1100 0001 0---
constexpr u64 kFadd32IBase = 1ULL << 59;    // FADD32I:   0000 10-- ---- ----
constexpr u64 kIadd32IBase = 0xEULL << 57;   // IADD32I:   0001 110- ---- ----
constexpr u64 kNopBase = 0xA16ULL << 51;     // NOP:       0101 0000 1011 0---

/// Result → StatusCode（避免对有值的 expected 调 error()）。
[[nodiscard]] StatusCode code_of(const Result<shader::ir::Instruction>& result) noexcept {
    return result.has_value() ? StatusCode::Ok : result.error().code;
}

void test_exit_decoding() {
    // 谓词位（bits 16:19）与低位操作数不影响 EXIT 判定。
    const u64 insn = kExitBase | (0x7ULL << shader::kPredShift) | 0xFFULL;
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::Exit);
}

void test_nop_decoding() {
    const auto ir = shader::decode(kNopBase);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::Nop);
}

void test_mov_reg_decoding() {
    // MOV R5, R7：dst bits 0:7、src_a bits 8:15。
    const u64 insn = kMovRegBase | (7ULL << shader::kSrcAShift) | 5ULL;
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::Mov);
    WRINKLE_CHECK_EQ(ir->dst, 5u);
    WRINKLE_CHECK_EQ(ir->src_a, 7u);
    WRINKLE_CHECK(!ir->use_imm);
    WRINKLE_CHECK_EQ(ir->imm, 0u);
}

void test_mov32i_full_imm_decoding() {
    // MOV32I R3, imm：完整 32 位立即数在 bits 20:51（v0 曾截到 20 位，此用例钉死修复）。
    constexpr u32 kImm = 0xDEADBEEFu;
    const u64 insn = kMov32IBase | (static_cast<u64>(kImm) << shader::kImm32Shift) | 3ULL;
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::Mov);
    WRINKLE_CHECK_EQ(ir->dst, 3u);
    WRINKLE_CHECK_EQ(ir->imm, kImm);
    WRINKLE_CHECK(ir->use_imm);
}

void test_fadd_reg_decoding() {
    // FADD R5, R7, R9：src_b bits 20:27。
    const u64 insn =
        kFaddRegBase | (9ULL << shader::kSrcBShift) | (7ULL << shader::kSrcAShift) | 5ULL;
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::FAdd);
    WRINKLE_CHECK_EQ(ir->dst, 5u);
    WRINKLE_CHECK_EQ(ir->src_a, 7u);
    WRINKLE_CHECK_EQ(ir->src_b, 9u);
    WRINKLE_CHECK(!ir->use_imm);
}

void test_fmul_reg_decoding() {
    // FMUL R5, R7, R9。
    const u64 insn =
        kFmulRegBase | (9ULL << shader::kSrcBShift) | (7ULL << shader::kSrcAShift) | 5ULL;
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::FMul);
    WRINKLE_CHECK_EQ(ir->dst, 5u);
    WRINKLE_CHECK_EQ(ir->src_a, 7u);
    WRINKLE_CHECK_EQ(ir->src_b, 9u);
    WRINKLE_CHECK(!ir->use_imm);
}

void test_iadd_reg_decoding() {
    // IADD R2, R4, R6。
    const u64 insn =
        kIaddRegBase | (6ULL << shader::kSrcBShift) | (4ULL << shader::kSrcAShift) | 2ULL;
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::IAdd);
    WRINKLE_CHECK_EQ(ir->dst, 2u);
    WRINKLE_CHECK_EQ(ir->src_a, 4u);
    WRINKLE_CHECK_EQ(ir->src_b, 6u);
}

void test_fadd32i_decoding() {
    // FADD32I R5, R7, 2.0f：src_a 是寄存器、第二操作数是 imm32（bits 20:51）。
    constexpr u32 kImm = 0x40000000u;  // 2.0f
    const u64 insn = kFadd32IBase | (7ULL << shader::kSrcAShift) | 5ULL |
                     (static_cast<u64>(kImm) << shader::kImm32Shift);
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::FAdd);
    WRINKLE_CHECK_EQ(ir->dst, 5u);
    WRINKLE_CHECK_EQ(ir->src_a, 7u);
    WRINKLE_CHECK_EQ(ir->imm, kImm);
    WRINKLE_CHECK(ir->use_imm);
}

void test_iadd32i_decoding() {
    // IADD32I R9, R3, 12。
    constexpr u32 kImm = 12u;
    const u64 insn =
        kIadd32IBase | (3ULL << shader::kSrcAShift) | 9ULL |
        (static_cast<u64>(kImm) << shader::kImm32Shift);
    const auto ir = shader::decode(insn);
    WRINKLE_CHECK(ir.has_value());
    WRINKLE_CHECK(ir->op == shader::ir::Op::IAdd);
    WRINKLE_CHECK_EQ(ir->dst, 9u);
    WRINKLE_CHECK_EQ(ir->src_a, 3u);
    WRINKLE_CHECK_EQ(ir->imm, kImm);
    WRINKLE_CHECK(ir->use_imm);
}

void test_unknown_encoding() {
    // 全零指令：无任何模式命中 → Unsupported（不静默跳过）。
    const auto zero = shader::decode(0x0ULL);
    WRINKLE_CHECK_EQ(code_of(zero), StatusCode::Unsupported);

    // 固定位被破坏的 MOV 也必须报错（0xB93 → 0xB92 无表项命中）。
    const auto corrupted = shader::decode(kMovRegBase ^ (1ULL << 51));
    WRINKLE_CHECK_EQ(code_of(corrupted), StatusCode::Unsupported);
}

void test_opcode_table_facts() {
    // 表内容与名称一一对应（防止表条目错位导致的静默误译）。
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[0].name} == "EXIT");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[1].name} == "MOV32I");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[2].name} == "MOV (reg)");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[3].name} == "FADD (reg)");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[4].name} == "FMUL (reg)");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[5].name} == "IADD (reg)");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[6].name} == "FADD32I");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[7].name} == "IADD32I");
    WRINKLE_CHECK(std::string_view{shader::kOpcodeTable[8].name} == "NOP");
    // 模式互斥性：任何两条表项的固定位模式不能同时命中同一条指令。
    for (std::size_t i = 0; i < shader::kRawOpcodeCount; ++i) {
        for (std::size_t j = i + 1; j < shader::kRawOpcodeCount; ++j) {
            const bool disjoint =
                (shader::kOpcodeTable[i].value & shader::kOpcodeTable[j].mask) !=
                    shader::kOpcodeTable[j].value ||
                (shader::kOpcodeTable[j].value & shader::kOpcodeTable[i].mask) !=
                    shader::kOpcodeTable[i].value;
            WRINKLE_CHECK(disjoint);
        }
    }
}

// ---- IR 软件解释器（M3.1）----

void test_interp_scalar_program() {
    // R1=2.0f；R2=3.0f；R3=R1+R2=5.0f；EXIT。
    // 注意：寄存器存原始 32 位位型——MOV32I 装的是位型，FADD 按 f32 解释。
    const std::vector<shader::ir::Instruction> program{
        {shader::ir::Op::Mov, 1, 0, 0, 0x40000000u, true},  // 2.0f
        {shader::ir::Op::Mov, 2, 0, 0, 0x40400000u, true},  // 3.0f
        {shader::ir::Op::FAdd, 3, 1, 2, 0, false},
        {shader::ir::Op::Exit, 0, 0, 0, 0, false},
    };
    shader::Interp interp;
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK(interp.exited());
    WRINKLE_CHECK_EQ(interp.executed(), std::size_t{4});
    WRINKLE_CHECK_EQ(interp.reg(1), 0x40000000u);
    WRINKLE_CHECK_EQ(interp.reg(2), 0x40400000u);
    WRINKLE_CHECK_EQ(interp.reg(3), 0x40A00000u);  // 5.0f

    // 确定性：同程序同初值双跑，寄存器终态一致。
    shader::Interp again;
    WRINKLE_CHECK(again.run(program).has_value());
    for (u32 r = 0; r < shader::ir::kRegCount; ++r) {
        WRINKLE_CHECK_EQ(again.reg(static_cast<u8>(r)), interp.reg(static_cast<u8>(r)));
    }
}

void test_interp_fmul_iadd() {
    // 浮点链：R1=2.0f、R2=3.0f → FMUL R4=6.0f；
    // 整数链：R7=10、R8=20 → IADD R5=30；IADD32I R6=R5+(-8)=22。
    const std::vector<shader::ir::Instruction> program{
        {shader::ir::Op::Mov, 1, 0, 0, 0x40000000u, true},  // 2.0f
        {shader::ir::Op::Mov, 2, 0, 0, 0x40400000u, true},  // 3.0f
        {shader::ir::Op::FMul, 4, 1, 2, 0, false},
        {shader::ir::Op::Mov, 7, 0, 0, 10, true},
        {shader::ir::Op::Mov, 8, 0, 0, 20, true},
        {shader::ir::Op::IAdd, 5, 7, 8, 0, false},
        {shader::ir::Op::IAdd, 6, 5, 0, 0xFFFFFFF8u, true},
        {shader::ir::Op::Exit, 0, 0, 0, 0, false},
    };
    shader::Interp interp;
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK_EQ(interp.reg(4), 0x40C00000u);  // 6.0f
    WRINKLE_CHECK_EQ(interp.reg(5), 30u);
    WRINKLE_CHECK_EQ(interp.reg(6), 22u);  // 30 + (-8)
}

void test_interp_imm_ops() {
    // FADD32I 语义：R1 = 1.5f；R2 = R1 + 2.5f = 4.0f（全精确可表示值）。
    shader::Interp interp;
    interp.set_reg(1, 0x3FC00000u);  // 1.5f
    const std::vector<shader::ir::Instruction> program{
        {shader::ir::Op::FAdd, 2, 1, 0, 0x40200000u, true},
        {shader::ir::Op::Exit, 0, 0, 0, 0, false},
    };
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK_EQ(interp.reg(2), 0x40800000u);  // 4.0f
}

void test_interp_mov_reg() {
    shader::Interp interp;
    interp.set_reg(1, 0x13579BDFu);
    const std::vector<shader::ir::Instruction> program{
        {shader::ir::Op::Mov, 2, 1, 0, 0, false},
        {shader::ir::Op::Exit, 0, 0, 0, 0, false},
    };
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK_EQ(interp.reg(2), 0x13579BDFu);
}

void test_interp_exit_stops() {
    // EXIT 之后的指令不得执行。
    const std::vector<shader::ir::Instruction> program{
        {shader::ir::Op::Mov, 1, 0, 0, 5, true},
        {shader::ir::Op::Exit, 0, 0, 0, 0, false},
        {shader::ir::Op::Mov, 2, 0, 0, 9, true},
    };
    shader::Interp interp;
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK(interp.exited());
    WRINKLE_CHECK_EQ(interp.executed(), std::size_t{2});
    WRINKLE_CHECK_EQ(interp.reg(1), 5u);
    WRINKLE_CHECK_EQ(interp.reg(2), 0u);
}

void test_interp_no_exit_program() {
    // 无 EXIT 的程序合法：跑满即止，exited() 为 false 供调用方断言。
    const std::vector<shader::ir::Instruction> program{
        {shader::ir::Op::Mov, 1, 0, 0, 7, true},
    };
    shader::Interp interp;
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK(!interp.exited());
    WRINKLE_CHECK_EQ(interp.executed(), std::size_t{1});
    WRINKLE_CHECK_EQ(interp.reg(1), 7u);
}

void test_interp_end_to_end() {
    // 全链验收：真实 64 位编码 → 译码 → IR → 执行。
    // MOV32I R1, 2.0f；MOV32I R2, 3.0f；FADD R3, R1, R2；EXIT。
    const std::vector<u64> words{
        kMov32IBase | (0x40000000ULL << shader::kImm32Shift) | 1ULL,  // 2.0f
        kMov32IBase | (0x40400000ULL << shader::kImm32Shift) | 2ULL,  // 3.0f
        kFaddRegBase | (1ULL << shader::kSrcAShift) | (2ULL << shader::kSrcBShift) | 3ULL,
        kExitBase,
    };
    std::vector<shader::ir::Instruction> program;
    for (u64 word : words) {
        auto decoded = shader::decode(word);
        WRINKLE_CHECK(decoded.has_value());
        program.push_back(*decoded);
    }
    shader::Interp interp;
    WRINKLE_CHECK(interp.run(program).has_value());
    WRINKLE_CHECK(interp.exited());
    WRINKLE_CHECK_EQ(interp.reg(3), 0x40A00000u);  // 2 + 3 = 5.0f
}

}  // namespace

int run_shader_frontend_suite() {
    test_exit_decoding();
    test_nop_decoding();
    test_mov_reg_decoding();
    test_mov32i_full_imm_decoding();
    test_fadd_reg_decoding();
    test_fmul_reg_decoding();
    test_iadd_reg_decoding();
    test_fadd32i_decoding();
    test_iadd32i_decoding();
    test_unknown_encoding();
    test_opcode_table_facts();
    test_interp_scalar_program();
    test_interp_fmul_iadd();
    test_interp_imm_ops();
    test_interp_mov_reg();
    test_interp_exit_stops();
    test_interp_no_exit_program();
    test_interp_end_to_end();
    return wrinkle::test::failure_counter();
}
