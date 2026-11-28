// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/gpu/maxwell_3d.hpp"

#include <bit>

namespace wrinkle::gpu {

namespace {

/// 硬件混合编码 → 规范化方程（D3D 与 GL 两种编码均接受；表驱动）。
/// 编码事实重述自公开的 Blend::Equation / Blend::Factor 枚举。
[[nodiscard]] Result<rhi::BlendEquation> map_blend_equation(u32 raw) noexcept {
    struct Entry {
        u32 d3d;
        u32 gl;
        rhi::BlendEquation canonical;
    };
    constexpr Entry kTable[]{
        {0x1, 0x8006, rhi::BlendEquation::Add},
        {0x2, 0x800A, rhi::BlendEquation::Subtract},
        {0x3, 0x800B, rhi::BlendEquation::ReverseSubtract},
        {0x4, 0x8007, rhi::BlendEquation::Min},
        {0x5, 0x8008, rhi::BlendEquation::Max},
    };
    for (const Entry& entry : kTable) {
        if (raw == entry.d3d || raw == entry.gl) {
            return entry.canonical;
        }
    }
    return std::unexpected(
        make_error(StatusCode::Unsupported, "maxwell_3d: unsupported blend equation"));
}

/// 硬件混合编码 → 规范化因子（D3D 与 GL 两种编码均接受；表驱动）。
[[nodiscard]] Result<rhi::BlendFactor> map_blend_factor(u32 raw) noexcept {
    struct Entry {
        u32 d3d;
        u32 gl;
        rhi::BlendFactor canonical;
    };
    constexpr Entry kTable[]{
        {0x1, 0x4000, rhi::BlendFactor::Zero},
        {0x2, 0x4001, rhi::BlendFactor::One},
        {0x3, 0x4300, rhi::BlendFactor::SourceColor},
        {0x4, 0x4301, rhi::BlendFactor::OneMinusSourceColor},
        {0x5, 0x4302, rhi::BlendFactor::SourceAlpha},
        {0x6, 0x4303, rhi::BlendFactor::OneMinusSourceAlpha},
        {0x7, 0x4304, rhi::BlendFactor::DestAlpha},
        {0x8, 0x4305, rhi::BlendFactor::OneMinusDestAlpha},
        {0x9, 0x4306, rhi::BlendFactor::DestColor},
        {0xA, 0x4307, rhi::BlendFactor::OneMinusDestColor},
    };
    for (const Entry& entry : kTable) {
        if (raw == entry.d3d || raw == entry.gl) {
            return entry.canonical;
        }
    }
    return std::unexpected(
        make_error(StatusCode::Unsupported, "maxwell_3d: unsupported blend factor"));
}

/// 硬件比较编码 → 规范化 CompareOp（D3D 与 GL 两种编码均接受；表驱动）。
[[nodiscard]] Result<rhi::CompareOp> map_compare_op(u32 raw) noexcept {
    struct Entry {
        u32 d3d;
        u32 gl;
        rhi::CompareOp canonical;
    };
    constexpr Entry kTable[]{
        {0x1, 0x200, rhi::CompareOp::Never},
        {0x2, 0x201, rhi::CompareOp::Less},
        {0x3, 0x202, rhi::CompareOp::Equal},
        {0x4, 0x203, rhi::CompareOp::LessEqual},
        {0x5, 0x204, rhi::CompareOp::Greater},
        {0x6, 0x205, rhi::CompareOp::NotEqual},
        {0x7, 0x206, rhi::CompareOp::GreaterEqual},
        {0x8, 0x207, rhi::CompareOp::Always},
    };
    for (const Entry& entry : kTable) {
        if (raw == entry.d3d || raw == entry.gl) {
            return entry.canonical;
        }
    }
    return std::unexpected(
        make_error(StatusCode::Unsupported, "maxwell_3d: unsupported compare op"));
}

}  // namespace

Maxwell3D::Maxwell3D() {
    macro_positions_.fill(maxwell::kUnboundMacro);
}

Result<std::optional<rhi::Command>> Maxwell3D::call_method(u32 method, u32 argument,
                                                           bool is_last_call) noexcept {
    if (method >= maxwell::kMacroRegistersStart) {
        if (auto status = call_macro_(method, argument, is_last_call); !status.has_value()) {
            return std::unexpected(status.error());
        }
        return std::optional<rhi::Command>{};
    }
    if (method >= maxwell::kNumRegisters) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "maxwell_3d: method beyond register file"));
    }
    if (maxwell_register_name(method) == nullptr) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "maxwell_3d: unknown register"));
    }

    switch (method) {
    case maxwell::kRegDrawEnd:
        // 写 draw.end 触发绘制翻译（值本身是结束标记，v0 不消费）。
        return build_draw_();
    case maxwell::kRegLoadMmeInstr: {
        if (auto status = upload_macro_word_(argument); !status.has_value()) {
            return std::unexpected(status.error());
        }
        return std::optional<rhi::Command>{};
    }
    case maxwell::kRegLoadMmeStartAddr: {
        if (auto status = bind_macro_(argument); !status.has_value()) {
            return std::unexpected(status.error());
        }
        return std::optional<rhi::Command>{};
    }
    case maxwell::kRegLoadMmeInstrPtr:
        macro_instr_ptr_ = argument;
        regs_[method] = argument;
        return std::optional<rhi::Command>{};
    case maxwell::kRegLoadMmeStartPtr:
        macro_start_ptr_ = argument;
        regs_[method] = argument;
        return std::optional<rhi::Command>{};
    default:
        regs_[method] = argument;
        return std::optional<rhi::Command>{};
    }
}

