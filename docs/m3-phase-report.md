# Wrinkle26 M3 阶段技术报告：图形前端与资产接缝

> **文档定位**：M3 里程碑阶段性成果的完整技术整合——覆盖架构、模块设计、硬件格式事实、
> 质量保证体系、验证证据与后续路线。与 `docs/project-plan.md`（规划）、
> `docs/progress-log.md`（逐切片日志）、`docs/m3-user-assets.md`（资产操作指南）互为补充；
> 本文是**面向交付与评审的总览**。
>
> **状态**：M3 v0 → M3.1 → M3.2 与资产接缝已完成；3D 管线语义及以后见 §9。
> **完成度估计**：约 15%（距"能跑商业游戏"尚缺 M3 余量 → M5）。

---

## 1. 执行摘要

M3 以**零资产合成路径**启动图形栈：在完全不依赖用户密钥、系统固件或任何真实主机内容的
前提下，交付了一条可运行、可测试、可确定性回放的图形管线，以及承接未来真实内容的
资产接缝（Loader/Crypto 首片）。

**核心成果**：

1. **完整合成图形链路**：pushbuffer 命令字解码 → 引擎路由（Fermi2D / Maxwell3D）→
   RHI 渲染级命令 → 确定性软件后端 → 帧内容 FNV-1a 哈希。合成首帧（清屏 + 块传送 +
   缩放 + BlockLinear 交织源）全部通过像素级与哈希双验收。
2. **MME 宏机制**：32 位宏指令集解释器 + Maxwell3D 骨架（上传 / 绑定 / 调用垫 /
   方法发射回放）。宏是真实游戏命令流的主力路径——该架构就绪后，真实 3D 命令流的
   接收面已成型。
3. **着色器前端**：表驱动 ISA 译码（9 条指令）+ 最小 IR + 确定性软件解释器，
   "编码 → 译码 → IR → 执行"全链黄金用例在跑。
4. **确定性回归网**：GPU 方法调用与帧哈希全部进入 M2.5 的 Record/Replay/Trace
   工具链；同输入必得同帧（跨进程双跑逐位一致），篡改可定位分叉。
5. **资产接缝**：`KeyVault`（prod.keys 解析，值只驻留内存）+ `FirmwareCatalog`
   （固件目录非敏感扫描）+ `wrinkle_keys` 自检 CLI——为真实内容验证阶段预备的
   合规入口，当前以合成 fixture 验收。

**质量结论**：dev 预设构建 **0 错误 0 警告**（`-Wall -Wextra -Wpedantic -Wconversion
-Wshadow` 且警告即错误）；ctest **5/5**；资产合规扫描 **0 findings**；
冒烟四指标（三帧哈希 + 宏值）跨进程双跑**逐位一致**。

---

## 2. 范围与合规边界

### 2.1 零资产合成路径

M3 全部图形工作由**自造的合成命令流**驱动（按真实硬件位域格式编码），不依赖
`prod.keys`、系统固件或任何真实主机内容。命令本身不加密，homebrew（NRO）亦不依赖
完整系统档案——因此 M3 主体工作在资产到位前即可独立推进并验收。

真实系统内容验证（M3 末段切片）才需要用户自持资产，详见 §5.4 与 `docs/m3-user-assets.md`。

### 2.2 资产合规红线（不可违反）

| 红线 | 执行手段 |
|---|---|
| 密钥值 / 固件 / 游戏 dump / PRODINFO：零入库、零 CI、零 Release | `scripts/scan-assets.py` 门禁（当前 0 findings）；`KeyVault` 结构上只承载非敏感报告 |
| 密钥值只驻留内存 | `KeyVault::find` 仅供内部消费；报告 / 错误消息 / 日志均不含任何值 |
| 资产只能来自用户自有主机的自 dump | 文档明示；不提供、不链接任何资产下载来源 |

### 2.3 明确排除项

- **DRM / 加密规避**：不在范围内。合法路线是"用户自持密钥解密自己拥有的内容"；
  任何"无需用户密钥即可解密加密内容"的方案均被拒绝（技术不成立 + 法律直接风险）。
