# Wrinkle26 · 遗留问题整合执行计划（完善版 / Command Plan v2）

> 原稿生成日期：2026-11-09　|　完善日期：2026-11-09
> 依据：M2.5 / M3 v0 代码审查、M3.1–M3.7 阶段评审、全项目状况分析（2026-11-09）
> 代码基线：`src` 9,692 行 / `tests` 5,858 行 / `main.cpp` 908 行；行覆盖率 **85.77%（3502/4083）**
> 状态：**执行中**（第 0–5 刀已完成：P1-7 / P0-1 / P1-1·P1-2·P1-8 / P1-3·P1-4 / P1-6·P1-9·P1-10 / P2-4·P2-5·P2-8，证据见 §11；其余待执行）。本文件只描述命令与变更，不代为执行。
> **VCS**：2026-11-09 已初始化本地仓库，基线提交 `727096c`（135 文件）；回滚/审计改用 git，§1.4 的无 VCS 快照流程保留为额外保险。
> **单一事实来源（SSOT）**：`docs/remediation-plan.md`。用户提供的 brain 目录副本为同内容快照，禁止只改其一；两处不一致时以本文件为准。
> **事实核对范围**：本版逐条核对了原稿中的行号、数字、已关闭证据、命令可用性与 CI 现状；核对结论与偏差见 §0.3。凡未独立核实的内容均显式标注，不以推断冒充事实。

---

## 0. 状态总账

### 0.0 统一分类与优先级标准（新增，适用于全部条目）

**主分类（每条必须且只能有一个，次分类写在"依赖与风险"中）**

| 标签 | 含义 | 典型验收面 |
|---|---|---|
| `CORR` | 正确性缺陷 / 未定义行为 / 双后端语义分叉 | 黄金用例、UBSan、帧哈希逐位一致 |
| `GUARD` | CI 与本地门禁缺失，缺陷可无声回流 | 门禁脚本负向验证 + CI job 出现 |
| `ARCH` | 架构/结构/接口契约债 | 依赖方向、行数、模块边界 |
| `DOC` | 文档漂移与决策可追溯性 | 关键词命中、索引完整、生成物禁止手改 |
| `BND` | 边界值、能力边界、资源上限 | 极值用例、显式错误码 |
| `EXC` | 异常流程、故障恢复、进程级失败 | 故障注入、状态复位、降级路径 |
| `DEP` | 依赖、供应链、环境、工具链、流程前置 | 离线/组合矩阵验证、流程可替代方案 |
| `PERF` | 性能与资源开销 | bench 预算、回归系数 |

**优先级判据（统一为「影响 × 触发概率 × 修复成本」三维，冲突时取更高者）**

| 级别 | 定义 | 升/降级规则 |
|---|---|---|
| **P0** | 已知 UB 或正确性错误，**可由 guest/不可信输入触发**，且位于默认构建路径 | 仅当"默认构建不编译该路径"时可降为 P1 |
| **P1** | 门禁缺失导致缺陷可无声回流；或里程碑硬前置；或默认路径外的正确性分叉 | 若同时阻塞其他条目 → 提前到首刀 |
| **P2** | 结构/一致性/边界债，不影响当前已验证路径的正确性，但抬高后续成本 | 与 P0/P1 同一文件时可搭车 |
| **P3** | 健壮性打磨，且**根因事实尚待核对** | 事实核对后若确认为正确性错误 → 升 P0/P1 |

**统一字段（每条详情均按此模板，缺一不可）**

```
分类 · 优先级 · 状态 · 负责人（角色） · 预估
背景 / 影响范围 / 复现或触发条件 / 变更 / 验收 / 依赖与风险
```

**状态枚举**：`未开始` / `进行中` / `待外部输入` / `已关闭` / `已并入 X`（合并重复项时保留原 ID 并标注去向）。
**负责人角色**：`CPU/内核`、`GPU/RHI`、`CI/工具链`、`文档/合规`、`用户`、`发布`（角色待具体指派，本清单不指定人名）。
**证据形式**：优先写**符号名 + 文件**，行号仅作辅助（本次核对已发现行号漂移，见 §0.3 第 11 条）。

### 0.1 已关闭（保留原 ID；已核实存在于当前代码，勿重复处理）

| ID | 问题 | 关闭方式 | 核实证据 | 复核结论 |
|---|---|---|---|---|
| A1 | `TraceVerifier` 漏检轨迹截断 | 已修 | `trace.hpp` `matched() = matched_ && idx_ == expected_.size()` + `test_replay_truncation` | ✅ 本轮实读 `trace.hpp` 确认该表达式存在 |
| A2 | `ITrace` / `ITraceSink` 命名混淆 | 已修 | 重命名 `replay::IRecordReplaySink` + 交叉注释 | 未逐字复核，保留原稿结论 |
| A3 | `load_trace_lines` 定长 `fgets` 拆行 | 已修 | 改为逐字符读取 | ⚠️ 本轮在 `src/platform/file.cpp` 未检出 `getc/fgetc` 类实现；**证据位置待复核**（不否定已修复结论，仅提示补定位） |
| A4 | `trace_line` 定长 512 缓冲静默截断 | 已修 | 改用 `std::format` | ✅ `trace.cpp` 检出处 `std::format` 8 处 |
| A5 | `TraceRecorder` 刷新语义未说明 | 已文档化 | `trace.hpp` 类注释 | 保留原稿结论 |
| A6 | `TraceEvent` 扁平结构未说明边界 | 已文档化 | `trace.hpp` 结构注释 | ⚠️ 与 P2-7 相关：结构注释与 Gpu 事件注释口径不一致（见 §0.3 第 8 条） |
| B1 | `tick()` 失败路径重复提交命令 | 已修 | `gpu.cpp:225` 传输后立即 `clear()` + 2 条回归测试 | ✅ 本轮确认 `frame_commands_.clear()` 在 `gpu.cpp:225` |
| B2 | 提交模式 6/7 被静默忽略 | 已修 | `gpu.cpp:193` `default → Unsupported` | ✅ `gpu.cpp` 检出 `default:`/`Unsupported` 多处；行号以符号为准 |
| B3 | 未知 `Command::Kind` 被静默跳过 | 已修 | `render_software.cpp:631`、`render_vulkan.cpp:723` | ✅ 缺陷已修；⚠️ 实际命中在 `render_software.cpp:629/632`、`render_vulkan.cpp:722/724`（行号漂移，见 §0.3 第 11 条） |
| B8 | `Fermi2D::hi()/lo()` 死代码 + `hi(0x257)` 越界 | 已移除 | 全仓已无 `hi(` / `lo(` 调用 | ✅ `src/core/gpu/` 检出 0 处 |

### 0.2 待执行看板（保留全部原 ID 与「问题/优先级/影响面/预估」列；新增列为统一标注）

> **合并说明**：本表定位为**看板**，只承载索引与分工字段；每条的背景/影响/复现/变更/验收写在 §2–§5 详情中，不再两处重复描述。原 §0.2 的"问题/优先级/影响面/预估"字段保留。§1 与 §6 的命令重复已合并：§1 只保留一次性基线建立，§6 保留每刀验收，互相交叉引用。

| ID | 问题 | 分类 | 优先级 | 影响面 | 复现条件（摘要） | 负责人 | 状态 | 预估 | 详情 |
|---|---|---|---|---|---|---|---|---|---|
| **P0-1** | MME `ExtractShiftLeft*` 移位量 guest 可控且 ≥32 → **UB** | CORR | **P0** | 正确性 / UBSan / 可移植性 | 宏指令 `src_a` 寄存器置 ≥32 后执行两类操作 | GPU/RHI | **已关闭**（①②③；④ 待 CI UBSan） | 0.3 刀 | §2、§11 |
| P1-1 | 行覆盖率未进 CI（仅本地脚本） | GUARD | P1 | 守门 | 原：`ci.yml` 无 `coverage` job；**2026-11-14 已加入** | CI/工具链 | **已关闭**（本机正负向通过；CI 真实运行未验证） | 0.3 刀 | §3、§11 |
| P1-2 | 性能预算/回归未进 CI | GUARD/PERF | P1 | 守门 | 原：`ci.yml` 无 `dev-check` job；**2026-11-14 已加入** | CI/工具链 | **已关闭**（本机正负向通过；CI 真实运行未验证） | 0.3 刀 | §3、§11 |
| P1-3 | 无架构门禁（依赖方向靠人守） | GUARD/ARCH | P1 | 结构腐化 | 原：注入违规 include 无人拦截；**2026-11-17 已落地门禁** | CI/工具链 | **已关闭**（本机正负向验证；CI 运行未验证） | 0.5 刀 | §3、§11 |
| P1-4 | 无 `clang-format` / `clang-tidy` | GUARD | P1 | 规范漂移 | 原：改坏一行格式 PR 仍可合并；**2026-11-17 审计 P1-1 已修 shallow clone 空转** | CI/工具链 | **进行中**（CI 门禁空转缺陷已修；本机无 clang 工具，实查路径待 CI 首跑） | 0.5 刀 | §3、§11 |
| P1-5 | **许可复核欠账**（SPIRV-Headers / sirit） | DEP/DOC | P1 | 阻塞 R1.3 | `deps-license.csv` 两项仍为「疑似/待复核」 | 用户 | 待外部输入 | 用户动作 | §3 |
| **P1-6** | Vulkan Clear 静默忽略 `command.depth`（zeta 清除） | CORR/BND | P1 | 双后端语义分叉 | 原：绑定 zeta + Vulkan 后端静默忽略；**2026-11-17 已闭合** | GPU/RHI | **已关闭**（真实 GPU 实测逐位一致） | 0.3 刀 | §3、§11（新增） |
| **P1-7** | 本地无 git 仓库，回滚/commit/diff 流程全部不可用 | DEP/EXC | P1 | 流程前置 | 原：`git status` 报错；**2026-11-09 已初始化**（复现条件已失效） | 发布 | **已关闭（基础）**：VCS 已建立；CI/remote/REUSE lint 仍待办 | 0.2 刀 | §3、§11（新增） |
| **P1-8** | FetchContent 固定 commit 的联网/供应链/LICENSE 版本耦合 | DEP | P1 | 构建确定性 / 合规 | 离线或上游历史重写时启用 `vulkan` preset | CI/工具链 | **已关闭**（本机实测三分支；CI 上 vulkan 矩阵属 P1-9） | 0.3 刀 | §3、§11（新增） |
| **P1-9** | `vulkan` preset 与 coverage/asan/cxx23 组合未验证；CI 无 GPU/loader | DEP | P1 | 矩阵覆盖 | 原：组合从未构建验证；**2026-11-17 本机三项实测 + CI vulkan-compile job 落地** | CI/工具链 | **已关闭**（本机实测；CI 运行未验证，asan 插桩仅 CI） | 0.3 刀 | §3、§11（新增） |
| **P1-10** | `vkCreateDevice` 驱动级崩溃为进程级失败，`initialize()` 无法捕获 | EXC/DEP | P1 | 可用性 / 降级 | 2026-11-08 本机 `0xC00000FD` 已实际发生 | GPU/RHI | **已关闭**（前置探测落地+正向实测；崩溃本身不可捕获已文档化，进程隔离留 M-A2 后评估） | 0.5 刀 | §3、§11（新增） |
| P2-1 | `main.cpp` 908 行承担集成验证（不受测试框架约束） | ARCH | P2 | 可维护性 | 原：九帧断言不在 ctest 内；**2026-11-28 抽出场景库 + 集成用例** | GPU/RHI | **已关闭**（main 14 行、ctest 5→6） | 1 刀 | §4、§11 |
| P2-2 | README 严重漂移 | DOC | P2 | 认知 | 原：M3/M2.5/Loader/覆盖率 均 0 命中；**2026-11-28 已补当前状态** | 文档/合规 | **已关闭**（四关键词命中、数字引用生成物） | 0.2 刀 | §4、§11 |
| P2-3 | ADR 0001–0006 缺号 | DOC | P2 | 决策可追溯 | 原：仅 0007/0008；**2026-11-28 索引落地并推断缺号** | 文档/合规 | **已关闭**（未虚构 0001–0006 正文） | 0.2 刀 | §4、§11 |
| P2-4 | `width * 4u` u32 溢出（3 处） | BND/CORR | P2 | 边界 | 原：`width=0x40000000` 时乘积回绕为 0；**2026-11-17 三处已改 u64** | GPU/RHI | **已关闭**（4 条用例 + 锚点不变） | 0.2 刀 | §4、§11 |
| P2-5 | `isa.hpp` 非法模式字符静默忽略 | BND/GUARD | P2 | 扩表安全 | 原：改 `x` 仍能编译；**2026-11-17 已改编译期失败** | CPU/内核 | **已关闭**（负向验证：注入后构建退出 1） | 0.2 刀 | §4、§11 |
| P2-6 | 重叠 blit 静默产生错误结果 | CORR/BND | P2 | 正确性 | 原：同显存 src/dst 相交静默污染；**2026-11-28 共享判定拒绝** | GPU/RHI | **已关闭**（重叠 Unsupported、相邻成功） | 0.5 刀 | §4、§11 |
| P2-7 | GPU 事件 `tick` 用自增序号，与内核虚拟时钟语义混用 | ARCH/DOC | P2 | 轨迹可读性 | 原：同一 sink 混合接收内核与 GPU 事件；**2026-11-28 gpu_seq 分离** | CPU/内核 | **已关闭**（v2 格式一次切换） | 0.5 刀 | §4、§11 |
| P2-8 | `pass_buffer_` 裸指针 + 隐式"同步提交"契约未写明 | ARCH | P2 | 后端契约 | 原：异步后端保存 `commands` 指针后延迟读取会悬垂；**2026-11-17 契约已写明 + ADR 0009** | GPU/RHI | **已关闭**（注释无强制力，M-A2 实施时评审须显式核对） | 0.2 刀 | §4、§11 |
| **P2-9** | `draw_raster` 整面镜像 4 MiB/次的性能/内存边界与 Unsupported 路径无回归 | BND/PERF | P2 | 性能 / 异常覆盖 | 连续多帧 Draw；或 Draw 开启 depth_test | GPU/RHI | 未开始 | 0.3 刀 | §4（新增） |
| **P2-10** | `gpu::Memory` 固定 4 MiB / NRO 镜像 64 MiB 上限 / 区域权限仅记录不强制 | BND/DEP | P2 | 地址边界 / 隔离 | 大镜像装载；向无 X 权限区域取指 | CPU/内核 | 未开始 | 0.5 刀 | §4（新增） |
| **P2-11** | 后端能力不对等：软件后端支持 BlockLinear，Vulkan 仅 Pitch→Pitch | BND/ARCH | P2 | 组合路径 | 引擎绑定 BlockLinear 源后选 Vulkan 后端 | GPU/RHI | 未开始 | 0.3 刀 | §4（新增） |
| **P2-12** | `copy_and_writeback_` 失败/超时路径无状态复位 | EXC | P2 | 后续命令污染 | `vkQueueSubmit` 失败或 fence 1 s 超时 | GPU/RHI | 未开始 | 0.3 刀 | §4（新增） |
| **P2-13** | `TraceEvent` 增字段/格式变更的兼容策略未定义 | EXC/DEP | P2 | 已归档轨迹 | 原：旧 trace diff 行为未定义；**2026-11-28 v2 一次切换明确报错** | CPU/内核 | **已关闭**（v1→v2 说明落地） | 0.2 刀 | §4、§11 |
| **P2-14** | 门禁口径不一致 + 生成基线跨机器 diff + REUSE 对 `_deps` 未验证 | DEP/GUARD | P2 | 守门可信度 | 本地 `dev-check --with-vulkan` 与 `ci.yml` 对比 | CI/工具链 | 未开始 | 0.3 刀 | §4（新增） |
| P3-1a | `bits()` 的 `1u << (hi-lo+1)` 潜在 UB | BND | P3 | 健壮性 | 出现 32 位字段时 | CPU/内核 | 未开始 | 0.3 刀 | §5 |
| P3-1b | `shift_value()` 32 位变体 imm6 语义偏离 | BND | P3 | 健壮性 | 32 位变体 `imm6 ∈ [32,63]` | CPU/内核 | 未开始 | —（与 a 同刀） | §5 |

