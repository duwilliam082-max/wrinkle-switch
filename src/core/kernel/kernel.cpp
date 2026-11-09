// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/kernel/kernel.hpp"

#include <span>
#include <string>

#include "core/kernel/ipc_message.hpp"
#include "core/kernel/trace.hpp"

namespace wrinkle {

namespace {
// 内置示例服务（echo：x0 = x1 + x2），证明"注册→查找→分发"闭环。
// 真实 HLE 服务（fs/hid/sm）留待 M3/M4，以同样的数据表方式注册。
Status example_service_handler(Kernel& k, u64 /*id*/) {
    k.regs().x[0] = k.regs().x[1] + k.regs().x[2];
    return {};
}
}  // namespace

Kernel::Kernel(ICpuBackend& cpu, IMemory& memory, IScheduler& clock) noexcept
    : cpu_(cpu), memory_(memory), clock_(clock) {
    // SVC 统一分发表：新增 SVC 只加一行，不改分发逻辑（core 禁止散落 if-else）。
    svc_table_.add(svc::Exit, [this] { return svc_exit_(); });
    svc_table_.add(svc::Sleep, [this] { return svc_sleep_(); });
    svc_table_.add(svc::Yield, [this] { return svc_yield_(); });
    svc_table_.add(svc::Signal, [this] { return svc_signal_(); });
    svc_table_.add(svc::Wait, [this] { return svc_wait_(); });
    svc_table_.add(svc::CallService, [this] { return svc_call_service_(); });
    svc_table_.add(svc::QueryMemory, [this] { return svc_query_memory_(); });
    svc_table_.add(svc::ConnectToService, [this] { return svc_connect_to_service_(); });
    svc_table_.add(svc::SendSyncRequest, [this] { return svc_send_sync_request_(); });

    // 默认进程 0（宿主进程）：旧 API（create_thread/create_event）的落点，
    // 兼容层——既有调用方与黄金锚点零扰动（G1.1）。
    processes_.push_back(KProcess{});

    (void)services_.register_service("example", kExampleServiceId);
    services_.register_handler(kExampleServiceId, &example_service_handler);
}

Result<u32> Kernel::create_process() noexcept {
    const auto index = static_cast<u32>(processes_.size());
    KProcess process{};
    process.id = index;
    processes_.push_back(process);

    // 地基线 G1.1：记录进程创建事件（确定性，可被回放校验比对）。
    TraceEvent e{};
    e.kind = TraceEventKind::Process;
    e.tick = clock_.now();
    e.thread = index;  // payload 语义按 kind 解读：进程下标
    e.state = static_cast<std::uint32_t>(ThreadState::Created);
    if (const auto st = emit_(e); !st.has_value()) {
        return std::unexpected(st.error());
    }
    return index;
}

Result<u32> Kernel::create_thread_in_process(u32 process, VAddr entry, u32 priority, u64 arg,
                                             VAddr stack_top) noexcept {
    if (process >= processes_.size()) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "kernel: bad process index"));
    }
    const auto index = static_cast<u32>(threads_.size());
    auto handle = processes_[process].thread_handles.create(index);
    if (!handle.has_value()) {
        return std::unexpected(handle.error());
    }

    KThread thread{};
    thread.id = index;
    thread.process = process;
    thread.priority = priority;
    thread.entry = entry;
    thread.stack_top = stack_top;
    thread.saved.pc = entry;
    thread.saved.x[0] = arg;
    threads_.push_back(thread);
    processes_[process].threads.push_back(index);

    // M2.5：记录线程创建事件（确定性，可被回放校验比对）。
    TraceEvent e{};
    e.kind = TraceEventKind::Thread;
    e.tick = clock_.now();
    e.thread = index;
    e.state = static_cast<std::uint32_t>(ThreadState::Created);
    if (const auto st = emit_(e); !st.has_value()) {
        return std::unexpected(st.error());
    }
    return handle;
}

Result<u32> Kernel::create_event_in_process(u32 process) noexcept {
    if (process >= processes_.size()) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "kernel: bad process index"));
    }
    const auto index = static_cast<u32>(events_.size());
    auto handle = processes_[process].event_handles.create(index);
    if (!handle.has_value()) {
        return std::unexpected(handle.error());
    }
    events_.push_back(KEvent{});
    return handle;
}

Result<u32> Kernel::create_thread(VAddr entry, u32 priority, u64 arg, VAddr stack_top) noexcept {
    return create_thread_in_process(0, entry, priority, arg, stack_top);
}

