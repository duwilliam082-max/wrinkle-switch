// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 时间抽象。除本文件的实现外，仓库任何地方都不得直接读取宿主时钟
// （Deterministic 模式要求时间只能来自 IScheduler）。
#pragma once

#include <cstdint>

namespace wrinkle::platform {

/// 单调时间，单位纳秒。仅允许在 IScheduler 的性能模式实现与 bench 中使用。
[[nodiscard]] std::uint64_t steady_nanoseconds() noexcept;

}  // namespace wrinkle::platform
