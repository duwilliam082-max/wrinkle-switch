# Wrinkle26 项目描述与实施计划

> 一个新主体、C++26、解耦、性能优先、工业化、开放性强的开源 Nintendo Switch 模拟器
> 版本：**v0.2**（已由《yuzu 源码实证分析报告》`docs/yuzu-analysis.md` 校正；🔬 标记处为实证依据）
> 日期：2026-10-21
> 前置阅读：`docs/feasibility.md`（技术可行性评估）、`docs/yuzu-analysis.md`（源码实证分析）
>
> 🔬 实证样本：Eden commit `989768aa`，3,068 文件 / 572,258 行；真实逻辑量 ≈ 418,837 行（已剔除 vendored dynarmic 79,985 行与内嵌字体数据 73,436 行）。

---

## 1. 项目目标与范围

### 1.1 项目定位

**一句话**：Wrinkle26 不是一个"yuzu 的 C++26 移植版"，而是一个**以现代 C++26 与数据驱动设计重新构造的、可工业化验证的主机模拟平台**；Switch 是它的第一个 Machine Target。

三条不可妥协的立身之本：

| 立身之本 | 具体含义 | 若被违背则 |
|---|---|---|
| **独立性** | 主体代码自研、许可 `MIT OR Apache-2.0`；yuzu 源码仅作为只读参考资料存在于 `third_party/reference/` 且**不参与构建** | 失去独立著作权主张，被迫继承 GPLv2+ |
| **解耦性** | core 是一组**可单独编译、单独测试、单独替换**的模块；headless 必须可运行；任一 GPU / 音频 / 输入后端可在不改 core 的前提下替换 | "开放性"沦为口号，重演 yuzu 的耦合困境 |
| **性能优先** | 每个跨模块抽象都必须在热路径付清"抽象税"，并受明确的帧预算与 CI benchmark 门禁约束 | 项目在主目标机型（1080p60）下不可实际使用 |

### 1.2 目标（Goals）

**G1 — 可玩性**：在 Windows / Linux x86-64 + Vulkan 1.3 上，实现主流商业游戏可启动、可进入游戏内、音频正常。

**G2 — 架构可演进**：所有核心子系统（CPU / 内存 / GPU / 音频 / 输入 / 服务 / 加载器）通过稳定接口通信，模块可热替换；多机型（3DS / Wii U 等）虽不在本期范围，**抽象层不得写死 Switch 语义**。

**G3 — 工业化**：具备完整的测试金字塔、CI 门禁、性能回归基线、ADR 决策记录、SBOM 与合规门禁，使社区规模化贡献成为可能。

**G4 — 开放性**（用户明确要求的三项）：
- **G4-a 调试/回归工具链**：录制回放、确定性帧重放、IPC Trace、着色器反汇编、差分测试。
- **G4-b IPC/RPC 与云服务**：core 以 gRPC / JSON-RPC 暴露控制面，支持 headless、远程渲染、云端串流与自动化集群测试。
- **G4-c 插件与脚本生态**：稳定 C ABI + 插件 SDK；第三方可扩展前端 UI、GPU 后端、输入源、调试面板、Lua/Python 脚本与数据探针。

### 1.3 非目标（Non-Goals，明确写出以免范围蔓延）

- ❌ **不是**为达到极高准确度的硬件研究型模拟器（那是准确度优先，本项目是性能优先）。
- ❌ 首版**不支持** Nintendo Switch Online、官方联机服务、eShop 等需要任天堂服务端的场景。
- ❌ 首版**不做** Android 移动端与 Apple Silicon（M5 之后另行评估）。
- ❌ **不提供**、不收录、不链接任何密钥、固件与游戏镜像。
- ❌ 不在 1.0 前追求"兼容性超过同类实现"；先追求**可复现、可诊断、可回归**。

### 1.4 成功度量（阶段性 KPI）

| 阶段 | 指标 |
|---|---|
| M2 结束 | 自制 homebrew 可跑；CPU 指令 fixture 通过率 ≥ 99.5%；TSan / UBSan 干净 |
| M3 结束 | 首帧出图；≥ 15 款 homebrew / 2D 游戏画面正确；着色器管线 0 崩溃 |
| M4 结束 | ≥ 15 款商业游戏可进入游戏内且音频正常；平均帧时间 ≤ 16.6ms（目标机型：中高端桌面 GPU） |
| M5 结束 | 第三方示例插件可编译运行；headless 集群测试 Demo；≥ 100 款游戏公开兼容性列表 |
| 1.0 | 全部 CI 门禁 green；行覆盖率 ≥ 70%；连续 30 天无 P0 回归 |

---

## 2. 整体架构与模块划分

### 2.1 分层原则

**"接口在上、实现在下、依赖向内"** —— 依赖方向永远是 `产品/前端 → 接口层 → 模块实现`，模块之间**不直接 include 彼此的实现**。

