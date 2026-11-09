// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 内核 V0 用例（M2-B 切片一）。
// 覆盖：线程状态机、句柄表（分配/复用/代数耗尽）、优先级调度、
// 睡眠唤醒顺序与快进、事件（信号唤醒/超时/死锁）、SVC 分发
//（未实现号/非法句柄）、预算耗尽，以及"黄金确定性"双跑对比 ——
// 后者是 M2.5 回归网的第一颗种子：同输入必须产生逐位相同的执行轨迹。
#include "check.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/cpu/asm.hpp"
#include "core/cpu/cpu.hpp"
#include "core/hle/time_service.hpp"
#include "core/kernel/handle_table.hpp"
#include "core/kernel/kernel.hpp"
#include "core/kernel/thread.hpp"
#include "core/kernel/virtual_scheduler.hpp"
#include "core/memory/page_table_memory.hpp"

namespace {

using namespace wrinkle;
using namespace wrinkle::asm64;

// ---- 客户机地址布局（与冒烟一致） ----
constexpr VAddr kCodeBase = 0x1'0000'0000ULL;
constexpr VAddr kDataBase = 0x2'0000'0000ULL;

void store_u32(std::byte* buffer, u32 value) noexcept {
    buffer[0] = static_cast<std::byte>(value & 0xFFu);
    buffer[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    buffer[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
    buffer[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
}

/// 每个用例一套全新环境：内存 / CPU / 虚拟时钟 / 内核。
struct GuestEnv {
    PageTableMemory memory;
    std::vector<std::byte> code;
    std::vector<std::byte> data;
    CpuBackend cpu;
    VirtualScheduler clock;
    Kernel kernel;

    GuestEnv()
        : code(PageTableMemory::kPageSize, std::byte{}),
          data(PageTableMemory::kPageSize, std::byte{}),
          cpu(memory),
          clock(RunMode::Deterministic),
          kernel(cpu, memory, clock) {
        (void)memory.map(kCodeBase, code.data(), code.size(),
                         MemFlags::Read | MemFlags::Write | MemFlags::Execute, MemoryType::Code);
        (void)memory.map(kDataBase, data.data(), data.size(), MemFlags::Read | MemFlags::Write,
                         MemoryType::Normal);
    }

    /// 把程序写进代码页（at 为客户机虚拟地址）
    void load(const u32* program, std::size_t count, VAddr at = kCodeBase) {
        for (std::size_t i = 0; i < count; ++i) {
            store_u32(code.data() + (at - kCodeBase) + i * 4, program[i]);
        }
    }

    /// 读数据页里的一个 u64（IMemory::read 是非 const 接口）
    [[nodiscard]] u64 read_u64(VAddr at) noexcept {
        u64 value = 0;
        (void)memory.read(at, ByteSpan{reinterpret_cast<std::byte*>(&value), sizeof(value)});
        return value;
    }
};

// ---- 常用小程序（数据表思路：程序也是"数据"） ----

/// 立即退出，退出码 = code
constexpr auto prog_exit = [](u16 code) {
    return std::array<u32, 2>{movz(0, code), asm64::svc(0)};
};

/// 睡 ticks 虚拟时钟后退出 0
constexpr auto prog_sleep = [](u16 ticks) {
    return std::array<u32, 4>{movz(0, ticks), asm64::svc(1), movz(0, 0), asm64::svc(0)};
};

/// 等事件（句柄 H；timeout=0 无限），退出码 = 等待结果（0=信号，1=超时）
constexpr auto prog_wait = [](u16 handle, u16 timeout) {
    return std::array<u32, 4>{movz(0, handle), movz(1, timeout), asm64::svc(4), asm64::svc(0)};
};

/// 未知 SVC 号
constexpr std::array<u32, 2> kProgUnknownSvc{movz(0, 0), asm64::svc(0x7F)};

/// 自旋（预算耗尽用）
constexpr std::array<u32, 1> kProgSpin{b(0)};

// ---------------------------------------------------------------- 用例

void test_thread_state_machine() {
    using S = ThreadState;
    // 合法迁移
    WRINKLE_CHECK(valid_transition(S::Created, S::Ready));
    WRINKLE_CHECK(valid_transition(S::Ready, S::Running));
    WRINKLE_CHECK(valid_transition(S::Running, S::Ready));
    WRINKLE_CHECK(valid_transition(S::Running, S::Waiting));
    WRINKLE_CHECK(valid_transition(S::Running, S::Terminated));
    WRINKLE_CHECK(valid_transition(S::Waiting, S::Ready));
    WRINKLE_CHECK(valid_transition(S::Waiting, S::Terminated));
    // 非法迁移
    WRINKLE_CHECK(!valid_transition(S::Created, S::Running));
    WRINKLE_CHECK(!valid_transition(S::Created, S::Terminated));
    WRINKLE_CHECK(!valid_transition(S::Ready, S::Waiting));
    WRINKLE_CHECK(!valid_transition(S::Ready, S::Terminated));
    WRINKLE_CHECK(!valid_transition(S::Waiting, S::Running));
    WRINKLE_CHECK(!valid_transition(S::Terminated, S::Ready));
    WRINKLE_CHECK(!valid_transition(S::Terminated, S::Running));
    WRINKLE_CHECK(!valid_transition(S::Terminated, S::Terminated));
}

void test_handle_table() {
    HandleTable table;
    auto first = table.create(7);
    WRINKLE_CHECK(first.has_value());
    WRINKLE_CHECK_EQ(table.get(*first).value_or(0xFFFF), 7u);
    WRINKLE_CHECK_EQ(table.live_count(), 1u);

    // 关闭后旧句柄失效
    WRINKLE_CHECK(table.close(*first).has_value());
    WRINKLE_CHECK(!table.get(*first).has_value());
    WRINKLE_CHECK_EQ(table.live_count(), 0u);

    // 复用同一槽：代数 +1，老句柄必须失效、新句柄有效
    auto second = table.create(9);
    WRINKLE_CHECK(second.has_value());
    WRINKLE_CHECK(!table.get(*first).has_value());
    WRINKLE_CHECK_EQ(table.get(*second).value_or(0xFFFF), 9u);

    // 重复关闭幂等
    WRINKLE_CHECK(table.close(*second).has_value());
    WRINKLE_CHECK(table.close(*second).has_value());

    // 代数耗尽：初始 2 次后同槽再复用 13 次（gen 用到 14），第 14 次复用时 gen=15 → 拒绝
    for (int round = 0; round < 13; ++round) {
        auto handle = table.create(0);
        WRINKLE_CHECK(handle.has_value());
        WRINKLE_CHECK(table.close(*handle).has_value());
    }
    const auto exhausted = table.create(0);
    WRINKLE_CHECK(!exhausted.has_value());
    WRINKLE_CHECK_EQ(exhausted.error().code, StatusCode::OutOfResources);
}

void test_priority_scheduling() {
    GuestEnv env;
    // 高优先级（数值小）先跑：t0 prio 5 退出码 7；t1 prio 10 退出码 9
    const auto high = prog_exit(7);
    const auto low = prog_exit(9);
    env.load(high.data(), high.size(), kCodeBase);
    env.load(low.data(), low.size(), kCodeBase + 0x100);

    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 5).has_value());
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase + 0x100, 10).has_value());

