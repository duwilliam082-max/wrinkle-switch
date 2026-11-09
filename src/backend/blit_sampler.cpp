// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/blit_sampler.hpp"

#include <limits>

namespace wrinkle::render {

namespace {

[[nodiscard]] Status validate(const rhi::SurfaceDesc& surface,
                              const gpu::Memory& memory) noexcept {
    if (surface.format != rhi::Format::Rgba8Unorm ||
        surface.layout != rhi::Layout::Pitch) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "blit_sampler: requires RGBA8 Pitch surfaces"));
    }
    constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
    const u64 row_bytes = static_cast<u64>(surface.width) * 4u;
    if (surface.width == 0 || surface.height == 0 ||
        static_cast<u64>(surface.pitch) < row_bytes ||
        static_cast<u64>(surface.pitch) > kMaxU64 / surface.height) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "blit_sampler: bad surface geometry"));
    }
    return memory.check_range(surface.addr,
                              static_cast<u64>(surface.pitch) * surface.height);
}

}  // namespace

Result<std::vector<u32>> sample_blit_pixels(const gpu::Memory& memory,
                                            const rhi::Command& command) noexcept {
    if (auto check = validate(command.src, memory); !check.has_value()) {
        return std::unexpected(check.error());
    }
    if (auto check = validate(command.dst, memory); !check.has_value()) {
        return std::unexpected(check.error());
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
            const u64 addr = command.src.addr + sample_y * command.src.pitch + sample_x * 4u;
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
