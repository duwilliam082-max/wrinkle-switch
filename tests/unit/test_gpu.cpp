// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M3 GPU 前端测试：命令字位域、提交模式状态机、子通道路由、断言式寄存器校验、
// 合成首帧（像素级 + 帧哈希）、确定性、Record/Replay、blit 状态校验；
// M3.1 增补：缩放 blit（最近邻采样）、BlockLinear swizzle（黄金偏移 + 往返 + blit 集成）。
#include "check.hpp"

#include <bit>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "backend/render_software.hpp"
#include "core/gpu/command.hpp"
#include "core/gpu/fermi_2d.hpp"
#include "core/gpu/gpu.hpp"
#include "core/gpu/macro_interpreter.hpp"
#include "core/gpu/texture/swizzle.hpp"
#include "core/kernel/trace.hpp"
#include "rhi/rhi.hpp"

namespace {

using namespace wrinkle;

constexpr u64 kRtAddr = 0x100000;         // 帧目标 @ 1 MiB（256×256，pitch 1024）
constexpr u64 kSrcAddr = 0x200000;        // 源表面 @ 2 MiB（64×64，pitch 256）
constexpr u64 kBlockSrcAddr = 0x280000;   // BlockLinear 源 @ 2.5 MiB
constexpr u64 kBlockDstAddr = 0x300000;   // BlockLinear 目标 @ 3 MiB
constexpr u32 kClearColor = 0xFF0000FFu;  // A<<24|B<<16|G<<8|R → R=0xFF（红）
constexpr u32 kSrcColor = 0xFF00FF00u;    // G=0xFF（绿）
constexpr u32 kPoison = 0xDEADBEEFu;      // 读失败时的哨兵值（value_or 防解引用 UB）

/// Status → StatusCode（避免对有值的 expected 调 error() 的未定义行为）。
[[nodiscard]] StatusCode code_of(const Status& status) noexcept {
    return status.has_value() ? StatusCode::Ok : status.error().code;
}

/// 标准命令流的可调配置：绑定 Fermi2D → 配置双表面 → SrcCopy → dst 矩形 → 触发 blit。
struct BlitConfig {
    u32 operation{gpu::fermi::kOperationSrcCopy};
    u32 surface_format{gpu::fermi::kRtFormatRgba8Unorm};
    u64 step_x{1ULL << 32};  // 32.32 定点缩放步长（默认 1:1）
    u64 step_y{1ULL << 32};
    // dst 表面（默认 = 帧目标：256×256 Pitch @ 1 MiB）
    u64 dst_addr{kRtAddr};
    u32 dst_width{256};
    u32 dst_height{256};
    u32 dst_pitch{1024};
    u32 dst_layout_reg{gpu::fermi::kLayoutPitch};
    u32 dst_block_size{0};
    // src 表面（默认 = 64×64 Pitch @ 2 MiB）
    u64 src_addr{kSrcAddr};
    u32 src_width{64};
    u32 src_height{64};
    u32 src_pitch{256};
    u32 src_layout_reg{gpu::fermi::kLayoutPitch};
    u32 src_block_size{0};
    // dst 矩形（src 采样窗口名义尺寸与其一致；实际采样范围由 step 决定）
    s32 dst_x{32};
    s32 dst_y{32};
    u32 dst_w{64};
    u32 dst_h{64};
    s32 src_x{0};
    s32 src_y{0};
};

std::vector<u32> make_command_list(const BlitConfig& config = {}) {
    std::vector<u32> commands;
    const auto push_increasing = [&commands](u32 method, u32 sub,
                                             std::initializer_list<u32> data) {
        commands.push_back(gpu::CommandWord::encode(
                gpu::SubmissionMode::Increasing, method, sub, static_cast<u32>(data.size())));
        for (u32 word : data) {
            commands.push_back(word);
        }
    };
    const auto lo_word = [](u64 value) { return static_cast<u32>(value & 0xFFFFFFFFu); };
    const auto hi_word = [](u64 value) { return static_cast<u32>(value >> 32); };

    // 绑定必须走 Increasing+数据字：Inline 参数域只有 13 位，装不下 16 位引擎类号。
    push_increasing(gpu::puller::kBindObject, 1, {gpu::engine_class::kFermi2D});
    // dst 表面（format / layout / block_size / depth / layer / pitch / w / h / addr）。
    push_increasing(gpu::fermi::kRegDstFormat, 1,
                    {config.surface_format, config.dst_layout_reg, config.dst_block_size, 1, 0,
                     config.dst_pitch, config.dst_width, config.dst_height,
                     hi_word(config.dst_addr), lo_word(config.dst_addr)});
    // src 表面。
    push_increasing(gpu::fermi::kRegSrcFormat, 1,
                    {config.surface_format, config.src_layout_reg, config.src_block_size, 1, 0,
                     config.src_pitch, config.src_width, config.src_height,
                     hi_word(config.src_addr), lo_word(config.src_addr)});
    // operation = SrcCopy（小参数走 Inline，顺带覆盖该模式）。
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::fermi::kRegOperation, 1, config.operation));
    // dst 矩形。
    push_increasing(gpu::fermi::kRegPfmDstX0, 1,
                    {static_cast<u32>(config.dst_x), static_cast<u32>(config.dst_y),
                     config.dst_w, config.dst_h});
    // 缩放步长（32.32：lo + hi 两字）。
    push_increasing(gpu::fermi::kRegPfmDuDx, 1, {lo_word(config.step_x), hi_word(config.step_x)});
    push_increasing(gpu::fermi::kRegPfmDvDy, 1, {lo_word(config.step_y), hi_word(config.step_y)});
    // src 采样原点（32.32：整数部分在高字）。
    push_increasing(gpu::fermi::kRegPfmSrcX0, 1, {0, static_cast<u32>(config.src_x)});
    push_increasing(gpu::fermi::kRegPfmSrcY0, 1, {0, static_cast<u32>(config.src_y)});
    return commands;
}

/// 测试脚手架：独立显存 + 软件后端 + GPU 前端 + 可选轨迹记录。
struct GpuHarness {
    gpu::Memory memory;
    render::SoftwareBackend backend;
    gpu::Gpu gpu;
    TraceStore store;

    explicit GpuHarness(u32 clear = kClearColor, bool trace_on = false)
            : backend{memory}, gpu{memory} {
        (void)gpu.bind_backend(backend);
        rhi::SurfaceDesc render_target{};
        render_target.addr = kRtAddr;
        render_target.width = 256;
        render_target.height = 256;
        render_target.pitch = 1024;
        render_target.format = rhi::Format::Rgba8Unorm;
        (void)gpu.set_render_target(render_target);
        gpu.set_clear_color(clear);
        (void)memory.fill32(kSrcAddr, 64 * 64, kSrcColor);
        if (trace_on) {
            gpu.set_trace_sink(&store);
        }
    }

    /// 像素读（value_or 防解引用 UB）。
    [[nodiscard]] u32 pixel(u64 addr) const noexcept { return memory.read32(addr).value_or(kPoison); }
};

// ---- 1. 命令字位域事实 ----
void test_command_word_codec() {
    const u32 raw = gpu::CommandWord::encode(gpu::SubmissionMode::Increasing, 0x86, 1, 10);
    WRINKLE_CHECK_EQ(gpu::CommandWord::method(raw), 0x86u);
    WRINKLE_CHECK_EQ(gpu::CommandWord::subchannel(raw), 1u);
    WRINKLE_CHECK_EQ(gpu::CommandWord::count(raw), 10u);
    WRINKLE_CHECK(gpu::CommandWord::mode(raw) == gpu::SubmissionMode::Increasing);
    // 位级事实：mode bits 29:31、count bits 16:28、subchannel bits 13:15、method bits 0:12。
    WRINKLE_CHECK_EQ(raw, (1u << 29) | (10u << 16) | (1u << 13) | 0x86u);

    // Inline 模式：count 位域即数据参数。
    const u32 inline_word = gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0xAB, 1, 3);
    WRINKLE_CHECK_EQ(gpu::CommandWord::count(inline_word), 3u);
    WRINKLE_CHECK(gpu::CommandWord::mode(inline_word) == gpu::SubmissionMode::Inline);

    // 各字段最大值的编码往返。
    const u32 max_word =
        gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, 0x1FFF, 7, 0x1FFF);
    WRINKLE_CHECK_EQ(gpu::CommandWord::method(max_word), 0x1FFFu);
    WRINKLE_CHECK_EQ(gpu::CommandWord::subchannel(max_word), 7u);
    WRINKLE_CHECK_EQ(gpu::CommandWord::count(max_word), 0x1FFFu);
}

// ---- 2. 提交模式状态机（经轨迹观测方法号序列） ----
void test_submission_modes() {
    GpuHarness harness{kClearColor, false};
    // 先绑定子通道（不记录），再开启记录——模式测试只观测后续数据字。
    const std::vector<u32> bind{
        gpu::CommandWord::encode(gpu::SubmissionMode::Increasing, gpu::puller::kBindObject, 1, 1),
        gpu::engine_class::kFermi2D};
    (void)harness.gpu.submit_command_list(bind);
    harness.gpu.set_trace_sink(&harness.store);

    // Increasing：method 0x86 起，连续 3 个寄存器 0x86/0x87/0x88。
    const std::vector<u32> increasing{
        gpu::CommandWord::encode(gpu::SubmissionMode::Increasing, 0x86, 1, 3), 11, 22, 33};
    WRINKLE_CHECK(harness.gpu.submit_command_list(increasing).has_value());
    WRINKLE_CHECK_EQ(harness.store.lines().size(), 3u);
    WRINKLE_CHECK(harness.store.lines()[0].find("m=0x086") != std::string::npos);
    WRINKLE_CHECK(harness.store.lines()[1].find("m=0x087") != std::string::npos);
    WRINKLE_CHECK(harness.store.lines()[2].find("m=0x088") != std::string::npos);

    // NonIncreasing：3 个数据字全部写同一 method。
    const std::vector<u32> non_incrementing{
        gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, 0x86, 1, 3), 11, 22, 33};
    WRINKLE_CHECK(harness.gpu.submit_command_list(non_incrementing).has_value());
    WRINKLE_CHECK_EQ(harness.store.lines().size(), 6u);
    for (std::size_t i = 3; i < 6; ++i) {
        WRINKLE_CHECK(harness.store.lines()[i].find("m=0x086") != std::string::npos);
    }
    WRINKLE_CHECK_EQ(harness.gpu.fermi_2d().reg(0x86), 33u);  // 末次写入生效

    // IncreaseOnce：首个数据字后 method+1，其余写同一 method。
    const std::vector<u32> increase_once{
        gpu::CommandWord::encode(gpu::SubmissionMode::IncreaseOnce, 0x86, 1, 3), 11, 22, 33};
    WRINKLE_CHECK(harness.gpu.submit_command_list(increase_once).has_value());
    WRINKLE_CHECK_EQ(harness.store.lines().size(), 9u);
    WRINKLE_CHECK(harness.store.lines()[6].find("m=0x086") != std::string::npos);
    WRINKLE_CHECK(harness.store.lines()[7].find("m=0x087") != std::string::npos);
    WRINKLE_CHECK(harness.store.lines()[8].find("m=0x087") != std::string::npos);

    // Inline：单命令字即完成一次方法调用。
    const std::vector<u32> inline_call{
        gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0x86, 1, 42)};
    WRINKLE_CHECK(harness.gpu.submit_command_list(inline_call).has_value());
    WRINKLE_CHECK_EQ(harness.store.lines().size(), 10u);
    WRINKLE_CHECK(harness.store.lines()[9].find("m=0x086") != std::string::npos);
    WRINKLE_CHECK(harness.store.lines()[9].find("v=0x0000002A") != std::string::npos);

    // 传统模式（0/2）：现代流不出现，按参考行为跳过整字。
    const std::vector<u32> old_mode{
        gpu::CommandWord::encode(gpu::SubmissionMode::IncreasingOld, 0x86, 1, 3)};
    WRINKLE_CHECK(harness.gpu.submit_command_list(old_mode).has_value());
    WRINKLE_CHECK_EQ(harness.store.lines().size(), 10u);
}

