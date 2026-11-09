# R 线后端后续任务规格与验收标准

> 版本：2026-11-09（M-A1 补验 / M-A3 三命令全覆盖；驱动阻塞解除）
> 依据：`docs/r-line-migration.md`（阶段门禁）、`docs/adr/0008-vulkan-dependency.md`（已批准）、`docs/m3-remaining-tasks.md`（任务清单）、`docs/progress-log.md`（实测基线）
> 适用边界：本文是**后续任务的工程规格**（规划口径），不是已完成声明。文中"实测"数字来自 2026-11-05/06 的真实构建与测试输出；未验证项在 §8 显式列出。

---

## 1. 当前基线（实测，作为后续任务的回归锚点）

| 项 | 实测值 | 证据入口 |
|---|---|---|
| 依赖计数 | 默认构建 0；`vulkan` preset 1（Vulkan-Headers @ `2cd90f9d20df57eac214c148f3aed885372ddcfe`） | `deps-license.csv` / `CMakeLists.txt` |
| 四预设 | `dev` / `cxx23-fallback` / `coverage` / `vulkan` 全 0 警告构建 + ctest 全过 | `dev-check.py --with-vulkan` |
| 双后端 Clear / Blit / Draw（真实 GPU，opt-in 实测） | Clear `0x2A32393C39058825`（5 帧序列）、Blit 三缩放逐位一致、Draw `0x53568F48B7E9B8E1` | `WRINKLE_VULKAN_DEVICE_TESTS=1 ./build/vulkan/tests/wrinkle_tests.exe` |
| 冒烟九指标 | 首帧 `0x61D05E…` 等九个锚点双跑逐位一致 | `wrinkle_smoke` |
| CPU 覆盖 | 编码类 15/15、74 fixture | `test_cpu_fixture.cpp` |
| 行覆盖 | 3448/4082 = **84.47%**（`--min 84` 门禁） | `docs/coverage-baseline.md` |
| 合规 | `scan-assets` 0 findings / `check-licenses` 0 失败 | CI `compliance` job |

**回归不变量（任何后续任务不得破坏）**：九帧哈希锚点、CPU 15/15 类、74 fixture、行覆盖 ≥84%、四预设零失败、双合规零 findings。

---

## 2. 后续任务总表

| ID | 任务 | 目标 | 优先级 | 依赖 | 状态 |
|---|---|---|---|---|---|
| **M-A1** | Vulkan `Blit`（Pitch→Pitch）| 采样纯函数 + 双 buffer `vkCmdCopyBuffer` + 双后端比对 | P1 | 无 | ✅ 2026-11-09 驱动恢复后 opt-in 真实 GPU 逐位一致（三种缩放） |
| **M-A2** | VkImage 图形管线 / `vkCmdBlitImage` | 硬件缩放、Blit 全布局、GPU 光栅化与 zeta 回传 | P1 | M-A1 | 未开始（**当前唯一 P1 代码缺口**） |
| **M-A3** | `DrawTriangles`（v0 三命令全覆盖） | 共享纯函数 + 双后端逐位一致 | P1 | 无（已解耦 M-A2） | ✅ 2026-11-09 完成；深度测试开启仍 Unsupported（待 M-A2） |
| **M-B** | CI 集成与无设备降级验证 | `vulkan` preset 进 CI matrix，一次真实 Linux CI 运行证据 | P1 | M-A 或并行 | 未验证 |
| **M-C** | R1.3 Maxwell IR → SPIR-V 生成 | 每条 IR 指令黄金差分门禁 | P2 | M-B、两项许可复核 | 阻塞于用户动作 |
| **M-D** | R1.4 异步编译与 shader cache | 重启免重编译、编译不阻塞帧 | P2 | M-C | 未开始 |
| **M-E** | R2.2 呈现链（VI 最小面） | "画面正确"可自动判定 | P2 | G1.4 / M3 冒烟哈希 | 未开始 |
| **M-F** | R2.3 十五款 homebrew 验收矩阵 | M3 Exit Criteria 第 4 项闭合 | P2 | M-E | 未开始 |
| **M-G** | R3 真实内容验证 | 真实游戏首帧 + 差分报告 | P3 | 用户硬件改装 + 自持资产 | 外部门禁 |