```text
┌─ 消费层 ─────────────────────────────────────────────────┐
│  Qt/ImGui 前端插件 │ CLI │ headless │ RPC 服务 │ 脚本宿主  │
└──────────────────────────┬───────────────────────────────┘
                           │  Wrinkle ABI (C ABI) / gRPC / IPC 总线
┌─ 接口层 ─────────────────┴───────────────────────────────┐
│ ICore ICpu IMemory IGpu IRenderBackend IAudioBackend      │
│ IInputProvider IServiceRegistry IScheduler ILoader ITrace  │
└──────────────────────────┬───────────────────────────────┘
                           │ 显式注入（构造参数，无全局单例）
┌─ core 实现 ──────────────┴───────────────────────────────┐
│ kernel │ memory │ jit │ hle/services │ loader/crypto      │
│ gpu/frontend │ shader/ir │ tooling(record,replay,trace)   │
└──────────────────────────┬───────────────────────────────┘
                           │  RHI / 平台抽象
┌─ 后端层 ─────────────────┴───────────────────────────────┐
│ render_vulkan │ render_gl │ audio_* │ input_* │ platform/* │
└──────────────────────────────────────────────────────────┘
```

### 2.2 模块清单与职责边界

| 模块 | 目录 | 职责 | 禁止事项 | 对外接口 |
|---|---|---|---|---|
| **ABI/SDK** | `include/wrinkle/abi/` | 稳定 C ABI、版本协商、能力发现、插件装载 | 不得泄漏 STL 类型；不得因编译器不同而布局不同 | `plugin.h`、`abi_version.h` |
| **接口层** | `src/core/interface/` | 全部纯抽象接口与 POD 视图类型 | 不得有实现、不得有全局状态 | `ICpu` `IMemory` `IGpu` … |
| **Memory** | `src/core/memory/` | 页表、fastmem/hostmmap、四级访问路径、SMC/watchpoint hook | 不得反向依赖 kernel/JIT 实现 | `IMemory` |
| **JIT/CPU** | `src/core/jit/` | `ICpuBackend` 抽象；V0 dynarmic binding，V1 自研 IR JIT | 不得直接触碰 GPU / 服务状态 | `ICpu` |
| **Kernel** | `src/core/kernel/` | 进程/线程/句柄/同步原语/IPC transport/SVC 分发/虚拟时钟 | 不得包含任何具体服务的业务逻辑 | `IKernel` `IScheduler` |
| **HLE Services** | `src/core/hle/` | **数据表驱动**的通用 dispatcher + 各服务实现 | 不得把服务定义硬编码为 if-else 分支 | `IServiceRegistry` |
| **Loader/Crypto** | `src/core/loader/` | NCA/XCI/NSP/NCZ/PFS/RomFS 解析、密钥派生（用户提供密钥）、VFS | **密钥值不得内联或入库**，只接受外部输入 | `ILoader` |
| **GPU 前端** | `src/core/gpu/` | Maxwell 命令处理器、状态跟踪、Macro 解释器、纹理引擎、3D 管线语义 | 不得包含任何宿主 API 调用（Vulkan/GL） | `IGpu` |
| **Shader** | `src/shader/` | ISA → IR（Raw/Typed SSA/Target SSA）→ 优化 → SPIR-V/MSL/DXIL；cache key 生成；反汇编 | 不得依赖 GPU 后端状态 | `IShaderCompiler` |
| **RHI** | `src/rhi/` + `src/backend/render_*` | 统一渲染硬件抽象；Vulkan 1.3 为一级实现，其余可插拔 | 不得理解 Maxwell 语义（只接受 RHI 命令） | `IRenderBackend` |
| **Audio/Input** | `src/core/audio/` `src/core/input/` | 后端抽象 + 通用混音/重采样；输入源抽象 | 同上，后端与语义分离 | `IAudioBackend` `IInputProvider` |
| **Platform** | `src/platform/` | 文件/线程/时间/同步/OS 差异；**仅此处允许 `#ifdef _WIN32`** | 其他任何模块不得出现平台宏 | `platform::*` |
| **Tooling** | `src/tooling/` | 录制回放、确定性重放、IPC/GPU Trace、反汇编、差分 | Trace 不得改变行为语义（除 Deterministic 模式本身） | `ITrace` `IRecorder` |
| **RPC** | `src/rpc/` | gRPC + JSON-RPC 控制面；进程内/跨进程双模 | 不得成为 core 的必需依赖（可裁剪编译） | `IRpcService` |
| **Frontend** | `src/frontend/` | Qt / ImGui UI 插件 | **不得被 core 编译依赖**；headless 必须可无 UI 运行 | 插件 |

### 2.3 核心契约示例

```cpp
// src/core/interface/memory.hpp
struct IMemory {
    // 热路径：inline + noexcept，常态 ≥95% 命中
    [[nodiscard]] virtual u8* try_resolve_fast(VAddr vaddr) noexcept = 0;

    [[nodiscard]] virtual Result<> read(VAddr vaddr, std::span<std::byte> dst) noexcept = 0;
    [[nodiscard]] virtual Result<> write(VAddr vaddr, std::span<const std::byte> src) noexcept = 0;

    virtual Result<> map(VAddr vaddr, HostPtr host, size_t size, MemFlags flags) noexcept = 0;
    virtual void     invalidate_range(VAddr begin, VAddr end, InvalidationReason r) noexcept = 0;
};

// src/core/interface/render_backend.hpp
struct IRenderBackend {
    virtual Result<> submit(RenderPassView pass) noexcept = 0;          // 跨模块边界，允许虚调用
    virtual Result<> create_pipeline(PipelineDescView desc, PipelineHandle* out) noexcept = 0;
    virtual Result<> present(FrameTargetView target) noexcept = 0;
};

// src/core/interface/core_context.hpp —— 显式注入，取代 Core::System 单例
struct CoreContext {
    IMemory&           memory;
    ICpu&              cpu;
    IGpu&              gpu;
    IServiceRegistry&  services;
    IScheduler&        scheduler;
    ITrace&            trace;
};
```