// ---- 3. 子通道绑定与路由 ----
void test_subchannel_binding() {
    // 绑定 Fermi2D 后引擎寄存器写生效。
    {
        GpuHarness harness;
        const std::vector<u32> bind{gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                            gpu::puller::kBindObject, 1, 1),
                                    gpu::engine_class::kFermi2D};
        WRINKLE_CHECK(harness.gpu.submit_command_list(bind).has_value());
        WRINKLE_CHECK_EQ(harness.gpu.bound_engine(1), gpu::engine_class::kFermi2D);
        const std::vector<u32> write{
            gpu::CommandWord::encode(gpu::SubmissionMode::Inline, gpu::fermi::kRegDstWidth, 1, 777)};
        WRINKLE_CHECK(harness.gpu.submit_command_list(write).has_value());
        WRINKLE_CHECK_EQ(harness.gpu.fermi_2d().reg(gpu::fermi::kRegDstWidth), 777u);
    }
    // 未绑定的子通道 → Unsupported（断言式，不静默丢弃）。
    {
        GpuHarness harness;
        const std::vector<u32> write{gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                             gpu::fermi::kRegDstWidth, 2, 1)};
        const Status result = harness.gpu.submit_command_list(write);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 未知 puller 方法 → OutOfRange。
    {
        GpuHarness harness;
        const std::vector<u32> call{
            gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0x25, 0, 1)};
        const Status result = harness.gpu.submit_command_list(call);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 绑定未实现的引擎类（DMA Copy 属后续切片）→ Unsupported。
    {
        GpuHarness harness;
        const std::vector<u32> bind{gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                            gpu::puller::kBindObject, 1, 1),
                                    gpu::engine_class::kMaxwellDmaCopy};
        WRINKLE_CHECK(harness.gpu.submit_command_list(bind).has_value());
        const std::vector<u32> write{
            gpu::CommandWord::encode(gpu::SubmissionMode::Inline, gpu::fermi::kRegDstWidth, 1, 1)};
        const Status result = harness.gpu.submit_command_list(write);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
}

// ---- 4. 断言式寄存器校验 ----
void test_fermi_register_validation() {
    // 未知寄存器（语义表之外）→ OutOfRange。
    {
        GpuHarness harness;
        const std::vector<u32> bind{gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                            gpu::puller::kBindObject, 1, 1),
                                    gpu::engine_class::kFermi2D};
        (void)harness.gpu.submit_command_list(bind);
        const std::vector<u32> write{
            gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0x11, 1, 1)};
        const Status result = harness.gpu.submit_command_list(write);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 超出寄存器文件（≥ 0x258）→ OutOfRange。
    {
        GpuHarness harness;
        const std::vector<u32> bind{gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                            gpu::puller::kBindObject, 1, 1),
                                    gpu::engine_class::kFermi2D};
        (void)harness.gpu.submit_command_list(bind);
        const std::vector<u32> write{
            gpu::CommandWord::encode(gpu::SubmissionMode::Inline, gpu::fermi::kNumRegisters, 1, 1)};
        const Status result = harness.gpu.submit_command_list(write);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
}

// ---- 5. 合成首帧：像素级验收 ----
void test_synthetic_first_frame() {
    GpuHarness harness;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_command_list()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK(harness.gpu.has_frame_hash());
    WRINKLE_CHECK_EQ(harness.gpu.frame_count(), 1u);

    // 块内 = 源色；块外 = 清屏色（含边界两侧各取一点）。
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 32ULL * 1024 + 32ULL * 4), kSrcColor);  // (32,32)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 95ULL * 1024 + 95ULL * 4), kSrcColor);  // (95,95)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kClearColor);                           // (0,0)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 31ULL * 1024 + 31ULL * 4), kClearColor);  // (31,31)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 96ULL * 1024 + 96ULL * 4), kClearColor);  // (96,96)

    // 软件后端计数：一次 submit（Clear+Blit 两条命令）、一次 present。
    WRINKLE_CHECK_EQ(harness.backend.submit_count(), 1u);
    WRINKLE_CHECK_EQ(harness.backend.executed_command_count(), 2u);
    WRINKLE_CHECK_EQ(harness.backend.present_count(), 1u);
}

// ---- 6. 确定性：同输入必得同帧 ----
void test_frame_determinism() {
    GpuHarness first;
    WRINKLE_CHECK(first.gpu.submit_command_list(make_command_list()).has_value());
    WRINKLE_CHECK(first.gpu.tick(1).has_value());

    GpuHarness second;
    WRINKLE_CHECK(second.gpu.submit_command_list(make_command_list()).has_value());
    WRINKLE_CHECK(second.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(second.gpu.last_frame_hash(), first.gpu.last_frame_hash());

    // 输入分叉（清屏色不同）→ 帧哈希必须不同。
    GpuHarness divergent{0xFF112233u};
    WRINKLE_CHECK(divergent.gpu.submit_command_list(make_command_list()).has_value());
    WRINKLE_CHECK(divergent.gpu.tick(1).has_value());
    WRINKLE_CHECK(divergent.gpu.last_frame_hash() != first.gpu.last_frame_hash());

    // 第二帧（无新命令）：纯清屏 → 哈希变化，且 blit 块回到清屏色。
    WRINKLE_CHECK(first.gpu.tick(2).has_value());
    WRINKLE_CHECK(first.gpu.last_frame_hash() != second.gpu.last_frame_hash());
    WRINKLE_CHECK_EQ(first.pixel(kRtAddr + 32ULL * 1024 + 32ULL * 4), kClearColor);
    WRINKLE_CHECK_EQ(first.gpu.frame_count(), 2u);
    WRINKLE_CHECK_EQ(first.backend.executed_command_count(), 3u);  // Clear+Blit + Clear
}

// ---- 7. GPU 事件接入 Record/Replay ----
void test_gpu_trace_record_replay() {
    // 录制：完整命令流 = 34 条 G（绑定 1 + dst 10 + src 10 + operation 1 + 矩形 4 +
    // 导数 4 + 源坐标 4）+ 1 条 F（帧哈希）。
    GpuHarness recorder{kClearColor, true};
    WRINKLE_CHECK(recorder.gpu.submit_command_list(make_command_list()).has_value());
    WRINKLE_CHECK(recorder.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(recorder.store.lines().size(), std::size_t{35});

    // 回放：同输入必产生逐行一致的轨迹。
    GpuHarness replay;
    TraceVerifier verifier{recorder.store.lines()};
    replay.gpu.set_trace_sink(&verifier);
    WRINKLE_CHECK(replay.gpu.submit_command_list(make_command_list()).has_value());
    WRINKLE_CHECK(replay.gpu.tick(1).has_value());
    WRINKLE_CHECK(verifier.matched());
    WRINKLE_CHECK_EQ(verifier.checked(), std::size_t{35});

    // 篡改检测：清屏色不同 → Frame 哈希行分叉，回放失败。
    GpuHarness tampered{0xFF112233u};
    TraceVerifier mismatch{recorder.store.lines()};
    tampered.gpu.set_trace_sink(&mismatch);
    (void)tampered.gpu.submit_command_list(make_command_list());
    (void)tampered.gpu.tick(1);
    WRINKLE_CHECK(!mismatch.matched());
}

// ---- 8. blit 状态校验：偏离 v0.5 语义子集即显式报错 ----
void test_blit_state_validation() {
    // operation = Blend（≠ SrcCopy）。
    {
        GpuHarness harness;
        BlitConfig config;
        config.operation = 2;
        const Status result = harness.gpu.submit_command_list(make_command_list(config));
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 表面格式非 RGBA8。
    {
        GpuHarness harness;
        BlitConfig config;
        config.surface_format = 0x01;
        const Status result = harness.gpu.submit_command_list(make_command_list(config));
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 零缩放步长（du=dv=0 → 无穷放大，显式拒绝）。
    {
        GpuHarness harness;
        BlitConfig config;
        config.step_x = 0;
        config.step_y = 0;
        const Status result = harness.gpu.submit_command_list(make_command_list(config));
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 未知 layout 寄存器值。
    {
        GpuHarness harness;
        BlitConfig config;
        config.src_layout_reg = 2;
        const Status result = harness.gpu.submit_command_list(make_command_list(config));
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
}

// ---- 9. 缩放 blit：最近邻采样（M3.1） ----
void test_scaled_blit() {
    GpuHarness harness;
    // 左右双色源：左半 A、右半 B（32 像素分界）。
    constexpr u32 kColorA = 0xFF112233u;
    constexpr u32 kColorB = 0xFF445566u;
    for (u32 y = 0; y < 64; ++y) {
        (void)harness.memory.fill32(kSrcAddr + y * 256u, 32, kColorA);
        (void)harness.memory.fill32(kSrcAddr + y * 256u + 32u * 4, 32, kColorB);
    }

    // 2× 下采样（step = 2<<32）：dst 32×32 @ (16,16)；采样 x = 2*col。
    BlitConfig down;
    down.step_x = 2ULL << 32;
    down.step_y = 2ULL << 32;
    down.dst_x = 16;
    down.dst_y = 16;
    down.dst_w = 32;
    down.dst_h = 32;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_command_list(down)).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 16ULL * 1024 + 16ULL * 4), kColorA);  // col 0 → 采样 0
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 16ULL * 1024 + 31ULL * 4), kColorA);  // col 15 → 采样 30
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 16ULL * 1024 + 32ULL * 4), kColorB);  // col 16 → 采样 32
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 47ULL * 1024 + 47ULL * 4), kColorB);  // col 31 → 采样 62

    // 2× 上采样（step = 1<<31）：dst 128×128 @ (64,16)；采样 x = col/2。
    BlitConfig up;
    up.step_x = 1ULL << 31;
    up.step_y = 1ULL << 31;
    up.dst_x = 64;
    up.dst_y = 16;
    up.dst_w = 128;
    up.dst_h = 128;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_command_list(up)).has_value());
    WRINKLE_CHECK(harness.gpu.tick(2).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 16ULL * 1024 + 64ULL * 4), kColorA);    // col 0 → 采样 0
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 16ULL * 1024 + 127ULL * 4), kColorA);  // col 63 → 采样 31
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 16ULL * 1024 + 128ULL * 4), kColorB);  // col 64 → 采样 32
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 143ULL * 1024 + 191ULL * 4), kColorB);  // col 127 → 采样 63

    // 采样越界（step=3、dst 32 → 采样 0..93 超出 64 宽源）→ 后端执行期 OutOfRange。
    {
        GpuHarness overshoot;
        BlitConfig bad;
        bad.step_x = 3ULL << 32;
        bad.step_y = 3ULL << 32;
        bad.dst_w = 32;
        bad.dst_h = 32;
        WRINKLE_CHECK(overshoot.gpu.submit_command_list(make_command_list(bad)).has_value());
        const Status result = overshoot.gpu.tick(1);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
}

// ---- 10. BlockLinear swizzle：黄金偏移 + 往返（M3.1） ----
void test_block_linear_swizzle() {
    using gpu::texture::block_linear_offset;
    // 黄金偏移（w=16, bpp=4, bh=0：stride=64B，gobs_in_x=1）。
    WRINKLE_CHECK_EQ(block_linear_offset(0, 0, 16, 4, 0), 0ULL);
    WRINKLE_CHECK_EQ(block_linear_offset(1, 0, 16, 4, 0), 4ULL);
    WRINKLE_CHECK_EQ(block_linear_offset(4, 0, 16, 4, 0), 32ULL);    // x=16B → 地址位 5
    WRINKLE_CHECK_EQ(block_linear_offset(8, 0, 16, 4, 0), 256ULL);   // x=32B → 地址位 8
    WRINKLE_CHECK_EQ(block_linear_offset(0, 1, 16, 4, 0), 16ULL);    // y=1 → 地址位 4
    WRINKLE_CHECK_EQ(block_linear_offset(0, 8, 16, 4, 0), 512ULL);   // 下一 GOB 行
    // 位散布事实（pdep 锚点）。
    WRINKLE_CHECK_EQ(gpu::texture::pdep(0b100000ULL, gpu::texture::kSwizzleXBits), 256ULL);
    WRINKLE_CHECK_EQ(gpu::texture::pdep(1ULL, gpu::texture::kSwizzleYBits), 16ULL);

    // 尺寸事实：16×16 RGBA8 bh=0 → stride=64B（1 GOB 宽）× 2 GOB 行 = 1024B。
    WRINKLE_CHECK_EQ(gpu::texture::block_linear_size(16, 16, 4, 0), 1024ULL);

    // 往返（GOB 对齐尺寸 16×16）。
    std::vector<u32> pattern(16 * 16);
    for (u32 i = 0; i < pattern.size(); ++i) {
        pattern[i] = 0xFF000000u | i;
    }
    std::vector<std::byte> block(
        static_cast<std::size_t>(gpu::texture::block_linear_size(16, 16, 4, 0)));
    std::vector<std::byte> roundtrip(16 * 16 * 4);
    WRINKLE_CHECK(gpu::texture::swizzle_image(block, std::as_bytes(std::span<const u32>{pattern}),
                                              16, 16, 4, 0)
                      .has_value());
    WRINKLE_CHECK(gpu::texture::unswizzle_image(roundtrip, block, 16, 16, 4, 0).has_value());
    WRINKLE_CHECK(std::memcmp(roundtrip.data(), pattern.data(), pattern.size() * 4) == 0);

    // 往返（非 GOB 对齐尺寸 65×7、bh=2）。
    std::vector<std::byte> unaligned(65 * 7 * 4);
    for (u32 i = 0; i < unaligned.size(); ++i) {
        unaligned[i] = static_cast<std::byte>(i % 251);
    }
    std::vector<std::byte> block2(
        static_cast<std::size_t>(gpu::texture::block_linear_size(65, 7, 4, 2)));
    std::vector<std::byte> roundtrip2(65 * 7 * 4);
    WRINKLE_CHECK(gpu::texture::swizzle_image(block2, unaligned, 65, 7, 4, 2).has_value());
    WRINKLE_CHECK(gpu::texture::unswizzle_image(roundtrip2, block2, 65, 7, 4, 2).has_value());
    WRINKLE_CHECK(std::memcmp(roundtrip2.data(), unaligned.data(), unaligned.size()) == 0);

    // 尺寸不匹配 → InvalidArgument。
    WRINKLE_CHECK(!gpu::texture::swizzle_image(block, unaligned, 65, 7, 4, 2).has_value());

    // block_size 寄存器解码：正常值 / block_width≠0 / block_depth≠0 / bh 越界。
    WRINKLE_CHECK_EQ(gpu::texture::decode_block_size(0).value_or(0xFFu), 0u);
    WRINKLE_CHECK_EQ(gpu::texture::decode_block_size(0x50).value_or(0xFFu), 5u);   // bh=5（32 GOB）
    WRINKLE_CHECK(!gpu::texture::decode_block_size(0x1).has_value());              // block_width=1
    WRINKLE_CHECK(!gpu::texture::decode_block_size(0x60).has_value());             // bh=6 越界
    WRINKLE_CHECK(!gpu::texture::decode_block_size(0x100).has_value());            // block_depth=1
}

