# Wrinkle26 · 本次对话生成代码的系统性审计（2026-11-17）

> 审计范围：git 基线 `727096c` 之后的全部改动（17 修改 / 5 新增，886 insertions / 77 deletions）
> + 基线中由本次对话生成的核心模块（`blit_sampler.*`、`draw_raster.*` 及其测试）。
> 审计方式：逐文件读取实际 diff 与源码、对照清单 §0.0 判据、核对测试结果与已登记证据；
> 不以记忆或“构建通过”代替行为验证。
> 结论口径：**P1 = 可导致验收判据失效或静默数据损坏；P2 = 健壮性/性能/可维护性的实质隐患；P3 = 可读性、冗余或局部风格问题。**

---

## 1. 按严重程度排序的问题清单

### P1-1 【高】CI clang-format 门禁在 shallow clone 下可空转（门禁等于不存在）

- **定位**：`scripts/check-format.py:changed_files`（`git diff` 失败仅打印 WARN 不返回失败） + `.github/workflows/ci.yml` compliance job 的 `actions/checkout@v4`（默认 `fetch-depth: 1`）。
- **证据**：CI 用 `--base "${{ github.event.pull_request.base.sha || github.event.before || 'HEAD' }}"`。PR 的 base sha 对象在 depth=1 的 shallow clone 中通常不存在 → `git diff` 退出非 0 → 脚本打印 `[WARN] git diff ... 失败` 后继续执行 → CI 干净工作区无未跟踪源码 → `files` 为空 → `[SKIP] 无改动的 .cpp/.hpp 文件` → **退出 0**。
- **影响**：PR 上格式不合规的代码可通过全部 CI；清单 P1-4 的验收判据「CI 加入该 step 后 PR 上格式问题失败」不成立。本机只验证了「工具缺失 → `--require-tool` FAIL」与「文件收集逻辑」，未覆盖此路径——属于**本机验证盲区**。
- **需修正**：① CI checkout 加 `fetch-depth: 0`（或 `2` 并改用 `HEAD^`）；② `--require-tool` 模式下 `git diff` 失败必须返回 1（不允许门禁静默降级为 SKIP）；③ 增加一条 CI 负向验证：故意提交不合规缩进，确认 job 红。

### P2-1 【中】`clear_depth_` 的溢出乘法先于校验执行

- **定位**：`src/backend/render_vulkan.cpp` `clear_depth_` 开头：`const u64 depth_bytes = width*height*4;` 位于 `if (width > kMaxU64/4/height)` **之前**。
- **证据**：u32×u32×4 最大约 2^66，超过 u64；后续条件用原始 width/height 能正确拦截，且拦截后不使用 `depth_bytes`，故**当前无行为错误**。但这是唯一一处「先算后校验」，与同文件 Clear/Blit/Draw 的防护风格不一致。
- **影响**：健壮性隐患——未来若在校验前插入日志、断言或提前使用 `depth_bytes` 的代码，会读到回绕值；`depth_bytes > size_t::max` 在 64 位宿主恒 false，属于冗余判断。
- **建议**：先校验 `width > kMaxU64/4/height`，再计算 `depth_bytes`；32 位宿主的大小限制用 `if constexpr (sizeof(size_t) < sizeof(u64))` 表达，消除恒假比较。

### P2-2 【中】`draw_raster` 每次 Draw 分配约 8 MiB 临时内存

- **定位**：`src/backend/draw_raster.cpp` `render_draw_pixels`：`gpu::Memory scratch{source.size()}`（4 MiB）+ `std::vector<std::byte> mirror(source.size())`（4 MiB）+ `pixels`，每次调用重新分配。
- **证据**：`gpu::Memory::kDefaultSize = 4ULL<<20`；函数对每次 Draw 执行整面 read+write 镜像。
- **影响**：连续绘制/多帧场景产生显著堆分配与复制开销；`dev-check.py` 的 bench 预算不覆盖 Draw 路径，因此门禁无法发现该退化。清单已登记为 P2-9（未开始），本次审计确认为**仍未处置的实质性能风险**。
- **建议**：按命令引用区域（dst + 顶点流 + 可选索引/着色器/zeta）做局部镜像，或缓存 scratch 复用；同时给 Draw 路径增加 bench 指标。