### 2.3.1 🔬 解耦的最小切分点（由实测依赖矩阵确定）

实测跨模块 include 计数显示，真正阻碍"模块可替换"的边只有三条：

```text
core  →  video_core   (37 次)     ← 双向：video_core → core 59 次，导致 GPU 后端不可替换
audio_core → core     (75 次)     ← 音频深度嵌入 core
hid_core   → core     (102 次)    ← 输入深度嵌入 core
```

**因此，"完全解耦"的最小工程目标是：切断这三条边。** 其余模块之间没有明显环依赖。

同时实测给出了一个**可直接照抄的正面范例**：`shader_recompiler` 只依赖 `common`，且已并行实现 `spirv` / `glsl` / `glasm` 三个后端 —— 它证明了"IR + 可插拔后端"在真实工程里跑得通，应当作为本项目 IR/RHI 设计的模板；而本项目只需保留 **SPIR-V 一条后端**（首版），可直接省掉约 20k~25k 行工作量。

### 2.4 依赖规则与强制门禁

| 规则 | 检查手段 |
|---|---|
| core 模块不得 include 其他模块的 `impl/` 或私有头 | 自定义 clang-tidy 规则 + include-graph 脚本 |
| 平台宏只允许出现在 `src/platform/` | grep 门禁 |
| core 不得依赖用户 license server / UI / Qt | link-graph 检查（headless 构建必须 link 成功） |
| `third_party/reference/**` 不得出现在任何 target 的 `target_sources` / `target_link_libraries` | CMake + CI 静态检查 |
| 禁止在 core 层出现 Singleton / 全局可变状态、禁止任何类持有聚合 `CoreContext` 之外的宽接口引用 | clang-tidy 自定义 check |
| 🔬 禁止**任何形式的主机厂商档案数据内嵌**（字体/固件/系统数据数组） | 体积与大数组扫描门禁（`scan-assets`）：文件超阈值或含超长数组字面量即失败 |

### 2.5 仓库结构

```text
wrinkle26/
├── CMakeLists.txt / CMakePresets.json            # dev / release-thinlto / asan / tsan / ubsan / cxx23-fallback / fuzz
├── LICENSE (MIT OR Apache-2.0) / NOTICE.md / REUSE.toml / MIRRORS.md
├── include/wrinkle/abi/                             # 稳定 C ABI，插件 SDK
├── src/core/{interface,memory,jit,kernel,hle,loader,gpu,audio,input}/
├── src/shader/                                   # IR + 优化 + SPIR-V/MSL/DXIL + 反汇编
├── src/rhi/  src/backend/{render_vulkan,render_gl,audio_*,input_*}/
├── src/platform/{file,thread,time,sync}/
├── src/tooling/{record,replay,trace,disasm,diff}/
├── src/rpc/  src/frontend/{qt,imgui}/
├── src/data/                                     # L3 数据表（格式/寄存器/ISA/服务/命令）
├── third_party/{libs,reference/yuzu}/            # 依赖库 / 只读参考（不参与构建）
├── tests/{unit,integration,golden,fuzz,architecture}/
├── bench/                                        # Google Benchmark 基线
├── scripts/                                      # 合规、依赖审计、SBOM、代码统计
├── docs/                                         # 本目录
└── .github/workflows/ci.yml                      # 三平台 CI + 门禁
```

---

## 3. 性能优化策略

> 原则：**先测量再优化；每个优化必须有对应 benchmark 与开关**。任何不带来可测量收益的优化一律不合并。

### 3.1 热点分布（预期）

| 热点 | 预期占比 | 优化手段 |
|---|---|---|
| GPU 前端状态同步 + 绘制提交 | 30%~45% | 前端/RHI 分离、脏状态合并、批处理、命令缓冲与描述符池复用 |
| 着色器编译（首帧卡顿主因） | 突发 | 异步编译 + 多级 cache + fallback pipeline + 编译 worker 池 |
| CPU JIT 执行与 dispatch | 20%~35% | block chaining、inline cache、寄存器缓存、fast dispatch table |
| 内存访问（load/store） | 10%~20% | 四级路径 + fastmem + 页表 cacheline 布局 |
| 纹理转码（ASTC/BCn）与像素转换 | 突发 | `std::simd` + dedup cache + 后台 worker |
| 音频重采样 / 混音 | 3%~8% | SIMD + 环形缓冲 + 独立线程 |

### 3.2 具体机制清单

**内存**
1. 四级访问路径（inline fast → per-thread TLB → walk → fastmem）。
2. 页表用 PMR `flat_map`，entry 对齐到 64B，避免 false sharing。
3. fastmem 作为**可选 unsafe 模式**（默认关，高性能模式开），并用行为等价测试保证两条路径一致。

**CPU**
4. 由虚拟 PC → code block 的**哈希派发表**（LUT + cacheline 对齐）。
5. **inline block chaining**：直接跳转消除 dispatch 开销，仅在 block 失效时回退。
6. 冷热 code cache 分区（hot near、cold far）：改善 i-cache 局部性。
7. SMC / `InvalidateRange` 走精确失效而非全局 flush。

