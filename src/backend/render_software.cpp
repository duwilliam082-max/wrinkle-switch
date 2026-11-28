// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/render_software.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "core/gpu/texture/swizzle.hpp"
#include "shader/interp.hpp"

namespace wrinkle::render {

namespace {

/// 逐通道求值混合因子（颜色因子取对应通道，Alpha 因子取标量——GL 语义）。
[[nodiscard]] float blend_factor_value(rhi::BlendFactor factor, float src_channel, float src_alpha,
                                       float dst_channel, float dst_alpha) noexcept {
    switch (factor) {
    case rhi::BlendFactor::Zero:
        return 0.0f;
    case rhi::BlendFactor::One:
        return 1.0f;
    case rhi::BlendFactor::SourceColor:
        return src_channel;
    case rhi::BlendFactor::OneMinusSourceColor:
        return 1.0f - src_channel;
    case rhi::BlendFactor::SourceAlpha:
        return src_alpha;
    case rhi::BlendFactor::OneMinusSourceAlpha:
        return 1.0f - src_alpha;
    case rhi::BlendFactor::DestColor:
        return dst_channel;
    case rhi::BlendFactor::OneMinusDestColor:
        return 1.0f - dst_channel;
    case rhi::BlendFactor::DestAlpha:
        return dst_alpha;
    case rhi::BlendFactor::OneMinusDestAlpha:
        return 1.0f - dst_alpha;
    }
    return 0.0f;  // 不可达（枚举全覆盖）
}

/// 混合方程（结果由调用方夹取到 [0,1]）。
[[nodiscard]] float apply_blend_equation(rhi::BlendEquation operation, float s, float d) noexcept {
    switch (operation) {
    case rhi::BlendEquation::Add:
        return s + d;
    case rhi::BlendEquation::Subtract:
        return s - d;
    case rhi::BlendEquation::ReverseSubtract:
        return d - s;
    case rhi::BlendEquation::Min:
        return std::min(s, d);
    case rhi::BlendEquation::Max:
        return std::max(s, d);
    }
    return s + d;  // 不可达（枚举全覆盖）
}

/// 深度比较（规范化 CompareOp）。
[[nodiscard]] bool depth_compare(rhi::CompareOp op, float z, float stored) noexcept {
    switch (op) {
    case rhi::CompareOp::Never:
        return false;
    case rhi::CompareOp::Less:
        return z < stored;
    case rhi::CompareOp::Equal:
        return z == stored;
    case rhi::CompareOp::LessEqual:
        return z <= stored;
    case rhi::CompareOp::Greater:
        return z > stored;
    case rhi::CompareOp::NotEqual:
        return z != stored;
    case rhi::CompareOp::GreaterEqual:
        return z >= stored;
    case rhi::CompareOp::Always:
        return true;
    }
    return false;  // 不可达（枚举全覆盖）
}

}  // namespace

SoftwareBackend::SoftwareBackend(gpu::Memory& memory) noexcept : memory_{memory} {}

Status SoftwareBackend::validate_surface_(const rhi::SurfaceDesc& surface) const noexcept {
    if (surface.format != rhi::Format::Rgba8Unorm) {
        return std::unexpected(make_error(StatusCode::Unsupported, "sw: only RGBA8 surfaces"));
    }
    if (surface.width == 0 || surface.height == 0) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: bad surface geometry"));
    }
    if (surface.layout == rhi::Layout::Pitch) {
        // P2-4：u64 计算 width*4 防 u32 回绕（与 gpu.cpp 同根因）。
        if (surface.pitch < static_cast<u64>(surface.width) * 4u) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "sw: bad surface geometry"));
        }
        const u64 bytes = static_cast<u64>(surface.pitch) * static_cast<u64>(surface.height);
        return memory_.check_range(surface.addr, bytes);
    }
    // BlockLinear：pitch 忽略，总大小由 width/height/块高派生。
    const u64 bytes =
        gpu::texture::block_linear_size(surface.width, surface.height, 4u, surface.block_height_log2);
    return memory_.check_range(surface.addr, bytes);
}

