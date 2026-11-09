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
| SPIRV-Headers | MIT / Khronos 条款 | ⚠️ **待复核** | 核心（SPIR-V 生成必需） |
| sirit | MIT / Apache | ⚠️ **待复核** | 核心（若 D4=a） |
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
| **§5.2 两项上游 LICENSE 人工复核** | ⚠️ **未完成（用户动作）** | 本机无 SPIRV-Headers / sirit 源码与 LICENSE 文件；**不得虚构复核结论**。按 §2 红线，这两项在**各自引入前**必须完成复核并回填 `deps-license.csv`。R1.2 只引入已核实许可的 Vulkan-Headers（+按需 VMA），不触碰这两项，故 R1.2 不因此阻塞；R1.3（SPIR-V 生成）是硬门禁 |

**分阶段引入决议**（落实"渐进式"，不改变 D1~D4）：
- R1.2 Step 0/1：仅 Vulkan-Headers（Apache-2.0 已核实）；VMA 在需要显存分配时引入（MIT 已核实）；
- R1.3 前：完成 SPIRV-Headers / sirit 的 LICENSE 复核；若 sirit 复核不通过，按 D4 降级为自写编码器；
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
