// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// AArch64 指令级 fixture 测试。
//
// 覆盖：立即数搬移 / 算术 / 逻辑 / 标志位 / 条件分支 / 无条件分支 /
//       比较分支 / 子程序调用返回 / 循环 / 访存 / SVC 陷入 / HLT 停止 /
//       未实现指令。
//
// 编码器与解释器共用 asm.hpp 的位域定义，因此这里同时验证了
// "编码器 ↔ 译码器"的一致性：任何一方的位域写错都会立刻在这里暴露。
//
// PC 期望一律写成 kFixtureCodeBase + 4 * N（N = 已执行的指令条数），
// 避免手算偏移出错。
#include "check.hpp"

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "core/cpu/asm.hpp"
#include "core/cpu/coverage.hpp"
#include "core/cpu/fixture.hpp"

int run_cpu_fixture_suite();

namespace {

using namespace wrinkle;
using namespace wrinkle::asm64;

/// 执行 N 条指令后的 PC
constexpr VAddr pc_after(u64 instructions) noexcept {
    return kFixtureCodeBase + 4 * instructions;
}

/// 已执行的 fixture 条数（验收标准：≥ 20 条且 100% 通过）
int g_fixture_count = 0;
/// G2 覆盖表门禁：登记已执行 fixture 名，声明与实际联动（防漂移）。
std::vector<std::string_view> g_executed_names;

void check_fixture(const CpuFixture& fixture) {
    ++g_fixture_count;
    g_executed_names.push_back(fixture.name);
    const FixtureResult result = run_cpu_fixture(fixture);
    if (result.ok) {
        return;
    }
    std::printf("[FAIL] fixture '%s': %s\n", std::string{fixture.name}.c_str(),
                result.message.c_str());
    wrinkle::test::report_failure(__FILE__, __LINE__, fixture.name);
}

// ---------------------------------------------------------------- 立即数搬移
void test_movz_family() {
    check_fixture({
        .name = "movz_zero",
        .code = {movz(0, 0)},
        .expect_x = {{0, 0}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "movz_imm16",
        .code = {movz(0, 0x1234)},
        .expect_x = {{0, 0x1234}},
        .expect_pc = pc_after(1),
    });

    // MOVZ x0, #0x12, LSL #16
    check_fixture({
        .name = "movz_shift16",
        .code = {movz(0, 0x12, 1)},
        .expect_x = {{0, 0x12'0000}},
        .expect_pc = pc_after(1),
    });

    // MOVZ 保留低半字，MOVK 替换高半字
    check_fixture({
        .name = "movk_preserves_low_half",
        .code = {movz(0, 0xFFFF), movk(0, 0x1234, 1)},
        .expect_x = {{0, 0x1234'FFFF}},
        .expect_pc = pc_after(2),
    });

    // MOVN 是"按位取反的立即数"
    check_fixture({
        .name = "movn_zero",
        .code = {movn(0, 0)},
        .expect_x = {{0, 0xFFFF'FFFF'FFFF'FFFFull}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "movn_shift48",
        .code = {movn(0, 0x00FF, 3)},
        .expect_x = {{0, 0xFF00'FFFF'FFFF'FFFFull}},
        .expect_pc = pc_after(1),
    });

    // 写 XZR（31 号）必须被丢弃
    check_fixture({
        .name = "movz_to_xzr_is_discarded",
        .code = {movz(31, 0x1234)},
        .expect_x = {{31, 0}},
        .expect_pc = pc_after(1),
    });
}

// ---------------------------------------------------------------- 算术
void test_arithmetic() {
    check_fixture({
        .name = "add_imm",
        .code = {add_imm(1, 0, 10)},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 15}},
        .expect_pc = pc_after(1),
    });

    // ADD x1, x0, #1, LSL #12
    check_fixture({
        .name = "add_imm_lsl12",
        .code = {add_imm(1, 0, 1, true)},
        .initial_x = {{0, 1}},
        .expect_x = {{1, 0x1001}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "sub_imm",
        .code = {sub_imm(1, 0, 3)},
        .initial_x = {{0, 10}},
        .expect_x = {{1, 7}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "add_reg",
        .code = {add_reg(2, 0, 1)},
        .initial_x = {{0, 3}, {1, 4}},
        .expect_x = {{2, 7}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "sub_reg",
        .code = {sub_reg(2, 0, 1)},
        .initial_x = {{0, 10}, {1, 3}},
        .expect_x = {{2, 7}},
        .expect_pc = pc_after(1),
    });

    // 32-bit 变体（ADD w0, w0, #0）：结果必须零扩展到 64 位
    check_fixture({
        .name = "add_w32_zero_extend",
        .code = {0x11000000u},
        .initial_x = {{0, 0xFFFF'FFFF'FFFF'FFFFull}},
        .expect_x = {{0, 0x0000'0000'FFFF'FFFFull}},
        .expect_pc = pc_after(1),
    });
}

// ---------------------------------------------------------------- 逻辑
void test_logic() {
    check_fixture({
        .name = "and_reg",
        .code = {and_reg(2, 0, 1)},
        .initial_x = {{0, 0xF0}, {1, 0x3C}},
        .expect_x = {{2, 0x30}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "orr_reg",
        .code = {orr_reg(2, 0, 1)},
        .initial_x = {{0, 0xF0}, {1, 0x0F}},
        .expect_x = {{2, 0xFF}},
        .expect_pc = pc_after(1),
    });

    check_fixture({
        .name = "eor_reg",
        .code = {eor_reg(2, 0, 1)},
        .initial_x = {{0, 0xFF}, {1, 0x0F}},
        .expect_x = {{2, 0xF0}},
        .expect_pc = pc_after(1),
    });

    // ANDS 把结果写回并更新标志位
    check_fixture({
        .name = "ands_reg",
        .code = {ands_reg(2, 0, 1)},
        .initial_x = {{0, 0xF0}, {1, 0x0F}},
        .expect_x = {{2, 0}},
        .expect_pc = pc_after(1),
    });
}

// ---------------------------------------------------------------- 标志位
void test_flags() {
    // CMP x0, #3 且 x0=5：C=1（无借位），N=0，Z=0
    check_fixture({
        .name = "cmp_imm_sets_carry",
        .code = {cmp_imm(0, 3)},
        .initial_x = {{0, 5}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x2000'0000,
    });

    // CMP x0, #5 且 x0=5：Z=1，C=1
    check_fixture({
        .name = "cmp_imm_sets_zero",
        .code = {cmp_imm(0, 5)},
        .initial_x = {{0, 5}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x6000'0000,
    });

    // SUBS x1, x0, #1 且 x0=0：结果全 1，N=1，C=0（借位），V=0
    check_fixture({
        .name = "subs_sets_negative",
        .code = {subs_imm(1, 0, 1)},
        .initial_x = {{0, 0}},
        .expect_x = {{1, 0xFFFF'FFFF'FFFF'FFFFull}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x8000'0000,
    });

    // ADDS x1, x0, #1 且 x0=全 1：结果 0，Z=1，C=1
    check_fixture({
        .name = "adds_sets_carry_and_zero",
        .code = {adds_imm(1, 0, 1)},
        .initial_x = {{0, 0xFFFF'FFFF'FFFF'FFFFull}},
        .expect_x = {{1, 0}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x6000'0000,
    });

    // ANDS 结果为 0：Z=1，C=0，V=0
    check_fixture({
        .name = "ands_sets_zero_flag",
        .code = {ands_reg(2, 0, 1)},
        .initial_x = {{0, 0}, {1, 0xFF}},
        .expect_x = {{2, 0}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x4000'0000,
    });
}

// ---------------------------------------------------------------- 控制流
void test_control_flow() {
    // B 无条件跳过一条指令
    check_fixture({
        .name = "b_skips_instruction",
        .code = {movz(0, 1), b(2), movz(0, 0xBAD), movz(0, 0x55)},
        .expect_x = {{0, 0x55}},
        .expect_pc = pc_after(4),
    });

    // B.EQ 命中
    check_fixture({
        .name = "b_eq_taken",
        .code = {cmp_imm(0, 5), b_cond(0, 2), movz(1, 0xBAD), movz(1, 0x11), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 0x11}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });

    // B.EQ 未命中
    check_fixture({
        .name = "b_eq_not_taken",
        .code = {cmp_imm(0, 6), b_cond(0, 2), movz(1, 0xBAD), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 0xBAD}},
        .expect_pc = pc_after(3),
        .expect_halted = true,
    });

    // CBZ 命中（x0 == 0）
    check_fixture({
        .name = "cbz_taken",
        .code = {cbz(0, 2), movz(1, 0xBAD), movz(1, 0x11), hlt()},
        .initial_x = {{0, 0}},
        .expect_x = {{1, 0x11}},
        .expect_pc = pc_after(3),
        .expect_halted = true,
    });

    // CBZ 未命中（x0 != 0）
    check_fixture({
        .name = "cbz_not_taken",
        .code = {cbz(0, 2), movz(1, 0x22), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 0x22}},
        .expect_pc = pc_after(2),
        .expect_halted = true,
    });

    // CBNZ 命中（x0 != 0）
    check_fixture({
        .name = "cbnz_taken",
        .code = {cbnz(0, 2), movz(1, 0xBAD), movz(1, 0x11), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 0x11}},
        .expect_pc = pc_after(3),
        .expect_halted = true,
    });

    // BL：链接寄存器 x30 = 下一条指令地址；RET 回来后继续执行
    check_fixture({
        .name = "bl_and_ret",
        .code = {bl(3), movz(0, 0x11), hlt(), movz(0, 0x99), movz(1, 0x42), ret()},
        .expect_x = {{0, 0x11}, {1, 0x42}, {30, pc_after(1)}},
        .expect_pc = pc_after(2),
        .expect_halted = true,
    });

    // 偏移为 0 的分支（自旋等待 b .）：PC 必须停在分支本身，
    // 绝不能因"PC 未变化"被误判为顺序指令而落穿到 HLT。
    // 回归背景：内核预算耗尽用例曾暴露此缺陷（b(0) 落穿后跑进零填充区）。
    check_fixture({
        .name = "branch_to_self_no_fallthrough",
        .code = {b(0), hlt()},
        .max_steps = 64,
        .expect_pc = pc_after(0),
        .expect_halted = false,
    });
}

// ---------------------------------------------------------------- 循环
void test_loop() {
    // 求 1..10 之和 = 55
    check_fixture({
        .name = "sum_loop",
        .code = {movz(0, 0), movz(1, 1), movz(2, 10), add_reg(0, 0, 1), add_imm(1, 1, 1),
                 cmp_reg(1, 2), b_cond(13, -3), hlt()},
        .max_steps = 256,
        .expect_x = {{0, 55}, {1, 11}, {2, 10}},
        .expect_pc = pc_after(7),
        .expect_halted = true,
    });
}

// ---------------------------------------------------------------- 访存
void test_memory() {
    check_fixture({
        .name = "str_then_ldr",
        .code = {movz(0, 0x1234), str_imm(0, 2, 0), ldr_imm(1, 2, 0)},
        .initial_x = {{2, kFixtureDataBase}},
        .expect_x = {{1, 0x1234}},
        .expect_pc = pc_after(3),
        .expect_mem = {{kFixtureDataBase, 0x1234}},
    });

    // 带偏移的访存：偏移以 8 字节为单位
    check_fixture({
        .name = "str_ldr_with_offset",
        .code = {movz(0, 0xAA), str_imm(0, 2, 1), ldr_imm(1, 2, 1)},
        .initial_x = {{2, kFixtureDataBase}},
        .expect_x = {{1, 0xAA}},
        .expect_pc = pc_after(3),
        .expect_mem = {{kFixtureDataBase + 8, 0xAA}},
    });

    // 初始内存可见
    check_fixture({
        .name = "ldr_reads_initial_memory",
        .code = {ldr_imm(0, 2, 0)},
        .initial_x = {{2, kFixtureDataBase}},
        .init_mem = {{kFixtureDataBase, 0xDEAD'BEEFull}},
        .expect_x = {{0, 0xDEAD'BEEFull}},
        .expect_pc = pc_after(1),
    });
}

// ---------------------------------------------------------------- 陷入与停止
void test_trap_and_stop() {
    // SVC：陷入宿主，PC 前进到下一条，后续指令不执行
    check_fixture({
        .name = "svc_traps",
        .code = {svc(0x42), movz(0, 0x11)},
        .expect_x = {{0, 0}},
        .expect_pc = pc_after(1),
        .expect_svc_count = 1,
    });

    // HLT：程序正常结束，PC 停在 HLT 上
    check_fixture({
        .name = "hlt_stops",
        .code = {movz(0, 7), hlt(), movz(0, 9)},
        .expect_x = {{0, 7}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });

    // 未实现的指令：应当报错并停在故障指令上
    check_fixture({
        .name = "unknown_instruction_is_reported",
        .code = {0x0000'0000u},
        .expect_pc = kFixtureCodeBase,
        .expect_unknown = true,
    });

    // 访存故障：STR 到未映射地址
    check_fixture({
        .name = "str_to_unmapped_faults",
        .code = {movz(2, 0x1234), str_imm(0, 2, 0)},
        .expect_pc = pc_after(1),
        .expect_fault = true,
    });
}

// ---------------------------------------------------------------- G2：编码类覆盖（15 类逐类一条）
// 命名前缀 cov_<tag> 与 coverage.hpp 的表项联动：缺任何一条，门禁即失败。
void test_g2_class_coverage() {
    check_fixture({
        .name = "cov_branch_b",
        .code = {movz(0, 1), b(2), movz(0, 0xBAD), movz(0, 0x55), hlt()},
        .expect_x = {{0, 0x55}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_branch_cond",
        .code = {cmp_imm(0, 5), b_cond(0, 2), movz(1, 0xBAD), movz(1, 0x11), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 0x11}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_cbz_cbnz",
        .code = {cbz(0, 2), movz(1, 0xBAD), movz(1, 0x11), hlt()},
        .initial_x = {{0, 0}},
        .expect_x = {{1, 0x11}},
        .expect_pc = pc_after(3),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_ret",
        .code = {bl(2), hlt(), movz(0, 7), ret()},
        .expect_x = {{0, 7}, {30, pc_after(1)}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        // x1 = 代码基址 + 5*4（index 5）；BR 跳过 index 4 的坏值。
        .name = "cov_br",
        .code = {movz(1, 0x14), movk(1, 0, 1), movk(1, 1, 2), br(1), movz(0, 0xBAD),
                 movz(0, 0x42), hlt()},
        .expect_x = {{0, 0x42}},
        .expect_pc = pc_after(6),
        .expect_halted = true,
    });
    check_fixture({
        // BLR 到 index 6 的子程序；RET 回到 index 4 的 HLT，x30 被写入。
        .name = "cov_blr",
        .code = {movz(1, 0x18), movk(1, 0, 1), movk(1, 1, 2), blr(1), hlt(), nop(),
                 movz(0, 0x99), ret()},
        .expect_x = {{0, 0x99}, {30, pc_after(4)}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_svc",
        .code = {svc(0x42), hlt()},
        .expect_pc = pc_after(1),
        .expect_svc_count = 1,
    });
    check_fixture({
        .name = "cov_hlt",
        .code = {movz(0, 7), hlt()},
        .expect_x = {{0, 7}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_nop",
        .code = {nop(), hlt()},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_mov",
        .code = {movz(0, 0x1234), movk(0, 0xABCD, 2), hlt()},
        .expect_x = {{0, 0x0000ABCD00001234ULL}},
        .expect_pc = pc_after(2),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_addsub_imm",
        .code = {add_imm(1, 0, 10), sub_imm(2, 1, 4), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 15}, {2, 11}},
        .expect_pc = pc_after(2),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_addsub_reg",
        .code = {add_sub_shifted(2, 0, 1, 0, 2), hlt()},  // LSL #2
        .initial_x = {{0, 3}, {1, 4}},
        .expect_x = {{2, 19}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_logic_reg",
        .code = {logical_shifted(2, 0, 1, 1), hlt()},  // ORR
        .initial_x = {{0, 0xF0}, {1, 0x0F}},
        .expect_x = {{2, 0xFF}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_ldr",
        .code = {ldr_imm(0, 1, 0), hlt()},
        .initial_x = {{1, kFixtureDataBase}},
        .init_mem = {{kFixtureDataBase, 0x1122334455667788ULL}},
        .expect_x = {{0, 0x1122334455667788ULL}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "cov_str",
        .code = {str_imm(0, 1, 2), hlt()},
        .initial_x = {{0, 0xABCD}, {1, kFixtureDataBase}},
        .expect_pc = pc_after(1),
        .expect_mem = {{kFixtureDataBase + 16, 0xABCD}},
        .expect_halted = true,
    });
}

// ---------------------------------------------------------------- G2：变体批次（编码器边界 / 标志 / 寻址）
void test_g2_variant_batch() {
    // 立即数搬移：hw=1/3 与按位取反。
    check_fixture({
        .name = "g2_movn_hw1",
        .code = {movn(0, 0x00FF, 1), hlt()},
        .expect_x = {{0, 0xFFFFFFFFFF00FFFFULL}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_movk_hw3_overwrites",
        .code = {movz(0, 0xFFFF), movk(0, 0x1234, 3), hlt()},
        .expect_x = {{0, 0x123400000000FFFFULL}},
        .expect_pc = pc_after(2),
        .expect_halted = true,
    });
    // 移位寄存器：LSR / ASR / ADDS 标志。
    check_fixture({
        .name = "g2_add_reg_lsr",
        .code = {add_sub_shifted(2, 0, 1, 1, 1), hlt()},
        .initial_x = {{0, 10}, {1, 8}},
        .expect_x = {{2, 14}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_sub_reg_asr_negative",
        .code = {add_sub_shifted(2, 0, 1, 2, 1, true), hlt()},
        .initial_x = {{0, 100}, {1, 0xFFFFFFFFFFFFFFF0ULL}},
        .expect_x = {{2, 108}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_adds_reg_carry_zero",
        .code = {adds_reg(2, 0, 1), hlt()},
        .initial_x = {{0, 0xFFFFFFFFFFFFFFFFULL}, {1, 1}},
        .expect_x = {{2, 0}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x6000'0000,
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_logic_eor_lsr",
        .code = {logical_shifted(2, 0, 1, 2, 1, 4), hlt()},
        .initial_x = {{0, 0xFF}, {1, 0xF00}},
        .expect_x = {{2, 0x0F}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_ands_w32_zero_extend",
        .code = {logical_shifted(2, 0, 1, 3, 0, 0, true), hlt()},
        .initial_x = {{0, 0xFFFFFFFFULL}, {1, 0x0F}},
        .expect_x = {{2, 0x0F}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_add_imm_w32_wraps",
        .code = {add_imm_w32(1, 0, 1), hlt()},
        .initial_x = {{0, 0xFFFFFFFFULL}},
        .expect_x = {{1, 0}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_xzr_as_source",
        .code = {add_imm(1, 31, 5), hlt()},
        .expect_x = {{1, 5}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_cmp_discards_destination",
        .code = {subs_imm(31, 0, 5), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{0, 5}},
        .expect_pc = pc_after(1),
        .expect_nzcv = 0x6000'0000,
        .expect_halted = true,
    });
    // 控制流：负偏移循环 / 四个条件码。
    check_fixture({
        .name = "g2_negative_offset_loop",
        .code = {movz(0, 3), sub_imm(0, 0, 1), cbnz(0, -1), hlt()},
        .max_steps = 32,
        .expect_x = {{0, 0}},
        .expect_pc = pc_after(3),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_cond_ne_taken",
        .code = {cmp_imm(0, 5), b_cond(1, 2), movz(1, 0xBAD), movz(1, 1), hlt()},
        .initial_x = {{0, 6}},
        .expect_x = {{1, 1}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_cond_cs_taken",
        .code = {cmp_imm(0, 3), b_cond(2, 2), movz(1, 0xBAD), movz(1, 2), hlt()},
        .initial_x = {{0, 5}},
        .expect_x = {{1, 2}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_cond_mi_taken",
        .code = {subs_imm(1, 0, 1), b_cond(4, 2), movz(2, 0xBAD), movz(2, 4), hlt()},
        .initial_x = {{0, 0}},
        .expect_x = {{2, 4}},
        .expect_pc = pc_after(4),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_cond_al_taken",
        .code = {b_cond(14, 2), movz(1, 0xBAD), movz(1, 14), hlt()},
        .expect_x = {{1, 14}},
        .expect_pc = pc_after(3),
        .expect_halted = true,
    });
    // 访存与陷入边界。
    check_fixture({
        .name = "g2_ldr_last_slot_in_page",
        .code = {ldr_imm(0, 1, 511), hlt()},
        .initial_x = {{1, kFixtureDataBase}},
        .init_mem = {{kFixtureDataBase + 511 * 8, 0xCAFEBABEULL}},
        .expect_x = {{0, 0xCAFEBABEULL}},
        .expect_pc = pc_after(1),
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_str_xzr_then_ldr",
        .code = {str_imm(31, 1, 0), ldr_imm(2, 1, 0), hlt()},
        .initial_x = {{1, kFixtureDataBase}},
        .init_mem = {{kFixtureDataBase, 0xDEADULL}},
        .expect_x = {{2, 0}},
        .expect_pc = pc_after(2),
        .expect_mem = {{kFixtureDataBase, 0}},
        .expect_halted = true,
    });
    check_fixture({
        .name = "g2_ldr_unmapped_faults",
        .code = {ldr_imm(0, 1, 0)},
        .initial_x = {{1, 0x9'0000'0000ULL}},
        .expect_pc = pc_after(0),
        .expect_fault = true,
    });
    check_fixture({
        .name = "g2_unknown_at_second_instruction",
        .code = {movz(0, 1), 0x0000'0000u},
        .expect_pc = pc_after(1),
        .expect_unknown = true,
    });
    check_fixture({
        .name = "g2_svc_imm_variant",
        .code = {svc(0x1234), hlt()},
        .expect_pc = pc_after(1),
        .expect_svc_count = 1,
    });
    check_fixture({
        .name = "g2_hlt_imm_variant",
        .code = {hlt(0x42)},
        .expect_pc = pc_after(0),
        .expect_halted = true,
    });
}

// ---------------------------------------------------------------- G2：覆盖表门禁
void test_cpu_coverage_table() {
    u32 covered = 0;
    for (const cpu::CoverageEntry& entry : cpu::kCoverageTable) {
        if (entry.state != cpu::CoverageState::Implemented) {
            continue;
        }
        // 表自身一致：代表编码必须命中该类的判定式。
        if ((entry.sample & entry.mask) != entry.value) {
            std::printf("[FAIL] coverage entry '%s': sample does not match mask/value\n",
                        std::string{entry.name}.c_str());
            wrinkle::test::report_failure(__FILE__, __LINE__, entry.name);
            continue;
        }
        // 声明与实际联动：每个实现类至少有一条 cov_<tag> fixture 真跑过。
        bool found = false;
        for (const std::string_view name : g_executed_names) {
            if (name.starts_with(entry.fixture_tag)) {
                found = true;
                break;
            }
        }
        if (!found) {
            std::printf("[FAIL] coverage entry '%s': no fixture with tag '%s'\n",
                        std::string{entry.name}.c_str(), std::string{entry.fixture_tag}.c_str());
            wrinkle::test::report_failure(__FILE__, __LINE__, entry.name);
        } else {
            ++covered;
        }
    }
    if (covered != cpu::implemented_count()) {
        std::printf("[FAIL] cpu coverage %u/%u implemented classes fixture-covered\n", covered,
                    cpu::implemented_count());
        wrinkle::test::report_failure(__FILE__, __LINE__, "coverage gate");
    }
    std::printf("cpu coverage: %u/%u implemented classes fixture-covered; %u gaps documented\n",
                covered, cpu::implemented_count(), cpu::gap_count());
}

}  // namespace

int run_cpu_fixture_suite() {
    test_movz_family();
    test_arithmetic();
    test_logic();
    test_flags();
    test_control_flow();
    test_loop();
    test_memory();
    test_trap_and_stop();
    test_g2_class_coverage();
    test_g2_variant_batch();
    test_cpu_coverage_table();

    std::printf("cpu fixtures: %d executed, %d failed\n", g_fixture_count,
                wrinkle::test::failure_counter());
    return wrinkle::test::failure_counter();
}
