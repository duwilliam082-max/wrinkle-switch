// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// R1.2 / M-A3 用例：Vulkan 离屏三命令（Clear / Blit / DrawTriangles）与软件后端
// 同输入逐位比对（真实 GPU 执行）。仅 WRINKLE_ENABLE_VULKAN=ON 时编译实际用例；
// 真实设备路径需 WRINKLE_VULKAN_DEVICE_TESTS=1 opt-in，CI 无设备优雅 SKIP。
#include "check.hpp"

#ifdef WRINKLE_HAS_VULKAN

#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

#include "backend/render_software.hpp"
#include "backend/render_vulkan.hpp"
#include "core/gpu/gpu_memory.hpp"
#include "rhi/rhi.hpp"

namespace {

using namespace wrinkle;

constexpr u64 kSurfaceAddr = 0x100000;
constexpr u32 kWidth = 8;
constexpr u32 kHeight = 4;
constexpr u32 kPitch = 64;  // > width*4，用于验证间距字节不动
constexpr u32 kClearColor = 0xAABBCCDDu;

[[nodiscard]] StatusCode code_of_status(const Status& status) noexcept {
    return status.has_value() ? StatusCode::Ok : status.error().code;
}

/// 真实 GPU 设备测试 opt-in：CI / 驱动异常环境下默认 SKIP，
/// 显式设置 WRINKLE_VULKAN_DEVICE_TESTS=1 才创建 Vulkan device。
/// 背景：2026-11-08 本机 loader 在 vkCreateDevice 发生驱动级栈溢出
/// （独立最小程序复现，与项目代码无关），故必须可显式降级。
[[nodiscard]] bool device_tests_enabled() noexcept {
    const char* value = std::getenv("WRINKLE_VULKAN_DEVICE_TESTS");
    return value != nullptr && std::string_view{value} == "1";
}

rhi::Command make_clear() {
    rhi::Command command{};
    command.kind = rhi::Command::Kind::Clear;
    command.color = kClearColor;
    command.dst.addr = kSurfaceAddr;
    command.dst.width = kWidth;
    command.dst.height = kHeight;
    command.dst.pitch = kPitch;
    command.dst.format = rhi::Format::Rgba8Unorm;
    command.dst.layout = rhi::Layout::Pitch;
    return command;
}

void test_vulkan_clear_matches_software() {
    gpu::Memory software_memory;
    gpu::Memory vulkan_memory;
    // 两片显存写入相同的非零底噪，用于验证"只写像素区、间距字节不动"。
    const std::vector<std::byte> noise(kPitch * kHeight, std::byte{0x5A});
    WRINKLE_CHECK(software_memory.write(kSurfaceAddr, noise).has_value());
    WRINKLE_CHECK(vulkan_memory.write(kSurfaceAddr, noise).has_value());

    render::SoftwareBackend software{software_memory};
    render::VulkanBackend vulkan{vulkan_memory};
    const auto initialized = vulkan.initialize();
    if (!initialized.has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (%.*s)\n",
                    static_cast<int>(initialized.error().message.size()),
                    initialized.error().message.data());
        return;
    }
    WRINKLE_CHECK(vulkan.available());

    const rhi::Command clear = make_clear();
    RenderPassView pass{};
    pass.command_count = 1;
    pass.frame_id = 7;
    pass.commands = &clear;
    WRINKLE_CHECK(software.submit(pass).has_value());
    WRINKLE_CHECK(vulkan.submit(pass).has_value());

    // 逐位帧哈希一致（整数路径：vkCmdFillBuffer 与 fill32 同 u32）。
    const auto software_hash = software_memory.hash(kSurfaceAddr, kPitch * kHeight);
    const auto vulkan_hash = vulkan_memory.hash(kSurfaceAddr, kPitch * kHeight);
    WRINKLE_CHECK(software_hash.has_value());
    WRINKLE_CHECK(vulkan_hash.has_value());
    WRINKLE_CHECK_EQ(*vulkan_hash, *software_hash);
    std::printf("[PASS] vulkan clear vs software: hash=0x%016llX (backend=%s)\n",
                static_cast<unsigned long long>(*vulkan_hash), vulkan.backend_name().data());