### P2-3 【中】probe 前置健康探测丢失原始错误、且重复初始化 loader

- **定位**：`src/backend/render_vulkan.cpp::initialize` 前置 `probe_vulkan_devices()`；失败分支统一 `fail("vulkan: device probe crashed host allocation")`。
- **证据**：probe 返回 `Result<VulkanProbeReport>`，其原始错误码（如 OutOfMemory）未透传；probe 内部完成一次 instance 创建+销毁，正式路径 `open_loader` + `vkCreateInstance` 再做一次。
- **影响**：诊断信息贫化；每次 initialize 多一次 loader 加载与 instance 生命周期（本机 <100ms，已登记）。
- **建议**：透传 probe 的错误码/消息到 `fail`；若开销敏感，合并 probe 与正式路径的 instance（需处理 `VK_NO_PROTOTYPES` 函数表复用）。

### P2-4 【中】Blit 采样存在两份独立实现，靠黄金测试而非单一事实来源约束

- **定位**：`src/backend/blit_sampler.cpp` 与 `src/backend/render_software.cpp::execute_blit_`。
- **证据**：两者按同一 32.32 最近邻契约分别实现；`draw_raster` 则采用「复用同一个 SoftwareBackend」的零分叉设计，二者策略不一致。
- **影响**：软件后端采样逻辑若变更（如修 bug、扩格式），Vulkan 侧不会自动同步；现有黄金用例覆盖三种 step，但新分支/新格式可能出现测试盲区。
- **建议**：把采样核心抽为共享纯函数，软件后端与 `blit_sampler` 共用（参照 `draw_raster` 模式）；在统一之前，要求「改 `execute_blit_` 必须同步复核 `blit_sampler`」写入评审清单。

### P2-5 【中】「事务性一致」表述强于实际保证

- **定位**：`render_vulkan.cpp` `clear_depth_` 上方注释、`test_vulkan_clear_zeta_validation` 注释与 `docs/remediation-plan.md` §11.5。
- **证据**：实现保证的顺序是「先 zeta 后颜色」——zeta 失败时颜色不清；但若颜色 fill/map 失败，zeta 已写（软件后端同序，亦不回滚）。两后端行为一致，但**不是原子事务**。
- **影响**：文档语义过强，后续维护者可能误以为有回滚机制；测试名称/注释与实现不完全对应。
- **建议**：把「事务性一致」改为「执行顺序一致（非原子；任一阶段失败后显存处于部分写入状态，双后端相同）」。

### P3-1 【低】`check-arch.py` 对同一违规重复报告

- **定位**：`scripts/check-arch.py` RULES 的 `src/core/gpu` + `src/core` 超集；负向验证实测同一 include 输出 2 条 FAIL。
- **建议**：同一 文件:行 + include 去重，或只报告最具体规则（子目录优先），避免门禁输出噪音。

### P3-2 【低】ISA 编译期防呆抛 `const char*`

- **定位**：`src/shader/isa.hpp` `make_opcode_entry` 的 `throw "shader: invalid opcode pattern character"`。
- **证据**：实测负向验证中 GCC 诊断显示 `'std::terminate' called after throwing an exception '(const char*)...'`——能定位，但异常类型非标准。
- **建议**：若未来可能需要运行期调用，改为 `throw std::logic_error(...)`；若确定只用于 consteval，当前实现可接受（已在注释说明）。

### P3-3 【低】CI matrix 的 `cc` 变量未消费

- **定位**：`.github/workflows/ci.yml` `build-test` matrix 的 `{cc: gcc}` / `{cc: cl}`；steps 只用 `cmake --preset`，不引用 `matrix.cc`。
- **建议**：删除该列，或显式设置 `CC`/`CXX` 环境变量（若目的是锁定编译器）。

### P3-4 【低】`check-arch.py` 行号计算复杂度

