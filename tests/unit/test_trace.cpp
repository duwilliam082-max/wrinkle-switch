// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M2.5 验收：Record → Replay 校验 + 文件保存/加载 + Differ 分叉检测。
#include "check.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/cpu/asm.hpp"
#include "core/cpu/cpu.hpp"
#include "core/hle/time_service.hpp"
#include "core/kernel/kernel.hpp"
#include "core/kernel/trace.hpp"
#include "core/kernel/virtual_scheduler.hpp"
#include "core/memory/page_table_memory.hpp"

using namespace wrinkle;
using namespace wrinkle::asm64;  // movz / add_imm / ldr_imm / svc 编码器

namespace {

constexpr VAddr kCodeBase = 0x1'0000'0000ULL;
constexpr VAddr kDataBase = 0x2'0000'0000ULL;

// 自包含最小测试台（映射代码/数据页 + 注册 time 服务）。
struct Harness {
    PageTableMemory memory;
    std::vector<std::byte> code;
    std::vector<std::byte> data;
    CpuBackend cpu;
    VirtualScheduler clock;
    Kernel kernel;

    Harness()
        : code(PageTableMemory::kPageSize, std::byte{}),
          data(PageTableMemory::kPageSize, std::byte{}),
          cpu(memory),
          clock(RunMode::Deterministic),
          kernel(cpu, memory, clock) {
        (void)memory.map(kCodeBase, code.data(), code.size(),
                         MemFlags::Read | MemFlags::Write | MemFlags::Execute, MemoryType::Code);
        (void)memory.map(kDataBase, data.data(), data.size(),
                         MemFlags::Read | MemFlags::Write, MemoryType::Normal);
        hle::register_time_service(kernel.services());
    }