> "刀" = 本项目的一次可独立验收会话粒度。
> **关联但不合并**：P3-1a/1b 与 P0-1 同属"移位量语义"根因，建议同一会话按同一事实来源处理；因模块与验证面不同，保留独立 ID。P1-1 与 P1-2 同属 CI 守门，建议同一 job/同一刀落地但保留独立验收标准。A1/A5 与 P2-7 不重复（前者为截断/文档，后者为字段语义）。

### 0.3 审阅发现的事实偏差（本版已修正，便于逐条核对）

> 注：本表数字是 **2026-11-09 审阅当时**的实测值；执行后的当前值以文件头与 §11 为准，本表不随每刀回改（留存决策痕迹）。

| # | 原稿表述 | 核对结论 | 本版处理 |
|---|---|---|---|
| 1 | 清单只存在于 brain 目录 | 项目内已有同名 `docs/remediation-plan.md`，内容与原稿一致 | 指定 `docs/` 为 SSOT，副本同步，避免双份漂移 |
| 2 | 「基线锚点（8 个）」且表格把清屏帧排第 2 | 冒烟实际输出 **9 项 m3 指标 = 8 个帧哈希 + 1 个宏值 `0x00000025`**；清屏帧最后输出 | §1 改为「九指标」表，按真实输出顺序 |
| 3 | P1-5 sirit 上游写作 `SaschaWillems/...` | `deps-license.csv` 实际为 `ReinUsesLisp/sirit` | 修正为两个明确 URL |
| 4 | P1-1 / §6 用 `--min 80`；规格文档用 `--min 84` | 两处阈值冲突；`coverage.py --min` 默认 `None`（无门禁） | 统一为 **84**（与 `r-line-backend-spec.md` §5.1 一致）；因当前 84.47% 缓冲仅 0.47 点，标注"先补测抬基线再启用门禁"为待确认决策点 |
| 5 | P1-2「真正的 3% 回归阻断」 | `dev-check.py` 实际 `REGRESSION_FACTOR = 1.2`（**20% WARN**），硬预算 3 ns / 50 ns 判 FAIL | 修正为 20% WARN + 硬预算 FAIL；更严阈值另立项 |
| 6 | P1-3 规则表标注「✅ 成立」 | 按目录判定**不成立**：`core/kernel/thread.hpp:18` include `core/cpu/registers.hpp`；`core/gpu/gpu.hpp:30` include `core/kernel/trace.hpp` | 规则改为「按 CMake target + 白名单例外」，两条既存 include 登记为例外并说明合理性（纯 POD/接口数据结构，`trace` 已独立成库） |
| 7 | P0-1「覆盖率当前 65.02%」易被读成整体 | 65.02% 是**单文件** `macro_interpreter.hpp`（158/243）；整体 84.47% | 明确标注单文件口径 |
| 8 | P2-7「时间域混用」定性为缺陷 | `trace.hpp:44` 注释写「事件发生时的虚拟时钟」，`:64` 又写「Gpu … tick 取 GPU 自身的事件序号（无内核时钟耦合）」——**文档自相矛盾**，实现是有意设计 | 问题重述为「字段语义文档矛盾 + 混合 sink 无时间域标识」；原稿「35 行轨迹断言」未独立核实，标注改动前需重新定位 |
| 9 | P0-1「本机 GCC 不支持 sanitizer」 | 实测 `cmake --preset asan`：`WRINKLE_SUPPORTS_ASAN/UBSAN` 均 Failed 并告警跳过 | ✅ 断言成立，补实测证据 |
| 10 | 清单大量依赖 `git revert` / commit / `git diff origin/main...HEAD` | **本地无 `.git`**，`git rev-parse` 返回 `not a git repository` | 新增 P1-7；相关流程改写为「快照/文件级备份」并标注「若后续启用 VCS 可恢复 git 流程」。**2026-11-09 迁移条件已满足**：`git init` + 基线提交 `727096c`，现行流程见 §11 |
| 11 | 证据用行号（B3 `631/723`） | 实际在 `render_software.cpp:629/632`、`render_vulkan.cpp:722/724` | 证据以符号名为准，行号仅辅助；§0.0 写入规范 |
| 12 | P1-1 CI job 调 `python scripts/coverage.py --min 80` | 脚本默认跑完整 configure/build/test，与 job 前置步骤重复构建；且 `coverage` testPreset 排除 bench | 建议 `--no-configure --no-build --no-test --min 84` 汇总门禁，或拆为「构建 job + 汇总 job」。**2026-11-14 落地**：改为单步 `python scripts/coverage.py --min 84`（脚本自带全流程，job 内不再重复 cmake/ctest），阈值统一 84 |
| 13 | P2-2 称 README `37 条 fixture` | 当前 CPU fixture 为 **74 条**（G2 后） | 修正为 74，并列入 README 必改数字 |

### 0.4 新增条目索引（按缺口类型分组，编号续接原结构、不打乱原 ID）

| 缺口类型 | 新增 ID | 一句话 |
|---|---|---|
| 正确性/边界场景 | P1-6、P2-9、P2-10、P2-11 | zeta 清除分叉、整面镜像开销与 Unsupported 无回归、显存/权限边界、后端能力不对等 |
| 异常流程 | P1-10、P2-12、P2-13 | 驱动进程级崩溃、GPU 提交失败状态复位、轨迹格式变更兼容 |
| 依赖风险 | P1-7、P1-8、P1-9、P2-14 | 无 VCS、FetchContent 供应链、preset 组合与 CI 无 GPU、门禁口径不一致 |

---

## 1. 执行前准备（每次会话开头都跑）

```powershell
# 1.1 环境
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
cd d:/wrinkle-switch

# 1.2 建立/确认基线（结果必须记录，后续每刀比对）
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
.\build\dev\wrinkle_smoke.exe | Select-String "m3 |sum 1..10|smoke OK"
```

**回归锚点（九项指标：8 个帧哈希 + 1 个宏值；顺序按冒烟实际输出）**

| # | 指标 | 值 |
|---|---|---|
| 1 | `m3 first frame` | `0x61D05E6725BD8325` |
| 2 | `m3 composite` | `0xCA2A401759DBAF25` |
| 3 | `m3 macro value` | `0x00000025`（非哈希，同样必须逐位不变） |
| 4 | `m3 triangle` | `0x44618CCE24926125` |
| 5 | `m3 indexed quad` | `0x83B8F37DDC322325` |
| 6 | `m3 blended` | `0x83E03896B8BE9B25` |
| 7 | `m3 depth` | `0xA4A997347FF28325` |
| 8 | `m3 shader` | `0xBF1A78807BB46CE5` |
| 9 | `m3 clear frame` | `0xEBDAB59BF2A02325` |

```powershell
# 1.3 记录到临时文件，便于逐刀 diff
cmake --build --preset dev; ctest --preset dev | Out-File .\build\ctest-before.txt
.\build\dev\wrinkle_smoke.exe | Select-String "m3 " | Out-File .\build\anchors-before.txt
```

**1.4 变更追踪（对应 P1-7）**：2026-11-09 起已有 VCS（基线 `727096c`），回滚/审计/改动清单改用 `git revert` / `git diff` / 每刀一个 commit（见 §6）。本版原为无 VCS 环境设计的文件级快照（`build/snapshots/<ID>/`）保留为**额外保险**，不再是必需步骤。每刀验收命令统一见 §6（不与本节重复）。

---

## 2. P0 — 正确性缺陷（先做，阻塞其他）

### P0-1 消除 MME 移位未定义行为

`CORR` · `P0` · **已关闭（2026-11-09；④ 待 CI UBSan）** · `GPU/RHI` · `0.3 刀`

- **背景**：`src/core/gpu/macro_interpreter.hpp` 的 `Operation::ExtractShiftLeftImmediate`（约 254–262）与 `ExtractShiftLeftRegister`（约 263–272）把 guest 可控的 32 位寄存器值直接用作移位量。C++ 中 `u32 >> shift` / `<< shift` 在 `shift ≥ 32` 时为 UB；x86 上通常表现为取低 5 位，但不同后端/优化级别结果不可假定一致。宏指令来自 guest 命令流，属于不可信输入。
- **影响范围**：所有经 MME 宏发射的路径（当前冒烟 `m3 macro value`、合成首帧、宏驱动绘制）；UBSan/其他架构下可能给出不同帧哈希；优化等级变化可能改变行为，威胁确定性锚点。
- **复现/触发条件**：构造宏指令使 `Opcode::src_a(raw)` 指向值为 `32` / `40` / `0xFFFFFFFF` 的寄存器，分别执行两类 ExtractShiftLeft 操作；本机 `cmake --preset asan` 实测 `WRINKLE_SUPPORTS_UBSAN` Failed（sanitizer 被跳过），故本机只能靠 fixture 断言，UBSan 证据须来自 CI Linux job。
- **位置/现状（本轮实读确认）**
  ```cpp
  const u32 shift = reg_(Opcode::src_a(raw));   // 255 / 264 行，32 位全值
  ... (reg_(Opcode::src_b(raw)) >> shift) ...    // 256 行
  ... << shift;                                  // 267 行
  ```
- **变更（两处统一）**
  ```cpp
  // 移位量取低 5 位：消除 UB，且与当前 x86 实测行为一致（不改变既有帧哈希）。
  // 事实待核对：真实 MME 对 >=32 的语义若为"结果置 0"，需改为显式分支并另立 fixture。
  const u32 shift = reg_(Opcode::src_a(raw)) & 31u;
  ```
- **必须同时补的回归用例**（`tests/unit/test_gpu.cpp` 宏用例区，复用现有 helper）

  | 用例 | 构造 | 断言 |
  |---|---|---|
  | C1 | shift 寄存器 = 32 | 返回 `ok`，结果等于 `(src >> (32 & 31)) & mask` |
  | C2 | shift 寄存器 = 40 | 同上（取低 5 位 = 8） |
  | C3 | shift 寄存器 = `0xFFFFFFFF` | 返回 `ok`，不崩溃、不越界 |
  | C4 | `ExtractShiftLeftRegister` 同三组 | 同上 |

- **验证命令**：`cmake --build --preset dev; ctest --preset dev`；`python scripts/coverage.py --min 84`；`.\build\dev\wrinkle_smoke.exe | Select-String "m3 "`。
- **验收**：① `ctest --preset dev` 5/5；② **单文件** `macro_interpreter.hpp` 行覆盖率 ≥ 80%（原 **158/243 = 65.02%**；整体基线另见头部，勿混淆）；③ 九项锚点逐位不变；④ UBSan 无 `shift exponent`（本机 sanitizer 不可用，需在 CI 的 `asan`/`ubsan` job 满足；本机至少做到覆盖率提升 + 用例覆盖该分支）。
  **实测（2026-11-09）**：① ✅ 5/5（四预设全过）；② ✅ **207/243 = 85.19%**；③ ✅ 双跑一致、`m3 macro value = 0x00000025` 保持；④ ⚠️ **未验证**（本机 `WRINKLE_SUPPORTS_UBSAN` Failed，转 CI 依赖）。
- **依赖与风险**：与 P3-1a/1b 同类根因（移位量语义），建议同一事实来源核对后一起处理；改动若改变既有宏值 `0x00000025`，须停下来解释，不得放宽断言。真机 MME 语义若与"取低 5 位"不同，需另立 fixture 并更新本条验收。
- **回滚**：VCS 已建立（基线 `727096c`）；`git revert <P0-1 commit>`，或 `git diff 727096c..HEAD -- src/core/gpu/macro_interpreter.hpp tests/unit/test_gpu.cpp` 审计。
- **完成记录**：见 §11（含变更清单、全量零失败证据与诚实边界）。

---

## 3. P1 — 把「本地能证明」升级为「CI 守得住」＋ 新增正确性/异常/依赖条目

> 原四项（P1-1~P1-4）互不依赖，可并行，建议同一 CI 改动刀内落地；全部完成后 `dev-check` 仍须 ALL PASS。新增条目见 §3.6 起。

### P1-1 覆盖率进 CI

`GUARD` · `P1` · **已关闭（2026-11-14；CI 真实运行未验证）** · `CI/工具链` · `0.3 刀`

- **背景**：`coverage` preset 与 `scripts/coverage.py` 已存在（G3 落地），但 `.github/workflows/ci.yml` 的 matrix 仅 `dev/asan/tsan/cxx23-fallback/windows-msvc`，compliance job 只跑许可/资产/REUSE；行覆盖率只在本地人工执行，新增代码降低覆盖率不会阻断合入。
- **影响范围**：所有后续改动；`docs/r-line-backend-spec.md` §5.1 的「覆盖率不回退」当前无 CI 强制力。
- **复现/触发条件**：在任一 PR 中删掉一组测试 → CI 全绿；或本地 `python scripts/coverage.py --min 84` 退出 1 而 CI 无对应 job。
- **变更**：`CMakePresets.json` **无需改动**（原稿正确）；`ci.yml` 新增 `coverage` job。注意 `coverage.py` 默认执行 configure→build→test→汇总，job 内应避免重复构建：
  ```yaml
    coverage:
      name: line coverage gate
      runs-on: ubuntu-latest
      steps:
        - uses: actions/checkout@v4
        - name: Install ninja
          run: sudo apt-get update && sudo apt-get install -y ninja-build
        - name: Full coverage run
          run: python scripts/coverage.py --min 84
  ```
  （若坚持原稿三段式，则最后一步改用 `python scripts/coverage.py --no-configure --no-build --no-test --min 84` 只做汇总门禁。）