u64 SoftwareBackend::pixel_addr_(const rhi::SurfaceDesc& surface, u32 x, u32 y) noexcept {
    if (surface.layout == rhi::Layout::Pitch) {
        return surface.addr + static_cast<u64>(y) * surface.pitch + static_cast<u64>(x) * 4u;
    }
    return surface.addr +
           gpu::texture::block_linear_offset(x, y, surface.width, 4u, surface.block_height_log2);
}

Status SoftwareBackend::execute_clear_(const rhi::Command& command) noexcept {
    if (auto check = validate_surface_(command.dst); !check.has_value()) {
        return check;
    }
    // 深度清除（M3.6）：zeta 表面（Z32F、Pitch、pitch = width × 4）填 depth_clear 位型。
    if (command.depth.addr != 0) {
        if (command.depth.width == 0 || command.depth.height == 0) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: bad depth surface"));
        }
        const u64 depth_bytes =
            static_cast<u64>(command.depth.width) * command.depth.height * 4u;
        if (auto check = memory_.check_range(command.depth.addr, depth_bytes);
            !check.has_value()) {
            return check;
        }
        if (auto status = memory_.fill32(
                    command.depth.addr, command.depth.width * command.depth.height,
                    std::bit_cast<u32>(command.depth_clear));
            !status.has_value()) {
            return status;
        }
    }
    if (command.dst.layout == rhi::Layout::Pitch) {
        // 逐行清像素区；pitch 的行间填充字节不动（确定性：只受本命令影响）。
        for (u32 row = 0; row < command.dst.height; ++row) {
            const u64 row_addr =
                command.dst.addr + static_cast<u64>(row) * static_cast<u64>(command.dst.pitch);
            if (auto status = memory_.fill32(row_addr, command.dst.width, command.color);
                !status.has_value()) {
                return status;
            }
        }
        return {};
    }
    // BlockLinear：按交织地址逐像素写。
    for (u32 y = 0; y < command.dst.height; ++y) {
        for (u32 x = 0; x < command.dst.width; ++x) {
            if (auto status = memory_.write32(pixel_addr_(command.dst, x, y), command.color);
                !status.has_value()) {
                return status;
            }
        }
    }
    return {};
}

Status SoftwareBackend::execute_blit_(const rhi::Command& command) noexcept {
    if (auto check = validate_surface_(command.src); !check.has_value()) {
        return check;
    }
    if (auto check = validate_surface_(command.dst); !check.has_value()) {
        return check;
    }

    const rhi::Rect& src_rect = command.src_rect;
    const rhi::Rect& dst_rect = command.dst_rect;
    if (src_rect.w <= 0 || src_rect.h <= 0 || dst_rect.w <= 0 || dst_rect.h <= 0) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: empty blit rect"));
    }
    if (src_rect.x < 0 || src_rect.y < 0 || dst_rect.x < 0 || dst_rect.y < 0) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "sw: negative blit origin"));
    }
    // 断言式：目标矩形必须完整落在表面内，绝不静默裁剪。
    // 源侧不做名义窗口校验（缩放时 src_rect 尺寸 = dst 尺寸，与源表面无对应关系）；
    // 采样范围一律按"逐采样点必须落在源表面内"的强校验执行。
    const u32 usx = static_cast<u32>(src_rect.x);
    const u32 usy = static_cast<u32>(src_rect.y);
    const u32 udx = static_cast<u32>(dst_rect.x);
    const u32 udy = static_cast<u32>(dst_rect.y);
    const u32 dww = static_cast<u32>(dst_rect.w);
    const u32 dhh = static_cast<u32>(dst_rect.h);
    if (udx + dww > command.dst.width || udy + dhh > command.dst.height) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "sw: dst rect out of surface"));
    }
    // 乘法溢出防护：step × 尺寸不得溢出 u64（否则采样回绕会绕过边界检查）。
    constexpr u64 kMaxU64 = 0xFFFF'FFFF'FFFF'FFFFULL;
    if (command.step_x > kMaxU64 / dww || command.step_y > kMaxU64 / dhh) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "sw: step overflow"));
    }

    // 最近邻采样：sample = src_rect 原点 + (目标步进 × step >> 32)。
    // 每个采样点都必须落在源表面内（断言式，不静默夹取）。
    for (u32 row = 0; row < dhh; ++row) {
        const u64 sample_y = usy + ((static_cast<u64>(row) * command.step_y) >> 32);
        if (sample_y >= command.src.height) {
            return std::unexpected(
                make_error(StatusCode::OutOfRange, "sw: sampled row out of surface"));
        }
        for (u32 col = 0; col < dww; ++col) {
            const u64 sample_x = usx + ((static_cast<u64>(col) * command.step_x) >> 32);
            if (sample_x >= command.src.width) {
                return std::unexpected(
                    make_error(StatusCode::OutOfRange, "sw: sampled col out of surface"));
            }
            auto pixel = memory_.read32(
                pixel_addr_(command.src, static_cast<u32>(sample_x), static_cast<u32>(sample_y)));
            if (!pixel.has_value()) {
                return std::unexpected(pixel.error());
            }
            if (auto status = memory_.write32(pixel_addr_(command.dst, udx + col, udy + row),
                                               *pixel);
                !status.has_value()) {
                return status;
            }
        }
    }
    return {};
}

