// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// VulkanBackend —— 离屏真实 GPU 后端（ADR 0008 / R1.2 Step 1）。
//
// 契约：与 SoftwareBackend 共享 IRenderBackend / rhi::Command，零契约分叉。
// 依赖：Vulkan-Headers（FetchContent 固定 commit，仅 WRINKLE_ENABLE_VULKAN=ON 时）+
//       系统 Vulkan loader（运行时动态加载，不需要 import library）。
// 因此本后端在 Windows/POSIX 上都是"头文件 + 系统 DLL/so"，无额外链接依赖。
//
// v0 形态（诚实边界）：
//   * Clear：经传输队列 vkCmdFillBuffer 在真实 GPU 上按 u32 填充，再映射读回、
//     按 dst.pitch 逐行写回 gpu::Memory——**整数路径**，与软件后端逐位一致；
//     绑定 zeta 时（P1-6）深度表面（Z32F 紧凑）同样 GPU fill + 一次回写，
//     与软件后端 fill32 同值 → 双后端零分叉；
//   * initialize() 前置健康探测（P1-10）：零依赖 probe 先确认 loader/instance/
//     物理设备可用，失败返回 Unsupported 供调用方降级；**防不住 vkCreateDevice
//     内部的驱动级崩溃**（进程级，见 remediation-plan §3 P1-10）；
//   * Blit（Pitch→Pitch，RGBA8）：最近邻采样按 RHI 契约在 CPU 侧组装 staging buffer，
//     真实 GPU 执行 vkCmdCopyBuffer 后映射读回写回显存——整数路径逐位一致；
//     BlockLinear 布局显式 Unsupported（v0 边界）；
//   * DrawTriangles（M-A3，Pitch/RGBA8、无深度测试）：像素由共享纯函数
//     `render_draw_pixels`（内部即同一个 SoftwareBackend）计算 → staging →
//     GPU vkCmdCopyBuffer → 读回写回显存；与软件后端零语义分叉。
//     depth_test 开启时显式 Unsupported（zeta 写入需 M-A2 统一回传）。
//   * 未使用 VkImage / 图形管线 / 呈现表面；不声称具备 GPU 光栅化能力
//     （三命令均为"CPU 准备 staging + GPU 传输/读回"的 v0 形态）。
//   * 无设备 / 无可用队列 / 无 HOST_VISIBLE 内存 → initialize() 返回 Unsupported，
//     调用方据此降级到软件后端（CI 口径）。
#pragma once

#include <memory>
#include <string_view>

#include "core/gpu/gpu_memory.hpp"
#include "core/interface/result.hpp"
#include "core/interface/subsystems.hpp"

namespace wrinkle::render {

class VulkanBackend final : public IRenderBackend {
public:
    explicit VulkanBackend(gpu::Memory& memory) noexcept;
    ~VulkanBackend() noexcept override;

    VulkanBackend(const VulkanBackend&) = delete;
    VulkanBackend& operator=(const VulkanBackend&) = delete;

    /// 创建 instance / device / queue / 命令池 / fence。
    /// 环境不具备时返回 Unsupported（可降级），不抛异常、不崩溃。
    [[nodiscard]] Status initialize() noexcept;

    Status submit(RenderPassView pass) noexcept final;
    Status present(u64 frame_id) noexcept final;
    /// v0 能力边界（W1）：仅 Pitch/RGBA8；BlockLinear 需 M-A2 的 VkImage 布局
    /// 路径，当前显式拒绝（由 Gpu 提交前协商早失败，见 ADR 0008 §12）。
    [[nodiscard]] bool supports(rhi::Layout layout) const noexcept final {
        return layout == rhi::Layout::Pitch;
    }
    [[nodiscard]] std::string_view backend_name() const noexcept final { return "vulkan"; }

    // ---- 观测 ----
    [[nodiscard]] bool available() const noexcept;
    [[nodiscard]] u64 submit_count() const noexcept;
    [[nodiscard]] u64 clear_count() const noexcept;
    [[nodiscard]] u64 blit_count() const noexcept;
    [[nodiscard]] u64 draw_count() const noexcept;
    [[nodiscard]] u64 present_count() const noexcept;

private:
    struct Impl;  // pimpl：Vulkan 句柄与函数表不泄漏到头文件
    std::unique_ptr<Impl> impl_;
};

}  // namespace wrinkle::render