- **验收**：`python scripts/coverage.py --min 84` 退出 0；CI 出现该 job 并列入必需检查；负向验证：临时把 `--min` 设为 95 → job 必须失败。
- **依赖与风险**：**阈值口径冲突已统一为 84**（原稿 80 与规格 §5.1 的 84 冲突）。当前实测 84.47%，缓冲仅 0.47 点，易被新增未测源文件打穿 → **待确认决策**：先按 P2-9/P2-1 补测把基线抬到 ≥86，或在 CI 首版显式记录「84 为硬下限、86 为目标」。`coverage` testPreset 排除 bench（`-O0` 下性能预算不适用），该排除须在 job 输出中可见。CI 的 Linux GCC 版本与本机 GCC 16.1 不同，gcov JSON 字段兼容性未验证（见 P1-9）。

### P1-2 性能预算与回归进 CI

`GUARD`/`PERF` · `P1` · **已关闭（2026-11-14；CI 真实运行未验证）** · `CI/工具链` · `0.3 刀`

- **背景**：`scripts/dev-check.py` 已含 ctest + 冒烟 + 4 项 bench + 2 项硬预算 + 双合规，但只在本地跑，CI 无对应 job。
- **影响范围**：`try_resolve_fast ≤ 3.0 ns`、`cpu_dispatch_loop ≤ 50 ns` 两项硬预算；相对基线退化告警。
- **复现/触发条件**：在 fastmem 路径引入一次额外间接寻址 → 本地 `dev-check.py` 报 FAIL/WARN，CI 仍全绿。
- **变更**：`ci.yml` 新增 `acceptance` job 调 `python scripts/dev-check.py`（原稿 YAML 保留）。
- **验收**：job 退出 0；两项硬预算在 CI 生效；负向验证：临时调大 `HARD_BUDGET` 之外的指标或注入慢路径 → 出现 FAIL。
- **依赖与风险**：原稿「3% 回归阻断」表述与实现不符——实际为 `REGRESSION_FACTOR = 1.2`（**20% 触发 WARN**），硬预算为 FAIL。CI 无 `bench/baseline.json` 时相对比对退化为「仅硬预算 + 无基线记录」，这是可接受的中间态；真正严格回归阻断需「基线随版本提交 + 机器指纹隔离」，另立项，不在本条内承诺。与 P1-1 可合并为同一 CI job 的两个 step 以复用构建缓存，但保留两条独立验收。

### P1-3 架构门禁脚本

`GUARD`/`ARCH` · `P1` · **已关闭（2026-11-17；CI 运行未验证）** · `CI/工具链` · `0.5 刀`

- **背景**：`project-plan.md` 规定模块单向依赖（kernel→cpu、gpu→rhi、loader→kernel 等），目前只靠 CMake target 与人工 review 维持，没有可执行的越界检查。
- **影响范围**：结构腐化；一旦 core 反向依赖 backend，接口倒置被破坏且难以回滚。
- **复现/触发条件**：在 `src/core/gpu/` 中 `#include "backend/render_software.hpp"` → 当前无任何门禁报错。
- **变更**：新增 `scripts/check-arch.py`。**规则判定口径修正**（原稿按目录判定会误报，见下）：以 CMake target 依赖为权威，文本扫描作为补充，并登记既存白名单例外。

  | 规则 | 判定 | 本轮核对现状 |
  |---|---|---|
  | `src/core/kernel/**` 不得 include `backend/`、`shader/` | 文本扫描 `#include` | ✅ 0 处 |
  | `src/core/gpu/**` 不得 include `backend/`、`core/kernel/*.hpp`（`trace.hpp` 除外） | 同上 | ⚠️ `gpu.hpp:30` include `core/kernel/trace.hpp` → **白名单例外** |
  | `src/core/kernel/**` 不得 include `core/cpu/`（`registers.hpp` 除外） | 同上 | ⚠️ `thread.hpp:18` include `core/cpu/registers.hpp` → **白名单例外**（纯 POD 寄存器结构） |
  | `src/shader/**` 不得 include `core/gpu/`、`core/kernel/`、`backend/` | 同上 | ✅ 0 处 |
  | `src/core/**` 不得 include `backend/` | 同上 | ✅ 0 处 |
  | `third_party/reference/` 不得出现在任何 `CMakeLists.txt` | 文本扫描 | ✅ 0 处 |

  > 两条例外都是**接口数据结构**复用，且 `trace` 已独立成 `wrinkle_trace` 库（gpu 不链接 kernel）；门禁须按 target 而非目录判定，否则会把合法设计判为违规。
- **验收**：正常仓库退出 0；**负向验证必须做**——故意注入一条违规 include（如 `src/core/gpu/gpu.cpp` include `backend/...`）→ 脚本退出 1，移除后退出 0；加入 `compliance` job。
- **依赖与风险**：CI 需 Python；规则表须随新模块同步维护（否则门禁逐渐失真）。**无 git 仓库**（P1-7）不影响本脚本（直接扫描工作区文件）。

### P1-4 `clang-format` / `clang-tidy` 最小落地方案

`GUARD` · `P1` · **进行中（2026-11-17；实查路径待 CI 首跑）** · `CI/工具链` · `0.5 刀`

> 本机实测无任何 clang-format/clang-tidy 来源（MSYS2/VS/pip/LLVM 均无）→ `.clang-format`、`.clang-tidy`、`scripts/check-format.py` 已落地，CI 接入 compliance job（pip 安装固定版本 18.1.8）；本机验证了降级路径（SKIP 退出 0 / `--require-tool` FAIL 退出 1）与改动文件收集逻辑。**clang-format 实际格式检查路径在本机与 CI 均未实跑**，待 CI 首跑闭合。

- **背景**：仓库无 `.clang-format` / `.clang-tidy`，格式与静态检查靠人工；15,550 行 `src`+`tests` 若全量 reformat 会淹没 review。
- **影响范围**：规范漂移、PR review 噪音；与锚点比对的可读性。
- **复现/触发条件**：提交一个缩进/列宽不合规的 `.cpp` → PR 无任何格式失败。
- **变更**（原稿配置保留，拆为两个可独立验收的子项）
  - **P1-4a**：新增 `.clang-format`（LLVM / 4 空格 / 100 列 / `Inline` / `PointerAlignment: Left`），新增 `scripts/check-format.py`，对**改动文件**跑 `clang-format --dry-run -Werror`。
  - **P1-4b**：新增 `.clang-tidy`（`-*, bugprone-*, modernize-use-nullptr, performance-*`），依赖 `CMAKE_EXPORT_COMPILE_COMMANDS`（`base` preset 已开启）。
  - **获取改动文件的替代方案**（原稿 `git diff --name-only origin/main...HEAD` **不可用**，见 P1-7）：无 VCS 时用「本刀快照差集」（§1.4 的 `build/snapshots/<ID>/` 与当前文件比对）或显式传入文件清单参数；若日后启用 git，可切回 diff 模式。
- **验收**：新增/改动文件格式合规；负向验证（故意插入不合规缩进）→ 脚本退出 1；CI 加入该 step 后 PR 上格式问题失败；正常表构建 0 警告。
- **依赖与风险**：`clang-format`/`clang-tidy` 版本需固定（CI 与本地一致），否则规则漂移；`bugprone-*` 全开可能在既有代码上产生大量告警 → 首版只作用于改动行，`WarningsAsErrors: ''` 保持原稿设置。

### P1-5 许可复核（**用户动作，不可代劳**）

`DEP`/`DOC` · `P1` · `待外部输入` · `用户` · `用户动作`

- **背景**：`docs/adr/0008-vulkan-dependency.md` §5.1/§5.2 明确记录 SPIRV-Headers 与 sirit 两项「待复核」，并写明「**不得虚构复核结论**」。这是 R1.3（SPIR-V 生成）的硬前置；`docs/deps-license.csv` 中两行复核状态仍为「疑似」。
- **影响范围**：阻塞 R1.3 / M-C；`check-licenses.py` 目前对「疑似」只报 WARN（11 warnings / 0 failures），不会阻断，容易误以为已合规。
- **复现/触发条件**：执行 `Select-String -Path docs/deps-license.csv -Pattern "待复核"` → 命中 2 行；尝试启动 R1.3 即被 ADR 前置拦住。
- **变更/执行步骤**
  ```text
  1) 只读取得上游 LICENSE 原文：
     https://github.com/KhronosGroup/SPIRV-Headers  → LICENSE
     https://github.com/ReinUsesLisp/sirit          → LICENSE   （原稿 SaschaWillems/... 为错误指向）
  2) 人工阅读并判定是否属于 MIT / Apache-2.0 白名单；记录判定日期与原文路径。
  3) 回填 docs/deps-license.csv 两行的「复核状态」与「处置建议」列；
     同步 ADR 0008 §5.1 状态；若 sirit 不通过，按 D4 降级为自写编码器。
  ```
- **验收**：`python scripts/check-licenses.py docs/deps-license.csv` 0 failure，且两行不再含「待复核」；ADR §5.1 状态同步；复核依据（原文路径 + 日期）可追溯。
- **依赖与风险**：需联网只读访问；上游 LICENSE 可能随版本变化 → 复核结论须绑定**固定 commit**（与 P1-8 联动）。本条为纯用户动作，软件侧不得代填结论。

### P1-6 【新增】Vulkan Clear 静默忽略 `command.depth`（zeta 清除）

`CORR`/`BND` · `P1` · **已关闭（2026-11-17，真实 GPU 实测）** · `GPU/RHI` · `0.3 刀`

> 完成记录见 §11.5：采用**方案 ①**（Vulkan 侧 zeta 清除完整实现，与软件后端同序——先 zeta 后颜色保证执行顺序一致（非原子）；zeta 哈希 `0xDFCB3795C607C825` 双后端逐位一致）。

- **背景**：M3.6 起 `Gpu::tick` 在 `maxwell_3d_.zeta_enabled()` 时给组帧的 Clear 命令附加 `clear.depth = zeta_surface()` 与 `clear.depth_clear`。软件后端 `execute_clear_` 在 `command.depth.addr != 0` 时用 `fill32` 清除 zeta 表面；**Vulkan 后端 `execute_clear`（`render_vulkan.cpp:422` 起）只处理颜色表面，全函数未引用 `command.depth` / `depth_clear`**——本轮实读确认。
- **影响范围**：任何「绑定 zeta + 选择 Vulkan 后端」的帧：深度表面保留上一帧值，后续深度测试与软件后端结果分叉；帧哈希颜色可能相同而深度错误，属于**静默正确性缺陷**。
- **复现/触发条件**：构造与冒烟深度帧等价的命令流（绑定 zeta），分别用 `SoftwareBackend` 与 opt-in `VulkanBackend` 执行 Clear，读取 zeta 地址：软件侧为 `clear_depth` 位型，Vulkan 侧保持旧值。当前 `test_vulkan_backend.cpp` 的设备用例均未绑定 zeta，故未暴露。
- **变更**：二选一——① 在 `execute_clear` 中按 `depth.addr != 0` 追加一次 `vkCmdFillBuffer`（u32 = `std::bit_cast<u32>(depth_clear)`）并按 zeta 几何写回显存；② v0 明确断言 `Unsupported`（与 `depth_test.enable` 的处理一致），并在 `IRenderBackend` 契约里写明「zeta 清除尚不支持」。建议先 ②（断言式，与项目风格一致），再在 M-A2 统一回传时改 ①。
- **验收**：新增双后端用例（绑定 zeta 的 Clear）断言两后端错误码/zeta 值一致；九项锚点不变；`WRINKLE_VULKAN_DEVICE_TESTS=1` 全绿。
- **依赖与风险**：与 M-A2（zeta 回传）是同一条能力链；若采用 ② 必须同步更新 ADR 0008 §10 与 `r-line-backend-spec.md` §4 的 v0 边界描述，避免文档声称「三命令全覆盖」而掩盖该分叉。

### P1-7 【新增】本地无 git 仓库，原计划的回滚/commit/diff 流程全部不可用

`DEP`/`EXC` · `P1` · **已关闭（基础，2026-11-09）** · `发布` · `0.2 刀`

> 完成记录见 §11：`.gitignore` 覆盖面核对 → `git init` → 基线提交 `727096c`（135 文件，工作区干净）。**遗留**：CI 的 `actions/checkout` / REUSE lint、远程仓库与分支策略未验证。

- **背景**：本轮实测 `git rev-parse --is-inside-work-tree` 返回 `fatal: not a git repository`。而原稿在 §2（回滚 `git revert`）、§6（每刀一个 commit、commit message 含 ID）、P1-4（`git diff --name-only origin/main...HEAD`）、§7（不可逆点提示）均假设 VCS 存在。
- **影响范围**：**本清单全部条目的执行流程**——无法回滚、无法按 commit 分工、无法自动取改动文件；若照原稿执行会在第一刀就失败。
- **复现/触发条件**：任意目录执行 `git status` → `fatal: not a git repository`。
- **变更**：① 建立文件级快照机制（§1.4）；② 把「commit」纪律改写为「每刀一条 `progress-log.md` 登记 + 快照目录 + 本清单 §0.2 状态更新」；③ P1-4 的改动文件获取改为快照差集或显式清单；④ 明确「若后续初始化 git，可恢复 commit/revert/diff 流程」的迁移条件。
- **验收**：任选一刀按新流程走通（改动前快照 → 改动 → 验收 → 快照恢复演练）；本清单中不再出现依赖 git 的**必需**步骤。
- **依赖与风险**：与 P1-4 强相关；无 VCS 也意味着 CI 上的 PR diff 假设不成立，需确认 CI 是否基于远程仓库（本轮未核实远端配置，标注为**未验证**）。

### P1-8 【新增】FetchContent 固定 commit 的联网/供应链/LICENSE 版本耦合

`DEP` · `P1` · **已关闭（2026-11-14）** · `CI/工具链` · `0.3 刀`

> 完成记录见 §11.3 与 ADR 0008 §11。实现要点：离线覆盖 `FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS`（**判非空**，因 FetchContent 会预声明空值 cache 变量）、目录形态校验、preset 明示首次联网、CI job 显式超时、LICENSE 结论绑定固定 commit。

