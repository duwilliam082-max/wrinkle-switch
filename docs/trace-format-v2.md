# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0

# 轨迹格式 v1 → v2（P2-7 / P2-13，2026-11-28）

## 1. 为什么要切换

`TraceEvent::tick` 原注释自相矛盾：`trace.hpp:44` 写「事件发生时的虚拟时钟」，
`:64` 又写「Gpu 的 tick 取 GPU 自身事件序号（无内核时钟耦合）」；实现中
`gpu.cpp::emit_` 把 GPU 事件序号写进 `tick`。当同一个 sink 同时接收内核与
GPU/Frame 事件时，`tick=` 的数值跨两个时间域，无法区分。

## 2. v2 变更（一次切换，不做双格式兼容）

| 项 | v1 | v2 |
|---|---|---|
| `TraceEvent` 字段 | 仅 `tick`（内核/GPU 共用） | `tick` **仅内核虚拟时钟**；新增 `gpu_seq`（GPU 自身事件序号） |
| GPU 行 | `G <tick> sub=… m=… v=…` | `G seq=<gpu_seq> sub=… m=… v=…` |
| Frame 行 | `F <tick> frame=… hash=…` | `F seq=<gpu_seq> frame=… hash=…` |
| 内核行（S/I/W/T/P） | `S <tick> …` | **不变** |
| 文件头 | `# wrinkle-trace v1` | `# wrinkle-trace v2`（常量 `kTraceFormatHeader` 单一来源） |

## 3. 兼容策略与归档迁留

- **`load_trace_lines` 对版本头不匹配或缺失一律返回 `InvalidArgument`**，
  不再静默跳过注释后按行错位比对；`wrinkle_trace_diff` 透传该错误。
- **不做双格式读取**：v1 归档在使用 v2 的工具链上必须先转换或重新录制。
  转换口径：把 `G`/`F` 行首个数值字段从位置参数改名为 `seq=<值>`，
  文件头改为 `# wrinkle-trace v2`；内核行原样保留。
- 归档迁留责任：已归档的 v1 轨迹保留原文件与本文档，不就地覆盖；
  需要跨版本比对时先按上述口径转换到临时副本。

## 4. 验证

`tests/unit/test_trace.cpp::test_trace_format_v2` 断言：Gpu/Frame 行以
`seq=` 开头且不含 `tick=`；内核行仍用 `tick`；v2 头 save→load 往返无损；
v1 头与无头文件均返回 `InvalidArgument`。四预设与 opt-in 设备测试全绿，
九项锚点逐位不变（轨迹格式变更不影响帧哈希）。