Result<u32> Kernel::create_event() noexcept {
    return create_event_in_process(0);
}

KProcess& Kernel::current_process_() noexcept {
    return processes_[current_ == kNoThread ? 0u : threads_[current_].process];
}

const KProcess& Kernel::current_process_() const noexcept {
    return processes_[current_ == kNoThread ? 0u : threads_[current_].process];
}

bool Kernel::all_terminated() const noexcept {
    for (const KThread& thread : threads_) {
        if (thread.state != ThreadState::Terminated) {
            return false;
        }
    }
    return true;
}

Result<u64> Kernel::run(u64 max_total_ticks) noexcept {
    // Created → Ready（幂等：支持多次 run() 续跑）
    for (KThread& thread : threads_) {
        if (thread.state == ThreadState::Created) {
            thread.state = ThreadState::Ready;
        }
    }

    const u64 start_ticks = total_ticks_;

    while (!all_terminated()) {
        if (total_ticks_ - start_ticks >= max_total_ticks) {
            return total_ticks_ - start_ticks;  // 预算耗尽（非错误）
        }

        std::size_t next = pick_next();
        if (next == kNoThread) {
            // 无就绪线程：快进到最近的定时唤醒点；连定时等待都没有 → 死锁
            if (!fast_forward()) {
                return std::unexpected(make_error(
                    StatusCode::Internal, "kernel: deadlock — no runnable threads, no timed waits"));
            }
            continue;
        }

        const auto switched = switch_to(next);
        if (!switched.has_value()) {
            return std::unexpected(switched.error());  // 回放校验分叉 → 中断运行
        }

        const auto slice = cpu_.run_slice(kSliceTicks);
        if (!slice.has_value()) {
            persist_current();
            return std::unexpected(slice.error());  // 取指/访存故障或未知指令
        }

        total_ticks_ += *slice;
        (void)clock_.advance(*slice);  // 时间只走虚拟钟（确定性）
        wake_due();                    // 本片内到期的定时等待就地唤醒
        persist_current();             // 切片结束立即回写上下文（唯一事实源）

        switch (cpu_.stop_reason()) {
            case ICpuBackend::StopReason::Svc: {
                const auto dispatch = dispatch_svc(static_cast<u16>(cpu_.svc_imm()));
                if (!dispatch.has_value()) {
                    return std::unexpected(dispatch.error());
                }
                persist_current();  // SVC 可能写返回值（x0）
                // 处理后仍为 Running（Signal/Wait 立即消费）→ 重回轮转池
                if (threads_[current_].state == ThreadState::Running) {
                    threads_[current_].state = ThreadState::Ready;
                }
                break;
            }
            case ICpuBackend::StopReason::Halted:
                // HLT：M2 约定的"程序结束"伪指令，退出码取 x0
                threads_[current_].exit_code = cpu_.regs().x[0];
                threads_[current_].state = ThreadState::Terminated;
                break;
            case ICpuBackend::StopReason::Budget:
                // 时间片抢占：回到就绪队列（last_run_seq 已更新 → 自然轮转）
                if (threads_[current_].state == ThreadState::Running) {
                    threads_[current_].state = ThreadState::Ready;
                }
                break;
        }
    }

    return total_ticks_ - start_ticks;
}

// ---------------------------------------------------------------- SVC 处理器

Status Kernel::svc_exit_() noexcept {
    KThread& thread = threads_[current_];

    // M2.5：记录线程终止事件（在改状态前，便于回放比对生命周期）。
    TraceEvent e{};
    e.kind = TraceEventKind::Thread;
    e.tick = clock_.now();
    e.thread = current_;
    e.state = static_cast<std::uint32_t>(ThreadState::Terminated);
    if (const auto st = emit_(e); !st.has_value()) {
        return st;
    }

    thread.exit_code = cpu_.regs().x[0];
    thread.state = ThreadState::Terminated;
    return {};
}

Status Kernel::svc_sleep_() noexcept {
    KThread& thread = threads_[current_];
    const u64 ticks = cpu_.regs().x[0];
    if (ticks == 0) {
        // Sleep(0) 等价于 Yield（Horizon 语义）
        thread.state = ThreadState::Ready;
        return {};
    }
    thread.wait_kind = WaitKind::Sleep;
    thread.wait_deadline = clock_.now() + ticks;
    thread.state = ThreadState::Waiting;
    return {};
}

