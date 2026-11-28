# ADR 0008 · Vulkan 依赖引入决策（M3 R1.1）

> 状态：**已接受（用户 2026-11-05 批准 D1~D4）**
> 日期：2026-11-03（草案）/ 2026-11-05（批准）
> 背景：M3 Exit Criteria 剩余项之一为 Vulkan 1.3 后端 + Shader IR→SPIR-V（`project-plan.md` M3 主体内容）；当前项目**外部依赖计数 = 0**（全部自研）。
> 关联：`docs/m3-remaining-tasks.md`（R1 任务分解）、`docs/deps-license.csv`（既有筛查记录）

## 1. 决策点

| # | 决策 | 选项 | 建议 |
|---|---|---|---|
| D1 | 引入时机 | a) 立即（M3 收尾段）b) M4 后置 | **a**——RHI 契约（`Command`/`SurfaceDesc`/`DrawDesc` 等 POD）已在八刀中稳定，双后端交叉验证越早建立，后续 SPIR-V 长尾开发越有基准 |
| D2 | 组件范围 | a) 最小核心集 b) 全家桶（含校验层/工具） | **a 核心集 + Debug-only 校验层**——校验层不进发布链接 |
| D3 | 分配器 | a) VulkanMemoryAllocator（MIT）b) 自研 v0 分配器 | **a**——VMA 是事实标准且 MIT；自研分配器属重复造轮（违背"初始依赖优先成熟库"惯例） |
| D4 | SPIR-V 生成器 | a) sirit（SPIR-V 汇编库）b) spirv-tools 直接编码 c) 自写编码器 | **a 候选**——依赖其许可复核通过；若复核不通过则降级 c（自写字节编码，工作量 +2~3 切片） |

## 2. 候选组件与许可筛查（引自 deps-license.csv 既有记录）

| 组件 | 许可 | 复核状态 | 引入形态 |
|---|---|---|---|
| Vulkan-Headers | Apache-2.0 | ✅ 已知（低风险） | 核心（必备） |
| VulkanMemoryAllocator | MIT | ✅ 已知（低风险） | 核心（单头文件） |
| SPIRV-Headers | MIT（原文多分区均为 MIT / Public Domain-MIT） | ✅ 已核实（2026-11-28，见 §13） | 核心（SPIR-V 生成必需） |
| sirit | BSD-3-Clause（原记载 MIT/Apache 有误） | ✅ 已核实（2026-11-28，见 §13） | 核心（若 D4=a） |
| Vulkan-Validation-Layers | Apache-2.0 | ✅ 已知 | 仅 Debug 构建 |
| spirv-tools | Apache-2.0 | ✅ 已知 | 可选（CI 校验） |

**红线核验**：
- 依赖计数：0 → 4（核心集）——`project-plan` 红线"初始依赖 ≤ 15 条"通过（余量 11）；
- 许可：核心集全部 MIT/Apache-2.0 类（白名单内）；**两项"待复核"必须在引入前完成人工复核**（读上游 LICENSE 文件并回填 deps-license.csv 复核状态列）——这是本 ADR 批准后的硬性前置；
- GPL/LGPL：无涉及（libusb/quazip/ffmpeg 等 LGPL 项与本决策无关，维持既有"插件化/隔离"处置）。

## 3. 实施边界（批准后生效）

1. **依赖引入仅限核心集四项**；任何新增依赖回到 ADR 流程；
2. 校验层/工具按 D2 边界 Debug-only / CI-only，不进发布链接；
3. Vulkan 后端实现 `IRenderBackend`（与软件后端共享 RHI 契约，零契约分叉）；
4. 确定性口径不放松：软件后端保留逐位哈希门禁；Vulkan 路径采用容差门禁 + 双后端交叉验证（见 m3-remaining-tasks.md R1.2 验收条件）；
5. C++26 工具链兼容性（R4 既有风险）：引入后立即在 `dev`/`cxx23-fallback` 两个预设全量构建验证。

## 4. 后果

