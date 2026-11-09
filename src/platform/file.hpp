// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 文件 IO 抽象。core 不允许出现 #ifdef _WIN32 / POSIX 分支，平台差异只允许落在本文件。
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/interface/types.hpp"

namespace wrinkle::platform {

[[nodiscard]] bool exists(std::string_view path) noexcept;

/// 读取整个文件；失败返回 nullopt（不抛异常）。
[[nodiscard]] std::optional<std::vector<std::byte>> read_file(std::string_view path) noexcept;

[[nodiscard]] bool write_file(std::string_view path, ConstByteSpan contents) noexcept;

/// 用户数据目录。用户自持的系统档案等资产都必须从这里加载，而不是内嵌进二进制
/// （参见 docs/yuzu-analysis.md §6.3：参考实现把 73k 行厂商字体数据编进了源码）。
[[nodiscard]] std::string user_data_dir() noexcept;

}  // namespace wrinkle::platform