Status Kernel::svc_yield_() noexcept {
    threads_[current_].state = ThreadState::Ready;
    return {};
}

Status Kernel::svc_signal_() noexcept {
    const auto handle = static_cast<u32>(cpu_.regs().x[0]);
    // 句柄域：只认当前线程所属进程的事件句柄（跨进程句柄 → InvalidArgument）。
    const auto index = current_process_().event_handles.get(handle);
    if (!index.has_value()) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "kernel: bad event handle"));
    }

    KEvent& event = events_[*index];
    if (event.waiters.empty()) {
        event.signaled = true;  // 无等待者：置位，直到被下一个 Wait 消费
    } else {
        // 有等待者：全部唤醒（FIFO），事件保持未置位
        for (u32 waiter : event.waiters) {
            KThread& waiting = threads_[waiter];
            waiting.wait_kind = WaitKind::None;
            waiting.wait_handle = 0;
            waiting.wait_deadline = 0;
            waiting.saved.x[0] = 0;  // 唤醒结果：被信号唤醒
            waiting.state = ThreadState::Ready;
        }
        event.waiters.clear();
    }
    cpu_.regs().x[0] = 0;  // SVC 返回值：成功
    return {};
}

Status Kernel::svc_wait_() noexcept {
    KThread& thread = threads_[current_];
    const auto handle = static_cast<u32>(cpu_.regs().x[0]);
    const u64 timeout = cpu_.regs().x[1];

    // 句柄域：只认当前线程所属进程的事件句柄。
    const auto index = current_process_().event_handles.get(handle);
    if (!index.has_value()) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "kernel: bad event handle"));
    }

    KEvent& event = events_[*index];
    if (event.signaled) {
        event.signaled = false;  // 立即消费
        cpu_.regs().x[0] = 0;    // 唤醒结果：成功
        return {};
    }

    thread.wait_kind = WaitKind::Event;
    thread.wait_handle = handle;
    thread.wait_deadline = (timeout == 0) ? 0 : clock_.now() + timeout;  // 0 = 无限期
    thread.state = ThreadState::Waiting;
    event.waiters.push_back(static_cast<u32>(current_));
    return {};
}

Status Kernel::dispatch_svc(u16 number) noexcept {
    // M2.5：记录 SVC 入口（号 + 入参 x0..x3），用于轨迹回放校验。
    TraceEvent e{};
    e.kind = TraceEventKind::Svc;
    e.tick = clock_.now();
    e.thread = current_;
    e.svc = number;
    e.x[0] = cpu_.regs().x[0];
    e.x[1] = cpu_.regs().x[1];
    e.x[2] = cpu_.regs().x[2];
    e.x[3] = cpu_.regs().x[3];
    if (const auto st = emit_(e); !st.has_value()) {
        return st;
    }
    // 统一分发表（DispatchTable）：SVC 号→处理器，与未来的服务分发表共用一套机制。
    return svc_table_.dispatch(number);
}

Status Kernel::svc_call_service_() noexcept {
    const u64 id = cpu_.regs().x[0];
    return services_.dispatch(id, *this);
}

// ---------------------------------------------------------------- 内存区域（G1.2）

Status Kernel::map_region(u32 process, VAddr base, u64 size, u32 state, u32 perms) noexcept {
    if (process >= processes_.size()) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "kernel: bad process index"));
    }
    if (size == 0 || (base % kRegionPageBytes) != 0 || (size % kRegionPageBytes) != 0) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "kernel: region not page-aligned"));
    }
    // 重叠检测（开区间相交判定；零距离相邻合法）。
    for (const KRegion& existing : processes_[process].regions) {
        if (base < existing.base + existing.size && existing.base < base + size) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "kernel: region overlap"));
        }
    }
    KRegion region{};
    region.base = base;
    region.size = size;
    region.state = state;
    region.perms = perms;
    processes_[process].regions.push_back(region);
    return {};
}

Status Kernel::unmap_region(u32 process, VAddr base) noexcept {
    if (process >= processes_.size()) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "kernel: bad process index"));
    }
    auto& regions = processes_[process].regions;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        if (regions[i].base == base) {
            regions.erase(regions.begin() + static_cast<std::ptrdiff_t>(i));
            return {};
        }
    }
    return std::unexpected(
        make_error(StatusCode::InvalidArgument, "kernel: no region at base"));
}

const KRegion* Kernel::query_region(u32 process, VAddr addr) const noexcept {
    if (process >= processes_.size()) {
        return nullptr;
    }
    for (const KRegion& region : processes_[process].regions) {
        if (addr >= region.base && addr < region.base + region.size) {
            return &region;
        }
    }
    return nullptr;
}

