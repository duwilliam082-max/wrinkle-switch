// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M2-B 切片三 · IPC 消息封送（V0）。
//
// 这是内核与 HLE 服务之间"消息"的最小可判定单元。真实 Horizon 用 TLS + CMIF
// 描述符做复杂封送；V0 用一段定长命令缓冲（command buffer）代替，足以证明
// "客户端封送 → 内核解封 → 服务分发 → 服务写回 → 内核回封"的完整闭环，
// 且全程确定性、可回放、可差分为黄金 fixture。
//
// 布局（客户机内存里一段 48 字节缓冲）：
//   offset  0 : u64 command_id   —— 服务内命令号
//   offset  8 : u64 args[4]      —— 入参 / 出参共用槽（双向封送的载荷）
//   offset 40 : u64 result        —— 服务写回的结果码，0 = 成功
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/interface/imemory.hpp"
#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle {

struct IpcMessage {
    u64 command_id{0};
    u64 args[4]{};
    u64 result{0};
};

inline constexpr std::size_t kIpcMessageWords = 6;  // command_id + 4 args + result
inline constexpr std::size_t kIpcMessageBytes = kIpcMessageWords * sizeof(u64);  // 48

/// 从客户机内存解封一条 IPC 消息（冷路径：仅在 SVC 陷入时调用一次）。
[[nodiscard]] inline Result<IpcMessage> read_ipc_message(IMemory& mem, VAddr at) noexcept {
    std::byte raw[kIpcMessageBytes]{};
    const auto status = mem.read(at, ByteSpan{raw, kIpcMessageBytes});
    if (!status.has_value()) {
        return std::unexpected(status.error());
    }
    IpcMessage msg{};
    std::memcpy(&msg, raw, sizeof(msg));
    return msg;
}

/// 把回复写回客户机内存（result + out 载荷写回 args 槽；command_id 原样回显）。
[[nodiscard]] inline Status write_ipc_reply(IMemory& mem, VAddr at,
                                            const IpcMessage& reply) noexcept {
    std::byte raw[kIpcMessageBytes]{};
    std::memcpy(raw, &reply, sizeof(reply));
    return mem.write(at, ConstByteSpan{raw, kIpcMessageBytes});
}

}  // namespace wrinkle
