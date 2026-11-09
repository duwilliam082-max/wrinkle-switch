// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 调度与时间契约。
// 这是"确定性模式"的基石：运行时只能通过 IScheduler 推进时间，
// 禁止任何模块直接读取宿主时钟或依赖线程抢占顺序。
#pragma once

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle {

/// 虚拟时钟读数单位由具体实现定义（本项目统一用 cycle 计数）。
using VirtualTime = u64;

enum class RunMode : u8 {
    Performance = 0,   ///< 允许全部优化，时间可与宿主挂钩
    Deterministic = 1, ///< 固定步长 + 虚拟时钟，保证录制回放可重现
};

struct IScheduler {
    IScheduler() = default;
    IScheduler(const IScheduler&) = delete;
    IScheduler& operator=(const IScheduler&) = delete;
    virtual ~IScheduler() = default;

    [[nodiscard]] virtual RunMode mode() const noexcept = 0;

    /// 当前虚拟时间。Deterministic 模式下必须与宿主无关。
    [[nodiscard]] virtual VirtualTime now() const noexcept = 0;

    /// 推进固定步长（Deterministic 模式的唯一时间入口）。
    virtual Status advance(VirtualTime ticks) noexcept = 0;

    /// 注册未来某个虚拟时间点的回调；返回 handle 用于取消。
    virtual u64 schedule(VirtualTime when, void (*callback)(void* ctx), void* ctx) noexcept = 0;
    virtual Status cancel(u64 handle) noexcept = 0;
};

}  // namespace wrinkle
