// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Blit 采样纯函数黄金用例（无需 GPU；四预设均可跑）。
// 对照对象：SoftwareBackend::execute_blit_ 的实际显存输出。
#include "check.hpp"

#include <cstddef>
#include <cstdio>
#include <vector>

#include "backend/blit_sampler.hpp"
#include "backend/render_software.hpp"
#include "core/gpu/gpu_memory.hpp"
#include "rhi/rhi.hpp"

namespace {

using namespace wrinkle;

constexpr u64 kSrcAddr = 0x200000;
constexpr u64 kDstAddr = 0x100000;
constexpr u32 kSrcWidth = 16;
constexpr u32 kSrcHeight = 16;
constexpr u32 kSrcPitch = 64;
constexpr u32 kDstWidth = 64;
constexpr u32 kDstHeight = 32;
constexpr u32 kDstPitch = 256;

template <typename T>
[[nodiscard]] StatusCode code_of(const Result<T>& result) noexcept {
    return result.has_value() ? StatusCode::Ok : result.error().code;
}

void fill_fixture(gpu::Memory& memory) noexcept {
    for (u32 y = 0; y < kSrcHeight; ++y) {
        for (u32 x = 0; x < kSrcWidth; ++x) {
            (void)memory.write32(kSrcAddr + y * kSrcPitch + x * 4,
                                 0xFF000000u | (x << 8) | y);
        }
    }
    const std::vector<std::byte> noise(kDstPitch * kDstHeight, std::byte{0x5A});
    (void)memory.write(kDstAddr, noise);
}

rhi::Command make_blit(u32 w, u32 h, u64 step) {
    rhi::Command command{};
    command.kind = rhi::Command::Kind::Blit;
    command.src = rhi::SurfaceDesc{kSrcAddr, kSrcWidth, kSrcHeight, kSrcPitch,
                                   rhi::Format::Rgba8Unorm, rhi::Layout::Pitch, 0};
    command.dst = rhi::SurfaceDesc{kDstAddr, kDstWidth, kDstHeight, kDstPitch,
                                   rhi::Format::Rgba8Unorm, rhi::Layout::Pitch, 0};
    command.src_rect = rhi::Rect{0, 0, static_cast<s32>(w), static_cast<s32>(h)};
    command.dst_rect = rhi::Rect{8, 2, static_cast<s32>(w), static_cast<s32>(h)};
    command.step_x = step;
    command.step_y = step;
    return command;
}

void test_sampler_matches_software_backend() {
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
        gpu::Memory source_memory;
        gpu::Memory sw_memory;
        fill_fixture(source_memory);
        fill_fixture(sw_memory);

        const rhi::Command blit = make_blit(item.w, item.h, item.step);
        auto pixels = render::sample_blit_pixels(source_memory, blit);
        WRINKLE_CHECK(pixels.has_value());
        if (!pixels.has_value()) {
            continue;
        }
        WRINKLE_CHECK_EQ(pixels->size(), std::size_t{item.w} * item.h);

        render::SoftwareBackend software{sw_memory};
        RenderPassView pass{};
        pass.command_count = 1;
        pass.commands = &blit;
        WRINKLE_CHECK(software.submit(pass).has_value());

        for (u32 row = 0; row < item.h; ++row) {
            for (u32 col = 0; col < item.w; ++col) {
                const u64 addr = kDstAddr + (2ULL + row) * kDstPitch + (8ULL + col) * 4;
                const auto expected = sw_memory.read32(addr);
                WRINKLE_CHECK(expected.has_value());
                WRINKLE_CHECK_EQ((*pixels)[static_cast<std::size_t>(row) * item.w + col],
                                 expected.value_or(0));
            }
        }
        std::printf("[PASS] blit_sampler %s: %zu pixels match software backend\n",
                    item.name, pixels->size());
    }
}

void test_sampler_validation() {
    gpu::Memory memory;
    fill_fixture(memory);
    constexpr u64 kOne = 1ULL << 32;

    // W4：BlockLinear 由唯一采样实现支持（与软件后端同语义）；
    // 未知 Layout / 非 RGBA8 → Unsupported。
    rhi::Command block = make_blit(8, 8, kOne);
    block.src.layout = rhi::Layout::BlockLinear;
    WRINKLE_CHECK(render::sample_blit_pixels(memory, block).has_value());
    rhi::Command bad_layout = make_blit(8, 8, kOne);
    bad_layout.src.layout = static_cast<rhi::Layout>(99);
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, bad_layout)),
                     StatusCode::Unsupported);
    rhi::Command bad_format = make_blit(8, 8, kOne);
    bad_format.dst.format = rhi::Format::Unknown;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, bad_format)),
                     StatusCode::Unsupported);

    // 空矩形 / 负原点 → InvalidArgument / OutOfRange。
    rhi::Command empty = make_blit(8, 8, kOne);
    empty.dst_rect.h = 0;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, empty)),
                     StatusCode::InvalidArgument);
    rhi::Command negative = make_blit(8, 8, kOne);
    negative.src_rect.y = -1;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, negative)),
                     StatusCode::OutOfRange);

    // 目标越界 / step 溢出 / 采样越界。
    rhi::Command dst_out = make_blit(8, 8, kOne);
    dst_out.dst_rect.x = 60;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, dst_out)),
                     StatusCode::OutOfRange);
    rhi::Command step_overflow = make_blit(8, 8, 0xFFFFFFFFFFFFFFFFULL);
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, step_overflow)),
                     StatusCode::OutOfRange);
    rhi::Command sample_out = make_blit(16, 16, kOne * 2);
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, sample_out)),
                     StatusCode::OutOfRange);

    // 源表面越界（check_range）→ OutOfRange。
    rhi::Command src_out = make_blit(8, 8, kOne);
    src_out.src.addr = memory.size() - 8;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, src_out)),
                     StatusCode::OutOfRange);

    // P2-6：重叠拷贝（同表面 / 区间部分相交）→ Unsupported；
    // 地址相邻但不重叠仍成功（负向验证，防止把“相邻”误判为重叠）。
    rhi::Command same = make_blit(8, 8, kOne);
    same.dst.addr = same.src.addr;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, same)),
                     StatusCode::Unsupported);
    rhi::Command partial = make_blit(8, 8, kOne);
    partial.dst.addr = partial.src.addr + 512;
    WRINKLE_CHECK_EQ(code_of(render::sample_blit_pixels(memory, partial)),
                     StatusCode::Unsupported);
    rhi::Command adjacent = make_blit(8, 8, kOne);
    adjacent.dst.addr = adjacent.src.addr + kSrcPitch * kSrcHeight;
    WRINKLE_CHECK(render::sample_blit_pixels(memory, adjacent).has_value());
}

}  // namespace

int run_blit_sampler_suite() {
    test_sampler_matches_software_backend();
    test_sampler_validation();
    return wrinkle::test::failure_counter();
}