- **GPL 代码搬运**：NxEmu、yuzu 系参考实现仅作**行为级事实核对**（L3 复用分层），
  一行代码不得并入 MIT 主体。本文所有"事实"均为独立重述，实现为自研。
- **UI / Qt 前端**：整体后置到核心能出图之后（项目既定策略：headless 优先）。

---

## 3. 总体架构

### 3.1 模块与库布局

| 库 | 源文件 | 职责 |
|---|---|---|
| `wrinkle_rhi`（INTERFACE） | `src/rhi/rhi.hpp` | 渲染级命令契约（POD）：`Command{Clear,Blit}`、`SurfaceDesc`、`Rect`、`Format`、`Layout`、缩放步长。**不含任何引擎语义** |
| `wrinkle_gpu` | `src/core/gpu/`：`command.hpp`、`gpu_memory.{hpp,cpp}`、`fermi_2d.{hpp,cpp}`、`maxwell_3d.{hpp,cpp}`、`macro_interpreter.hpp`、`gpu.{hpp,cpp}`、`texture/swizzle.{hpp,cpp}` | pushbuffer 命令处理器、引擎（2D/3D 骨架）、MME 宏解释器、纹理 swizzle、平坦显存与帧哈希 |
| `wrinkle_render_sw` | `src/backend/render_software.{hpp,cpp}` | 确定性软件渲染后端：在 `gpu::Memory` 上执行 RHI 命令，输出可哈希 |
| `wrinkle_shader` | `src/shader/`：`isa.hpp`、`ir.hpp`、`frontend.{hpp,cpp}`、`interp.{hpp,cpp}` | Maxwell ISA 译码表、最小 IR、IR 软件解释器 |
| `wrinkle_trace` | `src/core/kernel/trace.cpp` | Record/Replay/Trace 工具链（自 kernel 拆出独立成库，供 GPU 复用） |
| `wrinkle_loader` | `src/core/loader/`：`key_vault.{hpp,cpp}`、`firmware_catalog.{hpp,cpp}` | 用户自持资产的合规导入接缝（§5） |
| `wrinkle_keys`（CLI） | `tools/keys_check/main.cpp` | 资产本地自检（§5.3） |

### 3.2 依赖方向（强制约束）

```
app(smoke) ──→ gpu ──→ rhi ──→ core_interface
              │  └──→ trace ──→ core_interface        （gpu 不得依赖 kernel）
              └──→ render_sw ──→ gpu / rhi
shader ──→ core_interface          loader ──→ platform / core_interface
kernel ──→ cpu / trace             trace_diff(CLI) ──→ kernel
```

关键拆分：`wrinkle_trace` 从 `wrinkle_kernel` 独立成库——GPU 复用轨迹工具链而不得
反向依赖内核。

### 3.3 工程约定（全部新代码遵循）

1. **错误传播**：冷路径统一 `Result<T>` / `Status`（`std::expected`）；热路径禁止异常。
2. **断言式状态跟踪**：未知寄存器 / 未知编码 / 语义子集偏离 / 参数越界一律**显式报错**，
   绝不静默忽略、绝不猜测行为（R3"GPU 复杂度失控"风险的核心缓解策略）。
3. **数据表驱动**：寄存器语义、着色器 ISA、宏机制全部以数据表描述，增量解锁不写
   if-else 堆积。
4. **热路径零税**：引擎接口无虚调用、无 `std::function`（MME 解释器用模板静态分发）；
   轨迹发射端可选（默认 `nullptr`）。
5. **确定性优先**：时间无关（事件序号代替时钟）；帧哈希是"同输入必得同帧"的指纹。
6. **POD 契约**：RHI 命令可 `memcpy`、可入轨迹、未来可跨 ABI/RPC（未知命令种类显式报错）。

---

## 4. 图形栈模块详述

> 以下"事实"均为对公开硬件行为的独立重述（参考实现仅用于核对，未搬运代码）。

### 4.1 pushbuffer 命令字（`core/gpu/command.hpp`）

**32 位命令字位域事实**：

