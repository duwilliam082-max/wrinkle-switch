// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Blit 最近邻采样（纯函数，无 GPU 依赖）。
//
// 为什么独立成模块：Vulkan 后端的设备路径可能受驱动/CI 环境限制，但采样语义
// 必须能被持续验证。本函数与 SoftwareBackend::execute_blit_ 使用同一份 RHI 契约
// （32.32 step、逐采样点边界强校验、错误码），供两个后端与单元测试共用，
// 从而在纯软件构建里也能做"采样逻辑 ↔ 软件后端"的黄金对照。
//
// v0 边界：仅 RGBA8 + Pitch→Pitch；BlockLinear 显式 Unsupported。
#pragma once

#include <vector>

#include "core/gpu/gpu_memory.hpp"
#include "core/interface/result.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::render {

/// 输出 dst_rect.w × dst_rect.h 个 u32 像素（行优先连续），可直接作为 staging 内容。
/// 失败时返回与 SoftwareBackend 同语义的错误码，且不产生部分结果。
[[nodiscard]] Result<std::vector<u32>> sample_blit_pixels(
    const gpu::Memory& memory, const rhi::Command& command) noexcept;

}  // namespace wrinkle::render
