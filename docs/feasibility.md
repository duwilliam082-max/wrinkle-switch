# 技术可行性评估报告

> 项目代号：**Wrinkle26**（拟定）
> 目标：基于 C++26 构建全新、解耦、性能优先、工业级、开放性强的独立开源 Nintendo Switch 模拟器
> 报告版本：**v0.2**（已由《yuzu 源码实证分析报告》`docs/yuzu-analysis.md` 校正；带 🔬 标记处为实证替换过的内容）
> 日期：2026-10-21
> 免责声明：本报告中的法律部分为工程性风险判断，**不构成法律意见**；正式立项前应复核。
>
> 🔬 实证样本：Eden Emulator（yuzu 直系 fork）commit `989768aa`（2026-10-19），3,068 文件 / 572,258 行；去掉 vendored dynarmic 与内嵌字体数据后"真实逻辑量"≈ 418,837 行。

---

## 0. 摘要与结论（TL;DR）

| 评估维度 | 结论 | 置信度 | 主要依据 |
|---|---|---|---|
| 技术可行性 | **可行**，但必须以"新主体 + 混合复用"方式实施，而非 fork 后改造 | 高 | C++26 已定稿；C++ 生态已有十年以上的主机模拟器工程先例 |
| C++26 可用性 | **可用于构建新项目，但必须"分层用语言"**：热路径保守、工程层激进、争议特性禁用 | 高 | C++26 于 2026-03-28 发布（N5046）；编译器支持不均衡，Contracts 存在标准争议 |
| yuzu 代码可复用性 | **代码层低、知识层中高、数据表层高** —— 复用价值集中在"事实性数据"而非"源码文本" | 中（阶段二实证提升） | yuzu 主体 GPLv2+，`Core::System` 等耦合病灶明确 |
| 工作量 | 🔬 实证校正后：累计到 M5 ≈ **54~92 人月**；工业级 1.0 ≈ **70~110 人月**（3~5 人核心团队；3 人全职约需 30 个月） | 中 | 见第 5 章 + `yuzu-analysis.md` §10 |
| 法律与生存性 | **最高优先级风险**。GPLv2+ 传染性 + 2024 年 yuzu 关停 + 2026 年 fork 遭 DMCA，决定本项目必须自研主体、宽松许可、实体资产零收录 | 高 | 见第 7 章 |
| 综合建议 | **Go，但附 5 项 Go/No-Go 门禁条件**（见 0.2） | 高 | — |

### 0.1 一句话判断

> 用 C++26 重写一个"像 yuzu 一样能跑 Switch 游戏"的模拟器，**技术上限没问题，瓶颈在工程组织与法律边界**。
> 真正的风险不是"能不能写出来"，而是：**① 能否把巨型状态机（Kernel + HLE + GPU）做成可测试、解耦、可回归的工程体；② 能否在不继承 yuzu GPL 代码与历史包袱的前提下，把"事实性知识"干净地移植过来。**

### 0.2 Go/No-Go 门禁条件（任一不满足则回到规格阶段）

1. **工程基线**：Git 仓库 + REUSE 合规 lint 门禁已运行，提交即被许可标注检查。
2. **许可边界已书面确定**：主仓库 `MIT OR Apache-2.0`，任何 GPL 引用资产隔离在 `third_party/reference/` 并经 `REUSE.toml` 标注，**且不链接进可执行体**。
3. **核心人力**：至少各有 1 名具备 JIT/编译器后端经验与 GPU/图形管线经验的贡献者 —— GPU 管线是项目成败的咽喉。
4. **工具链锁定**：CI 三平台（Windows MSVC / Linux GCC 16 / Linux Clang）至少一条变绿，headless 模式可启动。
5. **法律复核**：针对"数据表化重述"这一方法论本身，完成一次外部或专业复核。

---

## 1. 评估背景与已核实外部事实

以下事实来自 2026-10 的联网检索核实，是本报告推理的公共基础。**阶段二会用实证数据替换掉所有"认知型"判断。**

### 1.1 C++26 状态

| 事实 | 数值 / 结论 | 来源线索 |
|---|---|---|
| 发布 | C++26 由 WG21 于 **2026-03-28** 正式发布（shipped） | Herb Sutter：March 2026 London Croydon trip report；当前工作修订 **N5046** |
| 投票 | 全体会议表决**非一致通过**，主要争议为 **Contracts** | 同一篇 trip report |
| GCC | **GCC 16.1（2026-04）** 支持最完整：reflection（部分）、`std::simd`、`std::execution`、Contracts（experimental） | cppreference C++26 compiler support 表；多篇社区综述 |
| Clang / libc++ | reflection 正在实现；多条 paper 处于 partial 状态 | cppreference 修订记录（2026-04 的 LLVM commit 记录） |
| MSVC / STL | 部分支持（约 19.51 级） | cppreference compiler support 表 |
| 第三方参考实现 | NVIDIA **stdexec**、Meta **libunifex** 已在 GCC/Clang 上生产可用 | CppCon 2026 综述报道 |

**工程推论**：C++26 "可用"，但**编译器成熟度呈阶梯分布**（GCC > Clang > MSVC）。本项目必须把语言特性分层使用（见第 3 章），并把"C++23 必须可编译"作为**降级必要条件**写入 CMake 与 CI。

### 1.2 yuzu 生态现状