    // 像素区 = 清屏色；间距字节保留底噪。
    for (u32 y = 0; y < kHeight; ++y) {
        for (u32 x = 0; x < kWidth; ++x) {
            const u64 at = kSurfaceAddr + y * kPitch + x * 4;
            WRINKLE_CHECK_EQ(vulkan_memory.read32(at).value_or(0), kClearColor);
        }
        const u64 gap = kSurfaceAddr + y * kPitch + kWidth * 4;
        WRINKLE_CHECK_EQ(vulkan_memory.read32(gap).value_or(0), 0x5A5A5A5Au);
    }

    // 观测与复用：第二次 submit 复用同一 buffer，结果仍一致。
    WRINKLE_CHECK(vulkan.submit(pass).has_value());
    WRINKLE_CHECK(vulkan.present(7).has_value());
    WRINKLE_CHECK_EQ(vulkan.clear_count(), 2u);
    WRINKLE_CHECK_EQ(vulkan.submit_count(), 2u);
    WRINKLE_CHECK_EQ(vulkan.present_count(), 1u);
    WRINKLE_CHECK_EQ(vulkan_memory.hash(kSurfaceAddr, kPitch * kHeight).value_or(0),
                     *software_hash);
}

void test_vulkan_backend_validation() {
    gpu::Memory memory;
    render::VulkanBackend vulkan{memory};
    const auto initialized = vulkan.initialize();
    if (!initialized.has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (validation suite)\n");
        return;
    }

    // 未实现命令形态：显式 Unsupported，不静默跳过。
    rhi::Command blit{};
    blit.kind = rhi::Command::Kind::Blit;
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &blit;
    const auto rejected = vulkan.submit(pass);
    WRINKLE_CHECK_EQ(code_of_status(rejected), StatusCode::Unsupported);

    // 非法几何：InvalidArgument。
    rhi::Command bad = make_clear();
    bad.dst.pitch = kWidth * 4 - 1;
    RenderPassView bad_pass{};
    bad_pass.command_count = 1;
    bad_pass.commands = &bad;
    WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(bad_pass)), StatusCode::InvalidArgument);

    // 空命令数组：InvalidArgument。
    RenderPassView null_pass{};
    null_pass.command_count = 1;
    null_pass.commands = nullptr;
    WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(null_pass)), StatusCode::InvalidArgument);

    // 空 pass 合法（帧内只有呈现）。
    RenderPassView empty{};
    WRINKLE_CHECK(vulkan.submit(empty).has_value());
}

/// 多帧序列：不同尺寸（触发 buffer 重建/复用）、不同颜色、pitch 边界；
/// 每帧双后端帧哈希必须逐位一致。
void test_vulkan_clear_sequences() {
    gpu::Memory software_memory;
    gpu::Memory vulkan_memory;
    render::SoftwareBackend software{software_memory};
    render::VulkanBackend vulkan{vulkan_memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (sequence suite)\n");
        return;
    }

    struct Case {
        u32 width;
        u32 height;
        u32 pitch;
        u32 color;
    };
    const std::vector<Case> cases{
        {8, 4, 64, 0xAABBCCDDu},    // 基线（有间距）
        {64, 48, 256, 0x11223344u}, // 更大 → buffer 重建
        {4, 2, 16, 0xDEADBEEFu},    // 更小 → 复用
        {16, 16, 64, 0x00000000u},  // pitch == width*4（无间距）
        {32, 8, 256, 0xFFFFFFFFu},  // 大间距 + 全 1 颜色
    };
    u32 frame = 0;
    for (const Case& item : cases) {
        const u64 span = static_cast<u64>(item.pitch) * item.height;
        const std::vector<std::byte> noise(static_cast<std::size_t>(span), std::byte{0x5A});
        WRINKLE_CHECK(software_memory.write(kSurfaceAddr, noise).has_value());
        WRINKLE_CHECK(vulkan_memory.write(kSurfaceAddr, noise).has_value());

        rhi::Command clear{};
        clear.kind = rhi::Command::Kind::Clear;
        clear.color = item.color;
        clear.dst.addr = kSurfaceAddr;
        clear.dst.width = item.width;
        clear.dst.height = item.height;
        clear.dst.pitch = item.pitch;
        clear.dst.format = rhi::Format::Rgba8Unorm;
        clear.dst.layout = rhi::Layout::Pitch;
        RenderPassView pass{};
        pass.command_count = 1;
        pass.frame_id = frame++;
        pass.commands = &clear;

        WRINKLE_CHECK(software.submit(pass).has_value());
        WRINKLE_CHECK(vulkan.submit(pass).has_value());
        const auto lhs = software_memory.hash(kSurfaceAddr, span);
        const auto rhs = vulkan_memory.hash(kSurfaceAddr, span);
        WRINKLE_CHECK(lhs.has_value());
        WRINKLE_CHECK(rhs.has_value());
        WRINKLE_CHECK_EQ(*rhs, *lhs);
        // 像素区首/末与间距字节。
        WRINKLE_CHECK_EQ(vulkan_memory.read32(kSurfaceAddr).value_or(0), item.color);
        const u64 last = kSurfaceAddr + static_cast<u64>(item.height - 1) * item.pitch +
                         static_cast<u64>(item.width - 1) * 4;
        WRINKLE_CHECK_EQ(vulkan_memory.read32(last).value_or(0), item.color);
        if (item.pitch > item.width * 4u) {
            const u64 gap = kSurfaceAddr + item.width * 4u;
            WRINKLE_CHECK_EQ(vulkan_memory.read32(gap).value_or(0), 0x5A5A5A5Au);
        }
    }
    WRINKLE_CHECK_EQ(vulkan.clear_count(), static_cast<u64>(cases.size()));
    std::printf("[PASS] vulkan clear sequence: %zu frames, dual-backend hashes identical\n",
                cases.size());
}