Status SoftwareBackend::execute_draw_(const rhi::Command& command) noexcept {
    if (auto check = validate_surface_(command.dst); !check.has_value()) {
        return check;
    }
    if (command.dst.layout != rhi::Layout::Pitch) {
        return std::unexpected(make_error(StatusCode::Unsupported, "sw: draw target must be Pitch"));
    }
    const rhi::DrawDesc& draw = command.draw;
    // 布局防御：属性必须完整落在顶点跨度内（引擎侧已断言，此处兜底）。
    const u32 position_bytes = draw.position_components == 4u ? 16u : 8u;
    if (draw.vertex_stride == 0 || draw.position_offset + position_bytes > draw.vertex_stride ||
        draw.color_offset + 4u > draw.vertex_stride) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: vertex layout out of stride"));
    }
    // 深度表面校验（M3.6，引擎侧已断言，此处兜底）：Z32F Pitch、几何与目标一致。
    if (draw.depth_test.enable != 0u) {
        if (draw.depth_test.addr == 0 || draw.depth_test.width == 0 ||
            draw.depth_test.height == 0) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: bad depth surface"));
        }
        if (draw.depth_test.width != command.dst.width ||
            draw.depth_test.height != command.dst.height) {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "sw: depth geometry mismatch"));
        }
        const u64 depth_bytes =
            static_cast<u64>(draw.depth_test.width) * draw.depth_test.height * 4u;
        if (auto check = memory_.check_range(draw.depth_test.addr, depth_bytes);
            !check.has_value()) {
            return check;
        }
    }

    // 元素计数：索引绘制取索引数，非索引取顶点数。
    const bool indexed = draw.index_count != 0;
    const u32 count = indexed ? draw.index_count : draw.vertex_count;
    if (count == 0) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: empty draw"));
    }
    if (count < 3u) {
        return {};  // 不足一个图元：合法无操作
    }
    if (draw.topology == rhi::Topology::Triangles && (count % 3u) != 0u) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "sw: Triangles element count must be a multiple of 3"));
    }

    // 顶点序列解析：非索引直接枚举；索引从索引缓冲读取。
    std::vector<u32> ids(static_cast<std::size_t>(count));
    if (indexed) {
        const u32 index_size = draw.index_format == rhi::IndexFormat::UnsignedByte   ? 1u
                               : draw.index_format == rhi::IndexFormat::UnsignedShort ? 2u
                                                                                      : 4u;
        const u64 index_bytes = (static_cast<u64>(draw.index_first) + count) * index_size;
        if (auto check = memory_.check_range(draw.index_addr, index_bytes); !check.has_value()) {
            return check;
        }
        for (u32 i = 0; i < count; ++i) {
            auto index = read_index_(draw, draw.index_first + i);
            if (!index.has_value()) {
                return std::unexpected(index.error());
            }
            ids[i] = *index;
        }
    } else {
        // 非索引：顶点范围预校验（读取仍逐次带范围检查）。
        const u64 vertex_end = draw.vertex_addr +
                               (static_cast<u64>(draw.vertex_first) + count) * draw.vertex_stride;
        if (auto check = memory_.check_range(draw.vertex_addr, vertex_end - draw.vertex_addr);
            !check.has_value()) {
            return check;
        }
        for (u32 i = 0; i < count; ++i) {
            ids[i] = draw.vertex_first + i;
        }
    }

    // 顶点着色器（M3.7）：解码一次，逐顶点执行（确定性）。
    std::vector<shader::ir::Instruction> shader_program;
    if (draw.vertex_shader.enabled != 0) {
        auto decoded = decode_vertex_shader_(draw.vertex_shader);
        if (!decoded.has_value()) {
            return std::unexpected(decoded.error());
        }
        shader_program = std::move(*decoded);
    }
    shader::Interp interp{};

    // 图元装配：拓扑 → 三角形列表。
    const u32 triangle_count =
        draw.topology == rhi::Topology::Triangles ? count / 3u : count - 2u;
    for (u32 t = 0; t < triangle_count; ++t) {
        u32 corner_ids[3]{};
        switch (draw.topology) {
        case rhi::Topology::Triangles:
            corner_ids[0] = ids[3 * t + 0];
            corner_ids[1] = ids[3 * t + 1];
            corner_ids[2] = ids[3 * t + 2];
            break;
        case rhi::Topology::TriangleStrip:
            corner_ids[0] = ids[t + 0];
            corner_ids[1] = ids[t + 1];
            corner_ids[2] = ids[t + 2];
            break;
        case rhi::Topology::TriangleFan:
            corner_ids[0] = ids[0];
            corner_ids[1] = ids[t + 1];
            corner_ids[2] = ids[t + 2];
            break;
        }
        VertexValue corners[3]{};
        for (u32 i = 0; i < 3; ++i) {
            auto raw = read_vertex_raw_(draw, corner_ids[i]);
            if (!raw.has_value()) {
                return std::unexpected(raw.error());
            }
            auto vertex = shade_vertex_(draw, *raw, shader_program, interp);
            if (!vertex.has_value()) {
                return std::unexpected(vertex.error());
            }
            corners[i] = *vertex;
        }
        const float screen_x[3] = {corners[0].screen_x, corners[1].screen_x, corners[2].screen_x};
        const float screen_y[3] = {corners[0].screen_y, corners[1].screen_y, corners[2].screen_y};
        const float vertex_z[3] = {corners[0].depth, corners[1].depth, corners[2].depth};
        const u32 colors[3] = {corners[0].color, corners[1].color, corners[2].color};
        if (auto status = rasterize_triangle_(command.dst, command.draw, screen_x, screen_y,
                                               vertex_z, colors);
            !status.has_value()) {
            return status;
        }
    }
    return {};
}

