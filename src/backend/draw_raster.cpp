// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/draw_raster.hpp"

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

    // 整面镜像：所有显存引用（顶点 / 索引 / 着色器程序 / 目标像素）随同一个
    // 地址空间一起复制，避免逐个区域枚举造成的遗漏与地址重叠问题。
    gpu::Memory scratch{source.size()};
    std::vector<std::byte> mirror(static_cast<std::size_t>(source.size()));
    if (auto status = source.read(0, mirror); !status.has_value()) {
        return std::unexpected(status.error());
    }
    if (auto status = scratch.write(0, mirror); !status.has_value()) {
        return std::unexpected(status.error());
    }

    SoftwareBackend backend{scratch};
    RenderPassView pass{};
    pass.command_count = 1;
    pass.commands = &command;
    if (auto status = backend.submit(pass); !status.has_value()) {
        return std::unexpected(status.error());
    }

    // 紧凑回传：逐行只取 width*4 字节（间距字节留在原显存，写回时不触碰）。
    std::vector<std::byte> pixels(static_cast<std::size_t>(compact_span));
    for (u32 row = 0; row < dst.height; ++row) {
        const u64 at = dst.addr + static_cast<u64>(row) * dst.pitch;
        auto* out = pixels.data() + static_cast<std::size_t>(row) * row_bytes;
        if (auto status = scratch.read(at, std::span<std::byte>{out, row_bytes});
            !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    return pixels;
}

}  // namespace wrinkle::render
