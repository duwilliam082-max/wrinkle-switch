# yuzu 源码实证分析报告

> 样本：Eden Emulator（yuzu 直系 fork），commit `989768aa46720e3fcab9e2111e3ddd70819c382b`（2026-10-19）
> 落盘：`d:/wrinkle-switch/third_party/reference/eden/`（**只读参考，不参与任何构建**）
> 日期：2026-10-21
> 配套文件：`docs/deps-license.csv`（依赖与许可证矩阵）
> 目的：用实测数据校正 `docs/feasibility.md` 与 `docs/project-plan.md` 中的估算与假设

---

## 1. 样本说明：为什么它不是"原版 yuzu"

| 项 | 结果 |
|---|---|
| GitHub 官方/镜像可用性 | **不可用**。实测 `git ls-remote https://github.com/yuzu-emu-mirror/yuzu` 返回 `remote: Repository unavailable due to DMCA takedown. See the takedown notice for more details: https://github.com/github/dmca/blob/master/2026/03/2026-03-27-nintendo-2.md`，HTTP 403 |
| 采用的替代样本 | `https://git.eden-emu.dev/eden-emu/eden`（自托管 Forgejo/Gitea 实例），可正常克隆 |
| 样本性质 | yuzu 直系 fork，含社区两年多的演进（如 HEAD 提交即为 "Multithreading refactor"），**已偏离 2024-03 停更时的原版 yuzu** |
| 样本许可证 | **GPL-3.0-or-later**（`LICENSE.txt` 抬头为 GNU GPL v3；`core/core.h` 等文件 SPDX 标注 `GPL-3.0-or-later`，部分 Citra 遗留文件标注 `GPL-2.0-or-later`） |
| 后续可选动作 | 尝试从 Software Heritage 等第三方存档获取 2024-03 原版快照做对照（非必需） |

> ⚠️ **重要校正**：参考样本是 **GPL-3.0-or-later**，比原先假设的 GPLv2+ 更严格。这加强了"必须自研主体 + 宽松许可 + 严格隔离"的结论。
>
> ℹ️ 该样本已普遍采用 **SPDX 文件头 + `LICENSES/` 目录** 的合规做法，本项目应直接沿用这套机制（事实上也是行业最佳实践）。

---

## 2. 体量全景（实测）

统计口径：`src/` 下所有 `.c/.cc/.cpp/.h/.hpp` 文件行数（含注释与空行）。

| 模块 | 文件数 | 行数 | 说明 |
|---|---:|---:|---|
| core | 1,195 | **231,270** | 含 HLE、文件系统、Loader、Kernel、加密、arm 抽象等（详见 §2.1） |
| src/core 根目录 | 26 | 5,893 | `core.cpp` 829、`memory.cpp` 875、`memory.h` 452、`core.h` 331、`constants.cpp` 329 等 |
| └ hle | 925 | 116,476 | 其中 `hle/service` 337 个 `.cpp`、**352 个服务实现类** |
| └ file_sys | 135 | 91,311 | 其中 **73,436 行是内嵌字体数据**（见 §6.3），真实逻辑仅 **17,875 行** |
| └ file_sys/system_archive/data | 12 | 73,436 | 内置字体系统档案（危险资产，见 §6.3） |
| └ arm | 27 | 6,702 | CPU 接口层（`dynarmic_interface`、`cpu_manager` 等） |
| └ loader | 18 | 2,702 | NRO/NSO/NCA/XCI 等加载器 |
| └ internal_network | 12 | 2,020 | |
| └ debugger | 7 | 1,683 | GDB stub 等 |
| └ crypto | 12 | 1,980 | `key_manager.cpp` 997 行为主 |
| └ memory | 5 | 1,842 | 仅金手指 cheat VM，真正的内存子系统在根目录 `memory.h/.cpp`（见 §5） |
| video_core | 354 | **90,874** | `maxwell_3d.h` 3,279 行、`renderer_vulkan`、`renderer_opengl`、`textures`、`texture_cache`、`host_shaders` 等 |
| dynarmic（内嵌） | 418 | **79,985** | vendored JIT 库 |
| shader_recompiler | 235 | **40,430** | 前端 maxwell + IR + 三个后端（`spirv` / `glsl` / `glasm`） |
| yuzu（Qt 前端） | 184 | 30,688 | UI |
| audio_core | 210 | 27,607 | |
| common | 151 | 21,286 | 基础设施 |
| hid_core | 135 | 17,418 | |
| input_common | 57 | 13,365 | |
| android | 14 | 4,819 | |
| qt_common | 49 | 5,843 | |
| frontend_common | 15 | 2,054 | |
| network | 12 | 2,704 | |
| web_service | 9 | 537 | |
| yuzu_cmd | 11 | 1,212 | |
| tests | 15 | **1,787** | **仅 14 个测试文件**（见 §7） |
| dedicated_room | 2 | 365 | |
| yuzu_room_standalone | 2 | 14 | |
| **合计** | **3,068** | **572,258** | |

