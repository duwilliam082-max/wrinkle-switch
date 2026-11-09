# ADR 0007: M2-B 切片二范围 —— CPU 后端接口倒置与 HLE 服务数据表

- 状态：Accepted（2026-10-24）
- 决策人：William
- 关联：project-plan.md §6（M2-B）、§8；progress-log.md

## 背景与问题

M2-B 切片一交付了内核 V0（确定性调度 + 线程状态机 + 句柄表 + 事件 + 表驱动 SVC），但 `Kernel`
直接持有具体类 `CpuBackend&`，并通过 `cpu_.stop_reason()` / `cpu_.svc_imm()` / `cpu_.regs()`
读取 SVC 陷入信息。这导致两个隐患：

1. **后端不可替换**：未来挂 dynarmic/JIT 后端必须改内核，违背"先立回归网、后端可平行替换"的 M2-B 初衷。
2. **接缝未上提**：`ICpuBackend` 在 `subsystems.hpp` 里只有一行前向声明，真正被 `CpuBackend`
   实现的接口叫 `ICpu`，且仅含 `run_slice` 等 4 个方法，**没有** SVC 陷入所需的接缝方法。

同时 `IServiceRegistry`（`subsystems.hpp:67`）只有声明、无实现；内核 SVC 分发是手工 `for`
循环 + `static constexpr` 数组，未形成可复用于"服务"的统一分发表机制，不满足"core 禁散落 if-else"纪律。

## 决策

将切片二定为**接缝/解耦改造 + 注册表基础设施**，行为语义零改动（调度、线程、SVC ABI 全部保持），
确定性不变量不变。分两柱：

### 柱 A —— `ICpuBackend` V0 抽象（依赖倒置）
- 重命名 `ICpu` → `ICpuBackend`（与 `IGpu`/`IRenderBackend`/`IServiceRegistry` 命名一致），
  删除失效前向声明。
- 在 `ICpuBackend` 上补齐接缝方法：`enum class StopReason{Budget,Svc,Halted}`、
  `StopReason stop_reason() const`、`u64 svc_imm() const`、`Regs& regs()`/`const Regs& regs()`、
  `bool halted() const`、`std::string_view last_error() const`。`run_slice` 签名保持
  `Result<u64>`（tick 数），stop reason 用访问器区分（V0 最小改动）。
- `Kernel` 改为持有 `ICpuBackend&`，移除对 `core/cpu/cpu.hpp` 的 include。
  依赖方向变为 `kernel → interface`（cpu 仍实现 interface）。
- 新增 **mock `ICpuBackend`** 测试：用脚本化后端驱动 `Kernel` 产出与解释器后端
  **逐字节一致**的黄金轨迹，作为"后端可替换"的判定性证据。

### 柱 B —— HLE 服务数据表注册机制
- 具体化 `ServiceRegistry`（实现 `IServiceRegistry`）。
- 引入**统一分发表** `DispatchTable<Key, Handler>`：把现有 SVC 表（5 项）迁入，
  使"SVC 号→处理器"与未来的"服务 id→处理器"共用一套零 if-else 机制。
- 注册 1 个示例服务，新增 SVC `CallService(id, x0..x3)` 经 `ServiceRegistry` 分发，
  以寄存器直传为载荷（结构化消息封送延到切片三），端到端验证"注册→查找→分发"闭环。

## 范围边界（防范围蔓延，对应 R9）

- **不做**：真实 IPC 消息封送、`svcSendSyncRequest` 语义、真实 HLE 服务（fs/hid/sm）、
  dynarmic 后端实现、跨进程/序列化。
- 上述均留待切片三 / M3 / M4。

## 依赖与接口衔接（切片一 → 切片二）

| 切片一交付 | 切片二衔接 |
|---|---|
| `Kernel` + 线程/事件/句柄表/SVC 表 | 不变；仅把"读 SVC 号"路径从具体类提到接口，SVC 表改为统一分发表 |
| `CpuBackend::StopReason` / `svc_imm()` | 上移到 `ICpuBackend` |
| `regs()` 用于上下文切换 | 继续经接口 `regs()` 访问（V0 直接暴露 `Regs&`） |
| `IServiceRegistry`（仅声明） | 给出具体实现 + 服务表 |

## 验收标准

1. `Kernel` 源不再 `#include "core/cpu/cpu.hpp"`；只依赖 `core/interface/*`（依赖倒置证明）。
2. mock 后端黄金测试通过：同输入下 mock 后端与解释器后端产出**相同执行指纹**
   （切换次数 / 终止码 / 内存写）。
3. 现有 `test_kernel.cpp` 黄金双跑仍绿；`scripts/dev-check.py` 全绿。
4. `ServiceRegistry` 实现 `IServiceRegistry`；服务经数据表注册，core 内分发零 if-else。
5. 性能不回归：`cpu_dispatch_loop` 基线（~6.4ns/instr）偏差 < 5%（接缝方法仅在 SVC/切换边界调用）。

## 开发任务与优先级

- P0（必做）：T1 重命名 ICpu→ICpuBackend；T2 扩展接缝方法；T3 CpuBackend 升 override；
  T4 Kernel 依赖 ICpuBackend& 并去 include；T5 mock 后端黄金测试。
- P1：T6 ServiceRegistry 实现；T7 统一分发表 + SVC 表迁移；T8 示例服务 + CallService SVC。

## 验证方式

- 单元：`test_cpu_backend_interface.cpp`（mock 后端 golden）；`test_kernel.cpp`（既有黄金双跑）。
- 回归：`dev-check.py` 全绿（ctest 5/5、冒烟、4 项 CPU 基准、两合规门禁）。
- 依赖方向：grep 门禁确认 `kernel.{hpp,cpp}` 不再 include 具体 cpu 头。

## 交付产物

| 文件 | 说明 |
|---|---|
| `docs/adr/0007-m2b-slice2-scope.md` | 本 ADR |
| `src/core/interface/subsystems.hpp` | `ICpuBackend`（由 `ICpu` 改名扩展） |
| `src/core/cpu/cpu.hpp` `cpu.cpp` | `CpuBackend : public ICpuBackend` |
| `src/core/kernel/kernel.hpp` `kernel.cpp` | 依赖 `ICpuBackend&`；SVC 表迁统一分发表 |
| `src/core/kernel/dispatch_table.hpp` | 通用分发表 |
| `src/core/kernel/service_registry.hpp` `service_registry.cpp` | `ServiceRegistry` 实现 |
| `tests/unit/test_cpu_backend_interface.cpp` | mock 后端 golden 测试 |
| `CMakeLists.txt` `tests/CMakeLists.txt` | 新源接入 |
