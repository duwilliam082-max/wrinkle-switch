# Wrinkle26

> 用 C++26 重写的全新、解耦、性能优先、工业级、开放性强的开源模拟器平台。
> Switch 是它的第一个 Machine Target —— 但它不是一个"移植版"。

## 为什么存在这个项目

既有的 Switch 模拟器证明了这条路走得通，但也留下三个结构性问题：

1. **耦合**：`Core::System` 以引用形式被 2,360 处、817 个文件依赖（见`docs/yuzu-analysis.md`），导致 GPU 后端不可替换、模块不可单独测试。
2. **缺乏回归网**：参考实现有 418,837 行真实逻辑，却只有 1,787 行测试（0.43%），没有黄金测试、没有回放测试、没有性能基线 —— 这就是它"修 A 坏 B"的结构性原因。
3. **历史包袱**：Qt 前端占 10.6%，多套冗余着色器后端，还有 **73,436 行把厂商字体/系统档案内嵌进源码**的做法（本项目严令禁止）。

Wrinkle26 的立身之本是：**自研主体 + 宽松许可（MIT OR Apache-2.0）+ 数据表驱动 + 测试先行**。

## 关键文档

| 文档 | 内容 |
|---|---|
| `docs/feasibility.md` | 技术可行性评估：可复用性分层、C++26 收益/风险矩阵、工作量、关键难点 Top 10、法律合规 |
| `docs/project-plan.md` | 项目描述与实施计划：目标范围、架构模块划分、性能优化、工业级标准、开放性机制、路线图、风险登记 |
| `docs/yuzu-analysis.md` | 源码实证分析：LOC、依赖矩阵、耦合热点、资产分层、许可证 |
| `docs/deps-license.csv` | 依赖与许可证矩阵 |

## 硬性原则（写进每一条 PR）

- **独立性**：`third_party/reference/` 是只读参考区，**不参与任何构建**，且被 `.gitignore` 排除。
- **实体资产零收录**：不提供、不收录、不分发密钥、固件、游戏镜像与任何版权素材；运行时资产必须由用户自持并从用户数据目录加载。
- **热路径零税**：每 load/store、每 dispatch、每 shader-emit 循环，禁止虚调用、`std::function`、异常、动态分配、运行时格式化。
- **确定性优先**：时间只能来自 `IScheduler`；`Deterministic` 模式下禁止读取宿主时钟与依赖抢占顺序。
- **依赖最小化**：目标初始依赖 ≤ 15 条；ffmpeg / libusb / quazip 等 LGPL 依赖只做可选插件。

## M1 骨架 + M2-A CPU 子系统

当前仓库已完成 **M1 骨架**与 **M2-A（AArch64 子集解释器）**，刻意保持**零外部依赖**，因此可完全离线构建：

```bash
cmake --preset dev
cmake --build --preset dev
ctest  --preset dev
./build/dev/wrinkle_smoke                  # headless 冒烟应用（会真正执行一段 ARM64 程序）
./build/dev/bench/wrinkle_bench_cpu        # CPU 调度基准
./build/dev/bench/wrinkle_bench_memory     # 内存快路径微基准
```

> Windows + MSYS2/MinGW 工具链提示：将 `C:\msys64\ucrt64\bin` 加入 PATH 后使用上述命令。

### 历史状态（2026-10-22，本机 GCC 16.1 + CMake 4.3 + Ninja；以下为当时数据，当前状态见下一节）

| 预设 | 结果 |
|---|---|
| `dev` | ✅ 配置 → 构建（0 警告）→ 测试 5/5 通过（当时 37 条 CPU fixture，**当前 74 条**）→ `wrinkle_smoke` 输出 `sum 1..10 : 55` → 4 个基准均出实测数 |
| `cxx23-fallback` | ✅ 强制 C++23 仍可配置/构建/测试（降级路径有效） |
| `asan` / `ubsan` | ⚠️ 本机 MSYS2 UCRT64 GCC 不支持 sanitizer，构建系统自动跳过并告警；Linux/macOS CI 将实际启用 |
| `release-thinlto` | ✅ 构建 + 测试 5/5 通过 + 冒烟通过（新增同名 test preset） |