### 2.1 去掉"水分"后的真实逻辑体量

```
总行数                        572,258
− vendored dynarmic           −79,985
− 内嵌字体数据（非逻辑）      −73,436
= 真实模拟器逻辑            ≈ 418,837 行
```

其中占比：

| 部分 | 行数 | 占真实逻辑 % |
|---|---:|---:|
| GPU（video_core + shader_recompiler） | 131,304 | **31.3%** |
| HLE 服务 | 116,476 | **27.8%** |
| UI / CLI / 前端适配器 | ~44,600 | 10.6% |
| 输入 / HID | 30,783 | 7.3% |
| 音频 | 27,607 | 6.6% |
| common 基础设施 | 21,286 | 5.1% |
| Kernel / 内存 / CPU 抽象 / Loader / 加密 | ~28,000 | 6.7% |
| 其余（network、web_service、room 等） | ~18,700 | 4.6% |

> **结论 1**：GPU + 着色器 + HLE 服务三者合计约 **59%** 的真实逻辑量，证实了"GPU 管线是咽喉"的判断，同时说明 **HLE 服务的成本被严重低估**（它是第二大块，27.8%）。
>
> **结论 2**：UI 层占 10.6%（44.6k 行），是本项目通过"headless + 插件化前端"可以直接省掉的最大一坨。

---

## 3. 模块依赖矩阵（实测 include 计数）

行 = 发出 include 的模块，列 = 被 include 的目标模块。

| From ↓ / To → | common | core | video_core | shader_recomp | audio_core | hid_core | input_common | network | frontend_common |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| common | — | 4 | 2 | 0 | 0 | 0 | 0 | 5 | 0 |
| **core** | 1073 | — | **37** | 0 | **20** | **90** | 0 | 11 | 8 |
| **video_core** | 581 | **59** | — | **43** | 0 | 0 | 0 | 0 | 0 |
| **shader_recompiler** | 200 | **0** | **0** | — | 0 | 0 | 0 | 0 | 0 |
| audio_core | 172 | **75** | 0 | 0 | — | 0 | 0 | 0 | 0 |
| hid_core | 118 | **102** | 0 | 0 | 0 | — | 0 | 0 | 0 |
| input_common | 98 | 0 | 0 | 0 | 0 | 0 | — | 0 | 0 |
| network | 21 | 0 | 0 | 0 | 0 | 0 | 0 | — | 0 |
| frontend_common | 40 | 22 | 0 | 0 | 0 | 0 | 0 | 0 | — |

**解读**

1. **`common` 是真正的万恶之源**：所有模块都重度依赖它（core 1,073 次、video_core 581 次）。它是"隐式全耦合"的载体 —— 任何 `common` 改动影响全局。
2. **`core ↔ video_core` 双向依赖**（core→vc 37，vc→core 59）：这是"GPU 后端不可替换"的结构性原因，与 D3 的判断一致，现已量化。
3. **`audio_core` → `core` 75 次、`hid_core` → `core` 102 次**：音频与输入不是"外设插件"，而是深度嵌入 core —— 要插件化必须切断这条边。
4. **`shader_recompiler` 是一个孤立的干净 island**（只依赖 `common`）：**这是全仓库最值得借鉴的结构范例**，也说明"IR + 可插拔后端"的设计在实践中是可行的 —— 它已经有 `spirv`/`glsl`/`glasm` 三个后端共存。
5. 好消息：除 core 与 video_core 之外，几乎没有其他双向环。解耦的**最小切分点很明确**：切断 `core ↔ video_core`、`audio_core → core`、`hid_core → core` 三条边即可获得一个可插拔架构。