**GPU / 渲染**
8. 前端把状态变化编译成 **patch/command 对象**，RHI 层做 dirty-state 合并，只在必要时 emit barrier。
9. Descriptor set / command buffer **按帧池化复用**，禁止每 draw 分配。
10. 命令批量提交 + 合并 small draw；GPU ↔ CPU 用 fence 环而非逐帧阻塞。
11. Pipeline cache key **程序化生成**（含 precision profile 与变体位），版本号分域，避免大规模失效。

**着色器**
12. **异步编译**：首次请求返回 fallback pipeline，后台 worker 完成编译后热替换；显著缓解首帧卡顿。
13. 磁盘 cache + 可选的**网络/共享 cache**（仅分发自产 cache，绝不分发生成它的版权素材）。
14. 编译 worker 池与 CPU/GPU 线程严格分离，避免抢占 guest 主线程。

**数据面 SIMD**
15. 纹理转码、像素格式转换、音频混音、大块内存操作统一走 `std::simd` 或 `simd_dispatch` 到 xsimd / intrinsic / scalar，并有 golden test 保证三者一致。

**并发与分配**
16. 线程拓扑：guest CPU 线程 / GPU 前端线程 / 着色器编译池 / 纹理解码池 / IO 池，职责分离、CPU 亲和性可配置。
17. 数据面通信用无锁 SPSC/MPMC 队列；**每帧禁止在热路径分配堆内存**（PMR monotonic buffer + 帧末 reset）。
18. JIT 代码块回收用 epoch-based SMR（或 C++26 hazard pointer，若可用）。

### 3.3 性能预算（CI 门禁依据，阶段二标定绝对值）

| 指标 | 目标 | 备注 |
|---|---|---|
| 单次 `try_resolve_fast` | ≤ 3 ns | 常态路径；🔬 2026-10-22 实测 LinearMap 0.359 / 页表 TLB 命中 0.492 / fastmem 0.393 ns/op，余量充裕，作为回归门禁起点 |
| 虚拟时钟 `advance` 单次推进 | — | 🔬 2026-10-22 实测空队列 1.579 / 100-pending 1.628 ns/op |
| 解释器单条指令 dispatch | ≤ 50 ns | 🔬 2026-10-22 实测 dev 6.7~7.1 / release 5.570 ns/instr（纯调度），8.5~8.6 / 7.327 ns/instr（含 LDR/STR）。这是 M2-A **参考解释器**的基线，作用是给 M2-B 的 dynarmic/JIT 提供对照组，不是最终性能目标 |
| 单个 translated block dispatch 额外开销 | ≤ 3 ns | 相对直接调用 |
| 跨边界 `submit` | ≤ 500 ns | per render pass |
| 每帧 CPU 提交时间（60fps 场景） | ≤ 8 ms | 目标机型实测，并按机型分档 |
| 首帧着色器编译不阻塞 | fallback < 1 frame | 肉眼无卡顿 |
| 全量 clean build ≤ 12 min / 增量 ≤ 15 s | 32 核 runner | 迭代速度约束 |

### 3.4 Benchmark 与优化治理

- `bench/` 目录按子系统组织：`memory`、`jit_dispatch`、`gpu_submit`、`shader_compile`、`texture_convert`、`audio_mix`。
- CI 每次 PR 运行 benchmark 子集并与基线比较：**回归 > 3% 阻断合并**；> 1.5% 需说明。
- 所有 unsafe / risky 优化必须带**独立开关**与**确定性模式下的强制关闭**，保证差分调试可用。

---

## 4. 工业级质量标准

> 🔬 **为什么这一章是本项目最重要的差异化项**：参考样本（Eden）的真实逻辑量为 418,837 行，而**测试只有 15 个文件 / 1,787 行 = 0.43%**，且集中在 `common/` 的工具函数上；**没有任何**着色器黄金测试、IPC/服务返回值黄金测试、格式解析模糊测试、确定性回放测试与性能基线。
> 这就是它"修 A 坏 B"回归频繁的结构性原因。**本项目的工业级质量不是为了好看，而是唯一能够明确超越前人、并支撑社区规模化贡献的硬杠杆。**
> 因此以下门槛是**立项时就存在的**，而非后期补。

### 4.1 编码与静态规范

- `clang-format`（仓库内固定版本）+ `clang-tidy`（含自定义规则：架构依赖、Singleton 检测、热路径禁用清单）。
- 命名与错误传播规范：冷路径统一 `std::expected` / `Result<T>`，**热路径禁止异常跨越边界**。
- 所有公共接口必须写契约（前置条件、线程安全等级、owner/借用语义、失效条件）。
- 每个 ADR（Architecture Decision Record）进 `docs/adr/NNNN-*.md`：背景、候选、决策、后果。

### 4.2 测试金字塔

| 层 | 内容 | 门槛 |
|---|---|---|
| 单元 | 解析器、容器、位域、算法、服务语义 | 新代码行覆盖率 ≥ 80% |
| 集成 | memory + cpu + kernel 联动，HB 启动 | 关键路径必测 |
| 黄金（Golden） | CPU 指令 fixture、着色器 ISA 序列、服务返回值 | ≥ 10,000 序列，每版本全跑 |
| 差分 | 对照参考实现的 trace / SPIR-V / 行为输出对比 | 差异必须 fixtured 化并记录理由 |
| 模糊 | 格式解析器、IPC 解码、shader 译码 | 每晚运行，crash 即 P0 |
| 架构 | include 图、依赖方向、无 Singleton、reference 区不参与构建 | 阻断门禁 |
| 确定性/回放 | N=100 次重放哈希一致 | 每晚运行 |
| 性能 | Google Benchmark 基线 | 回归 > 3% 阻断 |

