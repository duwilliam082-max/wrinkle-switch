// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/draw_raster.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>

#include "backend/render_software.hpp"
#include "core/interface/subsystems.hpp"

namespace wrinkle::render {

Result<std::vector<std::byte>> render_draw_pixels(const gpu::Memory& source,
                                                 const rhi::Command& command) noexcept {
    if (command.kind != rhi::Command::Kind::DrawTriangles) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "draw_raster: command is not DrawTriangles"));
    }
    const rhi::SurfaceDesc& dst = command.dst;
    if (dst.format != rhi::Format::Rgba8Unorm || dst.layout != rhi::Layout::Pitch) {
        return std::unexpected(make_error(
            StatusCode::Unsupported, "draw_raster: target requires RGBA8 Pitch surface"));
    }
    // v0 边界：zeta 写入无法经本函数的颜色回传路径同步。
    if (command.draw.depth_test.enable != 0u) {
        return std::unexpected(make_error(
            StatusCode::Unsupported, "draw_raster: depth test requires zeta write-back (M-A2)"));
    }

    constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
    const u64 row_bytes = static_cast<u64>(dst.width) * 4u;
    if (dst.width == 0 || dst.height == 0 ||
        static_cast<u64>(dst.pitch) < row_bytes ||
        static_cast<u64>(dst.pitch) > kMaxU64 / dst.height ||
        row_bytes > kMaxU64 / dst.height) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "draw_raster: bad surface geometry or overflow"));
    }
    const u64 surface_span = static_cast<u64>(dst.pitch) * dst.height;
    const u64 compact_span = row_bytes * dst.height;
    if (auto check = source.check_range(dst.addr, surface_span); !check.has_value()) {
        return std::unexpected(check.error());
    }
    if (compact_span > std::numeric_limits<std::size_t>::max()) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "draw_raster: compact output too large"));
    }

    // W2：紧凑镜像——只复制本命令实际引用的区域（目标面 + 顶点流 + 索引
    // 缓冲 + 着色器程序），不再整面复制 4 MiB + 分配 4 MiB scratch。
    struct Span {
        u64 begin{0};
        u64 end{0};
        u64 mirror_begin{0};
    };
    const rhi::DrawDesc& draw = command.draw;
    const u32 count = draw.index_count != 0 ? draw.index_count : draw.vertex_count;
    const u32 index_size = draw.index_format == rhi::IndexFormat::UnsignedByte   ? 1u
                           : draw.index_format == rhi::IndexFormat::UnsignedShort ? 2u
                                                                                   : 4u;
    std::vector<Span> spans;
    const auto add_span = [&](u64 begin, u64 end) -> Status {
        if (end < begin || end > source.size()) {
            return std::unexpected(make_error(StatusCode::OutOfRange,
                                              "draw_raster: mirror region out of memory"));
        }
        if (end > begin) {
            spans.push_back(Span{begin, end, 0});
        }
        return {};
    };
    if (auto status = add_span(dst.addr, dst.addr + surface_span); !status.has_value()) {
        return std::unexpected(status.error());
    }

    // 索引绘制：先取索引缓冲（通常很小）求实际最大顶点号，避免按 2^32 上界镜像。
    u32 max_index = draw.vertex_first;
    const u64 index_bytes =
        draw.index_count != 0
            ? (static_cast<u64>(draw.index_first) + draw.index_count) * index_size
            : 0u;
    if (index_bytes != 0) {
        if (auto status = add_span(draw.index_addr, draw.index_addr + index_bytes);
            !status.has_value()) {
            return std::unexpected(status.error());
        }
        std::vector<std::byte> indices(static_cast<std::size_t>(index_bytes));
        if (auto status = source.read(draw.index_addr, std::span<std::byte>{indices});
            !status.has_value()) {
            return std::unexpected(status.error());
        }
        for (u32 i = 0; i < draw.index_count; ++i) {
            u32 value = 0;
            std::memcpy(&value, indices.data() + static_cast<std::size_t>(i) * index_size,
                        index_size);
            max_index = std::max(max_index, value);
        }
    } else if (count != 0) {
        max_index = std::max(max_index, draw.vertex_first + count - 1u);
    }

    // +16 覆盖 position z/w（offset+8/+12）与 color 属性偏移。
    if (draw.vertex_stride != 0 &&
        static_cast<u64>(max_index) + 1u > kMaxU64 / draw.vertex_stride) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "draw_raster: vertex span overflow"));
    }
    const u64 vertex_bytes = (static_cast<u64>(max_index) + 1u) * draw.vertex_stride + 16u;
    if (auto status = add_span(draw.vertex_addr, draw.vertex_addr + vertex_bytes);
        !status.has_value()) {
        return std::unexpected(status.error());
    }
    if (draw.vertex_shader.enabled != 0) {
        const u64 shader_bytes = static_cast<u64>(draw.vertex_shader.instruction_cap) * 8u;
        if (auto status = add_span(draw.vertex_shader.addr,
                                   draw.vertex_shader.addr + shader_bytes);
            !status.has_value()) {
            return std::unexpected(status.error());
        }
    }

    // 合并重叠/相邻区间，紧凑排布到 scratch。
    std::sort(spans.begin(), spans.end(),
              [](const Span& lhs, const Span& rhs) { return lhs.begin < rhs.begin; });
    std::vector<Span> merged;
    for (const Span& span : spans) {
        if (!merged.empty() && span.begin <= merged.back().end) {
            merged.back().end = std::max(merged.back().end, span.end);
        } else {
            merged.push_back(span);
        }
    }
    u64 total = 0;
    for (const Span& span : merged) {
        if (span.end - span.begin > kMaxU64 - total) {
            return std::unexpected(make_error(StatusCode::InvalidArgument,
                                              "draw_raster: mirror size overflow"));
        }
        total += span.end - span.begin;
    }
    gpu::Memory scratch{total};
    std::vector<std::byte> bytes(static_cast<std::size_t>(total));
    u64 cursor = 0;
    for (Span& span : merged) {
        const std::size_t size = static_cast<std::size_t>(span.end - span.begin);
        if (auto status = source.read(span.begin, std::span<std::byte>{bytes.data() + cursor, size});
            !status.has_value()) {
            return std::unexpected(status.error());
        }
        if (auto status = scratch.write(cursor, ConstByteSpan{bytes.data() + cursor, size});
            !status.has_value()) {
            return std::unexpected(status.error());
        }
        span.mirror_begin = cursor;
        cursor += span.end - span.begin;
    }
    const auto remap = [&merged](u64 addr) noexcept -> u64 {
        for (const Span& span : merged) {
            if (addr >= span.begin && addr < span.end) {
                return span.mirror_begin + (addr - span.begin);
            }
        }
        return kMaxU64;  // 访问了未镜像区域：由后续 check_range 显式拒绝
    };
    rhi::Command local = command;
    local.dst.addr = remap(dst.addr);
    local.draw.vertex_addr = remap(draw.vertex_addr);
    if (index_bytes != 0) {
        local.draw.index_addr = remap(draw.index_addr);
    }
    if (draw.vertex_shader.enabled != 0) {
        local.draw.vertex_shader.addr = remap(draw.vertex_shader.addr);
    }

    SoftwareBackend backend{scratch};
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &local;
    if (auto status = backend.submit(pass); !status.has_value()) {
        return std::unexpected(status.error());
    }

    // 紧凑回传：逐行只取 width*4 字节（间距字节留在原显存，写回时不触碰）。
    std::vector<std::byte> pixels(static_cast<std::size_t>(compact_span));
    for (u32 row = 0; row < dst.height; ++row) {
        const u64 at = local.dst.addr + static_cast<u64>(row) * dst.pitch;
        auto* out = pixels.data() + static_cast<std::size_t>(row) * row_bytes;
        if (auto status = scratch.read(at, std::span<std::byte>{out, row_bytes});
            !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    return pixels;
}

}  // namespace wrinkle::render
