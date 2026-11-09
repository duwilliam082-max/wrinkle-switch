// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/kernel/service_registry.hpp"

#include <string>

namespace wrinkle {

Status ServiceRegistry::register_service(std::string_view name, u64 command_table_id) noexcept {
    by_name_[std::string{name}] = command_table_id;
    return {};
}

bool ServiceRegistry::has_service(std::string_view name) const noexcept {
    return by_name_.find(std::string{name}) != by_name_.end();
}

void ServiceRegistry::register_handler(u64 id, ServiceHandler handler) noexcept {
    handlers_.add(id, handler);
}

void ServiceRegistry::register_ipc_handler(u64 id, IpcHandler handler) noexcept {
    ipc_handlers_.add(id, handler);
}

Status ServiceRegistry::dispatch(u64 id, Kernel& kernel) const noexcept {
    return handlers_.dispatch(id, kernel, id);
}

Status ServiceRegistry::dispatch_ipc(u64 id, Kernel& kernel, const IpcMessage& request,
                                    IpcMessage& reply) const noexcept {
    return ipc_handlers_.dispatch(id, kernel, request, reply);
}

Result<u64> ServiceRegistry::service_id(std::string_view name) const noexcept {
    const auto it = by_name_.find(std::string{name});
    if (it == by_name_.end()) {
        return std::unexpected(make_error(StatusCode::NotFound, "service registry: unknown name"));
    }
    return it->second;
}

}  // namespace wrinkle