// ---- 11. BlockLinear blit 集成：block→pitch 与 block→block（M3.1） ----
void test_block_linear_blit() {
    GpuHarness harness;
    // 图案源：color(x,y) = 0xFF000000 | (x<<8) | y，swizzle 进 BlockLinear 表面。
    std::vector<u32> pattern(64 * 64);
    for (u32 y = 0; y < 64; ++y) {
        for (u32 x = 0; x < 64; ++x) {
            pattern[y * 64 + x] = 0xFF000000u | (x << 8) | y;
        }
    }
    std::vector<std::byte> block(
        static_cast<std::size_t>(gpu::texture::block_linear_size(64, 64, 4, 0)));
    WRINKLE_CHECK(gpu::texture::swizzle_image(block, std::as_bytes(std::span<const u32>{pattern}),
                                              64, 64, 4, 0)
                      .has_value());
    WRINKLE_CHECK(harness.memory.write(kBlockSrcAddr, block).has_value());

    // block src → pitch dst（帧目标）1:1。
    BlitConfig from_block;
    from_block.src_addr = kBlockSrcAddr;
    from_block.src_layout_reg = gpu::fermi::kLayoutBlockLinear;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_command_list(from_block)).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    for (const auto& [x, y] : std::initializer_list<std::pair<u32, u32>>{
             {0u, 0u}, {63u, 63u}, {31u, 17u}, {7u, 40u}}) {
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + (32ULL + y) * 1024 + (32ULL + x) * 4),
                         pattern[y * 64 + x]);
    }

    // block src → block dst：blit 后解交织应与原图逐字节一致。
    BlitConfig to_block;
    to_block.src_addr = kBlockSrcAddr;
    to_block.src_layout_reg = gpu::fermi::kLayoutBlockLinear;
    to_block.dst_addr = kBlockDstAddr;
    to_block.dst_width = 64;
    to_block.dst_height = 64;
    to_block.dst_layout_reg = gpu::fermi::kLayoutBlockLinear;
    to_block.dst_x = 0;  // 64×64 目标表面：矩形必须从原点起
    to_block.dst_y = 0;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_command_list(to_block)).has_value());
    WRINKLE_CHECK(harness.gpu.tick(2).has_value());
    std::vector<std::byte> block_back(block.size());
    WRINKLE_CHECK(harness.memory.read(kBlockDstAddr, block_back).has_value());
    std::vector<std::byte> linear_back(64 * 64 * 4);
    WRINKLE_CHECK(gpu::texture::unswizzle_image(linear_back, block_back, 64, 64, 4, 0).has_value());
    WRINKLE_CHECK(std::memcmp(linear_back.data(), pattern.data(), pattern.size() * 4) == 0);

    // 非法 block_size（block_width≠0）→ Unsupported。
    {
        GpuHarness bad;
        BlitConfig config;
        config.src_layout_reg = gpu::fermi::kLayoutBlockLinear;
        config.src_block_size = 0x1;
        const Status result = bad.gpu.submit_command_list(make_command_list(config));
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
}

// ---- MME（Maxwell 宏）设施：指令构造器 + 黄金程序 + 模拟宿主（M3.2）----
namespace mme = gpu::macro;

/// fixture 用指令构造器（位事实见 macro_interpreter.hpp）。
constexpr u32 mme_add_imm(mme::ResultOperation rop, u32 dst, u32 src_a, s32 imm) {
    return static_cast<u32>(mme::Operation::AddImmediate) | (static_cast<u32>(rop) << 4) |
           (dst << 8) | (src_a << 11) | ((static_cast<u32>(imm) & 0x3FFFFu) << 14);
}
constexpr u32 mme_alu(mme::AluOperation alu, mme::ResultOperation rop, u32 dst, u32 src_a,
                      u32 src_b) {
    return static_cast<u32>(mme::Operation::Alu) | (static_cast<u32>(rop) << 4) | (dst << 8) |
           (src_a << 11) | (src_b << 14) | (static_cast<u32>(alu) << 17);
}
constexpr u32 mme_branch(mme::BranchCondition cond, u32 src_a, s32 offset_words, bool annul) {
    return static_cast<u32>(mme::Operation::Branch) | (static_cast<u32>(cond) << 4) |
           (annul ? 0x20u : 0u) | (src_a << 11) |
           ((static_cast<u32>(offset_words) & 0x3FFFFu) << 14);
}
constexpr u32 mme_exit() {  // ALU Move R0 + EXIT
    return static_cast<u32>(mme::Operation::Alu) | 0x80u |
           (static_cast<u32>(mme::ResultOperation::Move) << 4);
}
constexpr u32 mme_nop() {  // ALU Move R0（写忽略）
    return static_cast<u32>(mme::Operation::Alu) |
           (static_cast<u32>(mme::ResultOperation::Move) << 4);
}

// 构造器事实锚点（与手算编码互证；锚点曾抓出两处手算错误——正是其价值）。
static_assert(mme_add_imm(mme::ResultOperation::MoveAndSetMethod, 3, 0, 0x49) == 0x00124321u);
static_assert(mme_alu(mme::AluOperation::Or, mme::ResultOperation::MoveAndSend, 1, 1, 0) ==
              0x00120940u);
static_assert(mme_branch(mme::BranchCondition::NotZero, 2, -3, false) == 0xFFFF5017u);
static_assert(mme_exit() == 0x00000090u);
static_assert(mme_nop() == 0x00000010u);

/// ExtractShiftLeftImmediate：((reg[src_b] >> reg[src_a]) & mask) << bf_dst_bit。
constexpr u32 mme_extract_shift_left_imm(mme::ResultOperation rop, u32 dst, u32 src_a,
                                         u32 src_b, u32 bf_size, u32 bf_dst_bit) {
    return static_cast<u32>(mme::Operation::ExtractShiftLeftImmediate) |
           (static_cast<u32>(rop) << 4) | (dst << 8) | (src_a << 11) | (src_b << 14) |
           (bf_size << 22) | (bf_dst_bit << 27);
}
/// ExtractShiftLeftRegister：((reg[src_b] >> bf_src_bit) & mask) << reg[src_a]。
constexpr u32 mme_extract_shift_left_reg(mme::ResultOperation rop, u32 dst, u32 src_a,
                                         u32 src_b, u32 bf_src_bit, u32 bf_size) {
    return static_cast<u32>(mme::Operation::ExtractShiftLeftRegister) |
           (static_cast<u32>(rop) << 4) | (dst << 8) | (src_a << 11) | (src_b << 14) |
           (bf_src_bit << 17) | (bf_size << 22);
}
// 编码与 Opcode 抽取器互锁（任一位域写错即编译失败）。
constexpr u32 kShiftImmProbe =
    mme_extract_shift_left_imm(mme::ResultOperation::Move, 3, 1, 2, 8, 5);
static_assert(mme::Opcode::operation(kShiftImmProbe) ==
              mme::Operation::ExtractShiftLeftImmediate);
static_assert(mme::Opcode::result_operation(kShiftImmProbe) == mme::ResultOperation::Move);
static_assert(mme::Opcode::dst(kShiftImmProbe) == 3u);
static_assert(mme::Opcode::src_a(kShiftImmProbe) == 1u);
static_assert(mme::Opcode::src_b(kShiftImmProbe) == 2u);
static_assert(mme::Opcode::bf_size(kShiftImmProbe) == 8u);
static_assert(mme::Opcode::bf_dst_bit(kShiftImmProbe) == 5u);
static_assert(mme::Opcode::bitfield_mask(kShiftImmProbe) == 0xFFu);
constexpr u32 kShiftRegProbe =
    mme_extract_shift_left_reg(mme::ResultOperation::Move, 3, 1, 2, 4, 8);
static_assert(mme::Opcode::operation(kShiftRegProbe) ==
              mme::Operation::ExtractShiftLeftRegister);
static_assert(mme::Opcode::bf_src_bit(kShiftRegProbe) == 4u);
static_assert(mme::Opcode::bitfield_mask(kShiftRegProbe) == 0xFFu);

// P0-1 硬编码黄金由编译期表达式验证（防手算移位错误）。
constexpr u32 kShiftSource = 0x12345678u;
static_assert(((kShiftSource >> (32u & 31u)) & 0xFFu) == 0x78u);
static_assert(((kShiftSource >> (40u & 31u)) & 0xFFu) == 0x56u);
static_assert(((kShiftSource >> (0xFFFFFFFFu & 31u)) & 0xFFu) == 0u);
static_assert(((kShiftSource >> 4u) & 0xFFu) == 0x67u);
static_assert((0x67u << 4u) == 0x670u);
static_assert((0x67u << (40u & 31u)) == 0x6700u);
static_assert((0x67u << (0xFFFFFFFFu & 31u)) == 0x80000000u);

/// ExtractInsert：把 src_b 的位域插入 src_a 的指定位置。
constexpr u32 mme_extract_insert(mme::ResultOperation rop, u32 dst, u32 src_a, u32 src_b,
                                 u32 bf_src_bit, u32 bf_size, u32 bf_dst_bit) {
    return static_cast<u32>(mme::Operation::ExtractInsert) |
           (static_cast<u32>(rop) << 4) | (dst << 8) | (src_a << 11) | (src_b << 14) |
           (bf_src_bit << 17) | (bf_size << 22) | (bf_dst_bit << 27);
}
/// Read：engine.macro_read(reg[src_a] + s18 立即数)。
constexpr u32 mme_read(mme::ResultOperation rop, u32 dst, u32 src_a, s32 imm) {
    return static_cast<u32>(mme::Operation::Read) | (static_cast<u32>(rop) << 4) |
           (dst << 8) | (src_a << 11) | ((static_cast<u32>(imm) & 0x3FFFFu) << 14);
}
constexpr u32 kInsertProbe =
    mme_extract_insert(mme::ResultOperation::Move, 3, 1, 2, 4, 8, 8);
static_assert(mme::Opcode::operation(kInsertProbe) == mme::Operation::ExtractInsert);
static_assert(mme::Opcode::bf_src_bit(kInsertProbe) == 4u);
static_assert(mme::Opcode::bf_size(kInsertProbe) == 8u);
static_assert(mme::Opcode::bf_dst_bit(kInsertProbe) == 8u);
constexpr u32 kReadProbe = mme_read(mme::ResultOperation::Move, 3, 0, 5);
static_assert(mme::Opcode::operation(kReadProbe) == mme::Operation::Read);
static_assert(mme::Opcode::immediate(kReadProbe) == 5);

// 补测用例的硬编码黄金（编译期表达式验证，防手算错误）。
constexpr u32 kAluA = 0xF0F0F0F0u;
constexpr u32 kAluB = 0x0F0F0F0Fu;
static_assert((kAluA - kAluB - 1u) == 0xE1E1E1E0u);          // SubBorrow（carry=false）
static_assert((kAluA ^ kAluB) == 0xFFFFFFFFu);                  // Xor
static_assert((kAluA & kAluB) == 0u);                          // And
static_assert((kAluA & ~kAluB) == kAluA);                      // AndNot
static_assert(~(kAluA & kAluB) == 0xFFFFFFFFu);                 // Nand
static_assert(((0x0000ABCDu & ~(0xFFu << 8)) |
               (((0x12345678u >> 4) & 0xFFu) << 8)) == 0x67CDu);  // ExtractInsert