Result<SoftwareBackend::RawVertex> SoftwareBackend::read_vertex_raw_(
    const rhi::DrawDesc& draw, u32 id) const noexcept {
    const u64 vertex_addr = draw.vertex_addr + static_cast<u64>(id) * draw.vertex_stride;
    auto x_bits = memory_.read32(vertex_addr + draw.position_offset);
    auto y_bits = memory_.read32(vertex_addr + draw.position_offset + 4u);
    auto color = memory_.read32(vertex_addr + draw.color_offset);
    if (!x_bits.has_value() || !y_bits.has_value() || !color.has_value()) {
        return std::unexpected(x_bits.has_value() ? (y_bits.has_value() ? color.error()
                                                                        : y_bits.error())
                                                  : x_bits.error());
    }
    RawVertex raw{};
    raw.x_bits = *x_bits;
    raw.y_bits = *y_bits;
    raw.color = *color;
    if (draw.position_components == 4u) {
        auto z_bits = memory_.read32(vertex_addr + draw.position_offset + 8u);
        auto w_bits = memory_.read32(vertex_addr + draw.position_offset + 12u);
        if (!z_bits.has_value() || !w_bits.has_value()) {
            return std::unexpected(z_bits.has_value() ? w_bits.error() : z_bits.error());
        }
        raw.z_bits = *z_bits;
        raw.w_bits = *w_bits;
    }
    return raw;
}