- **背景**：`WRINKLE_ENABLE_VULKAN=ON` 时 `CMakeLists.txt` 通过 FetchContent 拉取 `KhronosGroup/Vulkan-Headers@2cd90f9d20df57eac214c148f3aed885372ddcfe`（固定 commit，本机实测 18 s 拉取成功）。默认预设 OFF，故当前 CI 不联网，但一旦 P1-9 把 `vulkan` 加进矩阵即产生外部依赖。
- **影响范围**：构建确定性、离线构建、CI 首次配置耗时、上游历史重写导致 hash 失效、LICENSE 文本随版本变化使 P1-5 复核结论过期。
- **复现/触发条件**：断网或屏蔽 GitHub 后执行 `cmake --preset vulkan`；或把 `WRINKLE_VULKAN_HEADERS_TAG` 改为不存在的 hash。
- **变更**：① 在 `vulkan` preset 说明中写明"首次配置需联网"；② 提供 vendoring 或 `FETCHCONTENT_SOURCE_DIR_*` 覆盖路径作为离线方案；③ 把 LICENSE 复核结论绑定到该固定 commit（P1-5 联动）；④ CI job 设置显式超时与失败提示。
- **验收**：离线场景下有明确失败信息或可用离线覆盖路径；固定 commit 可复现同一份头文件；`deps-license.csv` 记录 commit。
- **依赖与风险**：与 P1-5、P1-9 联动；不引入新依赖（保持 ADR 0008 核心集 ≤15 红线）。

### P1-9 【新增】`vulkan` preset 与其他预设的组合未验证；CI 无 GPU/loader

`DEP` · `P1` · **已关闭（2026-11-17，本机实测；CI 运行未验证）** · `CI/工具链` · `0.3 刀`

> 完成记录见 §11.5：vulkan×cxx23 / ×coverage / ×asan 三组合 configure+build+单测全过（经 P1-8 离线覆盖免网络）；asan 插桩本机不支持（WARN 跳过，仅 CI 真实）；CI 新增 `vulkan-compile` job（分层：编译 + 离线契约，设备测试 opt-in SKIP）。

- **背景**：本机四预设（`dev` / `cxx23-fallback` / `coverage` / `vulkan`）各自零失败，但 `WRINKLE_ENABLE_VULKAN` 与 `WRINKLE_COVERAGE` / `WRINKLE_SANITIZER` / `WRINKLE_CXX_STANDARD=23` 的**组合**从未构建验证；`ci.yml` 的 Linux runner 无 GPU 保障，真实设备测试已改为 opt-in `WRINKLE_VULKAN_DEVICE_TESTS=1`，默认 SKIP。
- **影响范围**：CI 矩阵覆盖的真实性——SKIP 不等于通过；组合编译失败会在将来启用时集中爆发。
- **复现/触发条件**：`cmake -S . -B build/vk-cov -DWRINKLE_ENABLE_VULKAN=ON -DWRINKLE_COVERAGE=ON`；或在无 `libvulkan.so.1` 的 Linux runner 上启用 Vulkan job。
- **变更**：① 补一张组合矩阵表（至少 vulkan×cxx23、vulkan×coverage、vulkan×asan 的构建结果）；② CI 分层：默认 job 不启用 Vulkan；单独的 `vulkan-compile` job 只验证**编译**（不跑设备测试），设备测试保留 opt-in 且输出 `[SKIP]` 计数；③ gcov/LLVM 工具链版本差异需在 `coverage.py` 的 JSON 解析上做兼容验证。
- **验收**：组合矩阵每项有实测记录（通过或明确阻塞）；CI job 输出能区分「编译通过」与「设备路径 SKIP」，不把 SKIP 计为通过真实 GPU 路径。
- **依赖与风险**：本机 GCC 16.1 / gcov 16.1，CI 为 ubuntu-latest 的 GCC 版本（未核实）；`WRINKLE_COVERAGE` 明确拒绝 MSVC。与 P1-1、P1-8 联动。

### P1-10 【新增】`vkCreateDevice` 驱动级崩溃为进程级失败，`initialize()` 无法捕获

`EXC`/`DEP` · `P1` · **已关闭（2026-11-17，探测层落地）** · `GPU/RHI` · `0.5 刀`

> 完成记录见 §11.5：`initialize()` 前置零依赖健康探测（复用 probe 的 loader/instance/枚举判据，失败即 Unsupported 供降级，降级判据本身有测试背书）；**vkCreateDevice 内部的驱动级崩溃不可捕获**已文档化（代码注释 + 清单），进程隔离/看门狗留 M-A2 后评估——不假装探测能防住它。

- **背景**：2026-11-08 本机 `vkCreateDevice` 发生 `0xC00000FD`（栈溢出），经**独立最小 Vulkan 程序**复现，确认是驱动/loader 环境而非项目代码；2026-11-09 已自行恢复。当前 `VulkanBackend::initialize()` 对该情形只能返回 `Unsupported`，但崩溃发生在驱动内部时 **连返回值都没有**；现有 `WRINKLE_VULKAN_DEVICE_TESTS=1` 只是让测试 opt-in，生产路径仍可能整进程终止。
- **影响范围**：任何启用 Vulkan 后端的宿主进程；CI/用户机器上驱动异常时无法自动降级到软件后端。
- **复现/触发条件**：驱动异常版本/状态 + `WRINKLE_ENABLE_VULKAN=ON` + `initialize()`；历史证据为 2026-11-08 本机（临时最小程序已删除，复现需重新构造）。
- **变更**：① 在 `initialize()` 前用 `wrinkle_vulkan_probe_cli` 的判据（instance 创建 + 设备枚举）做健康探测，失败即降级软件后端；② 文档化「驱动级崩溃不可捕获」边界，评估把 device 创建放到隔离子进程/带超时看门狗的必要性（若成本高，先只做 ① 与显式降级开关）；③ 增加 `WRINKLE_FORCE_SOFTWARE_BACKEND` 之类的显式逃生开关。
- **验收**：模拟探测失败（无 loader / 枚举失败）时后端选择为 software 且进程正常退出；文档中明确「驱动崩溃不可由 `Status` 表达」。
- **依赖与风险**：与 P1-9 的 CI 分层联动；子进程隔离属架构决策，若实施需走 ADR。

---

## 4. P2 — 结构债与一致性（含新增边界/异常/依赖条目）

### P2-1 抽出 `tests/integration/`，给 `main.cpp` 瘦身

`ARCH` · `P2` · **已关闭（2026-11-28）** · `GPU/RHI` · `1 刀`

- **背景**：本轮实测 `src/app/main.cpp` **908 行**，承担九帧确定性、多线程、IPC、轨迹等事实上的集成验证，但它是 app，不受 `check.hpp` 与 ctest 约束。
- **影响范围**：集成场景断言只以「程序退出码 + 打印哈希」形式存在，回归失败可能被误读；`app` 模块行覆盖率 77.59%（405/522）低于整体。
- **复现/触发条件**：在 `main.cpp` 某个场景里删掉一条像素断言 → 单测与 ctest 全部仍绿（只有人工看输出才能发现）。
- **变更**（原稿四步保留，细化场景清单与顺序）
  1. 新增 `tests/integration/`（`CMakeLists.txt`，目标 `wrinkle_integration_tests`）；
  2. 按场景迁移并改为「场景 → `check.hpp` 断言」：`m3` 九帧（首帧/合成/宏/三角形/索引/混合/深度/着色/清屏）、多线程调度、IPC、轨迹录制与回放；**九项锚点同时作为集成用例的黄金值**；
  3. `main.cpp` 保留薄驱动（参数 → 场景 → 摘要，目标 ≤ 200 行）；
  4. `add_test(NAME wrinkle_integration_tests ...)`。
- **验收**：`ctest` 从 5 → 6；九项锚点逐位不变；`main.cpp` ≤ 200 行；每个被抽出的场景至少一条 `check.hpp` 断言；负向验证：故意改错一个场景断言 → ctest 失败。
- **依赖与风险**：**最大的一次重构，必须单独一刀**，不与 P0/P1 混做；无 VCS（P1-7）下需完整文件快照；迁移前后锚点须逐项 diff。

### P2-2 README 同步

`DOC` · `P2` · **已关闭（2026-11-28）** · `文档/合规` · `0.2 刀`

- **背景**：本轮实测 `README.md` 中 `M3` / `M2.5` / `Loader` / `覆盖率` 命中数均为 **0**；`fixture` 出现 5 次但数字为旧值（原稿称 37 条，当前 CPU fixture 为 **74 条**）。
- **影响范围**：新协作者认知、构建复现、外部审阅对项目完成度的判断。
- **复现/触发条件**：`Select-String -Path README.md -Pattern "M3|M2\.5|Loader|覆盖率"` → 0 命中。
- **变更**：把「已验证状态」改为当前实测；补 M2.5 / M3.x / Loader / 覆盖率 84.47% / Vulkan 三命令 opt-in 逐位一致；把 fixture 数更正为 74；补四预设与门禁命令。
- **验收**：关键词全部命中；README 中的构建命令在干净目录可复现；数字与 `coverage-baseline.md`、`cpu-coverage.md` 一致。
- **依赖与风险**：README 数字会随每刀变化 → 建议只引用生成物（`docs/coverage-baseline.md`）而不硬编码易变数字，或把数字更新列入 §6 每刀清单。

### P2-3 ADR 缺号核对

`DOC` · `P2` · **已关闭（2026-11-28）** · `文档/合规` · `0.2 刀`

- **背景**：本轮实测 `docs/adr/` 仅 `0007-m2b-slice2-scope.md`、`0008-vulkan-dependency.md`；0001–0006 是否曾存在**无本地 git 历史可查**（P1-7）。原稿把「核对」与「补文档」混为一条，粒度过粗。
- **影响范围**：决策可追溯性；新 ADR 编号从 0009 开始时缺号无解释。
- **复现/触发条件**：`Get-ChildItem docs/adr -Name` → 仅两个文件。
- **变更（拆为两个可独立验收动作）**：① 核对 0001–0006 是否在 `docs/`、`progress-log.md`、`project-plan.md` 中被引用过（无 VCS 时只能查文档引用与工作区残留），记录「从未创建 / 曾存在并删除」的结论与依据；② 新增 `docs/adr/README.md`，写明编号策略、缺号原因、状态枚举（草案/已接受/已废弃）与索引表。
- **验收**：`docs/adr/README.md` 存在；0001–0008 每个号都有明确解释；索引与实际文件一一对应。
- **依赖与风险**：与 P1-7 联动（无历史可查时结论必须标注为「基于现存文档推断」）。

### P2-4 `width * 4u` 溢出（3 处）

`BND`/`CORR` · `P2` · **已关闭（2026-11-17）** · `GPU/RHI` · `0.2 刀`

> 完成记录见 §11.6：三处改 u64（`gpu.cpp` / `render_software.cpp` 比较、`maxwell_3d.cpp` 溢出拦截后赋值）；4 条用例（回绕拒绝、极值不误伤、正常回归、maxwell 构造路径）；九锚点逐位不变。

- **背景**：本轮实读确认三处 u32 乘法：`src/core/gpu/gpu.cpp:24`、`src/backend/render_software.cpp:98`、`src/core/gpu/maxwell_3d.cpp:357`。`width` 为 u32 且来自 guest 寄存器，`width=0x40000000` 时 `width*4u` 回绕为 0，几何校验被绕过；`maxwell_3d.cpp` 会把回绕值写进 `dst.pitch`。
- **影响范围**：不可信几何输入下的地址越界、错误表面描述；与 P1-6 同属「命令字段边界」类。
- **复现/触发条件**：`Gpu::set_render_target` 传 `width=0x40000000`、`pitch=0` → 当前返回 `Ok`（校验被绕过），后续按该表面写入时越界。
- **变更**：统一 `const u64 row_bytes = static_cast<u64>(width) * 4u;` 比较/赋值（注意 `dst.pitch` 仍是 u32，需先判断 `row_bytes <= UINT32_MAX` 否则 `InvalidArgument`）。
- **验收**：新增 `width = 0x40000000` 的 `set_render_target` 用例断言 `InvalidArgument`；另补 `maxwell_3d` 构造路径的溢出用例；九项锚点不变；`ctest` 5/5。
- **依赖与风险**：`render_vulkan.cpp` 的 Clear/Blit/Draw 已使用 u64 防护，本条改动后需复核两后端错误码一致（联动 P2-11）。

### P2-5 `isa.hpp` 非法模式字符改为编译期失败

`BND`/`GUARD` · `P2` · **已关闭（2026-11-17）** · `CPU/内核` · `0.2 刀`

> 完成记录见 §11.6：`default: throw`（同时去掉 `noexcept`，运行期抛异常而非 terminate）；**负向验证**——临时把 pattern 一个 `-` 改 `x` → dev 构建退出 1（诊断定位 `isa.hpp:93`），恢复后退出 0；C++23 降级路径一并验证（`cxx23-fallback` 构建 0 警告 + ctest 5/5）。

- **背景**：本轮实读 `src/shader/isa.hpp:81-82`，`make_opcode_entry` 的 `default: break;` 注释为「consteval 构建上下文中不出现；运行期防御性忽略」。指令表当前仅 9 条，按同一数据表扩到数百条时，一个拼写错误会**静默缩小 mask**（匹配范围变宽）→ 误译码且极难定位。
- **影响范围**：着色器 ISA 译码正确性；扩表（M-C / R1.3）时的静默错误。
- **复现/触发条件**：把 `kRawOpcodes` 某条 pattern 的一个字符改成 `x` → 当前仍能编译通过，只是该位不进 mask。
- **变更**：`default: throw "shader: invalid opcode pattern character";`（consteval 求值 → 编译期错误）。
- **验收**：**负向验证必须做**——临时改一个字符后 `cmake --build --preset dev` 必须失败，改回后 0 警告且 9 条 ISA 全绿；九项锚点不变。
- **依赖与风险**：`throw` 在 consteval 中的可用性依赖编译器（GCC 16.1 支持，C++23 降级路径需一并验证，联动 P1-9）。

### P2-6 重叠 blit 显式报错

`CORR`/`BND` · `P2` · **已关闭（2026-11-28）** · `GPU/RHI` · `0.5 刀`

