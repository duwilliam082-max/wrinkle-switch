# Wrinkle26 进度与验收日志

> 本文件是持续维护的机器可读进度/验收记录，与 `README.md` 的状态段、`docs/project-plan.md §8` 互为补充。
> 更新原则：每次完成一个里程碑切片或解决一个阻塞项，追加一条记录；不要删除历史。

---

## 当前状态（2026-10-31）

| 里程碑 | 主题 | 状态 |
|---|---|---|
| M0 | 规格与实证（feasibility / project-plan / yuzu-analysis / ADR） | ✅ 已完成 |
| M1 | 零依赖骨架（CMake Presets / 接口层 / smoke / CTest） | ✅ 已完成 |
| M2-A | CPU 参考实现：AArch64 子集解释器 + constexpr 编码器 + fixture 框架 + CPU 基准 | ✅ 已完成（37→38 条 fixture 100% 通过；冒烟跑通 `sum 1..10 = 55`） |
| M2-B 切片一 | 内核 V0：确定性调度循环 + 线程状态机 + 句柄表 + 事件 + 表驱动 SVC 分发 + 两线程协作冒烟 | ✅ 已完成（11 个内核用例含黄金确定性双跑；dev 构建 0 警告、ctest 5/5、调度 4 切换） |
| M2-B 切片二 | `ICpuBackend` V0 抽象（依赖倒置）+ 统一分发表 + `ServiceRegistry` + `CallService` SVC + 脚本化 mock 后端黄金测试 | ✅ 已完成（`Kernel` 仅依赖 `ICpuBackend`；跨后端轨迹逐字节一致；dev 构建 0 警告、ctest 5/5、dev-check 全绿） |
| M2-B 切片三 | IPC transport：消息封送 + `svcSendSyncRequest` 语义 + 真实 HLE 服务骨架（time） | ✅ 已完成（`ipc_message` 封送 + `Session` 句柄表 + `ConnectToService`/`SendSyncRequest` SVC + `hle::time_service` 数据表注册；内核零具体服务逻辑；端到端双向封送验证；dev-check 全绿） |
| M2.5 | 工具链：Record/Replay + IPC Trace + Differ | ✅ 已完成（`replay::IRecordReplaySink` 可选轨迹发射 + `TraceRecorder`/`TraceVerifier`/`TraceStore`/`wrinkle_trace_diff`；`test_trace.cpp` 端到端验证记录→回放一致；dev-check 全绿） |
| M3 v0 切片 | 图形合成路径：RHI 命令层 + 确定性软件后端 + pushbuffer 命令处理器 + Fermi2D + 合成首帧 + 帧哈希回放 + Shader 译码表 | ✅ 已完成（零资产：合成命令流驱动，首帧哈希 `0x61D05E6725BD8325` 双跑一致；dev 构建 0 警告、ctest 5/5、合规扫描 0 findings） |
| M3.1 切片 | 图形栈增量：缩放 blit（32.32 最近邻）+ BlockLinear swizzle 纹理引擎 v0 + 2D 双布局 blit + Shader ISA 扩容（9 条）+ IR 软件解释器 | ✅ 已完成（修复 MOV32I 立即数位宽 bug（20→32 位）；首帧哈希与 v0 逐位一致（回归锚点）；ctest 5/5、合规 0 findings） |
| M3 资产接缝 | Loader/Crypto 首片：`KeyVault`（prod.keys 解析 + 非敏感报告）+ `FirmwareCatalog`（固件目录结构扫描）+ `wrinkle_keys` 自检 CLI | ✅ 已完成（零资产：合成 fixture 验收；密钥值只驻留内存，报告/错误均不含任何值；ctest 5/5、合规 0 failure） |
| M3.2 切片 | MME 宏解释器 + Maxwell3D 骨架：32 位宏指令集（ALU/立即数/位域/读/分支含延迟槽）+ 宏上传/绑定/调用垫 + 宏发射经正常方法路径回放进轨迹 | ✅ 已完成（黄金循环程序全链：上传→绑定→调用→4 次方法发射，宏值 0x25 双跑确定性；三帧哈希与 M3.1 逐位一致；ctest 5/5、合规 0 findings） |
| M3.3 切片 | 3D 绘制路径 v0：三角形光栅化——rt[0]/视口/顶点流/属性/draw 寄存器族 + RHI DrawTriangles + 软件光栅化器（像素中心采样、重心插值）+ 宏发射绘制 | ✅ 已完成（原始计划"画三角形"里程碑；覆盖集黄金点 px+py≤255 + 双重心插值黄金点；三角形帧哈希 0x44618CCE24926125，三个既有锚点哈希不变；ctest 5/5、合规 0 findings） |
| M3.4 切片 | 索引绘制 + 三角形带/扇：IndexBuffer 寄存器族 + U8/U16/U32 索引 + Strip/Fan 图元装配（RHI Topology/IndexFormat） | ✅ 已完成（U16 索引四边形拼屏 + U32 乱序索引映射；Strip/Fan 区分点 (254,252) 黄金验收；索引四边形帧哈希 0x83B8F37DDC322325，五个锚点不变；ctest 5/5、合规 0 findings） |
| M3.5 切片 | 绘制路径语义增强：属性任意槽绑定（扫描 32 槽按格式识别位置/颜色）+ 帧缓冲 Alpha 混合（D3D/GL 编码归一化、逐通道求值） | ✅ 已完成（换槽属性黄金 + 混合黄金 0xBF00807F（alpha 通道 a²+(1−a) 手算钉死）三编码路径一致；混合帧哈希 0x83E03896B8BE9B25，六个锚点不变；ctest 5/5、合规 0 findings） |
| M3.6 切片 | 深度测试 v0：zeta 表面（Z32F）+ 逐帧深度清除 + 4×f32 位置（含 Z 与视口 z 变换）+ 逐像素深度比较/写入（CompareOp 规范化） | ✅ 已完成（三连绘制黄金：红过→绿拒→蓝覆盖 + zeta 存值验证；深度帧哈希 0xA4A997347FF28325，七个锚点不变；ctest 5/5、合规 0 findings） |
| M3.7 切片 | 顶点着色器执行：program_region + pipeline 绑定（VertexB 恒启用语义）+ IR 解释器接入绘制路径（逐顶点执行 + 输入/输出寄存器契约） | ✅ 已完成（恒等程序零扰动 + 平移程序移入/移出区分点 + 双栈哈希一致；着色器帧哈希 0xBF1A78807BB46CE5，八个锚点不变；ctest 5/5、合规 0 findings）——**零资产路径收官** |
| M3 余量（阻塞项，非纯软件可完成） | ① Shader IR→SPIR-V + Vulkan 后端（需依赖决策：≤15 条红线 + 许可筛查）② homebrew 验收（需 NRO/Loader/VI 整链，属 M4 边界）③ 真实内容验证（需 OLED 改装完成 + 用户自持资产 dump） | ⛔ 显式阻塞（原因独立于代码，见 m3-user-assets.md / project-plan.md） |
| M4 | 系统服务 / 音频 / 输入 | ⬜ 未开始 |
| M5 | 工业化与开放（插件 ABI v1 + SDK + gRPC/JSON-RPC） | ⬜ 未开始 |

**功能完成度估计：约 24%**（已落地地基 + CPU 子集 + 内核 V0 调度 + 后端接口倒置与服务数据表 + IPC transport + Record/Replay 轨迹工具链 + M3 图形栈零资产路径收官 v0→M3.7（2D/纹理/着色器/宏/绘制/索引/混合/深度/顶点着色执行/资产接缝）；距"能跑商业游戏"尚缺被阻塞的 M3 剩余三项→M4/M5）。

---

## 近期变更（2026-10-24）

- **M2-B 内核 V0（切片一）落地**：新增 `src/core/kernel/{kernel,thread,handle_table,kevent}.{hpp,cpp}`；CPU 侧补 `CpuBackend::StopReason` 与 `svc_imm()` 接缝；`tests/unit/test_kernel.cpp` 新增 11 个用例（状态机 / 句柄代数耗尽 / 优先级 / 睡眠快进 / 事件信号与超时 / 死锁检测 / 未知 SVC / 非法句柄 / 预算耗尽 / **黄金确定性双跑**）；冒烟扩展为两线程协作（算 1..10 一致退出 0）。
- **解释器缺陷修复（由新内核用例暴露）**：`b(0)` 自旋分支（偏移 0）被 `step()` 的"pc 未变=顺序指令"启发式误判，落穿零填充区→未知指令。改为显式 `pc_dirty_` 标志；补 fixture `branch_to_self_no_fallthrough`（37→38）。这正是"先立回归网"价值的实证。
- **改名核查（Nova→Wrinkle）**：全仓源码/构建/文档/脚本/许可标注零残留；发现并修复陈旧 `build/` 缓存导致 cmake source-mismatch、以及 `scan-assets.py` 对 `build*/cmake-build-*` 变体目录的排除缺口（已改前缀匹配）。
- **验证**：dev 预设构建 0 警告、ctest 5/5、冒烟 `wrinkle26 smoke OK`、4 项 CPU 基准全在预算内、`scripts/dev-check.py` 全绿（含两合规门禁）。

## 近期变更（2026-10-24 · 续：M2-B 切片二）

- **CPU 后端接口倒置（依赖倒置核心目标）**：`ICpu`（旧名）重命名为 `ICpuBackend` 并补齐接缝方法（`StopReason`/`svc_imm`/`regs`/`halted`/`last_error`）；接口层仅前向声明 `Regs`、零耦合具体 cpu 类型；`Kernel` 改为持有 `ICpuBackend&` 且不再 `#include "core/cpu/cpu.hpp"`（依赖方向 `kernel → interface`）；`CoreContext`、`CpuBackend` 同步更新。
- **统一分发表 + HLE 服务数据表**：新增 `DispatchTable<Key,Handler>` 通用分发表（SVC 号与未来服务 id 共用一套零 if-else 机制）；`ServiceRegistry` 落地 `IServiceRegistry`（name→id 目录 + id→handler 分发表）；新增 `svc::CallService` 经 `ServiceRegistry` 分发；内置示例服务（echo：x0=x1+x2）证明"注册→查找→分发"闭环。
- **mock 后端黄金测试（解耦判定性证据）**：`tests/unit/test_cpu_backend_interface.cpp` 实现 `ScriptedCpuBackend`——非真实 CPU，仅用 `regs_` 里的逻辑程序计数器模拟与真实 CPU 完全相同的内核交互。同一"两线程求和+事件同步"逻辑分别由脚本后端与真实 ARM 解释器驱动，`Kernel`，产出**逐字节一致**的后端无关结果（退出码/内存和），并以 `static_assert` 证明内核依赖的是接口而非具体类。
- **偶发崩溃修复（测试期）**：`setup_memory` 把内存页后备 `vector` 建为局部变量，函数返回后 `PageTableMemory` 持悬垂指针→释放后使用→偶发 0xC0000005。改为调用方持有后备向量后，8/8 连续运行稳定、`dev-check.py` 全绿。
- **验证**：dev 预设构建 0 警告、ctest 5/5（含新增 `test_cpu_backend_interface` 与 `test_kernel` 服务用例）、冒烟两线程 `sum 1..10 = 55`、4 项 CPU 基准全在预算内、`dev-check.py` ALL PASS。

## 近期变更（2026-10-25 · M2-B 切片三：IPC transport）

- **消息封送（V0）**：新增 `src/core/kernel/ipc_message.hpp`——定长 IPC 消息布局（command_id + args[4] + result，共 48 字节）与 `read_ipc_message`/`write_ipc_reply`（guest 内存封送/解封，复用 `IMemory`）。
- **`Kernel` 增加 `IMemory&` 与 `Session` 句柄表**：依赖仍全为接口层（`ICpuBackend`/`IMemory`/`IScheduler`）；新增 `svc::ConnectToService`(0x0F) 与 `svc::SendSyncRequest`(0x10)，经 `Session` 句柄表把请求路由到服务 id。
- **`ServiceRegistry` 增加 `IpcHandler` 分发表**：`register_ipc_handler`/`dispatch_ipc`/`service_id(name)` 沿用 `DispatchTable` 零 if-else 机制，与 `CallService` 的寄存器参数路径共存。
- **真实 HLE 服务骨架 `hle::time_service`**：首个"活在 kernel 之外"的服务（GetCurrentTime/GetCurrentTick 返回虚拟时钟；Echo 演示命令用于确定性双向封送），以数据表方式注册；新建 `wrinkle_hle` 静态库并接入冒烟与测试，内核因此不持有任何具体服务逻辑（满足 project-plan.md 模块边界约束）。
- **端到端验证**：冒烟新增第三个线程走 `ConnectToService("time") → SendSyncRequest(Echo, 42) → Exit(42)`；`test_kernel.cpp` 新增 `test_ipc_transport` 断言退出码=42、回复 result=0、未知命令返回错误码且内核不崩溃；`Kernel` 构造点（`main.cpp`/`test_kernel.cpp`/`test_cpu_backend_interface.cpp`）补齐 `IMemory&`。
- **验证**：dev 预设构建 0 警告、ctest 全过（含 `test_ipc_transport`）、冒烟三线程（两线程 sum=55 + IPC 回合 42）通过、`dev-check.py` 全绿（含两合规门禁）。

## 近期变更（2026-10-25 · M2.5：Record/Replay + IPC Trace + Differ）

- **可观测事件模型**：新增 `src/core/kernel/trace.hpp`+`trace.cpp`——`TraceEvent`（Svc / Ipc / Switch / Thread 四类事件）+ `replay::IRecordReplaySink` 抽象 + 规范文本 `trace_line`（SVC/IPC 用十六进制、tick/tid 用十进制，确定性可 diff）。
- **`Kernel` 接入可选轨迹接收端**：新增 `set_trace_sink(replay::IRecordReplaySink*)`（默认 nullptr，热路径零税）；在 `dispatch_svc`/`svc_send_sync_request_`/`switch_to`/`create_thread`/`svc_exit_` 发射事件；`switch_to` 改为返回 `Status`，回放校验首处分叉即中断运行。
- **三件套就位**：`TraceRecorder`（写规范文本文件）、`TraceStore`（内存累积，测试用）、`TraceVerifier`（持有预期行序列、逐条比对、不一致即失败）、`diff_traces`（两份轨迹首次分叉检测）；`load_trace_lines`/`save_trace_lines` 做文件往返。
- **`wrinkle_trace_diff` CLI**：比对两份 trace 文件，一致退出 0、分叉退出 1 并报事件下标与两侧行。
- **端到端验证**：`tests/unit/test_trace.cpp` 用三线程场景（Sleep→Signal / Wait→Exit / Connect→SendSyncRequest(Echo 42)→Exit）验证"记录→同程序再跑→轨迹逐条一致"（回放校验），并覆盖文件保存/加载无损与 Differ 首次分叉检测；`main.cpp` 支持 `WRINKLE_TRACE=<path>` 环境变量落盘轨迹（默认无副作用）。
- **验证**：dev 预设构建 0 警告、ctest 全过（含 `test_trace`）、冒烟 `wrinkle26 smoke OK`、`dev-check.py` 全绿（含两合规门禁）。

## 近期变更（2026-10-29 · M3 v0：GPU 前端合成路径，零资产）