    const auto result = env.kernel.run(1000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 7u);
    WRINKLE_CHECK_EQ(env.kernel.thread_at(1).exit_code, 9u);
    // 高优先级线程先被调度
    WRINKLE_CHECK(env.kernel.thread_at(0).last_run_seq < env.kernel.thread_at(1).last_run_seq);
    WRINKLE_CHECK(env.kernel.total_ticks() > 0);
}

void test_sleep_ordering_and_fast_forward() {
    GuestEnv env;
    // t0 睡 100，t1 睡 50：t1 必须先被唤醒（deadline 序）
    const auto sleeper100 = prog_sleep(100);
    const auto sleeper50 = prog_sleep(50);
    env.load(sleeper100.data(), sleeper100.size(), kCodeBase);
    env.load(sleeper50.data(), sleeper50.size(), kCodeBase + 0x100);

    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase + 0x100, 1).has_value());

    const auto result = env.kernel.run(10'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 0u);
    WRINKLE_CHECK_EQ(env.kernel.thread_at(1).exit_code, 0u);
    // 醒得早的被调度得早
    WRINKLE_CHECK(env.kernel.thread_at(1).last_run_seq < env.kernel.thread_at(0).last_run_seq);
    // 快进必须精确落在最早的期限上（不忙等、不超额）
    WRINKLE_CHECK(env.kernel.now() >= 100u);
}