Result<SoftwareBackend::VertexValue> SoftwareBackend::shade_vertex_(
    const rhi::DrawDesc& draw, const RawVertex& raw,
    std::span<const shader::ir::Instruction> program, shader::Interp& interp) const noexcept {
    u32 x_bits = raw.x_bits;
    u32 y_bits = raw.y_bits;
    u32 z_bits = raw.z_bits;
    u32 color = raw.color;
    if (!program.empty()) {
        // v0 着色器契约：R1-R4 = 位置 xyzw 位型、R5 = 颜色；输出同构。
        interp.reset();
        interp.set_reg(1, raw.x_bits);
        interp.set_reg(2, raw.y_bits);
        interp.set_reg(3, raw.z_bits);
        interp.set_reg(4, raw.w_bits);
        interp.set_reg(5, raw.color);
        if (auto status = interp.run(program); !status.has_value()) {
            return std::unexpected(status.error());
        }
        x_bits = interp.reg(1);
        y_bits = interp.reg(2);
        z_bits = interp.reg(3);
        color = interp.reg(5);
    }
    VertexValue value{};
    value.screen_x =
        std::bit_cast<float>(x_bits) * draw.viewport_scale_x + draw.viewport_translate_x;
    value.screen_y =
        std::bit_cast<float>(y_bits) * draw.viewport_scale_y + draw.viewport_translate_y;
    value.depth = std::bit_cast<float>(z_bits) * draw.viewport_scale_z + draw.viewport_translate_z;
    value.color = color;
    return value;
}

Result<std::vector<shader::ir::Instruction>> SoftwareBackend::decode_vertex_shader_(
    const rhi::ShaderDesc& shader) const noexcept {
    std::vector<shader::ir::Instruction> program;
    for (u32 i = 0; i < shader.instruction_cap; ++i) {
        const u64 addr = shader.addr + static_cast<u64>(i) * 8u;
        auto lo = memory_.read32(addr);
        auto hi = memory_.read32(addr + 4u);
        if (!lo.has_value() || !hi.has_value()) {
            return std::unexpected(lo.has_value() ? hi.error() : lo.error());
        }
        const u64 word = static_cast<u64>(*lo) | (static_cast<u64>(*hi) << 32);
        auto decoded = shader::decode(word);
        if (!decoded.has_value()) {
            return std::unexpected(decoded.error());
        }
        program.push_back(*decoded);
        if (decoded->op == shader::ir::Op::Exit) {
            return program;
        }
    }
    return std::unexpected(make_error(StatusCode::Timeout, "sw: vertex shader missing EXIT"));
}

Result<u32> SoftwareBackend::read_index_(const rhi::DrawDesc& draw, u32 position) const noexcept {
    const u32 size = draw.index_format == rhi::IndexFormat::UnsignedByte   ? 1u
                     : draw.index_format == rhi::IndexFormat::UnsignedShort ? 2u
                                                                            : 4u;
    const u64 addr = draw.index_addr + static_cast<u64>(position) * size;
    std::byte bytes[4]{};
    if (auto status = memory_.read(addr, std::span<std::byte>{bytes, size}); !status.has_value()) {
        return std::unexpected(status.error());
    }
    u32 value = 0;
    std::memcpy(&value, bytes, size);  // 小端：低 size 字节
    return value;
}