**Sanitizer 例行**：ASan + UBSan（每日），TSan（每周 + 并发改动必跑），MSan 视 libc 支持情况。

**覆盖率**：初始基线 40%，逐里程碑提升：M2 ≥ 50%，M4 ≥ 60%，1.0 ≥ 70%（`llvm-cov` + codecov 报告）。

### 4.3 CI 矩阵与门禁

```yaml
# 简化示意
jobs:
  - {preset: dev,        cc: gcc-16,   os: ubuntu-24.04}
  - {preset: dev,        cc: clang-20, os: ubuntu-24.04}
  - {preset: dev,        cc: msvc,     os: windows-2025}
  - {preset: cxx23-fallback, cc: gcc-16 }   # 强制验证 C++23 降级路径
  - {preset: asan/ubsan }  {preset: tsan }  {preset: release-thinlto + bench }
gates:
  - build PASS
  - unit + integration PASS (100%)
  - coverage >= baseline
  - bench regression <= 3%
  - clang-tidy: no new error
  - reuse lint PASS
  - check-licenses / scan-assets PASS
  - architecture checks PASS
```

### 4.4 发布与工程治理

- 语义化版本：`0.x` 期间次版本号可为破坏性变更；插件 ABI 单独 `abi/vN` 版本线，**承诺向后兼容**。
- 每 Release：构建可复现 + 产物签名 + SBOM（CycloneDX）+ Release Notes（含兼容性变更与已知问题）。
- 贡献治理：DCO/CLA、PR 模板、CODEOWNERS、安全披露流程、RFC/ADR 驱动的重大变更。
- 供应链：依赖锁定（vcpkg/Conan lockfile 或 vendored），依赖升级需走自动化 PR + 许可证复核。

---

## 5. 开放性与扩展机制

### 5.1 稳定 C ABI 插件 SDK

```c
// include/wrinkle/abi/plugin.h —— 纯 C，无 STL，无异常，无平台类型泄漏
#define WRINKLE_ABI_VERSION 1

typedef enum WrinkleCapability {
    WRINKLE_CAP_RENDER = 1u << 0,
    WRINKLE_CAP_AUDIO  = 1u << 1,
    WRINKLE_CAP_INPUT  = 1u << 2,
    WRINKLE_CAP_UI     = 1u << 3,
    WRINKLE_CAP_TOOL   = 1u << 4,
    WRINKLE_CAP_SCRIPT = 1u << 5,
} WrinkleCapability;

typedef struct WrinklePluginDesc {
    uint32_t        abi_version;   // 必须为 WRINKLE_ABI_VERSION
    const char*     name;
    uint32_t        caps;
    WrinkleResult    (*init)(const WrinkleHost* host, void** out_user);
    void          (*shutdown)(void* user);
} WrinklePluginDesc;

WrinkleResult wrinkle_plugin_register(const WrinklePluginDesc* desc);  // core 侧回调
```

- **扩展点**：渲染后端、音频后端、输入源、前端 UI、工具面板、脚本宿主（Lua/Python）、数据探针（Trace 消费者）。
- **ABI 稳定性**：所有跨 ABI 结构体带 `size` 字段与保留位；**ABI v1 冻结后只增不改**；core 与插件可独立编译、独立发版。

### 5.2 RPC 与控制面（gRPC / JSON-RPC）

- 同一套控制面支持**进程内直连**与**跨进程 RPC** 两种模式（传输层替换，语义不变），因此 headless 集群测试与本地调试共用一套 API。
- 典型 API：`CreateInstance` / `LoadContent` / `Start` / `Pause` / `StepFrame` / `CaptureFrame` / `SubscribeTrace` / `SetConfig` / `GetTelemetry`。
- 用途：headless 自动化回归、云端兼容性测试集群、远程渲染与串流（**不含**任何内容分发）。

### 5.3 调试与回归工具链

| 工具 | 能力 | 产出 |
|---|---|---|
| **Recorder/Replayer** | 录制输入、时间源、IPC 事件、GPU 命令；确定性模式下可逐帧重放 | `.nrec` 记录文件（可入库，体积小、可 diff） |
| **Trace Viewer** | IPC / GPU / 内存访问的 ring-buffer 采样追踪，支持过滤与导出 JSON/Perfetto | Trace 文件 + CLI 分析 |
| **Shader Disasm** | ISA ↔ IR ↔ SPIR-V 三向可读反汇编，带源码/instruction 映射 | 文本/HTML 报告 |
| **Differ** | 两份 trace 或两个实现的输出做结构化 diff（CPU 寄存器、framebuffer hash、SPIR-V） | 差异报告，自动转为 Golden fixture |
| **Coverage Analyzer** | 统计 trace 中未命中的服务/命令 | "未命中 Top 20"，驱动 HLE 开发优先级 |

### 5.4 社区生态机制

- **兼容性清单**为数据文件（YAML）而非 wiki 文本，可被 CI、看板与 issue bot 消费。
- 公开 benchmark 看板：随版本发布性能曲线，任何回归可追溯到 PR。
- 插件市场索引（仅指向第三方仓库，不由本项目分发二进制）。
- RFC 流程：所有 breaking change、架构变更、新增模块必须走 RFC + ADR。

---

## 6. 开发路线图与里程碑

> 每个里程碑有明确的 **Exit Criteria**，未达标不进入下一阶段。