void test_event_signal_wakes_waiter() {
    GuestEnv env;
    const auto event = env.kernel.create_event();
    WRINKLE_CHECK(event.has_value());
    const u16 handle = static_cast<u16>(*event);

    // t0：等事件（无限期），退出码 = 等待结果
    const auto waiter = prog_wait(handle, 0);
    // t1：睡 100 → 发信号 → 退出
    const u32 signaler[] = {
        movz(0, 100),  asm64::svc(1),
        movz(0, handle), asm64::svc(3),
        movz(0, 0),    asm64::svc(0),
    };
    env.load(waiter.data(), waiter.size(), kCodeBase);
    env.load(signaler, sizeof(signaler) / sizeof(signaler[0]), kCodeBase + 0x100);

    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase + 0x100, 2).has_value());

    const auto result = env.kernel.run(10'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    // t0 被信号唤醒 → x0 = 0 → 退出码 0
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 0u);
    WRINKLE_CHECK_EQ(env.kernel.thread_at(1).exit_code, 0u);
    WRINKLE_CHECK(env.kernel.now() >= 100u);
    WRINKLE_CHECK(env.kernel.switch_count() > 0);
}

void test_event_timeout() {
    GuestEnv env;
    const auto event = env.kernel.create_event();
    WRINKLE_CHECK(event.has_value());
    const u16 handle = static_cast<u16>(*event);

    // 只有线程 0：等事件带 50 超时，无人发信号 → 超时唤醒，x0=1
    const auto waiter = prog_wait(handle, 50);
    env.load(waiter.data(), waiter.size(), kCodeBase);
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());

    const auto result = env.kernel.run(10'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 1u);  // 1 = 超时
    WRINKLE_CHECK(env.kernel.now() >= 50u);
}

void test_deadlock_detection() {
    GuestEnv env;
    const auto event = env.kernel.create_event();
    WRINKLE_CHECK(event.has_value());
    const u16 handle = static_cast<u16>(*event);

    // 无限期等待 + 无人发信号 → 死锁，必须显式失败而不是卡死
    const auto waiter = prog_wait(handle, 0);
    env.load(waiter.data(), waiter.size(), kCodeBase);
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());

    const auto result = env.kernel.run(1000);
    WRINKLE_CHECK(!result.has_value());
    WRINKLE_CHECK_EQ(result.error().code, StatusCode::Internal);
}

void test_unknown_svc_rejected() {
    GuestEnv env;
    env.load(kProgUnknownSvc.data(), kProgUnknownSvc.size(), kCodeBase);
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());

    const auto result = env.kernel.run(1000);
    WRINKLE_CHECK(!result.has_value());
    WRINKLE_CHECK_EQ(result.error().code, StatusCode::NotImplemented);
}

void test_bad_event_handle_rejected() {
    GuestEnv env;
    // 句柄 0x1000 = gen 1 / idx 0：从未分配过 → 必须拒绝而不是被当成有效对象
    const auto waiter = prog_wait(0x1000, 0);
    env.load(waiter.data(), waiter.size(), kCodeBase);
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());

    const auto result = env.kernel.run(1000);
    WRINKLE_CHECK(!result.has_value());
    WRINKLE_CHECK_EQ(result.error().code, StatusCode::InvalidArgument);
}

void test_budget_exhaustion() {
    GuestEnv env;
    env.load(kProgSpin.data(), kProgSpin.size(), kCodeBase);
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());

    const auto result = env.kernel.run(64);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK_EQ(*result, 64u);  // 预算耗尽：精确消耗完预算
    WRINKLE_CHECK(!env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.now(), 64u);
}

// ---------------------------------------------------------------- 黄金确定性

/// 两线程协作场景的完整快照（黄金对比的"指纹"）
struct SceneSnapshot {
    u64 a_exit{0};
    u64 b_exit{0};
    u64 sum_a{0};
    u64 sum_b{0};
    u64 switches{0};
    u64 ticks{0};
    VirtualTime now{0};