| 事实 | 数值 / 结论 |
|---|---|
| 许可证 | 原 yuzu 主体为 **GPL-2.0-or-later**（2023 年由 GPLv3+ 重新授权）；🔬 **实证样本（Eden）为 GPL-3.0-or-later**（`LICENSE.txt` 抬头为 GPL v3，源码 SPDX 标注一致）——传染性更强 |
| 停更 | **2024 年 3 月**，因 Tropic Haze LLC 与任天堂达成和解（报道约 240 万美元），官方仓库下线 |
| 🔬 GitHub 可用性 | **已下架**：实测 `git ls-remote https://github.com/yuzu-emu-mirror/yuzu` 返回 `Repository unavailable due to DMCA takedown`（2026-03-27 Nintendo 通知），HTTP 403；只能从非 GitHub 托管处获取 |
| 后续 fork | Eden、Citron、Sudachi 等活跃；**2026 年 2 月** 部分 fork 收到 DMCA 通知，站点一度被中断 |
| Ryujinx / Ryubing | 2024 年 10 月原项目停更；社区续作 Ryubing 处于**维护模式**，2026 年 2 月主开发者退出 |
| 源码可获取性 | 通过社区镜像 / fork 仍可获取（本项目第二阶段执行） |

**工程推论**：

- 官方仓库下线意味着**上游供应链断裂** —— 本项目不应把任何 fork 当作"上游依赖"，只能作为**一次性参考快照**。
- 2026 年 2 月 DMCA 事件说明：**fork 身份不等于安全**。只有主体具备独立著作权（自研代码 + 宽松许可 + 无 key/固件/版权素材），才有长期存活可能。

### 1.3 依赖许可证（初步）

| 组件 | 许可证 | 处置倾向 | 置信 |
|---|---|---|---|
| **dynarmic**（ARMv8 动态重编译器） | **0BSD / ISC 一类极宽松许可** | 可作为参考实现甚至可选 CPU 后端（需以实际 `LICENSE.txt` 复核） | 中高 |
| Ryujinx / Ryubing | **MIT**（历史事实） | 作为**交叉验证参考**（许可证友好），同样只取"行为知识" | 中（需复核当前 fork 的 LICENSE） |
| switchbrew 资料 | 社区 wiki（文档性事实） | 硬件 / 协议资料的**首选来源** | 中（需逐页确认） |
| Vulkan-Headers | Apache-2.0 | 可用 | 高 |
| SPIRV-Tools / SPIRV-Headers | Apache-2.0 | 可用 | 高 |
| fmt | MIT | 可用 | 高 |
| OpenSSL | Apache-2.0 | 可用（署名 + NOTICE） | 高 |
| FFmpeg | LGPL / GPL（依构建选项） | 需按构建配置门禁，二阶段明确清单 | 中 |
| Qt 6 | LGPLv3 / GPL / 商业 | **降级为可选插件**，且必须动态链接 | 高 |
| **完整清单** | — | **阶段二产出 `docs/deps-license.csv`** | — |

---

## 2. yuzu 代码可复用性评估

> 方法论：**不把 yuzu 当作"代码来源"，只把它当作"世界知识的载体"。**
> 复用分级的唯一判据是 —— 这一处属于**创意表达**（受版权保护的源码文本与结构），还是**事实信息**（硬件行为、协议字段、标准算法定义；后者通常不受表达形式的限制）。

### 2.1 四层分级模型

| 级别 | 名称 | 定义 | 处置 | 预估占比（阶段二校正） |
|---|---|---|---|---|
| **L3** | **数据表化资产** | 硬件/协议**事实**：寄存器偏移与字段、格式魔数与布局、服务名与 IPC 命令 ID、密钥派生槽位与算法描述、着色器 ISA 译码表 | **以纯数据表 / 代码生成形式自研重写**，写入 `src/data/`；不复制源码文本，只重述事实。产物随主体 MIT 许可 | 体量小但价值最高（约 15% LOC 等价物，却贡献最大的调试成本节省） |
| **L2** | **标准算法** | AES-XTS、SHA-256 / HMAC / CMAC、ZSTD / LZ4、CRC 表、ASTC / BCn 解码数学定义 | **依据公开标准 / RFC 重写**，禁止照抄 yuzu 实现 | ~10% |
| **L1** | **行为语义** | HLE 服务返回码与行为时序、GPU 3D 管线与 vertex attrib 语义、shader clamping 与浮点特殊值行为、Applet 与调度协作 | **以 MIT 许可的 Ryujinx + switchbrew 文档为主，yuzu 仅用于差异对照**；差异打成 fixture 归档 | ~35% |
| **L0** | **废弃重写** | `Core::System` 宽接口、Qt 前端、old-style `externals/`、弥漫的平台 `#ifdef`、游戏特化 hack 分支、**以及内嵌的厂商系统档案数据** | **不复用**。这些正是本项目存在的理由 | 🔬 ~45% |

> 🔬 **实证修正后的四层占比**：L3 ≈ 15%、L2 ≈ 5%、L1 ≈ 35%、L0 ≈ **45%**。
> 其中 L0 内部含两笔"看得见的便宜"：① **UI 层 ~44.6k 行（10.6%）** 可被 headless + 插件前端整体省去；② **12.8%（73,436 行）是禁止搬运的内嵌字体系统档案** —— 它提醒我们："数据表化"必须有限定条件，见 §2.2 与 §7.3 的边界讨论。

### 2.2 分层复用清单（🔬 已实证校正）

#### L3 数据表层 —— 优先抽取，最高 ROI