| 位域 | 含义 |
|---|---|
| bits 0:12 | `method`——方法地址（引擎寄存器空间的字偏移） |
| bits 13:15 | `subchannel`——子通道 0..7 |
| bits 16:28 | `count`——方法计数（Inline 模式下即立即数参数） |
| bits 29:31 | `mode`——提交模式 |

**提交模式语义**：

| 模式 | 值 | 行为 |
|---|---|---|
| Increasing | 1 | 后续 count 个数据字依次写 method, method+1, … |
| NonIncreasing | 3 | 后续 count 个数据字全写同一 method |
| IncreaseOnce | 5 | 首个数据字写 method+0 后自增一次，其余写同一 method |
| Inline | 4 | count 位域即数据参数，单次写入，无后续数据字 |
| IncreasingOld / NonIncreasingOld | 0 / 2 | 传统模式，现代流不出现，整字跳过 |

**路由事实**：`method < 0x40` → puller（宿主级方法：`BindObject`=0x0、`Nop`=0x2、
`WaitForIdle`=0x1E，未知显式报错）；`method ≥ 0x40` → 子通道绑定的引擎。

**引擎类号**（BindObject 参数，16 位）：Fermi2D=`0x902D`、Maxwell3D=`0xB197`、
KeplerCompute=`0xB1C0`、KeplerInlineToMemory=`0xA140`、MaxwellDmaCopy=`0xB0B5`。

> **关键实现事实**：BindObject 必须走 Increasing + 数据字——Inline 的参数域只有
> 13 位，装不下 16 位引擎类号。真实命令流同此。

命令处理器（`gpu.cpp`）的解码状态跨 `submit_command_list` 调用保留（真实命令流
允许分段提交）；`is_last_call`（命令字数据耗尽）是 Maxwell3D 宏的执行时机信号。

### 4.2 GPU 显存与帧哈希（`core/gpu/gpu_memory.{hpp,cpp}`）

平坦 4 MiB 显存（默认）：范围校验读写、`fill32`（小端）、单 u32 便捷访问。
**`hash()`（FNV-1a 64）** 对帧目标整块计算——确定性输出的指纹，进入 Frame 轨迹事件。

### 4.3 Fermi2D 引擎（`core/gpu/fermi_2d.{hpp,cpp}`）

**寄存器语义数据表**（方法号 → 名称，表外写入报 OutOfRange）：

| 方法号 | 寄存器 | 方法号 | 寄存器 |
|---|---|---|---|
| 0x80–0x89 | dst 表面（format/linear/block_size/depth/layer/pitch/width/height/addr） | 0x8C–0x95 | src 表面（同构） |
| 0xA0–0xA3 | clip 矩形 | 0xAB | operation |
| 0x220–0x223 | pixels_from_memory 控制 | 0x22C–0x22F | dst 矩形 |
| 0x230–0x233 | du_dx / dv_dy（32.32 定点） | 0x234–0x237 | src_x0 / src_y0（32.32） |

**触发点**：写 **0x237**（`src_y0` 高字）即触发 Blit 翻译——与真实引擎一致。

**事实值**：RGBA8(0xCF)、Pitch=1 / BlockLinear=0、SrcCopy=3。

**v0.5 支持的语义子集**（偏离即显式报错）：SrcCopy、双表面 RGBA8、Pitch 或
BlockLinear 布局（block_width/depth 必须为 0）、layer=0、depth=1、**非零 du/dv**
（任意正缩放，最近邻采样）。寄存器状态翻译为 RHI `Command`（含 `step_x/step_y`），
src 坐标取 32.32 定点的整数部分。

### 4.4 纹理引擎 v0：BlockLinear swizzle（`core/gpu/texture/swizzle.{hpp,cpp}`）

**布局事实**：

- GOB = 64 字节 × 8 行 = 512 字节；
- GOB 内 X/Y 交织：源 x 的 6 位散布到地址位 **{0,1,2,3,5,8}**，
  源 y 的 3 位散布到地址位 **{4,6,7}**；
- GOB 之上：`block_y = y>>3`；垂直方向按 `2^block_height_log2` 个 GOB 组成 block；
  水平 stride = align64(width × bpp)，GOB 在行内线性排列；