- **背景**：`render_software.cpp::execute_blit_` 逐行逐像素从 src 读、向 dst 写；src/dst 若为同一显存的重叠区域，先写的像素会污染后续读取，静默产生非 memmove 语义的结果。
- **影响范围**：guest 构造自拷贝命令时的画面正确性；**两个后端都需处理**——`blit_sampler.cpp`（Vulkan 侧纯函数）是独立实现，若只改软件后端，双后端黄金立刻分叉。
- **复现/触发条件**：同一表面 `src_rect=(0,0)`、`dst_rect=(16,0)`、宽度足以相交，比较与「先完整拷贝再写」的期望值。
- **变更（二选一，建议 A）**：
  - **A（断言式，与项目风格一致）**：明确重叠判定口径 = 「两表面地址区间相交」（不止同 `addr`；含 pitch 行区间），命中返回 `Unsupported`；`execute_blit_` 与 `sample_blit_pixels` **同口径实现**，并加一条共享判定函数避免再次分叉。
  - **B**：按覆盖方向选择拷贝顺序（等价 memmove）；行为更宽容但用例更多。
- **验收**：重叠用例（A 断言 `Unsupported` 且双后端错误码一致；B 断言像素值等于正确方向拷贝）；九项锚点不变（现有场景均不重叠）；负向验证：非重叠但地址相邻必须仍成功。
- **依赖与风险**：与 P2-11（后端能力不对等）联动；改动涉及两处独立实现，须同步提交。

### P2-7 统一 GPU 轨迹 `tick` 语义

`ARCH`/`DOC` · `P2` · **已关闭（2026-11-28）** · `CPU/内核` · `0.5 刀`

- **背景（定性修正）**：本轮实读 `src/core/kernel/trace.hpp`：第 44 行 `std::uint64_t tick{0}; // 事件发生时的虚拟时钟`，第 64 行又写「Gpu（M3）：一次方法调用观测。tick 取 GPU 自身的事件序号（无内核时钟耦合）」；`gpu.cpp:37-38` 把 `event.tick = event_seq_`。即**实现是有意设计，但同一字段的文档自相矛盾**，且同一 sink 混合接收内核事件（虚拟时钟）与 GPU/Frame 事件（序号）时无从区分时间域。
- **影响范围**：轨迹可读性、`wrinkle_trace_diff` 的分叉定位、已归档 trace 的格式兼容。
- **复现/触发条件**：把 `TraceStore` 同时接到 kernel 与 gpu，输出行中 `tick=` 数值含义不唯一。
- **变更（建议 B，改动面小）**：
  - **A**：GPU 改用 `IScheduler` 虚拟时钟（需把时钟注入 `Gpu`，改动面大）。
  - **B**：`TraceEvent` 增加独立字段（如 `gpu_seq`），`trace_line` 对 Gpu/Frame 输出 `seq=`；`tick` 仅保留内核语义；同时**修正 trace.hpp 两处注释矛盾**。
- **验收**：轨迹格式自洽、注释与实现一致；回放/diff 测试全绿；明确 `wrinkle_trace_diff` 对新旧格式采取「一次切换、不做双格式」并留格式 v1→v2 说明。原稿称「`test_gpu.cpp` 的 35 行轨迹断言」**本轮未独立核实**（按字面量检索未命中），改动前须重新定位所有轨迹期望串，勿沿用该数字。
- **依赖与风险**：与 P2-13（格式变更兼容）强绑定，建议同一刀；格式变更属不可逆点（见 §7）。

### P2-8 明示 `submit` 的同步消费契约

`ARCH` · `P2` · **已关闭（2026-11-17）** · `GPU/RHI` · `0.2 刀`

> 完成记录见 §11.6：契约注释写入 `IRenderBackend::submit`（含 `pass_buffer_` 悬垂场景说明）；新增 **ADR 0009**（`docs/adr/0009-render-backend-submit-contract.md`）钉死「返回前必须拷贝」决策。诚实边界：注释无编译期强制力，M-A2 引入异步提交时评审必须显式核对。

- **背景**：本轮实读 `src/core/interface/subsystems.hpp:76` 的 `virtual Status submit(RenderPassView pass) noexcept = 0;` **无任何生命周期注释**；`gpu.cpp:231` 把跨帧复用的 `pass_buffer_.data()` 传入。隐含「submit 必须同步消费完」，异步后端若保存指针即悬垂。
- **影响范围**：后端契约；M-A2 引入异步提交/多队列时的内存安全。
- **复现/触发条件**：实现一个把 `pass.commands` 存起来延迟读取的后端 → 下一帧 `pass_buffer_` 被覆写后读到错误命令。
- **变更**：在 `IRenderBackend::submit` 补契约注释（原稿文本保留）：
  ```cpp
  /// 契约：commands 指向的存储仅在本次调用期间有效；实现必须同步消费完毕，
  /// 不得保存指针或延迟读取（异步后端需自行立即拷贝）。
  ```
- **验收**：注释落地；新增一条「异步后端必须拷贝」的 ADR-lite 记录；可选加一条编译期/运行期守护（如 `RenderPassView` 增加 `const` 说明）。
- **依赖与风险**：纯文档改动，零风险；但注释不具强制力，M-A2 实施时需 review 检查。

### P2-9 【新增】`draw_raster` 整面镜像 4 MiB/次的性能/内存边界与 Unsupported 路径无回归

`BND`/`PERF` · `P2` · `未开始` · `GPU/RHI` · `0.3 刀`

- **背景**：M-A3 的 `render_draw_pixels` 每次 Draw 都构造一个 `gpu::Memory`（4 MiB）并整面 `read`/`write` 镜像，再由局部 `SoftwareBackend` 计算像素。`depth_test.enable != 0` 时显式 `Unsupported`，但**该异常流程没有任何冒烟/集成用例**（`test_vulkan_backend.cpp` 有校验面，纯软件路径未覆盖）。
- **影响范围**：连续 Draw 帧的 CPU/内存开销；深度组合路径的行为契约；`app`/`backend` 覆盖率。
- **复现/触发条件**：连续执行 100 次 Draw 并观察耗时（本项目禁止在确定性路径读宿主时钟，可用 bench 桩或指令计数）；或向 `render_draw_pixels` 传 `depth_test.enable=1` 的命令看是否所有调用方都正确传播 `Unsupported`。
- **变更**：① 把镜像范围从「整面 4 MiB」优化为「本次命令引用到的区域」（dst + 顶点流 + 可选索引/shader/zeta），或缓存镜像对象复用；② 为 depth Unsupported 增加纯软件侧回归用例，并在 `r-line-backend-spec.md` §4 同步 v0 边界。
- **验收**：优化前后九项锚点不变、双后端 Draw 哈希不变；新增 depth Unsupported 用例；bench 指标不触发 20% WARN。
- **依赖与风险**：优化涉及"引用区域枚举"，与 P2-6 的重叠判定、P2-10 的地址边界同源；若优化收益不明显，可只做 ② 并在文档中记录 4 MiB/次为已知开销。

### P2-10 【新增】显存/镜像资源上限与区域权限仅记录不强制

`BND`/`DEP` · `P2` · `未开始` · `CPU/内核` · `0.5 刀`

- **背景**：`gpu::Memory` 固定 4 MiB；`parse_nro` 对镜像有 64 MiB 防御上限；G1.2 的 `KRegion` 记录 R/W/X 权限，但 progress-log 已诚实标注「运行期取指守卫需 IMemory 权限强制，属后续切片」。三者共同构成地址边界与隔离的**未闭环**部分。
- **影响范围**：大镜像装载、越界写、向无 X 权限区域取指仍可执行；进程隔离只有句柄域而没有内存强制。
- **复现/触发条件**：构造 `bss_size` 接近 64 MiB 的合成 NRO；或装载后把代码段权限改为只读再从该地址取指 → 当前不会故障。
- **变更**：① 统一三处上限为一张「资源上限表」并写进规格文档；② 评估在 `IMemory` 热路径加权限检查的成本（涉及 bench 基线，须评审）；③ 至少补齐「装载期拒绝超上限」「区域权限查询一致性」两组用例。
- **验收**：上限表可核对；超限输入返回明确错误码；权限语义在文档中被明确标注为「仅记录」而非「已强制」。
- **依赖与风险**：权限强制涉及热路径，可能触发 P1-2 的 20% 回归告警，需与 bench 基线联动评审；属 G1.2 遗留，非新缺陷。

### P2-11 【新增】后端能力不对等：软件后端支持 BlockLinear，Vulkan 仅 Pitch→Pitch

`BND`/`ARCH` · `P2` · `未开始` · `GPU/RHI` · `0.3 刀`

- **背景**：软件后端 `validate_surface_` 对 `BlockLinear` 走 `block_linear_size`/`swizzle`；Vulkan `validate_blit_surface` 与 `render_draw_pixels` 均要求 `Rgba8Unorm + Pitch`，否则 `Unsupported`。`gpu.cpp::set_render_target` 只拒绝 BlockLinear 的**帧目标**，源表面仍可为 BlockLinear（M3.1 冒烟的 composite 帧即含 BlockLinear 交织源）。
- **影响范围**：同一条命令流在两后端得到不同结果（一个成功、一个 Unsupported），"零契约分叉"承诺被削弱。
- **复现/触发条件**：把冒烟 composite 帧的后端切到 Vulkan → Blit 被拒；或构造 BlockLinear 源 + Pitch 目标的组合 pass。
- **变更**：① 在 `IRenderBackend` 契约或 `r-line-backend-spec.md` §3 明确「v0 能力矩阵」（哪些 kind/布局/格式被支持）；② 提供显式能力查询或降级选择（Vulkan 不支持时回退软件后端，而不是帧中途报错）；③ 补一条双后端能力矩阵测试，防止扩表时静默分叉。
- **验收**：能力矩阵文档与实现一致；不支持组合返回同一错误码且有测试；九项锚点不变。
- **依赖与风险**：与 M-A2（全布局 Blit）是同一能力链；本条只要求**显式化与一致性**，不要求实现 GPU 全布局。

### P2-12 【新增】`copy_and_writeback_` 失败/超时路径无状态复位

`EXC` · `P2` · `未开始` · `GPU/RHI` · `0.3 刀`

- **背景**：`render_vulkan.cpp::copy_and_writeback_` 在 `vkQueueSubmit` 失败或 `vkWaitForFences` 1 s 超时时直接返回错误，但 command pool 已录制命令、fence 已提交、staging 已写入；下一次调用只做 `vkResetCommandPool` 与 `vkResetFences`，**未定义提交失败后的清理顺序**，可能复用脏状态。
- **影响范围**：驱动瞬时错误后的后续帧；错误传播与可恢复性（规格 §3.3 要求「事务性/可重试」）。
- **复现/触发条件**：故障注入——把 `vkQueueSubmit` 包装为返回 `VK_ERROR_DEVICE_LOST`，或把 fence 超时调到极小值，随后再执行一条正常 Clear，检查帧哈希是否仍与软件后端一致。
- **变更**：抽出 `reset_submission_state_()`，在所有失败分支统一执行（fence 复位、pool 复位、必要时 device lost 处理），并明确 `Timeout` 后的后端是否继续可用（不可用则 `available()=false`）；补故障注入用例。
- **验收**：注入失败后再执行正常命令仍得到正确帧哈希；错误码为 `Internal`/`Timeout` 且不静默；`WRINKLE_VULKAN_DEVICE_TESTS=1` 全绿。
- **依赖与风险**：与 P1-10（驱动进程级崩溃）互补——本条处理**可返回错误**的驱动失败；故障注入需要可替换的函数指针表（当前 `VkFuncs` 已具备条件）。

### P2-13 【新增】`TraceEvent` 增字段/格式变更的兼容策略未定义

`EXC`/`DEP` · `P2` · **已关闭（2026-11-28）** · `CPU/内核` · `0.2 刀`

- **背景**：`TraceEvent` 是扁平 POD（A6 已文档化），`trace_line` 输出固定文本；P2-7 的 B 方案会给它加字段并改变 Gpu/Frame 行格式。已归档 trace 文件与 `wrinkle_trace_diff` 未定义跨格式行为。
- **影响范围**：轨迹回放/差分工具链、历史归档、Record/Replay 回归网。
- **复现/触发条件**：用旧版本录一份 trace，切到新版本执行 `wrinkle_trace_diff` 或 `TraceVerifier`。
- **变更**：明确一次切换策略（不做双格式），在 `trace.hpp` 增加格式版本标记或文件头；`wrinkle_trace_diff` 对格式不匹配给出明确错误而非静默错位；归档文件迁留说明。
- **验收**：格式不匹配有明确错误；回放测试全绿；§7 的「格式 v1→v2 说明」有落地文件。
- **依赖与风险**：与 P2-7 同一刀实施；A1（截断检测）与 A6（结构边界）的既有结论需重新确认仍成立。

### P2-14 【新增】门禁口径不一致 + 生成基线跨机器 diff + REUSE 对 `_deps` 未验证

`DEP`/`GUARD` · `P2` · `未开始` · `CI/工具链` · `0.3 刀`

- **背景**：① 本地 `python scripts/dev-check.py --with-vulkan` 覆盖四预设 + bench + 双合规，而 `ci.yml` 是 5 个构建 job + compliance（licenses/assets/REUSE），两者集合不一致；② `docs/coverage-baseline.md` 由脚本生成但含 compiler/gcov/cmake/python 版本与命令，跨机器更新会产生非功能性 diff；③ 启用 `vulkan` preset 后 `build/_deps/` 会拉取第三方头文件，CI 的 `REUSE lint` 是否因 `.gitignore` 正确忽略**未验证**。
- **影响范围**："CI 守得住"的可信度；生成基线在多协作者下的漂移；许可合规误报。
- **复现/触发条件**：对比 `dev-check.py` 与 `ci.yml` 的检查项；在另一台工具链版本的机器上跑 `--update-baseline` 看 diff；在启用 Vulkan 的 CI job 后查看 REUSE 输出。
- **变更**：① 出一张「本地门禁 ↔ CI 门禁」对照表，缺项由 P1-1/P1-2/P1-3/P1-4 补齐；② `coverage-baseline.md` 的环境段改为可选输出或单独文件，减少跨机器噪音；③ 在启用 Vulkan 的 job 上实跑 REUSE lint 并记录结果。
- **验收**：对照表无未解释缺项；基线在两台不同工具链上仅环境段不同（或环境段可关闭）；REUSE 结果有实测记录。
- **依赖与风险**：与 P1-1/P1-8/P1-9 联动；本条不新增依赖，只统一口径。

---

## 5. P3 — 健壮性打磨（有空再做）