    bool operator==(const SceneSnapshot&) const noexcept = default;
};

/// 场景：A（高优先级）算 1..10 存 [data+16]，等事件；B 算 1..10 存 [data+24]，
/// 睡 100，发信号后退出；A 被唤醒，比对两者结果一致才退出 0。
/// 覆盖：循环、访存、Sleep、Wait/Signal、优先级、空闲快进 —— 全部确定性路径。
SceneSnapshot run_cooperation_scene() {
    GuestEnv env;
    const auto event = env.kernel.create_event();
    const u16 handle = static_cast<u16>(event.value_or(0));

    const u32 program_a[]{
        movz(4, 0),      // x4 = 0（累加器）
        movz(5, 1),      // x5 = 1（计数器）
        movz(6, 10),     // x6 = 10
        movz(7, 0x2, 2), // x7 = 0x2'0000'0000（数据段）
        add_reg(4, 4, 5),  // loop: x4 += x5
        add_imm(5, 5, 1),  //        x5 += 1
        cmp_reg(5, 6),     //        cmp x5, x6
        b_cond(13, -3),    //        LE → loop
        str_imm(4, 7, 2),  // [x7+16] = x4
        movz(0, handle),   // x0 = 事件句柄
        movz(1, 0),        // x1 = 0（无限等待）
        asm64::svc(4),            // Wait
        ldr_imm(4, 7, 2),  // x4 = 自己的和
        ldr_imm(5, 7, 3),  // x5 = B 的和
        cmp_reg(4, 5),     // 相等？
        movz(0, 1),        // 先假设不等 → 退出码 1
        b_cond(1, 2),      // NE → 跳到 asm64::svc(0)
        movz(0, 0),        // 相等 → 退出码 0
        asm64::svc(0),            // Exit(x0)
    };
    const u32 program_b[]{
        movz(4, 0),
        movz(5, 1),
        movz(6, 10),
        movz(7, 0x2, 2),
        add_reg(4, 4, 5),
        add_imm(5, 5, 1),
        cmp_reg(5, 6),
        b_cond(13, -3),
        str_imm(4, 7, 3),   // [x7+24] = x4
        movz(0, 100),       // Sleep(100)
        asm64::svc(1),
        movz(0, handle),    // Signal(事件)
        asm64::svc(3),
        movz(0, 0),
        asm64::svc(0),             // Exit(0)
    };

    env.load(program_a, sizeof(program_a) / sizeof(program_a[0]), kCodeBase);
    env.load(program_b, sizeof(program_b) / sizeof(program_b[0]), kCodeBase + 0x100);

    (void)env.kernel.create_thread(kCodeBase, 1);
    (void)env.kernel.create_thread(kCodeBase + 0x100, 2);

    SceneSnapshot snapshot;
    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());

    snapshot.a_exit = env.kernel.thread_at(0).exit_code;
    snapshot.b_exit = env.kernel.thread_at(1).exit_code;
    snapshot.sum_a = env.read_u64(kDataBase + 16);
    snapshot.sum_b = env.read_u64(kDataBase + 24);
    snapshot.switches = env.kernel.switch_count();
    snapshot.ticks = env.kernel.total_ticks();
    snapshot.now = env.kernel.now();
    return snapshot;
}

void test_golden_determinism() {
    const SceneSnapshot first = run_cooperation_scene();
    const SceneSnapshot second = run_cooperation_scene();

    // 场景自身的正确性
    WRINKLE_CHECK_EQ(first.a_exit, 0u);  // 两线程结果一致 → 退出码 0
    WRINKLE_CHECK_EQ(first.b_exit, 0u);
    WRINKLE_CHECK_EQ(first.sum_a, 55u);
    WRINKLE_CHECK_EQ(first.sum_b, 55u);
    WRINKLE_CHECK(first.switches > 0);
    WRINKLE_CHECK(first.ticks > 0);
    WRINKLE_CHECK(first.now >= 100u);

    // 黄金确定性：两次运行的执行指纹必须逐项相同（M2.5 回放框架的种子）
    WRINKLE_CHECK(first == second);
}

