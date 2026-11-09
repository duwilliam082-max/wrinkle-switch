// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M1 虚拟时钟与调度器：确定性模式（Deterministic）的基石。
//   - 时间只能通过 advance() 推进，禁止任何模块直接读宿主时钟；
//   - 调度项用最小堆维护，advance 时按虚拟时间顺序触发到期回调；
//   - 取消采用懒删除（标记），pop 时跳过，避免破坏堆结构。
//
// Performance 与 Deterministic 共用同一实现：Performance 模式允许上层开启
// unsafe 优化（fastmem 等），但时钟语义不变。这一致性使得回放框架可以在
// 两种模式下共用同一套调度逻辑。
#pragma once

#include <algorithm>
#include <cstddef>
#include <unordered_set>
#include <vector>

#include "core/interface/ischeduler.hpp"

namespace wrinkle {

class VirtualScheduler final : public IScheduler {
public:
    explicit VirtualScheduler(RunMode mode) : mode_(mode) {}

    VirtualScheduler(const VirtualScheduler&) = delete;
    VirtualScheduler& operator=(const VirtualScheduler&) = delete;

    [[nodiscard]] RunMode mode() const noexcept final { return mode_; }
    [[nodiscard]] VirtualTime now() const noexcept final { return now_; }

    Status advance(VirtualTime ticks) noexcept final {
        if (ticks > 0) {
            now_ += ticks;
        }
        // 触发所有“已到期”的回调；保持堆序
        while (!heap_.empty()) {
            if (heap_.front().when > now_) {
                break;
            }
            std::pop_heap(heap_.begin(), heap_.end(), item_greater);
            Item item = heap_.back();
            heap_.pop_back();
            // 懒删除：取消的项在 pop 时跳过并清出
            if (cancelled_.erase(item.id) > 0) {
                continue;
            }
            ++fired_count_;
            item.callback(item.context);
        }
        return {};
    }

    u64 schedule(VirtualTime when, void (*callback)(void*), void* context) noexcept final {
        // when 解释为绝对虚拟时间；落在过去或当下则立即排到 now（下个 advance 触发）
        const auto target = when <= now_ ? now_ : when;
        heap_.push_back(Item{target, callback, context, next_id_});
        std::push_heap(heap_.begin(), heap_.end(), item_greater);
        return next_id_++;
    }

    Status cancel(u64 handle) noexcept final {
        // 若该项尚未触发，则记录取消；否则无操作
        cancelled_.insert(handle);
        return {};
    }

    // ---- 观测点 ----
    [[nodiscard]] std::size_t pending_count() const noexcept { return heap_.size(); }
    [[nodiscard]] u64 fired_count() const noexcept { return fired_count_; }

private:
    struct Item {
        VirtualTime when{};
        void (*callback)(void*){nullptr};
        void* context{nullptr};
        u64 id{0};
    };

    static bool item_greater(const Item& a, const Item& b) noexcept { return a.when > b.when; }

    RunMode mode_;
    VirtualTime now_{0};
    u64 next_id_{1};
    u64 fired_count_{0};
    std::vector<Item> heap_;
    std::unordered_set<u64> cancelled_;
};

}  // namespace wrinkle
