// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/loader/nro.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace wrinkle::loader {

namespace {

[[nodiscard]] bool read_u32(std::span<const std::byte> bytes, u64 at, u32& out) noexcept {
    if (at + 4 > bytes.size()) {
        return false;
    }
    u32 value = 0;
    for (u32 i = 0; i < 4; ++i) {
        value |= static_cast<u32>(std::to_integer<u8>(bytes[static_cast<std::size_t>(at + i)]))
                 << (8 * i);
    }
    out = value;
    return true;
}

[[nodiscard]] bool read_u64(std::span<const std::byte> bytes, u64 at, u64& out) noexcept {
    if (at + 8 > bytes.size()) {
        return false;
    }
    u64 value = 0;
    for (u32 i = 0; i < 8; ++i) {
        value |= static_cast<u64>(std::to_integer<u8>(bytes[static_cast<std::size_t>(at + i)]))
                 << (8 * i);
    }
    out = value;
    return true;
}

void write_u64(std::vector<std::byte>& image, u64 at, u64 value) noexcept {
    for (u32 i = 0; i < 8; ++i) {
        image[static_cast<std::size_t>(at + i)] =
            static_cast<std::byte>((value >> (8 * i)) & 0xFFu);
    }
}

[[nodiscard]] bool in_range(u64 at, u64 size, u64 limit) noexcept {
    return at <= limit && size <= limit - at;
}

/// 在镜像目标处读取 u64（不依赖 read_u64 的 span 转换）。
[[nodiscard]] u64 image_u64(const std::vector<std::byte>& image, u64 at) noexcept {
    u64 value = 0;
    for (u32 i = 0; i < 8; ++i) {
        value |= static_cast<u64>(std::to_integer<u8>(image[static_cast<std::size_t>(at + i)]))
                 << (8 * i);
    }
    return value;
}

/// dynamic 段（最多 0x1000 项，防畸形表失控）。
struct DynamicInfo {
    u64 rela_offset{0};
    u64 rela_size{0};
    u64 relr_offset{0};
    u64 relr_size{0};
    bool has_rela{false};
    bool has_relasz{false};
    bool has_relr{false};
    bool has_relrsz{false};
};

[[nodiscard]] Result<DynamicInfo> read_dynamic(std::span<const std::byte> bytes,
                                               u64 dynamic_at) noexcept {
    DynamicInfo info{};
    constexpr u32 kMaxDynamicEntries = 0x1000;
    for (u32 i = 0; i < kMaxDynamicEntries; ++i) {
        const u64 at = dynamic_at + static_cast<u64>(i) * 16u;
        u64 tag = 0;
        u64 value = 0;
        if (!read_u64(bytes, at, tag) || !read_u64(bytes, at + 8, value)) {
            return std::unexpected(
                make_error(StatusCode::OutOfRange, "nro: dynamic section truncated"));
        }
        if (tag == kDtNull) {
            return info;
        }
        switch (tag) {
        case kDtRela:
            info.rela_offset = value;
            info.has_rela = true;
            break;
        case kDtRelasz:
            info.rela_size = value;
            info.has_relasz = true;
            break;
        case kDtRelaent:
            if (value != kElf64RelaBytes) {
                return std::unexpected(
                    make_error(StatusCode::Unsupported, "nro: unexpected DT_RELAENT"));
            }
            break;
        case kDtRelr:
            info.relr_offset = value;
            info.has_relr = true;
            break;
        case kDtRelrsz:
            info.relr_size = value;
            info.has_relrsz = true;
            break;
        case kDtRelrent:
            if (value != kElf64RelrBytes) {
                return std::unexpected(
                    make_error(StatusCode::Unsupported, "nro: unexpected DT_RELRENT"));
            }
            break;
        default:
            break;  // 开放标签集：未识别 tag 按 ELF 惯例忽略
        }
    }
    return std::unexpected(make_error(StatusCode::Timeout, "nro: dynamic section without DT_NULL"));
}

/// 写入一条重定位结果（范围断言）。
[[nodiscard]] Status apply_at(std::vector<std::byte>& image, u64 target, u64 value,
                              u32& count) noexcept {
    if (!in_range(target, 8, image.size())) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "nro: relocation target outside image"));
    }
    write_u64(image, target, value);
    ++count;
    return {};
}

