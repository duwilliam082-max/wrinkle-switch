// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// core 的基础标量类型。这一层刻意保持"无依赖"，任何模块都可以安全包含。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace wrinkle {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s8 = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using s64 = std::int64_t;
using f32 = float;
using f64 = double;

/// 客户机虚拟地址。刻意不用强类型包装：快路径上零成本。
using VAddr = u64;
/// 客户机物理地址
using PAddr = u64;
/// 宿主指针别名
using HostPtr = std::byte*;

using ByteSpan = std::span<std::byte>;
using ConstByteSpan = std::span<const std::byte>;

}  // namespace wrinkle