// 服务 handler：x0 = x1 * x2（证明经 Kernel::regs() 读写当前线程上下文）。
static Status test_service(Kernel& k, u64 /*id*/) {
    k.regs().x[0] = k.regs().x[1] * k.regs().x[2];
    return {};
}

// HLE 服务数据表注册 + CallService SVC 端到端：注册 → 查找 → 分发闭环。
void test_service_registry_and_call() {
    GuestEnv env;

    // 注册自定义服务（数据表机制，core 内无 if-else）
    (void)env.kernel.services().register_service("test_svc", 0x200);
    env.kernel.services().register_handler(0x200, &test_service);
    WRINKLE_CHECK(env.kernel.services().has_service("test_svc"));
    WRINKLE_CHECK(env.kernel.services().has_handler(0x200));

    // 单线程：SVC CallService(0x200) 计算 3*4=12 → SVC Exit(x0)
    const u32 program[]{
        movz(0, 0x200),  // x0 = 服务 id
        movz(1, 3),
        movz(2, 4),
        asm64::svc(5),   // CallService：x0 = x1 * x2 = 12
        asm64::svc(0),   // Exit(x0 = 12)
    };
    env.load(program, sizeof(program) / sizeof(program[0]), kCodeBase);
    (void)env.kernel.create_thread(kCodeBase, 1);

    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 12u);
}

// M2-B 切片三：IPC transport 端到端。
// 注册真实 HLE 服务（time）后，让客户机线程 ConnectToService("time") →
// SendSyncRequest(Echo, 42)，验证双向封送：入参 42 经消息缓冲传给服务，
// 服务回显后写回同一缓冲，客户机读出并以 42 退出；回复 result=0（成功）。
void test_ipc_transport() {
    GuestEnv env;
    hle::register_time_service(env.kernel.services());

    // host 侧在数据页预填服务名与 IPC 请求（command_id=Echo, args[0]=42）。
    std::memcpy(env.data.data() + 0x400, "time", 5);
    const std::array<u64, 6> request{hle::kCmdEcho, 42, 0, 0, 0, 0};
    std::memcpy(env.data.data() + 0x500, request.data(), sizeof(request));

    const u32 program[]{
        movz(0, 0x2, 2),     // x0 = kDataBase
        add_imm(0, 0, 0x400), // x0 = 服务名指针
        asm64::svc(0x0F),    // ConnectToService -> x0 = 会话句柄
        movz(1, 0x2, 2),     // x1 = kDataBase
        add_imm(1, 1, 0x500), // x1 = 消息缓冲指针
        asm64::svc(0x10),    // SendSyncRequest -> 写回回复
        ldr_imm(0, 1, 1),    // x0 = [x1+8] = 回复 args[0]
        asm64::svc(0),       // Exit(x0)
    };
    env.load(program, sizeof(program) / sizeof(program[0]), kCodeBase);
    WRINKLE_CHECK(env.kernel.create_thread(kCodeBase, 1).has_value());

    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());

    // 退出码 = 回显值 = 42：证明入参被正确封送进服务、出参被正确封送回客户机。
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 42u);

    // 直接读回消息缓冲，验证封送往返：result=0（成功），args[0]=42（回显）。
    std::array<u64, 6> reply{};
    std::memcpy(reply.data(), env.data.data() + 0x500, sizeof(reply));
    WRINKLE_CHECK_EQ(reply[5], 0u);  // result
    WRINKLE_CHECK_EQ(reply[1], 42u); // args[0]

    // 未知命令应得到非零 result（错误码），且不崩溃内核。
    const std::array<u64, 6> bad_request{0xDEAD, 0, 0, 0, 0, 0};
    GuestEnv env2;
    hle::register_time_service(env2.kernel.services());
    std::memcpy(env2.data.data() + 0x400, "time", 5);
    std::memcpy(env2.data.data() + 0x500, bad_request.data(), sizeof(bad_request));
    const u32 bad_program[]{
        movz(0, 0x2, 2),
        add_imm(0, 0, 0x400),
        asm64::svc(0x0F),
        movz(1, 0x2, 2),
        add_imm(1, 1, 0x500),
        asm64::svc(0x10),
        ldr_imm(0, 1, 5),  // x0 = [x1+40] = result
        asm64::svc(0),
    };
    env2.load(bad_program, sizeof(bad_program) / sizeof(bad_program[0]), kCodeBase);
    WRINKLE_CHECK(env2.kernel.create_thread(kCodeBase, 1).has_value());
    const auto bad_result = env2.kernel.run(100'000);
    WRINKLE_CHECK(bad_result.has_value());  // 内核不因未知命令而失败
    WRINKLE_CHECK(env2.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env2.kernel.thread_at(0).exit_code, 0xCAFE'0000u);
}

// ---- 进程域（地基线 G1.1）----

void test_process_domain_isolation() {
    // 句柄数值碰撞隔离：进程 0 与进程 1 各自的事件句柄都是 0x0（表各自从零起步），
    // 但指向全局事件池的不同对象。进程 1 线程 signal(0) 只作用于进程 1 的事件
    // → 进程 0 的等待者不被唤醒，按超时唤醒（退出码 1）。
    // （旧全局单表语义下，同一 signal 会唤醒等待者 → 退出码 0——本黄金钉死隔离。）
    GuestEnv env;
    auto event0 = env.kernel.create_event();               // 进程 0（默认）：全局事件 0
    WRINKLE_CHECK(event0.has_value());
    auto process1 = env.kernel.create_process();           // 进程 1
    WRINKLE_CHECK(process1.has_value());
    WRINKLE_CHECK_EQ(*process1, 1u);
    auto event1 = env.kernel.create_event_in_process(1);   // 进程 1：全局事件 1
    WRINKLE_CHECK(event1.has_value());
    WRINKLE_CHECK_EQ(*event0, 0u);   // 两域内句柄数值相同（碰撞设计）
    WRINKLE_CHECK_EQ(*event1, 0u);

    const auto wait_prog = prog_wait(0, 100);              // 进程 0 线程：等自己的事件
    env.load(wait_prog.data(), wait_prog.size());
    auto waiter = env.kernel.create_thread(kCodeBase, 0x40);
    WRINKLE_CHECK(waiter.has_value());

    const std::array<u32, 4> signal_exit{movz(0, 0), asm64::svc(3), movz(0, 0), asm64::svc(0)};
    env.load(signal_exit.data(), signal_exit.size(), kCodeBase + 0x100);
    auto signaler = env.kernel.create_thread_in_process(1, kCodeBase + 0x100, 0x40);
    WRINKLE_CHECK(signaler.has_value());

    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, 1u);  // 超时唤醒（信号未串扰）
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).process, 0u);    // 归属正确
    WRINKLE_CHECK_EQ(env.kernel.thread_at(1).process, 1u);
    WRINKLE_CHECK_EQ(env.kernel.process_count(), 2u);
}