- **RHI 命令层（纯头文件）**：新增 `src/rhi/rhi.hpp`——渲染级 POD 契约（`Command{Clear|Blit}` / `SurfaceDesc` / `Rect` / `Format::Rgba8Unorm`），不含任何 Maxwell/Fermi 语义（满足架构表"RHI 不得理解引擎语义"约束）；`color` 打包 `A<<24|B<<16|G<<8|R`（小端直写即 R,G,B,A 字节序）。
- **确定性软件渲染后端**：新增 `src/backend/render_software.{hpp,cpp}`（`wrinkle_render_sw` 库）——在 `gpu::Memory` 上执行 Clear/Blit，断言式校验（格式/几何/矩形越界/非 1:1 一律显式报错，绝不静默裁剪）；观测计数（submit/present/executed）供测试断言。
- **GPU 显存与帧哈希**：新增 `src/core/gpu/gpu_memory.{hpp,cpp}`——平坦 4 MiB 显存 + 范围校验读写 + `fill32`；`hash()`（FNV-1a 64）作为"同输入必得同帧"的确定性指纹。
- **pushbuffer 命令处理器**：新增 `src/core/gpu/command.hpp`（位域事实：method bits 0:12 / subchannel 13:15 / count 16:28 / mode 29:31；`CommandWord::encode` 供 fixture）与 `src/core/gpu/gpu.{hpp,cpp}`（`wrinkle_gpu` 库）——四态提交模式状态机（Increasing / NonIncreasing / IncreaseOnce / Inline，传统模式 0/2 跳过），解码状态跨 `submit_command_list` 调用保留；puller 路由（BindObject/Nop/WaitForIdle，未知 puller 方法 OutOfRange）；子通道→引擎绑定与路由；`tick(frame_id)` 组帧（Clear 帧目标 + 引擎累积命令 → `IRenderBackend::submit` → 帧哈希 → `present`）。
- **关键实现事实**：BindObject 必须走 Increasing+数据字——Inline 参数域仅 13 位，装不下 16 位引擎类号（0x902D）；与真实命令流一致。
- **Fermi2D 引擎 v0**：新增 `src/core/gpu/fermi_2d.{hpp,cpp}`——寄存器语义数据表（`kFermiRegisters`，~40 项命名偏移，表外写入 OutOfRange）+ 命名常量表；写 0x237（`pixels_from_memory.src_y0` 高字）触发 blit 翻译；断言式语义子集（SrcCopy / 双表面 RGBA8(0xCF) / Pitch 布局 / layer=0 / depth=1 / du=dv=1<<32 的 1:1），32.32 定点源坐标取整部（>>32）。
- **GPU 事件接入 Record/Replay**：`TraceEvent` 扩展 `Gpu`（`G {tick} sub={} m=0x{:03X} v=0x{:08X}`）与 `Frame`（`F {tick} frame={} hash=0x{:016X}`）两类事件；`Gpu::set_trace_sink` 复用 M2.5 的 `replay::IRecordReplaySink`（默认 nullptr 零热路径税）；`IGpu` 新增 `submit_command_list(std::span<const u32>)` 接缝（`NullGpu` 同步适配）。
- **库边界调整**：`wrinkle_trace` 从 `wrinkle_kernel` 拆出独立成库（GPU 复用轨迹工具链而不得依赖 kernel）；新增 `wrinkle_rhi`（INTERFACE）/ `wrinkle_gpu` / `wrinkle_render_sw` / `wrinkle_shader` 四库，依赖方向 `gpu → rhi/trace`（不依赖 kernel）。
- **着色器前端骨架**：新增 `src/shader/isa.hpp`（表驱动译码：16 位 MSB 模式串 `0/1/-` → consteval 构建的 mask/value 表，含 static_assert 事实自检；v0 收录 EXIT/MOV32I/MOV/FADD/NOP）、`src/shader/ir.hpp`（最小 IR：Nop/Mov/FAdd/Exit + dst/src_a/src_b/imm20）、`src/shader/frontend.{hpp,cpp}`（`decode(u64) → Result<ir::Instruction>`，未知编码 Unsupported）；操作数字段事实（dst bits 0:7 / src_a 8:15 / pred 16:19 / src_b 20:27 / imm20 20:39）。
- **测试**：新增 `tests/unit/test_gpu.cpp`（8 组用例：命令字位域事实与最大值往返 / 四种提交模式的方法号序列观测 / 子通道绑定与路由错误面 / 未知寄存器与越界方法 / 合成首帧像素级验收含边界两侧 / 双栈确定性与输入分叉 / 35 行轨迹 Record→Replay 与篡改检测 / blit 状态校验三偏离）与 `tests/unit/test_shader_frontend.cpp`（7 组用例：五指令黄金编码 + 谓词位无关性 + 操作数抽取 + imm20 零扩展 + 未知编码 + 表名对应与模式互斥性）。
- **冒烟扩展**：`main.cpp` 新增 M3 段——合成命令流（真实位域编码）→ 软件后端合成首帧 → 像素级校验（块内源色/块外清屏色）→ 第二帧纯清屏哈希分叉验证；输出 `m3 first frame : hash=0x61D05E6725BD8325` 与 `m3 clear frame : hash=0xEBDAB59BF2A02325`。
- **验证**：dev 预设构建 0 警告（`-Wall -Wextra -Wpedantic -Wconversion -Wshadow` 警告即错误）；ctest 5/5（单元套件含两个新套件 + 4 项基准）；smoke 双跑帧哈希逐位一致（确定性）；`scan-assets.py` 0 findings（零资产红线未破）。

## 近期变更（2026-10-31 · M3.1：缩放 blit + BlockLinear 纹理引擎 + Shader IR 执行器，零资产）

- **着色器 ISA 表扩容（5→9 条）**：`src/shader/isa.hpp` 新增 FMUL (reg) `0101110001101---`、IADD (reg) `0101110000010---`、FADD32I `000010----------`、IADD32I `0001110---------`，全部带 static_assert 手工值自检；操作数事实补 imm32（bits 20:51，重述自公开编码）。
- **MOV32I 立即数位宽 bug 修复**：v0 按 20 位截断（`& 0xFFFFF`），实际"32I"变体携 32 位立即数（bits 20:51，事实核对自参考实现的 `GetImm32 = BitField<20, 32>`）。译码改为全宽抽取并以 `0xDEADBEEF` 全域黄金用例钉死。
- **IR 扩展 + 软件解释器**：`src/shader/ir.hpp` 新增 `FMul`/`IAdd` 与 `use_imm`（区分 reg-reg 与 32I 立即数形态）；新增 `src/shader/interp.{hpp,cpp}`——256×32 位寄存器机，`run()` 是 (程序, 初值) 的纯函数（确定性），EXIT 提前停止、无 EXIT 程序合法（`exited()` 供断言）。定位：SPIR-V 代码生成之前的"着色器语义中间验收层"（project-plan 的"着色器黄金门禁在跑"）。诚实边界：谓词位解码不消费；f32 语义按宿主 SSE 默认（测试只用二进制精确可表示值）。
- **2D 缩放 blit 解锁**：`fermi_2d` 移除"1:1 (du=dv=1<<32)"断言，改为"非零步长"校验；du/dv 以 32.32 定点直译为 RHI `step_x/step_y`。软件后端按最近邻采样（`sample = 原点 + (步进 × step >> 32)`），逐采样点断言式边界校验（不静默夹取）+ u64 乘法溢出防护。诚实边界：源采样原点取整数部分（亚像素原点留待后续）；Point/Bilinear filter 寄存器不参与 v0 翻译。
- **BlockLinear swizzle 纹理引擎 v0**：新增 `src/core/gpu/texture/swizzle.{hpp,cpp}`——GOB = 64B×8 行 = 512B；GOB 内 X/Y 位散布（x→地址位 {0,1,2,3,5,8}，y→{4,6,7}）；`pdep` 软件实现（可移植）；`block_linear_offset/size`（2D：block_width/depth=0，bh∈[0,5]）；`decode_block_size`（block_size 寄存器位域联合的断言式解码）；整面 `swizzle_image/unswizzle_image`。
- **RHI 扩展**：`SurfaceDesc` 新增 `Layout{Pitch,BlockLinear}`（枚举值对齐 2D 引擎 layout 寄存器）与 `block_height_log2`；`Command` 新增 `step_x/step_y`（默认 1<<32 = 1:1，向后兼容）。
- **2D blit 双布局集成**：src 与 dst 均可 Pitch 或 BlockLinear（block→pitch / pitch→block / block→block 全通）；软件后端统一像素寻址 `pixel_addr_`（两种布局一条路径）；BlockLinear 清屏按交织地址逐像素写；`set_render_target` 限 Pitch（帧哈希按"pitch×height 线性行"口径）。
- **测试**：`test_gpu.cpp` 11 组（新增：缩放 blit——2× 下采样边界两侧断言、2× 上采样、采样越界 OutOfRange；BlockLinear——6 个黄金偏移锚点 + pdep 事实 + 尺寸事实 + GOB 对齐/非对齐尺寸往返 + `decode_block_size` 四种拒绝 + blit 三布局集成）；`test_shader_frontend.cpp` 18 个用例（新增 4 指令黄金解码、MOV32I 全域立即数、7 个解释器用例含"编码→译码→IR→执行"全链）。构造器重构为 `BlitConfig` 可调配置。
- **冒烟扩展**：M3 段增至三帧——首帧（1:1 blit，哈希 `0x61D05E6725BD8325` **与 v0 逐位一致**，作为重构回归锚点）、合成帧（2× 上采样 blit + BlockLinear 交织源 blit，哈希 `0xCA2A401759DBAF25`）、清屏帧（`0xEBDAB59BF2A02325`）。
- **验证**：dev 构建 0 警告；ctest 5/5；冒烟三帧像素级验收 + 双跑哈希逐位一致；`scan-assets.py` 0 findings。实现中暴露并修复的问题：软件后端残留"src 名义矩形须在源表面内"的旧校验（与缩放语义冲突→假拒绝，改为逐采样点强校验）；两处 ISA 模式串转录错误被 static_assert 在编译期拦截；测试初版将整数位型误当浮点位型（寄存器语义澄清后修正）。

## 近期变更（2026-10-31 · M3 资产接缝：Loader/Crypto 首片 + wrinkle_keys 自检 CLI，零资产）

- **模块落位**：按 project-plan 模块表新增 `src/core/loader/`（Loader/Crypto），首个交付物是"用户自持资产的**导入接缝**"——解决 m3-user-assets.md §1 指出的"源码中尚无 prod.keys/固件导入配置项"缺口。依赖方向：`loader → platform`（不依赖 kernel/gpu）。
- **`KeyVault`（key_vault.{hpp,cpp}）**：解析 Lockpick_RCM 等标准工具的 `键名 = 十六进制值` 文本格式；容忍 BOM/CRLF/制表符/`#`、`;` 注释/`*` 通配符前缀；**全有或全无**（任何一行非法即整体失败，拒绝静默跳过——对齐 m3-user-assets.md §6"编辑器重排导致条目丢失"易错点）；重复键名显式报错；单值上限 256 字节。
- **非敏感报告（合规设计核心）**：`KeyReport` 只含条目数/通配符数/密钥族（族名 = 去掉 `_<两位十六进制代际>` 后缀，如 `master_key_0a` → 族 `master_key` 代际 0x0A）/每族最大代际，按族名升序确定性输出；**结构上不存在承载键值的字段**；错误消息全部为静态字面量 + 结构化 `KeyParseDiag{行号, 键名}`，绝不包含值。
- **`FirmwareCatalog`（firmware_catalog.{hpp,cpp}）**：固件 dump 目录的只读结构扫描——递归统计 .nca/.nsp 数量与字节、顶层子目录数（Ryujinx 布局 00/ 01/ ...）；扩展名大小写不敏感；不读取任何内容本体。
- **`wrinkle_keys` CLI（tools/keys_check）**：`wrinkle_keys <prod.keys> [固件目录]`，输出上述非敏感元数据并给出可操作的错误提示（如 Windows 隐藏扩展名 `prod.keys.txt`、目录扁平化问题）；该工具从不调用取值接口，结构上无法泄露密钥值。退出码 0/1/2。
- **测试**：`tests/unit/test_loader.cpp` 6 组用例（基础解析与值往返 / 族合并与代际 / BOM+CRLF+行内注释容错 / 六类解析错误含诊断行号键名 / 文件加载与 NotFound / 合成固件布局计数含大小写扩展与嵌套），全部使用**合成假值**；接入 `run_loader_suite()`。
- **验证**：dev 构建 0 警告；ctest 5/5；冒烟三帧哈希逐位一致（M3 锚点未动）；`scan-assets.py` 0 findings；`check-licenses.py` 0 failure。

## 近期变更（2026-10-31 · M3.2：MME 宏解释器 + Maxwell3D 骨架，零资产）

- **MME 宏解释器**：新增 `src/core/gpu/macro_interpreter.hpp`（header-only 模板，`Engine` 概念静态分发——遵守"热路径零虚调用/零 std::function"）。指令集事实（32 位指令）：operation bits 0:2 / result_operation 4:6 / branch_condition bit 4 / annul bit 5 / is_exit bit 7 / dst 8:10 / src_a 11:13 / src_b 14:16 / s18 立即数 14:31（交叠）/ alu_operation 17:21 / 位域三参 17:21、22:26、27:31。八操作（ALU、AddImmediate、ExtractInsert、ExtractShiftLeftImmediate/Register、Read、Branch）+ 八结果操作（含四种 Send 形态）+ ALU 九运算（进位/借位语义与参考一致）。R0 硬连线为零；params[0]→R1；分支与 EXIT 均带延迟槽（延迟槽内 EXIT 忽略、分支非法）；MethodAddress（12 位地址+6 位增量）发射后自增；步数上限 0x100000 防失控（Timeout）。全部非法编码/越界/参数耗尽显式报错。
- **Maxwell3D 骨架**：新增 `src/core/gpu/maxwell_3d.{hpp,cpp}`——寄存器语义数据表（nop/notify/wait_for_idle/load_mme/shadow_ram_control/go_idle，事实偏移 byte 0x100/0x104/0x110/0x114/0x124/0x13C）+ 宏机制三件套：上传（写 0x46 追加宏内存、0x45 指针自增）、绑定（写 0x48 记入 0x80 项绑定表、0x47 游标自增）、调用垫（方法 ≥ 0xE00，入口号 = (method−0xE00)>>1 & 0x7F；数据字即宏参数，is_last_call 时执行）。宏发射走 `take_emitted_methods()` 取走式队列。
- **Gpu 路由接入**：`call_method_`/`engine_method_` 贯通 `is_last_call`（命令字数据耗尽即宏执行时机，与真实机制一致）；`kMaxwell3D` 路由 + `drain_macro_emissions_` 回放——宏 Send 的方法写入经正常路径分发（**进 G 轨迹 + 写寄存器**）；宏调用宏显式拒绝（防递归失控）。
- **测试**：`test_gpu.cpp` 新增 5 组（GPU 套件 11→16 组）：MME 迷你汇编器（constexpr，static_assert 事实锚点）+ 黄金循环程序（参数装载/方法地址/MoveAndSend/递增/递减/分支延迟槽/EXIT 延迟槽全覆盖，步数 23 精确断言）+ ALU 进位链 + 7 类错误面（参数耗尽/延迟槽分支/无效 ALU/Unused 操作/pc 越界/失控 Timeout/EXIT 延迟槽生效）+ 引擎全链（18 条 G 事件计数 + m=0x049 发射轨迹 + Record/Replay 双跑一致）+ 7 类引擎校验（未绑定垫/奇数垫/未知寄存器/宏调宏/绑定越界/绑定表满/宏内存耗尽）。
- **冒烟扩展**：M3 段新增宏全链（上传 8 字程序 → 绑定垫 0 → 调用 {0x20, 6}）——`m3 macro value : 0x00000025`（0x20+6−1，确定性）；三帧哈希与 M3.1 逐位一致（回归锚点保持）。
- **实现中暴露并修复的问题**（回归网价值的再次实证）：① `drain_macro_emissions_` 对同一未清空队列重入 → 无限递归栈溢出（0xC00000FD）——改 take 语义（取走后内层必为空，递归深度有界）；② `branch_condition` 位提取误用 `raw & 0x10`（得 16 而非 0/1）——改为 `(raw>>4)&1`，该 bug 曾致循环不执行/延迟槽分支不报错/全链计数全错；③ 两处手算编码错误（`MoveAndSend=4` 移位应为 0x40；分支字 OR 合并漏 0x1000）被 static_assert 锚点在**编译期**抓出；④ 两处过时测试预期（Maxwell3D 已实现导致"引擎未实现"预期失效→改用 DMA Copy；carry 中途态期望→改为结果链证明）。
- **验证**：dev 构建 0 警告；ctest 5/5（单元 16 组 GPU 用例 + 18 个着色器用例）；冒烟四指标（三帧哈希 + 宏值）双跑逐位一致；`scan-assets.py` 0 findings。

## 近期变更（2026-11-01 · M3.3：3D 绘制路径 v0（三角形光栅化），零资产）