---

## 4. 耦合热点 Top（按被引用文件数）

| 被引用文件数 | 头文件 | 性质 |
|---:|---|---|
| 875 | `common/common_types.h` | 基础类型（合理，但意味着所有 TU 都会重编） |
| 294 | `core/core.h` | **Core::System 类型本身** |
| 276 | `common/assert.h`、`common/logging.h` | 全局设施 |
| 219 | `core/hle/service/service.h` | HLE 框架 |
| 206 | `common/settings.h` | **全局配置单例** |
| 140 | `core/hle/result.h` | 错误码 |
| 137 | `core/hle/service/cmif_serialization.h` | IPC 编解码 |
| 130 | `core/hle/service/cmif_types.h` | IPC 类型 |
| 125 | `common/common_funcs.h` | 杂项工具（危险信号：什么都往里塞） |
| 122 | `common/bit_field.h` | 位域（可用标准位操作/生成代码替代） |
| 99 | `core/hle/kernel/k_process.h` | Kernel 进程 |
| 86 | `common/container/unordered_map.h` | 兼容性别名（已几乎无用） |
| 80 | `shader_recompiler/.../impl.h` | 着色器翻译实现聚合头 |
| 79 | `core/hle/service/ipc_helpers.h` | IPC helper |
| 74 | `core/core_timing.h` | **时序/时钟中枢** |
| 70 | `core/hle/service/server_manager.h` | 服务注册中枢 |

**关键校正（推翻原假设）**

| 原假设 | 实测 | 修正结论 |
|---|---|---|
| "Core::System 是全局单例，到处 `GetInstance()`" | `Core::System::GetInstance` 出现 **0 次**；`GetInstance` 仅出现在 22 个文件；而 **`Core::System&`/`*` 形式出现 2,360 次**，817 个文件引用 `Core::System` | 它**不是**全局单例访问模式，而是"**传引用式上帝对象**" —— 每个类都持有 `Core::System&`，这比单例更糟：编译期就把所有模块的类型面绑在一起，单元测试必须 mock 整个 System |
| "`common/` 有大量自研容器可被标准库取代" | `common/container/` 只剩 2 个别名文件，各 10 行 | 该假设**已过时**（已被清理）。真实残留的技术债是：`tree.h`(622)、`intrusive_list.h`(492)、`intrusive_red_black_tree.h`(482)、`fixed_point.h`(535)、`settings.h`(881，全局配置)、`host_memory.cpp`(705)、`thread.cpp`(666) ≈ **3.4k 行** |

> **由此修正 D1 的治理目标**：重点不是"消灭单例"，而是"**消灭宽接口**"—— 把 `Core::System&` 拆成窄接口切片（依赖切片注入），并把 `common/settings.h` 这类全局配置改为显式配置对象。

---

## 5. CPU / 内存 / Kernel 的真实结构（重要发现）

| 事实 | 数值 | 影响 |
|---|---|---|
| 内存子系统本体 | `src/core/memory.h` 452 行 + `memory.cpp` 875 行 = **1,327 行** | **远小于预期**。内存子系统不是"大工程"，应当**在 M1 就完成**（降低后续风险） |
| 另有 `guest_memory.h`(189)、`device_memory*.h`(243)、`device_memory_manager.h`(188) | 约 620 行 | 已存在"guest/host 内存分离"与"设备内存管理"的雏形，可作架构参考 |
| CPU 抽象层 | `core/arm` 6,702 行 + `cpu_manager.cpp`(172)/`.h`(87) | 已存在 `ARMArmInterface` 式的 CPU 接口，直接印证了我们的 `ICpuBackend` 设计；V0 绑定 dynarmic 的可行性得到实证支持 |
| System 实现本身 | `core.cpp` 829 行 + `core.h` 331 行 | 上帝对象本体其实不大 —— 它大的是**接口面**（被 294 文件 include），不是实现 |
| 时序中枢 | `core_timing.h`(140) + `core_timing.cpp`(276) | 集中度高，是"确定性模式/虚拟时钟"改造的天然切入点 |
| Kernel / HLE 本体 | `hle` 116,476 行（含 service 352 个类） | 最大块的真正来源，且高度同质 → 非常适合 **数据表 + 反射 + 代码生成** 压缩 |