| 里程碑 | 主题 | 主要内容 | Exit Criteria |
|---|---|---|---|
| **M0** | 规格与实证 | 完成可行性报告、实施计划、yuzu 源码实证分析、架构定稿（ADR 0001~0005） | 三份文档定稿并通过架构评审；8 项待校正条目均有实测数据 ✅ 已完成 |
| **M1** | 工程地基（4~6 人月） | CMake Presets + 工具链矩阵 + CI + REUSE/合规门禁 + 日志/配置 + platform 抽象 + bench 基线 + **Memory 子系统（四级路径）** + **虚拟时钟 `VirtualScheduler`（确定性前提）** | headless 可启动；ASan/UBSan/TSan 在本机自动跳过（Linux CI 启用）；内存与时钟 bench 达标；🔬 已实测 try_resolve_fast≤0.5ns、advance≤1.7ns；**Memory 四级路径 + VirtualScheduler 已实现并测试通过** |
| **M2** | CPU 与内核（8~14 人月） | `ICpuBackend` V0（dynarmic binding）+ Kernel 线程/同步/IPC transport/SVC 分发 | 自制 homebrew 可执行；CPU 指令 fixture 通过率 ≥ 99.5%；TSan 干净 |
| **M2-A** 🔬 | **CPU 参考实现**（M2 的前置切片，2~4 人月） | `ICpu` 真实实现 + AArch64 子集解释器 + constexpr 机器码编码器 + 声明式指令 fixture 框架 + CPU 调度基准 | ✅ 已完成：37 条 fixture 100% 通过；headless 冒烟真正执行 ARM64 程序输出 `sum 1..10 = 55`；解释器基线 5.570 ns/instr（release）。作用是**先有回归网**，再换 dynarmic/JIT |
| **M2.5** 🔬 | **工具链最小可用**（新增，2~3 人月） | Record/Replay + IPC Trace + 差分框架 + 首批黄金 fixture；让后续 GPU/HLE 开发全程跑在回归网上 | 可对 M2 状态做确定性回放；Differ 能对比两份 trace；至少有 1 组服务黄金 fixture 在 CI 运行 |
| **M3** | 图形（18~30 人月） | GPU 前端（命令处理器 + 状态跟踪 + Macro 解释器）+ Shader IR → SPIR-V + RHI/Vulkan 1.3 + 异步编译与 cache | 首帧出图；≥ 15 款 homebrew/2D 游戏画面正确；着色器黄金/差分门禁在跑；着色器路径 0 崩溃 |
| **M4** | 系统服务/音频/输入（14~24 人月） | HLE 服务扩展到前 40~60 个核心服务（数据表驱动）+ 音频后端 + 输入 + Applet/Shell | ≥ 15 款商业游戏可进入游戏内且音频正常；平均帧时间达标；🔬 注意样本有 352 个服务实现类 / 27.8% 逻辑量，勿低估 |
| **M5** | 工业化与开放（10~18 人月） | 插件 ABI v1 + SDK + 示例插件 + gRPC/JSON-RPC + 反汇编/兼容性清单 + 性能看板 | 第三方示例插件可编译运行；headless 集群测试 Demo；≥ 100 款公开兼容列表 |
| **M6** | 生态与多平台 | 文档站、公开基准、贡献者流程成熟；降级后端（GL / Metal / D3D12）与 Android/Mac 评估启动 | 稳定 Release + 公开看板 + 治理流程文档齐全 |

**🔬 修订后的资源与工期**

- **累计到 M5 ≈ 54~92 人月；1.0 工业级发布 ≈ 70~110 人月。**
- 3 人全职团队 ≈ **30 个月**；5 人团队 ≈ 18 个月。此数字应写入 README 与治理文档，避免社区误判为短期项目。
- GPU + 着色器（M3）占 31.3% 逻辑量，是咽喉；HLE 服务（M4）以 27.8% 紧随其后 —— **两者合计约 59%，应占整体资源约 55%~60%**；工程地基与质量体系（M1 / M2.5 / M5）约占 25%，属于"不直接可见但决定寿命"的投入。

---

## 7. 风险与应对措施