- 2D 引擎 `block_size` 寄存器是位域联合：block_width bits 0:3、
  block_height bits 4:7、block_depth bits 8:11（各自为 log2 值）。

**黄金偏移锚点**（w=16, bpp=4, bh=0，测试钉死）：`(1,0)→4`、`(4,0)→32`、
`(8,0)→256`、`(0,1)→16`、`(0,8)→512`（下一 GOB 行）。

API：`block_linear_offset / block_linear_size`（2D）、`decode_block_size`
（断言式：block_width≠0、block_depth≠0、bh>5 均报 Unsupported）、整面
`swizzle_image / unswizzle_image`（尺寸精确校验）、可移植 `pdep`。

### 4.5 确定性软件渲染后端（`backend/render_software.{hpp,cpp}`）

- 统一像素寻址 `pixel_addr_`：Pitch（`addr + y·pitch + x·bpp`）与
  BlockLinear（交织地址）一条路径；清屏对两种布局均支持（Pitch 走逐行 `fill32`
  快路径，pitch 填充字节不动以保持确定性）。
- Blit：**最近邻采样** `sample = src 原点 + (目标步进 × step >> 32)`；
  **逐采样点**断言式边界校验（不静默夹取）+ u64 乘法溢出防护；
  目标矩形必须完整落在表面内。
- 观测计数（submit / present / executed）供测试断言。
- Vulkan 离屏后端为后续可选切片，共享同一 RHI 命令契约。

### 4.6 着色器前端（`src/shader/`）

**ISA 译码表**（`isa.hpp`，consteval 构建 + static_assert 手工值自检）——
64 位指令，主操作码以 MSB 起的 16 位模式串（`0/1` 固定位、`-` 任意）描述：

| 指令 | 模式（bits 63:48） | 编码值 |
|---|---|---|
| EXIT | `111000110000----` | `0xE30 << 52` |
| MOV32I | `000000010000----` | `0x10 << 52` |
| MOV (reg) | `0101110010011---` | `0xB93 << 51` |
| FADD (reg) | `0101110001011---` | `0xB8B << 51` |
| FMUL (reg) | `0101110001101---` | `0xB8D << 51` |
| IADD (reg) | `0101110000010---` | `0xB82 << 51` |
| FADD32I | `000010----------` | `1 << 59` |
| IADD32I | `0001110---------` | `0xE << 57` |
| NOP | `0101000010110---` | `0xA16 << 51` |

**操作数字段事实**：dst bits 0:7、src_a bits 8:15、pred bits 16:19、src_b bits 20:27、
**imm32 bits 20:51**（"32I" 变体；v0 曾误按 20 位截断——已修复并以全域黄金用例钉死）。

**IR 与软件解释器**（`ir.hpp` / `interp.{hpp,cpp}`）：`Op{Nop,Mov,FAdd,FMul,IAdd,Exit}`
+ `use_imm` 区分 reg-reg 与 32I 立即数形态；256×32 位寄存器机，`run()` 是
(程序, 初值) 的纯函数——SPIR-V 代码生成之前的"着色器语义中间验收层"。
诚实边界：谓词位解码不消费；测试只用二进制精确可表示的 f32 值。

### 4.7 MME 宏解释器（`core/gpu/macro_interpreter.hpp`，header-only 模板）

**32 位宏指令位域事实**：

| 位域 | 含义 | 位域 | 含义 |
|---|---|---|---|
| bits 0:2 | operation | bits 8:10 | dst |
| bits 4:6 | result_operation | bits 11:13 | src_a |
| bit 4 | branch_condition（Zero/NotZero） | bits 14:16 | src_b |
| bit 5 | branch_annul（无延迟槽分支） | bits 14:31 | s18 立即数（与上者交叠） |
| bit 7 | is_exit | bits 17:21 | alu_operation / bf_src_bit |
| — | — | bits 22:26 / 27:31 | bf_size / bf_dst_bit |

**操作集**：ALU（9 种运算，含进位/借位语义）、AddImmediate、ExtractInsert、
ExtractShiftLeftImmediate / Register、Read（读引擎寄存器）、Branch、Unused（显式报错）。
**结果操作**（8 种）：IgnoreAndFetch、Move、MoveAndSetMethod、FetchAndSend、
MoveAndSend、FetchAndSetMethod、MoveAndSetMethodFetchAndSend、MoveAndSetMethodSend。