- **正向**：M3 主体未完成部分（SPIR-V + Vulkan 1.3 + cache）解锁；M4 性能目标（≤16.6ms）获得验证手段；GPU 路径获得真实驱动行为对照。
- **负向**：构建时间与 CI 矩阵复杂度上升；维护面新增 4 个外部组件的版本跟踪。
- **可逆性**：依赖以 INTERFACE/STATIC 库目标隔离（现有 CMake 库边界模式），最坏情况可整块摘除回退到纯软件后端。

## 5. 批准动作清单（用户）

1. 阅读本 ADR 并批准 D1~D4（或给出修订意见）；
2. 复核 SPIRV-Headers 与 sirit 的上游 LICENSE（两处人工阅读，回填 deps-license.csv）；
3. 批准后本文档状态改为"已接受"，`m3-remaining-tasks.md` 的 R1.1 转为 ✅，R1.2 开刀。

## 5.1 批准记录（2026-11-05）

| 动作 | 状态 | 说明 |
|---|---|---|
| §5.1 用户批准 D1~D4 | ✅ | 用户明确指令"ADR 0008 批准了"；D1=a 立即 / D2=a 最小核心集 + Debug 校验层 / D3=a VMA / D4=a sirit（**以许可复核通过为条件**） |
| 本文档状态 → 已接受 | ✅ | 本刀完成 |
| R1.1 → ✅ / S2 解锁 | ✅ | `m3-remaining-tasks.md`、`r-line-migration.md` 同步 |
| **§5.2 两项上游 LICENSE 人工复核** | ✅ 已完成（2026-11-28，用户指令 + 上游原文比对；见 §13） | 当时本机无源码与 LICENSE，故原判定为「未完成」——该历史记录保留。现已按用户指令只读获取上游 LICENSE 原文并逐项比对（SPIRV-Headers @ f6f78c71 = MIT；sirit @ 7b9a59b7 = BSD-3-Clause），结论回填 `deps-license.csv`；R1.3 硬门禁的两项前置已闭合 |

**分阶段引入决议**（落实"渐进式"，不改变 D1~D4）：
- R1.2 Step 0/1：仅 Vulkan-Headers（Apache-2.0 已核实）；VMA 在需要显存分配时引入（MIT 已核实）；
- R1.3 前：完成 SPIRV-Headers / sirit 的 LICENSE 复核（**2026-11-28 已闭合**：MIT / BSD-3-Clause 均宽松，D4 降级条件不成立，见 §13）；原「若复核不通过则自写编码器」条件未触发；
- 依赖计数随实际引入递增，`≤15` 红线持续有效。

## 6. 环境就绪度补充（2026-11-05，只读探测；不改变本 ADR 状态）

> 本节的探测**不是批准、不代替 §5 的决策动作**；只为决策提供本机事实。完整结论与不确定性见 `docs/r-line-migration.md` §6。

| 检查项 | 实测 | 对决策的含义 |
|---|---|---|
| 系统 Vulkan Loader（`vulkan-1.dll`） | 存在 | 运行期就绪 |
| `vulkaninfo --summary` | Instance 1.4.321；NVIDIA RTX 4060 Laptop（1.4.325）+ Intel RaptorLake-S（1.4.311） | 本机可跑 R1.2 离屏冒烟；R1.2 的"环境不可用"风险下调 |
| MSYS2 `include/vulkan/vulkan.h` | 不存在 | **开发期头文件缺失** → 核心集中的 Vulkan-Headers 是必需引入项，不是可选 |
| `VULKAN_SDK` / `VK_ICD_FILENAMES` | 均未设置 | 需显式引入头文件或配置 SDK 路径 |
| CI（`.github/workflows/ci.yml`） | 无 GPU 保障（未在 CI 实测） | R1.2 必须保留"无设备自动降级/跳过"策略 |

结论：**环境就绪不解除依赖决策与许可复核**；§2 红线核验（依赖 0→4 ≤ 15、两项"待复核"许可）仍是 R1.1 的硬性前置。

## 7. R1.2 Step 0 落地（2026-11-05，批准后）