std::size_t Kernel::region_count(u32 process) const noexcept {
    if (process >= processes_.size()) {
        return 0;
    }
    return processes_[process].regions.size();
}

Status Kernel::svc_query_memory_() noexcept {
    const VAddr addr = cpu_.regs().x[0];
    const VAddr out = cpu_.regs().x[1];

    // 域内解析：只查当前线程所属进程的区域（与句柄域同构的隔离）。
    // 未命中 → state=Free + 其余全零（真实 QueryMemory 语义）。
    MemoryInfo info{};
    if (const KRegion* region = query_region(current_process(), addr); region != nullptr) {
        info.base_address = region->base;
        info.size = region->size;
        info.state = region->state;
        info.permission = region->perms;
    }

    if (auto status = memory_.write(out, std::as_bytes(std::span<const MemoryInfo>{&info, 1}));
        !status.has_value()) {
        return std::unexpected(status.error());
    }
    cpu_.regs().x[0] = 0;  // 成功
    return {};
}

Status Kernel::svc_connect_to_service_() noexcept {
    const VAddr name_ptr = cpu_.regs().x[0];

    // 从客户机内存读取服务名（带长度上限，避免越界扫描）。
    auto name = read_cstring_(name_ptr, 64);
    if (!name.has_value()) {
        cpu_.regs().x[0] = HandleTable::kInvalid;  // 失败：返回无效句柄，由客户端判定
        return {};
    }

    const auto id = services_.service_id(*name);
    if (!id.has_value()) {
        cpu_.regs().x[0] = HandleTable::kInvalid;
        return {};
    }

    // 分配会话句柄（当前进程的私有会话域；payload = sessions 下标）。
    KProcess& process = current_process_();
    const auto handle = process.session_handles.create(static_cast<u32>(process.sessions.size()));
    if (!handle.has_value()) {
        cpu_.regs().x[0] = HandleTable::kInvalid;
        return {};
    }
    process.sessions.push_back(KSession{*id});
    cpu_.regs().x[0] = *handle;
    return {};
}

Status Kernel::svc_send_sync_request_() noexcept {
    const u32 handle = static_cast<u32>(cpu_.regs().x[0]);
    const VAddr buffer = cpu_.regs().x[1];

    // 解析会话句柄 → 服务 id（句柄域：当前线程所属进程的会话表）。
    const auto index = current_process_().session_handles.get(handle);
    if (!index.has_value()) {
        cpu_.regs().x[0] = 0xCAFE'0001u;  // 非法会话句柄
        return {};
    }
    const KSession& session = current_process_().sessions[*index];

    // 解封请求消息。
    auto request = read_ipc_message(memory_, buffer);
    if (!request.has_value()) {
        cpu_.regs().x[0] = 0xCAFE'0002u;  // 消息解封失败
        return {};
    }

    // 经 IPC 分发表分发到服务（依次传递 kernel / 请求 / 回复）。
    IpcMessage reply{};
    const auto dispatched = services_.dispatch_ipc(session.service_id, *this, *request, reply);
    if (!dispatched.has_value()) {
        cpu_.regs().x[0] = 0xCAFE'0003u;  // 无对应 IPC handler
        return {};
    }

    // 回封回复到同一缓冲。
    const auto written = write_ipc_reply(memory_, buffer, reply);
    if (!written.has_value()) {
        cpu_.regs().x[0] = 0xCAFE'0004u;  // 回复写回失败
        return {};
    }

    // M2.5：记录 IPC 往返（命令 + 入参 + 出参 + 结果码），供轨迹回放校验。
    TraceEvent e{};
    e.kind = TraceEventKind::Ipc;
    e.tick = clock_.now();
    e.thread = current_;
    e.cmd = request->command_id;
    e.in_args[0] = request->args[0];
    e.in_args[1] = request->args[1];
    e.in_args[2] = request->args[2];
    e.in_args[3] = request->args[3];
    e.out_args[0] = reply.args[0];
    e.out_args[1] = reply.args[1];
    e.out_args[2] = reply.args[2];
    e.out_args[3] = reply.args[3];
    e.result = reply.result;
    if (const auto st = emit_(e); !st.has_value()) {
        return st;
    }

    cpu_.regs().x[0] = 0;  // 成功
    return {};
}

