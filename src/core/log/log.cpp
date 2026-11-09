// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/log/log.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace wrinkle::log {
namespace {

constexpr std::array<const char*, 6> kLevelNames{"TRACE", "DEBUG", "INFO ", "WARN ", "ERROR"};

std::atomic<Level> g_level{Level::Info};
std::mutex g_mutex;

}  // namespace

void set_level(Level level) noexcept { g_level.store(level, std::memory_order_relaxed); }

Level level() noexcept { return g_level.load(std::memory_order_relaxed); }

void write(Level level_value, std::string_view channel, std::string_view message) noexcept {
    // 级别判断放在这里，调用方无需手动分支（热路径仍然不应调用本函数）
    if (level_value == Level::Off || level_value < g_level.load(std::memory_order_relaxed)) {
        return;
    }

    const auto index = static_cast<std::size_t>(level_value);
    const std::string_view name = index < kLevelNames.size() ? kLevelNames[index] : "?????";

    std::lock_guard guard{g_mutex};
    std::fwrite("[", 1, 1, stderr);
    std::fwrite(name.data(), 1, name.size(), stderr);
    std::fwrite("] ", 1, 2, stderr);
    std::fwrite(channel.data(), 1, channel.size(), stderr);
    std::fwrite(": ", 1, 2, stderr);
    std::fwrite(message.data(), 1, message.size(), stderr);
    std::fwrite("\n", 1, 1, stderr);
}

}  // namespace wrinkle::log