**状态机事实**：R0..R7，**R0 硬连线为零**；`params[0] → R1`，参数游标从 1 起；
pc 为字节偏移；**分支与 EXIT 均带延迟槽**（延迟槽内 EXIT 被忽略、分支非法）；
分支目标 = 基址 + s18×4；`MethodAddress`（12 位地址 + 6 位增量）发射后自增（12 位回绕）；
步数上限 0x100000（失控循环 → Timeout）。

### 4.8 Maxwell3D 骨架（`core/gpu/maxwell_3d.{hpp,cpp}`）

**寄存器语义数据表**（事实偏移）：nop@0x40、notify@0x41、wait_for_idle@0x44、
load_mme@0x45–0x48、shadow_ram_control@0x49、go_idle@0x4F（byte 0x100/0x104/0x110/
0x114/0x124/0x13C）。表外写入报 OutOfRange。

**宏机制三件套**：

1. **上传**：写 `load_mme.instruction`(0x46) 追加宏内存，指针 0x45 自增（上限 0x10000）；
2. **绑定**：写 `load_mme.start_address`(0x48) 记入 0x80 项绑定表，游标 0x47 自增；
3. **调用垫**：方法 ≥ **0xE00** 为宏垫，入口号 = `(method−0xE00)>>1 & 0x7F`
   （偶数垫 = 调用；奇数垫为参数续写，v0 显式拒绝）。命令字的数据字即宏参数，
   `is_last_call` 时执行。

**宏发射回放**：解释器 `Send` 缓冲进 `take_emitted_methods()` 取走式队列，
由 Gpu 在宏执行后**经正常方法路径**分发——进 G 轨迹 + 写引擎寄存器；
宏调用宏显式拒绝（防递归失控）。

### 4.9 观测与确定性回归（trace 扩展 + Record/Replay）

`TraceEvent` 扩展两类事件（复用 M2.5 `replay::IRecordReplaySink`，默认 nullptr 零热路径税）：

```text
G {tick} sub={} m=0x{:03X} v=0x{:08X}     # Gpu：一次方法调用（含宏发射的写入）
F {tick} frame={} hash=0x{:016X}          # Frame：一帧结束（frame_id + FNV-1a 帧哈希）
```

场景锚点：Fermi2D 完整 blit 命令流 = **35 行**（34 G + 1 F）；Maxwell3D 宏全链 =
**18 行**。同输入双跑轨迹逐行一致（`TraceVerifier`），篡改清屏色即在 Frame 行检出分叉。

---

## 5. Loader / Crypto 资产接缝（用户自持资产入口）

### 5.1 KeyVault（`core/loader/key_vault.{hpp,cpp}`）

`prod.keys` / `title.keys` 文本格式（`键名 = 十六进制值`，Lockpick_RCM 等标准工具的
输出）解析与内存驻留：

- **全有或全无**：任何一行非法即整体失败（拒绝"静默跳过坏行"，对齐
  m3-user-assets.md §6 的易错点）；结构化诊断 `KeyParseDiag` 只含行号与键名。
- **非敏感报告** `KeyReport`：条目数 / 密钥族（按代际后缀归并，如
  `master_key_0a` → 族 `master_key`、代际 0x0A）/ 最大代际——**结构上不存在承载
  键值的字段**；错误消息全部为静态字面量。

### 5.2 FirmwareCatalog（`core/loader/firmware_catalog.{hpp,cpp}`）

固件 dump 目录的**只读结构扫描**（非敏感元数据）：NCA/NSP 计数与总字节、顶层子目录数
（Ryujinx 布局 00/ 01/ …）。不读取、不解析内容本体；真实导入（NCA 解析 / 系统档案
装载）属于后续里程碑。

### 5.3 wrinkle_keys 自检 CLI（`tools/keys_check/`）

```text
用法: wrinkle_keys <prod.keys 路径> [固件目录]
退出码: 0 = 校验通过；1 = 用法错误或 keys 解析失败；2 = 固件目录无效或为空
```