    void load(const u32* prog, std::size_t n, VAddr at) {
        for (std::size_t i = 0; i < n; ++i) {
            const VAddr off = (at - kCodeBase) + i * 4;
            std::memcpy(code.data() + off, &prog[i], 4);
        }
    }
};

// 三线程场景：A=Sleep→Signal、B=Wait→Exit、C=ConnectToService(time)→
// SendSyncRequest(Echo 42)→Exit。覆盖 Svc / Ipc / Switch / Thread 全部事件类型。
void build_scene(Harness& h, const std::array<u64, 6>& req) {
    const u32 ev = *h.kernel.create_event();
    const u64 ev_u = ev;
    std::memcpy(h.data.data() + 0x600, &ev_u, 8);
    std::memcpy(h.data.data() + 0x400, "time", 5);
    std::memcpy(h.data.data() + 0x500, req.data(), sizeof(req));

    const u32 prog_a[]{
        movz(1, 0x2, 2),       // x1 = kDataBase
        add_imm(1, 1, 0x600),  // x1 = &ev_handle
        movz(0, 5, 0),         // x0 = 5
        asm64::svc(0x01),      // Sleep(5)
        ldr_imm(0, 1, 0xC0),   // x0 = ev_handle (0x600/8 = 0xC0)
        asm64::svc(0x03),      // Signal(ev)
        movz(0, 0, 0),         // x0 = 0
        asm64::svc(0x00),      // Exit(0)
    };
    const u32 prog_b[]{
        movz(1, 0x2, 2),
        add_imm(1, 1, 0x600),
        ldr_imm(0, 1, 0xC0),   // x0 = ev_handle
        movz(1, 0, 0),         // x1 = 0（无限等待）
        asm64::svc(0x04),      // Wait(ev)
        movz(0, 0, 0),
        asm64::svc(0x00),      // Exit(0)
    };
    const u32 prog_c[]{
        movz(0, 0x2, 2),
        add_imm(0, 0, 0x400),  // x0 = 服务名指针
        asm64::svc(0x0F),      // ConnectToService
        movz(1, 0x2, 2),
        add_imm(1, 1, 0x500),  // x1 = 消息缓冲指针
        asm64::svc(0x10),      // SendSyncRequest
        ldr_imm(0, 1, 1),      // x0 = 回复 args[0]
        asm64::svc(0x00),      // Exit(42)
    };

    h.load(prog_a, sizeof(prog_a) / sizeof(prog_a[0]), kCodeBase + 0x100);
    h.load(prog_b, sizeof(prog_b) / sizeof(prog_b[0]), kCodeBase + 0x200);
    h.load(prog_c, sizeof(prog_c) / sizeof(prog_c[0]), kCodeBase + 0x300);
    WRINKLE_CHECK(h.kernel.create_thread(kCodeBase + 0x100, 1).has_value());
    WRINKLE_CHECK(h.kernel.create_thread(kCodeBase + 0x200, 2).has_value());
    WRINKLE_CHECK(h.kernel.create_thread(kCodeBase + 0x300, 1).has_value());
}

void test_record_and_replay() {
    const std::array<u64, 6> req{hle::kCmdEcho, 42, 0, 0, 0, 0};

    // 第一次运行：先挂记录器（使建线程的 Thread(Created) 事件也被记录），再建场景并运行。
    Harness record;
    TraceStore recorder;
    record.kernel.set_trace_sink(&recorder);
    build_scene(record, req);
    const auto r1 = record.kernel.run(100'000);
    WRINKLE_CHECK(r1.has_value());
    WRINKLE_CHECK(record.kernel.all_terminated());
    WRINKLE_CHECK(!recorder.lines().empty());  // 确有轨迹产出

    // 收敛性 sanity：IPC 回环与同步事件按预期发生。
    WRINKLE_CHECK_EQ(record.kernel.thread_at(2).exit_code, 42u);

    // 第二次运行：同一程序再跑，TraceVerifier 逐条比对预期轨迹。
    // 内核确定性 → 两遍轨迹逐字节一致；任何分叉都让 verifier 失败并中断运行。
    Harness replay;
    TraceVerifier verifier{recorder.lines()};
    replay.kernel.set_trace_sink(&verifier);
    build_scene(replay, req);  // 顺序与记录端一致：先挂 sink 再建线程
    const auto r2 = replay.kernel.run(100'000);
    WRINKLE_CHECK(r2.has_value());  // 回放未分叉 → 运行成功
    WRINKLE_CHECK(replay.kernel.all_terminated());
    WRINKLE_CHECK(verifier.matched());
    WRINKLE_CHECK_EQ(verifier.checked(), recorder.lines().size());
}

void test_replay_truncation() {
    const std::array<u64, 6> req{hle::kCmdEcho, 42, 0, 0, 0, 0};

    // 记录完整轨迹。
    Harness record;
    TraceStore recorder;
    record.kernel.set_trace_sink(&recorder);
    build_scene(record, req);
    WRINKLE_CHECK(record.kernel.run(100'000).has_value());
    WRINKLE_CHECK(!recorder.lines().empty());

    // 故意丢弃最后一条预期事件：回放发射更少 → matched() 必须 false（捕获截断）。
    std::vector<std::string> truncated = recorder.lines();
    truncated.pop_back();

    Harness replay;
    TraceVerifier verifier{truncated};
    replay.kernel.set_trace_sink(&verifier);
    build_scene(replay, req);
    (void)replay.kernel.run(100'000);  // 不要求跑完：verifier 会因未消费完预期而失配
    WRINKLE_CHECK(!verifier.matched());  // 即便不查 checked()，截断也应被捕获
}

void test_save_load_and_diff() {
    // 两条构造轨迹，第二条在第 1 条处篡改一条 Switch 事件。
    std::vector<std::string> a{
        "S 1 0 svc=0x0001 x0=0x0 x1=0x0 x2=0x0 x3=0x0",
        "W 1 0->1",
        "I 2 1 cmd=0x100 in=0x2A,0x0,0x0,0x0 out=0x2A,0x0,0x0,0x0 res=0x0",
        "T 3 1 st=4",
    };
    std::vector<std::string> b = a;
    b[1] = "W 1 0->2";

    const TraceDiff diverged = diff_traces(a, b);
    WRINKLE_CHECK(!diverged.identical);
    WRINKLE_CHECK_EQ(diverged.first_divergence, 1u);
    WRINKLE_CHECK_EQ(diverged.left, a[1]);
    WRINKLE_CHECK_EQ(diverged.right, b[1]);

    // 一致情形：无分叉。
    const TraceDiff same = diff_traces(a, a);
    WRINKLE_CHECK(same.identical);

    // 文件往返：save → load 应无损还原事件行。
    const char* path = "wrinkle_trace_test_tmp.txt";
    WRINKLE_CHECK(save_trace_lines(path, a).has_value());
    auto loaded = load_trace_lines(path);
    WRINKLE_CHECK(loaded.has_value());
    WRINKLE_CHECK_EQ(loaded->size(), a.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        WRINKLE_CHECK_EQ((*loaded)[i], a[i]);
    }
    std::remove(path);
}

// P2-7/P2-13：GPU/Frame 序号独立字段 + v2 格式头一次切换。
void test_trace_format_v2() {
    TraceEvent gpu{};
    gpu.kind = TraceEventKind::Gpu;
    gpu.gpu_seq = 7;
    gpu.gpu_method = 0x123;
    gpu.gpu_subchannel = 2;
    gpu.gpu_argument = 0xAB;
    const std::string gpu_line = trace_line(gpu);
    WRINKLE_CHECK(gpu_line.starts_with("G seq=7 "));
    WRINKLE_CHECK(gpu_line.find("tick=") == std::string::npos);

    TraceEvent frame{};
    frame.kind = TraceEventKind::Frame;
    frame.gpu_seq = 8;
    frame.frame_id = 9;
    frame.frame_hash = 0x1234;
    WRINKLE_CHECK(trace_line(frame).starts_with("F seq=8 "));

    TraceEvent svc{};
    svc.kind = TraceEventKind::Svc;
    svc.tick = 3;
    WRINKLE_CHECK(trace_line(svc).starts_with("S 3 "));  // 内核仍用 tick

    const char* path = "wrinkle_trace_v2_test.txt";
    const std::vector<std::string> lines{trace_line(gpu), trace_line(frame)};
    WRINKLE_CHECK(save_trace_lines(path, lines).has_value());
    auto loaded = load_trace_lines(path);
    WRINKLE_CHECK(loaded.has_value());
    WRINKLE_CHECK_EQ(loaded->size(), lines.size());
    WRINKLE_CHECK_EQ((*loaded)[0], gpu_line);
    std::remove(path);

    // v1 归档 / 无格式头：明确报错，不做双格式静默兼容。
    path = "wrinkle_trace_v1_test.txt";
    std::FILE* file = std::fopen(path, "wb");
    WRINKLE_CHECK(file != nullptr);
    std::fputs("# wrinkle-trace v1\nG 7 sub=2 m=0x123 v=0x000000AB\n", file);
    std::fclose(file);
    auto old = load_trace_lines(path);
    WRINKLE_CHECK(!old.has_value());
    WRINKLE_CHECK_EQ(old.error().code, StatusCode::InvalidArgument);
    std::remove(path);

    path = "wrinkle_trace_noheader_test.txt";
    file = std::fopen(path, "wb");
    WRINKLE_CHECK(file != nullptr);
    std::fputs("G 7 sub=2 m=0x123 v=0x000000AB\n", file);
    std::fclose(file);
    auto no_header = load_trace_lines(path);
    WRINKLE_CHECK(!no_header.has_value());
    WRINKLE_CHECK_EQ(no_header.error().code, StatusCode::InvalidArgument);
    std::remove(path);
}

}  // namespace

int run_trace_suite() {
    test_record_and_replay();
    test_trace_format_v2();
    test_save_load_and_diff();
    test_replay_truncation();
    return wrinkle::test::failure_counter();
}