---

## 3. 通用契约（所有模块必须遵守）

### 3.1 输入 / 输出

| 层 | 输入 | 输出 | 约束 |
|---|---|---|---|
| `IRenderBackend::submit` | `RenderPassView{command_offset, command_count, frame_id, commands}`；`commands` 指向 `rhi::Command[]`（POD，固定大小） | `Status`；副作用 = 写 `gpu::Memory` 的 `dst.addr` 像素区 | 零契约分叉：软件/Vulkan 两后端解析**同一份** `rhi::Command`；`commands == nullptr` 且 `count != 0` → `InvalidArgument` |
| `IRenderBackend::present` | `u64 frame_id` | `Status`；副作用 = 帧结束计数 | 不得改变显存内容 |
| `gpu::Memory` | `read/write/fill32/check_range/hash` | `Status` / `Result<u32>` / `Result<u64>` | 所有写必须先 `check_range`；帧哈希口径 = `pitch × height` 线性行 |
| `Kernel`/`Loader` | `parse_nro`、`load_nro` | `NroModule` / `NroProgram`（RAII 镜像） | 镜像缓冲生命周期长于映射；失败事务性回滚 |

### 3.2 边界条件（强制清单）

| 条件 | 期望行为 | 当前覆盖 |
|---|---|---|
| `width/height == 0`，`pitch < width*4` | `InvalidArgument`，不分配不写入 | ✅ 已测 |
| 几何乘法可能回绕（u32/u64） | 先除后乘校验；`InvalidArgument` | ✅ 已实现（u32 pitch 约束下分支为纵深防御） |
| 目标范围超出 `gpu::Memory` | `OutOfRange`（`check_range` 在任何分配前） | ✅ 已测 |
| 非 `Rgba8Unorm` 格式 / 非 `Pitch` 布局 | `Unsupported` | ✅ 已测 |
| 未实现的 `Command::Kind` | `Unsupported`，**绝不静默跳过** | ✅ 已测 |
| 后端未 `initialize()` | `Unsupported` | ✅ 已测 |
| 无 Vulkan loader / 无设备 / 无队列 / 无 HOST_VISIBLE 内存 | `initialize()` 返回 `Unsupported`；上层降级软件后端；测试打印 `[SKIP]` 不算失败 | ✅ 已实现（本机走真实路径；无设备路径未模拟） |
| 连续不同尺寸命令 | buffer 按需重建/复用，结果不变 | ✅ 5 帧序列已测 |
| 空 pass / 空命令数组 | 空 pass 合法；`count>0 && ptr==nullptr` → `InvalidArgument` | ✅ 已测 |

### 3.3 异常处理要求

1. **错误码语义固定**：`InvalidArgument`（输入非法）、`OutOfRange`（显存/表越界）、`Unsupported`（能力或环境缺失）、`Timeout`（fence wait 等）、`Internal`（驱动调用失败）、`OutOfResources`（分配失败）。不得用 `Ok` 吞掉失败。
2. **事务性**：任何初始化/装载/提交失败必须回滚到可重试状态（区域记录、映射、buffer、命令池、fence）；半初始化 `cleanup()` 不得解引用空函数指针。
3. **不静默**：未知寄存器、未知重定位类型、未实现命令、未识别 GPU 方法一律显式报错并携带可定位信息（方法号/类型/文件）。
4. **无宿主异常跨越 ABI**：C ABI 边界全部 `noexcept`；动态加载入口用位型复制（`memcpy`），不做函数/对象指针强转。
5. **超时有界**：fence wait 上限 1 s（当前实现）；CI 用例不得无限等待。
6. **轨迹**：GPU 方法事件与帧哈希进 Record/Replay；失败不得产生"半个帧哈希"。

---

