// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// gpu::Memory —— M3 v0 的平坦 GPU 显存。
//
// 真实 GPU 的地址空间是稀疏页表映射，留待后续切片；v0 只需要
// "表面按地址落位 + 可整块哈希"来驱动合成路径与帧校验。
// 帧哈希（FNV-1a 64）是"确定性输出"的指纹：同输入必得同帧。
#pragma once

#include <vector>

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle::gpu {

class Memory {
public:
    static constexpr u64 kDefaultSize = 4ULL << 20;  // 4 MiB，合成 fixture 足够

    explicit Memory(u64 size = kDefaultSize);

    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;

    [[nodiscard]] u64 size() const noexcept { return static_cast<u64>(storage_.size()); }

    /// 校验 [addr, addr + bytes) 完整落在显存内。
    [[nodiscard]] Status check_range(u64 addr, u64 bytes) const noexcept;

    /// 从 addr 读出 out.size() 字节。
    [[nodiscard]] Status read(u64 addr, ByteSpan out) const noexcept;
    /// 把 in 写入 addr。
    [[nodiscard]] Status write(u64 addr, ConstByteSpan in) noexcept;
    /// 从 addr 起写入 count 个 u32（小端；清屏 / fixture 填充用）。
    [[nodiscard]] Status fill32(u64 addr, u64 count, u32 value) noexcept;

    /// 单 u32 读写（引擎与测试的便捷封装）。
    [[nodiscard]] Result<u32> read32(u64 addr) const noexcept;
    [[nodiscard]] Status write32(u64 addr, u32 value) noexcept;

    /// FNV-1a 64 哈希 [addr, addr + bytes)。帧输出的确定性指纹。
    [[nodiscard]] Result<u64> hash(u64 addr, u64 bytes) const noexcept;

private:
    std::vector<std::byte> storage_;
};

}  // namespace wrinkle::gpu