| 资产 | 存在形式 | 处置 | 为什么相对安全 |
|---|---|---|---|
| NCA / PFS / HFS0 / RomFS / XCI / NSP / NCZ 布局 | 结构定义、魔数、字段偏移 | 自研声明式 schema → 代码生成 | 数据格式是**事实**，其表达方式由打包工具而非模拟器发明 |
| IPC 服务名 / 端口名 / 命令 ID（CMIF / HIPC / TIPC 字段） | 字符串 + 数字映射表 | YAML / CSV 数据表 + 反射注册 | 端口名与命令号是**互操作性必需的事实标识符** |
| Maxwell GPU 寄存器（3D / M2MF 等 engine） | 偏移 → 字段 → 行为映射 | 数据表 + 生成式访问器 | 硬件 I/O 映射属于事实，类似公开的寄存器头文件 |
| Maxwell 着色器 ISA 译码表（opcode → 操作数 → 语义） | 查表 + bitfield | 生成式译码器与数据表分离 | ISA 定义本身是 silicon 事实 |
| 加解密算法参数 / 密钥派生槽位 / keyblob 结构 | 常数表 + 算法名 | **算法名与槽位编号入表；密钥值绝不入库** | 算法参数关系到互联互通，属事实类信息 |
| ASTC / BCn / ETC 常量表 | 数学定义 | Khronos 标准文档重写 | Khronos 标准公开可得 |

> ⚠️ 红线：**密钥（prod.keys / title.keys / master key）、固件（exefs / prodinfo）、游戏 dump、图标与封面，一律不得入库、不得进 CI、不得进 Release。**
> 文档只描述"用户自持 dump"流程，且不得链接任何提供上述资产的站点。

#### L2 算法层 —— 按标准重写

| 算法 | 依据来源 | 备注 |
|---|---|---|
| AES-128-XTS / AES-CTR / CBC | NIST SP 800-38E / 38A + FIPS-197 | 或以 OpenSSL 作为可选 crypto provider |
| SHA-256 / HMAC / CMAC | FIPS-180-4 / RFC 2104 / NIST SP 800-38B | OpenSSL 优先 |
| ZSTD / LZ4 | RFC 8878 / LZ4 frame format | 直接依赖官方 BSD 库 |
| CRC-32 / CRC-16 家族 | 标准多项式定义 | 自行实现，避免照搬特定仓库实现 |
| float16 / bfloat16 / 11-11-10 转换 | IEEE-754 | 与 `std::simd` 向量化路径天然配合 |

#### L1 行为语义层 —— 交叉验证为主

| 领域 | 为什么难 | 交叉验证策略 |
|---|---|---|
| HLE 服务错误码 / 边缘行为 | 数百个服务进程，多数可 stub，但边缘返回码决定某些游戏是否卡死 | 建立 `tests/golden/services/*.csv` fixture，以 Ryujinx 行为 + switchbrew 文档 + 真机参考共同验证 |
| GPU 管线语义（blend / vertex attrib / texture / framebuffer 坐标） | 隐含状态多；错误表现为"某游戏错位或黑屏"，难定位 | 差分测试：同一 pipeline 状态，对比参考实现产出的 SPIR-V 与 GPU trace |
| 着色器浮点与 clamping 语义 | `pow` / `log` / `sqrt` 的精度差异导致画面差异 | 高精度 oracle + 大规模随机指令 fuzz 差分 |
| 线程调度与 vsync / frame pacing | 与游戏主循环耦合，问题多为 Timers 相关 | 建立"确定性时间源 + 固定步长"模式，把非确定性锁在非性能模式 |

#### L0 废弃层 —— 本项目的存在理由

主要包括（阶段二会用符号级分析量化）：

1. `Core::System` 上帝对象 —— 全局单点获取，导致**任何模块都依赖所有模块**（无法单独测试）。
2. Tegra GPU 前端 ↔ rasterizer 后端双向耦合 —— 换后端等于改内核（无法热替换）。
3. 平台 `#ifdef` 弥漫 —— 引入 Apple Silicon / ARM64 需全局修改（不可移植）。
4. `common/` 中的自定义容器 / 环形缓冲 —— C++23/26 标准库 + PMR 可大面积取代（纯负债）。
5. 依赖管理的版本泥潭 —— old-style `externals/` 与 submodule 混合，构建不可复现（不可工业化）。
6. 游戏特化 hack（如补丁分支）—— 应改为**数据表 / 插件驱动**，避免硬编码进 core。

---

## 3. C++26 特性：收益 / 风险矩阵

> 使用宗旨：**语言服务于架构，而不是架构迁就语言。**
>
> - **Tier-0（禁用）**：Contracts 等争议 / 未稳定特性不得进入每帧、每 translated block、每 memory access 的热路径，也不得成为逻辑依赖。
> - **Tier-1（核心可用）**：编译期表、`std::simd` 数据面、C++23 已成熟设施 —— 收益明确或有等价手写路径。
> - **Tier-2（工程层）**：反射、Senders —— 只在 IPC / Trace / Config / IO / worker / tooling 层使用。
> - 所有 Tier-2 特性必须通过 `#if defined(__cpp_lib_xxx)` 降级，且**必须提供非 C++26 的 fallback**。