- **Maxwell3D 寄存器族扩展**（事实偏移重述自公开布局）：rt[0]（RenderTargetConfig，16 字/RT）@ word 0x200（addr_hi/lo、width、height、format=0xCF；tile_mode 字段实为冲突检测枚举，非布局）；视口 0（ViewportTransform，8 字）@ 0x280（scale_x/y/z、translate_x/y/z）；vertex_buffer @ 0x35D（first/count）；vertex_attrib_format @ 0x458（32 项 × 1 字：buffer bits 0:4、constant bit 6、offset bits 7:20、size bits 21:26、type bits 27:29；Size：R32_G32=0x04、R8G8B8A8=0x0A；Type：UNorm=2、Float=7）；draw @ 0x585（end 写触发、begin bits 0:15 = 拓扑，Triangles=0x4）；vertex_streams[0] @ 0x700（4 字/流：stride bits 0:12、enable bit 12、addr_hi/lo）。
- **RHI 扩展**：`Command::Kind::DrawTriangles` + `DrawDesc`（顶点引用：addr/stride/first/count + 属性偏移 + 视口四元组）——顶点数据留在显存由后端执行期读取（与 blit 表面引用同构）；POD 契约保持。
- **软件光栅化器**（`render_software.cpp`）：视口变换（screen = ndc × scale + translate，视口 0）；**像素中心采样**（px+0.5, py+0.5）；统一正定向后三条边函数 ≥ 0 即覆盖（**边界包含的简单规则**——相邻三角形共享边插值连续故覆盖一致；top-left 排除留待后续）；f32 重心插值 × UNorm，+0.5 截断量化；退化三角形（面积 0）合法无操作；包围盒裁剪到目标表面；u32 顶点范围与布局防御校验。
- **Maxwell3D 绘制翻译**：`call_method` 签名升级为 `Result<std::optional<rhi::Command>>`（与 Fermi2D blit 同构）；写 draw.end 触发 `build_draw_()`——断言式语义子集（Triangles 拓扑 / 顶点数 3 的倍数 / 属性槽 0 = 2×f32 位置 + 槽 1 = RGBA8 UNorm 颜色均须流 0 且非常量 / 流 0 启用且跨度覆盖属性 / rt[0] RGBA8 几何有效，v0 契约 Pitch = width×4）。
- **宏发射绘制**（真实流形态）：宏 Send 到 draw.end 经回放路径触发绘制——测试验证"游戏经宏提交绘制"的完整链路 ✓。
- **测试**：GPU 套件 16→20 组：三角形光栅化（纯色覆盖集黄金点（含边界包含两侧）+ 梯度三角形两个手推重心插值黄金点（(10,10)=0xFF0A0AEA、(100,50)=0xFF326469，附推导注释）+ 双栈哈希确定性）、退化三角形、6 类绘制校验（拓扑/顶点数/属性格式/流未启用/RT 格式/未知属性槽）、宏发射绘制。
- **冒烟扩展**：M3 段增至四帧——三角形帧（`m3 triangle : hash=0x44618CCE24926125`，像素验收 (0,0)=渐变红 0xFF0000FE、(255,255)=清屏色）；**三个既有锚点哈希（first/composite/clear）跨切片逐位不变**。
- **实现中暴露的问题**：smoke 手写属性编码十六进制两处移位错误（`7<<27=0x38000000` 误作 `0xE0800000` 等）——被引擎断言式校验在运行期拒绝；修复为**表达式编码 + static_assert 锚点**（单测本就用表达式故通过——再次验证"表达式优于手算常量"）。
- **验证**：dev 构建 0 警告；ctest 5/5（GPU 20 组）；冒烟五指标双跑逐位一致；`scan-assets.py` 0 findings。

## 近期变更（2026-11-01 · M3.4：索引绘制 + 三角形带/扇拓扑，零资产）

- **IndexBuffer 寄存器族事实**（重述自公开布局）：@ word 0x5F2（8 字）——start_addr_high/low（0x5F2/0x5F3）、limit_addr_high/low（0x5F4/0x5F5）、format（0x5F6，IndexFormat：U8=0x0/U16=0x1/U32=0x2）、first（0x5F7，按元素计数）、count（0x5F8）；`index_buffer.count ≠ 0 → 索引绘制`（对齐参考的 draw_indexed 语义）。诚实边界：base vertex（global_base_vertex_index）未实现——索引值即顶点号。
- **RHI 扩展**：`Topology{Triangles=4, TriangleStrip=5, TriangleFan=6}`（值对齐 draw.begin）与 `IndexFormat{U8/U16/U32}`（值对齐 IndexFormat）；`DrawDesc` 增加索引引用（index_addr/first/count/format）与 topology——POD 契约保持。
- **图元装配（软件后端）**：`execute_draw_` 重构为"顶点序列解析（非索引枚举 / 索引缓冲读取）→ 图元装配（Triangles 每 3 顶点 / Strip 滑窗 / Fan 共顶点）→ 逐三角形光栅化"；提取 `read_vertex_`（按 id 取顶点 + 视口变换）与 `read_index_`（U8/U16/U32 小端）助手；索引与顶点访问全部逐次范围校验。语义：元素数 <3 → 合法无操作；Triangles 拓扑元素数 ≥3 且非 3 倍数 → InvalidArgument。
- **Maxwell3D**：索引缓冲常量 + 表项（7 个寄存器入语义表）；`build_draw_` 扩展——三角形族拓扑校验（其他拓扑 Unsupported）、索引式判定、索引格式断言（>2 Unsupported）、元素数校验。
- **测试**：GPU 套件 20→23 组：索引绘制（U16 四边形拼屏含对角共享边 + U32 乱序索引映射与绕序归一化）、Strip/Fan（**区分点 (254,252)**：Strip 覆盖 {px+py≥256}、Fan 不覆盖 {px>py}——同顶点不同拓扑的覆盖差异黄金验收）、索引校验（格式非法 / 数不足无操作 / 非 3 倍数 / U32 巨索引执行期越界）。
- **冒烟扩展**：M3 段增至五帧——索引 Strip 四边形帧（`m3 indexed quad : hash=0x83B8F37DDC322325`，像素验收含 Strip 区分点）；**五个既有锚点哈希跨切片逐位不变**。
- **实现中暴露的问题**：① M3.3 的"拓扑仅 Triangles"测试预期过时（Strip 现已支持）——改用 Points 拓扑测不支持面；② 引擎侧 count<3 误报"非 3 倍数"（校验顺序）——加 `≥3` 守卫；③ 索引越界用例原用 U16 小索引（地址仍在 4 MiB 显存内读不到越界）——改 U32 巨索引真正越界。
- **验证**：dev 构建 0 警告；ctest 5/5（GPU 23 组）；冒烟六指标双跑逐位一致；`scan-assets.py` 0 findings。

## 近期变更（2026-11-01 · M3.5：任意属性槽绑定 + Alpha 混合，零资产）

- **任意属性槽绑定**：`build_draw_` 改为扫描 32 个属性槽（0x458-0x477），按格式识别位置（2×f32 + Float）与颜色（RGBA8 + UNorm）——不再固定槽 0/1。断言式：恰好各一；其余活动属性 / 非零流绑定 / 不支持格式一律 Unsupported；`size == Invalid(0x0)` 或 `constant` 位的槽视为未用。语义表扩容 32 个属性槽条目。
- **Alpha 混合**：Blend 寄存器族事实（@ word 0x4CF 共 17 字：separate_alpha/color_op/color_source/color_dest/alpha_op/alpha_source/enable_global_color_key/alpha_dest/single_rop_control_enable/enable[0..7]；`blend_per_target_enabled` @ 0x4B9；`blend_per_target[0]` @ 0x780 每 8 字）。方程编码 Add=1(D3D)/0x8006(GL) 等、因子编码 SourceAlpha=0x5/0x4302 等——**D3D 与 GL 两种编码均归一化**到 RHI 规范枚举（表驱动映射，未支持编码显式报错）。
- **RHI 扩展**：`BlendEquation{Add/Subtract/ReverseSubtract/Min/Max}` + `BlendFactor`（10 种）+ `BlendDesc`（enable 门控 + 六字段分离混合）——POD 契约保持，`DrawDesc` 增 `blend` 字段。
- **软件光栅化器混合**：写像素前读目标像素，逐通道求值（R/G/B 用 color_*、A 用 alpha_*；颜色因子取对应通道、Alpha 因子取标量——GL 语义）；方程结果夹取 [0,1] 后 +0.5 量化。enable=0 → 覆盖写（与 M3.4 行为逐位一致——六个既有锚点哈希全部不变）。
- **配置路径语义（诚实标注）**：enable[0] 门控 + `blend_per_target_enabled ? per_target[0] : 公共 blend`——采参考 Vulkan 后端语义；参考的 GL 后端恒用 per_target（两后端不一致，已在代码与文档标注）。`separate_alpha` 寄存器不参与翻译（参考实现同样直接读六字段）。
- **测试**：GPU 套件 23→27 组：任意槽（位置槽 7/颜色槽 19 黄金）；属性扫描校验（双位置/无颜色/第三活动属性/非零流绑定）；Alpha 混合三变体（D3D 编码 + GL 编码归一化 + per-target 路径 → 同一黄金像素 0xBF00807F）；混合校验（SourceAlphaSaturate 因子/未定义方程 → Unsupported）。
- **冒烟扩展**：M3 段增至六帧——混合帧（同帧两绘制：红打底 + 绿 α=0x80 标准混合；`m3 blended : hash=0x83E03896B8BE9B25`，像素验收含 alpha 通道黄金）；**六个既有锚点哈希跨切片逐位不变**。
- **实现中暴露并修复的问题**：① 黄金值手算错误两处——单三角形 (128,128) 在斜边外侧（px+py=256>255）；混合 alpha 通道 A = a×a+(1−a) = 0.75→191 而非 a+(1−a)=1（alpha 因子为 SrcAlpha/OneMinusSrcAlpha）——被测试运行期抓出后重推修正；② 匿名命名空间助手误置于全局作用域（`rhi` 不可见）——移入 `wrinkle::render`；③ **寄存器状态跨帧残留**（上一帧 index_buffer.count=4 使混合帧被判为索引式而拒绝）——硬件语义正确、fixture 显式清零（暴露了真实语义约束，测试与冒烟均无此问题因其各自独立 harness）。
- **验证**：dev 构建 0 警告；ctest 5/5（GPU 27 组）；冒烟七指标双跑逐位一致；`scan-assets.py` 0 findings；`check-licenses.py docs/deps-license.csv` 0 失败。

## 近期变更（2026-11-02 · M3.6：深度测试 v0（zeta + 逐像素比较），零资产）

- **深度寄存器族事实**（重述自公开布局）：Zeta（5 字）@ word 0x3F8（addr_high/low、format、tile_mode、array_pitch）；ZetaSize（3 字）@ 0x48A（width、height、depth/dim_control）；`Z32_FLOAT = 0xA`；`depth_test_enable` @ 0x4B3、`depth_test_func` @ 0x4C3（ComparisonOp：D3D 1..8 / GL 0x200..0x207）、`depth_write_enabled` @ 0x4BA、`zeta_enable` @ 0x54E、`clear_depth` @ 0x364（f32 位型）。
- **RHI 扩展**：`CompareOp`（8 种规范化）+ `DepthDesc`（enable/write/func + zeta 表面引用，v0 契约 Z32F Pitch pitch=width×4）；`DrawDesc` 增 `position_components`（2/4）与视口 z（scale_z/translate_z）；`Command` 增 `depth` + `depth_clear`（Clear 命令复用：addr ≠ 0 即清除深度表面）。
- **软件光栅化器深度路径**：4×f32 位置读 Z（视口 z 变换）→ 重心插值逐像素 z → 与 zeta 存值（f32 位型）比较（8 种 CompareOp）→ 通过才着色，write_enable 时写回；深度测试在混合之前执行。
- **逐帧深度清除**：`Gpu::tick` 组 Clear 命令时读 `Maxwell3D::zeta_enabled()`——绑定 zeta 则一并清除到 `clear_depth`（引擎观测接口 `zeta_surface()/clear_depth_value()`）。
- **属性扫描扩展**：位置接受 R32_G32（2 分量）或 R32_G32_B32_A32（4 分量带 Z；w 忽略——文档化）；深度测试开启时须 4 分量位置，否则 Unsupported（断言式）。
- **测试**：GPU 套件 27→29 组：深度三连绘制黄金（清 1.0 → 红 z=0.7 通过并写 → 绿 z=0.9 拒 → 蓝 z=0.3 覆盖；zeta 存值小容差验证——插值权重和 ≈1±ε，位型可能差 1-2 ulp）+ GL 编码归一化（新帧深度重清后 Less 语义一致）；校验面（无 zeta 开测试 / 非 Z32F 格式 / 几何不一致 / 2 分量位置 / 未支持比较编码 → Unsupported）。
- **冒烟扩展**：M3 段增至七帧——深度帧（红 z=0.7 通过、绿 z=0.9 拒收；`m3 depth : hash=0xA4A997347FF28325`，像素 + zeta 存值双验收）；**七个既有锚点哈希跨切片逐位不变**（zeta 未绑定时 Clear/Draw 行为零扰动）。
- **实现中暴露并修复的问题**：① 状态构造器耦合——"无 zeta"用例经构造器仍写 zeta_enable=1（引擎判为"有表面地址 0"，执行期才报错）——改为手工只写 depth_test_enable；② GL 变体预期忽略"第二帧深度已重清"——红对新清 1.0 通过，预期改为红；③ 深度黄金位型钉死过于严格（插值 ulp 偏差）——改小容差浮点比较；④ smoke 属性编码 static_assert 两次抓出我的手算移位错误（7<<27=0x38000000、2<<27=0x10000000——错误值 0x38800000/0x41400800 均被编译期拒绝）。
- **验证**：dev 构建 0 警告；ctest 5/5（GPU 29 组）；冒烟八指标双跑逐位一致；`scan-assets.py` 0 findings；`check-licenses.py` 0 失败。

## 近期变更（2026-11-03 · M3.7：顶点着色器执行 + 零资产路径收官）

- **着色器绑定寄存器事实**（重述自公开布局）：`program_region`（u64）@ word 0x602；`pipelines[6]`（每 0x40 字节 = 16 字）@ word 0x800——word0 = enable(bit0) + program(bits4:7, ShaderType)；word1 = offset（程序区内字节偏移）；word3 = register_count；word4 = binding_group。ShaderType：VertexA=0..Pixel=5；**VertexB 恒启用**（enable 位不是其生效条件——对齐参考的 IsShaderConfigEnabled 语义）。
- **RHI 扩展**：`ShaderDesc`（enabled/addr/instruction_cap）——顶点着色器 = 显存 u64 指令流，解码至 EXIT（上限 0x10000 防失控）。**v0 着色器契约（自定义，文档化）**：输入寄存器 R1-R4 = 位置 xyzw 位型、R5 = 颜色；输出同构（R1-R4 = NDC 位置、R5 = 颜色）。
- **软件后端**：`decode_vertex_shader_`（逐指令解码至 EXIT）；`read_vertex_` 拆分为 `read_vertex_raw_`（原始位型）+ `shade_vertex_`（解释器逐顶点执行 + 视口变换）；`shader::Interp` 新增 `reset()`（逐顶点复用必须全量复位——寄存器残留会被程序误读）。
- **Maxwell3D**：扫描 6 个 pipeline 槽——program == VertexB 即绑定（对齐恒启用事实）；断言式：非顶点阶段（Pixel/Geometry 等）启用 → Unsupported；重复 VertexB → Unsupported；绑定地址 = program_region + offset。
- **测试**：GPU 套件 29→31 组：恒等程序（仅 EXIT）零扰动（覆盖集与无着色器逐位一致）；**平移程序**（FADD32I R1/R2 += 0.25f = NDC → 屏幕 +32px）——移入/移出双向区分点（(0,0) 因腿部约束移出、(255,63) 移入）；双栈哈希确定性；校验面（非法指令编码执行期 Unsupported / Pixel 阶段启用 / 双 VertexB 槽）。
- **冒烟扩展**：M3 段增至八帧——着色器帧（`m3 shader : hash=0xBF1A78807BB46CE5`，平移区分点双验收）；**八个既有锚点哈希跨切片逐位不变**。
- **实现中暴露并修复的问题**：① program_region 常量已加但**语义表项漏加**（写入即"未知寄存器"被拒——断言式防线再次自证）；② 解释器 reset 的原始数组赋值非法（与 MME 同款坑）；③ 平移黄金几何错——覆盖约束含腿部 x≥32/y≥32（我最初只平移了斜边条件）。
- **M3 零资产路径收官**：v0→M3.7 共八刀全部验收（每刀 0 警告 + ctest 全过 + 帧哈希锚点保持 + 双跑确定性）。**剩余三项显式阻塞**：Vulkan 后端（依赖决策）、homebrew 验收（Loader/NRO 链，M4 边界）、真实内容验证（硬件改装 + 自持资产）——阻塞原因均独立于代码，解锁条件见 m3-user-assets.md。
- **验证**：dev 构建 0 警告；ctest 5/5（GPU 31 组）；冒烟九指标双跑逐位一致；`scan-assets.py` 0 findings；`check-licenses.py` 0 失败。

## 近期变更（2026-11-03 · M3 剩余任务规划 + Vulkan 依赖决策预备（R1.1 半刀））

