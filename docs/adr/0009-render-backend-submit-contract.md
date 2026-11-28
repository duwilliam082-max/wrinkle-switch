# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0

# ADR 0009：`IRenderBackend::submit` 的同步消费契约

| 项 | 内容 |
|---|---|
| 状态 | 已接受（2026-11-17，随 P2-8 落地） |
| 背景 | 遗留问题清单 P2-8：`subsystems.hpp` 的 `submit(RenderPassView)` 无生命周期注释，而 `gpu.cpp` 传入跨帧复用的 `pass_buffer_.data()` |
| 决策 | 契约钉死为「commands 存储仅在本次调用期间有效；实现必须同步消费完毕」 |
| 关联 | remediation-plan §4 P2-8；M-A2（异步提交）实施时的强制前置 |

## 1. 背景

`Gpu` 组帧时把命令写进成员缓冲 `pass_buffer_`，随后以 `RenderPassView{..., pass_buffer_.data()}` 调用后端 `submit`。该缓冲**跨帧复用**（下一帧直接覆写）。接口层此前没有任何生命周期说明——两个现有后端（软件/Vulkan v0）都是同步执行，恰好安全；但这是**实现巧合而非契约**。M-A2 若引入异步提交/多队列，一个「把 `pass.commands` 存起来延迟读取」的后端会在下一帧读到被覆写的命令（悬垂读取，静默数据损坏）。

复现路径（假想实现）：保存 `pass.commands` → 返回 ok → 下一帧 `Gpu` 覆写 `pass_buffer_` → 后端读取旧指针 → 译码出新帧的命令。

## 2. 决策

**契约**（已写入 `IRenderBackend::submit` 的文档注释）：

- `pass.commands` 指向的存储**仅在本次调用期间有效**；
- 实现必须**同步消费完毕**，不得保存指针或延迟读取；
- 异步后端必须在返回前**立即拷贝**所需内容（命令字、数量等），之后才允许异
  步使用拷贝件。

## 3. 后果与强制力

- **正例**：软件后端（同步逐命令执行）与 Vulkan v0（`copy_and_writeback_` 等同步完成 GPU 提交与读回后才返回）天然合规；本 ADR 不要求它们改动。
- **反例防线**：注释不具编译期强制力——M-A2 引入异步路径时，**代码评审必须显
  式核对**「返回前拷贝」这一条；`RenderPassView` 保持 `const` 语义（视图不拥有）。
- 显式排除：本 ADR 不改变 `present` / 观测接口的语义；`pass.command_count` 为
  0 的空 pass 合法（两个现有实现均无操作）。
