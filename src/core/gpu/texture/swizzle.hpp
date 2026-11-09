// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Tegra BlockLinear（GOB 交织）地址算法 v0 —— 纹理引擎的第一块地基（M3.1）。
//
// 布局事实（重述自公开的 Tegra/nouveau 块线性布局；参考实现仅用于核对算法，未搬运代码）：
//   1. GOB = 64 字节 × 8 行 = 512 字节；
//   2. GOB 内按 X 交织：源 x 的 6 位（字节 0..63）散布到地址位 {0,1,2,3,5,8}，
//      源 y 的 3 位（行 0..7）散布到地址位 {4,6,7}；
//   3. GOB 之上：block_y = y>>3；垂直方向按 2^block_height_log2 个 GOB 组成 block，
//      block 之间线性排列；水平方向 stride = align64(width * bpp)，GOB 在行内线性排列；
//   4. 2D 引擎的 block_size 寄存器是位域联合：block_width bits 0:3、
//      block_height bits 4:7、block_depth bits 8:11（各自为 log2 值）。
//
// v0 范围：2D（block_width=0、block_depth=0），block_height_log2 ∈ [0,5]（1..32 GOB）。
// 越界/不支持的字段显式报错（断言式，不静默猜布局）。
#pragma once

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle::gpu::texture {

inline constexpr u32 kGobSizeX = 64;       // 字节
inline constexpr u32 kGobSizeY = 8;        // 行
inline constexpr u32 kGobSizeShift = 9;    // log2(512)
inline constexpr u32 kMaxBlockHeightLog2 = 5;

/// GOB 内地址位交织事实：x → 地址位 {0,1,2,3,5,8}；y → 地址位 {4,6,7}。
inline constexpr u64 kSwizzleXBits = 0b100101111;
inline constexpr u64 kSwizzleYBits = 0b011010000;

/// 把 value 的低位按 mask 的置位位从低到高散布（等价 x86 PDEP；软件实现保证可移植）。
[[nodiscard]] constexpr u64 pdep(u64 value, u64 mask) noexcept {
    u64 result = 0;
    for (u64 m = mask; m != 0; value >>= 1) {
        const u64 lowest = m & (0ULL - m);  // 最低置位
        if ((value & 1ULL) != 0) {
            result |= lowest;
        }
        m ^= lowest;
    }
    return result;
}

/// BlockLinear 表面内像素 (x, y) 的字节偏移（2D）。
/// stride 由 width 派生（对齐 64 字节）；block_height_log2 ∈ [0,5]。
[[nodiscard]] u64 block_linear_offset(u32 x, u32 y, u32 width, u32 bytes_per_pixel,
                                      u32 block_height_log2) noexcept;

/// BlockLinear 表面的总字节数（2D）。
[[nodiscard]] u64 block_linear_size(u32 width, u32 height, u32 bytes_per_pixel,
                                    u32 block_height_log2) noexcept;

/// 解码 2D 引擎 block_size 寄存器：block_width(bits 0:3) 必须 0、
/// block_depth(bits 8:11) 必须 0（v0 仅 2D）、block_height(bits 4:7) ∈ [0,5]。
/// 返回 block_height 的 log2；越界 → Unsupported。
[[nodiscard]] Result<u32> decode_block_size(u32 reg) noexcept;

/// 紧凑线性（pitch = width * bpp）↔ BlockLinear 整面转换。
/// span 长度必须精确等于对应布局的总字节数，否则 InvalidArgument。
[[nodiscard]] Status swizzle_image(ByteSpan block_out, ConstByteSpan linear_in, u32 width,
                                   u32 height, u32 bytes_per_pixel,
                                   u32 block_height_log2) noexcept;
[[nodiscard]] Status unswizzle_image(ByteSpan linear_out, ConstByteSpan block_in, u32 width,
                                     u32 height, u32 bytes_per_pixel,
                                     u32 block_height_log2) noexcept;

}  // namespace wrinkle::gpu::texture