/// 边界与异常：未初始化 / 非支持格式与布局 / 零几何 / 显存越界 / 命令数组。
void test_vulkan_clear_boundaries() {
    gpu::Memory memory;
    render::VulkanBackend uninitialized{memory};
    RenderPassView empty{};
    WRINKLE_CHECK_EQ(code_of_status(uninitialized.submit(empty)), StatusCode::Unsupported);

    render::VulkanBackend vulkan{memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (boundary suite)\n");
        return;
    }
    auto expect = [&](const rhi::Command& command, StatusCode want) {
        RenderPassView pass{};
        pass.command_count = 1;
        pass.commands = &command;
        WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(pass)), want);
    };

    // 非 RGBA8 / 非 Pitch 布局 → Unsupported。
    rhi::Command bad_format = make_clear();
    bad_format.dst.format = rhi::Format::Unknown;
    expect(bad_format, StatusCode::Unsupported);
    rhi::Command bad_layout = make_clear();
    bad_layout.dst.layout = rhi::Layout::BlockLinear;
    expect(bad_layout, StatusCode::Unsupported);

    // 零几何 / pitch 小于行字节 → InvalidArgument。
    rhi::Command zero_width = make_clear();
    zero_width.dst.width = 0;
    expect(zero_width, StatusCode::InvalidArgument);
    rhi::Command zero_height = make_clear();
    zero_height.dst.height = 0;
    expect(zero_height, StatusCode::InvalidArgument);
    rhi::Command narrow_pitch = make_clear();
    narrow_pitch.dst.pitch = kWidth * 4 - 1;
    expect(narrow_pitch, StatusCode::InvalidArgument);

    // 显存越界 → OutOfRange（check_range 在分配前拦截）。
    rhi::Command out_of_range = make_clear();
    out_of_range.dst.addr = memory.size() - 8;
    expect(out_of_range, StatusCode::OutOfRange);

    // 极端几何：u32 pitch 约束下乘法溢出分支不可达（纵深防御），
    // 但必须被几何校验或显存范围校验显式拒绝，不得分配/写入。
    rhi::Command huge = make_clear();
    huge.dst.width = 0x40000000u;
    huge.dst.height = 0x40000000u;
    huge.dst.pitch = 0xFFFFFFFFu;
    expect(huge, StatusCode::InvalidArgument);

    // 已实现命令之外的形态一律 Unsupported（含 DrawTriangles）。
    rhi::Command draw{};
    draw.kind = rhi::Command::Kind::DrawTriangles;
    expect(draw, StatusCode::Unsupported);
}