> **结论 3**：最贵的东西不是"技术最深的"，而是"最重复的" —— HLE 服务（352 个类、27.8% 逻辑量）才是压缩性价比最高的目标。这为"数据驱动 + 反射/生成"的技术选型提供了最强实证依据。

---

## 6. 可复用性：实测映射到 L0~L3 四层

### 6.1 L3 数据表层（最高 ROI，实测数据）

| 资产 | 位置 | 规模 | 重述难度 | 价值 |
|---|---|---:|---|---|
| Maxwell GPU 寄存器与结构体定义 | `video_core/engines/maxwell_3d.h` | 3,279 行 / **262 个 struct·enum·union** | 低 | ★★★★★ |
| Maxwell ISA 翻译实现 | `shader_recompiler/frontend/maxwell/**` | 40,430 行中相当部分 | 中高 | ★★★★★ |
| GPU 引擎其余部分 | `video_core/engines/*`（`fermi_2d.h` 323、`puller.cpp` 278、`maxwell_dma.cpp` 317、`converter.cpp` 1,151） | — | 中 | ★★★★ |
| 密钥管理与派生 | `core/crypto/key_manager.cpp` | 997 行 | 中（**只取槽位与算法名，密钥值绝不入库**） | ★★★★ |
| 文件格式加载器 | `core/loader/*`（NCA/NSO/NRO/XCI 等） | 2,702 行 | 中 | ★★★★ |
| IPC 编解码框架 | `core/hle/service/cmif_serialization.h`、`cmif_types.h`、`ipc_helpers.h`、`server_manager.h` | ~1,000 行 | 中（但其**设计思想**比代码更有价值） | ★★★★ |
| 控制流结构化算法 | `shader_recompiler/frontend/maxwell/structured_control_flow.cpp` | 905 行 | 高（算法性强，宜自研） | ★★★ |
| 常量与硬件属性 | `core/constants.cpp`(329)、`hardware_properties.h`(38) | ~370 行 | 低 | ★★★ |

### 6.2 L1 / L2 参考与协作层

| 资产 | 备注 |
|---|---|
| 三个着色器后端（spirv / glsl / glasm） | **架构范例**：证明"IR + 多后端"可行；本项目只需 SPIR-V 一条路，直接省掉 glsl(用于 GL) 与 glasm(NVIDIA GL 汇编)两套后端 |
| `dynarmic`（0BSD） | 79,985 行，可直接作为 V0 后端，省下 JIT 初期 6~12 人月 |
| `tree.h` / `intrusive_*` / `fixed_point.h` | 有 Kernel 语义价值，但本项目应以标准容器 +slot map 重写 |
| `core_timing` | 参考其"集中式时序"思想用于虚拟时钟设计 |

### 6.3 L0 明确禁止搬运（实测发现）

| 资产 | 规模 | 为何禁止 |
|---|---:|---|
| **内嵌字体系统档案** `core/file_sys/system_archive/data/font_*.cpp` | **73,436 行 / 12 个文件** | 这是把**主机厂商的系统档案数据**以 C++ 数组形式内嵌进源码 —— 是最典型的、直接来源于主机方的版权资产。**绝不可搬运、不可重述、不可复用**，本项目必须改为"用户提供系统档案"的加载路径 |
| Qt 前端 `src/yuzu` 30,688 行 + `qt_common` 5,843 行 | 36,531 行 | 与技术目标无关，且 Qt 授权 LGPL/GPL；本项目用可插拔插件替代 |
| `common/settings.h` 全局配置 | 881 行 | 全局可变单例，是确定性与可测试性的敌人 |
| 游戏特化分支与 hack | 散落各处 | 无第二来源验证，搬运等于搬运未知责任 |

> **结论 4（方法论边界的重要修正）**：并非所有"数据表"都可搬运。判定标准应是：**该数据是否服务于"互操作性"（ interoperate with 用户自持主机数据的格式/协议字段）**。格式字段、寄存器位、IPC 命令号满足；而"复刻主机方的系统档案内容"不满足 —— 它替代的是应由用户提供的资产，而不是描述资产的格式。

### 6.4 修正后的四层占比（实测）