- **定位**：`scripts/check-arch.py` 中 `text.count("\\n", 0, match.start()) + 1`。
- **证据**：对每个 include 从文件开头重新计数；单文件 O(行数 × include 数)，当前规模（~10k 行）无实际问题。
- **建议**：预计算换行偏移列表 + `bisect`，或一次遍历时维护行号计数器。

### P3-5 【低】zeta 黄金用例未验证相邻区域隔离

- **定位**：`tests/unit/test_vulkan_backend.cpp` `test_vulkan_clear_with_zeta`。
- **证据**：断言 zeta 区域哈希与首/末 u32，但 `kZetaAddr` 之后一字节仍为底噪 `0x24` 未被断言。
- **建议**：补 `read32(kZetaAddr + zeta_span)` 断言为底噪，覆盖「写入不越界」边界。

---

## 2. 需求与约束符合性核对

| 需求/约束 | 核对结论 |
|---|---|
| 清单 P0-1 / P1-1·1-2·1-3·1-4 / P1-6·1-9·1-10 / P2-4·2-5·2-8 按规格落地 | ✅ 全部实现并有实测证据（P1-4 见 P1-1 缺陷的保留意见） |
| 九项锚点逐位不变（含 `m3 macro value = 0x00000025`） | ✅ 每刀双跑一致 |
| 行覆盖率 ≥84% 门禁 | ✅ 当前 3502/4083 = 85.77% |
| 真实 GPU 双后端逐位一致（Clear / Blit / Draw / zeta） | ✅ opt-in 实测，zeta hash `0xDFCB3795C607C825` |
| 零失败构建（四预设 + `dev-check --with-vulkan`） | ✅ ALL PASS (FAIL=0 WARN=0 SKIP=0) |
| 不虚构未验证项 | ✅ 清单 §11 显式登记 CI 未运行、clang 实查路径、probe 失败路径 |
| 保留原编号结构与可审计性 | ✅ 原 26 ID 完整；git 基线 `727096c` + 工作区改动可 diff |
| **CI 格式门禁在 PR 上真实生效** | ❌ **P1-1：shallow clone 场景下可空转，未满足** |

---

## 3. 可读性 / 可维护性 / 性能评估

- **可读性：良好**。SPDX 头、符号命名、函数式小接口（`sample_blit_pixels` / `render_draw_pixels` / `fill_and_wait_`）、`static_assert` 编码互锁均在提升可验证性；主要瑕疵是 P2-5 的表述过强与 P3-1/P3-3 的噪音/冗余。
- **可维护性：良好但有两处结构性债**。① `draw_raster` 的「整面镜像 + 复用 SoftwareBackend」是零分叉的正确取向，但 P2-2 的分配开销需要在 M-A2 前解决；② `blit_sampler` 与软件后端双实现（P2-4）缺少单一事实来源。
- **性能**：Clear/Blit/Draw 均为「CPU 准备 + GPU 传输 + 读回」v0 形态，无 GPU 光栅化声明（诚实）；已识别 Draw 路径 8 MiB/次分配（P2-2）与 probe 双初始化（P2-3），二者均不在现有 bench 预算覆盖内。
- **门禁体系**：6 个脚本化门禁 + 负向验证纪律是本项目最强的质量机制；P1-1 暴露出「门禁存在 ≠ 门禁生效」，建议把「负向验证」推广到每个 CI job（含 PR 场景）。

---

## 4. 总体审计结论

**可交付状态**：本次对话生成的 5 刀改动（P0-1、P1-x、P2-4/5/8）在**本机**已完成全部验收判据——构建、四预设、真实 GPU 逐位一致、覆盖率、合规、九锚点均达标；代码正确性、边界防护和文档同步整体达到工业级水准。

**必须修复后方可宣称 CI 守门完成**：P1-1（clang-format 门禁 shallow clone 空转）。这是唯一会让「验收判据」失效的缺陷，且与已登记的「CI 真实运行未验证」直接相关。