constexpr u64 kSrcAddr = 0x200000;
constexpr u32 kSrcWidth = 16;
constexpr u32 kSrcHeight = 16;
constexpr u32 kSrcPitch = 64;
constexpr u32 kDstWidth = 64;
constexpr u32 kDstHeight = 32;
constexpr u32 kDstPitch = 256;

void fill_blit_fixture(gpu::Memory& memory) noexcept {
    // 源图案：color(x,y) = 0xFF000000 | (x<<8) | y；目标底噪 0x5A。
    for (u32 y = 0; y < kSrcHeight; ++y) {
        for (u32 x = 0; x < kSrcWidth; ++x) {
            const u32 color = 0xFF000000u | (x << 8) | y;
            (void)memory.write32(kSrcAddr + y * kSrcPitch + x * 4, color);
        }
    }
    const std::vector<std::byte> noise(kDstPitch * kDstHeight, std::byte{0x5A});
    (void)memory.write(kSurfaceAddr, noise);
}

rhi::Command make_blit(u32 w, u32 h, u64 step_x, u64 step_y) {
    rhi::Command command{};
    command.kind = rhi::Command::Kind::Blit;
    command.src.addr = kSrcAddr;
    command.src.width = kSrcWidth;
    command.src.height = kSrcHeight;
    command.src.pitch = kSrcPitch;
    command.src.format = rhi::Format::Rgba8Unorm;
    command.src.layout = rhi::Layout::Pitch;
    command.dst.addr = kSurfaceAddr;
    command.dst.width = kDstWidth;
    command.dst.height = kDstHeight;
    command.dst.pitch = kDstPitch;
    command.dst.format = rhi::Format::Rgba8Unorm;
    command.dst.layout = rhi::Layout::Pitch;
    command.src_rect = rhi::Rect{0, 0, static_cast<s32>(w), static_cast<s32>(h)};
    command.dst_rect = rhi::Rect{8, 2, static_cast<s32>(w), static_cast<s32>(h)};
    command.step_x = step_x;
    command.step_y = step_y;
    return command;
}

/// 1:1 / 2× 上采样 / 2× 下采样：双后端同输入帧哈希逐位一致。
void test_vulkan_blit_matches_software() {
    struct Case {
        const char* name;
        u32 w;
        u32 h;
        u64 step;
    };
    constexpr u64 kOne = 1ULL << 32;
    const std::vector<Case> cases{
        {"1:1", 8, 8, kOne},
        {"upscale2x", 16, 16, kOne / 2},
        {"downscale2x", 8, 8, kOne * 2},
    };

    for (const Case& item : cases) {
        gpu::Memory software_memory;
        gpu::Memory vulkan_memory;
        fill_blit_fixture(software_memory);
        fill_blit_fixture(vulkan_memory);
        render::SoftwareBackend software{software_memory};
        render::VulkanBackend vulkan{vulkan_memory};
        if (!vulkan.initialize().has_value()) {
            std::printf("[SKIP] vulkan backend unavailable (blit suite)\n");
            return;
        }
        const rhi::Command blit = make_blit(item.w, item.h, item.step, item.step);
        RenderPassView pass{};
        pass.command_count = 1;
        pass.commands = &blit;
        WRINKLE_CHECK(software.submit(pass).has_value());
        WRINKLE_CHECK(vulkan.submit(pass).has_value());

        const u64 span = kDstPitch * kDstHeight;
        const auto lhs = software_memory.hash(kSurfaceAddr, span);
        const auto rhs = vulkan_memory.hash(kSurfaceAddr, span);
        WRINKLE_CHECK(lhs.has_value());
        WRINKLE_CHECK(rhs.has_value());
        WRINKLE_CHECK_EQ(*rhs, *lhs);
        // 矩形内首像素 = 源(0,0)；矩形外保持底噪。
        const u64 first = kSurfaceAddr + 2 * kDstPitch + 8 * 4;
        WRINKLE_CHECK_EQ(vulkan_memory.read32(first).value_or(0), 0xFF000000u);
        WRINKLE_CHECK_EQ(vulkan_memory.read32(kSurfaceAddr).value_or(0), 0x5A5A5A5Au);
        std::printf("[PASS] vulkan blit %s vs software: hash=0x%016llX\n", item.name,
                    static_cast<unsigned long long>(*rhs));
    }
}