/// 黄金循环程序：向方法 0x49 发送 C 个递增值（C = params[1]，起点 = params[0]）。
///   w0: IgnoreAndFetch R2 ← params[1]（计数）
///   w1: R3 = R0 + 0x49，MoveAndSetMethod（方法地址 0x49，增量 0）
///   w2: ALU Or(R1,R0) → MoveAndSend（Send R1）
///   w3: R1 = R1 + 1；w4: R2 = R2 - 1
///   w5: Branch NotZero R2 → w2（延迟槽 = w6）
///   w6: EXIT（分支延迟槽内被忽略；计数归零后真退出）；w7: EXIT 的延迟槽
constexpr u32 kMacroLoopProgram[]{
    mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
    mme_add_imm(mme::ResultOperation::MoveAndSetMethod, 3, 0, 0x49),
    mme_alu(mme::AluOperation::Or, mme::ResultOperation::MoveAndSend, 1, 1, 0),
    mme_add_imm(mme::ResultOperation::Move, 1, 1, 1),
    mme_add_imm(mme::ResultOperation::Move, 2, 2, -1),
    mme_branch(mme::BranchCondition::NotZero, 2, -3, false),
    mme_exit(),
    mme_nop(),
};

/// 解释器测试宿主：记录 Send，后备 16 个可读寄存器。
struct MockMacroHost {
    std::vector<std::pair<u32, u32>> sent;
    u32 regs[16]{};

    Status macro_send(u32 method, u32 value) noexcept {
        sent.emplace_back(method, value);
        return {};
    }
    Result<u32> macro_read(u32 method) const noexcept {
        if (method >= 16) {
            return std::unexpected(make_error(StatusCode::OutOfRange, "mock: read out of range"));
        }
        return regs[method];
    }
};

// ---- 12. MME 解释器：黄金循环程序 ----
void test_macro_interpreter_loop() {
    MockMacroHost host;
    mme::Interpreter<MockMacroHost> interp;
    const std::vector<u32> params{100, 4};  // 起点 100，发 4 次
    WRINKLE_CHECK(interp.execute(kMacroLoopProgram, 0, params, host).has_value());

    WRINKLE_CHECK_EQ(host.sent.size(), std::size_t{4});
    for (u32 i = 0; i < 4; ++i) {
        WRINKLE_CHECK_EQ(host.sent[i].first, 0x49u);
        WRINKLE_CHECK_EQ(host.sent[i].second, 100u + i);
    }
    WRINKLE_CHECK_EQ(interp.reg(1), 104u);  // R1 = 起点 + 计数
    WRINKLE_CHECK_EQ(interp.reg(2), 0u);    // 计数归零
    WRINKLE_CHECK_EQ(interp.reg(3), 0x49u);
    WRINKLE_CHECK_EQ(interp.sends(), 4u);
    // 步数 = w0,w1 + 3×(w2..w5 + w6 延迟槽) + 末轮(w2..w5，分支不 taken 无延迟槽)
    //        + w6 真退出 + w7 其延迟槽 = 2 + 15 + 4 + 2
    WRINKLE_CHECK_EQ(interp.steps(), 23u);

    // 确定性：双跑逐寄存器一致。
    MockMacroHost second_host;
    mme::Interpreter<MockMacroHost> second;
    WRINKLE_CHECK(second.execute(kMacroLoopProgram, 0, params, second_host).has_value());
    for (u32 r = 0; r < mme::kRegisterCount; ++r) {
        WRINKLE_CHECK_EQ(second.reg(r), interp.reg(r));
    }
}

// ---- 13. MME ALU：进位 / 借位语义 ----
void test_macro_alu_carry() {
    MockMacroHost host;
    mme::Interpreter<MockMacroHost> interp;
    const std::vector<u32> program{
        mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
        mme_alu(mme::AluOperation::Add, mme::ResultOperation::Move, 3, 1, 2),
        mme_alu(mme::AluOperation::AddCarry, mme::ResultOperation::Move, 4, 1, 2),
        mme_alu(mme::AluOperation::Sub, mme::ResultOperation::Move, 5, 2, 1),
        mme_exit(),
        mme_nop(),  // EXIT 的延迟槽
    };
    const std::vector<u32> params{0xFFFFFFFFu, 1u};
    WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
    // 寄存器结果链证明进位/借位语义：AddCarry 结果 = 1 依赖 Add 置位的 carry；
    // 最终 Sub 产生借位 → carry 清零。
    WRINKLE_CHECK_EQ(interp.reg(3), 0u);    // 0xFFFFFFFF + 1 = 0（回绕）
    WRINKLE_CHECK_EQ(interp.reg(4), 1u);    // 0xFFFFFFFF + 1 + carry(1) = 1
    WRINKLE_CHECK_EQ(interp.reg(5), 2u);    // 1 - 0xFFFFFFFF 回绕
    WRINKLE_CHECK(!interp.carry());         // 借位发生 → carry 清零
}

// ---- 13a. MME 移位量 UB 边界（P0-1）----
/// guest 可控 shift >= 32 曾是 UB；契约钉死为"取低 5 位"（消除 UB 且不改帧哈希锚点）。
/// params[0] → R1 = shift；w0 IgnoreAndFetch → R2 = 源值；结果写 R3 供断言。
void test_macro_shift_ub_boundaries() {
    struct Case {
        u32 shift;
        u32 imm_expected;
        u32 reg_expected;
    };
    // C0 合法值（掩码不得改变正常语义）；C1/C2/C3 越界值；C4 = Register 变体同三组。
    const std::vector<Case> cases{
        {4u, 0x67u, 0x670u},
        {32u, 0x78u, 0x67u},
        {40u, 0x56u, 0x6700u},
        {0xFFFFFFFFu, 0u, 0x80000000u},
    };
    for (const Case& item : cases) {
        {
            MockMacroHost host;
            mme::Interpreter<MockMacroHost> interp;
            const std::vector<u32> program{
                mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
                mme_extract_shift_left_imm(mme::ResultOperation::Move, 3, 1, 2, 8, 0),
                mme_exit(),
                mme_nop(),
            };
            const std::vector<u32> params{item.shift, kShiftSource};
            WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
            WRINKLE_CHECK_EQ(interp.reg(3), item.imm_expected);
        }
        {
            MockMacroHost host;
            mme::Interpreter<MockMacroHost> interp;
            const std::vector<u32> program{
                mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
                mme_extract_shift_left_reg(mme::ResultOperation::Move, 3, 1, 2, 4, 8),
                mme_exit(),
                mme_nop(),
            };
            const std::vector<u32> params{item.shift, kShiftSource};
            WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
            WRINKLE_CHECK_EQ(interp.reg(3), item.reg_expected);
        }
    }
}

// ---- 13b. MME 分支覆盖：ALU 全操作 / ExtractInsert / Read（P0-1 单文件覆盖率）----

/// ALU 的 SubBorrow / Xor / And / AndNot / Nand 五个此前未执行分支。
void test_macro_alu_operations() {
    MockMacroHost host;
    mme::Interpreter<MockMacroHost> interp;
    const std::vector<u32> program{
        mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
        mme_alu(mme::AluOperation::SubBorrow, mme::ResultOperation::Move, 3, 1, 2),
        mme_alu(mme::AluOperation::Xor, mme::ResultOperation::Move, 4, 1, 2),
        mme_alu(mme::AluOperation::And, mme::ResultOperation::Move, 5, 1, 2),
        mme_alu(mme::AluOperation::AndNot, mme::ResultOperation::Move, 6, 1, 2),
        mme_alu(mme::AluOperation::Nand, mme::ResultOperation::Move, 7, 1, 2),
        mme_exit(),
        mme_nop(),
    };
    const std::vector<u32> params{kAluA, kAluB};
    WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
    WRINKLE_CHECK_EQ(interp.reg(3), 0xE1E1E1E0u);
    WRINKLE_CHECK_EQ(interp.reg(4), 0xFFFFFFFFu);
    WRINKLE_CHECK_EQ(interp.reg(5), 0u);
    WRINKLE_CHECK_EQ(interp.reg(6), kAluA);
    WRINKLE_CHECK_EQ(interp.reg(7), 0xFFFFFFFFu);
}

/// ExtractInsert：dst[15:8] 被 (src >> 4) & 0xFF 替换，其余位保持。
void test_macro_extract_insert() {
    MockMacroHost host;
    mme::Interpreter<MockMacroHost> interp;
    const std::vector<u32> program{
        mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
        mme_extract_insert(mme::ResultOperation::Move, 3, 1, 2, 4, 8, 8),
        mme_exit(),
        mme_nop(),
    };
    const std::vector<u32> params{0x0000ABCDu, 0x12345678u};
    WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
    WRINKLE_CHECK_EQ(interp.reg(3), 0x67CDu);
}

/// Read：正常读取 + 越界错误路径（错误必须显式传播，不静默）。
void test_macro_read_operation() {
    {
        MockMacroHost host;
        host.regs[5] = 0xDEADBEEFu;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            mme_read(mme::ResultOperation::Move, 3, 0, 5),
            mme_exit(),
            mme_nop(),
        };
        const std::vector<u32> params{0u};
        WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
        WRINKLE_CHECK_EQ(interp.reg(3), 0xDEADBEEFu);
    }
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            mme_read(mme::ResultOperation::Move, 3, 0, 20),  // 20 >= host 的 16 个寄存器
            mme_exit(),
            mme_nop(),
        };
        const std::vector<u32> params{0u};
        WRINKLE_CHECK_EQ(code_of(interp.execute(program, 0, params, host)),
                         StatusCode::OutOfRange);
    }
}

// ---- 14. MME 断言式错误面 ----
void test_macro_interpreter_errors() {
    // 参数耗尽：两次 IgnoreAndFetch 但只给一个参数。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 2, 0, 0),
            mme_alu(mme::AluOperation::Add, mme::ResultOperation::IgnoreAndFetch, 3, 0, 0),
            mme_exit(),
            mme_nop(),
        };
        const std::vector<u32> params{7};
        const Status result = interp.execute(program, 0, params, host);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 延迟槽内分支 → InvalidArgument。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            mme_branch(mme::BranchCondition::NotZero, 1, 2, false),  // w0：跳 w2，延迟槽 w1
            mme_branch(mme::BranchCondition::Zero, 0, 0, false),     // w1：延迟槽内分支 → 错误
            mme_exit(),
            mme_nop(),
        };
        const std::vector<u32> params{1};
        const Status result = interp.execute(program, 0, params, host);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::InvalidArgument);
    }
    // 无效 ALU 编码（4）→ Unsupported。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            static_cast<u32>(mme::Operation::Alu) | (4u << 17) |
                (static_cast<u32>(mme::ResultOperation::Move) << 4) | (1u << 8),
            mme_exit(),
            mme_nop(),
        };
        const std::vector<u32> params{1};
        const Status result = interp.execute(program, 0, params, host);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // Unused 操作（6）→ Unsupported。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{6u, mme_exit(), mme_nop()};
        const std::vector<u32> params{1};
        const Status result = interp.execute(program, 0, params, host);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 起始偏移越界 → OutOfRange。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{mme_exit(), mme_nop()};
        const std::vector<u32> params{1};
        const Status result = interp.execute(program, 5, params, host);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 失控自旋（annul 分支跳回自身）→ Timeout。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            mme_branch(mme::BranchCondition::Zero, 0, 0, true),  // R0=0 → 恒跳回自身
            mme_exit(),
            mme_nop(),
        };
        const std::vector<u32> params{1};
        const Status result = interp.execute(program, 0, params, host);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Timeout);
    }
    // EXIT 的延迟槽确实执行：延迟槽中的 Send 生效。
    {
        MockMacroHost host;
        mme::Interpreter<MockMacroHost> interp;
        const std::vector<u32> program{
            mme_add_imm(mme::ResultOperation::MoveAndSetMethod, 2, 0, 0x49),  // 方法地址 0x49
            mme_exit(),
            mme_alu(mme::AluOperation::Or, mme::ResultOperation::MoveAndSend, 1, 1, 0),  // 延迟槽
        };
        const std::vector<u32> params{0xABCDEFu};
        WRINKLE_CHECK(interp.execute(program, 0, params, host).has_value());
        WRINKLE_CHECK_EQ(host.sent.size(), std::size_t{1});
        WRINKLE_CHECK_EQ(host.sent[0].first, 0x49u);
        WRINKLE_CHECK_EQ(host.sent[0].second, 0xABCDEFu);
    }
}

