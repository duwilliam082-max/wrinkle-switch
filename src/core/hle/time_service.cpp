// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/hle/time_service.hpp"

#include "core/kernel/kernel.hpp"

namespace wrinkle::hle {

Status time_ipc_handler(Kernel& kernel, const IpcMessage& request, IpcMessage& reply) noexcept {
    switch (request.command_id) {
        case kCmdGetCurrentTime:
        case kCmdGetCurrentTick:
            reply.args[0] = kernel.now();  // 经内核接口读取虚拟时钟（无具体实现耦合）
            reply.result = 0;
            return {};
        case kCmdEcho:
            reply.args[0] = request.args[0];  // 回显：用于确定性验证双向封送
            reply.result = 0;
            return {};
        default:
            reply.args[0] = 0;
            reply.result = 0xCAFE'0000u;  // 未知命令
            return {};
    }
}

void register_time_service(ServiceRegistry& registry) noexcept {
    (void)registry.register_service(kTimeServiceName, kTimeServiceId);
    registry.register_ipc_handler(kTimeServiceId, &time_ipc_handler);
}

}  // namespace wrinkle::hle