Result<rhi::Command> Maxwell3D::build_draw_() noexcept {
    // ---- 断言式语义子集校验（M3.4：拓扑 / 元素数 / 索引格式）----
    const u32 topology = regs_[maxwell::kRegDrawBegin] & 0xFFFFu;
    const bool topology_ok = topology == maxwell::kTopologyTriangles ||
                             topology == maxwell::kTopologyTriangleStrip ||
                             topology == maxwell::kTopologyTriangleFan;
    if (!topology_ok) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "maxwell_3d: v0 only draws triangle topologies"));
    }
    // 索引式判定：index_buffer.count ≠ 0 → 索引绘制（对齐参考的 draw_indexed 语义）。
    // v0 诚实边界：base vertex（global_base_vertex_index）未实现——索引值即顶点号。
    const u32 index_count = regs_[maxwell::kRegIndexBufferCount];
    const u32 vertex_count = regs_[maxwell::kRegVertexBufferCount];
    const bool indexed = index_count != 0;
    const u32 element_count = indexed ? index_count : vertex_count;
    if (element_count == 0) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "maxwell_3d: empty draw"));
    }
    if (topology == maxwell::kTopologyTriangles && element_count >= 3u &&
        (element_count % 3u) != 0u) {
        return std::unexpected(make_error(StatusCode::InvalidArgument,
                                          "maxwell_3d: Triangles element count must be a multiple of 3"));
    }
    const u32 index_format = regs_[maxwell::kRegIndexBufferFormat];
    if (indexed && index_format > maxwell::kIndexFormatUnsignedInt) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "maxwell_3d: invalid index format"));
    }

    // 顶点属性（M3.5：任意槽绑定）：扫描 32 槽，按格式识别位置（2×f32）与
    // 颜色（RGBA8 UNorm）。断言式：恰好各一；其余活动属性 / 非零流绑定 /
    // 不支持的格式一律 Unsupported（绝不静默）。
    const auto attrib_buffer = [](u32 raw) noexcept { return raw & 0xFu; };
    const auto attrib_constant = [](u32 raw) noexcept { return (raw >> 6) & 0x1u; };
    const auto attrib_offset = [](u32 raw) noexcept { return (raw >> 7) & 0x3FFFu; };
    const auto attrib_size = [](u32 raw) noexcept { return (raw >> 21) & 0x3Fu; };
    const auto attrib_type = [](u32 raw) noexcept { return (raw >> 27) & 0x7u; };
    u32 position_slot = maxwell::kNumVertexAttributes;
    u32 color_slot = maxwell::kNumVertexAttributes;
    u32 position_components = 2;  // 位置分量数：R32_G32 → 2；R32_G32_B32_A32 → 4（带 Z）
    for (u32 slot = 0; slot < maxwell::kNumVertexAttributes; ++slot) {
        const u32 raw = regs_[maxwell::kRegVertexAttrib0 + slot];
        if (attrib_size(raw) == maxwell::kAttribSizeInvalid || attrib_constant(raw) != 0) {
            continue;  // 未用槽 / 常量属性
        }
        if (attrib_buffer(raw) != 0) {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "maxwell_3d: v0 attribs must bind stream 0"));
        }
        const bool is_position_2f = attrib_size(raw) == maxwell::kAttribSizeR32G32 &&
                                    attrib_type(raw) == maxwell::kAttribTypeFloat;
        const bool is_position_4f = attrib_size(raw) == maxwell::kAttribSizeR32G32B32A32 &&
                                    attrib_type(raw) == maxwell::kAttribTypeFloat;
        if (is_position_2f || is_position_4f) {
            if (position_slot != maxwell::kNumVertexAttributes) {
                return std::unexpected(
                    make_error(StatusCode::Unsupported, "maxwell_3d: duplicate position attrib"));
            }
            position_slot = slot;
            position_components = is_position_4f ? 4u : 2u;
        } else if (attrib_size(raw) == maxwell::kAttribSizeR8G8B8A8 &&
                   attrib_type(raw) == maxwell::kAttribTypeUnorm) {
            if (color_slot != maxwell::kNumVertexAttributes) {
                return std::unexpected(
                    make_error(StatusCode::Unsupported, "maxwell_3d: duplicate color attrib"));
            }
            color_slot = slot;
        } else {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "maxwell_3d: unsupported attrib format"));
        }
    }
    if (position_slot == maxwell::kNumVertexAttributes ||
        color_slot == maxwell::kNumVertexAttributes) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "maxwell_3d: draw requires position + color attribs"));
    }
    const u32 position_offset = attrib_offset(regs_[maxwell::kRegVertexAttrib0 + position_slot]);
    const u32 color_offset = attrib_offset(regs_[maxwell::kRegVertexAttrib0 + color_slot]);

    // 顶点流 0：启用 + 跨度覆盖两属性（stride 为 12 位字段）。
    const u32 stream_layout = regs_[maxwell::kRegVertexStream0Layout];
    const u32 stride = stream_layout & 0xFFFu;
    const bool stream_enabled = (stream_layout & 0x1000u) != 0;
    if (!stream_enabled || stride == 0 || stride < position_offset + 8u ||
        stride < color_offset + 4u) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "maxwell_3d: vertex stream 0 layout invalid"));
    }

    // 渲染目标 rt[0]：RGBA8 + 几何有效；v0 契约为 Pitch（pitch = width × 4）。
    if (regs_[maxwell::kRegRt0Format] != maxwell::kRtFormatA8R8G8B8Unorm) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "maxwell_3d: v0 only draws to RGBA8 render target"));
    }
    const u32 width = regs_[maxwell::kRegRt0Width];
    const u32 height = regs_[maxwell::kRegRt0Height];
    // P2-4：width 为 guest 可控 u32；pitch = width*4 若用 u32 乘法，width=0x40000000
    // 时回绕为 0 并把错误 pitch 写进命令。先升 u64 校验不超出 u32 再赋值。
    if (width == 0 || height == 0 || static_cast<u64>(width) * 4u > 0xFFFFFFFFull) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "maxwell_3d: render target geometry invalid"));
    }

    // 混合状态（M3.5）：enable[0] 门控；配置取 blend_per_target_enabled ? per_target[0] : 公共
    // blend（v0 采 Vulkan 后端语义；参考的 GL 后端恒用 per_target——不一致已文档化）。
    // separate_alpha 寄存器不参与翻译（参考实现同样直接读六个字段）。
    rhi::BlendDesc blend{};
    blend.enable = regs_[maxwell::kRegBlendEnable0] != 0 ? 1u : 0u;
    if (blend.enable != 0u) {
        const bool per_target = regs_[maxwell::kRegBlendPerTargetEnabled] != 0;
        const u32 color_op_raw =
            per_target ? regs_[maxwell::kRegBlendPerTarget0ColorOp] : regs_[maxwell::kRegBlendColorOp];
        const u32 color_source_raw = per_target ? regs_[maxwell::kRegBlendPerTarget0ColorSource]
                                                : regs_[maxwell::kRegBlendColorSource];
        const u32 color_dest_raw = per_target ? regs_[maxwell::kRegBlendPerTarget0ColorDest]
                                              : regs_[maxwell::kRegBlendColorDest];
        const u32 alpha_op_raw =
            per_target ? regs_[maxwell::kRegBlendPerTarget0AlphaOp] : regs_[maxwell::kRegBlendAlphaOp];
        const u32 alpha_source_raw = per_target ? regs_[maxwell::kRegBlendPerTarget0AlphaSource]
                                                : regs_[maxwell::kRegBlendAlphaSource];
        const u32 alpha_dest_raw = per_target ? regs_[maxwell::kRegBlendPerTarget0AlphaDest]
                                              : regs_[maxwell::kRegBlendAlphaDest];
        auto color_op = map_blend_equation(color_op_raw);
        if (!color_op.has_value()) {
            return std::unexpected(color_op.error());
        }
        auto color_source = map_blend_factor(color_source_raw);
        if (!color_source.has_value()) {
            return std::unexpected(color_source.error());
        }
        auto color_dest = map_blend_factor(color_dest_raw);
        if (!color_dest.has_value()) {
            return std::unexpected(color_dest.error());
        }
        auto alpha_op = map_blend_equation(alpha_op_raw);
        if (!alpha_op.has_value()) {
            return std::unexpected(alpha_op.error());
        }
        auto alpha_source = map_blend_factor(alpha_source_raw);
        if (!alpha_source.has_value()) {
            return std::unexpected(alpha_source.error());
        }
        auto alpha_dest = map_blend_factor(alpha_dest_raw);
        if (!alpha_dest.has_value()) {
            return std::unexpected(alpha_dest.error());
        }
        blend.color_op = *color_op;
        blend.color_source = *color_source;
        blend.color_dest = *color_dest;
        blend.alpha_op = *alpha_op;
        blend.alpha_source = *alpha_source;
        blend.alpha_dest = *alpha_dest;
    }

    // 深度（M3.6）：zeta_enable 绑定表面；depth_test_enable 开比较。
    // v0 断言式：深度测试须有表面 + 4 分量位置；zeta 几何须与 rt 一致。
    if (regs_[maxwell::kRegDepthTestEnable] != 0) {
        if (regs_[maxwell::kRegZetaEnable] == 0) {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "maxwell_3d: depth test without zeta surface"));
        }
        if (position_components != 4u) {
            return std::unexpected(make_error(
                StatusCode::Unsupported, "maxwell_3d: depth test requires 4-component position"));
        }
    }
    if (regs_[maxwell::kRegZetaEnable] != 0) {
        if (regs_[maxwell::kRegZetaFormat] != maxwell::kZetaFormatZ32Float) {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "maxwell_3d: v0 only supports Z32F zeta"));
        }
        const u32 zeta_width = regs_[maxwell::kRegZetaWidth];
        const u32 zeta_height = regs_[maxwell::kRegZetaHeight];
        if (zeta_width == 0 || zeta_height == 0) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "maxwell_3d: zeta geometry invalid"));
        }
        if (zeta_width != width || zeta_height != height) {
            return std::unexpected(make_error(StatusCode::Unsupported,
                                              "maxwell_3d: zeta geometry must match render target"));
        }
    }

    // 顶点着色器（M3.7）：扫描 pipeline 槽——program == VertexB 的槽即绑定
    //（对齐"VertexB 恒启用"事实：enable 位不是其生效条件）。v0 断言式：
    // 仅顶点阶段（Pixel/Geometry 等启用 → Unsupported）；重复 VertexB → Unsupported。
    u32 vertex_pipeline = maxwell::kPipelineCount;
    for (u32 slot = 0; slot < maxwell::kPipelineCount; ++slot) {
        const u32 enable_program =
            regs_[maxwell::kRegPipeline0 + slot * maxwell::kPipelineStride];
        const u32 stage = (enable_program >> 4) & 0xFu;
        const bool enabled =
            stage == maxwell::kShaderTypeVertexB || (enable_program & 0x1u) != 0;
        if (!enabled) {
            continue;
        }
        if (stage == maxwell::kShaderTypeVertexB) {
            if (vertex_pipeline != maxwell::kPipelineCount) {
                return std::unexpected(
                    make_error(StatusCode::Unsupported, "maxwell_3d: duplicate VertexB pipeline"));
            }
            vertex_pipeline = slot;
        } else {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "maxwell_3d: v0 only supports vertex shaders"));
        }
    }

    // ---- 装填 DrawTriangles（寄存器 → 渲染级抽象）----
    rhi::Command command{};
    command.kind = rhi::Command::Kind::DrawTriangles;
    command.dst.addr =
        (static_cast<u64>(regs_[maxwell::kRegRt0AddrUpper]) << 32) | regs_[maxwell::kRegRt0AddrLower];
    command.dst.width = width;
    command.dst.height = height;
    command.dst.pitch = static_cast<u32>(static_cast<u64>(width) * 4u);  // P2-4：已证不溢出
    command.dst.format = rhi::Format::Rgba8Unorm;
    command.dst.layout = rhi::Layout::Pitch;
    command.draw.vertex_addr = (static_cast<u64>(regs_[maxwell::kRegVertexStream0AddrUpper]) << 32) |
                               regs_[maxwell::kRegVertexStream0AddrLower];
    command.draw.vertex_stride = stride;
    command.draw.vertex_first = regs_[maxwell::kRegVertexBufferFirst];
    command.draw.vertex_count = vertex_count;
    command.draw.position_offset = position_offset;
    command.draw.color_offset = color_offset;
    command.draw.viewport_scale_x = std::bit_cast<float>(regs_[maxwell::kRegViewport0ScaleX]);
    command.draw.viewport_scale_y = std::bit_cast<float>(regs_[maxwell::kRegViewport0ScaleY]);
    command.draw.viewport_translate_x = std::bit_cast<float>(regs_[maxwell::kRegViewport0TranslateX]);
    command.draw.viewport_translate_y = std::bit_cast<float>(regs_[maxwell::kRegViewport0TranslateY]);
    command.draw.viewport_scale_z = std::bit_cast<float>(regs_[maxwell::kRegViewport0ScaleZ]);
    command.draw.viewport_translate_z = std::bit_cast<float>(regs_[maxwell::kRegViewport0TranslateZ]);
    command.draw.position_components = position_components;
    command.draw.topology = static_cast<rhi::Topology>(topology);
    command.draw.blend = blend;
    if (vertex_pipeline != maxwell::kPipelineCount) {
        command.draw.vertex_shader.enabled = 1;
        const u64 program_region =
            (static_cast<u64>(regs_[maxwell::kRegProgramRegionUpper]) << 32) |
            regs_[maxwell::kRegProgramRegionLower];
        const u32 offset = regs_[maxwell::kRegPipeline0 + vertex_pipeline * maxwell::kPipelineStride + 1];
        command.draw.vertex_shader.addr = program_region + offset;
    }
    if (regs_[maxwell::kRegZetaEnable] != 0) {
        command.draw.depth_test.addr =
            (static_cast<u64>(regs_[maxwell::kRegZetaAddrUpper]) << 32) |
            regs_[maxwell::kRegZetaAddrLower];
        command.draw.depth_test.width = regs_[maxwell::kRegZetaWidth];
        command.draw.depth_test.height = regs_[maxwell::kRegZetaHeight];
        if (regs_[maxwell::kRegDepthTestEnable] != 0) {
            command.draw.depth_test.enable = 1;
            command.draw.depth_test.write_enable =
                regs_[maxwell::kRegDepthWriteEnabled] != 0 ? 1u : 0u;
            auto func = map_compare_op(regs_[maxwell::kRegDepthTestFunc]);
            if (!func.has_value()) {
                return std::unexpected(func.error());
            }
            command.draw.depth_test.func = *func;
        }
    }
    if (indexed) {
        command.draw.index_addr = (static_cast<u64>(regs_[maxwell::kRegIndexBufferStartHigh]) << 32) |
                                  regs_[maxwell::kRegIndexBufferStartLow];
        command.draw.index_first = regs_[maxwell::kRegIndexBufferFirst];
        command.draw.index_count = index_count;
        command.draw.index_format = static_cast<rhi::IndexFormat>(index_format);
    }
    return command;
}