/// Maxwell3D 宏全链命令流：绑定子通道 2 → 上传黄金程序 → 绑定垫 0 → 调用宏。
std::vector<u32> make_macro_command_list(std::initializer_list<u32> macro_params) {
    std::vector<u32> commands;
    const auto push_non_increasing = [&commands](u32 method, u32 sub,
                                                  std::initializer_list<u32> data) {
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, method,
                                                    sub, static_cast<u32>(data.size())));
        for (u32 word : data) {
            commands.push_back(word);
        }
    };
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                gpu::puller::kBindObject, 2, 1));
    commands.push_back(gpu::engine_class::kMaxwell3D);
    // 上传指针归零，然后逐字上传宏程序（全部写 load_mme.instruction）。
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::maxwell::kRegLoadMmeInstrPtr, 2, 0));
    push_non_increasing(gpu::maxwell::kRegLoadMmeInstr, 2,
                        {kMacroLoopProgram[0], kMacroLoopProgram[1], kMacroLoopProgram[2],
                         kMacroLoopProgram[3], kMacroLoopProgram[4], kMacroLoopProgram[5],
                         kMacroLoopProgram[6], kMacroLoopProgram[7]});
    // 绑定游标归零，绑定垫 0 → 宏起始字 0。
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::maxwell::kRegLoadMmeStartPtr, 2, 0));
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::maxwell::kRegLoadMmeStartAddr, 2, 0));
    // 调用宏垫 0xE00：数据字即宏参数。
    push_non_increasing(0xE00, 2, macro_params);
    return commands;
}

// ---- 15. Maxwell3D 全链：上传 → 绑定 → 调用 → 宏发射进寄存器与轨迹 ----
void test_maxwell3d_macro_pipeline() {
    GpuHarness harness{kClearColor, true};
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_macro_command_list({100, 4})).has_value());

    // 宏执行：shadow_ram_control = 最后一次 Send = 100 + 4 - 1。
    WRINKLE_CHECK_EQ(harness.gpu.maxwell_3d().reg(gpu::maxwell::kRegShadowRamControl), 103u);

    // G 事件：绑定 1 + 指针 1 + 上传 8 + 游标 1 + 绑定 1 + 宏参数 2 + 宏发射 4 = 18。
    WRINKLE_CHECK_EQ(harness.store.lines().size(), std::size_t{18});
    u32 sends_seen = 0;
    for (const std::string& line : harness.store.lines()) {
        if (line.find("m=0x049") != std::string::npos) {
            ++sends_seen;
        }
    }
    WRINKLE_CHECK_EQ(sends_seen, 4u);

    // 确定性：同输入双跑轨迹逐行一致（Record/Replay）。
    GpuHarness replay;
    TraceVerifier verifier{harness.store.lines()};
    replay.gpu.set_trace_sink(&verifier);
    WRINKLE_CHECK(replay.gpu.submit_command_list(make_macro_command_list({100, 4})).has_value());
    WRINKLE_CHECK(verifier.matched());
    WRINKLE_CHECK_EQ(verifier.checked(), std::size_t{18});
}

// ---- 16. Maxwell3D 断言式校验 ----
void test_maxwell3d_validation() {
    // 未绑定的宏垫 → NotFound。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, 0xE00, 2, 1));
        commands.push_back(1u);
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::NotFound);
    }
    // 奇数宏垫（参数续写）→ Unsupported。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0xE01, 2, 1));
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 未知寄存器（表外）→ OutOfRange。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline, 0x50, 2, 1));
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 宏调用宏（Send 目标 = 宏垫）→ Unsupported。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeInstrPtr, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing,
                                                    gpu::maxwell::kRegLoadMmeInstr, 2, 4));
        // MVI R2 = R0 + 0xE00（Send 目标是宏垫）；Send R1；EXIT；延迟槽。
        commands.push_back(mme_add_imm(mme::ResultOperation::MoveAndSetMethod, 2, 0, 0xE00));
        commands.push_back(mme_alu(mme::AluOperation::Or, mme::ResultOperation::MoveAndSend, 1, 1, 0));
        commands.push_back(mme_exit());
        commands.push_back(mme_nop());
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeStartPtr, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeStartAddr, 2, 0));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, 0xE00, 2, 1));
        commands.push_back(1u);
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::Unsupported);
    }
    // 绑定起始超出已上传代码 → OutOfRange。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeStartAddr, 2, 999));
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 绑定表已满（游标预置 0x80）→ OutOfRange。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeStartPtr, 2,
                                                    gpu::maxwell::kMacroEntryCount));
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing,
                                                    gpu::maxwell::kRegLoadMmeStartAddr, 2, 1));
        commands.push_back(0u);
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
    // 宏内存耗尽（指针预置上限）→ OutOfRange。
    {
        GpuHarness harness;
        std::vector<u32> commands;
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::puller::kBindObject, 2, 1));
        commands.push_back(gpu::engine_class::kMaxwell3D);
        // 0x10000 超出 Inline 13 位参数域：走 Increasing + 数据字。
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::maxwell::kRegLoadMmeInstrPtr, 2, 1));
        commands.push_back(gpu::maxwell::kMaxMacroCodeWords);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegLoadMmeInstr, 2, 1));
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
}

// ---- 17. 3D 绘制路径 v0：三角形光栅化（M3.3）----

/// 顶点 fixture：{位置 2×f32, 颜色 RGBA8}，stride 12（属性槽 0/1 各自偏移 0/8）。
struct VertexFixture {
    float x;
    float y;
    u32 color;
};
static_assert(sizeof(VertexFixture) == 12);

constexpr u64 kVertexAddr = 0x280000;  // 顶点缓冲 @ 2.5 MiB
constexpr u32 kViewport128 = 0x43000000u;  // 128.0f 的位型（NDC [-1,1] → 屏幕 [0,256]）

void write_vertices(GpuHarness& harness, u64 addr, const std::vector<VertexFixture>& vertices) {
    std::vector<std::byte> bytes(vertices.size() * sizeof(VertexFixture));
    std::memcpy(bytes.data(), vertices.data(), bytes.size());
    (void)harness.memory.write(addr, bytes);
}

/// 绘制状态的可调配置。
struct DrawConfig {
    u32 topology{gpu::maxwell::kTopologyTriangles};
    u32 vertex_count{3};
    u32 attrib_position{(0x04u << 21) | (7u << 27)};           // 位置：2×f32 @0（流 0）
    u32 attrib_color{(8u << 7) | (0x0Au << 21) | (2u << 27)};  // 颜色：RGBA8 UNorm @8（流 0）
    u32 position_slot{0};  // 位置属性所在槽（M3.5：任意槽）
    u32 color_slot{1};     // 颜色属性所在槽
    u32 stream_layout{12u | 0x1000u};                     // 流 0：stride 12 + enable
    u32 rt_format{gpu::maxwell::kRtFormatA8R8G8B8Unorm};
    u64 vertex_addr{kVertexAddr};  // 顶点流地址（同帧多次绘制可用不同缓冲）
    // ---- 索引绘制（M3.4）：index_count ≠ 0 → 索引式 ----
    u32 index_count{0};
    u32 index_first{0};
    u32 index_format{gpu::maxwell::kIndexFormatUnsignedShort};
    // ---- 混合（M3.5）：标准 alpha 混合（Add × SrcAlpha/OneMinusSrcAlpha ×2）----
    u32 blend_enable{0};
    bool blend_gl_encoding{false};  // 用 GL 编码写寄存器（验证编码归一化）
    bool blend_per_target{false};   // 走 per_target[0] 配置路径
    // ---- 深度（M3.6）：zeta_addr ≠ 0 且 zeta_enable → 绑定深度表面 ----
    u64 zeta_addr{0};
    u32 zeta_format{gpu::maxwell::kZetaFormatZ32Float};
    u32 zeta_width{256};
    u32 zeta_height{256};
    u32 depth_test_enable{0};
    u32 depth_write{1};
    u32 depth_func{2};                 // Less（D3D 编码）
    u32 viewport_scale_z_bits{0};      // 视口 z（深度用例置 0x3F800000 = 1.0f）
    u32 viewport_translate_z_bits{0};
    // ---- 顶点着色器（M3.7）：shader_addr ≠ 0 → 绑定（pipeline 槽 1 = VertexB）----
    u64 shader_addr{0};
};

constexpr u64 kIndexAddr = 0x290000;  // 索引缓冲 @ 2.5625 MiB

/// 写入 U16 / U32 索引缓冲。
void write_indices16(GpuHarness& harness, u64 addr, std::initializer_list<u32> indices) {
    std::vector<std::byte> bytes(indices.size() * 2);
    u32 i = 0;
    for (u32 index : indices) {
        const u16 value = static_cast<u16>(index);
        std::memcpy(bytes.data() + i * 2, &value, sizeof(value));
        ++i;
    }
    (void)harness.memory.write(addr, bytes);
}
void write_indices32(GpuHarness& harness, u64 addr, std::initializer_list<u32> indices) {
    std::vector<std::byte> bytes(indices.size() * 4);
    u32 i = 0;
    for (u32 index : indices) {
        std::memcpy(bytes.data() + i * 4, &index, sizeof(index));
        ++i;
    }
    (void)harness.memory.write(addr, bytes);
}

/// 绘制状态命令流（不含触发）：rt[0] / 视口 / 属性 / 流 / 顶点范围 / 拓扑 /（索引缓冲）。
std::vector<u32> make_draw_state_commands(const DrawConfig& config = {}) {
    std::vector<u32> commands;
    const auto push_increasing = [&commands](u32 method, u32 sub,
                                              std::initializer_list<u32> data) {
        commands.push_back(gpu::CommandWord::encode(
                gpu::SubmissionMode::Increasing, method, sub, static_cast<u32>(data.size())));
        for (u32 word : data) {
            commands.push_back(word);
        }
    };
    push_increasing(gpu::puller::kBindObject, 2, {gpu::engine_class::kMaxwell3D});
    // rt[0]：RGBA8 256×256 Pitch（= 帧目标同面）。
    push_increasing(gpu::maxwell::kRegRt0AddrUpper, 2,
                    {0, static_cast<u32>(kRtAddr), 256, 256, config.rt_format});
    // 视口 0：scale/translate = 128；z 由 config 决定（深度用例置 1.0f）。
    push_increasing(gpu::maxwell::kRegViewport0ScaleX, 2,
                    {kViewport128, kViewport128, config.viewport_scale_z_bits, kViewport128,
                     kViewport128, config.viewport_translate_z_bits});
    // 属性（任意槽；编码值超 Inline 13 位参数域 → 数据字传参）。
    push_increasing(gpu::maxwell::kRegVertexAttrib0 + config.position_slot, 2,
                    {config.attrib_position});
    push_increasing(gpu::maxwell::kRegVertexAttrib0 + config.color_slot, 2, {config.attrib_color});
    // 顶点流 0：布局 + 地址。
    push_increasing(gpu::maxwell::kRegVertexStream0Layout, 2,
                    {config.stream_layout, 0, static_cast<u32>(config.vertex_addr)});
    // 顶点范围 + 拓扑。
    push_increasing(gpu::maxwell::kRegVertexBufferFirst, 2, {0, config.vertex_count});
    push_increasing(gpu::maxwell::kRegDrawBegin, 2, {config.topology});
    // 索引缓冲（start/limit 地址、format、first、count）。
    if (config.index_count != 0) {
        push_increasing(gpu::maxwell::kRegIndexBufferStartHigh, 2,
                        {0, static_cast<u32>(kIndexAddr), 0, 0, config.index_format,
                         config.index_first, config.index_count});
    }
    // 混合（标准 alpha：Add × SrcAlpha/OneMinusSrcAlpha ×2；D3D 或 GL 编码）。
    if (config.blend_enable != 0) {
        const u32 add = config.blend_gl_encoding ? 0x8006u : 0x1u;
        const u32 src_alpha = config.blend_gl_encoding ? 0x4302u : 0x5u;
        const u32 one_minus = config.blend_gl_encoding ? 0x4303u : 0x6u;
        if (config.blend_per_target) {
            commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                        gpu::maxwell::kRegBlendPerTargetEnabled, 2,
                                                        1));
            push_increasing(gpu::maxwell::kRegBlendPerTarget0ColorOp, 2, {add, src_alpha, one_minus});
            push_increasing(gpu::maxwell::kRegBlendPerTarget0AlphaOp, 2, {add, src_alpha});
            push_increasing(gpu::maxwell::kRegBlendPerTarget0AlphaDest, 2, {one_minus});
        } else {
            push_increasing(gpu::maxwell::kRegBlendColorOp, 2, {add, src_alpha, one_minus});
            push_increasing(gpu::maxwell::kRegBlendAlphaOp, 2, {add, src_alpha});
            push_increasing(gpu::maxwell::kRegBlendAlphaDest, 2, {one_minus});
        }
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0, 2, 1));
    }
    // 深度（M3.6）：zeta 表面 + 测试状态 + 清除值（1.0f 位型 0x3F800000）。
    if (config.zeta_addr != 0 || config.depth_test_enable != 0) {
        push_increasing(gpu::maxwell::kRegZetaAddrUpper, 2,
                        {0, static_cast<u32>(config.zeta_addr), config.zeta_format, 0, 0});
        push_increasing(gpu::maxwell::kRegZetaWidth, 2,
                        {config.zeta_width, config.zeta_height, 0});
        push_increasing(gpu::maxwell::kRegClearDepth, 2, {0x3F800000u});
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegZetaEnable, 2, 1));
        if (config.depth_test_enable != 0) {
            push_increasing(gpu::maxwell::kRegDepthTestFunc, 2, {config.depth_func});
            commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                        gpu::maxwell::kRegDepthTestEnable, 2, 1));
            commands.push_back(gpu::CommandWord::encode(
                    gpu::SubmissionMode::Inline, gpu::maxwell::kRegDepthWriteEnabled, 2,
                    config.depth_write));
            }
            }
            // 顶点着色器（M3.7）：program_region + pipeline 槽 1（VertexB，offset=0）。
            if (config.shader_addr != 0) {
            push_increasing(gpu::maxwell::kRegProgramRegionUpper, 2,
                            {0, static_cast<u32>(config.shader_addr)});
            push_increasing(gpu::maxwell::kRegPipeline0 + gpu::maxwell::kPipelineStride, 2,
                            {(gpu::maxwell::kShaderTypeVertexB << 4) | 1u, 0, 0, 0, 0});
            }
            return commands;
            }