| 特性 | 论文 / 宏 | 解决的本场景问题 | 收益 | 编译器成熟度 | 降级方案 | 使用层 / 禁忌 |
|---|---|---|---|---|---|---|
| **反射** `std::meta` | P2996（库支持 P3394 / P3293 / P3096）；`__cpp_lib_reflection` | ① IPC 结构体自动编解码（CMIF/HIPC 数千个参数结构体）<br/>② Trace 与录制回放的事件自动序列化<br/>③ 测试 fixture 自动生成<br/>④ 配置项绑定 | **极高**：预计消除 3k~8k 行手工样板，且保证 IPC 定义与文档同源 | GCC 16 partial；Clang 推进中；MSVC 落后 | 降级为**代码生成器脚本**（Python/模板）产出等价静态表；两条路径在 CI 中对同一 golden fixture 做一致性测试 | **Tier-2**：仅 IPC / Trace / Config / Test；**严禁进入热路径**（JIT emit、fastmem read、shader emit 循环） |
| **`std::execution` Senders** | P2300；`__cpp_lib_execution` | ① 异步着色器编译流水线<br/>② 资源加载 IO 流水线<br/>③ headless 集群测试的任务编排<br/>④ GPU 命令批处理与 present 同步 | 高：结构化并发、可组合、可取消、可读性好 | GCC 16 可用；stdexec / libunifex 生产可用（可作 fallback 实现） | 自研 `TaskSystem`（线程池 + MPMC/SPSC 无锁队列 + work-stealing），接口层保持不变 | Tier-2：setup / IO / worker 层；**每帧 CPU 主循环不得引入调度开销** |
| **`std::simd`** | P1928；`__cpp_lib_simd` | ① ASTC / BCn 纹理转码<br/>② 像素格式转换<br/>③ 音频重采样与混合<br/>④ 大块内存 copy / XOR / crypto block | **高且确定**：替换手写 AVX2 / NEON 分平台代码 | GCC 16 较完整；Clang / MSVC 滞后 | 自研 `simd_dispatch.hpp`：编译期 + 运行期派发到 xsimd / 手写 intrinsic / scalar | Tier-1：**允许进数据面**；所有平台需有 scalar fallback 并通过 golden test |
| **constexpr 容器 / 表** | P3372 等相关（最终清单待阶段二验证） | 编译期生成译码表、寄存器表、服务与命令表、哈希种子表 | 中高：零启动开销、RODATA 布局友好、可用静态断言校验表自洽 | GCC / Clang 可用，MSVC 落后 | 运行时只读静态表（`constinit`）+ 启动自检 | Tier-1；受**编译时长预算**门禁约束（见 §6.4） |
| **constexpr atomic / 并发** | 相关 C++26 papers（待验证） | 编译期校验表一致性（例如译码表冲突检测） | 中 | 待验证 | 静态脚本检查 + 运行时自检 | Tier-2 工具类 |
| **结构化绑定包 / 包索引** | P1061 / P2662 | 参数包展开，使 IPC / Trace helper 更清晰 | 中低 | 较好 | 不用 | Tier-2；纯可读性收益 |
| **`std::hive`** | SG14 提案 | JIT code block / 资源槽位容器（插入不失效） | 中：解决 slot bookkeeping 痛点 | **待验证**是否进入最终标准 | 自研 slot map / 版本化 index | Tier-2（allocator 层） |
| **Hazard Pointer / RCU** | P2530 等相关（待验证最终状态） | JIT 代码块回收、资源表读多写一场景 | 中 | 待验证 | 自研 epoch-based reclaim | Tier-1/2：**仅回收线程**，不得进入判定路径 |
| **Contracts** | P2900 | 接口前置条件表达 | 中但**风险高**（2026-03 表决非一致通过） | GCC experimental，语义仍在修订 | `assert` / clang-tidy / 自研 `WRINKLE_EXPECT` | **Tier-0 默认禁用**：不作为核心逻辑依赖，不因它改变控制流 |
| **`std::expected` / `mdspan` / `flat_map`**（C++23 基线） | 已入标准 | 错误传播、多维数据视图、缓存友好关联容器 | 中高且**成熟** | 全平台可用 | 无需降级 | **优先使用**：`mdspan` 用于图像/纹理视图；`flat_map` 用于页表元数据 |

### 3.1 结论：C++26 的"真实净收益"排序

1. **`std::expected` + `flat_map` + `mdspan`（C++23 已成熟）** —— 立即可用，对错误传播与缓存局部性有实质提升。
2. **`std::simd`** —— 数据面确定收益，且有清晰降级路径。
3. **反射（IPC / Trace / 配置）** —— **最大的工程成本节省**（3k~8k LOC 等价），因为落在冷路径，风险可控。
4. **`std::execution`** —— 提升可维护性与可组合性，性能收益依赖实现质量，需 bench 验证后再扩大使用面。
5. **Contracts / constexpr 表 / hive / hazard pointer** —— 谨慎且延后采用，以实测数据为准。

> **一句话**：C++26 不会让模拟器"跑得更快"；它让我们**在同等人力下把架构做得更干净、更少样板、更容易验证**。跑得更快仍然只能靠传统手段：JIT 质量、cache layout、fastmem、batching、pipeline cache。**不要指望语言特性解决性能问题。**

---

## 4. 解耦与重构：关键难点 Top 10

> 每条给出：**为什么难 → 破解路径 → 验收方式**。

### D1. 打破 `Core::System` 宽接口（🔬 假设已被修正）

- 🔬 **实测**：`Core::System::GetInstance` 出现 **0 次**；`GetInstance` 仅出现在 22 个文件；而 **`Core::System&` / `*` 形式出现 2,360 次**，817 个文件引用 `Core::System`，`core/core.h` 被 294 个文件 include。
  但它本体很小：`core.cpp` 829 行 + `core.h` 331 行。
- **难**：这不是"全局单例"，而是"**传引用式宽接口**" —— 每个类都持有 `Core::System&`，编译期就把所有模块的类型面绑死，单元测试必须 mock 整个 System。**比单例更难拆**，因为它是显式合法的依赖。
- **破解**：**接口切片（Role Interface）注入**。禁止任何类型持有 `Core::System&`；改为每个模块只接受它真正需要的窄接口组合（`IMemory& IThreadScheduler& IServiceRegistry& …`），并用 `#include` 图门禁 + clang-tidy 规则禁止 `CoreContext` 之外的聚合类型跨模块传播。
- **验收**：`tests/architecture/` 检查 —— core 任一模块不得 include 另一模块的 `impl/`；grep 门禁禁止出现 `CoreContext` 出现在 `src/core/*/impl/**` 之外的实现签名里；替换任一后端不需重编 core。

### D2. HLE 服务的爆炸性覆盖面（🔬 实证：被低估的第二大成本）