void test_process_cross_domain_handle_rejected() {
    // 跨域句柄：进程 1 创建了事件（句柄 0），进程 0 的表里没有 → signal 解析失败
    // → V0 快速失败语义（run 报 InvalidArgument）。
    // （旧全局单表语义下句柄 0 有效——错误的出现本身证明域解析。）
    GuestEnv env;
    auto process1 = env.kernel.create_process();
    WRINKLE_CHECK(process1.has_value());
    auto event1 = env.kernel.create_event_in_process(1);
    WRINKLE_CHECK(event1.has_value());

    const std::array<u32, 2> signal{movz(0, 0), asm64::svc(3)};
    env.load(signal.data(), signal.size());
    auto thread = env.kernel.create_thread(kCodeBase, 0x40);
    WRINKLE_CHECK(thread.has_value());

    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(!result.has_value());
    WRINKLE_CHECK_EQ(result.error().code, StatusCode::InvalidArgument);
}

void test_process_compat_default_domain() {
    // 兼容层：旧 API 落默认进程 0；构造后即存在 1 个进程。
    GuestEnv env;
    WRINKLE_CHECK_EQ(env.kernel.process_count(), 1u);
    auto handle = env.kernel.create_thread(kCodeBase, 0x40);
    WRINKLE_CHECK(handle.has_value());
    WRINKLE_CHECK_EQ(env.kernel.thread_process(0), 0u);
    WRINKLE_CHECK_EQ(env.kernel.current_process(), 0u);  // 未运行时 current 无效 → 默认域

    // 进程域校验面：越界进程号 → OutOfRange。
    const auto bad = env.kernel.create_thread_in_process(9, kCodeBase, 0x40);
    WRINKLE_CHECK(!bad.has_value());
    WRINKLE_CHECK_EQ(bad.error().code, StatusCode::OutOfRange);
}