/// 触发：Inline 写 draw.end = 1。
std::vector<u32> make_draw_trigger() {
    return {gpu::CommandWord::encode(gpu::SubmissionMode::Inline, gpu::maxwell::kRegDrawEnd, 2, 1)};
}

// ---- 15a. P2-4：render target 几何溢出（width*4 的 u32 回绕防护）----
void test_render_target_geometry_overflow() {
    // 回绕曾绕过校验：width=0x40000000 时 u32 乘法得 0，pitch(0) < 0 不成立，
    // set_render_target 曾返回 ok 并留下越界表面；修复后按 u64 拒绝。
    {
        GpuHarness harness;
        rhi::SurfaceDesc desc{};
        desc.addr = kRtAddr;
        desc.width = 0x40000000u;
        desc.height = 4;
        desc.pitch = 0;
        desc.format = rhi::Format::Rgba8Unorm;
        desc.layout = rhi::Layout::Pitch;
        WRINKLE_CHECK_EQ(code_of(harness.gpu.set_render_target(desc)),
                         StatusCode::InvalidArgument);
    }
    // 不溢出的极值边界：row_bytes = 0xFFFFFFFC 恰好装进 u32 pitch → 几何过，
    // 由范围校验（17 GB > 4 MiB 显存）拦截为 OutOfRange（回归：u64 比较不误伤）。
    {
        GpuHarness harness;
        rhi::SurfaceDesc desc{};
        desc.addr = kRtAddr;
        desc.width = 0x3FFFFFFFu;
        desc.height = 4;
        desc.pitch = 0xFFFFFFFCu;
        desc.format = rhi::Format::Rgba8Unorm;
        desc.layout = rhi::Layout::Pitch;
        WRINKLE_CHECK_EQ(code_of(harness.gpu.set_render_target(desc)),
                         StatusCode::OutOfRange);
    }
    // 正常回归：标准几何仍成功。
    {
        GpuHarness harness;
        rhi::SurfaceDesc desc{};
        desc.addr = kRtAddr;
        desc.width = 64;
        desc.height = 64;
        desc.pitch = 256;
        desc.format = rhi::Format::Rgba8Unorm;
        desc.layout = rhi::Layout::Pitch;
        WRINKLE_CHECK(harness.gpu.set_render_target(desc).has_value());
    }
    // maxwell_3d 构造路径：寄存器层写 width=0x40000000 → 组装时 pitch 溢出拦截。
    // 组装校验先于顶点读取，无需顶点数据即可触发。
    {
        GpuHarness harness;
        std::vector<u32> commands = make_draw_state_commands();
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Increasing,
                                                    gpu::maxwell::kRegRt0Width, 2, 1));
        commands.push_back(0x40000000u);
        WRINKLE_CHECK(harness.gpu.submit_command_list(commands).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::InvalidArgument);
    }
}

// ---- W1：后端能力协商（BlockLinear 能力差异的边界泄漏闭合）----

/// 测试替身：能力集合可配置，仅记录 submit 调用（不执行命令）。
class PitchOnlyBackend final : public IRenderBackend {
public:
    explicit PitchOnlyBackend(bool pitch = true) noexcept : pitch_{pitch} {}
    Status submit(RenderPassView) noexcept final { ++submits_; return {}; }
    Status present(u64) noexcept final { ++presents_; return {}; }
    [[nodiscard]] std::string_view backend_name() const noexcept final { return "pitch-only"; }
    [[nodiscard]] bool supports(rhi::Layout layout) const noexcept final {
        return pitch_ && layout == rhi::Layout::Pitch;
    }
    [[nodiscard]] u32 submit_count() const noexcept { return submits_; }

private:
    bool pitch_{true};
    u32 submits_{0};
    u32 presents_{0};
};

void test_backend_capability_negotiation() {
    // (1) 能力矩阵固定：新增 Layout 取值时，此用例强迫所有实现显式声明。
    {
        gpu::Memory memory;
        render::SoftwareBackend software{memory};
        WRINKLE_CHECK(software.supports(rhi::Layout::Pitch));
        WRINKLE_CHECK(software.supports(rhi::Layout::BlockLinear));
        PitchOnlyBackend limited;
        WRINKLE_CHECK(limited.supports(rhi::Layout::Pitch));
        WRINKLE_CHECK(!limited.supports(rhi::Layout::BlockLinear));
    }
    // (2) bind 期：连 Pitch 都不支持的后端立即拒绝（不等到帧循环）。
    {
        gpu::Memory memory;
        gpu::Gpu gpu{memory};
        PitchOnlyBackend no_pitch{false};
        WRINKLE_CHECK_EQ(code_of(gpu.bind_backend(no_pitch)), StatusCode::Unsupported);
    }
    // (3) 同一条 BlockLinear→Pitch blit 命令流：受限后端提交前早失败且
    //     submit 未被调用（证据：不是执行到一半才 Unsupported）。
    const auto make_block_blit = []() {
        BlitConfig config{};
        config.src_addr = kBlockSrcAddr;
        config.src_layout_reg = gpu::fermi::kLayoutBlockLinear;
        return make_command_list(config);
    };
    {
        gpu::Memory memory;
        gpu::Gpu gpu{memory};
        PitchOnlyBackend limited;
        WRINKLE_CHECK(gpu.bind_backend(limited).has_value());
        rhi::SurfaceDesc target{};
        target.addr = kRtAddr;
        target.width = 256;
        target.height = 256;
        target.pitch = 1024;
        target.format = rhi::Format::Rgba8Unorm;
        target.layout = rhi::Layout::Pitch;
        WRINKLE_CHECK(gpu.set_render_target(target).has_value());
        WRINKLE_CHECK(gpu.submit_command_list(make_block_blit()).has_value());
        WRINKLE_CHECK_EQ(code_of(gpu.tick(1)), StatusCode::Unsupported);
        WRINKLE_CHECK_EQ(limited.submit_count(), 0u);
    }
    // (4) 软件后端对同一命令流仍成功（保持原有功能不变）。
    {
        GpuHarness harness;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_block_blit()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    }
}

void test_triangle_rasterization() {
    // ---- 纯色三角形：屏幕坐标 (0,0)/(256,0)/(0,256) ----
    // 覆盖集（像素中心 + 包容规则）：px + py ≤ 255；插值恒等于顶点色（纯色）。
    constexpr u32 kSolid = 0xFF00CC66u;
    GpuHarness harness;
    write_vertices(harness, kVertexAddr,
                   {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands()).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kSolid);                                  // (0,0)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 4), kSolid);                     // (255,0) 边界含
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024), kSolid);                  // (0,255) 边界含
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kClearColor);  // (255,255) 外
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 1ULL * 1024 + 255ULL * 4), kClearColor);    // (255,1) 外
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 1ULL * 4), kClearColor);    // (1,255) 外
    WRINKLE_CHECK_EQ(harness.backend.executed_command_count(), 2u);  // Clear + DrawTriangles

    // ---- 梯度三角形：三原色顶点 R/G/B，第二帧 ----
    constexpr u32 kRed = 0xFF0000FFu;    // R=0xFF
    constexpr u32 kGreen = 0xFF00FF00u;  // G=0xFF
    constexpr u32 kBlue = 0xFFFF0000u;   // B=0xFF
    write_vertices(harness, kVertexAddr,
                   {{-1.0f, -1.0f, kRed}, {1.0f, -1.0f, kGreen}, {-1.0f, 1.0f, kBlue}});
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands()).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(2).has_value());
    // 黄金插值点 (10,10)：w0=60160/65536=0.91796875，w1=w2=2688/65536=0.041015625
    //   R = round(0.91796875×255) = 234(0xEA)；G = B = round(0.041015625×255) = 10(0x0A)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 10ULL * 1024 + 10ULL * 4), 0xFF0A0AEAu);
    // 黄金插值点 (100,50)：w0=26880/65536、w1=25728/65536、w2=12928/65536
    //   R = 105(0x69)、G = 100(0x64)、B = 50(0x32)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 50ULL * 1024 + 100ULL * 4), 0xFF326469u);

    // ---- 确定性：双栈同绘制 → 帧哈希一致 ----
    GpuHarness twin;
    write_vertices(twin, kVertexAddr,
                   {{-1.0f, -1.0f, kRed}, {1.0f, -1.0f, kGreen}, {-1.0f, 1.0f, kBlue}});
    WRINKLE_CHECK(twin.gpu.submit_command_list(make_draw_state_commands()).has_value());
    WRINKLE_CHECK(twin.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(twin.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(twin.gpu.last_frame_hash(), harness.gpu.last_frame_hash());
}

void test_triangle_degenerate() {
    // 退化三角形（三点重合，面积 0）：合法无操作，不覆盖任何像素。
    GpuHarness harness;
    constexpr u32 kSolid = 0xFF00CC66u;
    write_vertices(harness, kVertexAddr,
                   {{0.25f, 0.25f, kSolid}, {0.25f, 0.25f, kSolid}, {0.25f, 0.25f, kSolid}});
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands()).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kClearColor);  // 全帧清屏色
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 128ULL * 1024 + 128ULL * 4), kClearColor);
}

void test_draw_validation() {
    // 拓扑非三角形族（Points）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr, {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u},
                                              {-1, 1, 0xFF0000FFu}});
        DrawConfig config;
        config.topology = 0x0;  // Points（M3.4 起支持 Triangles/Strip/Fan 三种）
        const Status result =
            harness.gpu.submit_command_list(make_draw_state_commands(config));
        WRINKLE_CHECK(result.has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 顶点数非 3 的倍数 → InvalidArgument。
    {
        GpuHarness harness;
        DrawConfig config;
        config.vertex_count = 4;
        const Status result = harness.gpu.submit_command_list(make_draw_state_commands(config));
        WRINKLE_CHECK(result.has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::InvalidArgument);
    }
    // 位置属性格式错误（非 2×f32）→ Unsupported。
    {
        GpuHarness harness;
        DrawConfig config;
        config.attrib_position = (0x0Au << 21) | (7u << 27);  // R8G8B8A8 而非 R32_G32
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 顶点流未启用 → Unsupported。
    {
        GpuHarness harness;
        DrawConfig config;
        config.stream_layout = 12u;  // 无 enable 位
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 渲染目标格式非 RGBA8 → Unsupported。
    {
        GpuHarness harness;
        DrawConfig config;
        config.rt_format = 0x01;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 未知寄存器（blend.enable[1] 属多渲染目标，v0 未入语义表）→ OutOfRange。
    {
        GpuHarness harness;
        std::vector<u32> commands = make_draw_state_commands();
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0 + 1, 2, 0));
        const Status result = harness.gpu.submit_command_list(commands);
        WRINKLE_CHECK_EQ(code_of(result), StatusCode::OutOfRange);
    }
}

void test_draw_via_macro() {
    // 宏发射 draw.end（真实命令流形态：游戏经宏提交绘制）。
    GpuHarness harness;
    constexpr u32 kSolid = 0xFF00CC66u;
    write_vertices(harness, kVertexAddr,
                   {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});

    // 绘制状态 + 宏（Send draw.end）：MVI 方法地址 0x585；ALU Or(R1,R0) MoveAndSend。
    std::vector<u32> commands = make_draw_state_commands();
    const auto push_non_increasing = [&commands](u32 method, u32 sub,
                                                 std::initializer_list<u32> data) {
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, method,
                                                    sub, static_cast<u32>(data.size())));
        for (u32 word : data) {
            commands.push_back(word);
        }
    };
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::maxwell::kRegLoadMmeInstrPtr, 2, 0));
    push_non_increasing(gpu::maxwell::kRegLoadMmeInstr, 2,
                        {mme_add_imm(mme::ResultOperation::MoveAndSetMethod, 2, 0,
                                     gpu::maxwell::kRegDrawEnd),
                         mme_alu(mme::AluOperation::Or, mme::ResultOperation::MoveAndSend, 1, 1, 0),
                         mme_exit(), mme_nop()});
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::maxwell::kRegLoadMmeStartPtr, 2, 0));
    commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                gpu::maxwell::kRegLoadMmeStartAddr, 2, 0));
    WRINKLE_CHECK(harness.gpu.submit_command_list(commands).has_value());

    // 调用宏垫 0：参数 = draw.end 的写入值（1）——宏 Send 触发绘制。
    const std::vector<u32> invoke{
        gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing, 0xE00, 2, 1), 1u};
    WRINKLE_CHECK(harness.gpu.submit_command_list(invoke).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kSolid);                              // (0,0) 覆盖
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kClearColor);  // (255,255) 外
}

