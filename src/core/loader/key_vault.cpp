// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/loader/key_vault.hpp"

#include <algorithm>
#include <utility>

#include "platform/file.hpp"

namespace wrinkle::loader {
namespace {

// 单值上限 256 字节（512 个十六进制字符），覆盖 keyblob 的 176 字节等最大条目。
constexpr std::size_t kMaxHexChars = 512;

[[nodiscard]] bool is_space(char c) noexcept { return c == ' ' || c == '\t'; }

[[nodiscard]] std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && is_space(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && is_space(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

[[nodiscard]] bool is_hex_digit(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

[[nodiscard]] u32 hex_value(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return static_cast<u32>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<u32>(c - 'a' + 10);
    }
    return static_cast<u32>(c - 'A' + 10);
}

[[nodiscard]] bool is_name_start(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

[[nodiscard]] bool is_name_char(char c) noexcept {
    return is_name_start(c) || (c >= '0' && c <= '9') || c == '_';
}

[[nodiscard]] bool is_valid_name(std::string_view name) noexcept {
    if (name.empty() || !is_name_start(name.front())) {
        return false;
    }
    for (const char c : name) {
        if (!is_name_char(c)) {
            return false;
        }
    }
    return true;
}

/// "master_key_0a" → { "master_key", 0x0A }；无 "_XX" 代际后缀 → { 原名, nullopt }。
[[nodiscard]] std::pair<std::string_view, std::optional<u32>> split_generation(
        std::string_view name) noexcept {
    if (name.size() >= 3 && name[name.size() - 3] == '_' &&
        is_hex_digit(name[name.size() - 2]) && is_hex_digit(name[name.size() - 1])) {
        const u32 gen = hex_value(name[name.size() - 2]) * 16U + hex_value(name[name.size() - 1]);
        return {name.substr(0, name.size() - 3), gen};
    }
    return {name, std::nullopt};
}

void note_family(std::vector<KeyFamilySummary>& families, std::string_view family,
                 std::optional<u32> generation) {
    const auto it = std::find_if(families.begin(), families.end(),
                                 [&](const KeyFamilySummary& f) { return f.name == family; });
    if (it == families.end()) {
        families.push_back(KeyFamilySummary{std::string{family}, 1, generation});
        return;
    }
    ++it->entry_count;
    if (generation.has_value() &&
        (!it->max_generation.has_value() || *generation > *it->max_generation)) {
        it->max_generation = generation;
    }
}

void set_diag(KeyParseDiag* diag, u32 line, std::string_view name) noexcept {
    if (diag == nullptr) {
        return;
    }
    diag->line = line;
    const std::size_t n = std::min(name.size(), sizeof(diag->name) - 1);
    for (std::size_t i = 0; i < n; ++i) {
        diag->name[i] = name[i];
    }
    diag->name[n] = '\0';
}

}  // namespace

const KeyFamilySummary* KeyReport::find_family(std::string_view name) const noexcept {
    for (const KeyFamilySummary& f : families) {
        if (f.name == name) {
            return &f;
        }
    }
    return nullptr;
}

Result<KeyVault> KeyVault::load_from_file(std::string_view path, KeyParseDiag* diag) {
    const auto contents = platform::read_file(path);
    if (!contents.has_value()) {
        return std::unexpected(make_error(StatusCode::NotFound, "keys: cannot open file"));
    }
    const std::string_view text{reinterpret_cast<const char*>(contents->data()), contents->size()};
    return parse(text, diag);
}

Result<KeyVault> KeyVault::parse(std::string_view text, KeyParseDiag* diag) {
    KeyVault vault;

    // 容忍 UTF-8 BOM（m3-user-assets.md §6 列出的易错点；标准工具输出无 BOM）。
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }

    u32 line_no = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t eol = text.find('\n', pos);
        std::string_view line =
            (eol == std::string_view::npos) ? text.substr(pos) : text.substr(pos, eol - pos);
        pos = (eol == std::string_view::npos) ? text.size() : eol + 1;
        ++line_no;

        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }

        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            set_diag(diag, line_no, {});
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "keys: missing '=' separator"));
        }

        std::string_view name = trim(line.substr(0, eq));
        bool wildcard = false;
        if (!name.empty() && name.front() == '*') {
            wildcard = true;
            name.remove_prefix(1);
            name = trim(name);  // 容忍 "* name"
        }
        if (!is_valid_name(name)) {
            set_diag(diag, line_no, name);
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "keys: invalid key name"));
        }
        for (const KeyVault::Entry& entry : vault.entries_) {
            if (entry.name == name) {
                set_diag(diag, line_no, name);
                return std::unexpected(
                    make_error(StatusCode::InvalidArgument, "keys: duplicate key name"));
            }
        }

        std::string_view value = trim(line.substr(eq + 1));
        // 行内注释：'#' 不可能出现在合法十六进制值中，直接截断后再裁空白。
        const std::size_t comment = value.find('#');
        if (comment != std::string_view::npos) {
            value = trim(value.substr(0, comment));
        }
        if (value.empty()) {
            set_diag(diag, line_no, name);
            return std::unexpected(make_error(StatusCode::InvalidArgument, "keys: empty value"));
        }
        if (value.size() % 2 != 0) {
            set_diag(diag, line_no, name);
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "keys: odd-length hex value"));
        }
        if (value.size() > kMaxHexChars) {
            set_diag(diag, line_no, name);
            return std::unexpected(
                make_error(StatusCode::OutOfRange, "keys: value too long"));
        }
        for (const char c : value) {
            if (!is_hex_digit(c)) {
                set_diag(diag, line_no, name);
                return std::unexpected(
                    make_error(StatusCode::InvalidArgument, "keys: non-hex character in value"));
            }
        }

        KeyVault::Entry entry;
        entry.name.assign(name);
        entry.value.resize(value.size() / 2);
        for (std::size_t i = 0; i < entry.value.size(); ++i) {
            entry.value[i] =
                static_cast<std::byte>(hex_value(value[i * 2]) * 16U + hex_value(value[i * 2 + 1]));
        }
        vault.entries_.push_back(std::move(entry));

        // 族统计（键名是公开命名约定，可安全进入报告）。
        const auto [family, generation] = split_generation(name);
        note_family(vault.report_.families, family, generation);
        ++vault.report_.entry_count;
        if (wildcard) {
            ++vault.report_.wildcard_count;
        }
    }

    std::sort(vault.report_.families.begin(), vault.report_.families.end(),
              [](const KeyFamilySummary& a, const KeyFamilySummary& b) { return a.name < b.name; });
    vault.report_.family_count = static_cast<u32>(vault.report_.families.size());
    return vault;
}

std::optional<ConstByteSpan> KeyVault::find(std::string_view name) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.name == name) {
            return ConstByteSpan{entry.value.data(), entry.value.size()};
        }
    }
    return std::nullopt;
}

}  // namespace wrinkle::loader