**M1 子系统已实现并通过测试：**
- `PageTableMemory`：四级访问路径（inline fast → 单项 TLB → 页表 walk → 可选 fastmem），跨页读写、unmap、SMC 失效钩子均有测试
- `VirtualScheduler`：真实虚拟时钟与最小堆调度队列，按虚拟时间顺序触发回调，支持取消（懒删除）

**M2-A 子系统已实现并通过测试：**
- `AArch64Interpreter`：A64 指令子集解释器（数据处理立即数/移位寄存器、逻辑、标志位、条件/比较/无条件分支、`BL`/`RET`、LDR/STR、`SVC` 陷入、`HLT` 停止），含 NZCV 计算与条件码表
- `CpuBackend`：`ICpu` 的真实实现，`run_slice()` 按时间片推进，遇 `SVC` 陷入宿主、遇未实现指令/访存故障返回错误
- `asm.hpp`：constexpr AArch64 **机器码编码器**，让 fixture / 基准 / 冒烟程序共用同一份位域定义（避免手写十六进制出错）
- `fixture.hpp` + `fixture.cpp`：声明式指令 fixture 框架（初始寄存器 + 指令序列 + 期望寄存器/PC/NZCV/内存/停止原因）
- `tests/unit/test_cpu_fixture.cpp`：**当时 37 条 fixture 全部通过（当前 74 条，见 `docs/cpu-coverage.md`）**，覆盖搬移、算术、逻辑、标志、分支、调用返回、循环、访存、陷入、停止、未实现指令、访存故障
- `src/app/main.cpp`：headless 冒烟应用**真正执行 ARM64 程序**（求 1..10 之和 = 55），不再只是接口连通性检查

**实测性能基线（2026-10-22，作为回归门禁起点）：**

| 指标 | 实测（dev / release） | 预算 |
|---|---|---|
| `try_resolve_fast`（LinearMap） | 0.359 ns/op | ≤ 3 ns |
| `page_table_tlb_hit`（TLB 命中路径） | 0.492 ns/op | — |
| `fastmem_direct`（fastmem 窗口） | 0.393 ns/op | — |
| `advance_empty`（空队列推进时钟） | 1.579 ns/op | — |
| `advance_100pend`（100 个 pending） | 1.628 ns/op | — |
| `cpu_dispatch_loop`（解释器纯调度） | 6.67~7.10 / **5.570** ns/instr | ≤ 50 ns/instr |
| `cpu_load_store_loop`（解释器含访存） | 8.52~8.59 / **7.327** ns/instr | — |

> 解释器是"正确性优先"的参考实现，不是性能实现。上面两行的价值在于：给 M2-B 引入 dynarmic/JIT 提供**可复现的对照组**，并在译码退化时立刻报警。

已包含：

- `include/wrinkle/abi/` —— 稳定 C ABI 与插件 SDK（纯 C，无 STL 泄漏）
- `src/core/interface/` —— 接口层：`IMemory` / `ICpu` / `IGpu` / `IScheduler` / `IServiceRegistry` / `ITrace` / `CoreContext`
- `src/core/memory/` —— `LinearMapMemory`（最小可用）+ `PageTableMemory`（四级访问路径）
- `src/core/cpu/` —— M2-A：`registers.hpp` / `aarch64_interpreter.{hpp,cpp}` / `cpu.{hpp,cpp}` / `asm.hpp` / `fixture.{hpp,cpp}`
- `src/core/kernel/virtual_scheduler.hpp` —— 虚拟时钟与确定性调度
- `src/platform/` —— 平台抽象（**唯一允许出现平台 `#ifdef` 的地方**）
- `src/core/log/` —— 统一日志（默认关闭 trace，禁止记录密钥与内存内容）
- `tests/`、`bench/` —— 零依赖测试与微基准（后续可平滑迁移到 GoogleTest / Google Benchmark）
- `scripts/check-licenses.py`、`scripts/scan-assets.py` —— CI 合规门禁
- CMake Presets：`dev` / `release-thinlto` / `asan` / `ubsan` / `tsan` / **`cxx23-fallback`**（强制验证 C++23 降级路径）