| 层 | 实测估算 | 说明 |
|---|---:|---|
| L3 数据表化 | ~15%（约 65k 行等价物） | GPU 寄存器、ISA、格式、常量 |
| L2 标准算法 | ~5% | 加密、哈希、压缩（有公开标准来源） |
| L1 行为语义参考 | ~35% | HLE 语义、管线语义 —— 需第二来源交叉验证 |
| L0 废弃/禁止搬运 | **~45%** | 其中 **内含 12.8%（73k 行）为禁止搬运的厂商数据资产**，UI 层 10.6% 可整体省去 |

---

## 7. 工业级现状：测试缺口（最刺眼的实测数据）

| 指标 | 实测 |
|---|---|
| 测试文件数 | **15 个**（其中 14 个 `.cpp`） |
| 测试代码行数 | **1,787 行** |
| 占真实逻辑体量比 | **0.43%**（1,787 / 418,837） |
| 覆盖分布 | 绝大多数为 `common/` 单元工具（bit_field、cityhash、container_hash、fibers、host_memory、param_package、range_map、ring_buffer、scratch_buffer、unique_function），仅 4 个涉及 core/video_core/input_common（`core_timing`、`network`、`calibration`、`memory_tracker`） |
| **缺失** | 无任何着色器黄金测试、无 IPC/服务返回值黄金测试、无格式解析器模糊测试、无确定性回放测试、无性能基准套件 |

> **结论 5**：这是本项目**最大的差异化机会**，也是最重要的一条修正。
> yuzu/Eden 之所以回归频繁、修 A 坏 B，结构性原因就是缺乏回归网。**"工业级"不是锦上添花，而是本项目能否比前人做得更好的唯一硬杠杆**。
> 因此建议：把工具链与测试体系的优先级**提前到 M1 与 M2 之间**，而不是按原计划放在 M5。

---

## 8. 依赖与许可证要点（详见 `docs/deps-license.csv`）

| 项 | 实测 |
|---|---|
| 依赖条目数 | `cpmfile.json` 中 **44 条**（含 `-ci` 变体），另有 `externals/` 内置目录 12 个 |
| 依赖管理方式 | CPM（CMake Package Manager）+ hash 锁定 + patch —— 做法较好，可借鉴 |
| 主体许可证 | **GPL-3.0-or-later**（更高传染性，见 §1） |
| 高风险依赖 | **FFmpeg**（LGPL-2.1+ / GPL-2+ 依构建配置）、**libusb**（LGPL-2.1）、**quazip**（LGPL-2.1）、**reshade**（非标准许可）、**MoltenVK**（Apache-2.0，可接受）、**boost**（BSL-1.0，可接受但极重） |
| 未知许可 | `lagoon`、`zbic`、`linkernsbypass`、`tzdb/nx_tzdb` —— 用途与许可均待复核 |
| good practice | 已使用 SPDX 文件头 + `LICENSES/` 目录 + REUSE 风格，本项目应直接沿用 |

**给本项目的直接建议**

1. **默认不链接 ffmpeg**（改由用户在需要时才启用，或以外部进程/插件边界隔离 LGPL）。
2. **libusb / quazip 只做可选插件**（动态链接 + 独立目录）。
3. 依赖数量上做减法：样本 44 条依赖是"历史累积"结果；新项目应以"最小依赖 + 可选插件"为原则，初期控制在 **15 条以内**。
4. 采用同样的 **CPM + hash 锁定 + patch** 机制以保证可复现构建。

---

## 9. 对可行性报告的修订清单

| # | 原判断 | 修订后 | 依据 |
|---|---|---|---|
| A1 | 参考样本 GPLv2+ | **GPL-3.0-or-later**，传染性更强 | `LICENSE.txt` 抬头、文件 SPDX |
| A2 | `Core::System` 是全局单例 | 是"**传引用式宽接口**"（`Core::System&` 2,360 次，GetInstance 0 次） | 符号计数 |
| A3 | `common/` 有大量自研容器 | 已基本清理；残留技术债约 3.4k 行 | `common/container/` 仅 2×10 行 |
| A4 | GPU + shader 是首要咽喉 | **确认**，且应加上 **HLE 服务**为第二大成本 | 占比 31.3% vs 27.8% |
| A5 | 数据表化是可复用主力 | 需加**边界条件**：不能搬运"复刻主机方档案内容"的数据 | 73,436 行字体数据 |
| A6 | 测试是配套工作 | **测试/工具链是核心差异化杠杆**，需前置到 M1~M2 之间 | 测试仅占 0.43% |
| A7 | 工作量：商业可玩 40~62 人月 / 1.0 60~80 人月 | 需**上调**（见 #10） | LOC 交叉校验 |
| A8 | C++26 矩阵/C++23 fallback 策略 | **不变**（本报告的实测不改变该结论） | — |