- **剩余任务追踪文档**：新增 `docs/m3-remaining-tasks.md`——M3 零资产收官后的三大剩余项（R1 Vulkan+SPIR-V / R2 homebrew 验收 ≥15 款 / R3 真实内容验证）逐项分解为 11 个子任务，每项含范围/预期成果/验收条件/完成标准/估算/依赖/风险；优先级排序（R1.1 决策 → R2 与 R1.2 并行 → R1.3 长线 → R3 等硬件）+ 依赖关系图 + 新增风险登记 N1~N4（映射 project-plan 既有风险条款）+ 追踪机制（状态字段 + progress-log 双登记 + 帧哈希锚点）。
- **Exit Criteria 对账**：project-plan M3 四项 Exit 中三项已达成（首帧出图 / 着色器黄金差分门禁在跑 / 着色器 0 崩溃）；唯一未达成项 = "≥15 款 homebrew/2D 画面正确"（R2）。
- **Vulkan 依赖决策 ADR 草案**：新增 `docs/adr/0008-vulkan-dependency.md`（状态：草案待用户批准）——四个决策点（时机/组件范围/分配器/SPIR-V 生成器）+ 候选组件许可筛查（引自 deps-license.csv 既有记录；SPIRV-Headers 与 sirit 两项标注"待复核"为批准后硬性前置）+ 红线核验（依赖计数 0→4 ≤ 15 ✓、许可全 MIT/Apache 类 ✓）+ 实施边界（确定性口径不放松：软件逐位 + Vulkan 容差的双后门交叉验证）。
- **验证**：两份新文档过 `scan-assets.py` 0 findings；文档引用数字全部实测核对（GPU 31 组 / 着色器 18 组 / 冒烟九指标 / 8+1 帧哈希锚点）；`check-licenses.py` 0 失败。
- **下一步（等用户决策 R1.1 或直接指令）**：批准 ADR 0008 → R1.2 Vulkan 骨架开刀；或 R2.1 NRO 链提前闭合 M3 Exit 项。

## 近期变更（2026-11-04 · 方向调整：地基优先 + G1.1 进程域，零资产）

- **用户方向调整**：取向"更扎实的基础和底基"——不追里程碑闭合速度，加固承重层。据此把此前 R2（homebrew 最小闭合）升级为**地基强化线 G**（同一链路、深度标尺不同：真进程域 / 真区域权限 / 完整重定位语义 / 全链真形态装载闭环），另增 CPU 覆盖系统化（G2）与覆盖率度量底座（G3）。
- **地基审计结论**：内核为单全局命名空间（线程/事件/会话各一张全局表）——无进程域、无地址空间隔离、无内存区域权限模型、SVC 集不含映射类；这是装载执行链（NRO→进程→执行）与后续服务/插件隔离共同的承重缺口。已扎实面：确定性（trace/replay/diff + 虚拟时钟）、构建矩阵、0 警告门禁、GPU 零资产回归网。
- **G1.1 进程域**：新增 `core/kernel/kprocess.hpp`（KProcess = 私有句柄域三件套 + 归属线程列表 + 会话池；`KSession` 从 Kernel 私有结构迁出）；`KThread` 增 `process` 归属字段。**方案 B（全局对象池 + 每进程句柄域）**：线程/事件对象池保留全局（调度器遍历面不变），句柄表全部下沉进程；SVC 句柄解析一律在"当前线程所属进程"域内（signal/wait/connect/send_sync_request）。
- **v0 语义（文档化）**：句柄不跨进程（跨域 → InvalidArgument）；调度全局（对齐真实内核形态）；地址空间仍共享（G1.2 演进）；旧 API（create_thread/create_event）= 默认进程 0 兼容视图（宿主进程语义——既有调用方零改动）。
- **Process 轨迹事件**：`TraceEventKind::Process`（`P {tick} proc={} st={}`，payload 复用 thread 字段按 kind 解读——与 Gpu 事件先例一致）；create_process 发射。
- **测试**：内核套件新增 3 组：**句柄数值碰撞隔离黄金**（两进程句柄同为 0x0 但指向全局池不同事件——进程 1 signal 不串扰进程 0 等待者，按超时唤醒退出码 1；旧全局单表语义下会串扰退出码 0——隔离被钉死）；跨域句柄拒绝（run 报 InvalidArgument）；兼容层（默认进程 0 / process_count 初始 1 / 越界进程号 OutOfRange）。
- **验收**：dev 构建 0 警告；ctest 5/5；**冒烟九指标逐位不变**（八个帧哈希锚点 + 宏值——兼容层零扰动的最强实证）；双跑确定性 OK；双合规门禁 0 findings / 0 失败。
- **G 线下一刀**：G1.2 内存区域服务（map/unmap + R/W/X 权限记录 + QueryMemory + 执行守卫）。

## 近期变更（2026-11-04 · G1.2：内存区域服务，零资产）

- **区域事实对齐**（重述自参考 svc_types.h）：`MemoryState{Free=0x00, Code=0x03, CodeData=0x04, Normal=0x05, Stack=0x0B}`、`MemoryPermission{Read=1<<0, Write=1<<1, Execute=1<<2}`、`MemoryInfo` 八字段 40 字节（base/size/state/attribute/permission/ipc/device/padding）；**未映射地址的 QueryMemory 返回 state=Free + 其余全零**（真实语义）。
- **KRegion + 进程区域池**：新增 `core/kernel/kregion.hpp`（KRegion{base/size/state/perms} + MemoryInfo ABI + `kRegionPageBytes=0x1000`）；`KProcess` 增 `regions` 记录池。**纯记录层设计**：底层页映射仍经 `IMemory::map`（宿主缓冲），本层登记"进程视角的地址/状态/权限"——G1.4 装载闭环时两层串联（装载器 = 底层映射 + 区域登记 + 代码段 X 权限断言）。
- **断言式校验**：区域登记须页对齐、size>0、与既有区域不重叠（开区间相交判定，零距离相邻合法）；unmap 须精确 base 匹配。查询命中含首不含尾。
- **svc::QueryMemory = 0x06**（自制 V0 号空间延续；真实 Horizon 号对齐属 M4 SVC 面重建——文档化）：x0=地址、x1=输出缓冲 → 域内解析（**与句柄域同构的进程隔离**——只查当前线程所属进程的区域）→ 40 字节 MemoryInfo 写入客户机缓冲。
- **v0 诚实边界**：运行期取指守卫（未标记 X 的区域执行 → 故障）需 IMemory 权限强制、涉热路径（bench 基线）评审——标注为后续切片；当前守卫在装载期断言（G1.4）。
- **测试**：内核套件 16→19 组：登记/查询黄金（字段逐项 + 边界含首不含尾 + 相邻切换）+ 校验面（重叠/非页对齐/size=0/越界进程/unmap 非精确 base）+ **SVC 全链**（movz+movk 合成 64 位地址 → svc 0x06 → 40 字节布局逐字段断言；未映射 → 全零）+ 进程隔离（进程 1 区域对进程 0 宿主侧与 SVC 侧均不可见）。
- **验收**：dev 构建 0 警告；ctest 5/5；冒烟九指标逐位不变（回归锚点保持）；双跑确定性 OK；`scan-assets.py` 0 findings。
- **G 线下一刀**：G1.3 NRO 解析 + MOD0 重定位（完整重定位语义，合成 fixture 钉死）。

## 近期变更（2026-11-04 · G1.3：NRO 解析 + MOD0 重定位，零资产）

- **格式事实**（重述自公开定义与参考头结构）：NRO0 头 0x80B（+0x00 入口指令 / +0x04 MOD0 偏移 / +0x08 'HOME' / +0x0C 'BREW' / +0x10 'NRO0' / +0x18 file_size / +0x20 起三段 {offset,size} / +0x38 bss_size）；MOD0 0x1CB（magic / dynamic_offset / bss_start/end / unwind_start/end / module_offset，bss 取 bss_end−bss_start）；`.dynamic` 16B/项（DT_NULL=0、DT_RELA=7、DT_RELASZ=8、DT_RELAENT=9、DT_RELRSZ=35、DT_RELR=36、DT_RELRENT=37）；Elf64_Rela 24B；R_AARCH64_RELATIVE=1027。
- **新模块** `core/loader/nro.{hpp,cpp}`（并入 `wrinkle_loader` 库）：`parse_nro(bytes, load_base) → Result<NroModule>`——纯函数式装载前处理，输出页对齐镜像（文件区 + .bss 零填充）、重定位已应用；不触碰内核/IMemory（G1.4 负责登记区域 + 映射 + 建线程）。断言式：短头 / 坏 magic / file_size 与段越界 / MOD0 坏 magic / bss 区间倒挂 / dynamic 越界 / RELA·RELR 尺寸非整倍数 / 未支持类型 / 目标越界全部显式报错；镜像大小防御上限 64 MiB。
- **重定位契约**（文档化）：RELA RELATIVE = `load_base + addend`（公开 ELF 标准；参考 JIT 模块路径采用"读旧值+addend"的自身约定——本项目按标准、合成 fixture 钉死）；**RELR 按 gABI 位图**（偶数项给目标、奇数项 63 位位图命中 `where+bit*8`，应用 = 旧值 + load_base；参考 JIT 路径的位图步进按其自身下标约定——本项目按公开规则）；其他类型（ABS64/GLOB_DAT/JUMP_SLOT/TLS）→ Unsupported（绝不静默跳过）；dynamic 未识别 tag 按 ELF 开放标签集惯例忽略。
- **测试**：Loader 套件 7→10 组：合成 NRO fixture（头/MOD0/.dynamic/RELA×2/RELR 偶数项+位图/五处目标）**重定位黄金**（5 条结果逐 u64 钉死：2×base+addend、3×旧值+base；位图未命中位保持零）+ 双跑镜像逐字节一致；无 MOD0（头 bss 生效、零重定位）；10 类校验面（坏 magic/截断/file_size 越界/段越界/MOD0 坏 magic/未支持 RELA 类型/DT_RELAENT 异常/DT_RELASZ 非整倍数/目标越界/.dynamic 越界）。
- **实现中暴露并修复的问题**：① `Status`→`Result` 返回类型不匹配（显式 `std::unexpected` 传播）；② "dynamic 无 DT_NULL → Timeout" 用例构造错（改掉终止项后下一项零仍是 DT_NULL）——改为真正可触发的 `.dynamic` 越界 → OutOfRange；③ 两个实现疏漏（`apply_relr_at` 未定义、`apply_at` 未用参数触发警告即错误）编译期抓出。
- **验收**：dev 构建 0 警告；ctest 5/5；冒烟九指标逐位不变；双跑确定性 OK；`scan-assets.py` 0 findings；`check-licenses.py` 0 失败。
- **G 线下一刀**：G1.4 装载执行闭环——合成 NRO → `parse_nro` → 区域登记（Code/Data 权限）→ IMemory 映射 → 进程内入口线程 → 轨迹/帧验收（R2.1/R2.2 自然达成）。

## 近期变更（2026-11-05 · G1.4：装载执行闭环（地基线收官），零资产）

- **全链打通**：新增 `core/loader/nro_program.{hpp,cpp}`（`wrinkle_loader` 增链 `wrinkle_kernel`，依赖方向 loader→kernel 无环）——`load_nro(kernel, memory, bytes, base, process, config)` 串起 G1.1~G1.3：parse_nro → 区域登记（file 页 = Code R+X / bss 页 = Normal R+W）→ `IMemory::map` 底层映射 → `create_thread_in_process` 进程内入口线程 → 调用方 `run()` 真实执行。
- **生命周期硬约束**（扎实地基关键）：`PageTableMemory::map` 保存宿主指针**不复制**——`NroProgram` 以 `unique_ptr<vector>` 持有镜像，先把镜像搬进最终宿主缓冲再取其 `data()` 建映射；move 只转移 vector 对象所有权，缓冲区地址不变 → **零悬垂**。析构/失败回滚：逆序 `unmap_region` + `unmap`（事务性，不留半装载）。
- **装载期守卫**：代码段非空、Code 区必带 X（否则 PermissionDenied）、基址页对齐、进程号有效；同进程重复装载因区域重叠被拒且**第一次装载状态不受影响**（事务性黄金）。
- **测试**：Loader 套件 10→13 组：合成可执行 NRO（0x00 入口 B→0x80；0x80 真实机器码 movz/movk×2/ldr/svc；MOD0 @0x100 + RELA×2/RELR×2 + 五个重定位目标）**全链强黄金**——真实 CPU 执行 `LDR` 读回 RELA 写入的 `base+0x40` 并作为 Exit 退出码（精确断言），证明"解析→重定位→映射→进程→调度→执行"六层贯通；轨迹四事件（P/T/W/S）入回放网；双跑退出码/ticks/切换数/轨迹逐行一致；RAII 卸载（区域归零 + 底层 Unmapped）；校验面（无 X 权限/越界进程/非页对齐/坏 NRO/重复装载）。
- **验收**：dev 构建 0 警告；ctest 5/5；冒烟九指标逐位不变；双跑确定性 OK；`scan-assets.py` 0 findings；`check-licenses.py` 0 失败。
- **G 线状态**：G1.1 进程域 / G1.2 区域服务 / G1.3 NRO 重定位 / G1.4 装载闭环 **全部完成**——R2.1（NRO/Loader 最小链）与 R2.2 的"可装载执行链"自然达成，且深度按地基标准（真进程域、真权限记录、完整重定位、全链真形态）。剩余 G2（CPU 覆盖系统化）、G3（覆盖率度量底座）与 R 线三项按 m3-remaining-tasks.md 排期。
- **下一刀建议**：G2 CPU 覆盖系统化（编码空间覆盖表 + 分批 fixture）——或按你的指令转 R 线（ADR 0008 待批）。

## 近期变更（2026-11-05 · G2：CPU 编码空间覆盖系统化，零资产）

- **可编译覆盖表**：新增 `core/cpu/coverage.hpp`——解释器 `execute_` 的 15 个编码类判定式（mask/value 直接重述判定条件）+ 代表编码（asm 编码器产出）+ `fixture_tag` + 状态（Implemented/Gap）；编译期锚点 `static_assert(implemented_count()==15)`、`gap_count()==9`。另新增 `docs/cpu-coverage.md`（面向人的覆盖报告：类清单/变体维度/9 类 Gap 路线图/维护约定/诚实边界）。
- **声明与实际联动门禁**：测试侧 `check_fixture` 登记已执行 fixture 名；`test_cpu_coverage_table` 逐类断言 `(sample & mask) == value`（表自身一致）+ 该类 `cov_<tag>` fixture 确实跑过（声明不漂移）+ 覆盖数 == 实现数；CI 可核对输出 `cpu coverage: 15/15 implemented classes fixture-covered; 9 gaps documented`。
- **编码器扩容**（`asm.hpp`）：`add_sub_shifted`（shift_type LSL/LSR/ASR、amount、sub、setflags、w32）、`logical_shifted`（opc/shift/amount/w32）、`add_imm_w32`/`sub_imm_w32`；**7 条 static_assert 与既有便捷编码器互锁**（任一位域写错即编译失败）。
- **fixture 分批补齐：38 → 74（+36，全通过）**：15 条 `cov_*` 逐类覆盖（补齐此前无 fixture 的 BR / BLR / NOP 三类）；21 条 `g2_*` 变体覆盖（hw=1/2/3 搬移、LSR/ASR/逻辑移位、ADDS 标志、32 位零扩展/回绕、XZR 源与目标、条件码 NE/CS/MI/AL、负偏移循环、间接跳转、imm12=511 页内末槽、未映射 Fault、SVC/HLT 立即数变体）。
- **实现中暴露并修复的问题**：两处 `CpuFixture` 聚合初始化字段顺序错（`expect_mem` 须在 `expect_halted` 前）——编译期抓出；其余 36 条新 fixture 一次通过（编码器互锁 + 精确期望的成效）。
- **验收**：dev 构建 0 警告；ctest 5/5；`cpu fixtures: 74 executed, 0 failed`；冒烟九指标逐位不变；双跑确定性 OK；`scan-assets.py` 0 findings；`check-licenses.py` 0 失败。
- **G 线状态**：G1.1~G1.4 + G2 完成；剩余 G3（覆盖率度量底座——行覆盖率，与本表"编码类覆盖率"口径不同）与 R 线三项（ADR 0008 待批 / homebrew 样本 / 真实内容验证）。

## 近期变更（2026-11-05 · G3：行覆盖率度量底座（地基线收官），零资产）