输出只有非敏感元数据（条目数 / 密钥族 / 最大代际 / NCA 计数）——工具在结构上
无法显示密钥值（从不调用 `find` 取值）。

### 5.4 资产准备（真实内容验证阶段的前置）

按 `docs/m3-user-assets.md` 执行：自有主机自 dump → 仓库外组织
（`01-keys / 02-firmware / 03-manifest`，记录版本与 SHA-256）→ 本工具自检 →
交接只提供路径 / 版本 / 非敏感清单。**密钥与固件本体不进聊天、不入库、不上 CI。**

---

## 6. 关键事实与决策记录

### 6.1 架构决策（ADR 简表）

| # | 决策 | 理由 |
|---|---|---|
| D1 | 零资产合成路径先行 | 真实固件是 M3 末段门槛而非起点；回归网可先行建立 |
| D2 | 断言式状态跟踪 | R3（GPU 复杂度失控）核心缓解：宁可快速失败，不静默猜行为 |
| D3 | 复用 M2.5 Record/Replay | 不另起炉灶；GPU 事件与帧哈希直接进既有工具链 |
| D4 | `wrinkle_trace` 拆库 | 维持"gpu 不依赖 kernel"的依赖方向 |
| D5 | MME 解释器用模板静态分发 | 遵守"热路径零虚调用 / 零 std::function"红线 |
| D6 | 宏发射经正常方法路径回放 | 宏 Send 天然进轨迹 + 写寄存器；take 语义防重入递归 |
| D7 | RHI 不含引擎语义 | 契约可跨后端（软件 / Vulkan）与跨 ABI |
| D8 | 软件后端先行、Vulkan 后置 | 确定性优先；真实 GPU 后端需依赖决策（≤15 条红线） |

### 6.2 实现期缺陷与修复（回归网价值实证）

| 缺陷 | 发现手段 | 修复 |
|---|---|---|
| MOV32I 立即数按 20 位截断（实际 imm32 bits 20:51） | 参考事实核对（`GetImm32 = BitField<20,32>`） | 全宽抽取 + `0xDEADBEEF` 全域黄金用例钉死 |
| 两处 MME 手算编码错误（`MoveAndSend` 移位 0x40；分支字 OR 合并漏 0x1000） | **static_assert 编译期锚点** | 修正常量（`0x120940` / `0xFFFF5017`） |
| 宏发射回放对未清空队列重入 → 栈溢出（0xC00000FD） | 运行测试 | take 语义（取走后内层必为空，递归深度有界） |
| `branch_condition` 位提取误用 `raw & 0x10`（得 16 非 0/1） | 全链计数全错暴露 | 改 `(raw >> 4) & 1` |
| 软件后端残留"src 名义矩形须在源表面内"旧校验，与缩放语义冲突（假拒绝） | 缩放用例失败 | 移除名义窗口校验，逐采样点强校验 |
| ISA 模式串两处转录错误 | static_assert 编译期拦截 | 修正表项 |

---

## 7. 质量保证与验证证据

### 7.1 质量门禁

- **构建**：dev 预设（GCC 16.1 / C++26 / Ninja / MSYS2 UCRT64），
  `-Wall -Wextra -Wpedantic -Wconversion -Wshadow` 且**警告即错误**——当前 0 警告。
- **测试**：ctest 5/5（单元套件 + 4 项基准全在预算内）。
- **合规**：`scripts/scan-assets.py` 0 findings；`scripts/check-licenses.py docs/deps-license.csv`
  通过（0 失败 / 11 项记录内警告——均为计划中可选插件的既登记例外）。
- **一键门禁**：`scripts/dev-check.py`（Windows 下若遇 GBK 解码报错，手动跑上述
  等效命令）。

### 7.2 测试覆盖矩阵（单元套件）

