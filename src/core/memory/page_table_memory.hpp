// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M1 内存子系统实现：四级访问路径。
//   1. inline fast     —— 地址算术 + 单项 TLB（常态 ≥ 95% 命中）
//   2. 单项 TLB         —— 上一个访问的页，命中即零查表
//   3. 页表 walk        —— std::unordered_map<页号, Page>，跨页/TLB 未命中走这里
//   4. fastmem（可选）  —— 把一段连续客户机地址直通到一段连续宿主内存，
//                          跳过页表与 TLB，仅高性模式开启（unsafe）
//
// 写操作统一触发 invalidate_range(Write)，为后续 SMC 检测 / JIT 失效 / GPU 脏页
// 留好钩子。fastmem 开关与“确定性模式”互斥：record/replay 模式必须关闭 fastmem。
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#include "core/interface/imemory.hpp"

namespace wrinkle {

class PageTableMemory final : public IMemory {
public:
    static constexpr std::size_t kPageShift = 12;
    static constexpr std::size_t kPageSize = static_cast<std::size_t>(1) << kPageShift;
    static constexpr VAddr kPageMask = kPageSize - 1;

    PageTableMemory() = default;

    PageTableMemory(const PageTableMemory&) = delete;
    PageTableMemory& operator=(const PageTableMemory&) = delete;

    // ---- 可选的 fastmem 窗口：开启后 try_resolve_fast 优先走零查表路径 ----
    void enable_fastmem(VAddr base, HostPtr host, std::size_t size) noexcept {
        fastmem_base_ = base;
        fastmem_host_ = host;
        fastmem_size_ = size;
        fastmem_enabled_ = true;
        invalidate_tlb();
    }
    void disable_fastmem() noexcept {
        fastmem_enabled_ = false;
        invalidate_tlb();
    }
    [[nodiscard]] bool fastmem_enabled() const noexcept { return fastmem_enabled_; }

    // ---- IMemory ----
    [[nodiscard]] std::byte* try_resolve_fast(VAddr vaddr) noexcept final {
        if (fastmem_enabled_) {
            const auto offset = vaddr - fastmem_base_;
            if (offset < fastmem_size_) {
                return fastmem_host_ + offset;
            }
        }

        const auto page = vaddr >> kPageShift;

        // 单项 TLB 命中：地址算术 + 一次比较，零查表
        if (page == tlb_page_ && tlb_host_ != nullptr) {
            return tlb_host_ + (vaddr & kPageMask);
        }

        // 页表 walk
        const auto it = pages_.find(page);
        if (it == pages_.end()) {
            invalidate_tlb();
            return nullptr;
        }
        tlb_page_ = page;
        tlb_host_ = it->second.host;
        return tlb_host_ + (vaddr & kPageMask);
    }

    [[nodiscard]] Status read(VAddr vaddr, ByteSpan dst) noexcept final {
        std::size_t remaining = dst.size();
        std::size_t done = 0;
        while (remaining > 0) {
            auto* src = try_resolve_fast(vaddr);
            if (src == nullptr) {
                return std::unexpected(make_error(StatusCode::UnmappedAddress, "read: unmapped"));
            }
            const auto in_page = kPageSize - (vaddr & kPageMask);
            const auto chunk = remaining < in_page ? remaining : in_page;
            std::memcpy(dst.data() + done, src, chunk);
            vaddr += chunk;
            done += chunk;
            remaining -= chunk;
        }
        return {};
    }

    [[nodiscard]] Status write(VAddr vaddr, ConstByteSpan src) noexcept final {
        std::size_t remaining = src.size();
        std::size_t done = 0;
        while (remaining > 0) {
            auto* dst = try_resolve_fast(vaddr);
            if (dst == nullptr) {
                return std::unexpected(make_error(StatusCode::UnmappedAddress, "write: unmapped"));
            }
            const auto in_page = kPageSize - (vaddr & kPageMask);
            const auto chunk = remaining < in_page ? remaining : in_page;
            std::memcpy(dst, src.data() + done, chunk);
            // 写命中触发精确失效（SMC 检测 / JIT 失效钩子统一入口）
            invalidate_range(vaddr, vaddr + chunk, InvalidationReason::Write);
            vaddr += chunk;
            done += chunk;
            remaining -= chunk;
        }
        return {};
    }

    [[nodiscard]] Status map(VAddr vaddr, HostPtr host, std::size_t size, MemFlags flags,
                             MemoryType type) noexcept final {
        if (size == 0) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "map: empty range"));
        }
        if (host == nullptr) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "map: null host"));
        }
        const auto first_page = vaddr >> kPageShift;
        const auto last_page = (vaddr + size - 1) >> kPageShift;
        for (auto page = first_page; page <= last_page; ++page) {
            // 该页的宿主基址 = host + (page_vaddr - vaddr)；首页可能为负偏移（指针后退），
            // 这是正确的：客户机 vaddr 在页内偏移 (vaddr & mask)，宿主同样偏移。
            const auto page_vaddr = page << kPageShift;
            const auto host_offset = static_cast<std::ptrdiff_t>(page_vaddr - vaddr);
            pages_[page] = Page{host + host_offset, flags, type};
        }
        invalidate_tlb();
        return {};
    }

    [[nodiscard]] Status unmap(VAddr vaddr, std::size_t size) noexcept final {
        if (size == 0) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "unmap: empty range"));
        }
        const auto first_page = vaddr >> kPageShift;
        const auto last_page = (vaddr + size - 1) >> kPageShift;
        for (auto page = first_page; page <= last_page; ++page) {
            pages_.erase(page);
        }
        invalidate_range(vaddr, vaddr + size, InvalidationReason::Unmap);
        return {};
    }

    void invalidate_range(VAddr begin, VAddr end, InvalidationReason reason) noexcept final {
        ++invalidation_count_;
        last_reason_ = reason;
        last_range_begin_ = begin;
        last_range_end_ = end;
        // M1 简化：失效即清 TLB；后续可改为按页精确失效
        invalidate_tlb();
    }

    [[nodiscard]] MemoryType type_of(VAddr vaddr) const noexcept final {
        const auto page = vaddr >> kPageShift;
        const auto it = pages_.find(page);
        return it == pages_.end() ? MemoryType::Unmapped : it->second.type;
    }

    // ---- 观测点（测试与调试用）----
    [[nodiscard]] u64 invalidation_count() const noexcept { return invalidation_count_; }
    [[nodiscard]] InvalidationReason last_reason() const noexcept { return last_reason_; }
    [[nodiscard]] std::size_t mapped_pages() const noexcept { return pages_.size(); }

private:
    struct Page {
        std::byte* host{nullptr};
        MemFlags flags{MemFlags::Read | MemFlags::Write};
        MemoryType type{MemoryType::Normal};
    };

    void invalidate_tlb() noexcept {
        tlb_page_ = ~0ULL;
        tlb_host_ = nullptr;
    }

    std::unordered_map<u64, Page> pages_;

    bool fastmem_enabled_{false};
    VAddr fastmem_base_{};
    HostPtr fastmem_host_{nullptr};
    std::size_t fastmem_size_{0};

    u64 tlb_page_{~0ULL};
    std::byte* tlb_host_{nullptr};

    u64 invalidation_count_{0};
    InvalidationReason last_reason_{InvalidationReason::Write};
    VAddr last_range_begin_{};
    VAddr last_range_end_{};
};

}  // namespace wrinkle