| # | 风险 | 等级 | 影响 | 缓解措施 | 触发升级的条件 |
|---|---|---|---|---|---|
| R1 | **法律 / DMCA**（权利方投诉导致仓库下架） | 致命 | 项目中止 | 自研主体 + 宽松许可；实体资产零收录；多托管镜像 + IPFS/torrent 发布；ADR 记录合规策略 | 收到任何停止函 → 立即启动合规应急流程并通知社区 |
| R2 | **许可污染**（GPL 代码混入 MIT 主体） | 致命 | 许可被迫变更 | `third_party/reference/` 不参与构建；REUSE lint + check-licenses + 相似度提醒；DCO/CLA；**分离作业流程** | 发现污染 → 立即 revert 并评估影响面 |
| R3 | **GPU/着色器复杂度失控**（最可能的进度杀手） | 高 | M3 长期无法达标 | 先建断言式状态跟踪与差分/Trace 工具，再写绘制路径；早期引入 **fixture 驱动的 IR 开发**；GPU engine 按 command group 增量解锁 | M3 连续两个月无实质进展 → 缩减范围到 2D / 子集 |
| R4 | **C++26 编译器不成熟 / 行为差异** | 高 | Windows（首要平台）构建失败或行为不一致 | 分层语言策略 + `#feature-test` 降级；CI 强制 `c++23-fallback`；禁止 Contracts 作为逻辑依赖 | 某编译器出现 ABI/代码生成缺陷 → 冻结该特性使用并记录规避 |
| R5 | **性能不达标**（为性能牺牲架构或反向偷工） | 高 | 项目"能跑但不可用" | bench 门禁 + 热路径零税规则；新增抽象必须有可测量的开销证明；帧预算看板常驻 | 帧时间超预算 20% → 冻结新特性、进入专项优化 |
| R6 | **人力 / 贡献者流失** | 中高 | 进度停滞 | 文档驱动 + ADR + 良好 DX（一条命令构建）；小任务标签与贡献梯度；测试中台降低上手门槛 | 核心 maintainer < 2 人 → 冻结 breaking change，转入维护模式 |
| R7 | **确定性难以实现** | 中高 | 调试/回放工具失效 | 尽早引入虚拟时钟与 `IScheduler`（M1 就做），而不是后加 | 回放哈希不一致率 > 1/100 → 专项修复，暂停相关功能合并 |
| R8 | **依赖供应链风险**（依赖停产 / 许可变更 / 漏洞） | 中 | 构建断裂或合规风险 | 依赖最小化 + 锁定 + SBOM + 自动升级 PR + 许可证复核；优先 0BSD/MIT/Apache | 关键依赖许可变更 → 评估替换或 vendor 快照 |
| R9 | **范围蔓延**（提前做多机型 / Android / 高准确模式） | 中 | 资源被稀释 | 非目标清单写入 README 与治理文档；RFC 强制评审 | 出现未经 RFC 的范围扩张 → maintainer 一票否决 |
| R10 | **兼容性数据不足**（缺乏足够游戏样本进行验证） | 中 | 无法度量 KPI | 用 homebrew + 公开样例 + 集群自动化测试；headless 集群设计从 M1 预留 | — |

---

## 8. 当前进度与后续行动

| # | 事项 | 状态 |
|---|---|---|
| 1 | 输出 `docs/feasibility.md` 可行性评估报告 | ✅ 完成（v0.2，含实证校正） |
| 2 | 输出 `docs/project-plan.md` 项目描述与实施计划 | ✅ 完成（本文件，v0.2） |
| 3 | 获取参考源码 | ✅ 完成：Eden `989768aa`（GitHub 官方与镜像已被 DMCA 下架，改用自托管源），落盘 `third_party/reference/eden/` |
| 4 | 实证分析（LOC / 依赖矩阵 / 耦合热点 / 许可证） | ✅ 完成：`docs/yuzu-analysis.md` + `docs/deps-license.csv` |
| 5 | 用实证数据修订前两份文档 | ✅ 完成 |
| 6 | **M1 仓库骨架落地**（CMake Presets + 接口层 + 日志/配置 + 单测与基准脚手架 + CI/合规门禁框架） | ✅ 已完成并**本机实测通过**（GCC 16.1）：dev / cxx23-fallback / release-thinlto 三套预设构建+测试通过；asan/ubsan 因本机工具链不支持而自动跳过（CI 的 Linux job 启用）；首个性能基线 `try_resolve_fast = 0.353 ns/op` |
| 7 | **M1 收尾**：`PageTableMemory` 四级访问路径 + `VirtualScheduler` 虚拟时钟 | ✅ 已完成：4/4 用例通过；实测 `page_table_tlb_hit` 0.492 / `fastmem_direct` 0.393 / `advance_empty` 1.579 ns/op |
| 8 | **M2-A CPU 参考实现**：`ICpu` 真实实现 + AArch64 子集解释器 + constexpr 编码器 + fixture 框架 | ✅ 已完成并**本机实测通过**：37 条 fixture 100% 通过（0 失败）；headless 冒烟执行真实 ARM64 程序输出 `sum 1..10 = 55`；解释器基线 5.570 ns/instr（release）/ 6.895（dev）；dev / cxx23-fallback / release-thinlto 三套预设构建 0 警告 + 测试全过 |
| 9 | **M2-B 切片一（内核 V0）**：`Kernel` 确定性调度循环 + 线程状态机 + 句柄表 + 事件 + 表驱动 SVC 分发 + 两线程协作冒烟 | ✅ 已完成并**本机实测通过**：`src/core/kernel/{kernel,thread,handle_table,kevent}.{hpp,cpp}` 落地；CPU 侧补 `StopReason`/`svc_imm` 接缝；`test_kernel.cpp` 新增 11 个用例（含"黄金确定性双跑"对比）；顺带修复解释器 `b(0)` 自旋分支缺陷（落穿零区→未知指令），补 `branch_to_self_no_fallthrough` fixture（37→38）；dev 预设构建 0 警告、ctest 5/5、冒烟两线程各算 1..10 一致退出 0、调度 4 次切换；`scripts/dev-check.py` 全绿 |
| 10 | **M2-B 切片二（CPU 后端接口倒置 + HLE 服务数据表）**：`ICpuBackend` V0 抽象（依赖倒置，内核不再依赖具体 `CpuBackend`）+ 统一分发表 `DispatchTable` + `ServiceRegistry` + `CallService` SVC + 脚本化 mock 后端黄金测试 | ✅ 已完成并**本机实测通过**：`ICpu`（旧名）重命名为 `ICpuBackend` 并补齐接缝方法（`StopReason`/`svc_imm`/`regs`/`halted`/`last_error`），接口层前向声明 `Regs` 实现零耦合；`Kernel` 改为持有 `ICpuBackend&` 且不再 `#include "core/cpu/cpu.hpp"`（依赖方向 `kernel → interface`）；`DispatchTable<Key,Handler>` 统一驱动 SVC 与未来服务分发（core 零 if-else）；`ServiceRegistry` 落地 `IServiceRegistry` 并注册内置示例服务；`test_cpu_backend_interface.cpp` 用**脚本化 mock 后端**驱动内核产出与真实 ARM 解释器**逐字节一致**的两线程轨迹，作为"后端可替换"的判定性证据；8/8 连续运行稳定、`dev-check.py` 全绿。⚠️ 修复一个测试期偶发崩溃：`setup_memory` 把内存页后备 vector 建为局部变量致 `PageTableMemory` 持悬垂指针（释放后使用）→ 改为调用方持有后备向量，崩溃根除 |
| 11 | **M2-B 切片三（IPC transport）**：消息封送 + `svcSendSyncRequest` 语义 + 真实 HLE 服务骨架 | ✅ 已完成并**本机实测通过**：`ipc_message.hpp` 定义 V0 定长 IPC 消息布局（command_id + args[4] + result 共 48B）与 guest 内存封送/解封；`Kernel` 增加 `IMemory&`（依赖仍全为接口层）与 `Session` 句柄表，新增 `svc::ConnectToService`(0x0F)/`svc::SendSyncRequest`(0x10)，经 `ServiceRegistry` 的 `IpcHandler` 分发表（复用 `DispatchTable`）分发；首个"活在 kernel 之外"的真实 HLE 服务骨架 `hle::time_service`（GetCurrentTime/GetCurrentTick/Echo）以数据表方式注册，内核零具体服务逻辑；冒烟与 `test_kernel.cpp::test_ipc_transport` 端到端验证双向封送（Echo 42 → 退出码 42，未知命令返回错误码且不崩溃内核）；dev 构建 0 警告、ctest 全过、`dev-check.py` 全绿 |

