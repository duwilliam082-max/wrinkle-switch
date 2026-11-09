// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// HLE 服务注册表（M2-B 切片二）：服务以"数据表"形式注册，core 内不散落 if-else。
// 注册表持有 name→id 目录（满足 IServiceRegistry）与 id→handler 分发表
//（DispatchTable）。handler 是自由函数，通过 Kernel::regs() 读写当前线程寄存器。
#pragma once

#include <string>
#include <string_view>
#include <unordered_map>

#include "core/interface/result.hpp"
#include "core/interface/subsystems.hpp"
#include "core/kernel/dispatch_table.hpp"
#include "core/kernel/ipc_message.hpp"

namespace wrinkle {

class Kernel;  // 前置声明：handler 通过它访问内核（虚拟时钟 / 当前线程上下文）

/// 服务处理器：经 Kernel 读写当前线程寄存器（x0..x3 作为 IPC 载荷 V0）。
/// 用于切片二的 CallService（寄存器参数）快捷路径。
using ServiceHandler = Status (*)(Kernel& kernel, u64 id);

/// IPC 处理器：从封送后的请求消息读入，写入回复消息（V0 消息缓冲封送路径）。
using IpcHandler = Status (*)(Kernel& kernel, const IpcMessage& request, IpcMessage& reply);

class ServiceRegistry final : public IServiceRegistry {
public:
    /// name→id 目录（IServiceRegistry 契约）。
    [[nodiscard]] Status register_service(std::string_view name,
                                          u64 command_table_id) noexcept final;
    [[nodiscard]] bool has_service(std::string_view name) const noexcept final;

    /// 注册寄存器参数处理器（CallService 路径）。同一 id 重复注册覆盖。
    void register_handler(u64 id, ServiceHandler handler) noexcept;

    /// 注册 IPC 消息处理器（SendSyncRequest 路径）。同一 id 重复注册覆盖。
    void register_ipc_handler(u64 id, IpcHandler handler) noexcept;

    /// 经分发表分发到服务（寄存器参数路径）；未注册返回 NotImplemented。
    [[nodiscard]] Status dispatch(u64 id, Kernel& kernel) const noexcept;

    /// 经分发表分发到服务（IPC 消息路径）；未注册返回 NotImplemented。
    [[nodiscard]] Status dispatch_ipc(u64 id, Kernel& kernel, const IpcMessage& request,
                                     IpcMessage& reply) const noexcept;

    [[nodiscard]] bool has_handler(u64 id) const noexcept { return handlers_.contains(id); }
    [[nodiscard]] bool has_ipc_handler(u64 id) const noexcept {
        return ipc_handlers_.contains(id);
    }

    /// 由服务名解析其注册 id；未注册返回 NotImplemented。
    [[nodiscard]] Result<u64> service_id(std::string_view name) const noexcept;

private:
    DispatchTable<u64, ServiceHandler> handlers_{};
    DispatchTable<u64, IpcHandler> ipc_handlers_{};
    std::unordered_map<std::string, u64> by_name_{};
};

}  // namespace wrinkle