/// 组合 pass（Clear → Blit）与观测计数。
void test_vulkan_blit_composite_pass() {
    gpu::Memory software_memory;
    gpu::Memory vulkan_memory;
    fill_blit_fixture(software_memory);
    fill_blit_fixture(vulkan_memory);
    render::SoftwareBackend software{software_memory};
    render::VulkanBackend vulkan{vulkan_memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (composite suite)\n");
        return;
    }
    const rhi::Command commands[2]{make_clear(), make_blit(8, 8, 1ULL << 32, 1ULL << 32)};
    RenderPassView pass{};
    pass.command_count = 2;
    pass.commands = commands;
    WRINKLE_CHECK(software.submit(pass).has_value());
    WRINKLE_CHECK(vulkan.submit(pass).has_value());
    const auto lhs = software_memory.hash(kSurfaceAddr, kDstPitch * kDstHeight);
    const auto rhs = vulkan_memory.hash(kSurfaceAddr, kDstPitch * kDstHeight);
    WRINKLE_CHECK(lhs.has_value() && rhs.has_value());
    WRINKLE_CHECK_EQ(*rhs, *lhs);
    WRINKLE_CHECK_EQ(vulkan.clear_count(), 1u);
    WRINKLE_CHECK_EQ(vulkan.blit_count(), 1u);
    WRINKLE_CHECK_EQ(vulkan.submit_count(), 1u);  // 一个 pass（内含两条命令）
}

/// 边界与异常：布局/格式、矩形、step、采样越界、目标越界。
void test_vulkan_blit_boundaries() {
    gpu::Memory memory;
    fill_blit_fixture(memory);
    render::VulkanBackend vulkan{memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (blit boundary suite)\n");
        return;
    }
    auto expect = [&](const rhi::Command& command, StatusCode want) {
        RenderPassView pass{};
        pass.command_count = 1;
        pass.commands = &command;
        WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(pass)), want);
    };
    constexpr u64 kOne = 1ULL << 32;

    // v0 不支持 BlockLinear / 非 RGBA8。
    rhi::Command block = make_blit(8, 8, kOne, kOne);
    block.src.layout = rhi::Layout::BlockLinear;
    expect(block, StatusCode::Unsupported);
    rhi::Command bad_format = make_blit(8, 8, kOne, kOne);
    bad_format.dst.format = rhi::Format::Unknown;
    expect(bad_format, StatusCode::Unsupported);

    // 空 / 负矩形。
    rhi::Command empty = make_blit(8, 8, kOne, kOne);
    empty.dst_rect.w = 0;
    expect(empty, StatusCode::InvalidArgument);
    rhi::Command negative = make_blit(8, 8, kOne, kOne);
    negative.src_rect.x = -1;
    expect(negative, StatusCode::OutOfRange);

    // 目标矩形越界 / step 溢出 / 采样越界。
    rhi::Command dst_out = make_blit(8, 8, kOne, kOne);
    dst_out.dst_rect.x = 60;  // 60+8 > 64
    expect(dst_out, StatusCode::OutOfRange);
    rhi::Command step_overflow = make_blit(8, 8, 0xFFFFFFFFFFFFFFFFULL, kOne);
    expect(step_overflow, StatusCode::OutOfRange);
    rhi::Command sample_out = make_blit(16, 16, kOne * 2, kOne * 2);
    expect(sample_out, StatusCode::OutOfRange);
}

/// 不需要 Vulkan 设备的契约检查（任何环境都跑）。
void test_vulkan_backend_offline() {
    gpu::Memory memory;
    render::VulkanBackend backend{memory};
    WRINKLE_CHECK(backend.backend_name() == "vulkan");
    WRINKLE_CHECK(!backend.available());
    RenderPassView empty{};
    WRINKLE_CHECK_EQ(code_of_status(backend.submit(empty)), StatusCode::Unsupported);
    WRINKLE_CHECK(backend.present(1).has_value());
    WRINKLE_CHECK_EQ(backend.present_count(), 1u);
    WRINKLE_CHECK_EQ(backend.draw_count(), 0u);
    // W1 能力矩阵固定：Vulkan v0 仅 Pitch；软件后端双布局（防复发）。
    WRINKLE_CHECK(backend.supports(rhi::Layout::Pitch));
    WRINKLE_CHECK(!backend.supports(rhi::Layout::BlockLinear));
    gpu::Memory software_memory;
    render::SoftwareBackend software{software_memory};
    WRINKLE_CHECK(software.supports(rhi::Layout::Pitch));
    WRINKLE_CHECK(software.supports(rhi::Layout::BlockLinear));
}

