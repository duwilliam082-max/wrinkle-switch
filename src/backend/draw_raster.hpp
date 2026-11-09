// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// DrawTriangles 的确定性像素结果（纯函数，无 GPU 依赖）。
//
// 设计动机：Vulkan 后端的设备路径可能受驱动/CI 环境限制，但绘制语义必须能被
// 持续验证且两后端不得分叉。本函数把"同一条 rhi::Command 交给确定性软件
// 光栅化器"的结果抽成可复用产物，供：
//   * VulkanBackend（M-A3）：作为 staging 内容 → GPU vkCmdCopyBuffer → 读回写回；
//   * 单元测试（四预设可跑）：与 SoftwareBackend 直接执行的帧哈希黄金对照。
//
// 零分叉保证：像素由**同一个** SoftwareBackend::submit 计算，不是第二份实现；
// 软件后端本身零改动 → 九个冒烟帧哈希锚点零风险。
//
// v0 形态（诚实边界）：
//   * 整面镜像 source 显存（4 MiB memcpy/次），使顶点流、索引缓冲、着色器程序、
//     目标像素等所有引用在镜像内可用——因此索引绘制 / Strip·Fan 拓扑 /
//     顶点着色器 / Alpha 混合均天然可用；
//   * 深度测试开启时显式 Unsupported：软件后端会写 zeta 表面，而本函数只回传
//     目标颜色表面，无法把 zeta 变更同步回调用方显存（M-A2 再统一）；
//   * 未使用 VkImage / 图形管线；不声称 GPU 光栅化能力。
#pragma once

#include <cstddef>
#include <vector>

#include "core/gpu/gpu_memory.hpp"
#include "core/interface/result.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::render {

/// 返回 dst 像素区的**紧凑** RGBA8 缓冲：height 行 × (width × 4) 字节，
/// 不含 pitch 间距字节（间距在写回时保持调用方显存原值）。
/// 失败时不产生部分结果；错误码与 SoftwareBackend 同语义。
[[nodiscard]] Result<std::vector<std::byte>> render_draw_pixels(
    const gpu::Memory& source, const rhi::Command& command) noexcept;

}  // namespace wrinkle::render