| ID | 分类 | 位置（本轮实读确认） | 背景与复现条件 | 变更与验收 |
|---|---|---|---|---|
| P3-1a | `BND` | `aarch64_interpreter.cpp:19` `bits()` | `1u << (hi-lo+1)` 在 32 位字段时为 UB；当前 9 类指令未出现该宽度，属潜在 | 加 `if (n >= 32) return 0xFFFFFFFFu;` 或改 u64；新增 32 位移位边界用例；`ctest` 全绿、九项锚点不变 |
| P3-1b | `BND` | `aarch64_interpreter.cpp:34` `shift_value()` | `u64 shift_value(u64, unsigned type, unsigned amount)` 不区分 32/64 位变体；原稿称「32 位变体 `imm6 ∈ [32,63]` 当前做 64 位移位、架构语义应为 0」——**该语义需按调用点与公开 ABI 事实核对后再定性**，不得直接改 | 先做事实核对（调用点是否存在 w32 分流、imm6 取值来源），确认后再决定变更；保留原 ID 与 P3 级别；若确认为正确性错误则按 §0.0 升 P0/P1 |

**验证（共用）**：`cmake --build --preset dev; ctest --preset dev`；九项锚点不变；与 P0-1 同一刀按同一事实来源处理（不合并 ID）。

---

## 6. 统一验收命令（每一刀结束都要跑；与 §1 不重复）

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
cd d:/wrinkle-switch

# 主门禁（含 dev 配置/构建/ctest/冒烟/bench/合规）
python scripts/dev-check.py
# 可选：四预设 + vulkan preset 全链
python scripts/dev-check.py --with-vulkan

# C++23 降级路径
cmake --preset cxx23-fallback; cmake --build --preset cxx23-fallback; ctest --preset cxx23-fallback

# 覆盖率（阈值与规格 §5.1 统一为 84）
python scripts/coverage.py --min 84

# 九项锚点比对
.\build\dev\wrinkle_smoke.exe | Select-String "m3 "

# 真实 GPU 路径（仅本机/有设备环境；CI 保持 SKIP）
$env:WRINKLE_VULKAN_DEVICE_TESTS = "1"
.\build\vulkan\tests\wrinkle_tests.exe
```

**硬性纪律（2026-11-09 起恢复 VCS 口径）**

1. 每刀一条 `progress-log.md` 登记 + **一个独立 commit**（message 含条目 ID），条目 ID 写进登记标题；文件级快照（§1.4）为额外保险。本刀 P0-1 改动**未提交**（用户仅授权基线提交），保留在工作区供 `git diff` 审计。
2. **任一锚点变化都必须停下来解释**，不得直接 `--update-baseline` 掩盖。
3. 不得为了让测试通过而放宽断言或跳过失败分支；门禁脚本必须做负向验证（P1-3 / P1-4）。
4. 新增源文件后重跑 `coverage.py --update-baseline` 并提交 `docs/coverage-baseline.md`（自动生成，**禁止手改数字**）。
5. 本清单 §0.2 状态与 SSOT 文档每刀同步；brain 副本随 SSOT 一起更新。

---

## 7. 执行顺序与依赖（保留原第 1–7 刀编号，新增条目挂到对应阶段）

```text
第 0 刀  P1-7（VCS 基线）  ✅ 2026-11-09 完成（727096c）
         └─ 依赖：无；实测见 §11

第 1 刀  P0-1（MME UB）    ✅ 2026-11-09 完成（①②③ 达成；④ 待 CI UBSan）
         └─ 依赖：第 0 刀（回滚/审计可用）；实测见 §11

第 2 刀  P1-1 + P1-2 + P1-8   ✅ 2026-11-14 完成（ci.yml 两 job / CMake 离线守卫）
         └─ 依赖：P0-1 完成（已满足）；实测与负向验证见 §11.3
         └─ 诚实边界：CI 真实运行、vulkan preset 进矩阵仍未验证（P1-9 / M-B）

第 3 刀  P1-3 + P1-4   ✅ 2026-11-17 完成（P1-3 关闭；P1-4 落地待 CI 首跑）
         └─ 依赖：第 0 刀（VCS 已可用，改动文件改用 git diff，快照差集仅作兜底）
         └─ 实测与负向验证见 §11.4；诚实边界：clang 实查路径未实跑

第 4 刀  P1-6 + P1-9 + P1-10   ✅ 2026-11-17 完成（三项全关闭）
         └─ 依赖：P1-8 离线方案（组合矩阵已实际使用）；P1-6 在 M-A2 前闭合 ✓
         └─ 实测见 §11.5：zeta 双后端逐位一致（真实 GPU）、三组合全过、探测落地

用户并行 P1-5（许可复核）                      ← 不阻塞上述，但阻塞 R1.3

第 5 刀  P2-4 / P2-5 / P2-8   ✅ 2026-11-17 完成（三项全关闭）
         └─ 覆盖率 85.77%（--min 84）；负向验证见 §11.6（P2-5 注入后构建失败）

第 6 刀  P2-6 + P2-7 + P2-13   ✅ 2026-11-28 完成（三项全关闭）
         └─ W4 合并后 P2-6 只剩共享实现一处，两后端自动同口径
         └─ 格式 v1→v2 一次切换（docs/trace-format-v2.md）；九锚点不变

第 7 刀  P2-2 + P2-3   ✅ 2026-11-28 完成（纯文档；缺号结论基于现存文档推断）
         └─ 依赖：无

第 8 刀  P2-1   ✅ 2026-11-28 完成（最大重构，单独一刀）
         └─ main.cpp 975→14 行；ctest 5→6；九锚点逐位不变 + 负向验证 PASS

随时     P3-1a / P3-1b（须先完成事实核对）
```

**不可逆点提示**

- P2-7 / P2-13 会改变轨迹文本格式与 `TraceEvent` 布局 → 已归档 trace 无法与新版本直接 diff；切换前须记录「格式 v1 → v2」说明并让 `wrinkle_trace_diff` 给出明确不匹配错误。
- P2-1 会移动大量代码 → 必须在九项锚点全绿的前提下做，且不要与逻辑修改混在同一刀。
- P1-6 若采用「断言式 Unsupported」会改变 Vulkan 后端在绑定 zeta 时的对外行为 → 需同步 ADR 0008 §10 与规格 §4 的 v0 边界。

---

## 8. 完成定义（DoD）

| 项 | 判据 |
|---|---|
| 正确性 | `ctest --preset dev` 全绿；**九项锚点**逐位不变；无已知 UB；P1-6 双后端 zeta 行为一致或有显式一致的 Unsupported |
| 守门 | CI 含：5 构建 job + coverage(`--min 84`) + dev-check + compliance(licenses/assets/REUSE) + 架构门禁 + 格式检查；每个门禁都有负向验证记录 |
| 覆盖率 | `coverage.py --min 84` 通过，且**单文件** `macro_interpreter.hpp` ≥ 80%（当前 65.02%）；整体基线不回退 |
| 文档 | README 与当前代码一致（含 74 fixture、84.47%）；`docs/adr/README.md` 索引完整；`coverage-baseline.md` 为机器生成；SSOT 与副本一致 |
| 依赖合规 | `deps-license.csv` 无「待复核」项；依赖计数仍 ≤ 15（当前 1）；LICENSE 结论绑定固定 commit |
| 结构 | `main.cpp` ≤ 200 行；`tests/integration/` 存在并被 ctest 覆盖；后端能力矩阵已显式化 |
| 流程 | 无 VCS 下每刀有快照 + `progress-log` 登记；本清单 §0.2 状态与事实一致 |
| 异常/环境 | 驱动探测失败可降级软件后端；GPU 提交失败可恢复；`vulkan` 组合矩阵有实测记录（通过或明确阻塞） |

---

## 9. 明确不在本计划内（避免范围蔓延）

- M3 剩余任务 R1.3（SPIR-V 生成）、R1.4（异步编译与 cache）—— 依赖 P1-5 完成，属里程碑工作而非「遗留问题修复」；
- M3 余量 R2（NRO Loader + VI + 15 款 homebrew 验收）—— 属 M4 边界的新功能；
- M4（HLE/音频/输入）、M5（插件/RPC）；
- Vulkan 真实图形管线（VkImage / GPU 光栅化 / zeta 完整回传）—— 属 M-A2 里程碑；P1-6 只要求「行为一致或显式一致的拒绝」；
- `render_software.cpp` 的职责拆分 —— 显式判定为「过早优化」，等 M4 复杂度真正上来再评估；
- 初始化本地 git 仓库 / 接入远程 —— 属用户环境决策；P1-7 只提供无 VCS 下的可替代流程；
- 为新依赖做上游 LICENSE 的代填结论 —— 属用户动作（P1-5），软件侧不得虚构。

---

## 10. 分工与跟踪（本版新增，直接用于项目跟进）

**角色 → 条目映射**（角色待指派到具体人，本清单不指定姓名）

| 角色 | 主责条目 | 主要交付物 |
|---|---|---|
| `发布` | P1-7、§1.4、§6 纪律 | 快照机制、每刀登记模板、SSOT/副本同步流程 |
| `GPU/RHI` | P0-1、P1-6、P1-10、P2-1、P2-4、P2-6、P2-8、P2-9、P2-11、P2-12 | 源码改动 + 黄金用例 + 九项锚点比对记录 |
| `CI/工具链` | P1-1、P1-2、P1-3、P1-4、P1-8、P1-9、P2-14 | `ci.yml` job、`check-arch.py`、`check-format.py`、组合矩阵实测记录 |
| `CPU/内核` | P2-5、P2-7、P2-10、P2-13、P3-1a/1b | ISA 编译期校验、轨迹格式与兼容、资源上限表、事实核对记录 |
| `文档/合规` | P2-2、P2-3、P2-14（对照表部分） | README、ADR 索引、门禁对照表 |
| `用户` | P1-5 | 两份上游 LICENSE 原文、判定结论与日期、`deps-license.csv` 回填 |

**状态流转**：`未开始 → 进行中 → 已关闭`（或 `待外部输入` 等待用户）；合并重复项时用 `已并入 X` 保留 ID。每刀结束必须同时更新：① §0.2 状态列；② `docs/progress-log.md` 条目；③ 本文件头部的代码基线/覆盖率数字（若变化）。

**每刀最小交付物**：改动文件快照（前/后）、`dev-check.py` 输出、九项锚点比对、覆盖率数字、负向验证记录（若涉及门禁）、本清单状态更新。

**复核节奏**：每完成 3 刀重跑一次 §0.3 式的「行号/数字/证据」核对，防止清单自身漂移；行号一律以符号名为准。

---

## 11. 执行记录（2026-11-09：第 0 刀 / 第 1 刀）

> 本节是**执行证据**，不改动 §2–§5 的原有规格。触发指令：用户选择选项 A = 第 0 刀（核对 `.gitignore` → `git init` + 基线提交）→ 第 1 刀（P0-1）。

### 11.1 第 0 刀 · P1-7 基础（已关闭）

| 项 | 实测 |
|---|---|
| `.gitignore` 覆盖面 | `build/`、`out/`、`third_party/reference/`、`third_party/libs/`、`bench/baseline.json`、资产后缀、IDE/OS；`git check-ignore -v` 三项实测命中 |
| git 身份 | 已配置（`duwilliam082-max <duwilliam082@gmail.com>`）；**未修改任何 git 配置** |
| 待入库集合 | 135 文件 / 1,235,339 字节；`build/`、`reference/`、二进制/资产混入均为 **0** |
| 基线提交 | `727096c`（`chore: baseline before remediation (135 files, ctest 5/5, 9 regression anchors)`）；135 files changed / 23,564 insertions；提交后工作区干净 |
| 遗留 | CI 的 `actions/checkout` / REUSE lint、远程仓库与分支策略**未验证**；两条 LF→CRLF 提示为 Windows 行尾转换（无害，未改 `.gitattributes`） |

### 11.2 第 1 刀 · P0-1（已关闭；④ 转 CI 依赖）

| §2 验收判据 | 实测 |
|---|---|
| ① `ctest --preset dev` 5/5 | ✅ 5/5（四预设均全过） |
| ② 单文件 `macro_interpreter.hpp` ≥ 80% | ✅ **207/243 = 85.19%**（65.02% → 85.19%） |
| ③ 九项锚点逐位不变 | ✅ 双跑一致，`m3 macro value = 0x00000025` 保持 |
| ④ UBSan 无 `shift exponent` | ⚠️ **未验证**：本机 `WRINKLE_SUPPORTS_UBSAN` Failed，需 CI `asan`/`ubsan` job（依赖 P1-1/P1-2） |

**变更**（`git diff --stat` 相对 `727096c`）：`src/core/gpu/macro_interpreter.hpp`（+2 行掩码/含注释）、`tests/unit/test_gpu.cpp`（+195 行）、`docs/coverage-baseline.md`（生成物 ±6 行）= 3 文件、204 insertions / 5 deletions。

- 生产代码：两处 `shift = reg_(Opcode::src_a(raw)) & 31u`；
- 测试：C0(4) / C1(32) / C2(40) / C3(`0xFFFFFFFF`) × 两个变体 = 8 条黄金；为达标补 `test_macro_alu_operations`（SubBorrow/Xor/And/AndNot/Nand）、`test_macro_extract_insert`、`test_macro_read_operation`（含越界错误路径）；编码 helper 与 `Opcode` 抽取器 `static_assert` 互锁，硬编码黄金均由编译期表达式验证；
- 生成物：`docs/coverage-baseline.md` 由 `coverage.py --update-baseline` 自动更新，**未手改数字**。

**全量零失败证据**：`python scripts/dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**，退出 0；四预设 `dev` 5/5 / `cxx23-fallback` 5/5 / `coverage` 1/1 / `vulkan` 5/5（均 0 警告构建）；整体行覆盖 3497/4082 = **85.67%**（`--min 84` 通过）；CPU 门禁 15/15 类 / 74 fixture；`scan-assets` 0 findings / `check-licenses` 0 失败；改动文件 0 lint。

**诚实边界**：
1. 本机 x86 对 `shift ≥ 32` 原本就表现为"取低 5 位"，故**修复前后帧哈希相同**；新增用例的价值是钉死语义契约、提升单文件覆盖、让 CI UBSan 可检出 UB，**不是**用本机输出区分修复前后。UB 消除是代码级事实（`& 31u`），可静态核对。
2. 真实 MME 对 `shift ≥ 32` 是否为"结果置 0"**仍未核对**（§2 已标注）；若不同须另立 fixture 并更新契约。
3. ④ 未验证 ≠ 通过；P0-1 状态记为「已关闭（①②③；④ 转 CI 依赖）」。
4. P0-1 改动**未提交**（用户仅明确授权基线提交），保留在工作区供 `git diff` 审计；如需固化，建议 `git commit -am "fix(mme): mask guest-controlled shift (P0-1)"`。
5. 清单 §0.3 第 10 条的"无 VCS"结论已被第 0 刀解除，但**原文保留**以留存决策痕迹，现行流程以 §1.4 / §6 / §11 为准。