## 4. 模块规格

### M-A · Vulkan 后端 Step 2/3（VkImage / DrawTriangles）

> **M-A1（Blit）2026-11-08 落地、2026-11-09 补验**：`staging`/`dst` 双 buffer + `vkCmdCopyBuffer`；采样抽为无 GPU 依赖的纯函数 `blit_sampler`。本机 `vkCreateDevice` 驱动级崩溃（独立最小程序复现 `0xC00000FD`）**已于 2026-11-09 恢复**——`WRINKLE_VULKAN_DEVICE_TESTS=1` 真实 GPU 三种缩放与软件后端逐位一致，验证债闭合。真实设备测试仍保持 opt-in（CI 无 GPU 保障，默认 SKIP）。
> **M-A3（DrawTriangles v0）2026-11-09 完成**：新增无 GPU 依赖纯函数 `draw_raster`（整面镜像 + 同一个 `SoftwareBackend` 计算像素，软件后端零改动），Blit/Draw 共用 `copy_and_writeback_` GPU 传输路径；真实 GPU 帧哈希 `0x53568F48B7E9B8E1` 与软件后端逐位一致。**v0 诚实边界**：三命令均为"CPU 准备 staging + GPU 传输/读回"，不声称 GPU 光栅化；`depth_test` 开启显式 Unsupported（zeta 写入需统一回传）；真 GPU 光栅化与全布局 Blit 归 M-A2。

| 项 | 规格 |
|---|---|
| **范围（In）** | `VkImage`（`VK_IMAGE_TILING_LINEAR` / `R8G8B8A8_UNORM`）+ `vkCmdCopyImage`/图形管线；`Blit` 的硬件缩放与全布局；`DrawTriangles` 的顶点缓冲、视口、SPIR-V 前的最小固定功能路径；读回按 `pitch` 逐行写回显存 |
| **范围（Out）** | 呈现表面/交换链、多渲染目标、MSAA、纹理采样器、SPIR-V 着色器模块（属 M-C）、异步队列族 |
| **输入** | `rhi::Command`（`Blit`: src/dst `SurfaceDesc`、`Rect`、32.32 `step_x/step_y`；`DrawTriangles`: `DrawDesc` 顶点引用、拓扑、混合、深度、着色器引用） |
| **输出** | `Status`；显存像素区被更新；`clear_count/blit_count/draw_count` 观测计数；双后端比对结果 |
| **边界** | 源采样点越界 → `OutOfRange`（逐点校验，不夹取）；`step<=0` / 目标矩形越界 → `InvalidArgument`；`vertex_count` 非 3 倍数 / 索引越界 → `InvalidArgument`；`position_components` 与深度开关冲突 → `Unsupported` |
| **异常** | 任何 `VkResult != VK_SUCCESS` → `Internal` 并回滚本帧已录命令；无设备保持 M-B 降级；图像创建失败不得泄漏 device memory |
| **验收** | ① 三命令在 `vulkan` preset 全绿；② **整数路径逐位一致**（Clear/1:1 Blit 与软件后端帧哈希相同）；③ **浮点路径容差门禁**：DrawTriangles 插值颜色每通道 `|Δ| ≤ 1`，且容差外差异判 FAIL；④ 与软件后端同输入多帧序列比对；⑤ 四预设零失败、覆盖率 ≥84%、九锚点不变 |

### M-B · CI 集成与无设备降级