- 新增零外部依赖的 `wrinkle_vulkan_probe`（动态加载系统 loader，手写公开 ABI 最小声明）与 CLI；CLI 实测输出 `instance api 1.4.321` + 两个设备（NVIDIA 1.4.325 / Intel 1.4.311、vendor 0x10DE / 0x8086），与 `vulkaninfo --summary` 逐项吻合——**手写 ABI 声明经对照验证**。
- `CMakeLists.txt` 增 `WRINKLE_ENABLE_VULKAN`（默认 OFF）+ `WRINKLE_VULKAN_HEADERS_TAG`（不内置未经核实的版本号；启用且未给 tag 时明确报错，已实测）。正式后端仍在依赖落地后实现；本步**未引入任何外部依赖、未联网下载**。
- 双预设验证（§3.5）：`dev` 与 `cxx23-fallback` 均 0 警告构建 + ctest 5/5（`cxx23-fallback` 的既有 `service_registry.hpp` 缺 `<string>` 缺陷已附带修复）。
- §5.1 记录的两项许可复核仍**未完成**，且不被 R1.2 使用——R1.3 前必须完成。

## 8. R1.2 Step 1 落地（2026-11-05）：首个真实依赖引入

- **固定 commit 经只读核实**：`git ls-remote --tags` 得到 `v1.4.321` / `vulkan-sdk-1.4.321.0` → `2cd90f9d20df57eac214c148f3aed885372ddcfe`；写入 CMake `WRINKLE_VULKAN_HEADERS_TAG` 默认值与 `deps-license.csv`（不内置未核实版本）。新增 `vulkan` preset；`FetchContent` 实测拉取成功。
- **依赖计数：0 → 1**（仅 Vulkan-Headers，Apache-2.0 已核实）；VMA 与其他组件按需再引入。§2 红线（≤15、白名单许可）持续有效；**§5.1 两项待复核组件未引入、结论未虚构**。
- **§3 实施边界核对**：① 只引入核心集 1 项 ✅；② 校验层未引入 ✅；③ `VulkanBackend : IRenderBackend` 共享 RHI 契约 ✅；④ Clear 为整数路径，双后端帧哈希**逐位一致**（实测 `0x2A32393C39058825`）；浮点路径容差门禁属 Step 2；⑤ `dev` 与 `cxx23-fallback` 双预设 0 警告 + ctest 5/5 ✅。
- **零额外链接依赖**：本机无 Vulkan import library → `VK_NO_PROTOTYPES` + 官方头类型 + 系统 loader 动态加载（`vulkan-1.dll` / `libvulkan.so.1`）。
- **诚实边界**：R1.2 Step 1 只实现 Clear（`vkCmdFillBuffer` 传输队列 + 读回写回显存）；`Blit`/`DrawTriangles`、VkImage/图形管线属 Step 2；CI 集成未验证（vulkan preset 尚未进 CI matrix）。

## 9. R1.2 Step 2（Blit）与环境阻塞（2026-11-08）

- 新增 `Blit`（Pitch→Pitch）：`staging`/`dst` 双 buffer + `vkCmdCopyBuffer`；采样抽为**无 GPU 依赖**的纯函数 `core/backend/blit_sampler.{hpp,cpp}`，与软件后端同式，三种 step 逐像素一致（四预设实测）。`DrawTriangles` / VkImage 仍属后续。
- **环境阻塞（非项目缺陷）**：本机 `vkCreateDevice` 在本次会话发生 `0xC00000FD`；**独立最小 Vulkan 程序（不经项目代码、同版本 headers + 同系统 loader）复现同一崩溃**，证明是驱动/loader 环境变化。真实设备测试改为 opt-in `WRINKLE_VULKAN_DEVICE_TESTS=1`，默认 SKIP + 离线契约检查；`dev-check --with-vulkan` 与四预设仍 ALL PASS。
- **未实测**：真实 GPU 上 Blit 与软件后端的逐位比对（代码已 0 警告编译、采样语义已验证）；驱动恢复后启用 opt-in 即可直接验收。上一刀 Clear 的真实 GPU 证据仍有效。

## 10. R1.2 三命令全覆盖（2026-11-09）