- 🔬 **实测**：`core/hle` 共 **116,476 行**（占真实逻辑量 **27.8%**），其中 `hle/service` 有 **337 个 `.cpp`、352 个继承自服务框架的实现类**。
- **难**：服务覆盖率 ≈ 兼容性上限；但真正的成本不在"数量"，而在**每个服务的边缘返回码与时序**决定某些游戏是否卡死。它是全仓库**同质化程度最高**的部分，因此也是"数据表 + 代码生成 + 反射"压缩性价比最高的目标。
- **破解**：**数据表驱动 + 反射注册**，把服务定义写成 `data/services/*.yaml`（名称、IPC 版本、命令表、必需/可选），core 只保留一个通用 dispatcher；配合覆盖率度量识别未命中命令。
- **验收**：`wrinkle-cli analyze-coverage <trace>` 能输出"未命中服务 / 命令 Top 20"。

### D3. GPU：正确性与性能的平衡点

- **难**：Maxwell-like GPU 行为（命令处理器、render target 配置、3D 管线）必须行为正确，但若把状态同步下沉到每个 draw call 就会显著变慢。
- **破解**：**两层解耦架构** —— `gpu front-end`（命令处理器 + 状态跟踪，纯 CPU、可测试、确定性）与 `RHI backend`（Vulkan 抽象）严格分离；所有 GPU 状态变化封装为**可序列化的 command / patch 对象**，同一份数据同时服务于 RPC、trace、replay 与差分测试；**脏状态合并（dirty-state batching）在 RHI 层完成**。
- **验收**：同一份 GPU trace 在 headless 下 replay 结果一致；更换后端只需替换一个动态库而不改 core。

### D4. 着色器 IR → SPIR-V 的语义保真

- **难**：Maxwell ISA 有数百个指令变体，浮点精度、clamping、特殊值与 denorm 行为错一处即导致画面错误。
- **破解**：**IR 分三层**（Raw → Typed SSA → Target SSA），每层配 fuzz-driven 差分测试；关键超越函数采用**可替换的 precision profile**（`fast` / `compat` / `accurate`），并写入 pipeline cache key。
- **验收**：`tests/golden/shader/` 覆盖 ≥ 10,000 个 ISA 序列的黄金输入输出；每版本跑 full-diff；cache key 变更必须经评审。

### D5. 自研 JIT vs dynarmic

- **难**：自研 ARMv8 JIT 是 12~24 人月级工作；直接用 dynarmic 会引入依赖与 API 约束（尽管它是 0BSD 极宽松许可）。
- **破解**：**抽象优先，双路并行**。
  - 定义 `ICpuBackend`：`Execute(block)`、`InvalidateRange(vaddr,size)`、`GetRegs()`、SVC hook、cycle budget。
  - **V0 用 dynarmic 作为 reference backend** 先把整机跑起来；
  - **V1 自研 `jit/wrinkle-jit`**（SSA IR + 线性扫描/LSRA 寄存器分配 + Host x86-64 emit），目标是更激进的快路径（inline block chaining、per-core code cache、fast dispatch）。两者共用同一套 `tests/cpu-instr/*` fixture。
- **验收**：指令级 fixture（期望寄存器状态由独立 golden generator 产出）在两个 backend 上通过率均 ≥ 99.5%。

### D6. 慢路径 vs 快路径：内存访问

- **难**：guest 地址空间宽（≥ 39 bit）且有多种 memory type；每条 load/store 前做完整 page walk 是灾难。
- **破解**：**四级降级的访问路径**
  1. `try_resolve_fast(vaddr)` —— inline 宿主指针计算（常态 ≥ 95% 命中）
  2. per-thread 的 **TLB cache**（2-way LRU）
  3. page table walk（PMR `flat_map`，cacheline 对齐）
  4. **fastmem / host mmap**（可选 unsafe 模式，仅高性能模式开启）

  所有写操作统一经 handler，从而支持 SMC 检测、JIT invalidate hook、watchpoint 与 trace hook，而不损失常态性能。
- **验收**：`bench/memory_read` 单次 op ≤ 3ns（Release 基线，具体阈值阶段二标定）；`fastmem` 开关之间行为等价、性能差异可测量。

### D7. 确定性与录制回放

- **难**：模拟器是宿主多核上的并行状态机（guest 多核 + GPU 线程 + 着色器编译 worker）；任何时间源或抢占差异都会破坏 replay。
- **破解**：**双模式运行时**
  - `Mode::Performance` —— 启用全部优化。
  - `Mode::Deterministic` —— 注入单一虚拟时钟、禁止一切非确定性来源（真实时间、硬件随机、未同步并发访问）、固定步长帧驱动、宿主自旋改用虚拟 cycle 计数。
  - 所有宿主导并发点必须经过 `IScheduler` 抽象，虚拟时间推进集中在少数判定点。
- **验收**：同一 recording 在 `Deterministic` 模式下，N=100 次 replay 的终帧 framebuffer hash 完全一致（CI 每晚执行）。

### D8. 解耦带来的抽象税

- **难**：跨边界虚调用 / type-erasure / `std::function` 在每秒百万级调用上会累加显著开销。
- **破解**：
  - **虚调用只允许出现在跨模块边界**（per submit / per present / per IPC request）；每指令、每 load-store 级必须 inline。
  - 进程内优先 **CRTP 静态多态 + final 类型**；动态替换交给动态模块加载路径。
  - 热路径**禁用** `std::function`（改用 `function_view`）、**禁用异常跨越热路径**（错误路径用 `std::expected`）、**禁用** `iostream` 与运行时 `fmt::format`。
  - Release 构建启用 `-O3 -flto=thin` 并配套 benchmark 门禁。
- **验收**：`bench/dispatch_overhead`：一次跨边界 submit ≤ 500ns；每个 translated block 的 dispatch 额外开销 ≤ 3ns。

### D9. C++26 编译器支持不均衡（工具链风险）

