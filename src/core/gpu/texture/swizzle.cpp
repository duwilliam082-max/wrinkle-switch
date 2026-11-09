// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/gpu/texture/swizzle.hpp"

#include <cstring>

namespace wrinkle::gpu::texture {

namespace {

/// align64(字节数)
[[nodiscard]] constexpr u64 align64(u64 value) noexcept {
    return (value + kGobSizeX - 1) & ~static_cast<u64>(kGobSizeX - 1);
}

}  // namespace

u64 block_linear_offset(u32 x, u32 y, u32 width, u32 bytes_per_pixel,
                        u32 block_height_log2) noexcept {
    const u64 x_bytes = static_cast<u64>(x) * bytes_per_pixel;
    const u64 stride = align64(static_cast<u64>(width) * bytes_per_pixel);
    const u64 gobs_in_x = stride >> 6;
    const u64 block_size = gobs_in_x << (kGobSizeShift + block_height_log2);

    const u64 block_y = static_cast<u64>(y) / kGobSizeY;
    const u64 block_height = 1ULL << block_height_log2;
    const u64 offset_y = (block_y / block_height) * block_size +
                         ((block_y % block_height) << kGobSizeShift);
    const u64 offset_x = (x_bytes >> 6) << (kGobSizeShift + block_height_log2);
    // GOB 内：x 与 y 的位散布到互不相交的地址位（并集即偏移）。
    const u64 in_gob = pdep(x_bytes & 63, kSwizzleXBits) |
                       pdep(static_cast<u64>(y) % kGobSizeY, kSwizzleYBits);
    return offset_x + offset_y + in_gob;
}

u64 block_linear_size(u32 width, u32 height, u32 bytes_per_pixel,
                      u32 block_height_log2) noexcept {
    const u64 stride = align64(static_cast<u64>(width) * bytes_per_pixel);
    const u64 gobs_in_x = stride >> 6;
    const u64 block_size = gobs_in_x << (kGobSizeShift + block_height_log2);
    const u64 gob_rows = (static_cast<u64>(height) + kGobSizeY - 1) / kGobSizeY;
    const u64 block_height = 1ULL << block_height_log2;
    const u64 blocks = (gob_rows + block_height - 1) / block_height;
    return blocks * block_size;
}

Result<u32> decode_block_size(u32 reg) noexcept {
    const u32 block_width = reg & 0xFu;
    const u32 block_height = (reg >> 4) & 0xFu;
    const u32 block_depth = (reg >> 8) & 0xFu;
    if (block_width != 0) {
        return std::unexpected(make_error(StatusCode::Unsupported, "texture: block_width must be zero"));
    }
    if (block_depth != 0) {
        return std::unexpected(make_error(StatusCode::Unsupported, "texture: v0 is 2D only"));
    }
    if (block_height > kMaxBlockHeightLog2) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "texture: block_height out of range"));
    }
    return block_height;
}

Status swizzle_image(ByteSpan block_out, ConstByteSpan linear_in, u32 width, u32 height,
                     u32 bytes_per_pixel, u32 block_height_log2) noexcept {
    const u64 linear_bytes = static_cast<u64>(width) * height * bytes_per_pixel;
    const u64 block_bytes = block_linear_size(width, height, bytes_per_pixel, block_height_log2);
    if (linear_in.size() != linear_bytes || block_out.size() != block_bytes) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "texture: swizzle size mismatch"));
    }
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u64 linear_off = (static_cast<u64>(y) * width + x) * bytes_per_pixel;
            const u64 block_off = block_linear_offset(x, y, width, bytes_per_pixel, block_height_log2);
            std::memcpy(block_out.data() + block_off, linear_in.data() + linear_off, bytes_per_pixel);
        }
    }
    return {};
}

Status unswizzle_image(ByteSpan linear_out, ConstByteSpan block_in, u32 width, u32 height,
                       u32 bytes_per_pixel, u32 block_height_log2) noexcept {
    const u64 linear_bytes = static_cast<u64>(width) * height * bytes_per_pixel;
    const u64 block_bytes = block_linear_size(width, height, bytes_per_pixel, block_height_log2);
    if (linear_out.size() != linear_bytes || block_in.size() != block_bytes) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "texture: unswizzle size mismatch"));
    }
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u64 linear_off = (static_cast<u64>(y) * width + x) * bytes_per_pixel;
            const u64 block_off = block_linear_offset(x, y, width, bytes_per_pixel, block_height_log2);
            std::memcpy(linear_out.data() + linear_off, block_in.data() + block_off, bytes_per_pixel);
        }
    }
    return {};
}

}  // namespace wrinkle::gpu::texture
