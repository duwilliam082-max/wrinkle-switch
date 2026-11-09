// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M-A3：DrawTriangles 结果纯函数黄金用例（无需 GPU；四预设均可跑）。
// 对照对象：SoftwareBackend 在同一条 RHI 命令上的真实显存输出。
#include "check.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>

#include "backend/draw_raster.hpp"
#include "backend/render_software.hpp"
#include "core/gpu/gpu_memory.hpp"
#include "core/interface/subsystems.hpp"
#include "rhi/rhi.hpp"

namespace {

using namespace wrinkle;

constexpr u64 kRtAddr = 0x100000;
constexpr u32 kWidth = 8;
constexpr u32 kHeight = 8;
constexpr u32 kPitch = 64;  // > width*4 = 32，含间距字节
constexpr u64 kVertsAddr = 0x200000;
constexpr u64 kIndexAddr = 0x210000;
constexpr u32 kSolid = 0xFF00CC66u;
constexpr u32 kNoise = 0x5A5A5A5Au;

template <typename T>
[[nodiscard]] StatusCode code_of(const Result<T>& result) noexcept {
    return result.has_value() ? StatusCode::Ok : result.error().code;
}

struct Vertex {
    float x;
    float y;
    u32 color;
};
static_assert(sizeof(Vertex) == 12);
static_assert(std::is_trivially_copyable_v<Vertex>);

void put_vertex(gpu::Memory& memory, u64 at, float x, float y, u32 color) noexcept {
    const Vertex vertex{x, y, color};
    (void)memory.write(at, std::as_bytes(std::span<const Vertex>{&vertex, 1}));
}

/// 8×8 表面、NDC(-1..1) → 屏幕(0..8)；左下三角形覆盖 px+py 较小区域。
rhi::Command make_draw() {
    rhi::Command command{};
    command.kind = rhi::Command::Kind::DrawTriangles;
    command.dst = rhi::SurfaceDesc{kRtAddr,  kWidth, kHeight, kPitch,
                                   rhi::Format::Rgba8Unorm, rhi::Layout::Pitch, 0};
    command.draw.vertex_addr = kVertsAddr;
    command.draw.vertex_stride = sizeof(Vertex);
    command.draw.vertex_count = 3;
    command.draw.position_offset = 0;
    command.draw.color_offset = 8;
    command.draw.viewport_scale_x = 4.0f;
    command.draw.viewport_scale_y = 4.0f;
    command.draw.viewport_translate_x = 4.0f;
    command.draw.viewport_translate_y = 4.0f;
    command.draw.topology = rhi::Topology::Triangles;
    return command;
}

/// 底噪 + 三个顶点（与 reference 显存完全同构）。
void fill_fixture(gpu::Memory& memory) noexcept {
    const std::vector<std::byte> noise(kPitch * kHeight, std::byte{0x5A});
    (void)memory.write(kRtAddr, noise);
    put_vertex(memory, kVertsAddr + 0 * sizeof(Vertex), -1.0f, -1.0f, kSolid);
    put_vertex(memory, kVertsAddr + 1 * sizeof(Vertex), 1.0f, -1.0f, kSolid);
    put_vertex(memory, kVertsAddr + 2 * sizeof(Vertex), -1.0f, 1.0f, kSolid);
}

[[nodiscard]] u32 pixel_at(const std::vector<std::byte>& pixels, u32 x, u32 y) noexcept {
    u32 value = 0;
    std::memcpy(&value, pixels.data() + (static_cast<std::size_t>(y) * kWidth + x) * 4, 4);
    return value;
}

void test_draw_raster_matches_software() {
    gpu::Memory source;
    fill_fixture(source);
    const rhi::Command command = make_draw();

    auto pixels = render::render_draw_pixels(source, command);
    WRINKLE_CHECK(pixels.has_value());
    if (!pixels.has_value()) {
        return;
    }
    // 紧凑输出：只含像素区，不含 pitch 间距。
    WRINKLE_CHECK_EQ(pixels->size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);

    // 独立参考：同一条命令直接交给软件后端。
    gpu::Memory reference;
    fill_fixture(reference);
    render::SoftwareBackend backend{reference};
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &command;
    WRINKLE_CHECK(backend.submit(pass).has_value());

    u32 changed = 0;
    u32 untouched = 0;
    for (u32 y = 0; y < kHeight; ++y) {
        for (u32 x = 0; x < kWidth; ++x) {
            const u32 got = pixel_at(*pixels, x, y);
            const u32 expected = reference.read32(kRtAddr + y * kPitch + x * 4).value_or(0);
            WRINKLE_CHECK_EQ(got, expected);
            if (got == kSolid) {
                ++changed;
            }
            if (got == kNoise) {
                ++untouched;
            }
        }
    }
    // 区分性：确实是"有绘制"，且不是整面覆盖（否则黄金无意义）。
    WRINKLE_CHECK(changed > 0);
    WRINKLE_CHECK(untouched > 0);
    std::printf("[PASS] draw_raster vs software: %ux%u, %u changed / %u untouched\n", kWidth,
                kHeight, changed, untouched);

    // 源显存不被修改（纯函数语义）。
    WRINKLE_CHECK_EQ(source.read32(kRtAddr).value_or(0), kNoise);
    // 同输入双跑逐字节一致。
    auto replay = render::render_draw_pixels(source, command);
    WRINKLE_CHECK(replay.has_value());
    WRINKLE_CHECK(*replay == *pixels);
}

void test_draw_raster_indexed_and_shader_mirror() {
    // 整面镜像的实证：索引缓冲位于另一地址，仍可被同一条命令引用。
    gpu::Memory source;
    const std::vector<std::byte> noise(kPitch * kHeight, std::byte{0x5A});
    (void)source.write(kRtAddr, noise);
    put_vertex(source, kVertsAddr + 0 * sizeof(Vertex), -1.0f, -1.0f, kSolid);
    put_vertex(source, kVertsAddr + 1 * sizeof(Vertex), 1.0f, -1.0f, kSolid);
    put_vertex(source, kVertsAddr + 2 * sizeof(Vertex), 1.0f, 1.0f, kSolid);
    put_vertex(source, kVertsAddr + 3 * sizeof(Vertex), -1.0f, 1.0f, kSolid);
    const std::array<u16, 6> indices{0, 1, 2, 0, 2, 3};
    (void)source.write(kIndexAddr, std::as_bytes(std::span<const u16>{indices}));

    rhi::Command command = make_draw();
    command.draw.index_addr = kIndexAddr;
    command.draw.index_count = 6;
    command.draw.index_format = rhi::IndexFormat::UnsignedShort;
    command.draw.vertex_count = 0;  // 索引绘制时忽略

    auto pixels = render::render_draw_pixels(source, command);
    WRINKLE_CHECK(pixels.has_value());

    gpu::Memory reference;
    (void)reference.write(kRtAddr, noise);
    for (u32 i = 0; i < 4; ++i) {
        const float xs[4]{-1.0f, 1.0f, 1.0f, -1.0f};
        const float ys[4]{-1.0f, -1.0f, 1.0f, 1.0f};
        put_vertex(reference, kVertsAddr + i * sizeof(Vertex), xs[i], ys[i], kSolid);
    }
    (void)reference.write(kIndexAddr, std::as_bytes(std::span<const u16>{indices}));
    render::SoftwareBackend backend{reference};
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &command;
    WRINKLE_CHECK(backend.submit(pass).has_value());
    if (!pixels.has_value()) {
        return;
    }
    for (u32 y = 0; y < kHeight; ++y) {
        for (u32 x = 0; x < kWidth; ++x) {
            WRINKLE_CHECK_EQ(pixel_at(*pixels, x, y),
                             reference.read32(kRtAddr + y * kPitch + x * 4).value_or(0));
        }
    }
    std::printf("[PASS] draw_raster indexed quad: mirror covers index buffer\n");
}

void test_draw_raster_validation() {
    gpu::Memory memory;
    fill_fixture(memory);

    // 非 DrawTriangles / 非 RGBA8 / 非 Pitch / 深度开启 → 显式错误。
    rhi::Command wrong_kind = make_draw();
    wrong_kind.kind = rhi::Command::Kind::Clear;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, wrong_kind)),
                     StatusCode::InvalidArgument);
    rhi::Command bad_format = make_draw();
    bad_format.dst.format = rhi::Format::Unknown;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, bad_format)),
                     StatusCode::Unsupported);
    rhi::Command block = make_draw();
    block.dst.layout = rhi::Layout::BlockLinear;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, block)),
                     StatusCode::Unsupported);
    rhi::Command depth = make_draw();
    depth.draw.depth_test.enable = 1;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, depth)),
                     StatusCode::Unsupported);

    // 几何与越界。
    rhi::Command zero = make_draw();
    zero.dst.width = 0;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, zero)),
                     StatusCode::InvalidArgument);
    rhi::Command narrow = make_draw();
    narrow.dst.pitch = kWidth * 4 - 1;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, narrow)),
                     StatusCode::InvalidArgument);
    rhi::Command out_of_range = make_draw();
    out_of_range.dst.addr = memory.size() - 8;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, out_of_range)),
                     StatusCode::OutOfRange);

    // 软件后端的错误一路传播（不静默吞掉）：空绘制 / 非法顶点布局。
    rhi::Command empty = make_draw();
    empty.draw.vertex_count = 0;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, empty)),
                     StatusCode::InvalidArgument);
    rhi::Command bad_stride = make_draw();
    bad_stride.draw.vertex_stride = 4;
    WRINKLE_CHECK_EQ(code_of(render::render_draw_pixels(memory, bad_stride)),
                     StatusCode::InvalidArgument);
}

}  // namespace

int run_draw_raster_suite() {
    test_draw_raster_matches_software();
    test_draw_raster_indexed_and_shader_mirror();
    test_draw_raster_validation();
    return wrinkle::test::failure_counter();
}