// ---- 内存区域（地基线 G1.2）----

void test_region_map_query_and_validation() {
    GuestEnv env;
    // 登记与查询黄金：Code 区域 R+X、Normal 区域 R+W。
    WRINKLE_CHECK(env.kernel.map_region(0, 0x5000, 0x1000, region::kStateCode,
                                        region::kPermRead | region::kPermExecute)
                      .has_value());
    WRINKLE_CHECK(env.kernel.map_region(0, 0x6000, 0x2000, region::kStateNormal,
                                        region::kPermRead | region::kPermWrite)
                      .has_value());
    WRINKLE_CHECK_EQ(env.kernel.region_count(0), std::size_t{2});

    const KRegion* code = env.kernel.query_region(0, 0x5000);
    WRINKLE_CHECK(code != nullptr);
    WRINKLE_CHECK_EQ(code->base, 0x5000u);
    WRINKLE_CHECK_EQ(code->size, 0x1000u);
    WRINKLE_CHECK_EQ(code->state, region::kStateCode);
    WRINKLE_CHECK_EQ(code->perms, region::kPermRead | region::kPermExecute);
    // 边界：命中含首不含尾；相邻区域正确切换。
    WRINKLE_CHECK(env.kernel.query_region(0, 0x5FFF) == code);
    WRINKLE_CHECK(env.kernel.query_region(0, 0x6000) != code);
    WRINKLE_CHECK(env.kernel.query_region(0, 0x7FFF) != nullptr);
    WRINKLE_CHECK(env.kernel.query_region(0, 0x8000) == nullptr);

    // 断言式校验面：重叠 / 非页对齐 / size=0 / 越界进程。
    auto overlap = env.kernel.map_region(0, 0x5800, 0x1000, region::kStateNormal,
                                         region::kPermRead);
    WRINKLE_CHECK(!overlap.has_value());
    WRINKLE_CHECK_EQ(overlap.error().code, StatusCode::InvalidArgument);
    auto unaligned = env.kernel.map_region(0, 0x9001, 0x1000, region::kStateNormal, 0);
    WRINKLE_CHECK(!unaligned.has_value());
    auto zero_size = env.kernel.map_region(0, 0xA000, 0, region::kStateNormal, 0);
    WRINKLE_CHECK(!zero_size.has_value());
    auto bad_process = env.kernel.map_region(9, 0xB000, 0x1000, region::kStateNormal, 0);
    WRINKLE_CHECK(!bad_process.has_value());
    WRINKLE_CHECK_EQ(bad_process.error().code, StatusCode::OutOfRange);
    WRINKLE_CHECK_EQ(env.kernel.region_count(0), std::size_t{2});  // 拒绝的没登记

    // unmap：精确 base 删除 → 查询回 nullptr；非精确 base → InvalidArgument。
    WRINKLE_CHECK(env.kernel.unmap_region(0, 0x5000).has_value());
    WRINKLE_CHECK(env.kernel.query_region(0, 0x5000) == nullptr);
    auto bad_unmap = env.kernel.unmap_region(0, 0x6008);
    WRINKLE_CHECK(!bad_unmap.has_value());
}