/// RELR 应用语义：目标处旧值 + load_base。
[[nodiscard]] Status apply_relr_at(std::vector<std::byte>& image, VAddr load_base, u64 target,
                                   u32& count) noexcept {
    if (!in_range(target, 8, image.size())) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "nro: RELR target outside image"));
    }
    return apply_at(image, target, image_u64(image, target) + load_base, count);
}

[[nodiscard]] Status apply_rela(std::vector<std::byte>& image, VAddr load_base,
                                const DynamicInfo& dynamic, u32& count) noexcept {
    if (!dynamic.has_rela && !dynamic.has_relasz) {
        return {};
    }
    if (!dynamic.has_rela || !dynamic.has_relasz) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro: incomplete DT_RELA pair"));
    }
    if (dynamic.rela_size % kElf64RelaBytes != 0) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro: DT_RELASZ not multiple of 24"));
    }
    if (!in_range(dynamic.rela_offset, dynamic.rela_size, image.size())) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "nro: RELA table outside image"));
    }
    const u32 entries = static_cast<u32>(dynamic.rela_size / kElf64RelaBytes);
    const std::span<const std::byte> table(image.data() + dynamic.rela_offset,
                                           static_cast<std::size_t>(dynamic.rela_size));
    for (u32 i = 0; i < entries; ++i) {
        const u64 at = static_cast<u64>(i) * kElf64RelaBytes;
        u64 offset = 0;
        u64 r_info = 0;
        u64 addend = 0;
        (void)read_u64(table, at, offset);
        (void)read_u64(table, at + 8, r_info);
        (void)read_u64(table, at + 16, addend);
        const u32 type = static_cast<u32>(r_info & 0xFFFFFFFFu);
        if (type != kRelocRelative) {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "nro: unsupported RELA type"));
        }
        if (auto status = apply_at(image, offset, load_base + addend, count);
            !status.has_value()) {
            return status;
        }
    }
    return {};
}

[[nodiscard]] Status apply_relr(std::vector<std::byte>& image, VAddr load_base,
                                const DynamicInfo& dynamic, u32& count) noexcept {
    if (!dynamic.has_relr && !dynamic.has_relrsz) {
        return {};
    }
    if (!dynamic.has_relr || !dynamic.has_relrsz) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro: incomplete DT_RELR pair"));
    }
    if (dynamic.relr_size % kElf64RelrBytes != 0) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro: DT_RELRSZ not multiple of 8"));
    }
    if (!in_range(dynamic.relr_offset, dynamic.relr_size, image.size())) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "nro: RELR table outside image"));
    }
    const u32 entries = static_cast<u32>(dynamic.relr_size / kElf64RelrBytes);
    u64 where = 0;  // 相对镜像起点的游标（gABI 语义）
    for (u32 i = 0; i < entries; ++i) {
        u64 entry = 0;
        (void)read_u64(std::span<const std::byte>(image), dynamic.relr_offset +
                                                              static_cast<u64>(i) * 8u,
                       entry);
        if ((entry & 1u) == 0) {
            // 偶数项：直接给出目标地址，应用后游标前进 8 字节。
            where = entry;
            if (auto status = apply_relr_at(image, load_base, where, count); !status.has_value()) {
                return status;
            }
            where += 8;
        } else {
            // 奇数项：63 位位图（entry bit 1..63 对应 where + bit*8）。
            const u64 bitmap = entry >> 1;
            for (u32 bit = 0; bit < 63; ++bit) {
                if ((bitmap & (1ULL << bit)) == 0) {
                    continue;
                }
                if (auto status = apply_relr_at(image, load_base, where + static_cast<u64>(bit) * 8u,
                                                count);
                    !status.has_value()) {
                    return status;
                }
            }
            where += 63u * 8u;
        }
    }
    return {};
}

}  // namespace

