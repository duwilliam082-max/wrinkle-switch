// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// headless smoke 应用：
// 证明"无 UI、无 Qt、无 gRPC"时 core 依然可以运行，并且所有依赖以注入方式传入。
//
// M2-A 起，这个应用会真正执行一段 AArch64 机器码（求 1..10 之和），
// 而不是只做接口连通性检查——解释器能跑通真实程序，才算 CPU 子系统真的活着。
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/cpu/asm.hpp"
#include "core/cpu/cpu.hpp"
#include "core/hle/time_service.hpp"
#include "core/kernel/trace.hpp"
#include "core/interface/core_context.hpp"
#include "core/kernel/kernel.hpp"
#include "core/kernel/virtual_scheduler.hpp"
#include "core/log/log.hpp"
#include "core/memory/page_table_memory.hpp"
#include "wrinkle/abi/version.h"
#include "backend/render_software.hpp"
#include "core/gpu/command.hpp"
#include "core/gpu/gpu.hpp"
#include "core/gpu/texture/swizzle.hpp"
#include "platform/file.hpp"

#include "app/smoke_scenarios.hpp"

#include "platform/time.hpp"
#include "rhi/rhi.hpp"

namespace {

using namespace wrinkle;
using namespace wrinkle::asm64;

// ---- 客户机地址布局 ----
constexpr VAddr kCodeBase = 0x1'0000'0000ULL;
constexpr VAddr kDataBase = 0x2'0000'0000ULL;
constexpr VAddr kMemoryBase = 0x8'0000'0000ULL;

// ---- 被执行的 AArch64 程序：求 1..10 之和 ----
//   x0 = 累加器
//   x1 = 计数器
//   x2 = 上限 10
//   x3 = 数据段基址（结果写到这里）
constexpr u32 kSumProgram[] = {
    movz(0, 0),          // x0 = 0
    movz(1, 1),          // x1 = 1
    movz(2, 10),         // x2 = 10
    movz(3, 0x2, 2),     // x3 = 0x2'0000'0000（数据段，hw=2 → <<32）
    add_reg(0, 0, 1),    // loop: x0 += x1
    add_imm(1, 1, 1),    //       x1 += 1
    cmp_reg(1, 2),       //       比较 x1 与 x2
    b_cond(13, -3),      //       x1 <= x2 ? loop
    str_imm(0, 3, 0),    // [x3] = x0
    hlt(),               // 结束
};

void store_u32(std::byte* buffer, u32 value) noexcept {
    buffer[0] = static_cast<std::byte>(value & 0xFFu);
    buffer[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    buffer[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
    buffer[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
}

class NullGpu final : public IGpu {
public:
    Status bind_backend(IRenderBackend& backend) noexcept final {
        bound = backend.backend_name();
        return {};
    }
    Status tick(u64) noexcept final { ++frames; return {}; }
    Status submit_command_list(std::span<const u32>) noexcept final { return {}; }

    [[nodiscard]] std::string_view bound_backend() const noexcept { return bound; }
    [[nodiscard]] u64 frame_count() const noexcept { return frames; }

private:
    std::string_view bound{};
    u64 frames{0};
};

class NullRenderBackend final : public IRenderBackend {
public:
    Status submit(RenderPassView) noexcept final { ++submits; return {}; }
    Status present(u64) noexcept final { ++presents; return {}; }
    [[nodiscard]] bool supports(rhi::Layout) const noexcept final { return true; }  // 测试替身：全能力
    [[nodiscard]] std::string_view backend_name() const noexcept final { return "null"; }

    [[nodiscard]] u64 submit_count() const noexcept { return submits; }
    [[nodiscard]] u64 present_count() const noexcept { return presents; }

private:
    u64 submits{0};
    u64 presents{0};
};

class TableServiceRegistry final : public IServiceRegistry {
public:
    Status register_service(std::string_view name, u64) noexcept final {
        services.emplace_back(name);
        return {};
    }
    [[nodiscard]] bool has_service(std::string_view name) const noexcept final {
        for (const auto& item : services) {
            if (item == name) {
                return true;
            }
        }
        return false;
    }

private:
    std::vector<std::string> services;
};

class CountingTrace final : public ITrace {
public:
    void emit(TraceLevel level, std::string_view, ConstByteSpan) noexcept final {
        if (level >= min_level) {
            ++records;
        }
    }
    void set_level(TraceLevel level) noexcept final { min_level = level; }
    [[nodiscard]] u64 record_count() const noexcept { return records; }

private:
    TraceLevel min_level{TraceLevel::Critical};
    u64 records{0};
};

}  // namespace

namespace wrinkle {

Result<SmokeResult> run_all_scenarios() {
    using namespace wrinkle;

    log::set_level(log::Level::Info);
    log::info("smoke", "wrinkle26 headless smoke starting");

    PageTableMemory memory;
    std::vector<std::byte> code_backing(PageTableMemory::kPageSize, std::byte{});
    std::vector<std::byte> data_backing(PageTableMemory::kPageSize, std::byte{});
    std::vector<std::byte> memory_backing(4 * PageTableMemory::kPageSize, std::byte{});

    if (!memory.map(kCodeBase, code_backing.data(), code_backing.size(),
                    MemFlags::Read | MemFlags::Write | MemFlags::Execute, MemoryType::Code)
             .has_value()) {
        log::error("smoke", "code map failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }
    if (!memory.map(kDataBase, data_backing.data(), data_backing.size(),
                    MemFlags::Read | MemFlags::Write, MemoryType::Normal)
             .has_value()) {
        log::error("smoke", "data map failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }
    if (!memory.map(kMemoryBase, memory_backing.data(), memory_backing.size(),
                    MemFlags::Read | MemFlags::Write, MemoryType::Normal)
             .has_value()) {
        log::error("smoke", "memory map failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    // 装载程序
    for (std::size_t i = 0; i < sizeof(kSumProgram) / sizeof(kSumProgram[0]); ++i) {
        store_u32(code_backing.data() + i * 4, kSumProgram[i]);
    }

    // 真实 CPU 后端：M2-A 起不再使用空实现
    CpuBackend cpu{memory};
    NullGpu gpu;
    TableServiceRegistry services;
    VirtualScheduler scheduler{RunMode::Deterministic};
    CountingTrace trace;

    CoreContext context{memory, cpu, gpu, services, scheduler, trace};

    // ---------------------------------------------------------------- 真实 ARM64 程序
    cpu.regs().pc = kCodeBase;
    const auto run_status = context.cpu.run_slice(256);
    if (!run_status.has_value()) {
        log::error("smoke", "arm64 program execution failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }
    if (!cpu.halted()) {
        log::error("smoke", "arm64 program did not halt");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    u64 sum = 0;
    const auto read_status = context.memory.read(kDataBase,
                                                 ByteSpan{reinterpret_cast<std::byte*>(&sum), 8});
    if (!read_status.has_value() || sum != 55) {
        log::error("smoke", "arm64 program produced a wrong sum");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    // ---------------------------------------------------------------- M2-B：两线程内核协作
    // 线程 A（优先级 1，高）：算 1..10 存 [data+16]，无限期等事件；被唤醒后
    //                       核对两份结果一致才以 0 退出（不一致以 1 退出）。
    // 线程 B（优先级 2，低）：算 1..10 存 [data+24]，睡 100 虚拟刻，发信号，退出 0。
    // 覆盖：优先级调度、时间片轮转、Sleep/Wait/Signal、空闲时钟快进、确定性退出码。
    // 注意 asm64::svc 显式限定：wrinkle::svc（SVC 号命名空间）与 asm64::svc（编码器）重名。
    // 内核持有自己的虚拟时钟：生产中 Kernel 管理自身 IScheduler，不与应用其它部分的
    // 时钟耦合（从而下方"调度器单元测试"仍可基于绝对时间 0 做确定性断言）。
    {
        VirtualScheduler kernel_clock{RunMode::Deterministic};
        Kernel kernel{cpu, memory, kernel_clock};

        // M2-B 切片三：注册真实 HLE 服务（time），证明"内核持有数据表、业务逻辑在 kernel 之外"。
        hle::register_time_service(kernel.services());

        const auto event = kernel.create_event();
        if (!event.has_value()) {
            log::error("smoke", "kernel event creation failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        const auto event_handle = static_cast<u16>(*event);

        const u32 program_a[]{
            movz(4, 0),          // x4 = 0（累加器）
            movz(5, 1),          // x5 = 1（计数器）
            movz(6, 10),         // x6 = 10
            movz(7, 0x2, 2),     // x7 = 数据段基址
            add_reg(4, 4, 5),    // loop: x4 += x5
            add_imm(5, 5, 1),    //        x5 += 1
            cmp_reg(5, 6),       //        cmp x5, x6
            b_cond(13, -3),      //        LE → loop
            str_imm(4, 7, 2),    // [x7+16] = 和
            movz(0, event_handle),
            movz(1, 0),          // x1 = 0：无限期等待
            asm64::svc(4),       // Wait
            ldr_imm(4, 7, 2),    // x4 = 自己的和
            ldr_imm(5, 7, 3),    // x5 = B 的和
            cmp_reg(4, 5),       // 相等？
            movz(0, 1),          // 先假设不等 → 退出码 1
            b_cond(1, 2),        // NE → 跳到 Exit
            movz(0, 0),          // 相等 → 退出码 0
            asm64::svc(0),       // Exit(x0)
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
            str_imm(4, 7, 3),    // [x7+24] = 和
            movz(0, 100),        // Sleep(100)
            asm64::svc(1),
            movz(0, event_handle),
            asm64::svc(3),       // Signal
            movz(0, 0),
            asm64::svc(0),       // Exit(0)
        };

        for (std::size_t i = 0; i < sizeof(program_a) / sizeof(program_a[0]); ++i) {
            store_u32(code_backing.data() + 0x100 + i * 4, program_a[i]);
        }
        for (std::size_t i = 0; i < sizeof(program_b) / sizeof(program_b[0]); ++i) {
            store_u32(code_backing.data() + 0x200 + i * 4, program_b[i]);
        }

        // ---- M2-B 切片三：IPC transport 冒烟（time 服务 Echo 命令）----
        // 在数据页里 host 预填服务名 "time\0" 与 IPC 请求缓冲（command_id=Echo, args[0]=42）。
        std::memcpy(data_backing.data() + 0x400, "time", 5);
        const std::array<u64, 6> ipc_request{hle::kCmdEcho, 42, 0, 0, 0, 0};
        std::memcpy(data_backing.data() + 0x500, ipc_request.data(), sizeof(ipc_request));

        const u32 ipc_program[]{
            movz(0, 0x2, 2),      // x0 = kDataBase
            add_imm(0, 0, 0x400),  // x0 = 服务名指针
            asm64::svc(0x0F),     // ConnectToService -> x0 = 会话句柄
            movz(1, 0x2, 2),      // x1 = kDataBase
            add_imm(1, 1, 0x500),  // x1 = 消息缓冲指针
            asm64::svc(0x10),     // SendSyncRequest -> 写回回复（args[0]=42）
            ldr_imm(0, 1, 1),     // x0 = [x1+8] = 回复 args[0]
            asm64::svc(0),        // Exit(x0) = 42
        };
        for (std::size_t i = 0; i < sizeof(ipc_program) / sizeof(ipc_program[0]); ++i) {
            store_u32(code_backing.data() + 0x300 + i * 4, ipc_program[i]);
        }

        if (!kernel.create_thread(kCodeBase + 0x100, 1).has_value() ||
            !kernel.create_thread(kCodeBase + 0x200, 2).has_value() ||
            !kernel.create_thread(kCodeBase + 0x300, 1).has_value()) {
            log::error("smoke", "kernel thread creation failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // M2.5：若设置了 WRINKLE_TRACE，把本次内核运行的轨迹记录到该路径，
        // 供 Record/Replay 与 Differ 工具消费（默认不记录，零副作用）。
        // 注意：recorder 必须与 kernel.run 处于同一生命周期，否则 run 时 sink 会指向已析构对象。
        const char* trace_path = std::getenv("WRINKLE_TRACE");
        wrinkle::TraceRecorder trace_recorder{trace_path ? trace_path : ""};
        if (trace_path && trace_recorder.is_open()) {
            kernel.set_trace_sink(&trace_recorder);
            log::info("smoke", std::string("M2.5: recording kernel trace to ") + trace_path);
        }

        const auto kernel_run = kernel.run(100'000);
        if (!kernel_run.has_value() || !kernel.all_terminated()) {
            log::error("smoke", "kernel run failed or threads did not finish");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (kernel.thread_at(0).exit_code != 0 || kernel.thread_at(1).exit_code != 0) {
            log::error("smoke", "kernel threads reported mismatched results");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        u64 sum_a = 0;
        u64 sum_b = 0;
        (void)context.memory.read(kDataBase + 16,
                                  ByteSpan{reinterpret_cast<std::byte*>(&sum_a), 8});
        (void)context.memory.read(kDataBase + 24,
                                  ByteSpan{reinterpret_cast<std::byte*>(&sum_b), 8});
        if (sum_a != 55 || sum_b != 55) {
            log::error("smoke", "two-thread sums are wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // IPC transport 端到端验证：Echo 命令应把入参 42 原样回显，退出码即 42。
        if (kernel.thread_at(2).exit_code != 42) {
            log::error("smoke", "IPC transport round-trip returned wrong value");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        std::printf("  two-thread sum : %llu (both agree)\n",
                    static_cast<unsigned long long>(sum_a));
        std::printf("  kernel switches: %llu\n", static_cast<unsigned long long>(kernel.switch_count()));
        std::printf("  kernel ticks   : %llu (virtual now=%llu)\n",
                    static_cast<unsigned long long>(kernel.total_ticks()),
                    static_cast<unsigned long long>(kernel.now()));
    }

    // ---------------------------------------------------------------- 内存往返
    u32 value = 0xDEAD'BEEF;
    const auto write_status = context.memory.write(kMemoryBase,
                                                   ConstByteSpan{reinterpret_cast<const std::byte*>(&value),
                                                                 sizeof(value)});
    if (!write_status.has_value()) {
        log::error("smoke", "memory write failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    u32 read_back = 0;
    const auto read_back_status = context.memory.read(
        kMemoryBase, ByteSpan{reinterpret_cast<std::byte*>(&read_back), sizeof(read_back)});
    if (!read_back_status.has_value() || read_back != value) {
        log::error("smoke", "memory round-trip mismatch");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    if (const auto* fast = context.memory.try_resolve_fast(kMemoryBase + 4); fast == nullptr) {
        log::error("smoke", "fast path resolution failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    // ---------------------------------------------------------------- GPU / 服务 / 调度
    NullRenderBackend backend;
    if (!gpu.bind_backend(backend).has_value()) {
        log::error("smoke", "failed to bind render backend");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }
    RenderPassView pass{};
    if (!backend.submit(pass).has_value()) {
        log::error("smoke", "render submit failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }
    (void)gpu.tick(1);
    if (!backend.present(1).has_value()) {
        log::error("smoke", "present failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    if (!services.register_service("sm:", 0).has_value() || !services.has_service("sm:")) {
        log::error("smoke", "service registry round-trip failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    (void)scheduler.advance(10);
    if (scheduler.now() != 10) {
        log::error("smoke", "virtual clock did not advance deterministically");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    // 验证真实调度器：排一个 now=20 的回调，advance 到 25 应触发
    static u64 scheduled_fires = 0;
    auto on_tick = +[](void* ctx) {
        ++*static_cast<u64*>(ctx);
    };
    (void)scheduler.schedule(20, on_tick, &scheduled_fires);
    if (!scheduler.advance(15).has_value() || scheduler.now() != 25) {
        log::error("smoke", "scheduler advance failed");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }
    if (scheduled_fires != 1) {
        log::error("smoke", "scheduled callback did not fire");
        return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
    }

    // ---------------------------------------------------------------- M3：GPU 合成首帧（真实命令字格式）
    // 命令流全部按真实 pushbuffer 位域编码。注意：BindObject 走 Increasing+数据字——
    // Inline 的参数域只有 13 位，装不下 16 位引擎类号（0x902D），与真实流一致。
    u64 m3_frame_hash = 0;
    u64 m3_composite_hash = 0;
    u64 m3_triangle_hash = 0;
    u64 m3_indexed_hash = 0;
    u64 m3_blend_hash = 0;
    u64 m3_depth_hash = 0;
    u64 m3_shader_hash = 0;
    u64 m3_clear_hash = 0;
    u32 m3_macro_value = 0;
    {
        gpu::Memory gpu_memory;
        render::SoftwareBackend software_backend{gpu_memory};
        gpu::Gpu m3_gpu{gpu_memory};
        if (!m3_gpu.bind_backend(software_backend).has_value()) {
            log::error("smoke", "m3: failed to bind software backend");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        rhi::SurfaceDesc render_target{};
        render_target.addr = 0x100000;  // 1 MiB
        render_target.width = 256;
        render_target.height = 256;
        render_target.pitch = 1024;  // 256 * 4
        render_target.format = rhi::Format::Rgba8Unorm;
        if (!m3_gpu.set_render_target(render_target).has_value()) {
            log::error("smoke", "m3: bad render target");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_gpu.set_clear_color(0xFFCC4422u);  // A<<24|B<<16|G<<8|R

        // 源表面：64×64 纯色块 @ 2 MiB（紧凑 pitch = 256 → fill32 一次填满）。
        constexpr u64 kSrcAddr = 0x200000;
        constexpr u32 kSrcColor = 0xFFAA3311u;
        if (!gpu_memory.fill32(kSrcAddr, 64 * 64, kSrcColor).has_value()) {
            log::error("smoke", "m3: src surface fill failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        std::vector<u32> commands;
        const auto push_increasing = [&commands](u32 method, u32 sub,
                                                  std::initializer_list<u32> data) {
            commands.push_back(gpu::CommandWord::encode(
                    gpu::SubmissionMode::Increasing, method, sub, static_cast<u32>(data.size())));
            for (u32 word : data) {
                commands.push_back(word);
            }
        };

        // 子通道 1 ← Fermi2D（BindObject：method 0，参数 = 引擎类号）。
        push_increasing(gpu::puller::kBindObject, 1, {gpu::engine_class::kFermi2D});
        // dst 表面：format=RGBA8(0xCF)、Pitch、depth=1、layer=0、pitch/w/h、addr。
        push_increasing(0x80, 1, {0xCF, 1, 0, 1, 0, 1024, 256, 256, 0, 0x100000});
        // src 表面。
        push_increasing(0x8C, 1, {0xCF, 1, 0, 1, 0, 256, 64, 64, 0, 0x200000});
        // operation = SrcCopy（小参数走 Inline，顺带验证该模式）。
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0xAB, 1,
                                                    gpu::fermi::kOperationSrcCopy));
        // dst 矩形 (32,32) 64×64。
        push_increasing(0x22C, 1, {32, 32, 64, 64});
        // du_dx = dv_dy = 1<<32（lo=0, hi=1）。
        push_increasing(0x230, 1, {0, 1});
        push_increasing(0x232, 1, {0, 1});
        // src_x0 = src_y0 = 0（32.32 定点；写 0x237 触发 blit）。
        push_increasing(0x234, 1, {0, 0});
        push_increasing(0x236, 1, {0, 0});

        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(1).has_value() || !m3_gpu.has_frame_hash()) {
            log::error("smoke", "m3: first frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_frame_hash = m3_gpu.last_frame_hash();

        // 像素级验收：块内 = 源色，块外 = 清屏色。
        const auto block = gpu_memory.read32(0x100000 + 32ULL * 1024 + 32ULL * 4);
        const auto corner = gpu_memory.read32(0x100000);
        if (!block.has_value() || *block != kSrcColor || !corner.has_value() ||
            *corner != 0xFFCC4422u) {
            log::error("smoke", "m3: frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- 第二帧：缩放 blit（2× 上采样）+ BlockLinear 交织源 blit（M3.1 能力）----
        // BlockLinear 源：64×64 图案 color(x,y) = 0xFF000000|(x<<8)|y，swizzle 后 @ 2 MiB+64K。
        constexpr u64 kBlockSrcAddr = 0x210000;
        std::vector<u32> pattern(64 * 64);
        for (u32 y = 0; y < 64; ++y) {
            for (u32 x = 0; x < 64; ++x) {
                pattern[y * 64 + x] = 0xFF000000u | (x << 8) | y;
            }
        }
        std::vector<std::byte> block_image(
            static_cast<std::size_t>(gpu::texture::block_linear_size(64, 64, 4, 0)));
        if (!gpu::texture::swizzle_image(block_image,
                                         std::as_bytes(std::span<const u32>{pattern}), 64, 64, 4, 0)
                 .has_value() ||
            !gpu_memory.write(kBlockSrcAddr, block_image).has_value()) {
            log::error("smoke", "m3: block-linear source setup failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        commands.clear();
        // 缩放 blit：pitch 源 2× 上采样到 (128,32) 128×128（du=dv=0.5，32.32）。
        push_increasing(0x8C, 1, {0xCF, 1, 0, 1, 0, 256, 64, 64, 0, static_cast<u32>(kSrcAddr)});
        push_increasing(0x22C, 1, {128, 32, 128, 128});
        push_increasing(0x230, 1, {0x80000000u, 0});  // du_dx = 0.5（lo, hi）
        push_increasing(0x232, 1, {0x80000000u, 0});  // dv_dy = 0.5
        push_increasing(0x234, 1, {0, 0});
        push_increasing(0x236, 1, {0, 0});  // 触发缩放 blit
        // BlockLinear blit：交织源（linear=0、block_size=0）→ (32,128) 64×64（1:1）。
        push_increasing(0x8C, 1,
                        {0xCF, 0, 0, 1, 0, 256, 64, 64, 0, static_cast<u32>(kBlockSrcAddr)});
        push_increasing(0x22C, 1, {32, 128, 64, 64});
        push_increasing(0x230, 1, {0, 1});
        push_increasing(0x232, 1, {0, 1});
        push_increasing(0x234, 1, {0, 0});
        push_increasing(0x236, 1, {0, 0});  // 触发交织源 blit

        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: composite command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(2).has_value()) {
            log::error("smoke", "m3: composite frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_composite_hash = m3_gpu.last_frame_hash();

        // 像素级验收：上采样块角落 = 源色；交织块像素 = 图案值 pattern(10,20)。
        const auto scaled_corner = gpu_memory.read32(0x100000 + 32ULL * 1024 + 128ULL * 4);
        const auto scaled_last = gpu_memory.read32(0x100000 + 159ULL * 1024 + 255ULL * 4);
        const auto woven =
            gpu_memory.read32(0x100000 + (128ULL + 20) * 1024 + (32ULL + 10) * 4);
        constexpr u32 kWovenPixel = 0xFF000A14u;  // 0xFF000000 | (10 << 8) | 20
        if (!scaled_corner.has_value() || *scaled_corner != kSrcColor ||
            !scaled_last.has_value() || *scaled_last != kSrcColor || !woven.has_value() ||
            *woven != kWovenPixel) {
            log::error("smoke", "m3: composite frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- Maxwell3D 宏全链（M3.2）：上传 → 绑定 → 调用 → 宏发射方法写入 ----
        // 黄金循环程序（与单元测试同构）：向 shadow_ram_control(0x49) 发 N 个递增值。
        constexpr u32 kMacroProgram[]{
            0x00000200u,  // w0: IgnoreAndFetch R2 ← 参数[1]（计数）
            0x00124321u,  // w1: R3 = R0 + 0x49，MoveAndSetMethod（方法地址，增量 0）
            0x00120940u,  // w2: ALU Or(R1,R0) → MoveAndSend（Send R1）
            0x00004911u,  // w3: R1 = R1 + 1
            0xFFFFD211u,  // w4: R2 = R2 + (-1)
            0xFFFF5017u,  // w5: Branch NotZero R2 → w2（延迟槽 = w6）
            0x00000090u,  // w6: EXIT
            0x00000010u,  // w7: EXIT 的延迟槽
        };
        commands.clear();
        push_increasing(gpu::puller::kBindObject, 2, {gpu::engine_class::kMaxwell3D});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeInstrPtr, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing,
                                                    gpu::maxwell::kRegLoadMmeInstr, 2, 8));
        for (u32 word : kMacroProgram) {
            commands.push_back(word);
        }
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeStartPtr, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeStartAddr, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, 0xE00, 2, 2));
        commands.push_back(0x20);  // 宏参数[0]：发送起点
        commands.push_back(6);     // 宏参数[1]：发送次数
        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: macro command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        // 宏已确定性执行：shadow_ram_control = 最后一次 Send = 0x20 + 6 - 1。
        m3_macro_value = m3_gpu.maxwell_3d().reg(gpu::maxwell::kRegShadowRamControl);
        if (m3_macro_value != 0x25u) {
            log::error("smoke", "m3: macro result wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- 3D 绘制路径 v0：三角形光栅化（M3.3）----
        // 顶点：{NDC x, NDC y, RGBA8} × 3；视口 128/128 → NDC [-1,1] 映射屏幕 [0,256]。
        struct TriangleVertex {
            float x;
            float y;
            u32 color;
        };
        constexpr TriangleVertex kTriangle[3]{
            {-1.0f, -1.0f, 0xFF0000FFu},  // 红（屏幕 (0,0)）
            {1.0f, -1.0f, 0xFF00FF00u},   // 绿（屏幕 (256,0)）
            {-1.0f, 1.0f, 0xFFFF0000u},   // 蓝（屏幕 (0,256)）
        };
        constexpr u64 kVertexAddr = 0x280000;
        if (!gpu_memory.write(kVertexAddr, std::as_bytes(std::span<const TriangleVertex>{kTriangle}))
                 .has_value()) {
            log::error("smoke", "m3: triangle vertex upload failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        commands.clear();
        // rt[0] = 帧目标（RGBA8 256×256 Pitch）。
        push_increasing(gpu::maxwell::kRegRt0AddrUpper, 2,
                        {0, 0x100000, 256, 256, gpu::maxwell::kRtFormatA8R8G8B8Unorm});
        // 视口 0：scale/translate = 128.0f（位型 0x43000000）。
        push_increasing(gpu::maxwell::kRegViewport0ScaleX, 2,
                        {0x43000000u, 0x43000000u, 0, 0x43000000u, 0x43000000u, 0});
        // 属性槽 0 = 2×f32 @0；槽 1 = RGBA8 UNorm @8（表达式编码，杜绝手算错误）。
        constexpr u32 kAttribPosition =
                (gpu::maxwell::kAttribSizeR32G32 << 21) | (gpu::maxwell::kAttribTypeFloat << 27);
        constexpr u32 kAttribColor = (8u << 7) | (gpu::maxwell::kAttribSizeR8G8B8A8 << 21) |
                                     (gpu::maxwell::kAttribTypeUnorm << 27);
        static_assert(kAttribPosition == 0x38800000u);
        static_assert(kAttribColor == 0x11400400u);
        push_increasing(gpu::maxwell::kRegVertexAttrib0, 2, {kAttribPosition, kAttribColor});
        // 顶点流 0：stride 12 + enable；地址 @ 2.5 MiB。
        push_increasing(gpu::maxwell::kRegVertexStream0Layout, 2,
                        {12u | 0x1000u, 0, static_cast<u32>(kVertexAddr)});
        // 顶点范围 + 拓扑（Triangles）。
        push_increasing(gpu::maxwell::kRegVertexBufferFirst, 2, {0, 3});
        push_increasing(gpu::maxwell::kRegDrawBegin, 2, {gpu::maxwell::kTopologyTriangles});
        // 触发：Inline 写 draw.end = 1。
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: triangle draw command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(3).has_value()) {
            log::error("smoke", "m3: triangle frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_triangle_hash = m3_gpu.last_frame_hash();
        // 像素级验收：(0,0) 渐变红（w0=65280/65536 → R=254，G/B=0）；(255,255) 清屏色（覆盖集 px+py≤255）。
        const auto gradient_corner = gpu_memory.read32(0x100000);
        const auto outside = gpu_memory.read32(0x100000 + 255ULL * 1024 + 255ULL * 4);
        if (!gradient_corner.has_value() || *gradient_corner != 0xFF0000FEu || !outside.has_value() ||
            *outside != 0xFFCC4422u) {
            log::error("smoke", "m3: triangle frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- 索引绘制 + 三角形带（M3.4）：U16 索引 Strip 四边形 ----
        // 四顶点 B(0,0) C(256,0) D(0,256) E(256,256)，索引 {0,1,2,3} + Strip 拓扑
        // → 三角形 (B,C,D)+(C,D,E) 拼成整屏（区分点 (254,252)：Strip 覆盖）。
        constexpr u32 kQuadColor = 0xFF6699CCu;
        constexpr TriangleVertex kQuadVertices[4]{
            {-1.0f, -1.0f, kQuadColor}, {1.0f, -1.0f, kQuadColor},
            {-1.0f, 1.0f, kQuadColor}, {1.0f, 1.0f, kQuadColor}};
        constexpr u64 kIndexAddr = 0x290000;
        constexpr u16 kQuadIndices[4]{0, 1, 2, 3};
        if (!gpu_memory.write(kVertexAddr, std::as_bytes(std::span<const TriangleVertex>{kQuadVertices}))
                 .has_value() ||
            !gpu_memory.write(kIndexAddr, std::as_bytes(std::span<const u16>{kQuadIndices}))
                 .has_value()) {
            log::error("smoke", "m3: indexed quad upload failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        commands.clear();
        push_increasing(gpu::maxwell::kRegRt0AddrUpper, 2,
                        {0, 0x100000, 256, 256, gpu::maxwell::kRtFormatA8R8G8B8Unorm});
        push_increasing(gpu::maxwell::kRegViewport0ScaleX, 2,
                        {0x43000000u, 0x43000000u, 0, 0x43000000u, 0x43000000u, 0});
        push_increasing(gpu::maxwell::kRegVertexAttrib0, 2, {kAttribPosition, kAttribColor});
        push_increasing(gpu::maxwell::kRegVertexStream0Layout, 2,
                        {12u | 0x1000u, 0, static_cast<u32>(kVertexAddr)});
        push_increasing(gpu::maxwell::kRegVertexBufferFirst, 2, {0, 4});
        // 索引缓冲：start 地址 / limit（0）/ format U16 / first / count。
        push_increasing(gpu::maxwell::kRegIndexBufferStartHigh, 2,
                        {0, static_cast<u32>(kIndexAddr), 0, 0, gpu::maxwell::kIndexFormatUnsignedShort,
                         0, 4});
        push_increasing(gpu::maxwell::kRegDrawBegin, 2, {gpu::maxwell::kTopologyTriangleStrip});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: indexed quad command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(4).has_value()) {
            log::error("smoke", "m3: indexed quad frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_indexed_hash = m3_gpu.last_frame_hash();
        // 像素级验收：整屏覆盖（含 Strip 区分点 (254,252)）。
        const auto quad_corner = gpu_memory.read32(0x100000);
        const auto quad_far = gpu_memory.read32(0x100000 + 255ULL * 1024 + 255ULL * 4);
        const auto quad_disc = gpu_memory.read32(0x100000 + 252ULL * 1024 + 254ULL * 4);
        if (!quad_corner.has_value() || *quad_corner != kQuadColor || !quad_far.has_value() ||
            *quad_far != kQuadColor || !quad_disc.has_value() || *quad_disc != kQuadColor) {
            log::error("smoke", "m3: indexed quad frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- Alpha 混合（M3.5）：同帧两绘制——红打底 + 绿半透明覆盖 ----
        // 黄金：(0,0) 处 dst=(255,0,0,255)、src=(0,255,0,128/255)，a = 128/255
        //   R = 1×(1−a) → 127；G = 1×a → 128；A = a×a + (1−a) = 0.75 → 191。
        constexpr u32 kBlendRed = 0xFF0000FFu;
        constexpr u32 kBlendGreen = 0x8000FF00u;  // A = 0x80
        constexpr u64 kGreenVertexAddr = 0x281000;
        constexpr TriangleVertex kBlendRedVertices[3]{
            {-1.0f, -1.0f, kBlendRed}, {1.0f, -1.0f, kBlendRed}, {-1.0f, 1.0f, kBlendRed}};
        constexpr TriangleVertex kBlendGreenVertices[3]{
            {-1.0f, -1.0f, kBlendGreen}, {1.0f, -1.0f, kBlendGreen}, {-1.0f, 1.0f, kBlendGreen}};
        if (!gpu_memory.write(kVertexAddr, std::as_bytes(std::span<const TriangleVertex>{kBlendRedVertices}))
                 .has_value() ||
            !gpu_memory.write(kGreenVertexAddr,
                              std::as_bytes(std::span<const TriangleVertex>{kBlendGreenVertices}))
                 .has_value()) {
            log::error("smoke", "m3: blend vertex upload failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        commands.clear();
        // 第一绘制：红（无混合）。注意：寄存器状态跨帧持久（硬件语义）——
        // 上一帧的索引绘制残留 index_buffer.count，须显式清零回到非索引式。
        push_increasing(gpu::maxwell::kRegIndexBufferCount, 2, {0});
        push_increasing(gpu::maxwell::kRegRt0AddrUpper, 2,
                        {0, 0x100000, 256, 256, gpu::maxwell::kRtFormatA8R8G8B8Unorm});
        push_increasing(gpu::maxwell::kRegViewport0ScaleX, 2,
                        {0x43000000u, 0x43000000u, 0, 0x43000000u, 0x43000000u, 0});
        push_increasing(gpu::maxwell::kRegVertexAttrib0, 2, {kAttribPosition, kAttribColor});
        push_increasing(gpu::maxwell::kRegVertexStream0Layout, 2,
                        {12u | 0x1000u, 0, static_cast<u32>(kVertexAddr)});
        push_increasing(gpu::maxwell::kRegVertexBufferFirst, 2, {0, 3});
        push_increasing(gpu::maxwell::kRegDrawBegin, 2, {gpu::maxwell::kTopologyTriangles});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        // 第二绘制：绿 α=0x80 + 标准混合（Add × SrcAlpha/OneMinusSrcAlpha ×2）。
        push_increasing(gpu::maxwell::kRegVertexStream0AddrLower, 2,
                        {static_cast<u32>(kGreenVertexAddr)});
        push_increasing(gpu::maxwell::kRegBlendColorOp, 2, {1, 5, 6});
        push_increasing(gpu::maxwell::kRegBlendAlphaOp, 2, {1, 5});
        push_increasing(gpu::maxwell::kRegBlendAlphaDest, 2, {6});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0, 2, 1));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: blend command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(5).has_value()) {
            log::error("smoke", "m3: blend frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_blend_hash = m3_gpu.last_frame_hash();
        const auto blended_pixel = gpu_memory.read32(0x100000);
        const auto blend_outside = gpu_memory.read32(0x100000 + 255ULL * 1024 + 255ULL * 4);
        if (!blended_pixel.has_value() || *blended_pixel != 0xBF00807Fu || !blend_outside.has_value() ||
            *blend_outside != 0xFFCC4422u) {
            log::error("smoke", "m3: blend frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- 深度测试（M3.6）：红 z=0.7 通过（Less，清深度 1.0）；绿 z=0.9 被拒 ----
        // 顶点 = {位置 4×f32, 颜色}，stride 20（z 视口 = 1.0 恒等）。
        struct TriangleVertexZ {
            float x;
            float y;
            float z;
            float w;
            u32 color;
        };
        constexpr u32 kDepthRed = 0xFF0000FFu;
        constexpr u32 kDepthGreen = 0xFF00FF00u;
        constexpr u64 kZetaAddr = 0x310000;
        constexpr TriangleVertexZ kDepthRedVertices[3]{
            {-1.0f, -1.0f, 0.7f, 1.0f, kDepthRed},
            {1.0f, -1.0f, 0.7f, 1.0f, kDepthRed},
            {-1.0f, 1.0f, 0.7f, 1.0f, kDepthRed}};
        constexpr TriangleVertexZ kDepthGreenVertices[3]{
            {-1.0f, -1.0f, 0.9f, 1.0f, kDepthGreen},
            {1.0f, -1.0f, 0.9f, 1.0f, kDepthGreen},
            {-1.0f, 1.0f, 0.9f, 1.0f, kDepthGreen}};
        if (!gpu_memory.write(kVertexAddr,
                              std::as_bytes(std::span<const TriangleVertexZ>{kDepthRedVertices}))
                 .has_value() ||
            !gpu_memory.write(kGreenVertexAddr,
                              std::as_bytes(std::span<const TriangleVertexZ>{kDepthGreenVertices}))
                 .has_value()) {
            log::error("smoke", "m3: depth vertex upload failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        commands.clear();
        // 状态复位（硬件寄存器跨帧持久）：上一帧的索引计数与混合使能须清零。
        push_increasing(gpu::maxwell::kRegIndexBufferCount, 2, {0});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0, 2, 0));
        // 基础状态 + 视口（z scale = 1.0f）。
        push_increasing(gpu::maxwell::kRegRt0AddrUpper, 2,
                        {0, 0x100000, 256, 256, gpu::maxwell::kRtFormatA8R8G8B8Unorm});
        push_increasing(gpu::maxwell::kRegViewport0ScaleX, 2,
                        {0x43000000u, 0x43000000u, 0x3F800000u, 0x43000000u, 0x43000000u, 0});
        // 属性：位置 4×f32 @0（0x38800000）；颜色 RGBA8 @16（0x11400800）。
        constexpr u32 kAttribPositionZ = (gpu::maxwell::kAttribSizeR32G32B32A32 << 21) |
                                         (gpu::maxwell::kAttribTypeFloat << 27);
        constexpr u32 kAttribColorZ = (16u << 7) | (gpu::maxwell::kAttribSizeR8G8B8A8 << 21) |
                                      (gpu::maxwell::kAttribTypeUnorm << 27);
        static_assert(kAttribPositionZ == 0x38200000u);
        static_assert(kAttribColorZ == 0x11400800u);
        push_increasing(gpu::maxwell::kRegVertexAttrib0, 2, {kAttribPositionZ, kAttribColorZ});
        // 顶点流（stride 20）+ 范围 + 拓扑。
        push_increasing(gpu::maxwell::kRegVertexStream0Layout, 2,
                        {20u | 0x1000u, 0, static_cast<u32>(kVertexAddr)});
        push_increasing(gpu::maxwell::kRegVertexBufferFirst, 2, {0, 3});
        push_increasing(gpu::maxwell::kRegDrawBegin, 2, {gpu::maxwell::kTopologyTriangles});
        // zeta 表面 + 清除值 1.0f + 深度测试（Less + 写入）。
        push_increasing(gpu::maxwell::kRegZetaAddrUpper, 2,
                        {0, static_cast<u32>(kZetaAddr), gpu::maxwell::kZetaFormatZ32Float, 0, 0});
        push_increasing(gpu::maxwell::kRegZetaWidth, 2, {256, 256, 0});
        push_increasing(gpu::maxwell::kRegClearDepth, 2, {0x3F800000u});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegZetaEnable, 2, 1));
        push_increasing(gpu::maxwell::kRegDepthTestFunc, 2, {2});  // Less（D3D）
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDepthTestEnable, 2, 1));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDepthWriteEnabled, 2, 1));
        // 第一绘制：红 z=0.7。
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        // 第二绘制：绿 z=0.9（切换顶点流地址）→ 深度拒收。
        push_increasing(gpu::maxwell::kRegVertexStream0AddrLower, 2,
                        {static_cast<u32>(kGreenVertexAddr)});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: depth command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(6).has_value()) {
            log::error("smoke", "m3: depth frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_depth_hash = m3_gpu.last_frame_hash();
        // 像素级验收：(0,0) = 红（绿被深度拒）；zeta(0,0) ≈ 0.7（插值权重和
        // ≈1±ε，位型可能差 1-2 ulp——按小容差比较）。
        const auto depth_pixel = gpu_memory.read32(0x100000);
        const auto depth_stored = gpu_memory.read32(kZetaAddr);
        const float stored_z = depth_stored.has_value() ? std::bit_cast<float>(*depth_stored) : 0.0f;
        if (!depth_pixel.has_value() || *depth_pixel != kDepthRed ||
            !(stored_z > 0.6999f && stored_z < 0.7001f)) {
            log::error("smoke", "m3: depth frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // ---- 顶点着色器执行（M3.7）：平移程序（NDC +0.25 = 屏幕 +32px）----
        // 程序 = FADD32I R1 += 0.25f；FADD32I R2 += 0.25f；EXIT（表达式编码）。
        constexpr u64 kTranslateShader[3]{
            (1ULL << 59) | (1ULL << 8) | 1ULL | (0x3E800000ULL << 20),  // R1 += 0.25f
            (1ULL << 59) | (2ULL << 8) | 2ULL | (0x3E800000ULL << 20),  // R2 += 0.25f
            0xE30ULL << 52,                                              // EXIT
        };
        constexpr u64 kShaderProgramAddr = 0x330000;
        constexpr u32 kShaderSolid = 0xFFAA3377u;
        constexpr TriangleVertex kShaderVertices[3]{
            {-1.0f, -1.0f, kShaderSolid}, {1.0f, -1.0f, kShaderSolid},
            {-1.0f, 1.0f, kShaderSolid}};
        if (!gpu_memory.write(kVertexAddr,
                              std::as_bytes(std::span<const TriangleVertex>{kShaderVertices}))
                 .has_value() ||
            !gpu_memory.write(kShaderProgramAddr,
                              std::as_bytes(std::span<const u64>{kTranslateShader}))
                 .has_value()) {
            log::error("smoke", "m3: shader assets upload failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        commands.clear();
        // 状态复位（寄存器跨帧持久）：索引计数 / 混合使能 / zeta / 深度测试。
        push_increasing(gpu::maxwell::kRegIndexBufferCount, 2, {0});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDepthTestEnable, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegZetaEnable, 2, 0));
        // 基础状态（2 分量位置）。
        push_increasing(gpu::maxwell::kRegRt0AddrUpper, 2,
                        {0, 0x100000, 256, 256, gpu::maxwell::kRtFormatA8R8G8B8Unorm});
        push_increasing(gpu::maxwell::kRegViewport0ScaleX, 2,
                        {0x43000000u, 0x43000000u, 0, 0x43000000u, 0x43000000u, 0});
        push_increasing(gpu::maxwell::kRegVertexAttrib0, 2, {kAttribPosition, kAttribColor});
        push_increasing(gpu::maxwell::kRegVertexStream0Layout, 2,
                        {12u | 0x1000u, 0, static_cast<u32>(kVertexAddr)});
        push_increasing(gpu::maxwell::kRegVertexBufferFirst, 2, {0, 3});
        push_increasing(gpu::maxwell::kRegDrawBegin, 2, {gpu::maxwell::kTopologyTriangles});
        // 顶点着色器绑定：program_region + pipeline 槽 1（VertexB，offset = 0）。
        push_increasing(gpu::maxwell::kRegProgramRegionUpper, 2,
                        {0, static_cast<u32>(kShaderProgramAddr)});
        push_increasing(gpu::maxwell::kRegPipeline0 + gpu::maxwell::kPipelineStride, 2,
                        {(gpu::maxwell::kShaderTypeVertexB << 4) | 1u, 0, 0, 0, 0});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegDrawEnd, 2, 1));
        if (!m3_gpu.submit_command_list(commands).has_value()) {
            log::error("smoke", "m3: shader command list rejected");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        if (!m3_gpu.tick(7).has_value()) {
            log::error("smoke", "m3: shader frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_shader_hash = m3_gpu.last_frame_hash();
        // 像素级验收：三角形平移 +32px → 覆盖约束 x≥32、y≥32、x+y≤320。
        // (0,0) 移出（腿部约束）；(255,63) 移入（原 px+py=318>255 外）。
        const auto shader_moved_out = gpu_memory.read32(0x100000);
        const auto shader_moved_in = gpu_memory.read32(0x100000 + 63ULL * 1024 + 255ULL * 4);
        if (!shader_moved_out.has_value() || *shader_moved_out != 0xFFCC4422u ||
            !shader_moved_in.has_value() || *shader_moved_in != kShaderSolid) {
            log::error("smoke", "m3: shader frame pixels wrong");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }

        // 第八帧（无新命令）：纯清屏帧 → 哈希必须与之前各帧都不同，区域回到清屏色。
        if (!m3_gpu.tick(8).has_value()) {
            log::error("smoke", "m3: clear-only frame failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
        m3_clear_hash = m3_gpu.last_frame_hash();
        const auto cleared = gpu_memory.read32(0x100000);
        if (m3_clear_hash == m3_frame_hash || m3_clear_hash == m3_composite_hash ||
            m3_clear_hash == m3_triangle_hash || m3_clear_hash == m3_indexed_hash ||
            m3_clear_hash == m3_blend_hash || m3_clear_hash == m3_depth_hash ||
            m3_clear_hash == m3_shader_hash || !cleared.has_value() ||
            *cleared != 0xFFCC4422u) {
            log::error("smoke", "m3: clear-only frame verification failed");
            return std::unexpected(make_error(StatusCode::Internal, "smoke: scenario failed"));
        }
    }

    trace.emit(TraceLevel::Summary, "smoke", ConstByteSpan{});

    // ---- 汇总为结构化结果（不再由 app 直接打印，集成测试可直接断言）----
    SmokeResult result{};
    result.sum = sum;
    result.arm64_instructions = cpu.executed_ticks();
    result.submit_count = backend.submit_count();
    result.present_count = backend.present_count();
    result.gpu_backend = std::string{gpu.bound_backend()};
    result.m3_frame_hash = m3_frame_hash;
    result.m3_composite_hash = m3_composite_hash;
    result.m3_macro_value = m3_macro_value;
    result.m3_triangle_hash = m3_triangle_hash;
    result.m3_indexed_hash = m3_indexed_hash;
    result.m3_blend_hash = m3_blend_hash;
    result.m3_depth_hash = m3_depth_hash;
    result.m3_shader_hash = m3_shader_hash;
    result.m3_clear_hash = m3_clear_hash;
    result.trace_records = trace.record_count();
    return result;
}

void print_smoke_summary(const SmokeResult& result) {
    std::printf("wrinkle26 smoke OK\n");
    std::printf("  abi            : %d.%d\n", WRINKLE_ABI_VERSION_MAJOR, WRINKLE_ABI_VERSION_MINOR);
    std::printf("  sum 1..10      : %llu\n", static_cast<unsigned long long>(result.sum));
    std::printf("  arm64 instr    : %llu\n", static_cast<unsigned long long>(result.arm64_instructions));
    std::printf("  submit/present : %llu/%llu\n",
                static_cast<unsigned long long>(result.submit_count),
                static_cast<unsigned long long>(result.present_count));
    std::printf("  gpu backend    : %s\n", result.gpu_backend.c_str());
    std::printf("  m3 first frame : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_frame_hash));
    std::printf("  m3 composite   : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_composite_hash));
    std::printf("  m3 macro value : 0x%08X (shadow_ram_control)\n", result.m3_macro_value);
    std::printf("  m3 triangle    : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_triangle_hash));
    std::printf("  m3 indexed quad: hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_indexed_hash));
    std::printf("  m3 blended     : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_blend_hash));
    std::printf("  m3 depth       : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_depth_hash));
    std::printf("  m3 shader      : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_shader_hash));
    std::printf("  m3 clear frame : hash=0x%016llX\n", static_cast<unsigned long long>(result.m3_clear_hash));
    std::printf("  trace records  : %llu\n", static_cast<unsigned long long>(result.trace_records));
    std::printf("  user data dir  : %s\n", platform::user_data_dir().c_str());
    std::printf("  steady clock   : %llu ns\n",
                static_cast<unsigned long long>(platform::steady_nanoseconds()));
}

}  // namespace wrinkle