// ---- 光栅化（v0 契约，见 rhi.hpp / m3-phase-report.md §8）----
//   * 像素中心采样：(px + 0.5, py + 0.5)；
//   * 填充规则：统一正定向后三条边函数 e_i ≥ 0 即覆盖（边界包含的简单规则，
//     相邻三角形共享边的插值连续故覆盖一致；top-left 排除留待后续切片）；
//   * 颜色插值：f32 重心权重 × UNorm [0,1]，+0.5 截断量化到 u8；
//   * 混合：blend.enable ≠ 0 时先读目标像素再逐通道混合（R/G/B 用 color_*、A 用 alpha_*）；
//   * 深度（M3.6）：depth_test.enable ≠ 0 时逐像素比较插值 z 与 zeta 存值，
//     通过才着色；write_enable 时写回（z 按 f32 位型存取）。
Status SoftwareBackend::rasterize_triangle_(const rhi::SurfaceDesc& dst, const rhi::DrawDesc& draw,
                                            const float screen_x[3], const float screen_y[3],
                                            const float vertex_z[3], const u32 colors[3]) noexcept {
    const auto edge = [](float ax, float ay, float bx, float by, float px, float py) noexcept {
        return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    };

    float vx[3] = {screen_x[0], screen_x[1], screen_x[2]};
    float vy[3] = {screen_y[0], screen_y[1], screen_y[2]};
    u32 vc[3] = {colors[0], colors[1], colors[2]};
    float area = edge(vx[0], vy[0], vx[1], vy[1], vx[2], vy[2]);
    if (area == 0.0f) {
        return {};  // 退化三角形：合法无操作（不覆盖任何像素）
    }
    if (area < 0.0f) {  // 统一为正定向（交换 v1/v2，颜色随同交换）
        const float tx = vx[1];
        const float ty = vy[1];
        const u32 tc = vc[1];
        vx[1] = vx[2];
        vy[1] = vy[2];
        vc[1] = vc[2];
        vx[2] = tx;
        vy[2] = ty;
        vc[2] = tc;
        area = -area;
    }

    // 包围盒（裁剪到目标表面）。
    s64 x0 = static_cast<s64>(std::floor(std::min({vx[0], vx[1], vx[2]})));
    s64 y0 = static_cast<s64>(std::floor(std::min({vy[0], vy[1], vy[2]})));
    s64 x1 = static_cast<s64>(std::ceil(std::max({vx[0], vx[1], vx[2]})));
    s64 y1 = static_cast<s64>(std::ceil(std::max({vy[0], vy[1], vy[2]})));
    x0 = std::max<s64>(x0, 0);
    y0 = std::max<s64>(y0, 0);
    x1 = std::min<s64>(x1, static_cast<s64>(dst.width));
    y1 = std::min<s64>(y1, static_cast<s64>(dst.height));
    if (x0 >= x1 || y0 >= y1) {
        return {};  // 完全在表面外：合法无操作
    }

    const auto channel = [](u32 color, u32 shift) noexcept {
        return static_cast<float>((color >> shift) & 0xFFu) / 255.0f;
    };
    for (s64 py = y0; py < y1; ++py) {
        for (s64 px = x0; px < x1; ++px) {
            const float cx = static_cast<float>(px) + 0.5f;
            const float cy = static_cast<float>(py) + 0.5f;
            const float e0 = edge(vx[1], vy[1], vx[2], vy[2], cx, cy);  // 与 v0 相对
            const float e1 = edge(vx[2], vy[2], vx[0], vy[0], cx, cy);  // 与 v1 相对
            const float e2 = edge(vx[0], vy[0], vx[1], vy[1], cx, cy);  // 与 v2 相对
            if (e0 < 0.0f || e1 < 0.0f || e2 < 0.0f) {
                continue;
            }
            const float w0 = e0 / area;
            const float w1 = e1 / area;
            const float w2 = e2 / area;
            // 深度测试（混合之前）：未通过则整像素跳过。
            if (draw.depth_test.enable != 0u) {
                const float z = w0 * vertex_z[0] + w1 * vertex_z[1] + w2 * vertex_z[2];
                const u64 depth_addr =
                    draw.depth_test.addr +
                    (static_cast<u64>(py) * draw.depth_test.width + static_cast<u64>(px)) * 4u;
                auto stored = memory_.read32(depth_addr);
                if (!stored.has_value()) {
                    return std::unexpected(stored.error());
                }
                if (!depth_compare(draw.depth_test.func, z, std::bit_cast<float>(*stored))) {
                    continue;
                }
                if (draw.depth_test.write_enable != 0u) {
                    if (auto status = memory_.write32(depth_addr, std::bit_cast<u32>(z));
                        !status.has_value()) {
                        return status;
                    }
                }
            }
            u32 out = 0;
            for (u32 shift = 0; shift <= 24; shift += 8) {
                const float value = w0 * channel(vc[0], shift) + w1 * channel(vc[1], shift) +
                                    w2 * channel(vc[2], shift);
                u32 byte = static_cast<u32>(value * 255.0f + 0.5f);
                if (byte > 255u) {
                    byte = 255u;  // 数值防御（权重和≈1，正常不会触发）
                }
                out |= byte << shift;
            }
            const u64 pixel_address =
                pixel_addr_(dst, static_cast<u32>(px), static_cast<u32>(py));
            if (draw.blend.enable != 0u) {
                auto dest_color = memory_.read32(pixel_address);
                if (!dest_color.has_value()) {
                    return std::unexpected(dest_color.error());
                }
                out = blend_pixels_(draw.blend, out, *dest_color);
            }
            if (auto status = memory_.write32(pixel_address, out); !status.has_value()) {
                return status;
            }
        }
    }
    return {};
}