| 套件 | 用例组 | 覆盖 |
|---|---|---|
| `test_gpu.cpp` | 16 | 命令字位域（含最大值往返）/ 四种提交模式的方法号序列 / 子通道路由与错误面 / Fermi 寄存器校验 / 合成首帧像素级（边界两侧）/ 双栈确定性与输入分叉 / Record-Replay 与篡改检测 / blit 语义校验（4 类偏离）/ 缩放（2× 下采样边界、2× 上采样、采样越界）/ BlockLinear（6 黄金偏移 + 非对齐往返 + `decode_block_size` 四拒绝 + 三布局 blit 集成）/ MME 黄金循环（步数 23 精确断言）/ ALU 进位链 / 7 类解释器错误面 / 宏全链（18 行轨迹 + 回放一致）/ 7 类引擎校验 |
| `test_shader_frontend.cpp` | 18 | 9 条指令黄金解码（含 MOV32I 全域立即数）/ 未知编码 / 表名对应与模式互斥性 / 解释器 7 组（标量程序、FMul+IAdd、imm 形态、Mov、EXIT 停止、无 EXIT 程序、**编码→译码→IR→执行全链**） |
| `test_loader.cpp` | 7 | 解析基础 / 密钥族 / 容差 / 错误（全有或全无）/ 文件加载 / 边界 / 目录扫描 |
| 既有套件 | — | memory / platform / scheduler / page_table / virtual_scheduler / cpu_fixture / kernel / cpu_backend_interface / trace（M2.5）——全部保持绿色 |

### 7.3 确定性验证协议

1. **帧哈希双跑**：两个独立进程跑同一冒烟，比对全部帧哈希与宏值——逐位一致；
2. **轨迹回放**：`TraceStore` 录制 → `TraceVerifier` 同输入重放——逐行一致；
3. **篡改定位**：改变任一输入（清屏色 / 缩放步长 / 宏参数）→ 哈希或轨迹行分叉被检出；
4. **回归锚点**：首帧哈希跨 M3.0 → M3.1 → M3.2 重构保持 `0x61D05E6725BD8325`
   逐位不变——重构不改行为的直接证据。

### 7.4 验收证据汇总（冒烟，`wrinkle_smoke.exe`）

```text
m3 first frame : hash=0x61D05E6725BD8325   # 清屏 + 1:1 blit（回归锚点）
m3 composite   : hash=0xCA2A401759DBAF25   # + 2× 上采样 + BlockLinear 交织源 blit
m3 macro value : 0x00000025                # 宏全链（上传→绑定→调用→6 次发射，0x20+6−1）
m3 triangle    : hash=0x44618CCE24926125   # 三角形光栅化帧（M3.3：视口变换 + 重心插值）
m3 indexed quad: hash=0x83B8F37DDC322325   # 索引 Strip 四边形帧（M3.4：U16 索引 + 图元装配）
m3 blended     : hash=0x83E03896B8BE9B25   # 混合帧（M3.5：红打底 + 绿 α=0x80 标准混合）
m3 depth       : hash=0xA4A997347FF28325   # 深度帧（M3.6：红 z=0.7 通过、绿 z=0.9 拒收）
m3 shader      : hash=0xBF1A78807BB46CE5   # 着色器帧（M3.7：FADD32I 平移程序，零资产路径收官）
m3 clear frame : hash=0xEBDAB59BF2A02325   # 纯清屏帧（与其余帧必不同）
```

---

## 8. 已知边界与诚实声明

| 模块 | v0 边界（均显式报错或文档化，不静默） |
|---|---|
| Fermi2D | 仅 SrcCopy / RGBA8 / 2D；源采样原点取整数部分（亚像素原点后续）；Point/Bilinear filter 寄存器不参与翻译；BlockLinear 仅 block_width=depth=0、bh≤5 |
| 软件后端 | 最近邻采样（无双线性）；清屏不动 pitch 填充字节 |
| 着色器 | 9 条指令子集；谓词位不消费；f32 语义按宿主 SSE（测试只用精确可表示值） |
| MME | 宏内存为平坦模型（无按起始指针分桶）；参数须在单个命令字内交付；奇数垫（参数续写）拒绝 |
| Maxwell3D | 骨架——寄存器数据表 + 宏机制；3D 管线语义（顶点/着色/光栅化）未开始 |
| Loader | 只做解析与结构扫描；NCA 解密 / 系统档案装载属后续里程碑 |
| 帧目标 | 必须 Pitch 布局（帧哈希按线性行口径）；BlockLinear 目标仅限 blit |

