// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 内存子系统契约。
// 设计约束（对应 docs/project-plan.md §2.3 的"热路径零税"规则）：
//   - try_resolve_fast 必须 inline 且 noexcept，常态 ≥ 95% 命中；
//   - 虚调用只允许出现在"跨模块边界级别"（如 map / invalidate_range），
//     绝不在每 load/store 级发生：热路径应使用 final 实现的内联函数，避免第二层间接。
#pragma once

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle {

enum class MemoryType : u8 {
    Unmapped = 0,
    Normal,     ///< 普通 DRAM（可缓存）
    Device,     ///< MMIO / GPU 显存视图
    Code,       ///< 可执行页（JIT 需要知道何时失效）
    Io,         ///< 强序 IO
};

enum class MemFlags : u32 {
    None = 0,
    Read = 1u << 0,
    Write = 1u << 1,
    Execute = 1u << 2,
    Uncached = 1u << 3,
};

constexpr MemFlags operator|(MemFlags a, MemFlags b) noexcept {
    return static_cast<MemFlags>(static_cast<u32>(a) | static_cast<u32>(b));
}

constexpr bool has_flag(MemFlags value, MemFlags flag) noexcept {
    return (static_cast<u32>(value) & static_cast<u32>(flag)) != 0;
}

enum class InvalidationReason : u8 {
    Write,          ///< 普通写命中（用于 SMC 检测）
    Unmap,
    Reprotect,
    ExternalFlush,  ///< 宿主侧显式 flush
};

/// 内存子系统对外契约。
struct IMemory {
    IMemory() = default;
    IMemory(const IMemory&) = delete;
    IMemory& operator=(const IMemory&) = delete;
    virtual ~IMemory() = default;

    /// 快路径：把客户机虚地址直接换算成宿主指针，失败返回 nullptr。
    /// 实现必须是 inline-able 的最终实现（由具体内存类提供 final override）。
    [[nodiscard]] virtual std::byte* try_resolve_fast(VAddr vaddr) noexcept = 0;

    /// 慢路径：完整读，跨页也能正确处理。
    [[nodiscard]] virtual Status read(VAddr vaddr, ByteSpan dst) noexcept = 0;

    /// 慢路径：完整写，会触发 InvalidationReason::Write。
    [[nodiscard]] virtual Status write(VAddr vaddr, ConstByteSpan src) noexcept = 0;

    [[nodiscard]] virtual Status map(VAddr vaddr, HostPtr host, std::size_t size,
                                     MemFlags flags, MemoryType type) noexcept = 0;

    [[nodiscard]] virtual Status unmap(VAddr vaddr, std::size_t size) noexcept = 0;

    /// 精确失效：JIT / DMA / GPU dirty tracking 依赖它，禁止用全局 flush 代替。
    virtual void invalidate_range(VAddr begin, VAddr end, InvalidationReason reason) noexcept = 0;

    [[nodiscard]] virtual MemoryType type_of(VAddr vaddr) const noexcept = 0;
};

}  // namespace wrinkle