- **工具链事实核对**：本机 g++/gcov 16.1.0（`-j --json-format` 可用）、CMake 4.3.3、Python 3.14.7；CI 为 Linux GCC/MSVC 矩阵，ctest 组成 = 1 单测 + 4 bench，smoke 不在 ctest。
- **插桩预设**：`CMakePresets.json` 增 `coverage`（configure/build/test 三件套，`CMAKE_BUILD_TYPE=Debug` + `WRINKLE_COVERAGE=ON`）；`CMakeLists.txt` 增 `option(WRINKLE_COVERAGE)`——`-O0 -g --coverage`（GCC/Clang 自带，**零外部依赖**，明确拒绝 MSVC、与 sanitizer 组合告警）。testPreset 用 `filter.exclude` 排除 bench（`-O0` 下 `try_resolve_fast` 实测 4.368 ns/op 超 3.0 硬预算——性能门禁，非功能缺陷）。
- **汇总脚本** `scripts/coverage.py`（stdlib only）：配置→构建→清除陈旧 `.gcda`→单测 + smoke→对 41 个 `.gcno` 调用 `gcov -j`→解析 JSON.gz（字段经实测：`files[].lines[].count`）→只统计 `<root>/src/` 项目源码、同文件多 TU 按行号取并集→输出 `build/coverage/coverage-summary.json` + 控制台模块表；`--min` 门禁（实测 80→退出 0、90→退出 1）；`--update-baseline` 从实测数字生成 `docs/coverage-baseline.md`（数字不手工誊写，防漂移）。
- **实测基线**：**3259/3864 行 = 84.34%**；模块区间 `core/interface 100%` / `shader 97.80%` / `platform 92.31%` / `core/kernel 89.25%` … `backend 77.16%`；最低覆盖文件清单（提升方向）已入基线文档。**诚实口径**：行覆盖率（非分支/非硬件一致性/非 G2 编码类覆盖率）；分母为 gcov 标记的可执行行（未实例化模板不产生行记录）；仅本机本次执行路径；CI 集成、MSVC/Clang 路径**未验证/未实现**——不声称 project-plan 的 1.0「行覆盖率 ≥70%」在 CI 口径已达标。
- **实现中暴露并修复的问题**：① testPreset 的 `comment` 字段不合法（CMake preset schema 校验失败）→ 删除，说明移入脚本 docstring；② 初版误把 bench 计入 ctest 全景导致失败——实测确认是 `-O0` 预算后显式排除；③ 汇总前用独立临时目录隔离每个 gcov 输出（避免同名 JSON 覆盖），临时目录自动清理；④ 两处手工探针目录已清理。
- **验收**：`python scripts/coverage.py --update-baseline` 全流程 PASS；`ctest --preset coverage` 1/1；dev 构建 0 警告 + ctest 5/5；CPU 门禁 15/15 类、74 fixture 全通过；冒烟九指标锚点逐位不变；双跑确定性 OK；`scan-assets.py` 0 findings；`check-licenses.py` 0 失败。
- **G 线收官**：G1.1 进程域 / G1.2 区域服务 / G1.3 NRO 重定位 / G1.4 装载闭环 / G2 编码类覆盖 / G3 行覆盖率 **全部完成**——用户取向的"更扎实的基础和底基"闭合：装载执行链 + 双口径覆盖度量（编码类 15/15、行 84.34%）+ 确定性回归网。R 线三项维持既有状态（ADR 0008 待批 / homebrew 样本 / 真实内容验证）。

## 近期变更（2026-11-05 · R 线渐进式战略迁移 S1（治理刀，无代码改动））

- **方向切换**：G 线六项（G1.1~G3）已闭合，自本刀起**默认下一刀方向为 R 线**；G 线只做维护（回归网/覆盖率基线不回退）。新增 `docs/r-line-migration.md`——五阶段（S0 ✅ / S1 ✅ / S2 ⛔ ADR 待批 / S3 ⬜ / S4 ⛔ 硬件）、渐进资源配比（规划口径，非实测）、阶段入口/活动/退出条件、门禁协议、风险登记（M1 地基侵蚀 / M2 阶段越级 / M3 CI 无 GPU）、追踪机制与诚实边界。
- **"依托时序调度框架"的准确落地**（避免歧义）：两层——① **运行时确定性时序**（既有 `VirtualScheduler` 虚拟刻度 + Trace/Record/Replay 双跑 + 帧哈希）作为每阶段退出证据；② **开发阶段时序**（§4 门禁按序执行、失败即停，与 `advance()` 的"到期才触发"同构）。明确**不新增运行时调度组件、不改 `VirtualScheduler`**。
- **阶段门禁协议**：G1 构建 0 警告 / G2 ctest 5/5 / G3 冒烟九指标双跑 / G4 CPU 覆盖 15/15 类 + 74 fixture / G5 行覆盖率 `--min 84` 不回退 / G6 双合规 / G7 阶段专属证据；全部为仓库内实测有效命令，阶段推进须按序全绿。
- **环境就绪度只读实测**（新事实，写入迁移文档 §6 与 ADR 0008 §6）：本机 `vulkan-1.dll` 存在；`vulkaninfo --summary` = Instance 1.4.321 + NVIDIA RTX 4060 Laptop（1.4.325）/ Intel RaptorLake-S（1.4.311）；MSYS2 无 `vulkan/vulkan.h`、`VULKAN_SDK`/`VK_ICD_FILENAMES` 未设置。结论：**运行期就绪、开发期头文件缺失** → R1.2 环境风险下调（本机低 / CI 中），但 **ADR 0008 批准与两项许可复核仍是硬前置**，环境就绪不解除决策。标注不确定性：仅本机事实、CI 无 GPU 保障、未核实 vulkaninfo 安装来源。
- **追踪联动**：`m3-remaining-tasks.md` 增 §3.6 重心迁移指针（阶段状态以迁移文档 §3 为唯一口径、任务状态仍以 R 表为准）；ADR 0008 追加 §6 但**状态仍为"草案（待用户批准）"**——本刀不代替用户决策、不引入依赖、不接触资产。
- **门禁复跑（迁移未侵蚀地基）**：G1 0 警告；G2 ctest 5/5；G4 `15/15` 类 / `74 executed, 0 failed`；G3 双跑九指标一致；G5 行覆盖 3259/3864 = 84.34%（≥84 门禁通过）；G6 `scan-assets` 0 findings / `check-licenses` 0 失败。
- **下一步**：S2 入口 = 用户批准 ADR 0008（D1~D4）+ SPIRV-Headers/sirit 许可复核；或按并行策略先做不依赖 Vulkan 的 R2 链（R2.2 呈现链 / R2.3 十五款矩阵）。

## 近期变更（2026-11-05 · ADR 0008 批准 → R1.1 落地 + R1.2 Step 0，零资产）

- **用户批准**：ADR 0008（D1=a 立即 / D2=a 最小核心集 + Debug 校验层 / D3=a VMA / D4=a sirit 以复核通过为条件）状态转**已接受**；S2 解锁、R1.1 ✅。
- **R1.1 决策落地**：`adr/0008` 增 §5.1 批准记录与"分阶段引入决议"；`deps-license.csv` 按批准结果更新（Vulkan-Headers=Apache-2.0 为 R1.2 唯一必需、VMA=MIT 按需；SPIRV-Headers/sirit 保持"疑似"并标注 **R1.3 引入前必须复核**）；`m3-remaining-tasks.md` §3.6/§4、`r-line-migration.md` §3/§5/§7/§9 同步。**诚实边界**：ADR §5.2 的两项上游 LICENSE 人工复核属用户动作，本机无源码/无 LICENSE 文件，**未完成、不虚构结论**；这两项不被 R1.2 使用，故不阻塞本刀。
- **R1.2 Step 0：设备就绪自检（零外部依赖）**：新增 `core/backend/vulkan_probe.{hpp,cpp}` + `tools/vulkan_probe/main.cpp`——动态加载系统 loader（Win `vulkan-1.dll` / POSIX `libvulkan.so.1`），用公开 C ABI 最小声明创建 instance、枚举物理设备；**不需要任何 Vulkan SDK/头**，CI 无设备优雅降级。纯函数 `parse_device_properties` / `format_api_version` 有黄金用例（合成 props 缓冲、短缓冲不越界、无 NUL 名称截断、版本解码），`probe_vulkan_devices` 降级路径有测试。
- **实测对照（手写 ABI 的正确性证据）**：CLI 输出 `instance api 1.4.321 / 2 devices`——NVIDIA GeForce RTX 4060 Laptop GPU（1.4.325, vendor 0x10DE）、Intel RaptorLake-S（1.4.311, vendor 0x8086），与系统 `vulkaninfo --summary` **逐项吻合**。
- **依赖接入配置**：`CMakeLists.txt` 增 `WRINKLE_ENABLE_VULKAN`（默认 OFF）+ `WRINKLE_VULKAN_HEADERS_TAG`（**不内置任何未经核实的版本号**）；启用时走 FetchContent 拉取固定 tag 的 Vulkan-Headers，无 tag 明确 `FATAL_ERROR`（已实测守卫：配置退出 1 + 明确提示）。默认 OFF 的理由：本机开发头缺失、CI 无 GPU、构建确定性不受网络影响。
- **实现中暴露并修复的问题**：① **Vulkan ABI 事实**——`vkDestroyInstance` / `vkEnumeratePhysicalDevices` / `vkGetPhysicalDeviceProperties` 是 instance 级命令，必须在**有效 instance** 上查询（null instance 只保证全局入口）；初版在 null 上取全部入口导致 CLI 报"入口缺失"，修正后枚举成功；② `FARPROC`→函数指针触发 `-Wcast-function-type`（破坏 0 警告门禁）——改用 `memcpy` 位型转换 + `static_assert(sizeof(Fn)==sizeof(void*))`；③ CMake 库/CLI target 同名冲突（CLI 改 `wrinkle_vulkan_probe_cli`）；④ 测试里一行会越界的占位调用删除。
- **附带修复既有缺陷（非本刀引入）**：`service_registry.hpp` 用了 `std::unordered_map<std::string,...>` 却缺 `#include <string>`，C++26 路径被间接包含掩盖、`cxx23-fallback` 下 `std::hash<std::string>` 特化顺序报错。补 1 行 include 后：**`cxx23-fallback` 构建 0 警告 + ctest 5/5 恢复**（ADR §3.5 要求的双预设验证完成）。新代码单独以 `-std=c++23` 编译 0 警告，已与该既有失败分离验证。
- **覆盖率基线更新**：`scripts/coverage.py` 执行集合加入 `wrinkle_vulkan_probe_cli`（含降级路径）；新基线 **3349/3973 = 84.29%**（原 3259/3864 = 84.34%；分母 +109、覆盖 +90），G5 门禁 `--min 84` 保持不放宽。
- **验收**：dev 构建 0 警告 + ctest 5/5；cxx23-fallback 构建 0 警告 + ctest 5/5；冒烟九指标双跑一致；CPU 门禁 15/15 类 / 74 fixture；设备自检 CLI 退出 0；`scan-assets` 0 findings / `check-licenses` 0 失败。
- **下一步**：R1.2 正式离屏后端——先 `git ls-remote --tags https://github.com/KhronosGroup/Vulkan-Headers.git` 核实并固定 tag（本刀**未联网、未核实、不虚构**），再用 `WRINKLE_ENABLE_VULKAN=ON` 引入官方头，实现 Clear/Blit/DrawTriangles 与双后端比对；R1.3 前完成两项许可复核。

## 近期变更（2026-11-05 · R1.2 Step 1：Vulkan-Headers 引入 + 离屏 Clear 后端，零资产）

- **固定依赖落地**：`git ls-remote --tags` 只读核实 `v1.4.321` / `vulkan-sdk-1.4.321.0` 的**不可变 commit** `2cd90f9d20df57eac214c148f3aed885372ddcfe`（与本机 loader 1.4.321 匹配）；`CMakeLists.txt` 的 `WRINKLE_VULKAN_HEADERS_TAG` 默认固化该 commit；新增 `vulkan` preset（configure/build/test 三件套，`WRINKLE_ENABLE_VULKAN=ON`）。FetchContent 实测拉取成功（HEAD = "Update for Vulkan-Docs 1.4.321"）。`deps-license.csv` 回填来源与 commit。默认 `dev`/CI 仍 OFF → 零外部依赖、构建不受网络影响。
- **后端实现** `core/backend/render_vulkan.{hpp,cpp}`（`IRenderBackend` 第二实现，pimpl 隔离 Vulkan 类型）：因本机无 import library，采用 `VK_NO_PROTOTYPES` + **官方头类型 + 系统 loader 动态加载**（Win `vulkan-1.dll` / POSIX `libvulkan.so.1`），无任何额外链接依赖。初始化链路：instance → 选带 transfer/graphics 队列的 physical device → device/queue → command pool/buffer/fence → HOST_VISIBLE|HOST_COHERENT 内存与 buffer 缓存。
- **Clear 路径（v0 形态，诚实边界）**：`vkCmdFillBuffer` 在真实 GPU 传输队列按 u32 填充 → buffer memory barrier（TRANSFER_WRITE→HOST_READ）→ fence wait → 映射读回 → 按 `dst.pitch` **逐行写回 `gpu::Memory`**（间距字节不动）。整数路径，与 `SoftwareBackend::fill32` 同值 → **逐位一致**。`Blit` / `DrawTriangles` 显式 Unsupported（Step 2）；未使用 VkImage/图形管线，不声称光栅化能力。无设备/无队列/无 host-visible 内存 → `initialize()` 返回 Unsupported，测试优雅 SKIP（CI 口径）。
- **双后端黄金**：`tests/unit/test_vulkan_backend.cpp` 同输入 Clear（pitch > width×4、底噪 0x5A）→ 软件与 Vulkan 两片显存的**帧哈希逐位一致**、像素区 = 清屏色、间距字节保留底噪；buffer 复用第二次 submit 仍一致；校验面（未实现命令 Unsupported / 坏几何与空命令数组 InvalidArgument / 空 pass 合法）。实测输出：`[PASS] vulkan clear vs software: hash=0x2A32393C39058825 (backend=vulkan)`。
- **实现中暴露并修复的问题**：① **Vulkan ABI 事实（两次）**——实例级命令（`vkDestroyInstance`/`vkEnumeratePhysicalDevices`/`vkGetPhysicalDevice*`/`vkCreateDevice`）必须在**有效 instance** 上查询；`vkGetDeviceProcAddr` 不是 `gipa(null)` 保证的全局入口 → 改 loader 直接符号 + `gipa(instance,...)` 双路径解析设备命令；② Vulkan 结构体部分聚合初始化触发 `-Wmissing-field-initializers`（0 警告门禁）→ 统一 `vk_struct<T>()` 零初始化 helper；③ 半初始化 `cleanup()` 可能解引用空函数指针 → 加逐项空值防护。
- **验收**：`vulkan` preset 构建 0 警告 + ctest 5/5（真实 GPU 用例通过、无 SKIP）；`dev` 构建 0 警告 + ctest 5/5；`cxx23-fallback` 构建 0 警告 + ctest 5/5；冒烟九指标双跑一致；CPU 门禁 15/15 类 / 74 fixture；行覆盖 3349/3973 = 84.29%（`--min 84` 通过；vulkan preset 代码不计入默认分母）；`scan-assets` 0 findings / `check-licenses` 0 失败。
- **未验证 / 后续**：`Blit`/`DrawTriangles` 与 VkImage 图形管线（Step 2）；CI 集成（`vulkan` preset 未加入 `.github/workflows/ci.yml` matrix，需一次真实 Linux CI 运行验证）；浮点路径容差门禁（当前 Clear 为整数路径，不需要）；R1.3 前两项许可复核仍待用户动作。

## 近期变更（2026-11-06 · 工业级加固 + 后续任务规格，零资产）

