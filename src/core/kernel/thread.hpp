// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 内核线程对象与状态机（M2-B V0）。
//
// 状态语义（对齐 Horizon 的线程生命期，V0 裁剪掉 Suspended/内核态细分）：
//   Created ──→ Ready ──→ Running ──→ Terminated
//                 ↑          │  │
//                 └──────────┘  └──→ Waiting ──→ Ready（唤醒/超时）
//   Waiting ──→ Terminated（仅用于强制终止，V0 尚未使用）
//
// 优先级：数值越小优先级越高（Horizon 约定），同优先级按
// "最久未调度者优先"（last_run_seq 最小者）做确定性轮转。
#pragma once

#include <cstdint>

#include "core/cpu/registers.hpp"
#include "core/interface/ischeduler.hpp"  // VirtualTime
#include "core/interface/types.hpp"

namespace wrinkle {

enum class ThreadState : u8 {
    Created = 0,
    Ready,
    Running,
    Waiting,
    Terminated,
};

enum class WaitKind : u8 {
    None = 0,
    Sleep,  // 等到 wait_deadline（虚拟时钟）
    Event,  // 等待 KEvent；wait_deadline != 0 时带超时
};

struct KThread {
    u32 id{0};                     // 线程索引（= 在 Kernel 里的下标）
    u32 process{0};                // 归属进程下标（G1.1；句柄域按此解析）
    u32 priority{0x40};
    ThreadState state{ThreadState::Created};
    WaitKind wait_kind{WaitKind::None};
    u32 wait_handle{0};            // Event 等待时的事件句柄
    VirtualTime wait_deadline{0};  // 0 = 无限期
    u64 exit_code{0};
    u64 last_run_seq{0};           // 调度序号：每被调度一次 +1；越小越先被轮到
    VAddr entry{0};
    VAddr stack_top{0};            // 记录备用：解释器 V0 未实现 SP 寻址
    Regs saved{};                  // 上下文（含 pc）；唯一事实源，切片结束即回写
};

/// 状态机合法迁移表。非法迁移一律视为内核 bug（测试用）。
[[nodiscard]] constexpr bool valid_transition(ThreadState from, ThreadState to) noexcept {
    using S = ThreadState;
    switch (from) {
        case S::Created:
            return to == S::Ready;
        case S::Ready:
            return to == S::Running;
        case S::Running:
            return to == S::Ready || to == S::Waiting || to == S::Terminated;
        case S::Waiting:
            return to == S::Ready || to == S::Terminated;
        case S::Terminated:
            return false;
    }
    return false;
}

}  // namespace wrinkle
