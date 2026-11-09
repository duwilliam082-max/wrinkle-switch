// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/gpu/gpu_memory.hpp"

#include <cstring>

namespace wrinkle::gpu {

namespace {
constexpr u64 kFnvOffsetBasis = 0xcbf2'9ce4'8422'2325ULL;
constexpr u64 kFnvPrime = 0x0000'0100'0000'01b3ULL;
}  // namespace

Memory::Memory(u64 size) : storage_(static_cast<std::size_t>(size), std::byte{}) {}

Status Memory::check_range(u64 addr, u64 bytes) const noexcept {
    const u64 total = size();
    if (addr > total || bytes > total - addr) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "gpu: memory range out of bounds"));
    }
    return {};
}

Status Memory::read(u64 addr, ByteSpan out) const noexcept {
    if (auto check = check_range(addr, static_cast<u64>(out.size())); !check.has_value()) {
        return check;
    }
    std::memcpy(out.data(), storage_.data() + addr, out.size());
    return {};
}

Status Memory::write(u64 addr, ConstByteSpan in) noexcept {
    if (auto check = check_range(addr, static_cast<u64>(in.size())); !check.has_value()) {
        return check;
    }
    std::memcpy(storage_.data() + addr, in.data(), in.size());
    return {};
}

Status Memory::fill32(u64 addr, u64 count, u32 value) noexcept {
    // count * 4 可能溢出，先按 u32 个数校验。
    const u64 total = size();
    if (addr > total || count > (total - addr) / 4) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "gpu: fill32 range out of bounds"));
    }
    const std::byte bytes[]{
        static_cast<std::byte>(value & 0xFFu),
        static_cast<std::byte>((value >> 8) & 0xFFu),
        static_cast<std::byte>((value >> 16) & 0xFFu),
        static_cast<std::byte>((value >> 24) & 0xFFu),
    };
    for (u64 i = 0; i < count; ++i) {
        std::memcpy(storage_.data() + addr + i * 4, bytes, sizeof(bytes));
    }
    return {};
}

Result<u32> Memory::read32(u64 addr) const noexcept {
    if (auto check = check_range(addr, 4); !check.has_value()) {
        return std::unexpected(check.error());
    }
    u32 value = 0;
    std::memcpy(&value, storage_.data() + addr, sizeof(value));
    return value;
}

Status Memory::write32(u64 addr, u32 value) noexcept {
    if (auto check = check_range(addr, 4); !check.has_value()) {
        return check;
    }
    std::memcpy(storage_.data() + addr, &value, sizeof(value));
    return {};
}

Result<u64> Memory::hash(u64 addr, u64 bytes) const noexcept {
    if (auto check = check_range(addr, bytes); !check.has_value()) {
        return std::unexpected(check.error());
    }
    u64 digest = kFnvOffsetBasis;
    const auto* cursor = storage_.data() + addr;
    for (u64 i = 0; i < bytes; ++i) {
        digest ^= static_cast<u64>(std::to_integer<unsigned char>(cursor[i]));
        digest *= kFnvPrime;
    }
    return digest;
}

}  // namespace wrinkle::gpu
