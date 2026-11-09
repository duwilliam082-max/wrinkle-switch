// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// KProcess —— 进程域（地基强化线 G1.1）。
//
// v0 语义（断言式、文档化）：
//   * 进程 = 私有句柄域（线程 / 事件 / 会话各一张表）+ 归属线程列表；
//   * 句柄不跨进程：SVC 的句柄查表一律在"当前线程所属进程"的域内进行，
//     跨域句柄值查不到 → InvalidArgument（可被黄金用例钉死的隔离语义）；
//   * 调度全局：所有进程的线程进同一确定性调度池（对齐真实内核形态）；
//   * v0 边界：地址空间仍共享单一 IMemory（隔离到 G1.2 内存区域服务后演进）；
//     旧 API（create_thread/create_event）= 默认进程 0 的便捷视图（宿主进程语义，
//     兼容层——既有调用方与黄金锚点零扰动）。
#pragma once

#include <cstdint>
#include <vector>

#include "core/kernel/handle_table.hpp"
#include "core/kernel/kregion.hpp"

namespace wrinkle {

/// 会话：ConnectToService 后壳层持有句柄，句柄经进程域的会话表映射到本结构。
struct KSession {
    u64 service_id{0};
};

/// 进程域（对象本体；Kernel 持有容器）。
struct KProcess {
    u32 id{0};
    std::vector<u32> threads;       // 归属线程下标（全局池，观测/枚举用）
    HandleTable thread_handles;     // 句柄域：线程（payload = 全局池下标）
    HandleTable event_handles;      // 句柄域：事件（payload = 全局池下标）
    std::vector<KSession> sessions; // 会话池（进程私有；连接即创建，无调度面）
    HandleTable session_handles;    // 句柄域：会话（payload = sessions 下标）
    std::vector<KRegion> regions;   // 内存区域记录（G1.2；宿主登记、SVC 域内查询）
};

}  // namespace wrinkle