- **四预设零失败基线**：`dev` / `cxx23-fallback` / `coverage` / `vulkan` 均 0 警告构建 + ctest 全过（实测）。
- **安全加固（真实缺口）**：`VulkanBackend::execute_clear` 的几何字段此前用 `dst.width * 4u`（u32 可回绕）与 `pitch * height` / `row_bytes * height`（u64 可回绕）计算分配/写回范围 → 改为 u64 先除后乘校验 + `if constexpr` 的 32 位 `size_t` 窄平台防护；`check_range` 在任何分配前执行。诚实标注：当前 `pitch` 为 u32，乘法溢出分支在数学上不可达，属**纵深防御**（测试以极端几何验证"必须显式拒绝、不得分配/写入"）。
- **测试加固**（`test_vulkan_backend.cpp`）：新增 5 帧序列（不同尺寸触发 buffer 重建/复用、不同颜色、pitch==width×4 无间距、大间距全 1 色）逐帧双后端帧哈希一致；新增边界/异常组（未初始化 submit、非 RGBA8 格式、BlockLinear 布局、零几何、pitch 不足、显存越界 `OutOfRange`、极端几何、`DrawTriangles` Unsupported）。实测 `[PASS] vulkan clear sequence: 5 frames, dual-backend hashes identical`。
- **验收自动化**：`scripts/dev-check.py` 增 `--with-vulkan`（默认不启用 → 默认验收仍零外部依赖）；显式启用时串联 `cmake --preset vulkan` → build → ctest，任一步失败即 FAIL。实测 `python scripts/dev-check.py --with-vulkan`：**ALL PASS (FAIL=0 WARN=0 SKIP=0)**，退出 0。
- **后续任务规格** `docs/r-line-backend-spec.md`（工业级、可直接落地）：当前实测基线锚点 + 7 个后续模块（M-A Vulkan Step 2 / M-B CI 集成 / M-C SPIR-V / M-D cache / M-E 呈现链 / M-F 15 款矩阵 / M-G 真实内容）逐项定义**目标、范围内/外、输入输出契约、边界条件表、异常处理要求、验收判据**；横切**性能**（整数逐位一致 / 浮点容差 / 资源复用 / 超时有界 / bench 不回退 / 覆盖率 ≥84%）、**安全**（零资产 / 许可白名单 / 输入校验 / 内存安全 / 代码加载 / 降级 / 可逆性）、**可维护性**（零契约分叉 / pimpl / 编译期锚点 / 文档同步 / 门禁可核对 / 回归网）验收标准；明确术语口径、追踪机制与未验证项。
- **验收**：`dev-check --with-vulkan` 全绿；四预设零失败；行覆盖 3349/3973 = 84.29%（`--min 84`）；CPU 15/15 类 / 74 fixture；冒烟九指标双跑一致；`scan-assets` 0 findings / `check-licenses` 0 失败。
- **诚实边界**：M-A~M-G 均为**后续任务规格**，非已完成声明；CI 真实运行、两项许可复核、浮点容差阈值校准、M4 帧时间目标均未验证（见规格文档 §8）。

## 近期变更（2026-11-08 · M-A Step 1：Vulkan Blit + 采样纯函数 + 设备路径降级，零资产）

- **Vulkan Blit 实现**（`render_vulkan.cpp`）：`staging`（TRANSFER_SRC，HOST_VISIBLE）与 `dst`（TRANSFER_DST）双 buffer；CPU 按 RHI 契约采样 → `vkCmdCopyBuffer` 在真实 GPU 执行 → buffer barrier → fence wait → 读回按 `dst.pitch` 逐行写回显存（间距字节不动）。v0 仅 RGBA8/Pitch→Pitch，BlockLinear 显式 Unsupported；`DrawTriangles` 仍 Unsupported（Step 3）。新增 `blit_count()` 观测与组合 pass（Clear→Blit）支持。
- **采样纯函数模块化** `core/backend/blit_sampler.{hpp,cpp}`（**无 GPU 依赖**）：与 `SoftwareBackend::execute_blit_` 同式（32.32 step、逐采样点强校验、同错误码），Vulkan 后端与单元测试共用；使 Blit 语义在纯软件/CI 构建里仍可做黄金对照。新增 `test_blit_sampler.cpp`：1:1 / 2× 上采样 / 2× 下采样三种 step 与软件后端**逐像素一致**，7 类边界（布局/格式/空矩形/负原点/目标与源越界/step 溢出/采样越界）。四预设均实测通过。
- **根因调试（外部阻塞，非项目缺陷）**：本机 `vkCreateDevice` 在本次会话发生 `0xC00000FD`（栈溢出）。证据链：阶段标记定位到 D→E 之间 → 输入参数与函数指针地址均正常 → **独立最小 Vulkan 程序（完全不经项目代码，同版本 headers + 同系统 loader）在 `vkCreateDevice` 同样崩溃**。结论：本机驱动/loader 环境变化（跨会话），与项目代码无关；上一刀（2026-11-05）真实 GPU Clear 逐位一致证据仍有效。隔离用临时程序已删除。
- **工业级降级**：真实设备测试改为 opt-in（`WRINKLE_VULKAN_DEVICE_TESTS=1`）；默认打印 `[SKIP]` 且仍执行不需设备的离线契约检查（backend_name / 未初始化 submit→Unsupported / present 计数 / available），CI 与坏驱动环境不再产生假失败。`test_scheduler.cpp` 增无缓冲 stdout（崩溃/超时场景日志不滞留）。
- **验收**：`python scripts/dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设 `dev` 5/5、`cxx23-fallback` 5/5、`coverage` 1/1、`vulkan` 5/5，全部 0 警告构建；采样三种 step 全通过；冒烟九指标双跑一致；CPU 门禁 15/15 类 / 74 fixture；行覆盖 **3404/4035 = 84.36%**（`--min 84` 通过，较上刀 84.29% 上升）；`scan-assets` 0 findings / `check-licenses` 0 失败。
- **诚实边界（重要）**：Vulkan 真实设备路径的 **Blit 双后端逐位一致未能在本机实测**（驱动崩溃阻断 `initialize()`）；本刀完成的是 0 警告编译验证 + 采样语义四预设验证 + 降级策略。待驱动环境恢复后以 `WRINKLE_VULKAN_DEVICE_TESTS=1` 启用即可直接验收 `test_vulkan_blit_*`。规格文档 `docs/r-line-backend-spec.md` 的 M-A 已按 Step 1/2/3 拆分并登记该阻塞。

## 近期变更（2026-11-09 · M-A1 验证债闭合 + M-A3：DrawTriangles 三命令全覆盖，零资产）

- **驱动恢复（只读探测 + opt-in 实测）**：2026-11-08 本机 `vkCreateDevice` 驱动级栈溢出（`0xC00000FD`，独立最小程序复现、与项目代码无关）**已恢复**。`vulkaninfo --summary` 正常（Instance 1.4.321 + 双设备）；`WRINKLE_VULKAN_DEVICE_TESTS=1 ./build/vulkan/tests/wrinkle_tests.exe` 退出 0，M-A1 欠下的真实 GPU 比对全部补齐：Clear `0x2A32393C39058825`、5 帧 Clear 序列、Blit 三种缩放（`0x082DE054BE7B80E5` / `0xB30D3405CF4962A5` / `0x05554D9D22EF8EA5`）。真实设备测试**保持 opt-in**（CI 无 GPU 保障，默认 SKIP）。
- **M-A3 实现（三命令全覆盖）**：新增无 GPU 依赖纯函数 `core/backend/draw_raster.{hpp,cpp}`——整面镜像 source 显存（顶点流/索引/着色器程序/目标像素随同一地址空间复制）→ 局部 `SoftwareBackend::submit` 执行**同一条** `rhi::Command` → 回传紧凑 RGBA8 像素缓冲。**零语义分叉保证**：像素由同一个软件光栅化器计算，不是第二份实现；软件后端零改动 → 九个冒烟帧哈希锚点零风险。整面镜像使索引绘制 / Strip·Fan / 顶点着色器 / 混合天然可用。
- **GPU 传输路径统一**：`render_vulkan.cpp` 抽 `copy_and_writeback_`（staging map → `vkCmdCopyBuffer` → barrier → fence → 读回按 pitch 逐行写回），Blit 与新的 Draw 共用同一份录制逻辑；`submit` 增 `DrawTriangles` 分支、`draw_count()` 观测。v0 边界：`depth_test.enable != 0` 显式 Unsupported（zeta 写入无法经颜色回传路径同步，归 M-A2）；非 RGBA8/Pitch、坏几何、越界、软件后端错误均原样传播，不静默。
- **测试**：新增 `test_draw_raster.cpp`（四预设可跑）——与软件后端**逐像素**黄金（8×8：36 覆盖 / 28 未覆盖，区分性成立）、同输入双跑逐字节一致、源显存不被修改（纯函数语义）、索引 quad 证明整面镜像覆盖索引缓冲、10 类校验面（错误 kind / 非 RGBA8 / BlockLinear / 深度开启 / 零尺寸 / pitch 不足 / 目标越界 / 空绘制 / 非法 stride）；`test_vulkan_backend.cpp` 增真实 GPU Draw 黄金（`hash=0x53568F48B7E9B8E1`，26 绘制 / 6 保持底噪，`draw_count()` 观测）+ 深度/非法布局校验面。
- **验收（零失败）**：`python scripts/dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**，退出 0；四预设 `dev` 5/5 / `cxx23-fallback` 5/5 / `coverage` 1/1 / `vulkan` 5/5，全部 0 警告构建；opt-in 真实设备测试退出 0；行覆盖 **3448/4082 = 84.47%**（`--min 84` 通过，较上刀 84.36% 上升）；CPU 门禁 15/15 类 / 74 fixture；冒烟九指标双跑逐位一致；`scan-assets` 0 findings / `check-licenses` 0 失败；改动文件 0 lint。
- **诚实边界**：R1.2 三命令虽全覆盖，形态仍是"CPU 准备 staging + GPU 传输/读回"，**不声称 GPU 光栅化**；`depth_test`、`BlockLinear`、VkImage 全布局、浮点容差门禁、CI 真实运行、两项上游 LICENSE 复核仍未完成/未验证（见 `docs/r-line-backend-spec.md` §8）。**下一刀 = M-A2**（VkImage 图形管线 / GPU 光栅化 / zeta 回传）或 M-B（CI 集成）。

## 近期变更（2026-11-09 · 第 0 刀 P1-7 VCS 基线 + 第 1 刀 P0-1 MME 移位 UB，零资产）