u32 SoftwareBackend::blend_pixels_(const rhi::BlendDesc& blend, u32 source, u32 dest) noexcept {
    const float src_alpha = static_cast<float>((source >> 24) & 0xFFu) / 255.0f;
    const float dst_alpha = static_cast<float>((dest >> 24) & 0xFFu) / 255.0f;
    u32 out = 0;
    for (u32 shift = 0; shift <= 24; shift += 8) {
        const float src_channel = static_cast<float>((source >> shift) & 0xFFu) / 255.0f;
        const float dst_channel = static_cast<float>((dest >> shift) & 0xFFu) / 255.0f;
        const bool alpha_channel = shift == 24u;
        const rhi::BlendEquation operation =
            alpha_channel ? blend.alpha_op : blend.color_op;
        const rhi::BlendFactor src_factor =
            alpha_channel ? blend.alpha_source : blend.color_source;
        const rhi::BlendFactor dst_factor = alpha_channel ? blend.alpha_dest : blend.color_dest;
        float value = apply_blend_equation(
                operation,
                src_channel * blend_factor_value(src_factor, src_channel, src_alpha, dst_channel,
                                                  dst_alpha),
                dst_channel * blend_factor_value(dst_factor, src_channel, src_alpha, dst_channel,
                                                 dst_alpha));
        value = std::clamp(value, 0.0f, 1.0f);
        u32 byte = static_cast<u32>(value * 255.0f + 0.5f);
        if (byte > 255u) {
            byte = 255u;
        }
        out |= byte << shift;
    }
    return out;
}

Status SoftwareBackend::submit(RenderPassView pass) noexcept {
    ++submits_;
    if (pass.command_offset != 0) {
        return std::unexpected(make_error(StatusCode::Unsupported, "sw: nonzero command offset"));
    }
    if (pass.commands == nullptr) {
        if (pass.command_count != 0) {
            return std::unexpected(make_error(StatusCode::InvalidArgument, "sw: null commands"));
        }
        return {};
    }
    const auto* commands = static_cast<const rhi::Command*>(pass.commands);
    for (u32 i = 0; i < pass.command_count; ++i) {
        switch (commands[i].kind) {
        case rhi::Command::Kind::Clear:
            if (auto status = execute_clear_(commands[i]); !status.has_value()) {
                return status;
            }
            break;
        case rhi::Command::Kind::Blit:
            if (auto status = execute_blit_(commands[i]); !status.has_value()) {
                return status;
            }
            break;
        case rhi::Command::Kind::DrawTriangles:
            if (auto status = execute_draw_(commands[i]); !status.has_value()) {
                return status;
            }
            break;
        default:
            // 未知命令类型：绝不静默跳过（RHI 命令未来要跨 ABI / RPC 传输）。
            return std::unexpected(
                make_error(StatusCode::Unsupported, "sw: unknown command kind"));
        }
        ++executed_;
    }
    return {};
}

Status SoftwareBackend::present(u64 frame_id) noexcept {
    (void)frame_id;
    ++presents_;
    return {};
}

}  // namespace wrinkle::render