// ---- 18. 索引绘制 + 三角形带/扇（M3.4）----
void test_indexed_draw() {
    // 四顶点四边形（屏幕 (0,0)/(256,0)/(256,256)/(0,256)）+ U16 索引 {0,1,2, 0,2,3}
    // → 两个三角形拼成整屏（对角共享边两三角形均含，纯色一致）。
    constexpr u32 kSolid = 0xFF336699u;
    GpuHarness harness;
    write_vertices(harness, kVertexAddr,
                   {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid},
                    {1.0f, 1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
    write_indices16(harness, kIndexAddr, {0, 1, 2, 0, 2, 3});
    DrawConfig config;
    config.vertex_count = 4;
    config.index_count = 6;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kSolid);                                    // (0,0)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 4), kSolid);                       // (255,0)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024), kSolid);                    // (0,255)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kSolid);       // (255,255)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 128ULL * 1024 + 128ULL * 4), kSolid);       // 对角共享边

    // U32 索引 + 乱序（旋转 {2,0,1}）：索引映射与绕序归一化验收（第二帧）。
    constexpr u32 kTri = 0xFF00CC66u;
    write_vertices(harness, kVertexAddr,
                   {{-1.0f, -1.0f, kTri}, {1.0f, -1.0f, kTri}, {-1.0f, 1.0f, kTri}});
    write_indices32(harness, kIndexAddr, {2, 0, 1});
    DrawConfig u32_config;
    u32_config.vertex_count = 3;
    u32_config.index_count = 3;
    u32_config.index_format = gpu::maxwell::kIndexFormatUnsignedInt;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(u32_config)).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(2).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kTri);                                    // (0,0) 覆盖
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 1ULL * 1024 + 255ULL * 4), kClearColor);  // (255,1) 外
}

void test_strip_and_fan() {
    // 四顶点 B(0,0) C(256,0) D(0,256) E(256,256)：
    //   Strip = (B,C,D) ∪ (C,D,E) = {px+py≤255} ∪ {px+py≥256} = 整屏
    //   Fan   = (B,C,D) ∪ (B,D,E) = {px+py≤255} ∪ {px≤py}
    // 区分点 (254,252)：px>py 且 px+py≥256 → Strip 覆盖、Fan 不覆盖。
    constexpr u32 kSolid = 0xFF6699CCu;
    const std::vector<VertexFixture> quad{
        {-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}, {1.0f, 1.0f, kSolid}};

    GpuHarness strip;
    write_vertices(strip, kVertexAddr, quad);
    DrawConfig strip_config;
    strip_config.topology = gpu::maxwell::kTopologyTriangleStrip;
    strip_config.vertex_count = 4;
    WRINKLE_CHECK(strip.gpu.submit_command_list(make_draw_state_commands(strip_config)).has_value());
    WRINKLE_CHECK(strip.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(strip.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(strip.pixel(kRtAddr), kSolid);                                  // (0,0) 三角 1
    WRINKLE_CHECK_EQ(strip.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kSolid);     // (255,255) 三角 2
    WRINKLE_CHECK_EQ(strip.pixel(kRtAddr + 252ULL * 1024 + 254ULL * 4), kSolid);    // (254,252) 区分点

    GpuHarness fan;
    write_vertices(fan, kVertexAddr, quad);
    DrawConfig fan_config;
    fan_config.topology = gpu::maxwell::kTopologyTriangleFan;
    fan_config.vertex_count = 4;
    WRINKLE_CHECK(fan.gpu.submit_command_list(make_draw_state_commands(fan_config)).has_value());
    WRINKLE_CHECK(fan.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(fan.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(fan.pixel(kRtAddr), kSolid);                                    // (0,0) 三角 1
    WRINKLE_CHECK_EQ(fan.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kSolid);       // (255,255) 对角边含
    WRINKLE_CHECK_EQ(fan.pixel(kRtAddr + 252ULL * 1024 + 254ULL * 4), kClearColor);  // (254,252) 区分点：不覆盖
}

void test_indexed_validation() {
    // 索引格式非法（3）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u}, {-1, 1, 0xFF0000FFu}});
        write_indices16(harness, kIndexAddr, {0, 1, 2});
        DrawConfig config;
        config.index_count = 3;
        config.index_format = 3;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 索引数 < 3 → 合法无操作（不足一个图元）。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr, {{-1, -1, 0xFF00CC66u}, {1, -1, 0xFF00CC66u}});
        write_indices16(harness, kIndexAddr, {0, 1});
        DrawConfig config;
        config.index_count = 2;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kClearColor);  // 全帧清屏色
    }
    // Triangles 拓扑索引数非 3 的倍数 → InvalidArgument。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u}, {-1, 1, 0xFF0000FFu}});
        write_indices16(harness, kIndexAddr, {0, 1, 2, 0});
        DrawConfig config;
        config.index_count = 4;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::InvalidArgument);
    }
    // 索引值越界（U32 巨索引 → 顶点地址超出显存）→ 提交成功、执行期报错。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u}, {-1, 1, 0xFF0000FFu}});
        write_indices32(harness, kIndexAddr, {0, 1, 0x100000});
        DrawConfig config;
        config.index_count = 3;
        config.index_format = gpu::maxwell::kIndexFormatUnsignedInt;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        const Status frame = harness.gpu.tick(1);
        WRINKLE_CHECK_EQ(code_of(frame), StatusCode::OutOfRange);
    }
}

// ---- 19. 任意属性槽绑定（M3.5）----
void test_attrib_arbitrary_slots() {
    // 位置在槽 7、颜色在槽 19（槽 0/1 留空 = Invalid）→ 覆盖集与固定槽完全一致。
    constexpr u32 kSolid = 0xFF00CC66u;
    GpuHarness harness;
    write_vertices(harness, kVertexAddr,
                   {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
    DrawConfig config;
    config.position_slot = 7;
    config.color_slot = 19;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kSolid);                                  // (0,0)
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kClearColor);  // (255,255) 外
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 64ULL * 1024 + 64ULL * 4), kSolid);        // (64,64) 内部
}

void test_attrib_scan_validation() {
    // 双位置属性（颜色槽也写成位置编码）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr, {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u},
                                              {-1, 1, 0xFF0000FFu}});
        DrawConfig config;
        config.attrib_color = config.attrib_position;  // 槽 1 也是 2×f32
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 无颜色属性（颜色槽写 Invalid=0）→ Unsupported。
    {
        GpuHarness harness;
        DrawConfig config;
        config.attrib_color = 0;  // 未用槽
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 第三活动属性（R32_Float @槽 2）→ Unsupported。
    {
        GpuHarness harness;
        std::vector<u32> commands = make_draw_state_commands();
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::NonIncreasing,
                                                    gpu::maxwell::kRegVertexAttrib0 + 2, 2, 1));
        commands.push_back((0x12u << 21) | (7u << 27));  // R32 + Float
        WRINKLE_CHECK(harness.gpu.submit_command_list(commands).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 属性绑定非零流（buffer 字段 = 1）→ Unsupported。
    {
        GpuHarness harness;
        DrawConfig config;
        config.attrib_color = 1u | (8u << 7) | (0x0Au << 21) | (2u << 27);  // 流 1
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
}

// ---- 20. Alpha 混合（M3.5）----
void test_alpha_blending() {
    // 同帧两次绘制：红（不透明，混合关）打底 → 绿（α=0x80，标准混合）覆盖同一三角形。
    // 黄金（(0,0) 处 dst=(255,0,0,255)、src=(0,255,0,128/255)，a = 128/255）：
    //   R = 0×a + 1×(1−a) = 127/255 → 127；G = 1×a + 0 → 128；
    //   A = a×a + 1×(1−a) = 0.75 → 191（alpha 因子同为 SrcAlpha/OneMinusSrcAlpha）
    //   → 像素 = 0xBF00807F；覆盖区外 = 清屏色。
    constexpr u32 kRed = 0xFF0000FFu;
    constexpr u32 kGreen80 = 0x8000FF00u;  // A=0x80
    constexpr u32 kBlended = 0xBF00807Fu;
    constexpr u64 kGreenVertexAddr = 0x281000;

    // 变体 1：D3D 编码 + 公共 blend 配置。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kRed}, {1.0f, -1.0f, kRed}, {-1.0f, 1.0f, kRed}});
        write_vertices(harness, kGreenVertexAddr,
                       {{-1.0f, -1.0f, kGreen80}, {1.0f, -1.0f, kGreen80}, {-1.0f, 1.0f, kGreen80}});
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands()).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        DrawConfig green;
        green.vertex_addr = kGreenVertexAddr;
        green.blend_enable = 1;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(green)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kBlended);                                  // (0,0)
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kClearColor);  // (255,255)
    }
    // 变体 2：GL 编码 → 归一化后同结果。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kRed}, {1.0f, -1.0f, kRed}, {-1.0f, 1.0f, kRed}});
        write_vertices(harness, kGreenVertexAddr,
                       {{-1.0f, -1.0f, kGreen80}, {1.0f, -1.0f, kGreen80}, {-1.0f, 1.0f, kGreen80}});
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands()).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        DrawConfig green;
        green.vertex_addr = kGreenVertexAddr;
        green.blend_enable = 1;
        green.blend_gl_encoding = true;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(green)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kBlended);
    }
    // 变体 3：per_target[0] 配置路径 → 同结果。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kRed}, {1.0f, -1.0f, kRed}, {-1.0f, 1.0f, kRed}});
        write_vertices(harness, kGreenVertexAddr,
                       {{-1.0f, -1.0f, kGreen80}, {1.0f, -1.0f, kGreen80}, {-1.0f, 1.0f, kGreen80}});
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands()).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        DrawConfig green;
        green.vertex_addr = kGreenVertexAddr;
        green.blend_enable = 1;
        green.blend_per_target = true;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(green)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kBlended);
    }
}

void test_blend_validation() {
    // 不支持的因子（SourceAlphaSaturate D3D=0xB）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr, {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u},
                                              {-1, 1, 0xFF0000FFu}});
        std::vector<u32> commands = make_draw_state_commands();
        commands.push_back(gpu::CommandWord::encode(
                gpu::SubmissionMode::Increasing, gpu::maxwell::kRegBlendColorOp, 2, 3));
        commands.push_back(1u);   // Add
        commands.push_back(0xBu);  // color_source = SourceAlphaSaturate（未支持）
        commands.push_back(6u);   // color_dest
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0, 2, 1));
        WRINKLE_CHECK(harness.gpu.submit_command_list(commands).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 不支持的方程（0x6 无定义编码）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr, {{-1, -1, 0xFF0000FFu}, {1, -1, 0xFF00FF00u},
                                              {-1, 1, 0xFF0000FFu}});
        std::vector<u32> commands = make_draw_state_commands();
        commands.push_back(gpu::CommandWord::encode(
                gpu::SubmissionMode::Increasing, gpu::maxwell::kRegBlendColorOp, 2, 3));
        commands.push_back(0x6u);  // color_op 未定义
        commands.push_back(5u);
        commands.push_back(6u);
        commands.push_back(gpu::CommandWord::encode(gpu::SubmissionMode::Inline,
                                                    gpu::maxwell::kRegBlendEnable0, 2, 1));
        WRINKLE_CHECK(harness.gpu.submit_command_list(commands).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
}

// ---- 21. 深度测试（M3.6）----

/// 带 Z 的顶点 fixture：{位置 4×f32, 颜色 RGBA8}，stride 20（属性偏移 0/16）。
struct VertexZFixture {
    float x;
    float y;
    float z;
    float w;
    u32 color;
};
static_assert(sizeof(VertexZFixture) == 20);

void write_vertices_z(GpuHarness& harness, u64 addr, const std::vector<VertexZFixture>& vertices) {
    std::vector<std::byte> bytes(vertices.size() * sizeof(VertexZFixture));
    std::memcpy(bytes.data(), vertices.data(), bytes.size());
    (void)harness.memory.write(addr, bytes);
}

constexpr u64 kZetaAddr = 0x310000;  // 深度表面 @ 3.0625 MiB

