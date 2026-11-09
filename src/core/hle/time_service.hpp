// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M2-B 切片三 · 真实 HLE 服务骨架（time）。
//
// 这是第一个"活在 kernel 之外的" HLE 服务实现，用来证明：内核只持有
// ServiceRegistry 数据表，不持有任何具体服务的业务逻辑（project-plan.md
// 模块边界约束）。服务以数据表方式注册：name→id 目录 + ipc handler 分发表，
// 与 CallService 的寄存器参数路径共用同一套 DispatchTable 机制。
//
// time 服务提供：GetCurrentTime / GetCurrentTick（返回内核虚拟时钟）以及
// 一个 Echo 演示命令（回显 args[0]），后者用于确定性地验证 IPC 双向封送。
#pragma once

#include <cstdint>

#include "core/interface/result.hpp"
#include "core/kernel/ipc_message.hpp"

namespace wrinkle {

class Kernel;          // 前置声明：handler 经其访问内核虚拟时钟
class ServiceRegistry;  // 前置声明：注册用

namespace hle {

inline constexpr char kTimeServiceName[] = "time";
inline constexpr u64 kTimeServiceId = 0x300;

inline constexpr u64 kCmdGetCurrentTime = 0x1;  // reply.args[0] = kernel.now()
inline constexpr u64 kCmdGetCurrentTick = 0x2;  // reply.args[0] = kernel.now()
inline constexpr u64 kCmdEcho = 0x100;  // 骨架演示：reply.args[0] = req.args[0]

/// IPC handler：从请求消息读取命令与入参，写回回复消息。
[[nodiscard]] Status time_ipc_handler(Kernel& kernel, const IpcMessage& request,
                                     IpcMessage& reply) noexcept;

/// 数据表注册：name→id 目录 + ipc handler 分发表。由消费方（smoke / 测试）调用。
void register_time_service(ServiceRegistry& registry) noexcept;

}  // namespace hle
}  // namespace wrinkle