// ---- M-A3：DrawTriangles（三命令全覆盖）----

constexpr u64 kDrawVertsAddr = 0x300000;
constexpr u32 kDrawColor = 0xFF00CC66u;

void put_draw_vertex(gpu::Memory& memory, u64 at, float x, float y, u32 color) noexcept {
    (void)memory.write32(at, std::bit_cast<u32>(x));
    (void)memory.write32(at + 4, std::bit_cast<u32>(y));
    (void)memory.write32(at + 8, color);
}

rhi::Command make_draw_command() {
    rhi::Command command{};
    command.kind = rhi::Command::Kind::DrawTriangles;
    command.dst.addr = kSurfaceAddr;
    command.dst.width = kWidth;
    command.dst.height = kHeight;
    command.dst.pitch = kPitch;
    command.dst.format = rhi::Format::Rgba8Unorm;
    command.dst.layout = rhi::Layout::Pitch;
    command.draw.vertex_addr = kDrawVertsAddr;
    command.draw.vertex_stride = 12;
    command.draw.vertex_count = 3;
    command.draw.position_offset = 0;
    command.draw.color_offset = 8;
    command.draw.viewport_scale_x = static_cast<float>(kWidth) / 2.0f;
    command.draw.viewport_scale_y = static_cast<float>(kWidth) / 2.0f;
    command.draw.viewport_translate_x = static_cast<float>(kWidth) / 2.0f;
    command.draw.viewport_translate_y = static_cast<float>(kWidth) / 2.0f;
    command.draw.topology = rhi::Topology::Triangles;
    return command;
}

void fill_draw_fixture(gpu::Memory& memory) noexcept {
    const std::vector<std::byte> noise(kPitch * kHeight, std::byte{0x5A});
    (void)memory.write(kSurfaceAddr, noise);
    put_draw_vertex(memory, kDrawVertsAddr + 0, -1.0f, -1.0f, kDrawColor);
    put_draw_vertex(memory, kDrawVertsAddr + 12, 1.0f, -1.0f, kDrawColor);
    put_draw_vertex(memory, kDrawVertsAddr + 24, -1.0f, 1.0f, kDrawColor);
}

void test_vulkan_draw_matches_software() {
    gpu::Memory software_memory;
    gpu::Memory vulkan_memory;
    fill_draw_fixture(software_memory);
    fill_draw_fixture(vulkan_memory);
    render::SoftwareBackend software{software_memory};
    render::VulkanBackend vulkan{vulkan_memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (draw suite)\n");
        return;
    }
    const rhi::Command draw = make_draw_command();
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &draw;
    WRINKLE_CHECK(software.submit(pass).has_value());
    WRINKLE_CHECK(vulkan.submit(pass).has_value());

    const u64 span = kPitch * kHeight;
    const auto lhs = software_memory.hash(kSurfaceAddr, span);
    const auto rhs = vulkan_memory.hash(kSurfaceAddr, span);
    WRINKLE_CHECK(lhs.has_value());
    WRINKLE_CHECK(rhs.has_value());
    WRINKLE_CHECK_EQ(*rhs, *lhs);

    // 区分性：确实有像素被绘制，也有像素保持底噪（不手算具体覆盖集）。
    u32 changed = 0;
    u32 untouched = 0;
    for (u32 y = 0; y < kHeight; ++y) {
        for (u32 x = 0; x < kWidth; ++x) {
            const u32 value = vulkan_memory.read32(kSurfaceAddr + y * kPitch + x * 4).value_or(0);
            changed += value == kDrawColor ? 1u : 0u;
            untouched += value == 0x5A5A5A5Au ? 1u : 0u;
        }
    }
    WRINKLE_CHECK(changed > 0);
    WRINKLE_CHECK(untouched > 0);
    WRINKLE_CHECK_EQ(vulkan.draw_count(), 1u);
    std::printf("[PASS] vulkan draw vs software: hash=0x%016llX (%u drawn / %u untouched)\n",
                static_cast<unsigned long long>(*rhs), changed, untouched);
}