---

## 9. 后续路线

**M3 余量（按依赖顺序）**：

1. **3D 管线语义**：vertex attrib / blend 等寄存器族在 Maxwell3D 数据表上增量展开
   （骨架已就绪，含宏路径）；
2. **Shader IR → SPIR-V + Vulkan 后端**：先做依赖决策（≤15 条红线与许可筛查）；
3. **纹理引擎余量**：3D 纹理、更多格式、缓存与差分；
4. **homebrew / 2D 验收**：Exit Criteria 为 ≥15 款画面正确（需 NRO/Loader/VI 整链）；
5. **真实内容验证**：唯一需要真实资产的切片——前置为 OLED 改装完成并按
   m3-user-assets.md 自 dump。

**并行事项（不阻塞开发）**：硬件改装建议报废板练手或请专业安装者（用户当前
有设备无细间距经验）；R3 触发条件不变（纹理/3D 连续两个月无实质进展即缩减到
2D 子集，保住"能出图"底线）。

---

## 10. 附录

### A. 构建与操作手册（Windows / MSYS2 UCRT64，PowerShell）

```powershell
$env:PATH="C:\msys64\ucrt64\bin;$env:PATH"     # 每个新窗口；或写入系统 PATH
cd d:/wrinkle-switch

cmake --preset dev                              # 配置（亦可用 -S 免 cd）
cmake --build --preset dev                      # 构建（0 警告门禁）
ctest --preset dev                              # 全部测试（或 --test-dir build/dev）
./build/dev/wrinkle_smoke.exe                   # 冒烟（三帧哈希 + 宏值）
./build/dev/tests/wrinkle_tests.exe             # 仅单元套件
./build/dev/wrinkle_trace_diff.exe <a> <b>      # 轨迹差分（一致退出 0）
$env:WRINKLE_TRACE="trace.txt"; ./build/dev/wrinkle_smoke.exe   # 轨迹落盘
python scripts/scan-assets.py .                              # 资产合规扫描
python scripts/check-licenses.py docs/deps-license.csv     # 许可合规（依赖清单 CSV，0 失败 / 11 项记录内警告）
./build/dev/wrinkle_keys.exe <prod.keys> [固件目录]              # 资产自检（非敏感输出）
```

预设变体：`cxx23-fallback`（降级门禁）/ `asan` / `ubsan` / `tsan` /
`release-thinlto` / `windows-msvc`。

### B. 术语表

| 术语 | 含义 |
|---|---|
| 方法号（method） | 引擎寄存器空间的字偏移（字节偏移 ÷ 4） |
| 命令字 | 32 位 pushbuffer 指令（位域见 §4.1） |
| 宏垫（macro pad） | 方法 ≥ 0xE00 的宏调用入口，每垫占两个方法号 |
| GOB | BlockLinear 最小交织块：64 字节 × 8 行 |
| 断言式 | 未知/偏离即显式报错，绝不静默忽略或猜测 |
| 零资产 | 不依赖用户密钥 / 固件 / 真实主机内容的合成验证路径 |
| 帧哈希 | 帧目标显存的 FNV-1a 64 指纹（确定性输出的度量） |
| 回归锚点 | 跨重构保持不变的帧哈希（行为不变性的直接证据） |

### C. 相关文档索引

| 文档 | 内容 |
|---|---|
| `docs/project-plan.md` | 里程碑定义、架构表、Exit Criteria、风险登记 |
| `docs/progress-log.md` | 逐切片机器可读进度与验收日志 |
| `docs/m3-user-assets.md` | prod.keys / 固件准备全流程（自 dump、组织、校验） |
| `docs/feasibility.md` | 复用分层（L0–L3）、许可与合规红线 |
| `docs/yuzu-analysis.md` | 参考实现体量与结构分析（行为级参考依据） |

---

*本报告基于 2026-10-29 至 2026-11-01 期间的实现与验证证据编写；所有数字均取自
实际构建 / 测试 / 冒烟输出。后续切片完成后在 `progress-log.md` 追加记录，并同步
更新本报告的对应章节。*
