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
// 布局支持：RGBA8 + Pitch / BlockLinear 全组合（W4 单一实现）。
// SoftwareBackend::execute_blit_ 与 VulkanBackend 的 staging 路径共用本函数；
// 后端的实际能力集合由 IRenderBackend::supports(Layout) 协商（W1）。
#pragma once

#include <vector>

#include "core/gpu/gpu_memory.hpp"
#include "core/interface/result.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::render {

/// 统一的表面像素寻址（Pitch 行优先 / BlockLinear GOB 交织）。
/// 这是两个后端与软件光栅共用的**唯一**寻址实现，禁止再写第二份。
[[nodiscard]] u64 surface_pixel_addr(const rhi::SurfaceDesc& surface, u32 x, u32 y) noexcept;

/// P2-6：判定两个表面的显存区间是否相交（Pitch / BlockLinear 均按实际占用
/// 字节计算）。调用前须已完成 validate（保证 addr+span 不越界）。共享实现，
/// 软件后端与 Vulkan staging 路径同口径，禁止再写第二份。
[[nodiscard]] bool blit_surfaces_overlap(const rhi::SurfaceDesc& src,
                                         const rhi::SurfaceDesc& dst) noexcept;

/// 输出 dst_rect.w × dst_rect.h 个 u32 像素（行优先连续），可直接作为 staging 内容。
/// 失败时返回与 SoftwareBackend 同语义的错误码，且不产生部分结果。
[[nodiscard]] Result<std::vector<u32>> sample_blit_pixels(
    const gpu::Memory& memory, const rhi::Command& command) noexcept;

}  // namespace wrinkle::render
