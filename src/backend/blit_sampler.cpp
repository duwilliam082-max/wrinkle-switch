// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/blit_sampler.hpp"

#include <limits>

#include "core/gpu/texture/swizzle.hpp"

namespace wrinkle::render {

u64 surface_pixel_addr(const rhi::SurfaceDesc& surface, u32 x, u32 y) noexcept {
    if (surface.layout == rhi::Layout::Pitch) {
        return surface.addr + static_cast<u64>(y) * surface.pitch + static_cast<u64>(x) * 4u;
    }
    return surface.addr +
           gpu::texture::block_linear_offset(x, y, surface.width, 4u, surface.block_height_log2);
}

namespace {

[[nodiscard]] Status validate(const rhi::SurfaceDesc& surface,
                              const gpu::Memory& memory) noexcept {
    if (surface.format != rhi::Format::Rgba8Unorm) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "blit_sampler: requires RGBA8 surfaces"));
    }
    if (surface.width == 0 || surface.height == 0) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "blit_sampler: bad surface geometry"));
    }
    constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
    if (surface.layout == rhi::Layout::Pitch) {
        const u64 row_bytes = static_cast<u64>(surface.width) * 4u;
        if (static_cast<u64>(surface.pitch) < row_bytes ||
            static_cast<u64>(surface.pitch) > kMaxU64 / surface.height) {
            return std::unexpected(make_error(StatusCode::InvalidArgument,
                                              "blit_sampler: bad surface geometry"));
        }
        return memory.check_range(surface.addr,
                                  static_cast<u64>(surface.pitch) * surface.height);
    }
    if (surface.layout == rhi::Layout::BlockLinear) {
        return memory.check_range(
            surface.addr,
            gpu::texture::block_linear_size(surface.width, surface.height, 4u,
                                            surface.block_height_log2));
    }
    return std::unexpected(
        make_error(StatusCode::Unsupported, "blit_sampler: unknown surface layout"));
}

}  // namespace

bool blit_surfaces_overlap(const rhi::SurfaceDesc& src,
                           const rhi::SurfaceDesc& dst) noexcept {
    const auto span = [](const rhi::SurfaceDesc& surface) noexcept -> u64 {
        if (surface.layout == rhi::Layout::BlockLinear) {
            return gpu::texture::block_linear_size(surface.width, surface.height, 4u,
                                                    surface.block_height_log2);
        }
        return static_cast<u64>(surface.pitch) * surface.height;
    };
    const u64 src_end = src.addr + span(src);
    const u64 dst_end = dst.addr + span(dst);
    return src.addr < dst_end && dst.addr < src_end;
}

Result<std::vector<u32>> sample_blit_pixels(const gpu::Memory& memory,
                                            const rhi::Command& command) noexcept {
    if (auto check = validate(command.src, memory); !check.has_value()) {
        return std::unexpected(check.error());
    }
    if (auto check = validate(command.dst, memory); !check.has_value()) {
        return std::unexpected(check.error());
    }
    // P2-6：重叠拷贝会先写后读污染源数据（非 memmove 语义）；断言式拒绝。
    // 共享实现保证两后端同错误码（软件后端 execute_blit_ 也走本函数）。
    if (blit_surfaces_overlap(command.src, command.dst)) {
        return std::unexpected(make_error(
            StatusCode::Unsupported, "blit_sampler: overlapping src/dst surfaces"));
    }
    const rhi::Rect& sr = command.src_rect;
    const rhi::Rect& dr = command.dst_rect;
    if (sr.w <= 0 || sr.h <= 0 || dr.w <= 0 || dr.h <= 0) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "blit_sampler: empty blit rect"));
    }
    if (sr.x < 0 || sr.y < 0 || dr.x < 0 || dr.y < 0) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "blit_sampler: negative blit origin"));
    }
    const u32 usx = static_cast<u32>(sr.x);
    const u32 usy = static_cast<u32>(sr.y);
    const u32 udx = static_cast<u32>(dr.x);
    const u32 udy = static_cast<u32>(dr.y);
    const u32 dww = static_cast<u32>(dr.w);
    const u32 dhh = static_cast<u32>(dr.h);
    constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
    if (static_cast<u64>(udx) + dww > command.dst.width ||
        static_cast<u64>(udy) + dhh > command.dst.height) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "blit_sampler: dst rect out of surface"));
    }
    if (command.step_x > kMaxU64 / dww || command.step_y > kMaxU64 / dhh) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "blit_sampler: step overflow"));
    }
    if (static_cast<u64>(dww) > kMaxU64 / dhh) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "blit_sampler: pixel count overflow"));
    }

    std::vector<u32> pixels(static_cast<std::size_t>(dww) * dhh, 0u);
    for (u32 row = 0; row < dhh; ++row) {
        const u64 sample_y = usy + ((static_cast<u64>(row) * command.step_y) >> 32);
        if (sample_y >= command.src.height) {
            return std::unexpected(make_error(
                StatusCode::OutOfRange, "blit_sampler: sampled row out of surface"));
        }
        for (u32 col = 0; col < dww; ++col) {
            const u64 sample_x = usx + ((static_cast<u64>(col) * command.step_x) >> 32);
            if (sample_x >= command.src.width) {
                return std::unexpected(make_error(
                    StatusCode::OutOfRange, "blit_sampler: sampled col out of surface"));
            }
            const u64 addr = surface_pixel_addr(command.src, static_cast<u32>(sample_x),
                                                static_cast<u32>(sample_y));
            auto pixel = memory.read32(addr);
            if (!pixel.has_value()) {
                return std::unexpected(pixel.error());
            }
            pixels[static_cast<std::size_t>(row) * dww + col] = *pixel;
        }
    }
    return pixels;
}

}  // namespace wrinkle::render
