// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "platform/file.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace wrinkle::platform {
namespace {

std::filesystem::path to_path(std::string_view path) {
    return std::filesystem::path(std::string{path});
}

}  // namespace

bool exists(std::string_view path) noexcept {
    std::error_code ec;
    return std::filesystem::exists(to_path(path), ec);
}

std::optional<std::vector<std::byte>> read_file(std::string_view path) noexcept {
    std::ifstream stream(to_path(path), std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }

    std::vector<char> buffer((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    std::vector<std::byte> out(buffer.size());
    std::memcpy(out.data(), buffer.data(), buffer.size());
    return out;
}

bool write_file(std::string_view path, ConstByteSpan contents) noexcept {
    std::ofstream stream(to_path(path), std::ios::binary | std::ios::trunc);
    if (!stream) {
        return false;
    }
    stream.write(reinterpret_cast<const char*>(contents.data()),
                 static_cast<std::streamsize>(contents.size()));
    return static_cast<bool>(stream);
}

std::string user_data_dir() noexcept {
#ifdef _WIN32
    if (const char* value = std::getenv("APPDATA"); value != nullptr) {
        return std::string{value} + "\\wrinkle26";
    }
    return "wrinkle26";
#else
    if (const char* value = std::getenv("XDG_DATA_HOME"); value != nullptr) {
        return std::string{value} + "/wrinkle26";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr) {
        return std::string{home} + "/.local/share/wrinkle26";
    }
    return "./wrinkle26";
#endif
}

}  // namespace wrinkle::platform
