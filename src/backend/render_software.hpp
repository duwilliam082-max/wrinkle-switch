// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// SoftwareBackend —— 确定性软件渲染后端（M3 v0）。
//
// 定位（对齐 project-plan.md："确定性软件渲染后端（CI 可运行、输出可哈希）"）：
//   1. 直接在 gpu::Memory 上执行 RHI 命令（Clear / Blit），无任何宿主 GPU API；
//   2. 输出是纯显存字节 → Gpu::tick 的 FNV-1a 帧哈希即"可复现指纹"；
//   3. 断言式校验：格式不符 / 矩形越界 / 非法几何一律显式报错，不静默裁剪。
//
// Vulkan 离屏后端是后续可选切片（同一 RHI 命令契约，另行接入）。
#pragma once

#include <span>
#include <vector>

#include "core/gpu/gpu_memory.hpp"
#include "core/interface/subsystems.hpp"
#include "rhi/rhi.hpp"
#include "shader/frontend.hpp"
#include "shader/interp.hpp"

namespace wrinkle::render {

class SoftwareBackend final : public IRenderBackend {
public:
    explicit SoftwareBackend(gpu::Memory& memory) noexcept;

    SoftwareBackend(const SoftwareBackend&) = delete;
    SoftwareBackend& operator=(const SoftwareBackend&) = delete;

    // ---- IRenderBackend ----
    Status submit(RenderPassView pass) noexcept final;
    Status present(u64 frame_id) noexcept final;
    [[nodiscard]] bool supports(rhi::Layout layout) const noexcept final {
        return layout == rhi::Layout::Pitch || layout == rhi::Layout::BlockLinear;
    }
    [[nodiscard]] std::string_view backend_name() const noexcept final { return "software"; }

    // ---- 观测 ----
    [[nodiscard]] u64 submit_count() const noexcept { return submits_; }
    [[nodiscard]] u64 present_count() const noexcept { return presents_; }
    [[nodiscard]] u64 executed_command_count() const noexcept { return executed_; }

private:
    /// 单顶点读取结果（着色 + 视口变换后）。
    struct VertexValue {
        float screen_x;
        float screen_y;
        float depth;
        u32 color;
    };

    /// 原始顶点位型（着色器输入：R1-R4 位置、R5 颜色）。
    struct RawVertex {
        u32 x_bits;
        u32 y_bits;
        u32 z_bits;
        u32 w_bits;
        u32 color;
    };

    [[nodiscard]] Status execute_clear_(const rhi::Command& command) noexcept;
    [[nodiscard]] Status execute_blit_(const rhi::Command& command) noexcept;
    [[nodiscard]] Status execute_draw_(const rhi::Command& command) noexcept;
    /// 三角形光栅化（v0 契约：像素中心采样、边界包含、重心插值；混合/深度按 draw 配置）。
    [[nodiscard]] Status rasterize_triangle_(const rhi::SurfaceDesc& dst, const rhi::DrawDesc& draw,
                                             const float screen_x[3], const float screen_y[3],
                                             const float vertex_z[3], const u32 colors[3]) noexcept;
    /// 逐通道混合（R/G/B 用 color_*，A 用 alpha_*；f32 求值后 +0.5 量化）。
    [[nodiscard]] static u32 blend_pixels_(const rhi::BlendDesc& blend, u32 source, u32 dest) noexcept;
    [[nodiscard]] Result<RawVertex> read_vertex_raw_(const rhi::DrawDesc& draw, u32 id) const noexcept;
    /// 着色器执行（program 非空时）+ 视口变换。
    [[nodiscard]] Result<VertexValue> shade_vertex_(
            const rhi::DrawDesc& draw, const RawVertex& raw,
            std::span<const shader::ir::Instruction> program, shader::Interp& interp) const noexcept;
    /// 顶点着色器程序解码：显存 u64 指令流 → IR（至 EXIT；上限防失控）。
    [[nodiscard]] Result<std::vector<shader::ir::Instruction>> decode_vertex_shader_(
            const rhi::ShaderDesc& shader) const noexcept;
    /// 单索引读取（U8/U16/U32 小端，position 按元素计数）。
    [[nodiscard]] Result<u32> read_index_(const rhi::DrawDesc& draw, u32 position) const noexcept;
    [[nodiscard]] Status validate_surface_(const rhi::SurfaceDesc& surface) const noexcept;
    /// 像素地址：Pitch 与 BlockLinear 两种布局统一寻址。
    [[nodiscard]] static u64 pixel_addr_(const rhi::SurfaceDesc& surface, u32 x, u32 y) noexcept;

    gpu::Memory& memory_;
    u64 submits_{0};
    u64 presents_{0};
    u64 executed_{0};
};

}  // namespace wrinkle::render