| 项 | 规格 |
|---|---|
| **范围（In）** | `vulkan` preset 加入 `.github/workflows/ci.yml` Linux matrix；FetchContent 固定 commit（已核实）；无设备 runner 上由 `wrinkle_vulkan_probe_cli` 判据 + 测试 `[SKIP]` 降级；一次真实 CI 运行证据 |
| **范围（Out）** | Windows/macOS GPU job、性能看板、缓存外部依赖到镜像 |
| **输入** | CI 事件；`WRINKLE_VULKAN_HEADERS_TAG`（固定 commit）；runner 上 `libvulkan.so.1` 可用性 |
| **输出** | CI job 状态；`dev-check --with-vulkan` 报告；降级日志行 `[SKIP]` |
| **边界** | 无网络 → 配置失败（显式 FAIL，不静默跳过）；无 loader → CLI 退出 0 + 降级文本；测试无设备 → SKIP，**不得**记为通过真实 GPU 路径 |
| **异常** | FetchContent 失败必须中断 job；CI 口径与本机口径在文档中分列，不得用本机成功冒充 CI 验证 |
| **验收** | ① 一次真实 Linux CI run 全绿（附 URL/run id）；② 模拟无设备（或 CI runner）时 SKIP 路径不产生假失败；③ 默认 `dev` job 仍零外部依赖；④ 合规 job 0 findings |

### M-C · R1.3 SPIR-V 代码生成

| 项 | 规格 |
|---|---|
| **范围（In）** | 现有 9 条 Maxwell IR 指令 → SPIR-V 字节；按真实需求增量扩容；`spirv-tools` 校验（CI-only）；IR 解释器 vs GPU 执行黄金差分 |
| **范围（Out）** | 全指令集一次性覆盖、优化器 pass、调试信息 |
| **输入** | `shader::ir::Instruction`（op/dst/src/imm/use_imm）；已核实许可的 SPIRV-Headers / sirit（**引入前必须完成上游 LICENSE 复核——ADR §5.1 用户动作**） |
| **输出** | `Result<std::vector<u32>>` SPIR-V 模块；每条指令一组黄金用例（校验通过 + 执行结果比对） |
| **边界** | 未知 op / 谓词位 / 寄存器越界 → `Unsupported`；无 EXIT 程序 → 解码上限触发 `Timeout`；指令数上限 0x10000 |
| **异常** | 生成失败不得产生半截模块；校验错误携带指令索引；依赖许可复核不通过 → 按 D4 降级自写编码器 |
| **验收** | 功能：每条已实现 IR 指令 1 组黄金差分，0 崩溃；性能：生成耗时纳入 bench 回归（不超基线 ×1.2）；安全：生成器不读外部文件、不执行生成字节；可维护性：指令表驱动 + 编译期锚点 |

### M-D · R1.4 异步编译与 cache

| 项 | 规格 |
|---|---|
| **范围（In）** | 内存 + 磁盘 cache（键 = IR 程序内容哈希）、异步编译队列、命中率观测 |
| **范围（Out）** | 跨版本缓存兼容、分布式缓存 |
| **输入** | SPIR-V 生成请求；缓存键；编译完成回调 |
| **输出** | `Result<Module>`；`cache_hits/cache_misses` 计数；帧不被编译阻塞 |
| **边界** | 缓存损坏/截断 → 失效重编译（不崩溃）；磁盘不可写 → 降级内存 cache + WARN；键碰撞 → 内容二次校验 |
| **异常** | 编译失败进错误路径并清理队列项；不得写入含敏感值的日志 |
| **验收** | 重启后命中率可观测；编译不增加帧时间；缓存文件不含用户资产；门禁输出可机器核对 |

### M-E · R2.2 呈现链（VI 最小面）

| 项 | 规格 |
|---|---|
| **范围（In）** | 帧目标 → 合成器 → 呈现事件；headless：呈现 = 帧哈希 + 可选 PNG 落盘（零依赖自写或 stb） |
| **范围（Out）** | 窗口系统、多显示器、HDR、VSync |
| **输入** | `rhi::SurfaceDesc` + 帧哈希；合成器配置 |
| **输出** | 帧哈希登记、PNG（验收产物，不入 CI 依赖）、呈现轨迹事件 |
| **边界** | 未设置帧目标 → `Unsupported`；哈希范围越界 → `OutOfRange`；PNG 路径不可写 → WARN 不阻断帧判定 |
| **异常** | 呈现失败必须保留帧哈希用于差分；不得用"生成了 PNG"冒充"画面正确" |
| **验收** | 帧哈希与软件后端一致；人工抽检 PNG；确定性双跑一致 |

