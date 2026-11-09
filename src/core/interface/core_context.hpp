// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// CoreContext —— 取代参考实现中的 Core::System 宽接口。
//
// 实证依据（docs/yuzu-analysis.md §4）：参考实现里 `Core::System&` 形式出现 2,360 次、
// 817 个文件引用它，导致"任何类都能碰到任何子系统"。本项目的对策是**接口切片注入**：
//   - 只有 CoreContext 允许持有全部引用的聚合；
//   - 其它任何模块只允许声明自己真正需要的窄接口引用（见 RoleInterfaces）；
//   - CI 架构门禁禁止 CoreContext 出现在 impl 层的构造函数签名里。
#pragma once

#include "core/interface/imemory.hpp"
#include "core/interface/ischeduler.hpp"
#include "core/interface/subsystems.hpp"

namespace wrinkle {

/// 允许出现在 bootstrap / 装配层的聚合上下文。
struct CoreContext {
    IMemory& memory;
    ICpuBackend& cpu;
    IGpu& gpu;
    IServiceRegistry& services;
    IScheduler& scheduler;
    ITrace& trace;
};

/// 例子：只需要内存与调度能力的模块，必须这样声明，而不是拿 CoreContext。
struct MemoryRoleInterfaces {
    IMemory& memory;
    IScheduler& scheduler;
};

}  // namespace wrinkle