- **难**：GCC 16 支持较完整，Clang 与 MSVC partial；而 Windows 是首要目标平台却可能语言支持最弱。
- **破解**：**三层语言策略**（见第 3 章）+ feature-test 宏探测 + CI 矩阵：
  - `Tier-A`：C++23 必须可编译，fallback 路径永久存在；
  - `Tier-B`：C++26 可选特性（`__cpp_lib_simd`、reflection、execution）探测到才启用；
  - 所有 Tier-B 使用点必须紧邻一个 `#else` fallback，且 CI 中有"仅 fallback"构建变体。
- **验收**：CI 必须包含 `c++23-fallback` job，且该变体必须 green。

### D10. 法律边界与项目生存性

- **难**：yuzu 为 GPLv2+，fork 已遭 DMCA，且"fork 身份不等于安全"；严格的隔离开发流程组织成本高。
- **破解**：见第 7 章（隔离架构 + 合规门禁 + 镜像策略 + 实体资产零收录）。
- **验收**：`scripts/check-licenses` + `reuse lint` + `scripts/scan-assets` 作为 CI 阻断门禁。

---

## 5. 工作量估算

> 🔬 **本节已按实证数据整体上调**。前提假设：3~5 人核心团队（1 人 JIT/编译器背景、1 人 GPU/图形背景）；满投入理想人月，含设计、实现、测试与文档，不含社区贡献带来的加速。
> 交叉校验依据：真实逻辑量 418,837 行，扣除可省项（UI 层 44.6k、两套多余着色器后端 ~20k、厂商数据 73k、HLE 数据表化压缩 60k~80k）后，目标成品体量约 120k~180k 行新代码。

**阶段 → 人月（修订后）**

| 阶段 | 内容 | 原估 | **修订** | 修订理由 |
|---|---|---:|---:|---|
| M1 | 地基 + 内存 + CI/合规 | 3~4 | **4~6** | 🔬 内存子系统本体仅 1,327 行（`memory.h` 452 + `memory.cpp` 875），比预期便宜；但三编译器 CI + 合规门禁成本高 |
| M2 | CPU + Kernel + 虚拟时钟 | 4~6 | **8~14** | Kernel/HLE 边界与多线程 racing 被低估 |
| M3 | GPU 前端 + 着色器 IR + RHI | 22~37 | **18~30** | 🔬 实测占真实逻辑量 31.3%，确为咽喉；但只做 SPIR-V 单后端 + Vulkan 单渲染后端，可比样本少实现约 20k~50k 行 |
| M4 | HLE + 音频 + 输入 | 9~15 | **14~24** | 🔬 352 个服务实现类（27.8%）成本被严重低估 |
| M5 | 工具链 + 插件 + RPC + 测试矩阵 | 9~15 | **10~18** | 测试体系需前置到 M1~M2 之间（见 §D7 与 #A6）以满足工业级门槛 |
| — | **累计到 M5** | 40~62 | **54~92** | |
| — | **1.0 工业级发布** | 60~80 | **70~110** | |

> **工期换算**：3 人全职取中位 ~90 人月 → 约 **30 个月（2~3 年）**；5 人团队约 18 个月。**必须写进 README 与治理文档**，避免社区误判为短期项目。

### 5.1 分模块估算（保留原表作对照）

| # | 模块 | 规模印象 | 人月 | 主要困难 | 依赖 |
|---|---|---|---|---|---|
| 1 | 工程地基（CMake Presets / toolchain / CI / 依赖锁定 / REUSE / SBOM / 日志 / 配置 / platform 抽象） | 中 | 3~4 | 多编译器矩阵、许可门禁自动化 | — |
| 2 | **内存子系统**（页表 + fastmem + SMR + watchpoint） | 中高 | 3~4 | D6：四级路径的性能与可调试性共存 | 1 |
| 3 | **CPU JIT**（V0 dynarmic binding + V1 自研 IR JIT + x86-64 emit） | 高 | 6~12（V0 2~3，V1 4~9） | D5 | 2 |
| 4 | Kernel（进程 / 线程 / 同步 / IPC transport / SVC 分发） | 高 | 4~6 | 调度与 vsync、多线程竞态 | 2,3 |
| 5 | Loader + Crypto + VFS（NCA / XCI / NSP / NCZ / PFS / RomFS / Save） | 中 | 3~5 | 格式细节与多密钥派生 | 1 |
| 6 | **HLE 服务**（数据表驱动 dispatcher + 前 40~60 个核心服务） | 高 | 6~10 | D2 | 4,5 |
| 7 | **GPU 前端**（Maxwell 命令处理器 + 状态跟踪 + Macro 解释器 + Texture engine + 3D 管线语义） | **极高** | 10~16 | D3 | 2,4 |
| 8 | **着色器 IR + 重编译器 + SPIR-V / MSL / DXIL 后端** | **极高** | 8~14 | D4 | 7 |
| 9 | **RHI + Vulkan 1.3 后端** | 高 | 4~7 | barrier 同步、descriptor 管理、pipeline cache | 7,8 |
| 10 | 音频后端 + 输入 + Applet / Shell | 中 | 3~5 | 音频时序与空闲漂移 | 4,6 |
| 11 | **工具链：录制回放 / Trace / 反汇编 / 差分 / headless RPC** | 中高 | 4~6 | D7、IPC trace 体量 | 4,7 |
| 12 | **插件 C ABI + SDK + 示例插件 + 脚本绑定** | 中 | 2~4 | ABI 稳定性承诺与版本策略 | 1,11 |
| 13 | 测试矩阵 + 基准 + 兼容性清单维护 | 中 | 3~5（持续） | 长期成本，属于"工业级"的代价 | 全部 |

### 5.2 累计节点