### M-F · R2.3 十五款 homebrew 验收矩阵

| 项 | 规格 |
|---|---|
| **范围（In）** | 自写 / 公开 MIT/BSD 许可的 2D homebrew 样本；逐款 fixture、预期画面、状态与分叉报告 |
| **范围（Out）** | 商业游戏 ROM、用户 dump、任何需密钥的内容 |
| **输入** | 合成 NRO（经 G1.4 装载链）、样本清单（款名/来源/许可/预期帧哈希） |
| **输出** | `docs/homebrew-matrix.md`（≥15 款全 ✅）、每款轨迹与差分报告 |
| **边界** | 样本许可不明 → 拒绝入表；单款修复超 3 切片 → 登记"部分兼容"并继续；不达标款必须有根因分析 |
| **异常** | 装载失败按 G1.4 事务性回滚；轨迹分叉定位到首条不一致事件 |
| **验收** | M3 Exit 第 4 项闭合；`scan-assets` 0 findings；双跑确定性；合规白名单 |

### M-G · R3 真实内容验证（外部门禁）

| 项 | 规格 |
|---|---|
| **范围（In）** | 用户改装完成 + 自 dump 资产（按 `m3-user-assets.md`）；真实游戏首帧路径 + 与软件路径差分 |
| **范围（Out）** | 任何第三方 dump、密钥共享、DRM 规避 |
| **输入** | 用户自持资产（本地，绝不入库/CI）；真实命令流 |
| **输出** | 首帧出图 + 差分报告；Vulkan 路径帧时间数据 |
| **边界** | 资产缺失 → 明确阻塞、不猜测；真实命令流触发 v0 语义缺口 → 断言式报错并登记，不静默 |
| **异常** | 改装失败不阻塞 M-A~M-F；按既有 R3 应对缩减到 2D 子集 |
| **验收** | ≥1 款真实游戏首帧出图；差分报告可定位分叉；无任何资产入库 |

---

## 5. 横切验收标准

### 5.1 性能

| 标准 | 判据 | 现有门禁 |
|---|---|---|
| 确定性优先 | 同输入双进程双跑九指标逐位一致；虚拟时钟不得被宿主时钟替代 | `dev-check.py` / smoke 双跑 |
| 整数路径逐位一致 | Clear / 1:1 Blit 双后端帧哈希 `==` | `test_vulkan_backend.cpp` |
| 浮点路径容差 | 插值/混合每通道 `|Δ| ≤ 1`；容差外 FAIL（不得放宽以通过） | M-A 待建 |
| 资源复用 | 连续同尺寸帧不重建 buffer/image（观测计数） | M-A 待建 |
| 超时有界 | fence/编译/解码均有上限（1 s / 0x10000 条） | 已实现 |
| bench 不回退 | `try_resolve_fast ≤ 3.0 ns`、`cpu_dispatch_loop ≤ 50 ns`；其余指标 > 基线 ×1.2 记 WARN | `dev-check.py HARD_BUDGET` |
| 覆盖率不回退 | 行覆盖 ≥84%（当前 84.29%）；编码类 15/15、74 fixture | `coverage.py --min 84` / `wrinkle_tests` |
| 帧时间目标 | M4 目标 ≤16.6 ms（**规划口径，未在本项目实测**） | `project-plan.md` |

### 5.2 安全

| 标准 | 判据 |
|---|---|
| 零资产 | 不读取/嵌入 prod.keys、固件、游戏 dump；`scan-assets.py .` 0 findings |
| 许可合规 | `check-licenses.py docs/deps-license.csv` 0 failures；新增依赖走 ADR + 固定 commit + 上游 LICENSE 复核；核心依赖 ≤15 条红线 |
| 输入校验 | 所有 RHI 几何字段溢出防护、格式/布局白名单、`check_range` 前置、未实现命令显式 Unsupported |
| 内存安全 | RAII（NroProgram / VulkanBackend pimpl）、零悬垂映射、结构体零初始化、半初始化 cleanup 空指针防护、无越界写 |
| 代码加载 | 仅动态加载系统 loader（`vulkan-1.dll` / `libvulkan.so.1`）；不执行下载代码；函数指针位型复制 |
| 可降级 | 无设备/无 loader 明确降级，不产生假阳性通过；错误信息不含敏感值 |
| 可逆性 | `WRINKLE_ENABLE_VULKAN=OFF` 可整块摘除后端，默认构建零外部依赖 |