- **驱动阻塞解除**：本机 `vkCreateDevice` 于 2026-11-09 恢复；`WRINKLE_VULKAN_DEVICE_TESTS=1` 实测 Clear / Blit 三缩放 / Draw 与软件后端全部逐位一致（M-A1 验证债闭合）。
- **M-A3 `DrawTriangles`**：新增 `core/backend/draw_raster.{hpp,cpp}`——整面镜像显存 + 同一个 `SoftwareBackend` 计算像素的纯函数；Vulkan 侧与 Blit 共用 `copy_and_writeback_` GPU 传输路径。**三命令（Clear/Blit/DrawTriangles）在 `vulkan` preset 全覆盖**，真实 GPU 帧哈希 `0x53568F48B7E9B8E1`。
- **§3 实施边界复核**：依赖计数仍为 1（仅 Vulkan-Headers，Apache-2.0 已核实）；校验层未引入；零契约分叉；整数路径逐位一致；`dev` 与 `cxx23-fallback` 双预设 0 警告 + ctest 全过；`dev-check --with-vulkan` ALL PASS。
- **诚实边界**：三命令均为"CPU 准备 staging + GPU 传输/读回"的 v0 形态；`depth_test` / BlockLinear 显式 Unsupported；VkImage 图形管线与 GPU 光栅化属 M-A2。CI 真实运行、两项上游 LICENSE 复核仍待办。

## 11. 供应链确定性与离线构建（P1-8，2026-11-14）

> 本节不改变 §2 红线核验与 §5.1 批准记录；只把「唯一外部依赖」的引入方式固化为可核对契约。

| 项 | 事实 / 契约 |
|---|---|
| 固定 commit | `2cd90f9d20df57eac214c148f3aed885372ddcfe`（`v1.4.321` / `vulkan-sdk-1.4.321.0`，2026-11-05 `git ls-remote --tags` 核实）；2026-11-14 对已拉取源码树执行 `git rev-parse HEAD` → **完全一致** |
| 来源记录 | `docs/deps-license.csv` 的 Vulkan-Headers 行已绑定该 commit；许可判定（Apache-2.0）**仅对该 commit 有效** |
| 首次配置联网 | `CMakePresets.json` 的 `vulkan` displayName 明示；`CMakeLists.txt` 在启用且未设离线覆盖时打印 STATUS 提示 |
| 离线覆盖 | `FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS=<与 commit 一致的本地源码树>` → 完全跳过网络。CMake 校验 `include/vulkan/vulkan_core.h` 存在，目录不完整即 `FATAL_ERROR` 明确报错，不静默使用别的头 |
| 空值兼容 | FetchContent 会把该 cache 变量**预声明为空值**；守卫必须判**非空**而非 `if(DEFINED ...)`，否则常规联网配置被误判为离线覆盖而 `FATAL_ERROR`（2026-11-14 实测暴露并修复，见 `remediation-plan.md` §11.3） |
| CI 超时 | 新增 `coverage` / `acceptance` job 均设 `timeout-minutes: 20`；网络失败时 FetchContent 报错并可切离线覆盖 |
| 依赖计数 | 仍为 **1**（Vulkan-Headers），§2 的 ≤15 红线与白名单许可不变 |

**本机实测（2026-11-14）**：离线覆盖配置退出 0 且输出 `network fetch skipped`；指向不完整目录退出 1 并报 `incomplete Vulkan-Headers tree`；两个临时 build 目录已清理。

**联动与边界**：P1-5 的两项上游 LICENSE 复核结论将来必须绑定到各自固定 commit（当前未引入、结论未虚构）；`vulkan` preset 与 CI 矩阵的组合、Linux runner 上 `gcov`/GitHub 网络行为**未实测**（属 P1-9 / M-B），本节不声称 CI 上已跑通该路径。

## 12. 后端能力协商（W1，2026-11-17）

> 背景（用户定义的 W1）：同一份引擎命令流，Clear/Blit 路径上软件后端 `validate_surface_` / `pixel_addr_` 对 Pitch 与 BlockLinear 统一寻址；Vulkan v0 的 `execute_clear` / `validate_blit_surface` 只接受 Pitch 并在执行期拒绝。同一命令流「一个后端能画、一个拒绝」与 RHI 抽象冲突——差异在**能力集合**而非采样数值（后者属 P2-4 / W4）。

