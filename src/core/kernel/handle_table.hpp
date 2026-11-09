// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 通用句柄表（M2-B V0）。
//
// 句柄 = (generation << 12) | index：
//   - index 12 位：最多 4096 个槽；
//   - generation 4 位：0 起步，槽位每次 close→create 复用后 +1；
//     复用 16 次后拒绝再分配（防 ABA 退化为"老句柄命中新对象"）。
//
// 设计约束：
//   - payload 是 u32（存放对象在宿主容器里的下标），不含指针 →
//     对象容器重排/搬迁不会产生悬垂；
//   - 首代句柄数值小（0..4095），可直接嵌入 movz imm16，
//     方便自制 homebrew 在机器码里引用（冒烟/fixture 依赖这一点）；
//   - 全部 O(槽位) 分配走线性扫描 —— 冷路径，热路径（调度）只做 get()。
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "core/interface/result.hpp"

namespace wrinkle {

class HandleTable final {
public:
    static constexpr u32 kInvalid = 0xFFFF'FFFFu;
    static constexpr std::size_t kCapacity = 4096;
    static constexpr u32 kMaxGeneration = 0xFu;

    /// 分配一个句柄，绑定 payload（对象下标）。表满或槽位代数耗尽时失败。
    [[nodiscard]] Result<u32> create(u32 payload) noexcept {
        for (u32 index = 0; index < kCapacity; ++index) {
            Slot& slot = slots_[index];
            if (slot.live) {
                continue;
            }
            if (slot.generation >= kMaxGeneration) {
                // 该槽已复用 16 次：拒绝分配，避免句柄回绕撞旧值
                return std::unexpected(
                    make_error(StatusCode::OutOfResources, "handle table: generation exhausted"));
            }
            slot.live = true;
            slot.payload = payload;
            const u32 handle = (slot.generation << 12) | index;
            return handle;
        }
        return std::unexpected(make_error(StatusCode::OutOfResources, "handle table: full"));
    }

    /// 校验代数与下标并返回 payload；无效/已关闭句柄返回 nullopt。
    [[nodiscard]] std::optional<u32> get(u32 handle) const noexcept {
        const u32 index = handle & 0x0FFFu;
        const u32 generation = (handle >> 12) & 0xFu;
        const Slot& slot = slots_[index];
        if (!slot.live || slot.generation != generation) {
            return std::nullopt;
        }
        return slot.payload;
    }

    /// 关闭句柄（槽位代数 +1，下次 create 复用）。重复关闭是幂等的。
    [[nodiscard]] Status close(u32 handle) noexcept {
        const u32 index = handle & 0x0FFFu;
        const u32 generation = (handle >> 12) & 0xFu;
        Slot& slot = slots_[index];
        if (!slot.live || slot.generation != generation) {
            return {};  // 幂等：关一个不存在的句柄不算错误
        }
        slot.live = false;
        slot.payload = 0;
        ++slot.generation;
        return {};
    }

    [[nodiscard]] std::size_t live_count() const noexcept {
        std::size_t count = 0;
        for (const auto& slot : slots_) {
            if (slot.live) {
                ++count;
            }
        }
        return count;
    }

private:
    struct Slot {
        bool live{false};
        u32 generation{0};
        u32 payload{0};
    };

    std::array<Slot, kCapacity> slots_{};
};

}  // namespace wrinkle