Status Kernel::emit_(const TraceEvent& event) noexcept {
    if (trace_sink_ == nullptr) {
        return {};  // 无接收端：热路径零税
    }
    return trace_sink_->emit(event);
}

Result<std::string> Kernel::read_cstring_(VAddr at, std::size_t max_len) const noexcept {
    std::string out;
    out.reserve(max_len);
    for (std::size_t i = 0; i < max_len; ++i) {
        std::byte byte{};
        const auto status = memory_.read(at + i, ByteSpan{&byte, 1});
        if (!status.has_value()) {
            return std::unexpected(status.error());
        }
        if (byte == std::byte{0}) {
            return out;
        }
        out.push_back(static_cast<char>(byte));
    }
    return out;  // 达到上限仍未遇 NUL：截断返回
}

// ---------------------------------------------------------------- 调度原语

std::size_t Kernel::pick_next() const noexcept {
    std::size_t best = kNoThread;
    for (std::size_t i = 0; i < threads_.size(); ++i) {
        const KThread& thread = threads_[i];
        if (thread.state != ThreadState::Ready) {
            continue;
        }
        const bool better = best == kNoThread || thread.priority < threads_[best].priority ||
                            (thread.priority == threads_[best].priority &&
                             thread.last_run_seq < threads_[best].last_run_seq);
        if (better) {
            best = i;
        }
    }
    return best;
}

void Kernel::persist_current() noexcept {
    if (current_ != kNoThread) {
        threads_[current_].saved = cpu_.regs();
    }
}

Status Kernel::switch_to(std::size_t index) noexcept {
    const std::size_t from = current_;
    if (from != index) {
        ++switch_count_;  // 真实线程切换（同线程连续再调度不计）
    }
    current_ = index;
    threads_[index].last_run_seq = ++seq_;
    threads_[index].state = ThreadState::Running;
    cpu_.regs() = threads_[index].saved;  // 载入上下文（含 pc）

    // M2.5：记录上下文切换事件（from → to）。
    TraceEvent e{};
    e.kind = TraceEventKind::Switch;
    e.tick = clock_.now();
    e.from = from;
    e.to = index;
    if (const auto st = emit_(e); !st.has_value()) {
        return st;
    }
    return {};
}

void Kernel::wake_due() noexcept {
    const VirtualTime now = clock_.now();
    for (std::size_t i = 0; i < threads_.size(); ++i) {
        KThread& thread = threads_[i];
        if (thread.state != ThreadState::Waiting) {
            continue;
        }

        bool wake = false;
        u64 wake_result = 0;  // 写进 x0 的唤醒结果：0=正常，1=超时
        if (thread.wait_kind == WaitKind::Sleep) {
            if (thread.wait_deadline <= now) {
                wake = true;
            }
        } else if (thread.wait_kind == WaitKind::Event) {
            if (thread.wait_deadline != 0 && thread.wait_deadline <= now) {
                wake = true;
                wake_result = 1;  // 超时唤醒：从等待队列移除
                // 句柄域：等待线程的句柄在它自己进程的表里解析。
                const auto index = processes_[thread.process].event_handles.get(thread.wait_handle);
                if (index.has_value()) {
                    remove_event_waiter(*index, static_cast<u32>(i));
                }
            }
        }

        if (wake) {
            thread.wait_kind = WaitKind::None;
            thread.wait_handle = 0;
            thread.wait_deadline = 0;
            thread.saved.x[0] = wake_result;
            thread.state = ThreadState::Ready;
        }
    }
}

bool Kernel::fast_forward() noexcept {
    VirtualTime earliest = 0;
    bool found = false;
    for (const KThread& thread : threads_) {
        if (thread.state != ThreadState::Waiting || thread.wait_deadline == 0) {
            continue;  // 只考虑带超时的等待；0 = 无限期，无法快进
        }
        if (!found || thread.wait_deadline < earliest) {
            earliest = thread.wait_deadline;
            found = true;
        }
    }
    if (!found) {
        return false;  // 全部是无限期等待 → 死锁
    }
    const VirtualTime now = clock_.now();
    if (earliest > now) {
        (void)clock_.advance(earliest - now);
    }
    wake_due();
    return true;
}

void Kernel::remove_event_waiter(u32 event_index, u32 thread_index) noexcept {
    auto& waiters = events_[event_index].waiters;
    for (std::size_t i = 0; i < waiters.size(); ++i) {
        if (waiters[i] == thread_index) {
            waiters.erase(waiters.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

}  // namespace wrinkle