void test_vulkan_draw_validation() {
    gpu::Memory memory;
    fill_draw_fixture(memory);
    render::VulkanBackend vulkan{memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (draw validation)\n");
        return;
    }
    // v0 边界：深度测试需要 zeta 回传，显式 Unsupported（绝不静默跳过）。
    rhi::Command depth = make_draw_command();
    depth.draw.depth_test.enable = 1;
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &depth;
    WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(pass)), StatusCode::Unsupported);

    // 非法顶点布局由共享纯函数/软件后端一路传播，不吞错误。
    rhi::Command bad_stride = make_draw_command();
    bad_stride.draw.vertex_stride = 4;
    RenderPassView bad_pass{};
    bad_pass.command_count = 1;
    bad_pass.commands = &bad_stride;
    WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(bad_pass)), StatusCode::InvalidArgument);
}

// ---- P1-6：绑定 zeta 的 Clear（深度清除分叉闭合）----

constexpr u64 kZetaAddr = 0x380000;  // 避开 kSurfaceAddr / kSrcAddr / kDrawVertsAddr
constexpr u32 kZetaWidth = 8;
constexpr u32 kZetaHeight = 4;
constexpr u32 kZetaFill = 0x3F800000u;  // 1.0f 的位型（与软件后端 fill32 同值）

/// 绑定 zeta 的 Clear：双后端颜色表面 + zeta 区域**逐位一致**（P1-6 闭合证据）。
void test_vulkan_clear_with_zeta() {
    gpu::Memory software_memory;
    gpu::Memory vulkan_memory;
    const std::vector<std::byte> color_noise(kPitch * kHeight, std::byte{0x5A});
    const std::vector<std::byte> zeta_noise(kZetaWidth * kZetaHeight * 4, std::byte{0x24});
    for (gpu::Memory* memory : {&software_memory, &vulkan_memory}) {
        WRINKLE_CHECK(memory->write(kSurfaceAddr, color_noise).has_value());
        WRINKLE_CHECK(memory->write(kZetaAddr, zeta_noise).has_value());
    }
    render::SoftwareBackend software{software_memory};
    render::VulkanBackend vulkan{vulkan_memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (zeta suite)\n");
        return;
    }
    rhi::Command clear = make_clear();
    clear.depth.addr = kZetaAddr;
    clear.depth.width = kZetaWidth;
    clear.depth.height = kZetaHeight;
    clear.depth_clear = 1.0f;
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &clear;
    WRINKLE_CHECK(software.submit(pass).has_value());
    WRINKLE_CHECK(vulkan.submit(pass).has_value());

    // zeta 区域哈希逐位一致 + 首/末 u32 = 1.0f 位型（底噪 0x24 已被覆盖）。
    const u64 zeta_span = static_cast<u64>(kZetaWidth) * kZetaHeight * 4u;
    const auto lhs_z = software_memory.hash(kZetaAddr, zeta_span);
    const auto rhs_z = vulkan_memory.hash(kZetaAddr, zeta_span);
    WRINKLE_CHECK(lhs_z.has_value());
    WRINKLE_CHECK(rhs_z.has_value());
    WRINKLE_CHECK_EQ(*rhs_z, *lhs_z);
    WRINKLE_CHECK_EQ(vulkan_memory.read32(kZetaAddr).value_or(0), kZetaFill);
    WRINKLE_CHECK_EQ(vulkan_memory.read32(kZetaAddr + zeta_span - 4).value_or(0), kZetaFill);
    // 颜色表面同样逐位一致。
    const auto lhs_c = software_memory.hash(kSurfaceAddr, kPitch * kHeight);
    const auto rhs_c = vulkan_memory.hash(kSurfaceAddr, kPitch * kHeight);
    WRINKLE_CHECK(lhs_c.has_value());
    WRINKLE_CHECK(rhs_c.has_value());
    WRINKLE_CHECK_EQ(*rhs_c, *lhs_c);
    WRINKLE_CHECK_EQ(vulkan.clear_count(), 1u);
    std::printf("[PASS] vulkan clear+zeta vs software: zeta hash=0x%016llX\n",
                static_cast<unsigned long long>(*rhs_z));
}