Status Maxwell3D::upload_macro_word_(u32 data) noexcept {
    if (macro_code_.size() >= maxwell::kMaxMacroCodeWords ||
        macro_instr_ptr_ >= maxwell::kMaxMacroCodeWords) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "maxwell_3d: macro memory exhausted"));
    }
    if (macro_code_.size() <= macro_instr_ptr_) {
        macro_code_.resize(static_cast<std::size_t>(macro_instr_ptr_) + 1);
    }
    macro_code_[macro_instr_ptr_] = data;
    regs_[maxwell::kRegLoadMmeInstrPtr] = ++macro_instr_ptr_;  // 指针自增（镜像进寄存器）
    return {};
}

Status Maxwell3D::bind_macro_(u32 start_address) noexcept {
    if (macro_start_ptr_ >= maxwell::kMacroEntryCount) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "maxwell_3d: macro bind table full"));
    }
    if (start_address >= macro_code_.size()) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "maxwell_3d: bind beyond uploaded macro code"));
    }
    macro_positions_[macro_start_ptr_++] = start_address;
    regs_[maxwell::kRegLoadMmeStartPtr] = macro_start_ptr_;  // 游标自增（镜像进寄存器）
    return {};
}

Status Maxwell3D::call_macro_(u32 method, u32 argument, bool is_last_call) noexcept {
    const u32 offset = method - maxwell::kMacroRegistersStart;
    if ((offset & 1u) != 0) {
        return std::unexpected(make_error(
            StatusCode::Unsupported, "maxwell_3d: odd macro pad (arg continuation) not supported"));
    }
    if (!macro_pending_) {
        macro_pending_ = true;
        active_macro_pad_ = method;
        macro_params_.clear();
    } else if (method != active_macro_pad_) {
        return std::unexpected(
            make_error(StatusCode::Internal, "maxwell_3d: interleaved macro invocation"));
    }
    macro_params_.push_back(argument);
    if (!is_last_call) {
        return {};
    }
    macro_pending_ = false;

    const u32 entry = (offset >> 1) % maxwell::kMacroEntryCount;
    const u32 start = macro_positions_[entry];
    if (start == maxwell::kUnboundMacro) {
        return std::unexpected(make_error(StatusCode::NotFound, "maxwell_3d: macro not bound"));
    }
    emitted_.clear();
    if (auto status = macro_interp_.execute(macro_code_, start, macro_params_, *this);
        !status.has_value()) {
        emitted_.clear();  // 失败路径：丢弃半程发送，防止泄漏进下次回放
        return std::unexpected(status.error());
    }
    return {};
}

Status Maxwell3D::macro_send(u32 method, u32 value) noexcept {
    emitted_.emplace_back(method, value);
    return {};
}

Result<u32> Maxwell3D::macro_read(u32 method) const noexcept {
    if (method >= maxwell::kNumRegisters) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "maxwell_3d: macro read beyond register file"));
    }
    return regs_[method];
}

rhi::DepthDesc Maxwell3D::zeta_surface() const noexcept {
    rhi::DepthDesc surface{};
    surface.addr =
        (static_cast<u64>(regs_[maxwell::kRegZetaAddrUpper]) << 32) | regs_[maxwell::kRegZetaAddrLower];
    surface.width = regs_[maxwell::kRegZetaWidth];
    surface.height = regs_[maxwell::kRegZetaHeight];
    return surface;
}

}  // namespace wrinkle::gpu