### 11.3 第 2 刀 · P1-1 / P1-2 / P1-8（2026-11-14，已关闭）

> 触发：用户「继续」。中断恢复后先核对磁盘状态，确认第 2 刀零改动落盘、仅上一刀 5 个文件在工作区，再动手。

**变更**

| 文件 | 内容 |
|---|---|
| `.github/workflows/ci.yml` | 新增 `coverage` job（`python scripts/coverage.py --min 84`，单步全流程，不重复 cmake/ctest）与 `acceptance` job（`python scripts/dev-check.py`）；两者 `timeout-minutes: 20`、setup-python 3.12、ninja |
| `CMakeLists.txt` | P1-8 离线覆盖守卫：仅当 `FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS` **非空**才视为离线；校验 `include/vulkan/vulkan_core.h` 存在，不完整即 `FATAL_ERROR`；否则打印「首次配置需联网」提示 |
| `CMakePresets.json` | `vulkan` displayName 明示「first configure needs network」 |
| `docs/adr/0008-vulkan-dependency.md` | 新增 §11 供应链与离线构建契约（固定 commit、LICENSE 绑定、离线用法、CI 超时、依赖计数仍为 1） |

**本机等价验收（CI 里的每条命令都实跑）**

| 判据 | 结果 |
|---|---|
| P1-1 正向 `coverage.py --min 84` 全流程 | ✅ 退出 0，`3497/4082 = 85.67%` |
| P1-1 负向 `--min 95` | ✅ 退出 1，`coverage 85.67% below threshold 95.00%` |
| P1-2 正向 `dev-check.py` | ✅ 退出 0，`ALL PASS (FAIL=0 WARN=0 SKIP=0)` |
| P1-2 负向（注入不可能硬预算 `1e-9`） | ✅ 退出 1，`[FAIL] bench.try_resolve_fast ... HAS FAILURES` |
| YAML 结构（PyYAML 解析） | ✅ jobs = `build-test / coverage / acceptance / compliance`，两条 run 命令正确 |
| P1-8 固定 commit | ✅ 缓存源码树 `git rev-parse HEAD` = `2cd90f9d20df57eac214c148f3aed885372ddcfe` |
| P1-8 离线三分支 | ✅ 非空且完整 → 退出 0 + `network fetch skipped`；非空且不完整 → 退出 1 + `points to an incomplete`；空值（默认）→ 退出 0 + 联网提示 |
| 全量 | ✅ `dev-check.py --with-vulkan` **ALL PASS**（退出 0）；四预设 ctest 全过；九锚点双跑一致；`scan-assets` 0 findings / `check-licenses` 0 失败；临时 build 目录全部清理 |

**过程中暴露并修复的真实回归（本刀引入）**：初版守卫用 `if(DEFINED FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS)`，而 FetchContent 会把该 cache 变量**预声明为空值**，导致常规 `cmake --preset vulkan` 被误判为离线覆盖而 `FATAL_ERROR`（`dev-check --with-vulkan` 一度 `HAS FAILURES`）。改为判非空后，三分支与全量验收恢复全绿。**未掩盖该失败**：先定位到 `build/vulkan/CMakeCache.txt` 的 `FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS:PATH=` 再修。另：负向验证用 `importlib` 导入脚本使被跟踪的 `scripts/__pycache__/*.pyc` 产生二进制 diff，已恢复到基线内容，本刀不留无关改动。

**诚实边界**
1. **CI 真实运行未验证**：本机只跑了 job 内的等价命令（含正负向）；GitHub Actions 的 runner、分支保护「必需检查」设置、Linux 上 `gcov`/GCC 版本与 JSON 字段、GitHub 网络可用性均**未实测**，属 P1-9 / M-B。P1-1/P1-2 状态因此标注「已关闭（本机正负向通过；CI 真实运行未验证）」，不写成全部完成。
2. `vulkan` preset **仍未进 CI matrix**（P1-9）；本刀 job 默认零外部依赖。
3. P1-5 两项上游 LICENSE 复核仍是用户动作，未虚构结论；ADR §11 已要求将来结论绑定各自固定 commit。
4. **新发现（本刀未擅自处理）**：基线提交 `727096c` 误把 `scripts/__pycache__/dev-check.cpython-314.pyc` 纳入版本控制，且 `.gitignore` 未排除 `__pycache__/`。本刀已将该文件恢复基线内容以避免无关 diff；建议后续单独处理（`git rm --cached` + `.gitignore` 规则），不在此扩大范围。
5. 第 2 刀改动与第 1 刀一样**未提交**，全部保留在工作区供 `git diff` 审计。

### 11.4 第 3 刀 · P1-3 / P1-4（2026-11-17）

> 触发：用户「继续」。跨 3 天，先核对磁盘：git 仍仅基线 `727096c`、9 个改动文件未提交、四预设 ctest 全绿、**本机无任何 clang-format/clang-tidy 来源**（MSYS2/VS 自带/pip/LLVM 独立安装均无），据此定 P1-4 的诚实分层。

**变更**

| 文件 | 内容 |
|---|---|
| `scripts/check-arch.py` | P1-3 门禁：4 条 include 规则（kernel→cpu、gpu→kernel、shader、core→backend）+ CMakeLists 禁引 `third_party/reference`；白名单精确到 文件×include（`thread.hpp→core/cpu/registers.hpp`、`gpu.hpp→core/kernel/trace.hpp`）；违规输出 `文件:行号 + 规则`，退出码 1 |
| `.clang-format` | P1-4a 配置（LLVM / 4 空格 / 100 列 / Inline / PointerLeft），注释明示**禁止全仓 reformat** |
| `.clang-tidy` | P1-4b 最小集配置（`-*, bugprone-*, modernize-use-nullptr, performance-*`），依赖 base preset 的 `CMAKE_EXPORT_COMPILE_COMMANDS=ON`（已核实）；注释明示**未实测运行** |
| `scripts/check-format.py` | P1-4a 门禁：改动文件 = `git diff --name-only <base>` + 未跟踪 `.cpp/.hpp`（git 不可用或 base 无效时 WARN 降级）；`clang-format --dry-run -Werror --style=file` 逐文件；工具缺失默认 `[SKIP]` 退出 0、`--require-tool`（CI）FAIL 退出 1，不静默 |
| `.github/workflows/ci.yml` | compliance job 新增 3 step：Architecture gate / `pip install clang-format==18.1.8`（固定版本） / clang-format gate（`--require-tool --base ${{ pr base.sha \|\| before \|\| HEAD }}`） |

**本机实测（能验证的全部验证）**

| 判据 | 结果 |
|---|---|
| P1-3 正向 | ✅ 退出 0（`check-arch: 0 finding(s)`，两处白名单例外正确放行） |
| P1-3 **负向**（清单硬要求） | ✅ 临时注入 `#include "backend/render_software.hpp"` → **退出 1**，定位 `src/core/gpu/gpu.cpp:4` 且两条规则同时命中（gpu→backend 与 core→backend 双保险）；自动恢复后再跑退出 0，`git diff --stat` 确认无损 |
| P1-4 工具缺失降级 | ✅ 默认 `[SKIP]` 退出 0 + 安装指引；`--require-tool` FAIL 退出 1 |
| P1-4 文件收集 | ✅ `changed_files("HEAD")` 精确列出工作区两个改动源文件（`macro_interpreter.hpp`、`test_gpu.cpp`），未跟踪非源码被过滤 |
| YAML | ✅ compliance steps 含 4 个新环节 |
| 全量 | ✅ `dev-check.py --with-vulkan` ALL PASS（退出 0）；四预设全过；覆盖率 85.67%（`--min 84`）；九锚点双跑一致；`scan-assets` 0 findings / `check-licenses` 0 失败；新脚本 0 lint |

**诚实边界**
1. **clang-format 实际格式检查路径未实跑**：本机无 clang 工具（四种来源均探测过），CI 会先 `pip install clang-format==18.1.8`，但 CI 真实运行仍未验证——「负向验证（插入不合规缩进 → 退出 1）」只能在 CI 首跑后闭合，P1-4 因此记**进行中**，不写成已关闭。
2. P1-4b 的 `.clang-tidy` **只固化配置、未运行**（本机无工具，CI 未接 step）——启用运行属后续刀。
3. CI 上 `--base` 用 PR base sha → push before → HEAD 降级链；新分支首推的 before 为全零 sha 时 `git diff` 失败，脚本 WARN 并用 status 兜底（已实现，真实行为待 CI 观察）。
4. 负向注入验证通过临时脚本自动恢复（`git diff --stat src/core/gpu/gpu.cpp` 为空），临时脚本已删除；验证期间以 `PYTHONDONTWRITEBYTECODE=1` 防 `.pyc` 再次污染（上刀教训）。
5. 第 3 刀改动（9 修改 + 4 新增）**未提交**，保留在工作区供审计。

### 11.5 第 4 刀 · P1-6 / P1-9 / P1-10（2026-11-17，三项已关闭）

> 触发：用户「继续」。同会话第 3 刀后直接推进；git 状态与四预设基线沿用当次核对。

**P1-6 · Vulkan zeta 清除（方案 ①，真实 GPU 逐位一致）**

- 实现：`render_vulkan.cpp` 新增 `clear_depth_`（Z32F **紧凑**表面：几何/溢出校验 → `check_range` → GPU fill `bit_cast<u32>(depth_clear)` → 一次回写）；抽出 `fill_and_wait_` 供颜色与 zeta 共用（与 `copy_and_writeback_` 统一 Blit/Draw 同理，避免录制逻辑漂移）。
- **执行顺序对齐（非原子事务）**：执行顺序改为与软件后端同序——**先 zeta 后颜色**；zeta 校验/执行失败时颜色不清（错误路径副作用一致，`test_vulkan_clear_zeta_validation` 断言两后端显存均保持底噪）。若颜色阶段失败，zeta 已写入，两后端处于相同的部分写入状态（审计 P2-5）。
- 验证：opt-in 真实设备测试 `[PASS] vulkan clear+zeta vs software: zeta hash=0xDFCB3795C607C825`——**颜色 + zeta 双表面逐位一致**；校验面（width=0 → 双后端同 `InvalidArgument`；addr 越界 → 同 `OutOfRange`）。真实 GPU Draw/Blit/Clear 序列用例全部保持。

**P1-9 · 组合矩阵 + CI 分层**

- 本机实测（经 P1-8 离线覆盖复用固定 commit 源码，免网络）：

| 组合 | configure | build | 单测 |
|---|---|---|---|
| `vulkan × cxx23` | ✅ 0 | ✅ 0 警告 | ✅ 1/1 |
| `vulkan × coverage` | ✅ 0 | ✅ 0 警告 | ✅ 1/1 |
| `vulkan × asan` | ✅ 0 | ✅ 0 警告 | ✅ 1/1（**asan 插桩本机 WARN 跳过**——`WRINKLE_SUPPORTS_ASAN` Failed，仅 CI 真实） |

- CI：新增 `vulkan-compile` job（`timeout-minutes: 20`，configure → build → ctest；设备测试 opt-in，CI 无 GPU 时 SKIP 且注释明示"SKIP 不计为通过真实 GPU 路径"）。组合目录实测后已清理。

**P1-10 · initialize 前置健康探测**

- 实现：`initialize()` 在 `open_loader` 前调用 `probe_vulkan_devices()`（零依赖、与 CLI 同源）；`loader_error` 非空或 0 设备 → 直接返回 `Unsupported`（不进半初始化）；探测失败分支的判据（`loader_error` → `devices` 空）在 `test_vulkan_probe.cpp` 已有契约测试。
- **诚实边界（不夸大）**：探测**防不住 `vkCreateDevice` 内部的驱动级崩溃**（如 2026-11-08 的 `0xC00000FD`——进程级，无法用返回值表达）；已在代码注释与本条目文档化，进程隔离/看门狗属后续评估。代价：一次额外 instance 创建（本机 <100ms）。正向验证：所有设备用例的 `initialize()` 均经探测路径成功。

**全量零失败**：`dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设全过；覆盖率 85.67%（`--min 84`）；九锚点双跑一致；`check-arch` 0 findings；双合规 0 findings / 0 失败；改动文件 0 lint；YAML jobs = `build-test / coverage / acceptance / vulkan-compile / compliance`。

**变更**（相对基线累计）：`render_vulkan.cpp`（zeta + 探测 + 抽 helper）、`render_vulkan.hpp`（v0 契约注释）、`CMakeLists.txt`（render_vk 链接 probe）、`ci.yml`（vulkan-compile job）、`test_vulkan_backend.cpp`（+2 用例）。

**诚实边界**
1. CI 真实运行仍**未验证**（三个新 job 均未在 GitHub 上跑过）；`vulkan × asan` 的插桩路径仅 CI 可测。
2. P1-10 的探测失败路径**无法在本机模拟**（loader 正常），其正确性依赖 probe 契约测试 + 代码级核对；不声称已实测降级。
3. `vulkan-compile` job 需 CI 联网拉取固定 commit（或日后改用离线覆盖）；新分支首推的 `--base` 边界沿用第 3 刀的 WARN 兜底。
4. 本刀改动未提交，累计在工作区供审计；`draw_raster` 的 `depth_test` Unsupported（P2-9 关联）仍属 M-A2 统一回传范围。

### 11.6 第 5 刀 · P2-4 / P2-5 / P2-8（2026-11-17，三项已关闭）

> 触发：用户「继续」。git 状态与四预设基线沿用第 4 刀验收结果（同会话）。

**P2-4 · `width * 4u` 三处 u64 化**

| 位置 | 修复 |
|---|---|
| `gpu.cpp` `set_render_target` | `const u64 row_bytes = static_cast<u64>(desc.width) * 4u;` 后与 `pitch` 比较（u32 提升比较，无窄化） |
| `render_software.cpp` `validate_surface_` | `surface.pitch < static_cast<u64>(surface.width) * 4u`（同根因） |
| `maxwell_3d.cpp` `submit_draw` | 组装前拦截 `static_cast<u64>(width) * 4u > 0xFFFFFFFFull` → `InvalidArgument`；通过后 `pitch = static_cast<u32>(...)` 赋值 |

**用例（`test_render_target_geometry_overflow`，4 条）**：① `width=0x40000000/pitch=0` → `InvalidArgument`（修复前回绕为 0 绕过校验——**区分性成立**）；② 极值 `width=0x3FFFFFFF/pitch=0xFFFFFFFC` 几何过、由范围校验拦 `OutOfRange`（证明 u64 比较不误伤）；③ 正常几何回归成功；④ maxwell 寄存器路径写 `width=0x40000000` 后 trigger → `InvalidArgument`（组装校验先于顶点读取，无需顶点数据）。

**P2-5 · `isa.hpp` 非法模式字符编译期失败**

`make_opcode_entry` 的 `default:` 从静默 `break` 改为 `throw "shader: invalid opcode pattern character"`，同时**去掉 `noexcept`**（运行期被调用时抛异常而非 terminate；实际仅被 consteval `build_opcode_table` 调用）。

- **负向验证（清单硬要求，实测）**：临时把第一条 pattern `"111000110000----"` 的最后一个 `-` 改为 `x` → `cmake --build --preset dev` **退出 1**，诊断 `isa.hpp:93: error: 'std::terminate' called after throwing an exception ... "shader: invalid opcode pattern character"`（consteval 求值中的 throw 即编译期错误）；恢复后构建退出 0。注入/恢复经脚本原子完成，`git status` 确认无残留。
- **C++23 降级路径一并验证**（规格风险项）：`cxx23-fallback` 构建 0 警告 + ctest 5/5。

**P2-8 · `submit` 同步消费契约**

- `IRenderBackend::submit` 补契约注释（`pass.commands` 仅本次调用有效、必须同步消费、异步后端返回前拷贝；点名 `gpu.cpp` 的跨帧 `pass_buffer_` 悬垂场景）。
- 新增 **ADR 0009**（`docs/adr/0009-render-backend-submit-contract.md`）：背景/决策/后果 + 两个现有后端合规性说明。
- 诚实边界：注释无编译期强制力，M-A2 引入异步提交时评审须显式核对（已在 ADR 与状态行登记）。

**全量零失败**：覆盖率 **3502/4083 = 85.77%**（`--min 84` 通过，分母 +1 为 isa.hpp 的 throw 行）；`dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设全过（dev 5/5 / cxx23 5/5 / coverage 1/1 / vulkan 5/5，全 0 警告）；九锚点逐位不变（`m3 first frame 0x61D05E6725BD8325`、`m3 macro value 0x00000025` 保持）且双跑一致；`check-arch` 0 findings；双合规 0 findings / 0 失败；改动文件 0 lint。