### 5.3 可维护性

| 标准 | 判据 |
|---|---|
| 零契约分叉 | 两后端解析同一 `rhi::Command`；新增字段同步两实现与测试 |
| 隔离 | pimpl 隔离 Vulkan 类型；函数表宏化；`WRINKLE_HAS_VULKAN` 条件编译边界清晰 |
| 编译期锚点 | 表项计数 `static_assert`、编码器互锁 `static_assert`、事实常量编译期校验 |
| 文档同步 | 每刀更新 `progress-log.md` + 状态表 + ADR；规格文档与实测数字不漂移（基线由脚本生成） |
| 门禁可核对 | `dev-check.py [--with-vulkan]`、`coverage.py --min`、`ctest --preset <四预设>`、双合规脚本输出机器可读 |
| 回归网 | 九帧哈希锚点、轨迹 Record/Replay、74 fixture、双后端多帧序列 |
| 变更流程 | 架构决策走 `docs/adr/`；依赖 tag 必须 `git ls-remote` 核实并固定不可变 commit |

---

## 6. 术语与口径

- **行覆盖率**（`docs/coverage-baseline.md`）≠ **编码类覆盖率**（`docs/cpu-coverage.md`）：前者是 gcov 行执行比例，后者是解释器编码类判定式覆盖，不可互相替代。
- **整数路径** = u32 直接填充/拷贝，要求逐位一致；**浮点路径** = 插值/混合/视口变换，按容差门禁。
- **规划口径** = 本文的估算、配比、目标值（不进 CI、不声称实测）；**实测口径** = 构建/测试/工具输出（须附命令与退出状态）。
- **降级** ≠ **通过**：无设备 SKIP 只表示环境不具备，不代表该路径功能已验证。

## 7. 追踪机制

1. 每刀：`progress-log.md` 登记 → 更新本文 §2 状态 → 复跑 `r-line-migration.md` §4 门禁；
2. 架构决策 → ADR；依赖引入 → `deps-license.csv` + 固定 commit；
3. 规格变更 → 本文版本递增并说明依据；验收数字变更 → 重新生成 `coverage-baseline.md`。

## 8. 诚实边界 / 未验证项

- M-B 的 **CI 真实运行未验证**（本机无 CI）；M-C 的**两项上游 LICENSE 复核未完成**（用户动作）；M-G 依赖用户硬件与资产。
- **驱动阻塞已解除**：2026-11-08 本机 `vkCreateDevice` 崩溃（独立最小程序复现 `0xC00000FD`，与项目代码无关）已于 2026-11-09 恢复；`WRINKLE_VULKAN_DEVICE_TESTS=1` 实测 Clear / Blit 三缩放 / Draw 全部与软件后端逐位一致。该 opt-in 结果**仅代表本机本次环境**，不代表 CI runner（无 GPU 保障）。
- **M-A3 v0 不是 GPU 光栅化**：像素由共享纯函数内部同一个 `SoftwareBackend` 计算，GPU 只执行 staging→dst 传输与读回；`depth_test` 开启显式 Unsupported。真 GPU 光栅化、VkImage 全布局、zeta 回传、浮点容差门禁均属 M-A2 后续规格（阈值每通道 ≤1 为**规划口径**，需在真实路径校准后固定，不得为通过而放宽）。
- 本机 `vulkaninfo` 安装来源、CI runner 的 Vulkan 可用性、macOS/Clang 覆盖率路径均未核实。
- 本文不承诺工期；所有"验收标准"是判据，不是已达成结论。
