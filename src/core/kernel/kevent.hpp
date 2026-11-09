// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 事件对象（M2-B V0）：自动复位的二值信号量。
//
// 语义（与 Horizon KEventType::AutoReset 对齐的最小子集）：
//   - signal()：若有等待者，按 FIFO 唤醒全部并清空队列，事件保持未置位；
//               若无等待者，置位并保持，直到下一个 wait() 消费它。
//   - wait()：  若已置位，立即消费（清零）并成功返回；
//               否则线程进入等待队列（可选超时）。
//   - 唤醒返回值约定写在被唤醒线程的 x0：0 = 被信号唤醒，1 = 超时。
//
// waiters 存线程在 Kernel::threads_ 里的下标（容器只增不减，下标稳定）。
#pragma once

#include <cstdint>
#include <vector>

namespace wrinkle {

struct KEvent {
    bool signaled{false};
    std::vector<u32> waiters;  // 线程下标，FIFO
};

}  // namespace wrinkle
