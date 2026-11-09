// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/loader/firmware_catalog.hpp"

#include <filesystem>
#include <string>
#include <system_error>

namespace wrinkle::loader {
namespace {

[[nodiscard]] bool has_extension_ci(const std::filesystem::path& p, std::string_view ext) noexcept {
    const std::string ext_str = p.extension().string();
    const std::string_view e{ext_str};
    if (e.size() != ext.size()) {
        return false;
    }
    for (std::size_t i = 0; i < e.size(); ++i) {
        char c = e[i];
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        if (c != ext[i]) {
            return false;
        }
    }
    return true;
}

}  // namespace

Result<FirmwareReport> scan_firmware_directory(std::string_view path) {
    const std::filesystem::path root{std::string{path}};
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return std::unexpected(make_error(StatusCode::NotFound, "firmware: directory not found"));
    }

    FirmwareReport out;

    // 顶层子目录数（Ryujinx 固件布局：00/ 01/ ... 每目录一个 NCA）。
    for (const std::filesystem::directory_entry& entry :
         std::filesystem::directory_iterator(root, ec)) {
        std::error_code kind_ec;
        if (entry.is_directory(kind_ec)) {
            ++out.directory_count;
        }
    }

    // 递归统计 .nca / .nsp（跳过无权限子树；结果仍是确定性快照）。
    std::filesystem::recursive_directory_iterator it(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    std::filesystem::recursive_directory_iterator end;
    while (it != end && !ec) {
        std::error_code kind_ec;
        if (it->is_regular_file(kind_ec)) {
            if (has_extension_ci(it->path(), ".nca")) {
                ++out.nca_count;
                std::error_code size_ec;
                const auto size = it->file_size(size_ec);
                if (!size_ec) {
                    out.nca_bytes += size;
                }
            } else if (has_extension_ci(it->path(), ".nsp")) {
                ++out.nsp_count;
            }
        }
        it.increment(ec);
    }

    return out;
}

}  // namespace wrinkle::loader