**下一步落地优先级（建议）**

1. 先做 **零依赖、可离线编译**的最小骨架：顶层 CMake + Presets（dev / release / asan / ubsan / tsan / cxx23-fallback）+ 接口层头文件 + 一个 smoke 可执行体 + CTest。 ✅
2. 紧接建立 **合规与 CI 骨架**：`LICENSE`、`NOTICE.md`、`REUSE.toml`、`scripts/check-licenses.py`、`scripts/scan-assets.py`、GitHub Actions 三平台矩阵。 ✅
3. 再补 **`src/core/memory` 子系统与虚拟时钟** —— 🔬 实测它们本体很小（约 1.3k + 0.4k 行），早完成可最大程度降低后续设计风险。 ✅
4. **M2-A CPU 参考实现**（解释器 + 编码器 + fixture 框架）—— 先把"回归网"立起来，再换 dynarmic/JIT。 ✅
5. 接下来按 **M2-B（dynarmic binding + Kernel 线程/同步/IPC/SVC 分发）→ M2.5 工具链（回放/追踪/差分）→ M3** 顺序推进（工具链前置是本次实证最重要的流程修订）。

> **M2-B 切片一（内核 V0）已完成**：确定性调度循环 + 线程状态机 + 句柄表 + 事件 + 表驱动 SVC 分发已落地并通过 11 个内核用例（含黄金确定性双跑）。切片二已完成（详见进度表第 10 行）：`ICpuBackend` V0 抽象 + 统一分发表 + `ServiceRegistry` + `CallService` SVC + 脚本化 mock 后端黄金测试全部落地，`dev-check.py` 全绿。**切片三（IPC transport）已完成（详见进度表第 11 行）**：`ipc_message.hpp` 消息封送 + `ConnectToService`/`SendSyncRequest` SVC + `Session` 句柄表 + 真实 HLE 服务骨架 `hle::time_service`，内核仍零具体服务逻辑，`dev-check.py` 全绿。
**M2.5（工具链：Record/Replay + IPC Trace + Differ）已完成**：内核可观测事件（SVC / IPC / 上下文切换 / 线程生命周期）经可选 `replay::IRecordReplaySink` 发射为规范文本轨迹，可记录（`TraceRecorder`）、可回放校验（`TraceVerifier` 逐条比对、首处分叉即中断）、可 Differ 比对（`wrinkle_trace_diff` CLI）；`test_trace.cpp` 端到端验证"记录→同程序再跑→轨迹一致"，`dev-check.py` 全绿。
> **M2-B 的输入已就绪**：`ICpu` 接口与 `CpuBackend` 已定稿，dynarmic 实现可以平行替换解释器而不动上层；fixture 框架会原样复用为 JIT 路径的黄金测试集。
> **M2-B 需要用户介入吗**：不需要。**M3 首次需要用户自持资产**（本机 dump 的 prod.keys + 固件），届时会明确列出所需文件与放置位置。
> **下一步**：进入 **M3（图形）** 或 **M4（HLE 服务铺开：fs/hid/sm/loader）**。M2-B 三切片 + M2.5 回放网已交付：接口倒置 → 服务数据表 → IPC transport → Record/Replay + Trace/Differ，内核的"进程/线程/同步/IPC/SVC 分发"骨架齐备，且具备确定性回放能力，可作为 M3 真实 HLE 服务与图形栈的底座与调试手段。
