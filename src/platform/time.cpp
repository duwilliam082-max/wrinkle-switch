// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "platform/time.hpp"

#ifdef _WIN32

// Windows：steady_clock 在不同运行时上的分辨率不一致（部分运行时只有毫秒级），
// 而基准测量需要亚微秒级精度，因此直接使用 QueryPerformanceCounter。
// 平台相关的头文件只允许出现在本文件（src/platform/）中。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace wrinkle::platform {

std::uint64_t steady_nanoseconds() noexcept {
    static const std::uint64_t frequency = [] {
        LARGE_INTEGER value{};
        ::QueryPerformanceFrequency(&value);
        return static_cast<std::uint64_t>(value.QuadPart);
    }();

    LARGE_INTEGER counter{};
    ::QueryPerformanceCounter(&counter);

    if (frequency == 0) {
        return 0;
    }
    // 换算为纳秒：counter / frequency * 1e9，拆分为两步避免溢出
    const auto seconds = static_cast<std::uint64_t>(counter.QuadPart) / frequency;
    const auto remainder = static_cast<std::uint64_t>(counter.QuadPart) % frequency;
    return seconds * 1'000'000'000ULL + (remainder * 1'000'000'000ULL) / frequency;
}

}  // namespace wrinkle::platform

#else  // !_WIN32

#include <chrono>

namespace wrinkle::platform {

std::uint64_t steady_nanoseconds() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

}  // namespace wrinkle::platform

#endif  // _WIN32