| 里程碑 | 涵盖模块 | 累计人月 | 产出状态 |
|---|---|---|---|
| 自研 HB demo 可跑 | 1,2,3(V0),4,5,6(子集) | **18~28** | 自制 homebrew 出图出声，尚无商业游戏 |
| 商业游戏可进入 | +6(扩展),7,8,9,10 | **40~62** | ≥ 15 款商业游戏可进入游戏内并有音频 |
| 1.0 工业级发布 | +11,12,13 + 整体健壮性打磨 | **60~80** | 插件 ABI v1、RPC 服务层、录制回放、公开兼容性列表、CI 全绿 |

> 现实参考：yuzu 从 2017 到 2024 用了约 7 年、数百名贡献者。**本项目的现实定位应是"3 年形成可用社区、5 年形成生态"**，1.0 之前不应以"兼容性超过 yuzu 停更时状态"为目标。

---

## 6. 工程化约束（写进可行性，因为它决定可行性）

### 6.1 语言分层策略（强制）

```text
Tier-0：Contracts 等争议/未稳定特性不得进入热路径，也不得成为逻辑依赖
Tier-1：核心路径 = C-like core + std::simd + mdspan/flat_map/expected + constexpr 表
Tier-2：工程层（可用 C++26 前沿）= reflection（IPC/Trace/Config）、std::execution（IO/worker/setup）
```

### 6.2 必须提供 C++23 fallback

`CMakeLists.txt` 中 `WRINKLE_CXX_STANDARD` 可为 `26` 或 `23`；CI **必须有** `23` job 且必须 green。所有 Tier-2 使用点形如：

```cpp
#if defined(__cpp_lib_reflection) && (__cpp_lib_reflection >= 202506L)
    // reflection-based IPC codec
#else
    // generated-table fallback
#endif
```

### 6.3 热路径"零税"规则（写进编码规范）

- 每 load/store、每 dispatch、每 shader-emit 循环：**禁止**虚调用、`std::function`、异常抛出、动态分配、`fmt::format`。
- 跨边界虚调用允许的下限：per IPC request / per render pass submit / per present。

### 6.4 编译时长预算

> 反射与 constexpr 表会显著拉长 TU 编译时间。
>
> 门禁：单个 TU 编译 ≤ 30s（PCH / precompiled module 允许例外）；全量 clean build ≤ 12 min（32 核 CI runner）；增量 ≤ 15s（单 `.cpp` 改动 + 链接）。
> **必须尽早引入 C++20 Modules 或 PCH**，否则反射带来的编译成本会拖死迭代速度。

---

## 7. 法律合规与项目生存性评估

### 7.1 风险等级

| 风险 | 等级 | 说明 |
|---|---|---|
| GPLv2+ 传染（误把 yuzu 源码复制或改写进 MIT 主体） | **致命** | 一旦污染，主体许可被迫 GPL，"独立性"主张失败 |
| DMCA / 停止函 | **高** | 2024 年 yuzu、2026 年 fork DMCA 均已发生 |
| 依赖项许可证污染（LGPL / GPL 依赖未隔离） | 中高 | FFmpeg、Qt 等需谨慎处理 |
| 贡献者引入受污染代码（照着 yuzu 源码直译） | **高** | 最难防范，需要流程而非仅靠工具 |
| 实体资产（keys / firmware / 游戏）入库或由官方渠道分发 | **致命** | 直接导致仓库被投诉下架 |

### 7.2 缓解架构

```text
仓库布局（单一主干）
├── src/**                       主许可 MIT OR Apache-2.0   ← 自研，干净
├── src/data/**                  数据表化资产（L3）           ← 事实性数据自研重述
├── third_party/reference/yuzu/  只读参考区                  ← REUSE 标注 GPL-2.0-or-later，不得链接进可执行体
└── third_party/libs/**          外部依赖                     ← 按许可分目录 + NOTICE
```

**合规工具链（CI 阻断门禁）**

1. `REUSE.toml` + `reuse lint` —— 目录级许可标注，缺失标注即失败。
2. `scripts/check-licenses.py` —— 生成 `deps-license.csv`，与白名单（MIT / BSD / Apache / 0BSD / ISC）比对；GPL / LGPL 组件需显式例外记录。
3. `scripts/scan-assets.py` —— 禁止黑名单扩展名（`.keys`、超阈值 `.bin`、`.nsp` / `.xci` / `.nca` / `.romfs` 等）入库。
4. `scripts/check-similarity.py`（可选）—— 对新提交代码做基础 token 级相似度检查，作为 review 提醒，**不作法律判定**。
5. **DCO / CLA** —— 所有贡献者签署，声明贡献为原创或已获授权。
6. **SBOM**（CycloneDX）+ 发布产物签名。

### 7.3 "数据表化重述"的方法论边界（关键）

- ✅ 允许：依据公开硬件文档 / 社区资料 / 真机验证，重新描述"格式字段、偏移、命令 ID、寄存器位、行为返回值"，以 YAML / CSV / 生成代码形式自研表达。
- ✅ 允许：把"某服务返回某错误码"这类**行为事实**写入 fixture（因为它定义互操作性）。
- ❌ 禁止：把 yuzu 的**代码文本、注释、变量命名、函数结构、算法组织方式**翻译进本项目。
- ❌ 禁止：在无二次独立验证（真机或第二来源）的情况下，把 yuzu 独有的"游戏特化分支"当作事实搬过来（它们往往只是 workaround）。
- ⚠️ 流程要求：**贡献者在实现某模块时不得同时打开 yuzu 对应源码**；先把行为写成测试 fixture / 数据表，再由另一人实现。这是对"分离作业"的工程近似，**不是法律意义上的 clean room 认证**。
- 🔬 **实证补充：数据表化的边界（关键限制）**。参考样本中有 **73,436 行 / 12 个文件**是把主机方的**字体系统档案**以 C++ 数组形式内嵌进源码（`core/file_sys/system_archive/data/font_*.cpp`）。这类数据**绝不可搬运**。
  判定标准应改为：**该数据是否只描述"如何与用户自持资产互操作"（格式字段、寄存器位、命令号 —— 可搬），还是"替代了应由用户提供的资产内容"（档案数据、字体、固件 —— 不可搬）**。后者即便以数据表形式重写也同样有风险，且本项目应改为运行时从用户提供的系统档案加载。

