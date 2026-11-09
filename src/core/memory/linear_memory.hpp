// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M1 的最小可用内存实现：单一线性映射 + 快路径。
//
// 它不是最终形态（最终形态是四级路径：inline fast → TLB → page walk → fastmem），
// 但它已经把**接口和快路径形态**定下来：
//   - try_resolve_fast 是 final 且内联友好的位移计算，无分支跳转表；
//   - map/unmap/invalidate_range 是唯一的"边界级"虚调用；
//   - 所有写操作都会触发 invalidate_range(Write)，为后续 SMC 检测留好钩子。
#pragma once

#include <cstring>
#include <vector>

#include "core/interface/imemory.hpp"

namespace wrinkle {

class LinearMapMemory final : public IMemory {
public:
    explicit LinearMapMemory(VAddr base, std::size_t size) : base_{base}, backing_(size) {}

    [[nodiscard]] std::byte* try_resolve_fast(VAddr vaddr) noexcept final {
        const auto offset = vaddr - base_;
        if (offset >= backing_.size()) [[unlikely]] {
            return nullptr;
        }
        return backing_.data() + offset;
    }

    [[nodiscard]] Status read(VAddr vaddr, ByteSpan dst) noexcept final {
        const auto* source = try_resolve_fast(vaddr);
        if (source == nullptr) [[unlikely]] {
            return std::unexpected(make_error(StatusCode::UnmappedAddress, "read: unmapped"));
        }
        std::memcpy(dst.data(), source, dst.size());
        return {};
    }

    [[nodiscard]] Status write(VAddr vaddr, ConstByteSpan src) noexcept final {
        auto* target = try_resolve_fast(vaddr);
        if (target == nullptr) [[unlikely]] {
            return std::unexpected(make_error(StatusCode::UnmappedAddress, "write: unmapped"));
        }
        std::memcpy(target, src.data(), src.size());
        // SMC 检测 / JIT 失效钩子统一走这里，避免日后到处打补丁
        invalidate_range(vaddr, vaddr + src.size(), InvalidationReason::Write);
        return {};
    }

    [[nodiscard]] Status map(VAddr vaddr, HostPtr host, std::size_t size, MemFlags flags,
                             MemoryType type) noexcept final {
        if (size == 0) [[unlikely]] {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "map: empty range"));
        }
        auto* target = try_resolve_fast(vaddr);
        if (target == nullptr) [[unlikely]] {
            return std::unexpected(make_error(StatusCode::UnmappedAddress, "map: out of window"));
        }
        if (host != nullptr) {
            std::memcpy(target, host, size);
        }
        last_flags_ = flags;
        type_ = type;
        return {};
    }

    [[nodiscard]] Status unmap(VAddr vaddr, std::size_t size) noexcept final {
        invalidate_range(vaddr, vaddr + size, InvalidationReason::Unmap);
        return {};
    }

    void invalidate_range(VAddr begin, VAddr end, InvalidationReason reason) noexcept final {
        ++invalidation_count_;
        last_reason_ = reason;
        last_range_begin_ = begin;
        last_range_end_ = end;
    }

    [[nodiscard]] MemoryType type_of(VAddr vaddr) const noexcept final {
        return try_resolve_fast_const(vaddr) == nullptr ? MemoryType::Unmapped : type_;
    }

    // ---- 测试与工具用观测点 ----
    [[nodiscard]] u64 invalidation_count() const noexcept { return invalidation_count_; }
    [[nodiscard]] InvalidationReason last_reason() const noexcept { return last_reason_; }

private:
    [[nodiscard]] const std::byte* try_resolve_fast_const(VAddr vaddr) const noexcept {
        const auto offset = vaddr - base_;
        if (offset >= backing_.size()) [[unlikely]] {
            return nullptr;
        }
        return backing_.data() + offset;
    }

    VAddr base_{};
    std::vector<std::byte> backing_;
    MemoryType type_{MemoryType::Normal};
    MemFlags last_flags_{MemFlags::Read | MemFlags::Write};
    InvalidationReason last_reason_{InvalidationReason::Write};
    VAddr last_range_begin_{};
    VAddr last_range_end_{};
    u64 invalidation_count_{0};
};

}  // namespace wrinkle
