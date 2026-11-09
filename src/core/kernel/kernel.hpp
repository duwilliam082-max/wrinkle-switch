// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 内核 V0（M2-B 切片一）：线程 + 事件 + SVC 分发 + 确定性调度循环。
//
// 设计约束（全部服务于"确定性优先"与"热路径零税"）：
//   1. 单核、宿主单线程：调度决策只依赖（优先级, last_run_seq, 创建序），
//      与宿主时钟、宿主线程抢占完全无关 → 同输入必然同执行轨迹，可回放。
//   2. 时间片 = 固定 kSliceTicks 条指令。时间片耗尽即抢占，抢占点确定。
//   3. 时间只来自 IScheduler（虚拟时钟）。所有线程阻塞时快进到最近的
//      定时唤醒点（无忙等）。
//   4. 上下文（Regs）以"每线程一份 saved + 切片结束即回写"为唯一事实源，
//      CPU 后端只是当前线程上下文的临时栖身地。
//   5. SVC 分发表驱动（DispatchTable，见 dispatch_table.hpp），core 不散落 if-else；
//      未来的 HLE 服务沿用同一套分发表机制（service_registry.hpp）。
//
// SVC ABI（自制 homebrew V0 约定）：SVC 号在 #imm16，参数 x0..x3，返回值 x0。
//   Exit(code=x0) / Sleep(ticks=x0) / Yield / Signal(event=x0) /
//   Wait(event=x0, timeout=x1；0=无限等待；唤醒后 x0: 0=信号, 1=超时) /
//   CallService(id=x0, args x1..x3；经 ServiceRegistry 分发) /
//   QueryMemory(addr=x0, out=x1 → x0=0；未映射 → state=Free + 全零，G1.2) /
//   ConnectToService(x0=服务名指针 → x0=会话句柄；失败 x0=0xFFFFFFFF) /
//   SendSyncRequest(x0=会话句柄, x1=消息缓冲指针 → x0=结果码；经 IPC 消息分发表)
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "core/interface/imemory.hpp"
#include "core/interface/ischeduler.hpp"
#include "core/interface/subsystems.hpp"
#include "core/kernel/dispatch_table.hpp"
#include "core/kernel/handle_table.hpp"
#include "core/kernel/kprocess.hpp"
#include "core/kernel/kevent.hpp"
#include "core/kernel/service_registry.hpp"
#include "core/kernel/thread.hpp"
#include "core/kernel/trace.hpp"

namespace wrinkle {

/// SVC 编号（V0）
namespace svc {
inline constexpr u16 Exit = 0x00;
inline constexpr u16 Sleep = 0x01;
inline constexpr u16 Yield = 0x02;
inline constexpr u16 Signal = 0x03;
inline constexpr u16 Wait = 0x04;
inline constexpr u16 CallService = 0x05;
inline constexpr u16 QueryMemory = 0x06;  // x0 = 查询地址, x1 = 输出缓冲 → x0 = 0
inline constexpr u16 ConnectToService = 0x0F;  // x0 = 服务名指针 → x0 = 会话句柄
inline constexpr u16 SendSyncRequest = 0x10;    // x0 = 会话句柄, x1 = 消息缓冲 → x0 = 结果码
}  // namespace svc

class Kernel final {
public:
    /// 每时间片的指令条数：确定性抢占粒度。调小 → 交错更细；调大 → 切换更少。
    static constexpr u64 kSliceTicks = 32;
    static constexpr std::size_t kNoThread = static_cast<std::size_t>(-1);

    explicit Kernel(ICpuBackend& cpu, IMemory& memory, IScheduler& clock) noexcept;

    Kernel(const Kernel&) = delete;
    Kernel& operator=(const Kernel&) = delete;

    /// 创建进程（地基线 G1.1）：返回进程下标（只增不减，下标稳定）。
    /// 构造时已存在默认进程 0（宿主进程——旧 API 的落点）。
    [[nodiscard]] Result<u32> create_process() noexcept;

    /// 创建线程并归属指定进程。入口 pc=entry，x0=arg；首次 run() 时进入就绪队列。
    /// 句柄 payload = 线程全局池下标（threads_ 只增不减，下标稳定）；
    /// 句柄在目标进程的私有句柄域内分配——跨进程不可见。
    [[nodiscard]] Result<u32> create_thread_in_process(u32 process, VAddr entry, u32 priority,
                                                       u64 arg = 0, VAddr stack_top = 0) noexcept;

    /// 在指定进程内创建自动复位事件（见 kevent.hpp 的语义说明）。
    [[nodiscard]] Result<u32> create_event_in_process(u32 process) noexcept;

    /// 创建线程（兼容层：默认进程 0 的便捷视图——宿主进程语义）。
    [[nodiscard]] Result<u32> create_thread(VAddr entry, u32 priority, u64 arg = 0,
                                             VAddr stack_top = 0) noexcept;

    /// 创建自动复位事件（兼容层：默认进程 0）。
    [[nodiscard]] Result<u32> create_event() noexcept;

    // ---- 内存区域（地基线 G1.2）----
    /// 登记进程区域（断言式：页对齐、size>0、与既有区域不重叠——相邻合法）。
    /// state/perms 取 region:: 命名空间的值（对齐真实 MemoryState/Permission）。
    [[nodiscard]] Status map_region(u32 process, VAddr base, u64 size, u32 state,
                                    u32 perms) noexcept;
    /// 注销区域（须精确 base 匹配，否则 InvalidArgument；查询随后回 Free）。
    [[nodiscard]] Status unmap_region(u32 process, VAddr base) noexcept;
    /// 域内查询：命中返回区域指针（进程容器只增 → 指针稳定），未命中 nullptr。
    [[nodiscard]] const KRegion* query_region(u32 process, VAddr addr) const noexcept;
    /// 观测：进程区域数。
    [[nodiscard]] std::size_t region_count(u32 process) const noexcept;