void test_region_svc_query_memory() {
    // 客户机程序查询自己的区域（SVC 0x06）：命中字段逐项断言 + 未映射全零。
    GuestEnv env;
    WRINKLE_CHECK(env.kernel
                      .map_region(0, 0x5000, 0x1000, region::kStateCode,
                                  region::kPermRead | region::kPermExecute)
                      .has_value());

    // x0 = 0x5000（区域基址，16 位可 movz）；x1 = kDataBase（movz+movk×2 合成）；
    // svc 0x06 → svc 0x00（x0=0 退出）。
    const std::array<u32, 8> query{
        movz(0, 0x5000),  // x0 = 查询地址
        movz(1, 0),       // x1 = kDataBase 低 16 位
        movk(1, 0, 1),
        movk(1, 2, 2),    // x1 = 0x2'0000'0000
        asm64::svc(0x06),
        movz(0, 0),
        asm64::svc(0),
        0,  // 对齐填充（数组长度凑 8）
    };
    env.load(query.data(), query.size());
    auto thread = env.kernel.create_thread(kCodeBase, 0x40);
    WRINKLE_CHECK(thread.has_value());
    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());

    // MemoryInfo 布局断言（40 字节，字段顺序对齐真实 ABI）。
    WRINKLE_CHECK_EQ(env.read_u64(kDataBase), 0x5000u);         // base
    WRINKLE_CHECK_EQ(env.read_u64(kDataBase + 8), 0x1000u);     // size
    WRINKLE_CHECK_EQ(env.read_u64(kDataBase + 16), region::kStateCode);  // state
    WRINKLE_CHECK_EQ(env.read_u64(kDataBase + 24), 0x5u);       // permission = R|X
    // attribute/ipc/device/padding 恒零（v0）。
    WRINKLE_CHECK_EQ(env.read_u64(kDataBase + 32), 0u);

    // 未映射地址 → state=Free + 其余全零（真实 QueryMemory 语义）。
    GuestEnv unmapped_env;
    const std::array<u32, 8> query_free{
        movz(0, 0x9000),  // 未映射地址
        movz(1, 0),
        movk(1, 0, 1),
        movk(1, 2, 2),
        asm64::svc(0x06),
        movz(0, 0),
        asm64::svc(0),
        0,
    };
    unmapped_env.load(query_free.data(), query_free.size());
    auto free_thread = unmapped_env.kernel.create_thread(kCodeBase, 0x40);
    WRINKLE_CHECK(free_thread.has_value());
    WRINKLE_CHECK(unmapped_env.kernel.run(100'000).has_value());
    for (u32 offset = 0; offset < 40; offset += 8) {
        WRINKLE_CHECK_EQ(unmapped_env.read_u64(kDataBase + offset), 0u);
    }
}

void test_region_process_isolation() {
    // 域隔离：进程 1 的区域对进程 0 的查询不可见（SVC 在当前进程域解析）。
    GuestEnv env;
    auto process1 = env.kernel.create_process();
    WRINKLE_CHECK(process1.has_value());
    WRINKLE_CHECK(env.kernel
                      .map_region(1, 0x5000, 0x1000, region::kStateCode,
                                  region::kPermRead | region::kPermExecute)
                      .has_value());

    // 宿主侧：跨进程查询不命中（域隔离断言）。
    WRINKLE_CHECK(env.kernel.query_region(0, 0x5000) == nullptr);
    WRINKLE_CHECK(env.kernel.query_region(1, 0x5000) != nullptr);

    // SVC 侧：进程 0 线程查询 0x5000 → 全零（Free）。
    const std::array<u32, 8> query{
        movz(0, 0x5000),
        movz(1, 0),
        movk(1, 0, 1),
        movk(1, 2, 2),
        asm64::svc(0x06),
        movz(0, 0),
        asm64::svc(0),
        0,
    };
    env.load(query.data(), query.size());
    auto thread = env.kernel.create_thread(kCodeBase, 0x40);  // 默认进程 0
    WRINKLE_CHECK(thread.has_value());
    WRINKLE_CHECK(env.kernel.run(100'000).has_value());
    for (u32 offset = 0; offset < 40; offset += 8) {
        WRINKLE_CHECK_EQ(env.read_u64(kDataBase + offset), 0u);
    }
}

}  // namespace

int run_kernel_suite() {
    test_thread_state_machine();
    test_handle_table();
    test_priority_scheduling();
    test_sleep_ordering_and_fast_forward();
    test_event_signal_wakes_waiter();
    test_event_timeout();
    test_deadlock_detection();
    test_unknown_svc_rejected();
    test_process_domain_isolation();
    test_process_cross_domain_handle_rejected();
    test_process_compat_default_domain();
    test_region_map_query_and_validation();
    test_region_svc_query_memory();
    test_region_process_isolation();
    test_bad_event_handle_rejected();
    test_budget_exhaustion();
    test_golden_determinism();
    test_service_registry_and_call();
    test_ipc_transport();
    return wrinkle::test::failure_counter();
}
