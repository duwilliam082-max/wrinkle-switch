// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M2-B 切片二 · 后端接口倒置的判定性验证。
//
// 目标：证明 Kernel 只依赖 ICpuBackend 接口，而非具体的 CpuBackend（解释器）。
// 做法：实现一个 ScriptedCpuBackend —— 它"不是真实 CPU"，而是用 regs_ 里的一段
// 逻辑程序计数器(x[15]) 模拟与真实 CPU 完全相同的内核交互（regs + SVC 陷入）。
// 由于内核只通过 ICpuBackend 的 regs()/stop_reason()/svc_imm() 与后端交互，且上下文
// 切换把整组 regs_ 在后端与线程 saved 之间搬运，内核无法区分脚本后端与真实 CPU。
//
// 交叉后端黄金断言：同一个"两线程求和+事件同步"逻辑程序，分别由
//   (a) ScriptedCpuBackend（脚本后端）
//   (b) CpuBackend（真实 ARM 解释器，跑等价机器码）
// 驱动 Kernel，两者必须产出相同的后端无关结果（退出码 / 内存和）。
#include "check.hpp"

#include "core/cpu/asm.hpp"
#include "core/cpu/cpu.hpp"
#include "core/kernel/kernel.hpp"
#include "core/kernel/virtual_scheduler.hpp"
#include "core/memory/page_table_memory.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <type_traits>
#include <vector>

using namespace wrinkle;
using namespace wrinkle::asm64;

namespace {

constexpr VAddr kCodeBase = 0x1'0000'0000ULL;
constexpr VAddr kDataBase = 0x2'0000'0000ULL;
constexpr VAddr kStackBase = 0x3'0000'0000ULL;

// ---------------------------------------------------------------- 脚本化后端
class ScriptedCpuBackend final : public ICpuBackend {
public:
    explicit ScriptedCpuBackend(IMemory& mem) : memory_(mem) {}

    [[nodiscard]] Result<u64> run_slice(u64 max_ticks) noexcept final {
        stop_ = StopReason::Budget;
        u64 ticks = 0;
        // 每切片执行一个逻辑步；一步后即被内核按时间片抢占/轮转，制造确定性交错。
        if (ticks < max_ticks) {
            step(static_cast<u32>(regs_.x[15]));
            ++ticks;
        }
        return ticks;
    }

    void invalidate_code_range(VAddr, VAddr) noexcept final {}
    void pause() noexcept final { paused_ = true; }
    [[nodiscard]] bool paused() const noexcept final { return paused_; }
    void resume() noexcept final { paused_ = false; }
    [[nodiscard]] StopReason stop_reason() const noexcept final { return stop_; }
    [[nodiscard]] u64 svc_imm() const noexcept final { return svc_imm_; }
    [[nodiscard]] Regs& regs() noexcept final { return regs_; }
    [[nodiscard]] const Regs& regs() const noexcept final { return regs_; }
    [[nodiscard]] bool halted() const noexcept final { return false; }
    [[nodiscard]] std::string_view last_error() const noexcept final { return {}; }

private:
    void step(u32 pc) {
        const bool is_a = regs_.x[16] != 0;
        switch (pc) {
            case 0:
                // 解包 create_thread 的 arg：bit31 = 线程种类，低 16 位 = 事件句柄
                regs_.x[16] = (regs_.x[0] >> 31) & 1u;
                regs_.x[0] = regs_.x[0] & 0xFFFFu;
                regs_.x[4] = 0;
                regs_.x[5] = 1;
                regs_.x[6] = 10;
                regs_.x[7] = kDataBase;
                regs_.x[15] = 1;
                break;
            case 1:  // 累加 1..10
                if (regs_.x[5] <= regs_.x[6]) {
                    regs_.x[4] += regs_.x[5];
                    regs_.x[5] += 1;
                    regs_.x[15] = 1;
                } else {
                    regs_.x[15] = 2;
                }
                break;
            case 2: {  // 写入和到内存（A: +16，B: +24）
                const u64 addr = regs_.x[7] + (is_a ? 16u : 24u);
                const u64 v = regs_.x[4];
                (void)memory_.write(addr,
                                    ConstByteSpan{reinterpret_cast<const std::byte*>(&v), 8});
                regs_.x[15] = 3;
                break;
            }
            case 3:  // A: Wait(event) ；B: Sleep(100)
                if (is_a) {
                    regs_.x[0] = regs_.x[0];  // 已为事件句柄
                    svc_imm_ = svc::Wait;
                } else {
                    regs_.x[0] = 100;
                    svc_imm_ = svc::Sleep;
                }
                stop_ = StopReason::Svc;
                regs_.x[15] = 4;
                break;
            case 4:  // A: 比较两和后以 Exit 返回 ；B: Signal(event)
                if (is_a) {
                    u64 a = 0;
                    u64 b = 0;
                    (void)memory_.read(regs_.x[7] + 16,
                                       ByteSpan{reinterpret_cast<std::byte*>(&a), 8});
                    (void)memory_.read(regs_.x[7] + 24,
                                       ByteSpan{reinterpret_cast<std::byte*>(&b), 8});
                    regs_.x[0] = (a == b) ? 0 : 1;
                    svc_imm_ = svc::Exit;
                } else {
                    svc_imm_ = svc::Signal;  // x[0] 仍为事件句柄
                }
                stop_ = StopReason::Svc;
                regs_.x[15] = 5;
                break;
            case 5:  // B: Exit(0)
                regs_.x[0] = 0;
                svc_imm_ = svc::Exit;
                stop_ = StopReason::Svc;
                regs_.x[15] = 6;
                break;
            default:
                break;
        }
    }