/// 4 分量位置 + zeta + 深度测试（Less + 写入）的绘制配置。
DrawConfig make_depth_draw(u64 vertex_addr) {
    DrawConfig config;
    config.vertex_addr = vertex_addr;
    config.attrib_position = (gpu::maxwell::kAttribSizeR32G32B32A32 << 21) |
                             (gpu::maxwell::kAttribTypeFloat << 27);
    config.attrib_color = (16u << 7) | (gpu::maxwell::kAttribSizeR8G8B8A8 << 21) |
                          (gpu::maxwell::kAttribTypeUnorm << 27);
    config.stream_layout = 20u | 0x1000u;
    config.zeta_addr = kZetaAddr;
    config.depth_test_enable = 1;
    config.depth_func = 2;  // Less（D3D 编码）
    config.viewport_scale_z_bits = 0x3F800000u;  // 1.0f（视口 z 恒等）
    return config;
}

void test_depth_test() {
    // 清深度 1.0 → 红 z=0.7 通过（Less）并写深度 → 绿 z=0.9 被拒（0.9 ≥ 0.7）
    // → 蓝 z=0.3 通过覆盖。黄金：最终像素 = 蓝；zeta(0,0) = 0.3f 位型。
    constexpr u32 kRed = 0xFF0000FFu;
    constexpr u32 kGreen = 0xFF00FF00u;
    constexpr u32 kBluePacked = 0xFFFF0000u;  // B=0xFF 蓝
    GpuHarness harness;
    write_vertices_z(harness, kVertexAddr, {{-1.0f, -1.0f, 0.7f, 1.0f, kRed},
                                            {1.0f, -1.0f, 0.7f, 1.0f, kRed},
                                            {-1.0f, 1.0f, 0.7f, 1.0f, kRed}});
    write_vertices_z(harness, 0x281000, {{-1.0f, -1.0f, 0.9f, 1.0f, kGreen},
                                         {1.0f, -1.0f, 0.9f, 1.0f, kGreen},
                                         {-1.0f, 1.0f, 0.9f, 1.0f, kGreen}});
    write_vertices_z(harness, 0x282000, {{-1.0f, -1.0f, 0.3f, 1.0f, kBluePacked},
                                         {1.0f, -1.0f, 0.3f, 1.0f, kBluePacked},
                                         {-1.0f, 1.0f, 0.3f, 1.0f, kBluePacked}});
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(make_depth_draw(kVertexAddr))).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(
                          make_draw_state_commands(make_depth_draw(0x281000))).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(
                          make_draw_state_commands(make_depth_draw(0x282000))).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(1).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kBluePacked);  // (0,0) 蓝（绿被深度拒）
    // zeta (0,0) ≈ 0.3（插值权重和 ≈1±ε，位型可能差 1-2 ulp——按小容差比较）。
    const float stored_z = std::bit_cast<float>(harness.memory.read32(kZetaAddr).value_or(0u));
    WRINKLE_CHECK(stored_z > 0.2999f && stored_z < 0.3001f);
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kClearColor);  // 覆盖区外

    // GL 编码归一化（Less_GL = 0x201）：第二帧深度已重新清除为 1.0，
    // 红 z=0.7 < 1.0 通过 → 像素变红（与 D3D 编码的 Less 语义一致）。
    DrawConfig gl_config = make_depth_draw(kVertexAddr);
    gl_config.depth_func = 0x201;
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(gl_config)).has_value());
    WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
    WRINKLE_CHECK(harness.gpu.tick(2).has_value());
    WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kRed);
}

void test_depth_validation() {
    constexpr u32 kSolid = 0xFF00CC66u;
    // 深度测试无 zeta 表面（只写 depth_test_enable，不绑定 zeta）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1, -1, kSolid}, {1, -1, kSolid}, {-1, 1, kSolid}});
        // 基础状态（无深度块）+ 手工写 depth_test_enable=1。
        DrawConfig plain;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(plain)).has_value());
        std::vector<u32> enable{
            gpu::CommandWord::encode(gpu::SubmissionMode::Inline, gpu::maxwell::kRegDepthTestEnable,
                                     2, 1)};
        WRINKLE_CHECK(harness.gpu.submit_command_list(enable).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // zeta 格式非 Z32F（Z16=0x13）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices_z(harness, kVertexAddr,
                         {{-1, -1, 0.5f, 1.0f, kSolid}, {1, -1, 0.5f, 1.0f, kSolid},
                          {-1, 1, 0.5f, 1.0f, kSolid}});
        DrawConfig config = make_depth_draw(kVertexAddr);
        config.zeta_format = 0x13;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // zeta 几何与渲染目标不一致（128×256）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices_z(harness, kVertexAddr,
                         {{-1, -1, 0.5f, 1.0f, kSolid}, {1, -1, 0.5f, 1.0f, kSolid},
                          {-1, 1, 0.5f, 1.0f, kSolid}});
        DrawConfig config = make_depth_draw(kVertexAddr);
        config.zeta_width = 128;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 2 分量位置 + 深度测试 → Unsupported（无 Z 分量）。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1, -1, kSolid}, {1, -1, kSolid}, {-1, 1, kSolid}});
        DrawConfig config = make_depth_draw(kVertexAddr);
        config.attrib_position = (gpu::maxwell::kAttribSizeR32G32 << 21) |
                                 (gpu::maxwell::kAttribTypeFloat << 27);
        config.attrib_color = (8u << 7) | (gpu::maxwell::kAttribSizeR8G8B8A8 << 21) |
                              (gpu::maxwell::kAttribTypeUnorm << 27);
        config.stream_layout = 12u | 0x1000u;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 未支持的比较编码（0x9）→ Unsupported。
    {
        GpuHarness harness;
        write_vertices_z(harness, kVertexAddr,
                         {{-1, -1, 0.5f, 1.0f, kSolid}, {1, -1, 0.5f, 1.0f, kSolid},
                          {-1, 1, 0.5f, 1.0f, kSolid}});
        DrawConfig config = make_depth_draw(kVertexAddr);
        config.depth_func = 9;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
}

// ---- 22. 顶点着色器执行（M3.7）----

/// 着色器程序 fixture 编码助手（表达式，杜绝手算错误）。
/// FADD32I：bit 59 + src_a bits 8:15 + dst bits 0:7 + imm32 bits 20:51。
constexpr u64 shader_fadd32i(u32 dst, u32 src_a, u32 imm32) {
    return (1ULL << 59) | (static_cast<u64>(src_a) << 8) | static_cast<u64>(dst) |
           (static_cast<u64>(imm32) << 20);
}
constexpr u64 shader_exit() { return 0xE30ULL << 52; }

/// 上传着色器程序（u64 指令流，小端）。
void write_shader(GpuHarness& harness, u64 addr, const std::vector<u64>& program) {
    std::vector<std::byte> bytes(program.size() * 8);
    for (u32 i = 0; i < program.size(); ++i) {
        const u32 lo = static_cast<u32>(program[i]);
        const u32 hi = static_cast<u32>(program[i] >> 32);
        std::memcpy(bytes.data() + i * 8, &lo, 4);
        std::memcpy(bytes.data() + i * 8 + 4, &hi, 4);
    }
    (void)harness.memory.write(addr, bytes);
}

constexpr u64 kShaderAddr = 0x330000;  // 着色器程序 @ 3.1875 MiB

void test_vertex_shader() {
    constexpr u32 kSolid = 0xFF00CC66u;
    // 恒等程序（仅 EXIT）：覆盖集与无着色器逐位一致。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        write_shader(harness, kShaderAddr, {shader_exit()});
        DrawConfig config;
        config.shader_addr = kShaderAddr;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kSolid);                                  // (0,0)
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 1ULL * 1024 + 255ULL * 4), kClearColor);  // (255,1) 外
    }
    // 平移程序（NDC +0.25 = 屏幕 +32px）：三角形 (0,0),(256,0),(0,256) 平移为
    // (32,32),(288,32),(32,288)——覆盖约束 x≥32、y≥32、x+y≤320。
    // (0,0) 移出（腿部约束）；(255,63) 移入（原 px+py=318>255 外）；(255,255) 仍在外。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        write_shader(harness, kShaderAddr,
                     {shader_fadd32i(1, 1, 0x3E800000u),  // R1 += 0.25f
                      shader_fadd32i(2, 2, 0x3E800000u),  // R2 += 0.25f
                      shader_exit()});
        DrawConfig config;
        config.shader_addr = kShaderAddr;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(harness.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr), kClearColor);                              // (0,0) 平移后移出
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 63ULL * 1024 + 255ULL * 4), kSolid);       // (255,63) 平移后移入
        WRINKLE_CHECK_EQ(harness.pixel(kRtAddr + 255ULL * 1024 + 255ULL * 4), kClearColor);  // (255,255) 外
    }
    // 确定性：双栈同着色器 → 帧哈希一致。
    {
        GpuHarness first;
        write_vertices(first, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        write_shader(first, kShaderAddr,
                     {shader_fadd32i(1, 1, 0x3E800000u), shader_fadd32i(2, 2, 0x3E800000u),
                      shader_exit()});
        DrawConfig config;
        config.shader_addr = kShaderAddr;
        WRINKLE_CHECK(first.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(first.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(first.gpu.tick(1).has_value());

        GpuHarness second;
        write_vertices(second, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        write_shader(second, kShaderAddr,
                     {shader_fadd32i(1, 1, 0x3E800000u), shader_fadd32i(2, 2, 0x3E800000u),
                      shader_exit()});
        WRINKLE_CHECK(second.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(second.gpu.submit_command_list(make_draw_trigger()).has_value());
        WRINKLE_CHECK(second.gpu.tick(1).has_value());
        WRINKLE_CHECK_EQ(second.gpu.last_frame_hash(), first.gpu.last_frame_hash());
    }
}

void test_vertex_shader_validation() {
    constexpr u32 kSolid = 0xFF00CC66u;
    // 非法指令编码（全零 = 未知编码）→ 执行期 Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        write_shader(harness, kShaderAddr, {0x0ULL});
        DrawConfig config;
        config.shader_addr = kShaderAddr;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_trigger()).has_value());
        const Status frame = harness.gpu.tick(1);
        WRINKLE_CHECK_EQ(code_of(frame), StatusCode::Unsupported);
    }
    // Pixel 阶段启用 → 提交期 Unsupported（v0 仅顶点阶段）。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        DrawConfig config;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        std::vector<u32> pixel_stage{gpu::CommandWord::encode(
                gpu::SubmissionMode::Inline, gpu::maxwell::kRegPipeline0, 2, (5u << 4) | 1u)};
        WRINKLE_CHECK(harness.gpu.submit_command_list(pixel_stage).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
    // 双 VertexB 槽 → Unsupported。
    {
        GpuHarness harness;
        write_vertices(harness, kVertexAddr,
                       {{-1.0f, -1.0f, kSolid}, {1.0f, -1.0f, kSolid}, {-1.0f, 1.0f, kSolid}});
        write_shader(harness, kShaderAddr, {shader_exit()});
        DrawConfig config;
        config.shader_addr = kShaderAddr;
        WRINKLE_CHECK(harness.gpu.submit_command_list(make_draw_state_commands(config)).has_value());
        std::vector<u32> duplicate{gpu::CommandWord::encode(
                gpu::SubmissionMode::Inline,
                gpu::maxwell::kRegPipeline0 + 2 * gpu::maxwell::kPipelineStride, 2,
                (gpu::maxwell::kShaderTypeVertexB << 4) | 1u)};
        WRINKLE_CHECK(harness.gpu.submit_command_list(duplicate).has_value());
        const Status trigger = harness.gpu.submit_command_list(make_draw_trigger());
        WRINKLE_CHECK_EQ(code_of(trigger), StatusCode::Unsupported);
    }
}

}  // namespace

int run_gpu_suite() {
    test_command_word_codec();
    test_submission_modes();
    test_subchannel_binding();
    test_fermi_register_validation();
    test_synthetic_first_frame();
    test_frame_determinism();
    test_gpu_trace_record_replay();
    test_blit_state_validation();
    test_backend_capability_negotiation();
    test_scaled_blit();
    test_block_linear_swizzle();
    test_block_linear_blit();
    test_macro_interpreter_loop();
    test_macro_alu_carry();
    test_macro_shift_ub_boundaries();
    test_macro_alu_operations();
    test_macro_extract_insert();
    test_macro_read_operation();
    test_macro_interpreter_errors();
    test_maxwell3d_macro_pipeline();
    test_maxwell3d_validation();
    test_render_target_geometry_overflow();
    test_triangle_rasterization();
    test_triangle_degenerate();
    test_draw_validation();
    test_draw_via_macro();
    test_indexed_draw();
    test_strip_and_fan();
    test_indexed_validation();
    test_attrib_arbitrary_slots();
    test_attrib_scan_validation();
    test_alpha_blending();
    test_blend_validation();
    test_depth_test();
    test_depth_validation();
    test_vertex_shader();
    test_vertex_shader_validation();
    return wrinkle::test::failure_counter();
}