Result<NroModule> parse_nro(std::span<const std::byte> bytes, VAddr load_base) noexcept {
    if (bytes.size() < kNroHeaderBytes) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro: file shorter than header"));
    }

    NroInfo info{};
    u32 magic_ext1 = 0;
    u32 magic_ext2 = 0;
    u32 magic = 0;
    if (!read_u32(bytes, 0x00, info.entry_insn) || !read_u32(bytes, 0x04, info.mod_offset) ||
        !read_u32(bytes, 0x08, magic_ext1) || !read_u32(bytes, 0x0C, magic_ext2) ||
        !read_u32(bytes, 0x10, magic) || !read_u32(bytes, 0x18, info.file_size)) {
        return std::unexpected(make_error(StatusCode::Internal, "nro: header read failed"));
    }
    if (magic != kNroMagic) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "nro: bad NRO0 magic"));
    }
    info.homebrew_marker = magic_ext1 == 0x454D4F48u && magic_ext2 == 0x57455242u;  // HOME/BREW
    info.entry = load_base;

    if (info.file_size < kNroHeaderBytes || info.file_size > bytes.size()) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro: bad file_size"));
    }
    for (u32 i = 0; i < 3; ++i) {
        const u64 at = 0x20u + static_cast<u64>(i) * 8u;
        u32 offset = 0;
        u32 size = 0;
        if (!read_u32(bytes, at, offset) || !read_u32(bytes, at + 4, size)) {
            return std::unexpected(make_error(StatusCode::OutOfRange, "nro: segment table truncated"));
        }
        if (!in_range(offset, size, info.file_size)) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "nro: segment outside file_size"));
        }
        info.segments[i] = NroSegment{offset, size};
    }
    if (!read_u32(bytes, 0x38, info.header_bss_size)) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "nro: bss field truncated"));
    }
    info.bss_size = info.header_bss_size;

    // MOD0：存在偏移即断言其 magic 有效（断言式，不静默当作"无 MOD"）。
    u64 dynamic_at = 0;
    if (info.mod_offset != 0) {
        if (!in_range(info.mod_offset, kMod0HeaderBytes, info.file_size)) {
            return std::unexpected(
                make_error(StatusCode::OutOfRange, "nro: MOD0 header outside file"));
        }
        const u64 mod = info.mod_offset;
        u32 mod_magic = 0;
        (void)read_u32(bytes, mod, mod_magic);
        if (mod_magic != kMod0Magic) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "nro: bad MOD0 magic"));
        }
        (void)read_u32(bytes, mod + 0x04, info.dynamic_offset);
        (void)read_u32(bytes, mod + 0x08, info.bss_start);
        (void)read_u32(bytes, mod + 0x0C, info.bss_end);
        (void)read_u32(bytes, mod + 0x10, info.unwind_start);
        (void)read_u32(bytes, mod + 0x14, info.unwind_end);
        (void)read_u32(bytes, mod + 0x18, info.module_offset);
        if (info.bss_end < info.bss_start) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "nro: MOD0 bss end before start"));
        }
        info.bss_size = info.bss_end - info.bss_start;
        info.has_mod0 = true;
        dynamic_at = mod + info.dynamic_offset;
        if (!in_range(dynamic_at, 16, info.file_size)) {
            return std::unexpected(
                make_error(StatusCode::OutOfRange, "nro: dynamic section outside file"));
        }
    }

    // 镜像：页对齐文件区 + 页对齐 bss 区（其余字节零填充）。
    const u64 file_image = align_up_nro(info.file_size);
    const u64 bss_image = align_up_nro(info.bss_size);
    if (file_image > kNroMaxImageBytes || bss_image > kNroMaxImageBytes - file_image) {
        return std::unexpected(
            make_error(StatusCode::OutOfResources, "nro: image size exceeds defensive cap"));
    }
    info.image_size = file_image + bss_image;
    NroModule module{};
    module.image.assign(static_cast<std::size_t>(info.image_size), std::byte{});
    std::memcpy(module.image.data(), bytes.data(), info.file_size);

    if (info.has_mod0) {
        const std::span<const std::byte> file_bytes(module.image.data(), file_image);
        auto dynamic = read_dynamic(file_bytes, dynamic_at);
        if (!dynamic.has_value()) {
            return std::unexpected(dynamic.error());
        }
        if (auto status = apply_rela(module.image, load_base, *dynamic, info.relocations_applied);
            !status.has_value()) {
            return std::unexpected(status.error());
        }
        if (auto status = apply_relr(module.image, load_base, *dynamic, info.relocations_applied);
            !status.has_value()) {
            return std::unexpected(status.error());
        }
    }

    module.info = info;
    return module;
}

}  // namespace wrinkle::loader