    IMemory& memory_;
    Regs regs_{};
    StopReason stop_{StopReason::Budget};
    u64 svc_imm_{0};
    bool paused_{false};
};

// ---------------------------------------------------------------- 测试夹具
struct Fingerprint {
    u64 exit_a{};
    u64 exit_b{};
    u64 sum_a{};
    u64 sum_b{};
    u64 switches{};
    u64 total_ticks{};
    bool terminated{};
};

// 注意：内存页的后备 vector 必须在测试函数体内存活至结束（不能建为 setup 辅助的局部变量后
// 返回，否则 PageTableMemory 持有悬垂指针 → 释放后使用 → 偶发 0xC0000005）。
void map_data_stack(PageTableMemory& memory, std::vector<std::byte>& data,
                    std::vector<std::byte>& stack) {
    data.assign(PageTableMemory::kPageSize, std::byte{});
    stack.assign(PageTableMemory::kPageSize, std::byte{});
    (void)memory.map(kDataBase, data.data(), data.size(), MemFlags::Read | MemFlags::Write,
                     MemoryType::Normal);
    (void)memory.map(kStackBase, stack.data(), stack.size(), MemFlags::Read | MemFlags::Write,
                     MemoryType::Normal);
}

u64 read_u64(IMemory& mem, VAddr at) {
    u64 v = 0;
    (void)mem.read(at, ByteSpan{reinterpret_cast<std::byte*>(&v), 8});
    return v;
}

void store_u32(std::byte* buffer, u32 value) noexcept {
    buffer[0] = static_cast<std::byte>(value & 0xFFu);
    buffer[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    buffer[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
    buffer[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
}

// 用脚本后端跑"两线程求和 + 事件同步"，返回后端无关指纹。
Fingerprint run_scripted() {
    PageTableMemory memory;
    std::vector<std::byte> data;
    std::vector<std::byte> stack;
    map_data_stack(memory, data, stack);
    ScriptedCpuBackend cpu{memory};

    VirtualScheduler clock{RunMode::Deterministic};
    Kernel kernel{cpu, memory, clock};

    const auto event = kernel.create_event();
    WRINKLE_CHECK(event.has_value());
    const auto handle = static_cast<u32>(*event);

    // arg：bit31=线程种类，低 16 位=事件句柄
    const auto a_arg = static_cast<u64>(handle) | (1u << 31);
    const auto b_arg = static_cast<u64>(handle);
    WRINKLE_CHECK(kernel.create_thread(kCodeBase, 1, a_arg).has_value());
    WRINKLE_CHECK(kernel.create_thread(kCodeBase, 2, b_arg).has_value());

    const auto run = kernel.run(100'000);
    WRINKLE_CHECK(run.has_value());
    WRINKLE_CHECK(kernel.all_terminated());

    Fingerprint fp{};
    fp.exit_a = kernel.thread_at(0).exit_code;
    fp.exit_b = kernel.thread_at(1).exit_code;
    fp.sum_a = read_u64(memory, kDataBase + 16);
    fp.sum_b = read_u64(memory, kDataBase + 24);
    fp.switches = kernel.switch_count();
    fp.total_ticks = kernel.total_ticks();
    fp.terminated = kernel.all_terminated();
    return fp;
}

// 用真实 ARM 解释器后端跑"等价"的两线程程序，返回同样的指纹。
Fingerprint run_interpreter() {
    PageTableMemory memory;
    std::vector<std::byte> code(PageTableMemory::kPageSize, std::byte{});
    std::vector<std::byte> data;
    std::vector<std::byte> stack;
    map_data_stack(memory, data, stack);

    CpuBackend cpu{memory};
    VirtualScheduler clock{RunMode::Deterministic};
    Kernel kernel{cpu, memory, clock};

    const auto event = kernel.create_event();
    WRINKLE_CHECK(event.has_value());
    const auto handle = static_cast<u16>(*event);

    const u32 program_a[]{
        movz(4, 0),
        movz(5, 1),
        movz(6, 10),
        movz(7, 0x2, 2),
        add_reg(4, 4, 5),
        add_imm(5, 5, 1),
        cmp_reg(5, 6),
        b_cond(13, -3),
        str_imm(4, 7, 2),
        movz(0, handle),
        movz(1, 0),
        asm64::svc(4),  // Wait
        ldr_imm(4, 7, 2),
        ldr_imm(5, 7, 3),
        cmp_reg(4, 5),
        movz(0, 1),
        b_cond(1, 2),
        movz(0, 0),
        asm64::svc(0),  // Exit(x0)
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
        str_imm(4, 7, 3),
        movz(0, 100),
        asm64::svc(1),  // Sleep(100)
        movz(0, handle),
        asm64::svc(3),  // Signal
        movz(0, 0),
        asm64::svc(0),  // Exit(0)
    };

    for (std::size_t i = 0; i < sizeof(program_a) / sizeof(program_a[0]); ++i) {
        store_u32(code.data() + 0x100 + i * 4, program_a[i]);
    }
    for (std::size_t i = 0; i < sizeof(program_b) / sizeof(program_b[0]); ++i) {
        store_u32(code.data() + 0x200 + i * 4, program_b[i]);
    }
    (void)memory.map(kCodeBase, code.data(), code.size(),
                     MemFlags::Read | MemFlags::Write | MemFlags::Execute, MemoryType::Code);

    WRINKLE_CHECK(kernel.create_thread(kCodeBase + 0x100, 1).has_value());
    WRINKLE_CHECK(kernel.create_thread(kCodeBase + 0x200, 2).has_value());

    const auto run = kernel.run(100'000);
    WRINKLE_CHECK(run.has_value());
    WRINKLE_CHECK(kernel.all_terminated());

    Fingerprint fp{};
    fp.exit_a = kernel.thread_at(0).exit_code;
    fp.exit_b = kernel.thread_at(1).exit_code;
    fp.sum_a = read_u64(memory, kDataBase + 16);
    fp.sum_b = read_u64(memory, kDataBase + 24);
    fp.switches = kernel.switch_count();
    fp.total_ticks = kernel.total_ticks();
    fp.terminated = kernel.all_terminated();
    return fp;
}

}  // namespace

int run_cpu_backend_suite() {
    // 1) 脚本后端能独立驱动内核完成两线程同步，且结果正确。
    const Fingerprint scripted = run_scripted();
    WRINKLE_CHECK(scripted.terminated);
    WRINKLE_CHECK_EQ(scripted.exit_a, 0u);
    WRINKLE_CHECK_EQ(scripted.exit_b, 0u);
    WRINKLE_CHECK_EQ(scripted.sum_a, 55u);
    WRINKLE_CHECK_EQ(scripted.sum_b, 55u);

    // 2) 黄金双跑：脚本后端两次运行指纹逐字节一致（确定性）。
    const Fingerprint again = run_scripted();
    WRINKLE_CHECK_EQ(again.exit_a, scripted.exit_a);
    WRINKLE_CHECK_EQ(again.exit_b, scripted.exit_b);
    WRINKLE_CHECK_EQ(again.sum_a, scripted.sum_a);
    WRINKLE_CHECK_EQ(again.sum_b, scripted.sum_b);
    WRINKLE_CHECK_EQ(again.switches, scripted.switches);
    WRINKLE_CHECK_EQ(again.total_ticks, scripted.total_ticks);

    // 3) 交叉后端黄金断言：真实 ARM 解释器跑等价程序，后端无关结果必须一致。
    //    这证明 Kernel 的逻辑与具体 CPU 实现解耦（M2-B 切片二的核心目标）。
    const Fingerprint interpreter = run_interpreter();
    WRINKLE_CHECK(interpreter.terminated);
    WRINKLE_CHECK_EQ(interpreter.exit_a, scripted.exit_a);
    WRINKLE_CHECK_EQ(interpreter.exit_b, scripted.exit_b);
    WRINKLE_CHECK_EQ(interpreter.sum_a, scripted.sum_a);
    WRINKLE_CHECK_EQ(interpreter.sum_b, scripted.sum_b);

    // 4) 静态保证：内核依赖的是接口，而非具体类。
    static_assert(std::is_base_of_v<ICpuBackend, ScriptedCpuBackend>,
                  "mock must implement ICpuBackend");
    static_assert(!std::is_same_v<ScriptedCpuBackend, CpuBackend>,
                  "mock must be a distinct type from the interpreter backend");

    std::printf("[pass] cpu_backend_interface: kernel decoupled from concrete CPU backend\n");
    return 0;
}