/// P1-6 校验面：坏 depth 几何 / 越界 —— 两后端**错误码一致**且显存不被半执行
/// （Vulkan 与软件后端同序：zeta 先行，失败则颜色不清）。
void test_vulkan_clear_zeta_validation() {
    gpu::Memory software_memory;
    gpu::Memory vulkan_memory;
    const std::vector<std::byte> noise(kPitch * kHeight, std::byte{0x5A});
    for (gpu::Memory* memory : {&software_memory, &vulkan_memory}) {
        WRINKLE_CHECK(memory->write(kSurfaceAddr, noise).has_value());
    }
    render::SoftwareBackend software{software_memory};
    render::VulkanBackend vulkan{vulkan_memory};
    if (!vulkan.initialize().has_value()) {
        std::printf("[SKIP] vulkan backend unavailable (zeta validation)\n");
        return;
    }
    auto expect_both = [&](const rhi::Command& command, StatusCode want) {
        RenderPassView pass{};
        pass.command_count = 1;
        pass.commands = &command;
        WRINKLE_CHECK_EQ(code_of_status(software.submit(pass)), want);
        WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(pass)), want);
        // 执行顺序一致（非原子）：zeta 失败 → 颜色未清，两后端颜色表面都保持底噪。
        WRINKLE_CHECK_EQ(software_memory.read32(kSurfaceAddr).value_or(0), 0x5A5A5A5Au);
        WRINKLE_CHECK_EQ(vulkan_memory.read32(kSurfaceAddr).value_or(0), 0x5A5A5A5Au);
    };
    rhi::Command zero = make_clear();
    zero.depth.addr = kZetaAddr;
    zero.depth.width = 0;
    zero.depth.height = kZetaHeight;
    expect_both(zero, StatusCode::InvalidArgument);

    rhi::Command out_of_range = make_clear();
    out_of_range.depth.addr = software_memory.size() - 8;  // 8×4×4 字节越出 4 MiB
    out_of_range.depth.width = kZetaWidth;
    out_of_range.depth.height = kZetaHeight;
    expect_both(out_of_range, StatusCode::OutOfRange);

    // 审计 P2-1：width=height=0xFFFFFFFF 时 u32×u32×4 约 2^66 会回绕 u64；
    // 前置校验必须拒绝且不使用回绕值。软件后端无同类前置校验（由 4 MiB
    // check_range 兜底，错误码不同），此处只钉死 Vulkan 侧契约。
    rhi::Command huge = make_clear();
    huge.depth.addr = kZetaAddr;
    huge.depth.width = 0xFFFFFFFFu;
    huge.depth.height = 0xFFFFFFFFu;
    RenderPassView huge_pass{};
    huge_pass.command_count = 1;
    huge_pass.commands = &huge;
    WRINKLE_CHECK_EQ(code_of_status(vulkan.submit(huge_pass)), StatusCode::InvalidArgument);
}

}  // namespace

int run_vulkan_backend_suite() {
    test_vulkan_backend_offline();
    if (!device_tests_enabled()) {
        std::printf("[SKIP] vulkan device tests: set WRINKLE_VULKAN_DEVICE_TESTS=1 to enable\n");
        return wrinkle::test::failure_counter();
    }
    test_vulkan_clear_matches_software();
    test_vulkan_backend_validation();
    test_vulkan_clear_sequences();
    test_vulkan_clear_boundaries();
    test_vulkan_blit_matches_software();
    test_vulkan_blit_composite_pass();
    test_vulkan_blit_boundaries();
    test_vulkan_draw_matches_software();
    test_vulkan_draw_validation();
    test_vulkan_clear_with_zeta();
    test_vulkan_clear_zeta_validation();
    return wrinkle::test::failure_counter();
}

#else

int run_vulkan_backend_suite() { return 0; }  // 未启用 Vulkan：无操作

#endif  // WRINKLE_HAS_VULKAN