**诚实边界**：P2-4 与 P1-6 同属「命令字段边界」类，`render_vulkan.cpp` 侧的 Clear/Blit/Draw 既有校验已用 u64（第 4 刀实读确认），两后端错误码一致性属 P2-11 联动范围（未做）；本刀改动未提交，累计工作区供审计。

### 11.7 审计发现 P1-1 修复（2026-11-17，用户指令「修复 P1-1」）

> 审计范围：git 基线 `727096c` 后全部改动 + 基线生成的纯函数模块；完整报告见 `docs/code-audit-2026-11-17.md`。审计发现 1 项 P1、5 项 P2、5 项 P3，用户明确要求先修 P1-1（其余保持原状态）。

- **缺陷**：`scripts/check-format.py` 在 `--require-tool`（CI）下 `git diff` 失败仅 WARN，随后因无改动文件而 `[SKIP]` 退出 0；配合 `actions/checkout@v4` 默认 `fetch-depth: 1`，PR base sha 不在本地 → **clang-format 门禁在 PR 上完全空转**（P1-4 验收判据失效）。
- **修复**：① `changed_files(base, root, require_base=False)` — CI 模式 diff 失败抛 `RuntimeError`，`main()` 捕获后 `FAIL` 退出 1（本地默认仍 WARN + status 兜底）；② compliance checkout 加 `fetch-depth: 0`；③ `--base` 末级 fallback 由 `'HEAD'`（永远空 diff）改为 `'HEAD^'`。
- **本机验证（函数级 + CLI 级）**：无效 base → `RuntimeError` / CLI 退出 1（`FAIL ... 不允许静默跳过`）；有效 base → 10 个改动文件（不再空转）；工具缺失的原有两条路径（`--require-tool` → 1、默认 → SKIP/0）保持不变；PyYAML 解析 `fetch-depth: 0` 与 `HEAD^` 表达式正确。临时验证文件已清理。
- **修复后全量**：`dev-check.py --with-vulkan` → ALL PASS (FAIL=0 WARN=0 SKIP=0)；四预设全过；`check-arch` 0 findings；双合规 0 findings / 0 失败。
- **剩余边界**：GitHub Actions 真实 PR 行为仍未实跑（本机只验证函数/CLI 与 YAML 结构）；审计的 P2-1~P2-5、P3-1~P3-5 未改动，其中 P2-2 对应清单 P2-9、P2-5 为文档表述修正，均待后续刀。

### 11.8 W1 后端能力不对称修复（2026-11-17，用户指令）

> W1 = 用户自定义警告级第 1 项：Clear/Blit 路径上软件后端支持 BlockLinear、Vulkan v0 拒绝，同一命令流行为不一致（能力集合差异，非采样数值差异——后者是 W4 / 审计 P2-4）。

- **采用方向 1（能力协商，最小）**：`IRenderBackend` 新增纯虚 `supports(rhi::Layout)`；`Gpu::bind_backend` 校验至少支持 Pitch（帧目标恒为 Pitch）；`Gpu::tick` 组帧后、调用 `submit` 之前遍历每条命令的 `dst` /（Blit）`src` Layout，不支持即 `Unsupported` 早失败。
- **能力矩阵固定**：Software Pitch✓/BlockLinear✓；Vulkan v0 Pitch✓/BlockLinear✗；NullRenderBackend 测试替身全✓。Vulkan 后端自身 Layout 拒绝保留为第二道防线。
- **契约与约束**：`supports` 只表达能力集合（不是「接受后静默降级」），数值等价仍由黄金用例保证；新增 Layout 取值时 pure virtual 强迫所有实现显式更新，能力矩阵由单测固定——防同类边界泄漏复发的主要机制。
- **保持功能不变**：软件后端同命令流仍成功；四预设、opt-in 设备测试、九锚点、zeta 黄金 `0xDFCB3795C607C825` 全部保持。
- **诚实边界**：这是协商早失败而非补齐 Vulkan 的 BlockLinear 执行能力；真正等价需要 M-A2 的 VkImage 布局路径。决策见 ADR 0008 §12。

### 11.9 S1/S2/W2–W5 批量处理（2026-11-28，用户指令）

| 项 | 状态 | 结果 |
|---|---|---|
| **S1 未提交** | ✅ 已关闭 | 提交 `6476bcd`（19 modified + 6 untracked = 25 文件，1566 insertions，含新增文件；工作区干净）。用户看到的 1102 是不含 untracked 的 diff 统计 |
| **S2 CI 端到端负向验证** | ✅ **已完成（2026-11-29）** | 用户提供 GitHub remote（`duwilliam082-max/wrinkle-switch`）并推送后开 PR #1（分支 `verify/format-gate`，故意追加一条违反 clang-format 的声明）：`license + asset gates` job 真实失败，CI 日志 `FAIL src/app/main.cpp 不符合 .clang-format` + `check-format: 1 个文件不合规`，退出码 1——证明格式门禁在 PR 上真实生效，非本机模拟。PR 已关闭、临时分支已删除；后续修复（asan/tsan bench 预算、windows-msvc preset、REUSE v6）均由真实 Actions 9/9 全绿验证 |
| **W2 Draw 8 MiB 分配** | ✅ 已关闭 | `draw_raster.cpp` 去掉两处整面分配，改为按命令引用区域（目标面/顶点/索引/着色器）紧凑镜像 + 地址重映射；索引绘制先读索引缓冲求最大顶点号避免按 2^32 上界镜像；`draw_raster indexed quad: mirror covers index buffer` 用例通过 |
| **W3 probe 错误透传** | ✅ 已关闭 | `render_vulkan.cpp::initialize` 的 probe 失败分支由笼统 `fail("crashed host allocation")` 改为 `std::unexpected(probed.error())`，原始错误码与消息向上传递（`Error.message` 静态字面量安全） |
| **W4 blit 双实现** | ✅ 已关闭 | `blit_sampler::surface_pixel_addr` 成为唯一寻址实现（Pitch/BlockLinear 双布局）；`SoftwareBackend::execute_blit_` 改调 `sample_blit_pixels`，只保留写回；软件后端 `pixel_addr_` 亦调公共函数；CMake 单向链接。测试契约相应更新（BlockLinear 从 Unsupported 改为成功 + 未知 Layout Unsupported） |
| **W5 许可复核** | ✅ **主体完成（12/15 定案，3 项合理保留）** | R1.3 两前置（SPIRV-Headers MIT / sirit BSD-3-Clause）早前闭合。2026-11-29 从 `third_party/reference/eden/cpmfile.json` 提取精确 repo/commit，并逐项抓取上游 LICENSE 原文核实：libadrenotools=BSD-2-Clause @8ba23b42d7、linkernsbypass=BSD-2-Clause @aa3975893d、lagoon=MIT @1.0.0（三项旧'来源不足'均补全）；**zbic=GNU GPL v2 @11b08f27——已逐字核对，判定禁止引入**（与 MIT/Apache 冲突，已有 MIT 的 bc_decoder 替代）。保留 3 项：tzdb_to_nx 上游 404（无法核实）、nx_tzdb externals 无 URL、Lua/Python 尚未选定实现——均属'未引入且来源不足'，不虚构结论。`check-licenses.py` 0 failure |

**全量零失败**：`dev-check --with-vulkan` ALL PASS；四预设全过；九锚点不变；`check-arch` 0 findings；合规 WARN 11→10 / 0 FAIL。所有改动在 S1 提交之后产生，另行提交。

### 11.10 第 6 刀 · P2-6 / P2-7 / P2-13（2026-11-28，三项已关闭）

> 触发：用户「不提供额外信息，继续推进」——S2/W5 剩余项依赖外部输入，按 §7 顺序推进第 6 刀。

- **P2-6 重叠 blit**：方案 A（断言式）。W4 合并后采样只有 `sample_blit_pixels` 一份实现，故只需在其中加共享判定 `blit_surfaces_overlap`（Pitch/BlockLinear 均按实际占用区间算相交），返回 `Unsupported`；软件后端经 `execute_blit_` 自动同口径。用例：同表面 / 部分相交 → `Unsupported`；地址相邻不重叠 → 成功（负向验证）。
- **P2-7 tick 语义**：方案 B。`TraceEvent` 新增 `gpu_seq`；`tick` 注释改为「仅内核虚拟时钟」，`gpu.cpp::emit_` 改写 `gpu_seq`；Gpu/Frame 行输出 `seq=`，内核 S/I/W/T/P 行不变。
- **P2-13 格式兼容**：`kTraceFormatHeader` 由 `trace.hpp` 单一导出（v2）；保存端共用写头；`load_trace_lines` 对版本头不匹配或缺失返回 `InvalidArgument`，diff 透传——一次切换、不做双格式。落地文件 `docs/trace-format-v2.md`（含 v1 归档转换口径与迁留说明）。
- **测试**：`test_trace_format_v2` 断言 G/F 行 `seq=`、内核行 `tick`、v2 往返无损、v1 头与无头均明确报错；`test_blit_sampler` 新增重叠三用例。
- **过程修正**：构建曾因 `TraceRecorder` 残留旧 `kTraceHeader` 失败（`trace.cpp:131`），定位后改为 `write_trace_header`；修复前显示的「all suites OK」是旧二进制结果、不作数，重建后复验才通过。
- **全量**：dev/vulkan 构建 0 警告；四预设、opt-in 设备测试全过；九锚点不变；`check-arch` 0 findings；合规 0 FAIL。

### 11.11 第 7 刀 · P2-2 / P2-3（2026-11-28，纯文档）

- **P2-2 README**：保留 2026-10-22 历史段并标注「当时数据」，新增「当前已验证状态（2026-11-28）」——M2.5 轨迹格式 v2、M3 三命令/Vulkan opt-in、Loader 三件、覆盖率 85.75%（3514/4098）与 fixture 74 条；四预设 + 一键验收 + 门禁命令可复制。**数字注明权威来源为生成物**（`coverage-baseline.md` / `cpu-coverage.md` / 本清单 §11），避免硬编码漂移；四关键词实测均命中。
- **P2-3 ADR 索引**：新增 `docs/adr/README.md` —— 编号策略（四位顺序、不复用、状态枚举草案/已接受/已废弃）、0001–0009 每号解释、可复现核对命令。缺号结论：唯一引用 `project-plan.md:377`「M0 架构定稿（ADR 0001~0005）」，0006 零引用，git 历史仅到基线 `727096c` → **推断 0001–0005 规划过但未归档、0006 编号跳过**；**不补写正文**（不把推断冒充历史决策）。
- **验证**：四关键词命中、fixture 数字 74、索引 9 行；`dev-check --with-vulkan` ALL PASS；合规 0 FAIL。

### 11.12 第 8 刀 · P2-1（2026-11-28，全部刀次完成）

- **抽取**：`src/app/main.cpp` **975 → 14 行**（薄驱动：调用场景 → 结果 → 摘要打印）；场景实现原样搬到 `src/app/smoke_scenarios.cpp`，导出 `SmokeResult` + `run_all_scenarios()` + `print_smoke_summary()`（`include/app/smoke_scenarios.hpp`）。59 处 `return 1` 统一改为 `std::unexpected(...)`；摘要打印格式逐字不变。
- **构建接线**：场景独立为静态库 `wrinkle_smoke_scenarios`，app 与集成测试共用同一份场景代码（避免"测试测的不是 app 跑的"）。
- **集成测试**：新增 `tests/integration/test_smoke_scenarios.cpp`，`check.hpp` 断言九项黄金哈希 + sum=55 + backend + trace 记录；`add_test(NAME wrinkle_integration_tests)` —— **ctest 5 → 6**（dev/vulkan 6/6）。
- **负向验证**：临时把首帧黄金值末位改 1 → 重新构建后 `ctest -R wrinkle_integration_tests` 退出 8（**必须失败**）；恢复后退出 0。过程中首次脚本因 PATH 问题在恢复前崩溃、污染了断言文件——立即发现并恢复，改用 `try/finally` 重做（诚实记录）。
- **锚点**：重构后与旧二进制输出逐位一致（九项全部），双跑一致；覆盖率 3602/4201 = 85.74%。
- **验收对照**：main ≤200 ✅（14）；每个抽出场景至少一条断言 ✅（九哈希 + sum + backend + trace）；ctest 5→6 ✅；负向验证 ✅；锚点不变 ✅。
- **外部项闭环**：S2 已由真实 PR #1 负向验证闭合（CI 日志为证）；W5 七项中 4 项已定案（含 zbic GPL-2.0 禁止引入），3 项因上游不可达/未选定合理保留待复核。清单 §7 八刀全部完成，无剩余外部输入依赖。
