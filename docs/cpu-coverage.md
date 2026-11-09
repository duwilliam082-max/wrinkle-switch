# AArch64 编码空间覆盖报告（G2）

> 状态基线：2026-11-05
> 机器可读事实：`src/core/cpu/coverage.hpp`（constexpr 覆盖表）；门禁：`tests/unit/test_cpu_fixture.cpp::test_cpu_coverage_table`
> 配套：`fixture.hpp`（声明式 fixture 契约）、`aarch64_interpreter.cpp`（解释器判定式）、`asm.hpp`（编码器）

## 1. 为什么需要这张表

M2-A 交付的 38 条 CPU fixture 只有"条数"这一模糊指标：无法回答**哪些编码类已覆盖、哪些还是空白、声明是否与实际一致**。G2 把覆盖变成三件可核对的事实：

1. **表**：解释器的每个编码类判定条件（`mask`/`value`）与代表编码（`sample`）登记在 `coverage.hpp`；
2. **联动**：每个 Implemented 类绑定一个 `fixture_tag`，测试侧登记所有已执行 fixture 名——类名声明若与实际 fixture 脱节，门禁失败（防漂移）；
3. **门禁**：`cpu coverage: 15/15 implemented classes fixture-covered; 9 gaps documented` 由测试实际打印，缺任何一类即 ctest 失败。

## 2. 已实现编码类（15 / 15 全覆盖）

顺序与 `aarch64_interpreter.cpp::execute_` 的判定顺序一致；`sample` 由 `asm.hpp` 编码器产出，测试断言 `(sample & mask) == value`。

| # | 编码类 | 判定式（mask / value） | 覆盖 fixture 前缀 |
|---|---|---|---|
| 1 | B / BL | `0x7C000000 / 0x14000000` | `cov_branch_b` |
| 2 | B.cond | `0xFF000010 / 0x54000000` | `cov_branch_cond` |
| 3 | CBZ / CBNZ | `0xFE000000 / 0xB4000000` | `cov_cbz_cbnz` |
| 4 | RET | `0xFFFFFC1F / 0xD65F0000` | `cov_ret` |
| 5 | BR | `0xFFFFFC1F / 0xD61F0000` | `cov_br` |
| 6 | BLR | `0xFFFFFC1F / 0xD63F0000` | `cov_blr` |
| 7 | SVC | `0xFFE0001F / 0xD4000001` | `cov_svc` |
| 8 | HLT | `0xFFE0001F / 0xD4400001` | `cov_hlt` |
| 9 | NOP | `0xFFFFFFFF / 0xD503201F` | `cov_nop` |
| 10 | MOVZ / MOVK / MOVN | `0x1F800000 / 0x12800000` | `cov_mov` |
| 11 | ADD / SUB（立即数） | `0x1F800000 / 0x11000000` | `cov_addsub_imm` |
| 12 | ADD / SUB（移位寄存器） | `0x1F200000 / 0x0B000000` | `cov_addsub_reg` |
| 13 | AND / ORR / EOR / ANDS（移位寄存器） | `0x1F200000 / 0x0A200000` | `cov_logic_reg` |
| 14 | LDR（无符号偏移，64 位） | `0xFFC00000 / 0xF9400000` | `cov_ldr` |
| 15 | STR（无符号偏移，64 位） | `0xFFC00000 / 0xF9000000` | `cov_str` |

## 3. 变体覆盖（G2 批次）

除逐类金标外，本批次补齐解释器中已实现但无 fixture 的**变体维度**：

| 维度 | 代表 fixture | 钉死的事实 |
|---|---|---|
| 立即数 hw | `g2_movn_hw1`、`g2_movk_hw3_overwrites`、`cov_mov` | hw=1/2/3 的移位与按位取反 |
| 移位类型 | `g2_add_reg_lsr`、`g2_sub_reg_asr_negative`、`g2_logic_eor_lsr` | LSR / ASR（含负数算术右移）/ 逻辑操作数移位 |
| 标志位 | `g2_adds_reg_carry_zero`、`g2_cmp_discards_destination` | ADDS 寄存器形态的 C/Z；CMP 写 XZR 时只设标志不写寄存器 |
| 32 位变体 | `g2_add_imm_w32_wraps`、`g2_ands_w32_zero_extend` | 结果截断 + 零扩展到 64 位 |
| XZR | `g2_xzr_as_source`、`g2_str_xzr_then_ldr` | 读 XZR 恒 0、写 XZR 丢弃 |
| 条件码 | `g2_cond_ne/cs/mi/al_taken` | NE(1) / CS(2) / MI(4) / AL(14) |
| 控制流 | `g2_negative_offset_loop`、`cov_br`、`cov_blr` | 负偏移回跳、间接跳转、带链接间接跳转 |
| 访存边界 | `g2_ldr_last_slot_in_page`、`g2_ldr_unmapped_faults` | imm12=511 命中页内最后 8 字节；未映射 → Fault |
| 陷入/停止 | `g2_svc_imm_variant`、`g2_hlt_imm_variant`、`g2_unknown_at_second_instruction` | 立即数变体与故障 PC 定位 |

**fixture 总数：38 → 74（+36），全部通过。**

## 4. Gap 清单（9 类，显式登记为路线图）

以下 AArch64 主要编码类**解释器尚未实现**——表中只登记名字与范围，不虚构 `mask`/`value`；不计入覆盖率分母。每解锁一类需：实现解释分支 → 加 `Implemented` 表项 → 加编码器（`asm.hpp`）→ 加 `cov_<tag>...` fixture → 门禁自动纳入。

| # | Gap | 备注 |
|---|---|---|
| 1 | 逻辑立即数（bitmask） | 与移位寄存器形态共用 `0x0A...` 顶层族，需区分 bit28/bit21 |
| 2 | 乘除（MADD / MUL / UDIV / SDIV） | |
| 3 | 位域（SBFM / UBFM / BFM / EXTR） | |
| 4 | 条件选择/比较（CSEL / CCMP / CCMN） | |
| 5 | ADR / ADRP | 与装载重定位链（G1.4）相关 |
| 6 | 其他访存（LDUR/STUR、LDP/STP、寄存器偏移、其他位宽） | |
| 7 | 原子/独占（CAS、LDXR/STXR） | 多线程同步语义 |
| 8 | 系统（MRS/MSR、BRK、SYS、cache/TLB 维护） | |
| 9 | FP / SIMD（标量、向量、NEON） | 体量最大，按真实游戏需求驱动 |

## 5. 维护约定

1. 解释器新增/修改一个编码判定分支 → 同步 `coverage.hpp` 表项与 `cov_<tag>` fixture，否则门禁失败；
2. 新增编码器必须与既有便捷编码器 `static_assert` 互锁（`asm.hpp` 已示范 7 条互锁）；
3. 覆盖表打印行 `cpu coverage: X/Y ...` 是 CI 可核对的门禁输出，不得删除；
4. Gap 转 Implemented 时，必须同时补"编码器 ↔ 译码器"双向互验 fixture（本批次的所有 `g2_*` 即范例）。

## 6. 诚实边界

- 本表覆盖的是**本项目解释器自洽 + 编码器/译码器一致**，不是与真实 ARM64 硬件的一致性（后者需 M2-B dynarmic 差分或硬件实测）；
- Gap 清单是"已知未实现的主要编码大类"，不是 AArch64 全编码空间的完备枚举（例如异常级、指针认证、SVE 未单列）；
- 行覆盖率（代码行执行比例）见 `docs/coverage-baseline.md`（G3 度量底座）；与本表的"编码类覆盖率"是**不同口径**，二者不可互相替代。