---

## 10. 工作量修订（LOC 交叉校验）

**交叉校验方法**：真实逻辑体量 ≈ 418,837 行。若按"带完整测试的高复杂度系统代码"每人月 300~600 有效 LOC 计，全量复刻约需 **700~1,400 人月**。但我们**不追求 LOC 等价**，原因是：

| 可省项 | 行数节约 |
|---|---:|
| 着色器后端口令：glsl + glasm 两个后端不再实现 | ~15k~25k |
| UI 层（Qt 前端 + qt_common + android） | ~41k |
| 只做 Vulkan 单一渲染后端（对比 renderer_opengl + vulkan） | ~15k~25k |
| HLE 采用数据表+生成（对比手写 352 个服务类） | 压缩 50%~70%（约 60k~80k） |
| 放弃 built-in room / web_service / discord 等非核心功能 | ~6k |
| 不搬运厂商数据资产 | 73k（本来就不该搬运） |

**修订后的估算**（3~5 人核心团队，含设计/实现/测试/文档）：

| 阶段 | 原估 | **修订** | 主要依据 |
|---|---:|---:|---|
| M1 地基 + 内存 | 3~4 | **4~6** | 内存子系统本体仅 1.3k 行，便宜；但三编译器 CI + 合规门禁耗时 |
| M2 CPU + Kernel | 4~6 | **8~14** | Kernel/HLE 边界、虚拟时钟、多线程开销被低估 |
| M3 GPU + 着色器 + RHI | 4~7+8~14+10~16 | **18~30** | 单块占比 31.3%，且是全项目成败咽喉 |
| M4 HLE + 音频 + 输入 | 6~10+3~5 | **14~24** | 352 个服务类的规模被严重低估（27.8%），即便数据表化也有大量边缘行为 |
| M5 工具链 + 插件 + RPC + 测试矩阵 | 4~6+2~4+3~5 | **10~18** | 因测试体系前置且必须达到工业级门槛，成本高于原估 |
| **合计到 M5** | 40~62 | **54~92** | |
| **1.0 工业级发布** | 60~80 | **70~110** | |

> **现实约束**：若核心团队为 3 人全职，取中位 ~90 人月计，**从零到 1.0 约需 30 个月（2~3 年）**。这与"3 年形成可用社区"的定位一致，但务必写进 README 与治理文档 —— **避免把本项目理解为"几个月能出活的重写"**。

---

## 11. 给项目计划的直接行动建议（修订项）

1. **把虚拟时钟（`core_timing` 等价物）前置到 M1**：确定性回放的一切前提都在"集中式时序"上，而这恰是 yuzu/Eden 只有集中入口、却没有可注入时钟的地方。我们的优势是可以一开始就把 `IScheduler` + 虚拟时钟做成唯一时间源。
2. **M2 与 M3 之间插入一个"工具链最小可用"里程碑**（Record + Trace + 差分），让 GPU/HLE 开发从第一天就跑在回归网上，而不是最后补。
3. **`ICpuBackend` 的设计直接参考 `core/arm/*_interface.h` 的实际形态**（已验证可行的接口模型），不要从零臆想。
4. **模块解耦的最小切分点锁定为三条边**：`core ↔ video_core`、`audio_core → core`、`hid_core → core`；目标架构可参考 **shader_recompiler 的 island 结构**（它已经是"只依赖 common"的干净模块）。
5. **`shader_recompiler` 的多后端结构是本项目 RHI 设计的直接模板**，且我们只需保留 SPIR-V 一条路即可。
6. **明确写入原则：禁止任何形式的主机厂商档案数据内嵌**（由用户提供系统档案），并在 CI 增加"大数组/大文件"扫描门禁。
7. **依赖预算：初期 ≤ 15 条依赖**，ffmpeg / libusb / quazip 一律设为可选插件。