> **以上为工程实践建议，具体法律后果须以执业律师意见为准。**

### 7.4 生存性设计（Survivability）

| 措施 | 实施 |
|---|---|
| 多托管镜像 | 主仓库 + 至少 2 个自动镜像（不同司法辖区），`MIRRORS.md` 记录 fingerprint |
| 组织去中心化 | 决策走公开 RFC / ADR；避免单一实体独占商标与域名 |
| 发布去中心化 | Release 同时发布 torrent / IPFS CID；构建可复现 |
| 无单一卡点 | 核心依赖 vendored 或 lockfile 锁定；所有 codegen 可离线重跑 |
| 资产零收录 | 不托管任何 keys / firmware / 游戏；文档仅说明自持 dump |

---

## 8. 实证校正结果汇总（阶段二已完成）

| # | 待校正项 | 校正前（猜测） | 🔬 校正后（实测） | 出处 |
|---|---|---|---|---|
| 1 | 总 LOC / 各模块 LOC | 未量化 | 3,068 文件 / 572,258 行；真实逻辑量 ≈ 418,837 行 | `yuzu-analysis.md` §2 |
| 2 | `Core::System` 耦合形态 | "全局单例 God object" | **传引用式宽接口**：`Core::System&` 2,360 次、`GetInstance` 0 次、817 文件引用、`core.h` 被 294 文件 include | §4 |
| 3 | L0~L3 真实占比 | L3 15 / L2 10 / L1 35 / L0 40 | L3 15 / L2 5 / L1 35 / **L0 45**（含 UI 10.6% 与厂商字体数据 12.8%） | §6.4 |
| 4 | 依赖清单与许可证 | 初步 | `docs/deps-license.csv`（44 条依赖；FFmpeg / libusb / quazip 为 LGPL 风险项） | §8 |
| 5 | `common/` 自研容器 | "大量" | **已被清理**：`common/container/` 仅剩 2 个别名文件各 10 行；残留技术债约 3.4k 行（tree / intrusive_* / fixed_point / settings / host_memory） | §4 |
| 6 | 是否存有"解耦良好、可借鉴"的子系统 | 未知 | **有：`shader_recompiler` 是只依赖 `common` 的干净 island**，且已实现 spirv / glsl / glasm 三个后端 —— 是 RHI 设计的直接模板 | §3 |
| 7 | 参考快照 commit 与来源 | 未知 | Eden `989768aa`（2026-10-19），来源 `git.eden-emu.dev/eden-emu/eden`；GitHub 官方与镜像已被 DMCA 下架 | §1 |
| 8 | 测试与工具链现状 | 未评估 | **测试仅 15 个文件 / 1,787 行 = 真实逻辑量的 0.43%**；无黄金测试、无模糊测试、无回放测试、无性能基线 | §7 |

---

## 9. 最终建议

1. **采用"混合复用：新框架 + 数据表化重述"路线**，主许可 `MIT OR Apache-2.0`，把 GPL 引用严格限制在不链接进产品的 `third_party/reference/`。
2. **先做可测试基线，再谈兼容性** —— 时间应优先投入 GPU + 着色器 IR + 工具链，而不是先追游戏兼容率。
3. **把法律、合规、工具链的预算提到与写代码同等级别**（约占总工作量 18%~25%），这不是开销，而是项目能否活过三年的保险。
4. **用 C++26，但分层用** —— Tier-0 / 1 / 2 分级 + C++23 fallback 双规则同时进 CI。
5. **立刻开始工程地基**（CI + REUSE + benchmark 基线），因为这部分的延迟会在后期指数级放大成本。
6. 🔬 **把"测试与工具链"从配套工作升级为一等公民**：样本只有 0.43% 的测试覆盖率，这是它回归频繁的结构性原因，也正是本项目唯一能够明确超越前人的硬杠杆 —— 虚拟时钟、录制回放、黄金/差分测试必须在 M1~M2 就位，而不是放到最后。

---

## 附录 A：事实来源清单

| 事实 | 来源 |
|---|---|
| C++26 于 2026-03-28 发布、工作修订 N5046、表决非一致通过（Contracts 争议） | Herb Sutter, "C++26 is done! — Trip report: March 2026 ISO C++ standards meeting (London Croydon)", herbsutter.com |
| 同上（第二来源） | mpusz, "Report from the Croydon 2026 ISO C++ Committee meeting", 2026-03-28 |
| GCC 16.1（2026-04）支持 reflection / simd / execution / contracts(experimental) | 社区综述 + cppreference C++26 compiler support 表 |
| dynarmic 为 0BSD 一类极宽松许可 | dynarmic 仓库 `README.md` / `LICENSE.txt`（社区镜像） |
| yuzu 为 GPLv2+，2024-03 因和解停更（报道约 240 万美元） | 多家媒体报道与历史公告转载 |
| 2026-02 fork DMCA 事件、Ryubing 转入维护模式 | 2026 年模拟器横向比较报道 |
| C++26 编译器支持矩阵 | cppreference `Template:cpp/compiler support/26` |

> **注意**：对"政策 / 法律现状类"事实，应在阶段二再次复核，尤其是 fork 的 DMCA 状态与 clone 源可用性。