## 当前已验证状态（2026-11-28）

> 以下数字为本机实测快照；**权威口径以生成物为准**，避免硬编码漂移：
> 行覆盖率与工具链版本见 `docs/coverage-baseline.md`，CPU fixture 编码类覆盖见 `docs/cpu-coverage.md`，
> 逐刀验收证据见 `docs/remediation-plan.md` §11，审计结论见 `docs/code-audit-2026-11-17.md`。

| 阶段 | 当前状态 |
|---|---|
| **M2.5** | Record/Replay + IPC Trace + `wrinkle_trace_diff` 差分框架已落地；轨迹格式 **v2**（Gpu/Frame 用 `seq=`，内核用 `tick=`，一次切换不做双格式，见 `docs/trace-format-v2.md`） |
| **M3** | GPU 前端（Fermi/Maxwell 命令处理 + Macro 解释器）、软件后端三命令（Clear/Blit/DrawTriangles）、BlockLinear 双布局 blit、Shader ISA 9 条 + IR 解释器、Vulkan 真实 GPU 后端均已实现；`m3 macro value = 0x00000025` 等九项锚点逐位不变 |
| **Loader** | `key_vault`（prod.keys 解析）/ `firmware_catalog`（NCA/NSP 只读结构扫描）/ `wrinkle_keys` CLI 已落地；密钥与固件**永不入库**，仅从用户数据目录加载（见 `docs/m3-user-assets.md`） |
| **覆盖率** | 整体行覆盖率 **85.75%（3514/4098）**，`--min 84` 门禁通过；CPU fixture **74 条**全部通过 |

**四预设与一键验收**（Windows + MSYS2 需先把 `C:\msys64\ucrt64\bin` 加入 PATH）：

```bash
ctest --preset dev              # 6/6（含 tests/integration 九锚点）
ctest --preset cxx23-fallback   # 5/5（C++23 降级路径）
ctest --preset coverage         # 1/1
ctest --preset vulkan           # 6/6（设备测试默认 opt-in SKIP）
python scripts/dev-check.py --with-vulkan   # ALL PASS (FAIL=0 WARN=0 SKIP=0)
python scripts/coverage.py --no-configure --no-build --no-test --min 84
python scripts/check-arch.py . && python scripts/scan-assets.py .
python scripts/check-licenses.py docs/deps-license.csv
```

真实 GPU 设备测试（需本机驱动就绪）：`WRINKLE_VULKAN_DEVICE_TESTS=1 build/vulkan/tests/wrinkle_tests`，
Clear/Blit/Draw 与软件后端逐位一致；后端能力集合由 `IRenderBackend::supports(Layout)` 协商
（Vulkan v0 仅 Pitch，BlockLinear 在提交前显式拒绝，见 `docs/adr/0008-vulkan-dependency.md` §12）。

**已知未闭合**：GitHub Actions 端到端负向验证需外部 remote/认证触发（本地等价命令已正负向验证）；
`deps-license.csv` 中 7 项因缺 cpmfile 具体 URL 仍标「待复核」，详见 ADR 0008 §13。

## 语言策略

```text
Tier-0 禁用：Contracts 等争议/未稳定特性（不得成为逻辑依赖，不得进入热路径）
Tier-1 核心：C-like core + std::simd + mdspan/flat_map/expected + constexpr 表
Tier-2 工程层：reflection（IPC/Trace/Config）、std::execution（IO/worker/setup），且必须配 C++23 fallback
```

构建系统会优先尝试 C++26，**不可用时自动降级到 C++23**；`cxx23-fallback` preset 在 CI 中强制验证降级路径始终可用。

## 时间表（请勿误判）

实证校正后的估算：累计到 M5 约 **54~92 人月**，工业级 1.0 约 **70~110 人月**。
3 人全职团队约需 **30 个月**。这不是一个短期项目 —— 请参考 `docs/project-plan.md` §6 的里程碑与 Exit Criteria。

## 许可

主体：**MIT OR Apache-2.0**（见 `LICENSE`）。合规说明见 `NOTICE.md` 与 `REUSE.toml`。
本仓库不收录任何第三方参考实现源码。