- **触发**：用户审阅完善版清单后选择选项 A —— 先建立 VCS 基线，再执行 P0-1。
- **第 0 刀（P1-7 基础）**：核对 `.gitignore` 覆盖面（`build/`、`third_party/reference/`、`bench/baseline.json`、资产后缀、IDE/OS，`git check-ignore -v` 三项实测命中）→ `git init` → 基线提交 **`727096c`**（135 文件 / 23,564 insertions，提交后工作区干净）。git 身份已配置（`duwilliam082-max`），**未修改任何 git 配置**；`build/`、`reference/`、二进制/资产混入数均为 0。**遗留**：CI 的 `actions/checkout` / REUSE lint、远程仓库与分支策略未验证；两条 LF→CRLF 提示为 Windows 行尾转换（无害）。
- **第 1 刀（P0-1）**：`macro_interpreter.hpp` 的 `ExtractShiftLeftImmediate` / `ExtractShiftLeftRegister` 把 guest 可控寄存器值加 `& 31u`，消除 u32 移位 ≥32 的 UB；与 x86 既有行为一致 → 帧哈希锚点不变。核对 `bf_src_bit`/`bf_dst_bit`/`bf_size` 均为 5 位编码字段（≤31），确认 `ExtractInsert` 无同类 UB，**修复范围恰为两处、未扩大**。
- **测试**：`test_gpu.cpp` 新增编码 helper（与 `Opcode` 抽取器 `static_assert` 互锁）+ C0(4)/C1(32)/C2(40)/C3(`0xFFFFFFFF`) × 两个变体 = 8 条黄金；为达成单文件 ≥80% 判据又补 `test_macro_alu_operations`（SubBorrow/Xor/And/AndNot/Nand）、`test_macro_extract_insert`、`test_macro_read_operation`（含越界错误路径）。所有硬编码黄金均由编译期表达式验证，杜绝手算错误。
- **覆盖达标**：单文件 `macro_interpreter.hpp` **158/243 = 65.02% → 207/243 = 85.19%**；整体 3448/4082 = 84.47% → **3497/4082 = 85.67%**（`--min 84` 通过）。
- **验收（零失败）**：`python scripts/dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**，退出 0；四预设 `dev` 5/5 / `cxx23-fallback` 5/5 / `coverage` 1/1 / `vulkan` 5/5（全 0 警告构建）；冒烟九指标双跑逐位一致（`m3 macro value = 0x00000025` 保持）；CPU 门禁 15/15 类 / 74 fixture；`scan-assets` 0 findings / `check-licenses` 0 失败；改动文件 0 lint。
- **诚实边界**：① 本机 x86 对 `shift ≥ 32` 原本即"取低 5 位"，修复前后行为相同——新用例的价值是钉死语义契约、提升单文件覆盖、让 CI UBSan 可检出 UB，**不是**用本机输出区分修复前后；UB 消除是代码级事实（`& 31u`）。② P0-1 判据 ④「UBSan 无 `shift exponent`」因本机 `WRINKLE_SUPPORTS_UBSAN` Failed **未验证**，转 CI 依赖（P1-1/P1-2 后）。③ 真实 MME 对 ≥32 的语义是否为"结果置 0"未核对。④ P0-1 改动**未提交**（用户仅明确授权基线提交），保留在工作区供 `git diff` 审计。
- **文档同步**：`docs/remediation-plan.md`（§0.2 状态、§0.3 补注、§1.4/§6/§7 口径、新增 §11 执行记录）+ brain 副本；`docs/coverage-baseline.md` 由 `coverage.py --update-baseline` 重生成（未手改数字）。

## 近期变更（2026-11-14 · 第 2 刀 P1-1 / P1-2 / P1-8：CI 守门与供应链，零资产）

- **触发与状态核对**：用户「继续」。上一轮被中断在核对阶段，先核实磁盘：仅基线提交 `727096c`、第 1 刀 5 个改动文件在工作区、第 2 刀**零改动落盘**、四预设 ctest 全绿，再按 §7 开刀。
- **P1-1 覆盖率进 CI**：`.github/workflows/ci.yml` 新增 `coverage` job —— 单步 `python scripts/coverage.py --min 84`（脚本自带 configure→build→单测+smoke+probe→gcov 汇总→门禁，job 内**不重复** cmake/ctest）；阈值统一为 **84**（与 `r-line-backend-spec.md` §5.1 一致，消除原稿 80/84 冲突）；`timeout-minutes: 20` + setup-python 3.12 + ninja。
- **P1-2 验收进 CI**：新增 `acceptance` job —— 单步 `python scripts/dev-check.py`（ctest + 冒烟 + 4 bench + 2 项硬预算 + 双合规）；同样显式超时。Linux 兼容性核对：`find_exe` 先试无后缀、`summarise` 遇 FAIL 返回 1、`coverage.py` 的 smoke/probe 均有 `.exe` 回退。
- **P1-8 供应链**：`CMakeLists.txt` 增离线覆盖守卫（`FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS` 非空才生效、校验 `include/vulkan/vulkan_core.h`、不完整即 `FATAL_ERROR`）；`CMakePresets.json` 的 `vulkan` displayName 明示首次配置需联网；ADR 0008 新增 §11（固定 commit、LICENSE 结论绑定、离线用法、CI 超时、依赖计数仍为 1）。本机验证缓存源码树 `git rev-parse HEAD` = `2cd90f9d20df57eac214c148f3aed885372ddcfe`。
- **本机等价验收（含负向，CI 每条命令都实跑）**：`coverage.py --min 84` 退出 0 / `--min 95` 退出 1；`dev-check.py` 退出 0（ALL PASS）/ 注入不可能硬预算 `1e-9` 退出 1（`[FAIL] bench.try_resolve_fast`）；PyYAML 解析 jobs = `build-test / coverage / acceptance / compliance`；离线守卫三分支（非空完整→退出 0 且 `network fetch skipped`、非空不完整→退出 1 且明确报错、空值→退出 0 且打印联网提示）全通过。
- **过程中暴露并修复的真实回归**：初版守卫用 `if(DEFINED ...)`，而 FetchContent 会把该 cache 变量**预声明为空值**，导致 `cmake --preset vulkan` 被误判为离线覆盖而 `FATAL_ERROR`（`dev-check --with-vulkan` 一度 `HAS FAILURES`）。根因经 `build/vulkan/CMakeCache.txt` 的 `FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS:PATH=` 定位，改判非空后恢复全绿。**未掩盖失败**。另：负向验证的 `importlib` 导入使被跟踪的 `scripts/__pycache__/*.pyc` 产生二进制 diff，已恢复基线内容，本刀不留无关改动。
- **全量零失败**：`python scripts/dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**，退出 0；四预设 `dev` 5/5 / `cxx23-fallback` 5/5 / `coverage` 1/1 / `vulkan` 5/5；行覆盖 3497/4082 = 85.67%（`--min 84`）；CPU 15/15 类 / 74 fixture；冒烟九指标双跑一致；`scan-assets` 0 findings / `check-licenses` 0 失败；临时 build 目录全部清理。
- **诚实边界**：① **CI 真实运行未验证**——本机只跑等价命令；GitHub runner、分支保护「必需检查」、Linux `gcov`/GCC 版本与 JSON 字段、GitHub 网络均未实测（属 P1-9 / M-B）。② `vulkan` preset 仍未进 CI matrix（P1-9）。③ P1-5 两项上游 LICENSE 复核仍是用户动作，未虚构结论。④ 新发现：基线提交误纳入 `scripts/__pycache__/dev-check.cpython-314.pyc` 且 `.gitignore` 未排除，本刀仅恢复内容、未擅自删除，建议后续 `git rm --cached` + 忽略规则。⑤ 本刀改动未提交，保留在工作区供 `git diff` 审计。
- **文档同步**：`docs/remediation-plan.md`（§0.2 三行状态、§0.3 第 12 条、§3 状态行、§7 第 2 刀、新增 §11.3 执行记录）+ brain 副本；ADR 0008 §11。

## 近期变更（2026-11-17 · 第 3 刀 P1-3 / P1-4：架构门禁 + format/tidy 最小集，零资产）

- **触发与状态核对**：用户「继续」。跨 3 天先核实磁盘：git 仍仅基线 `727096c`、9 个改动文件未提交、四预设 ctest 全绿；**本机无任何 clang-format/clang-tidy 来源**（MSYS2 / VS 自带 / pip / LLVM 独立安装均探测为无）——据此为 P1-4 定下诚实分层：配置与脚本落地、本机验证降级路径、实查路径交 CI。
- **P1-3 架构门禁（本刀主交付，已关闭）**：新增 `scripts/check-arch.py`——4 条 include 单向依赖规则（kernel 不得依赖 cpu/backend/shader、gpu 不得依赖 kernel/backend、shader 不得依赖 gpu/kernel/backend、core 全域不得依赖 backend）+ 任何 `CMakeLists.txt` 禁引 `third_party/reference`；**白名单精确到 文件×具体 include**（`thread.hpp→core/cpu/registers.hpp` 纯 POD、`gpu.hpp→core/kernel/trace.hpp` 独立 wrinkle_trace 库，两例均与清单 §3 P1-3 事实核对一致）；违规输出 `文件:行号 + 违反规则`。**负向验证（清单硬要求）**：临时注入 `#include "backend/render_software.hpp"` 到 `gpu.cpp` → 退出 1、定位 `gpu.cpp:4`、双规则同时命中；自动恢复后退出 0 且 `git diff` 无损。已接入 CI compliance job。
- **P1-4 format/tidy 最小集（进行中）**：落地 `.clang-format`（LLVM/4 空格/100 列，注释明示**禁止全仓 reformat**）、`.clang-tidy`（最小集，标注未实测）、`scripts/check-format.py`——改动文件 = `git diff --name-only <base>` + 未跟踪源码（base 无效时 WARN 降级 status 兜底）；**工具缺失不静默**：默认 `[SKIP]` 退出 0 带安装指引，`--require-tool`（CI）FAIL 退出 1。CI compliance job 加 `pip install clang-format==18.1.8`（固定版本保规则可复现）+ format gate step。
- **本机实测**：P1-3 正向 0 findings / 负向退出 1（精确行号+双规则）/ 恢复无损；P1-4 SKIP 退出 0、`--require-tool` 退出 1；`changed_files("HEAD")` 精确列出工作区两个改动源文件（非源码过滤正确）；YAML compliance steps 含全部新环节。
- **全量零失败**：`dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设 dev 5/5 / cxx23 5/5 / coverage 1/1 / vulkan 5/5；覆盖率 3497/4082 = 85.67%（`--min 84`）；`check-arch` 0 findings；九锚点双跑一致；`scan-assets` 0 findings / `check-licenses` 0 失败；新脚本 0 lint。
- **诚实边界**：① **clang-format 实际格式检查路径本机与 CI 均未实跑**（本机无工具、CI 未运行）——「负向验证：插入不合规缩进 → 退出 1」待 CI 首跑闭合，P1-4 记**进行中**；② `.clang-tidy` 只固化配置、未运行（后续刀）；③ CI `--base` 降级链（PR base → push before → HEAD）的新分支首推行为待 CI 观察；④ 验证期间用 `PYTHONDONTWRITEBYTECODE=1` 防止 `.pyc` 再次污染（上刀教训），负向注入经临时脚本自动恢复、无残留；⑤ 本刀改动（9 修改 + 4 新增）未提交，保留工作区供审计。
- **文档同步**：`docs/remediation-plan.md`（§0.2 两行状态、§3 状态行、§7 第 3 刀、新增 §11.4）+ brain 副本。

## 近期变更（2026-11-17 · 第 4 刀 P1-6 / P1-9 / P1-10：zeta 分叉闭合 + 组合矩阵 + 驱动降级，零资产）

- **P1-6 Vulkan zeta 清除（方案 ①，双后端零分叉）**：`render_vulkan.cpp` 新增 `clear_depth_`——Z32F 紧凑表面（无 pitch）几何/溢出校验 → GPU `vkCmdFillBuffer(bit_cast<u32>(depth_clear))` → 一次回写，与软件后端 `fill32` 同值；抽出 `fill_and_wait_` 供颜色与 zeta 共用（与 `copy_and_writeback_` 统一 Blit/Draw 同理）。**执行顺序与软件后端对齐（先 zeta 后颜色）**——zeta 失败时颜色不清，错误路径副作用一致（执行顺序一致，非原子事务；审计后修订）。**真实 GPU 实测**：`[PASS] vulkan clear+zeta vs software: zeta hash=0xDFCB3795C607C825`（颜色 + zeta 双表面逐位一致）；校验面断言两后端错误码相同且显存不被半执行。
- **P1-9 组合矩阵 + CI 分层**：本机实测 `vulkan × cxx23` / `× coverage` / `× asan` 三组合（configure + build + 单测全过、0 警告，经 P1-8 离线覆盖复用固定 commit 源码免网络）；asan 插桩本机不支持（WARN 跳过，仅 CI 真实）。CI 新增 `vulkan-compile` job（分层：依赖引入 + 编译 + 无设备测试；设备路径 opt-in，注释明示 SKIP 不计为通过）。组合目录实测后已清理。
- **P1-10 健康探测**：`initialize()` 前置 `probe_vulkan_devices()`（零依赖、与 CLI 同源）——loader_error 非空或 0 设备即返回 `Unsupported` 供调用方降级；判据在 `test_vulkan_probe.cpp` 有契约测试。**诚实边界**：探测防不住 `vkCreateDevice` 内部的驱动级崩溃（进程级），已文档化；进程隔离留 M-A2 后评估，不假装能防。
- **全量零失败**：`dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设 dev 5/5 / cxx23 5/5 / coverage 1/1 / vulkan 5/5；opt-in 设备测试退出 0；覆盖率 85.67%（`--min 84`）；九锚点双跑一致；`check-arch` 0 findings；双合规 0 findings / 0 失败；改动 0 lint；YAML jobs = build-test / coverage / acceptance / vulkan-compile / compliance。
- **诚实边界**：CI 真实运行未验证（含三个新 job）；`vulkan × asan` 插桩路径仅 CI；P1-10 探测失败路径本机无法模拟（依赖 probe 契约测试 + 代码核对）；本刀改动未提交（累计工作区供审计）。
- **文档同步**：`docs/remediation-plan.md`（§0.2 三行、§3 三条状态、§7 第 4 刀、新增 §11.5）+ brain 副本。

## 近期变更（2026-11-17 · 第 5 刀 P2-4 / P2-5 / P2-8：几何溢出 + ISA 防呆 + 后端契约，零资产）

- **P2-4 三处 `width*4u` u64 化**（`gpu.cpp` set_render_target、`render_software.cpp` validate_surface_ 比较；`maxwell_3d.cpp` submit_draw 组装前拦截 `u64(width)*4 > 0xFFFFFFFF` → `InvalidArgument` 再赋 pitch）。**4 条用例**：`width=0x40000000/pitch=0` → InvalidArgument（修复前回绕为 0 绕过校验，区分性成立）；极值 0x3FFFFFFF/0xFFFFFFFC 不误伤（由范围校验拦 OutOfRange）；正常几何回归；maxwell 寄存器路径溢出（组装校验先于顶点读取）。
- **P2-5 ISA 模式字符编译期失败**：`make_opcode_entry` 的 `default:` 由静默 break 改 `throw`（并去掉 noexcept——运行期抛异常而非 terminate）；扩表时写错一个字符会静默缩小 mask 导致误译码的隐患消除。**负向验证实测**：临时把 pattern 一个 `-` 改 `x` → dev 构建退出 1（诊断 `isa.hpp:93` consteval throw）；恢复后退出 0，脚本原子注入/恢复、无残留。**C++23 降级路径一并验证**（cxx23-fallback 0 警告 + 5/5）。
- **P2-8 后端同步消费契约**：`IRenderBackend::submit` 补契约注释（commands 仅本次调用有效、必须同步消费、异步后端返回前拷贝）；新增 **ADR 0009** 钉死决策。诚实边界：注释无编译期强制力，M-A2 引入异步时评审须显式核对。
- **全量零失败**：覆盖率 **3502/4083 = 85.77%**（--min 84）；`dev-check.py --with-vulkan` → **ALL PASS (FAIL=0 WARN=0 SKIP=0)**；四预设全过 0 警告；九锚点逐位不变（`m3 macro value = 0x00000025` 保持）双跑一致；`check-arch` 0 findings；双合规 0 findings / 0 失败；0 lint。
- **诚实边界**：P2-4 与两后端错误码一致性的联动复核属 P2-11 范围（未做）；本刀改动未提交（累计工作区供审计）。
- **文档同步**：`docs/remediation-plan.md`（§0.2 三行、§4 三条、§7 第 5 刀、新增 §11.6、头部数字）+ brain 副本；新增 `docs/adr/0009-render-backend-submit-contract.md`。

## 近期变更（2026-11-17 · 审计后修复 P1-1：CI 格式门禁空转，零资产）

- **触发**：用户要求对本次对话生成的全部代码（17 修改 + 5 新增，886 insertions / 77 deletions + 基线生成的 blit_sampler/draw_raster）做系统性审计，随后指令「修复 P1-1」。审计报告落地于 `docs/code-audit-2026-11-17.md`（1 项 P1 / 5 项 P2 / 5 项 P3，含定位、证据、建议与符合性核对）。
- **P1-1 缺陷**：`scripts/check-format.py` 在 `--require-tool`（CI）下 `git diff` 失败仅 WARN，随后 `[SKIP]` 退出 0；配合 checkout 默认 `fetch-depth: 1`，PR base sha 不在 shallow clone 中 → 门禁在 PR 上完全空转（违反清单 P1-4 验收判据）。
- **修复（两文件）**：① `changed_files(base, root, require_base=False)` — CI 模式 diff 失败抛 `RuntimeError`，`main()` 捕获后 FAIL 退出 1（本地默认仍 WARN + status 兜底）；② `.github/workflows/ci.yml` compliance job 的 checkout 加 `fetch-depth: 0`，`--base` 末级 fallback 由 `'HEAD'`（永远空 diff）改为 `'HEAD^'`。
- **本机验证**：无效 base → CLI 退出 1（`FAIL ... 格式门禁不允许在 base 不可用时静默跳过`）；有效 base → 收集到 10 个改动文件；工具缺失原有路径不变（require → 1 / 默认 → SKIP 0）；PyYAML 解析 checkout/format step 结构正确；临时验证文件清理。
- **修复后全量零失败**：`dev-check.py --with-vulkan` ALL PASS (FAIL=0 WARN=0 SKIP=0)；四预设全过；`check-arch` 0 findings；双合规 0 findings / 0 失败。
- **诚实边界**：GitHub Actions 真实 PR 行为仍未实跑；审计其余发现（P2-1~P2-5 / P3-1~P3-5）保持原状态，其中 P2-2 对应清单 P2-9、P2-5 为文档表述修正，留待后续刀。
- **文档同步**：审计报告新增 §5 修复记录；`docs/remediation-plan.md` §0.2 P1-4 行 + §11.7 + brain 副本。

## 近期变更（2026-11-17 · 修复审计 P2-1 / P2-5，零资产）

- **触发**：用户指令「修复 P2-1 和 P2-5」（审计报告的两项 P2）。
- **P2-1**：`render_vulkan.cpp::clear_depth_` 改为**先校验后计算**——先用 `width > kMaxU64/4/height` 证明 u32×u32×4 不产生 u64 回绕，再算 `depth_bytes`；32 位 size_t 限制改 `if constexpr`，消除 64 位恒假比较。新增 u64 回绕边界用例（`width=height=0xFFFFFFFF` → Vulkan 侧 `InvalidArgument`）钉死契约。
- **P2-5**：三处代码/测试注释 + 清单 §3 P1-6 完成记录 / §11.5 + 本日志第 4 刀条目统一为「执行顺序一致（非原子）」，明确「若颜色阶段失败，zeta 已写入，两后端处于相同的部分写入状态」。审计发现条目本身保留原文以留存历史。
- **验证**：vulkan 构建 0 警告；opt-in 真实设备测试全过（含新边界 + zeta 黄金 `0xDFCB3795C607C825` 逐位一致）；dev 构建/测试全过；grep 复核无遗留「事务性一致」（其他主题的「事务性」如 NRO 装载回滚未动）。
- **诚实边界**：`render_software.cpp` 的同类计算未纳入本次修复——当前 4 MiB `check_range` 兜底无行为差异，若显存模型放大需一并加固（已在审计报告 §6 标注）。
- **文档同步**：审计报告 §6 修复记录；`remediation-plan.md` 两处表述；brain 副本。

## 近期变更（2026-11-17 · W1 后端能力协商：BlockLinear 边界泄漏闭合，零资产）

- **触发**：用户澄清 W1 定义（后端能力不对称：Clear/Blit 路径上软件后端支持 BlockLinear、Vulkan v0 拒绝），并指定方向 1「能力协商（最小）」。
- **接口契约**：`IRenderBackend` 新增纯虚 `supports(rhi::Layout)`（false = 不能正确执行，调用方必须提交前早失败）；`subsystems.hpp` 引入 `rhi/rhi.hpp`（无环）；注释写明「只表达能力集合，数值等价仍由黄金用例保证」并链接 ADR 0008 §12。
- **双层协商**：`Gpu::bind_backend` 校验后端至少支持 Pitch（帧目标恒为 Pitch）否则立即 Unsupported；`Gpu::tick` 组帧后遍历每条命令的 `dst` /（Blit）`src` Layout，不支持则在 `submit` 之前早失败（`submit_count()` 不变）。Vulkan 后端自身 Layout 拒绝保留为第二道防线。
- **能力矩阵**：Software Pitch✓/BlockLinear✓；Vulkan v0 Pitch✓/BlockLinear✗；NullRenderBackend 测试替身全✓。新增 Layout 取值时 pure virtual 强迫所有实现更新，矩阵由单测固定（防复发）。
- **测试**：`test_backend_capability_negotiation`（矩阵、bind 期无 Pitch 拒绝、BlockLinear 命令在受限后端早失败且 submit 未调用、软件后端同命令仍成功）；Vulkan offline 契约固定两后端能力矩阵。
- **验证**：dev / vulkan 构建 0 警告；dev 单测全过；opt-in 真实设备测试全过（zeta 黄金 `0xDFCB3795C607C825` 逐位一致）；原有功能与九锚点不变。
- **诚实边界**：这是协商早失败而非补齐 Vulkan BlockLinear 执行能力；真正等价需 M-A2 的 VkImage 布局路径。
- **文档同步**：ADR 0008 §12；清单 §11.8；brain 副本。

## 近期变更（2026-11-28 · S1/S2/W2–W5 批量处理）

- **S1 提交**：`6476bcd` —— 19 modified + 6 untracked = 25 文件、1566 insertions（用户看到的 1102 不含 untracked），无 build/、reference/、pyc 混入，工作区干净。
- **S2 CI 端到端负向验证：外部阻塞（未完成）**。`git remote -v` 为空、`gh` Permission denied——无远程仓库与认证，无法推送 PR 或触发 GitHub Actions；未虚构 CI 结果。需用户补充 remote URL + 认证后推送开 PR，核对 coverage/acceptance/vulkan-compile/compliance 四 job（尤其 format gate 的 PR 负向验证）。
- **W2 Draw 8 MiB 分配**：`draw_raster.cpp` 去掉 `gpu::Memory scratch{source.size()}` 与 4 MiB `mirror` 两处命中，改为按命令引用区域（目标面/顶点流/索引缓冲/着色器）做紧凑镜像 + 地址重映射；索引绘制先读索引缓冲求实际最大顶点号，避免 2^32 上界镜像。原有 draw/indexed/strip/fan/blend/shader 黄金逐位一致。
- **W3 probe 错误透传**：`render_vulkan.cpp::initialize` 的 probe 失败分支由 `fail("crashed host allocation")` 改为 `std::unexpected(probed.error())`，原始错误码与消息上传。
- **W4 blit 双实现合并**：`blit_sampler::surface_pixel_addr` 成为唯一寻址实现（Pitch/BlockLinear）；`sample_blit_pixels` 泛化到双布局并承担全部校验；`SoftwareBackend::execute_blit_` 与 `pixel_addr_` 均改调公共实现，只保留写回；CMake `wrinkle_render_sw` 链接 `wrinkle_blit_sampler`。旧测试契约（BlockLinear→Unsupported）按新单一实现更新，并新增未知 Layout Unsupported 分支。
- **W5 许可复核（8/15 定案）**：只读获取 8 项明确上游 LICENSE 原文（记录 commit/日期/原文哈希）；2 项 GitHub 搜索候选（libadrenotools=BSD-2-Clause、zbic=**GPL-2.0 高风险**）仅标注候选、不擅自定案；5 项无 cpmfile URL 保留待复核。更正 sirit=BSD-3-Clause（原记 MIT/Apache）、reshade=BSD-3-Clause（原记非标准）。R1.3 前置闭合。原文留存 `build/license-probe/`（gitignore 排除）。
- **验证**：dev/vulkan 构建 0 警告；四预设全过；opt-in 设备测试全过；九锚点不变；`check-arch` 0 findings；合规 WARN 11→10 / 0 FAIL。
- **诚实边界**：S2 未触发 CI；W5 仅 8 项定案（其余 7 项如实标注），zbic 候选 GPL-2.0 若确认为 cpmfile 指向则禁止引入。

## 近期变更（2026-11-28 · 第 6 刀 P2-6 / P2-7 / P2-13，零资产）

- **触发**：用户「不提供额外信息，继续推进」——S2（需 remote/认证）与 W5 剩余 7 项（需 cpmfile URL）属外部阻塞，按 §7 顺序推进第 6 刀，保持进度不停滞。
- **P2-6 重叠 blit**：方案 A。W4 合并后只剩一份采样实现，在 `sample_blit_pixels` 加共享 `blit_surfaces_overlap`（Pitch/BlockLinear 实际区间相交判定）→ `Unsupported`；软件后端经 `execute_blit_` 自动同口径。用例：同表面 / 部分相交 → Unsupported；地址相邻不重叠 → 成功。
- **P2-7 + P2-13 轨迹语义与格式**：方案 B + v2 一次切换。`TraceEvent` 加 `gpu_seq`，`tick` 仅内核虚拟时钟；Gpu/Frame 行输出 `seq=`；`kTraceFormatHeader` 单一导出，保存端共用，加载端对版本不匹配/缺失明确报错（diff 透传）；落地 `docs/trace-format-v2.md`（v1 归档转换与迁留）。
- **过程修正**：构建曾因 `TraceRecorder` 残留旧 `kTraceHeader` 失败；修复前显示的「all suites OK」是旧二进制结果，不作数，重建后复验通过。
- **验证**：dev/vulkan 构建 0 警告；四预设与 opt-in 设备测试全过；九锚点不变；`check-arch` 0 findings；合规 0 FAIL。
- **诚实边界**：轨迹格式 v1→v2 为不可逆切换，旧归档须按文档转换；S2 仍未触发 CI、W5 7 项仍待外部输入（未虚构）。

## 近期变更（2026-11-28 · 第 7 刀 P2-2 / P2-3：README 与 ADR 索引，零资产）

- **触发**：用户「继续」——按 §7 顺序执行纯文档刀，无外部依赖。
- **P2-2 README**：历史段标注「当时数据」，新增「当前已验证状态（2026-11-28）」覆盖 M2.5 / M3 / Loader / 覆盖率四关键词；fixture 更正为 74 条；补四预设、一键验收与门禁命令；数字注明权威来源为生成物（coverage-baseline / cpu-coverage / 清单 §11），避免硬编码漂移。
- **P2-3 ADR 索引**：新增 `docs/adr/README.md`（编号策略、状态枚举、0001–0009 每号解释、核对命令）。0001–0006 缺号结论：唯一引用 `project-plan.md:377`、0006 零引用、git 历史仅到基线 → 推断「规划未归档 / 编号跳过」，**不补写正文、不虚构历史决策**。
- **验证**：四关键词命中（M3/M2.5/Loader/覆盖率均 ≥1）、索引 9 行；`dev-check --with-vulkan` ALL PASS；合规 0 FAIL。
- **文档同步**：清单 §0.2/§3/§7/§11.11 与 brain 副本；新增 `docs/adr/README.md`。

## 近期变更（2026-11-28 · 第 8 刀 P2-1：main 瘦身与集成测试，零资产）

- **触发**：用户「继续」——§7 最后一刀，前七刀全绿。
- **抽取**：`main.cpp` **975→14 行**；场景原样搬到 `src/app/smoke_scenarios.cpp`（`SmokeResult` + `run_all_scenarios()` + `print_smoke_summary()`），59 处 `return 1` 改 `unexpected`；摘要格式逐字不变。
- **接线**：场景独立静态库 `wrinkle_smoke_scenarios`，app 与集成测试共用；新增 `tests/integration/test_smoke_scenarios.cpp`（`check.hpp` 断言九黄金哈希 + sum/backend/trace），`add_test` → **ctest 5→6**。
- **负向验证**：篡改首帧黄金值末位 → 重新构建后 ctest 退出 8（失败），恢复后退出 0。首次脚本因 PATH 问题在恢复前崩溃并污染断言文件，发现后立即恢复并改用 try/finally 重做（诚实记录）。
- **锚点/全量**：九锚点逐位不变且双跑一致；`dev-check --with-vulkan` ALL PASS；覆盖率 3602/4201 = 85.74%；合规 0 FAIL；构建 0 警告。
- **诚实边界**：S2（CI 真实 PR）与 W5 七项许可仍需外部输入；§7 八刀至此全部完成。

## 历史变更（2026-10-22）

- **代码微调（18:14–18:24）**：`aarch64_interpreter.cpp` 补 `CBZ/CBNZ`、RET/BR/BLR、NOP、LDR/STR；`bench_cpu.cpp`/`CMakePresets.json`/`bench/CMakeLists.txt` 收尾。
- **文档更新（18:47–18:48）**：`README.md` 更新 `cpu_dispatch_loop` 基线为区间 `6.67~7.10`，注明 `release-thinlto` 新增同名 test preset；`docs/project-plan.md` 新增 §8「当前进度与后续行动」。
- **CI（10/21）**：`.github/workflows/ci.yml` 就位——Ubuntu 跑 `dev/asan/tsan/cxx23-fallback` + Windows MSVC，外加合规门禁（许可证白名单 / 资产扫描 / REUSE lint）。

---

## 已知问题 / 待办

| # | 问题 | 状态 | 处理 |
|---|---|---|---|
| 1 | 无独立进度/验收日志（散落在 README 与 project-plan §8） | ✅ 已建 `docs/progress-log.md`（本文件） | 持续维护 |
| 2 | `bench_cpu.cpp` 注释写 "Debug 500 ns/instr"，但 `bench/CMakeLists.txt` 注入 `2000.0` | ✅ 已修正注释为 2000 | 已修复 |
| 3 | 无一键验收脚本，协作者需手动跑多条命令 | ✅ 已建 `scripts/dev-check.py`（含合规门禁，与 CI 对齐） | 见下"验证方式" |
| 4 | GPU/Shader 专家未到位（R3 最高风险） | ⬜ 待招募 | M3 前必须解决 |
| 5 | M2-B 切片二首个外部依赖（dynarmic）接入策略未定（vendor vs submodule） | ⬜ 待决策 | M2-B 切片二启动前 |
| 6 | M3 起需用户自持资产（prod.keys/固件） | ✅ 清单已列（`docs/m3-user-assets.md`）；导入接缝已就位（`wrinkle_keys` CLI，2026-10-31）；资产本体仍须用户自行 dump，NCA 内容解析留待后续切片 | 已解决（结构侧） |

---

## 验证方式（验收底座）

一键验收（在 MSYS2 UCRT64 终端，`C:\msys64\ucrt64\bin` 已加入 PATH）：

```bash
python scripts/dev-check.py                # 全量：配置→构建→ctest→冒烟→基准→比对基线
python scripts/dev-check.py --update-baseline   # 把本次实测写入 bench/baseline.json
```

脚本输出 `[PASS]/[FAIL]/[WARN]/[SKIP]` 报告，退出码 0=全通过（WARN 不阻断）。
它覆盖：cmake 配置、构建（0 警告期望）、ctest（5/5）、`wrinkle_smoke`（退出码 + `sum 1..10 = 55`）、
四个微基准、两个合规门禁（`check-licenses.py` / `scan-assets.py`，与 CI 完全一致），
并对 `try_resolve_fast`（≤3ns）、`cpu_dispatch_loop`（≤50ns）做硬预算判定，
对其余指标做相对基线 20% 的回归告警。

> `bench/baseline.json` 是**本机相关**数据（已加入 `.gitignore`，请勿提交）；
> 仓库内的事实基线以 `README.md` 与本文件的快照为准。

---

## 下一步落地优先级（建议）

1. **P0 验收底座**：`scripts/dev-check.py` + 本日志（已完成）。→ 让每次改动都有客观判定。
2. **P1 扩展 M2-A 指令覆盖**：乘法/除法、显式移位、更多 load/store 变体；fixture 扩到 80–120 条。→ 零依赖、可离线，且直接复用为 M2-B JIT 黄金测试。
3. **P2 M2-B `ICpuBackend` seam**：定 `src/core/jit/` 与接口，接入 dynarmic（首个外部依赖）。→ 同份 fixture 在解释器/JIT 两后端结果一致。
4. **P3 Kernel 基础对象 + SVC 分发**：`Thread`/`Process`/同步/`IKernel`。→ 能加载运行最小 homebrew。
5. **P4 M2.5 工具链**：✅ 已完成（Record/Replay + IPC Trace + Differ，确定性回放网就位）。→ 后续 GPU/HLE 全程跑在回归网。
6. **P5 文档/小修**：维护本日志；M3 前列出用户资产清单；决策 dynarmic 接入方式。

---

## 性能基线快照（2026-10-22，dev / release）

| 指标 | 实测 | 预算 |
|---|---|---|
| `try_resolve_fast` | 0.359 ns/op | ≤ 3 ns |
| `page_table_tlb_hit` | 0.492 ns/op | — |
| `fastmem_direct` | 0.393 ns/op | — |
| `advance_empty` | 1.579 ns/op | — |
| `advance_100pend` | 1.628 ns/op | — |
| `cpu_dispatch_loop` | 6.67~7.10 / 5.570 ns/instr | ≤ 50 ns/instr |
| `cpu_load_store_loop` | 8.52~8.59 / 7.327 ns/instr | — |

> 解释器是"正确性优先"的参考实现；上述数值是 M2-B 引入 dynarmic/JIT 后的对照基线，也是回归门禁起点。

## 近期变更（2026-10-31 · 续：loader 接缝工业级验收 + WRINKLE-1/2/3 修复）

- **质量规格落地**：新增 `docs/quality-spec-loader-seam.md`——本切片 10 项产出的可执行验收依据（量化指标/规范约束/14 项边界清单/缺陷登记/验收流程），后续切片以之为模板。
- **WRINKLE-1 修复（诊断透传）**：`KeyVault::load_from_file` 增加 `KeyParseDiag*` 参数并透传给 `parse`；`wrinkle_keys` CLI 传入 diag 后解析错误行号可正确输出。修复前文件加载路径的错误恒报「第 0 行」（测试只覆盖了内存 parse 路径，未覆盖 CLI 实际走的文件加载路径）。
- **WRINKLE-2/3 补用例**：新增 `test_parse_edge_cases`——空/仅注释/仅 BOM 文件（0 条目成功，CLI 退出 1）与超长键名（>63 字符 diag 缓冲：成功解析可查 + 失败时截断不越界）；`test_load_from_file` 增加文件级错误路径 diag 行号断言（WRINKLE-1 回归）。
- **验收门禁实测记录**（全部命令退出码归档）：
  - dev：0 警告构建，ctest 5/5；
  - smoke 双跑：三帧哈希锚点 `0x61D05E6725BD8325` / `0xCA2A401759DBAF25` / `0xEBDAB59BF2A02325` 逐位一致；
  - CLI 端到端 5 场景：成功=0 / 缺失=1 / 解析错误=1 且「第 2 行」正确 / 空文件=1 / 固件空目录=2；
  - 性能：200 条合成 keys 纯解析边际耗时 222.3 μs（差分法 40 次均值）< 1 ms 预算；`cpu_dispatch_loop` 6.976 ≤ 50 ns/instr、`try_resolve_fast` 0.397 ≤ 3 ns（预算未回退）；
  - release-thinlto：0 代码警告构建，ctest 5/5；
  - 合规：`scan-assets.py` 0 findings、`check-licenses.py` 0 failure。
- **新发现既有缺陷 WRINKLE-4（非本切片引入）**：`cxx23-fallback` 预设构建失败于 `src/core/kernel/service_registry.hpp:59`（`std::unordered_map` 触发 GCC 16.1 libstdc++ C++23 静态断言）。时间戳证据：该文件 2026-10-25 01:27 落地，cxx23-fallback 上次验证绿为 10-22（早于其存在）；编译在 kernel 即失败、未达 loader。已登记进规格 §6，修复待授权（建议改线性表/DispatchTable，与项目零 if-else 表驱动哲学一致）。
- **边界（诚实记录）**：REUSE lint 与 asan/tsan 依赖 CI（本地无 reuse 工具/MSYS2 不支持 sanitizer）；固件权限拒绝子树（规格 §4 场景 13）本机不可稳定模拟，列接受差距。
## 近期变更（2026-11-29 · S2/W5 外部项闭环与 CI 全绿）

- **S2 CI 端到端负向验证闭合**：用户提供 GitHub remote（`duwilliam082-max/wrinkle-switch`），推送基线后开 PR #1（分支 `verify/format-gate`，故意追加违反 clang-format 的声明）→ `license + asset gates` job 真实失败，CI 日志 `FAIL src/app/main.cpp 不符合 .clang-format` + `check-format: 1 个文件不合规`，退出码 1——证明格式门禁在 PR 上真实生效。PR 已关闭、临时分支已删除。
- **CI 全绿（9/9）**：连续修复 4 个由真实 Actions 暴露的配置缺陷——① asan/tsan 下 `try_resolve_fast` 硬预算 3ns 误杀（Debug 放宽到 20ns，与 cpu bench 同模式）；② `windows-msvc` 缺 buildPreset（CMakePresets.json 补上）；③ `bench_memory.cpp` 旧 ternary 格式不合规（clang-format 18.1.8 格式化）；④ REUSE.toml `version="1.0"` 类型错误 + 缺 LICENSES 目录（version=1 + 补 MIT/Apache-2.0 全文 + reuse-action v4→v6 匹配 schema）。最新 run `34dbae9` conclusion=success，9 个 job 全绿。
- **W5 七项许可复核闭合**：从 `third_party/reference/eden/cpmfile.json` 提取精确 repo/commit，逐项抓取上游 LICENSE 原文核实：libadrenotools=BSD-2-Clause @8ba23b42d7、linkernsbypass=BSD-2-Clause @aa3975893d、lagoon=MIT @1.0.0（旧"来源不足"三项补全）；zbic=GNU GPL v2 @11b08f27 已逐字核对 → 判定禁止引入（与 MIT/Apache 冲突；已有 MIT 的 bc_decoder 替代）。保留 3 项：tzdb_to_nx 上游 404、nx_tzdb externals 无 URL、Lua/Python 尚未选定——均属未引入且来源不足，不虚构结论。`check-licenses.py` 0 failure，8 warning（均为未引入项）。
- **文档同步**：`docs/remediation-plan.md` §11.9 的 S2/W5 状态由"外部阻塞/部分完成"改为"已完成"，`docs/deps-license.csv` 更新 4 行定案结论，`docs/code-audit-2026-11-17.md` 保留历史审计记录不改。
- **验证**：`dev-check.py` ALL PASS、`check-arch.py` 0 findings、`reuse lint` 144/144、9 锚点逐位不变、覆盖率 85.80%（≥84% 门禁）。