| 项 | 决策 |
|---|---|
| 接口契约 | `IRenderBackend::supports(rhi::Layout)` 纯虚查询：false 表示「不能正确执行」，调用方必须在提交前早失败，不得送入后端再等执行期 Unsupported |
| 绑定期 | `Gpu::bind_backend` 校验后端至少支持 Pitch（帧目标恒为 Pitch），否则立即 Unsupported |
| 提交前 | `Gpu::tick` 组帧后遍历每条命令的 `dst` /（Blit）`src` Layout，不支持即早失败，`IRenderBackend::submit` 不被调用 |
| 能力矩阵 | Software: Pitch✓/BlockLinear✓；Vulkan v0: Pitch✓/BlockLinear✗；NullRenderBackend（测试替身）全✓ |
| 第二道防线 | Vulkan 后端自身的 Layout 拒绝保留——绕过 Gpu 直接 submit 也不会静默执行不支持的布局 |
| 可扩展约束 | 查询只表达能力集合，数值等价仍由黄金用例保证；新增 Layout 取值时 pure virtual 强迫所有实现更新，矩阵由单测固定 |

**验证**：`test_gpu.cpp::test_backend_capability_negotiation`（矩阵 / bind 期 / 早失败且 `submit_count()==0` / 软件后端同命令仍成功）；`test_vulkan_backend.cpp` offline 契约固定两后端能力矩阵。

**诚实边界**：这是**能力协商**而非补齐 Vulkan 的 BlockLinear 执行能力——选 Vulkan + BlockLinear 仍在提交前明确失败；真正等价需 M-A2 的 VkImage 布局路径。原稿 v0 边界声明继续有效，只是拒绝时机提前且由接口统一给出。

## 13. 依赖许可核查（W5，2026-11-28）

> 用户指令「完成 deps-license.csv 中剩余 15 行待复核条目的许可核查并更新状态」。按**只读获取上游 LICENSE 原文 + 逐项比对 + 记录 commit/日期/原文哈希**执行，原文留存于 `build/license-probe/`（被 .gitignore 排除，可复核）。

| 类别 | 项数 | 处理 |
|---|---|---|
| 上游明确指定 + 原文已取 | **8** | 状态改为「已核实（原文比对 2026-11-28 @ commit）」：cpp-jwt=MIT、cubeb=ISC、frozen=Apache-2.0、SPIRV-Headers=MIT（各分区均 MIT/Public Domain-MIT，无 Apache 分区）、sirit=**BSD-3-Clause**、oaknut=MIT、biscuit=MIT、reshade=**BSD-3-Clause** |
| GitHub 搜索候选（cpmfile 未明确指定） | **2** | libadrenotools 候选 `bylaws/libadrenotools`=BSD-2-Clause；zbic 候选 `kinnay/zbic`=**GPL-2.0（高风险）**；状态标注「待复核（候选原文已取，cpmfile 指向待确认）」，**不擅自定案** |
| 来源不足 | **5** | linkernsbypass / lagoon / tzdb·nx_tzdb / nx_tzdb / Lua·Python：工作区无 cpmfile 具体 URL 或实现未选定，保留「待复核（来源不足）」并写明需补地址，**不虚构结论** |

**两处更正**：CSV 原记 sirit 为「MIT/Apache」、reshade 为「非标准开源许可」，与上游原文不符，已分别更正为 BSD-3-Clause（附 commit 与哈希）。

**R1.3 前置结论**：SPIRV-Headers（MIT）与 sirit（BSD-3-Clause）均为宽松许可，§5.2 硬门禁闭合；D4 的「复核不通过则自写编码器」条件未触发。**未宣称 15 项全部定案**——仅 8 项有明确上游证据闭合，其余 7 项如实标注待确认/来源不足。

**可复核性**：每项记录上游 HEAD commit（如 SPIRV-Headers `f6f78c71`、sirit `7b9a59b7`）与原文 SHA256 前缀；`check-licenses.py` 由 11 WARN 降至 10 WARN，0 FAIL。