    /// 运行直到：全部线程终止，或本次预算耗尽（返回本次消耗的 ticks，
    /// 调用方用 all_terminated() 区分两种情况）。
    /// 线程 CPU 故障、未实现 SVC、非法句柄 → 整个运行失败并返回错误
    ///（V0 语义：快速失败，便于黄金测试捕捉回归）。
    /// 无限期互相等待（死锁）→ 返回 Internal 错误。
    [[nodiscard]] Result<u64> run(u64 max_total_ticks) noexcept;

    // ---- 观测点（测试与冒烟用） ----
    [[nodiscard]] bool all_terminated() const noexcept;
    [[nodiscard]] u64 switch_count() const noexcept { return switch_count_; }
    [[nodiscard]] VirtualTime now() const noexcept { return clock_.now(); }
    [[nodiscard]] std::size_t thread_count() const noexcept { return threads_.size(); }
    [[nodiscard]] std::size_t event_count() const noexcept { return events_.size(); }
    [[nodiscard]] const KThread& thread_at(std::size_t index) const noexcept {
        return threads_[index];
    }
    [[nodiscard]] u64 total_ticks() const noexcept { return total_ticks_; }

    // ---- 进程域观测（地基线 G1.1）----
    [[nodiscard]] std::size_t process_count() const noexcept { return processes_.size(); }
    [[nodiscard]] u32 thread_process(std::size_t index) const noexcept {
        return threads_[index].process;
    }
    [[nodiscard]] u32 current_process() const noexcept {
        return current_ == kNoThread ? 0u : threads_[current_].process;
    }

    /// 当前线程寄存器上下文（服务 handler 经此读写 IPC 载荷）。
    [[nodiscard]] Regs& regs() noexcept { return cpu_.regs(); }

    /// HLE 服务注册表（数据表注册 + 分发）。
    [[nodiscard]] ServiceRegistry& services() noexcept { return services_; }

    /// 可选轨迹接收端（M2.5 Record/Replay）。传 nullptr 关闭记录（默认）。
    /// 内核在 SVC / IPC / 上下文切换 / 线程生命周期等可观测点发射事件。
    /// 类型为 replay::IRecordReplaySink（与 subsystems 的 ITrace 无关）。
    void set_trace_sink(replay::IRecordReplaySink* sink) noexcept { trace_sink_ = sink; }

private:
    using SvcHandler = std::function<Status()>;

    /// 内核内置示例服务 id（证明"注册→查找→分发"闭环；真实 HLE 服务留待 M3/M4）。
    static constexpr u64 kExampleServiceId = 0x100;

    // SVC 处理器（操作 current_ 线程；通过 dispatch_svc 的表调用）
    Status svc_exit_() noexcept;
    Status svc_sleep_() noexcept;
    Status svc_yield_() noexcept;
    Status svc_signal_() noexcept;
    Status svc_wait_() noexcept;
    Status svc_call_service_() noexcept;
    Status svc_query_memory_() noexcept;
    Status svc_connect_to_service_() noexcept;
    Status svc_send_sync_request_() noexcept;
    [[nodiscard]] Status dispatch_svc(u16 number) noexcept;

    /// 从客户机内存读一个以 NUL 结尾的字符串（用于 ConnectToService 的服务名）。
    [[nodiscard]] Result<std::string> read_cstring_(VAddr at, std::size_t max_len) const noexcept;

    /// 向轨迹接收端发射一条事件（无 sink 时直接返回，零热路径税）。
    [[nodiscard]] Status emit_(const TraceEvent& event) noexcept;

    /// 当前线程所属进程（SVC 句柄查表的域；current 无效时回默认进程）。
    [[nodiscard]] KProcess& current_process_() noexcept;
    [[nodiscard]] const KProcess& current_process_() const noexcept;

    // 调度原语
    [[nodiscard]] std::size_t pick_next() const noexcept;  // 最高优先级 → 最久未跑
    void persist_current() noexcept;                       // cpu regs → 当前线程 saved
    [[nodiscard]] Status switch_to(std::size_t index) noexcept;  // 载入目标线程上下文
    void wake_due() noexcept;                              // 到期唤醒（Sleep/事件超时）
    bool fast_forward() noexcept;                          // 快进到最近的定时唤醒点
    void remove_event_waiter(u32 event_index, u32 thread_index) noexcept;

    ICpuBackend& cpu_;
    IMemory& memory_;  // IPC 消息封送需读/写客户机内存（接口层依赖，无具体实现耦合）
    IScheduler& clock_;
    ServiceRegistry services_;  // 服务注册表（构造时注册内置示例服务）

    std::vector<KThread> threads_;   // 线程全局池（调度器遍历；下标稳定）
    std::vector<KEvent> events_;     // 事件全局池（下标稳定）
    std::vector<KProcess> processes_;  // 进程域（构造时放默认进程 0）

    DispatchTable<u16, SvcHandler> svc_table_{};  // SVC 统一分发表（构造时填充）

    replay::IRecordReplaySink* trace_sink_{nullptr};  // M2.5 可选轨迹接收端（replay::IRecordReplaySink）

    std::size_t current_{kNoThread};
    u64 switch_count_{0};
    u64 seq_{0};           // 调度序号单调计数器（轮转公平性依据）
    u64 total_ticks_{0};   // 累计执行指令数（观测）
};

}  // namespace wrinkle
