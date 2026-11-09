// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 统一日志入口。硬性要求：
//   - 默认关闭 trace 级；
//   - 绝不记录内存内容、密钥、用户路径、个人信息；
//   - 热路径禁止调用（日志必须有自己的级别判断，调用方不必手动 if）。
#pragma once

#include <string_view>

#include "core/interface/types.hpp"

namespace wrinkle::log {

enum class Level : u8 {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Off,
};

void set_level(Level level) noexcept;
[[nodiscard]] Level level() noexcept;

void write(Level level, std::string_view channel, std::string_view message) noexcept;

inline void trace(std::string_view channel, std::string_view message) noexcept {
    write(Level::Trace, channel, message);
}

inline void debug(std::string_view channel, std::string_view message) noexcept {
    write(Level::Debug, channel, message);
}

inline void info(std::string_view channel, std::string_view message) noexcept {
    write(Level::Info, channel, message);
}

inline void warn(std::string_view channel, std::string_view message) noexcept {
    write(Level::Warn, channel, message);
}

inline void error(std::string_view channel, std::string_view message) noexcept {
    write(Level::Error, channel, message);
}

}  // namespace wrinkle::log