**建议在下一刀前处理**：P2-1（先校验后计算）、P2-5（表述修正）、P2-2（Draw 镜像性能，清单 P2-9）；P2-3/P2-4 排入后续刀；P3 级条目按可用性顺手清理。

**审计未做的事**（避免夸大）：未运行 GitHub Actions（CI 真实行为仍待验证）；审计本身为只读；未对 `third_party/reference/` 做许可审计（不属本次生成代码范围）。

---

## 5. 修复记录（用户指令：修复 P1-1，2026-11-17）

**已改动两个文件**（审计阶段只读，此节为随后按用户指令执行的修复）：

| 文件 | 修复 |
|---|---|
| `scripts/check-format.py` | `changed_files(base, root, require_base=False)` — `--require-tool`（CI）下 `git diff` 失败抛 `RuntimeError`，`main()` 捕获后打印 `FAIL ... 格式门禁不允许在 base 不可用时静默跳过` 并退出 1；本地默认模式仍 WARN + status 兜底（保留开发友好性） |
| `.github/workflows/ci.yml` | compliance job 的 `actions/checkout@v4` 加 `fetch-depth: 0`；`--base` 末级 fallback 从 `'HEAD'` 改为 `'HEAD^'`（与 HEAD 比永远为空 = 空转） |

**本机验证（含正反路径）**：

```
FUNC_NEG: PASS -> git diff deadbeef... 失败：fatal: bad object ...
FUNC_POS: files = [...10 个改动文件...] count = 10
CLI_NEG:  exit = 1   （FAIL ... 不允许静默跳过）
NO_TOOL_REQUIRE: exit = 1   （原有行为保持）
NO_TOOL_DEFAULT: exit = 0   （原有 [SKIP] 行为保持）
YAML: checkout fetch-depth = 0；format step base 表达式末级 = HEAD^
```

**修复后全量**：`dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设全过；`check-arch` 0 findings；双合规 0 findings / 0 失败；临时验证文件全部清理。

**剩余未验证**：GitHub Actions 上的真实 PR 行为仍未实跑；本机只验证了函数与 CLI 的失败/成功路径及 YAML 结构。P1-1 的「门禁空转」缺陷在代码层已消除，但 CI 上的最终确认仍需首个 PR 触发。其余审计发现（P2-1~P2-5、P3-1~P3-5）保持原状态，未改动。

---

## 6. 修复记录（用户指令：修复 P2-1 和 P2-5，2026-11-17）

| 条目 | 修复 |
|---|---|
| **P2-1** | `render_vulkan.cpp::clear_depth_` 改为**先校验后计算**：先用 `width > kMaxU64/4/height` 证明 u32×u32×4 不回绕，再算 `depth_bytes`；32 位宿主的 size_t 限制改 `if constexpr (sizeof(size_t) < sizeof(u64))`，消除 64 位恒假比较。新增回归用例 `width=height=0xFFFFFFFF`（约 2^66）→ Vulkan 侧 `InvalidArgument`（钉死契约） |
| **P2-5** | 三处表述统一为「执行顺序一致（非原子）」：`render_vulkan.cpp` 调用点注释（明说「若颜色阶段失败，zeta 已写入，两后端处于相同的部分写入状态」）、`test_vulkan_backend.cpp` 校验面注释、`remediation-plan.md` §3 P1-6 完成记录与 §11.5、`progress-log.md` 第 4 刀条目。审计发现条目本身（§2 P2-5）保留原文以留存历史 |

**验证**：vulkan preset 构建 0 警告；opt-in 真实设备测试全过（含新增 u64 回绕边界 + zeta 黄金 `0xDFCB3795C607C825` 逐位一致）；dev 构建/测试全过；grep 复核无遗留的「事务性一致」表述（其他主题的「事务性」如 NRO 装载回滚未改动）。

**未纳入本次修复**：`render_software.cpp` 的 depth 路径同样使用 `u64(width)*height*4` 且 `fill32` 的 count 为 u32 乘法——当前 4 MiB `check_range` 兜底保证无行为差异，不属本次 P2-1/P2-5 范围；若未来放大显存模型需一并加固（建议登记为后续条目）。
