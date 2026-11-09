// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/gpu/fermi_2d.hpp"

#include "core/gpu/texture/swizzle.hpp"

namespace wrinkle::gpu {

Result<std::optional<rhi::Command>> Fermi2D::call_method(u32 method, u32 argument) noexcept {
    if (method >= fermi::kNumRegisters) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "fermi_2d: method beyond register file"));
    }
    if (fermi_register_name(method) == nullptr) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "fermi_2d: unknown register"));
    }
    regs_[method] = argument;

    if (method == fermi::kBlitTrigger) {
        rhi::Command command{};
        if (auto built = build_blit_(); !built.has_value()) {
            return std::unexpected(built.error());
        } else {
            command = *built;
        }
        return std::optional<rhi::Command>{command};
    }
    return std::optional<rhi::Command>{};
}

Result<rhi::SurfaceDesc> Fermi2D::surface_(u32 format, u32 layout, u32 block_size, u32 pitch,
                                            u32 width, u32 height, u32 addr_upper,
                                            u32 addr_lower) const noexcept {
    rhi::SurfaceDesc desc{};
    if (layout == fermi::kLayoutPitch) {
        desc.layout = rhi::Layout::Pitch;
    } else if (layout == fermi::kLayoutBlockLinear) {
        desc.layout = rhi::Layout::BlockLinear;
        auto block_height_log2 = texture::decode_block_size(block_size);
        if (!block_height_log2.has_value()) {
            return std::unexpected(block_height_log2.error());
        }
        desc.block_height_log2 = *block_height_log2;
    } else {
        return std::unexpected(make_error(StatusCode::Unsupported, "fermi_2d: unknown layout"));
    }
    desc.addr = (static_cast<u64>(addr_upper) << 32) | static_cast<u64>(addr_lower);
    desc.width = width;
    desc.height = height;
    desc.pitch = pitch;  // BlockLinear 时由后端忽略（步长由 width 派生）
    desc.format =
        (format == fermi::kRtFormatRgba8Unorm) ? rhi::Format::Rgba8Unorm : rhi::Format::Unknown;
    return desc;
}

Result<rhi::Command> Fermi2D::build_blit_() noexcept {
    // ---- 断言式状态校验：v0.5 明确支持的语义子集，偏离即报错 ----
    if (regs_[fermi::kRegOperation] != fermi::kOperationSrcCopy) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "fermi_2d: only SrcCopy operation"));
    }
    if (regs_[fermi::kRegDstFormat] != fermi::kRtFormatRgba8Unorm ||
        regs_[fermi::kRegSrcFormat] != fermi::kRtFormatRgba8Unorm) {
        return std::unexpected(make_error(StatusCode::Unsupported, "fermi_2d: only RGBA8 surfaces"));
    }
    if (regs_[fermi::kRegDstLayer] != 0 || regs_[fermi::kRegSrcLayer] != 0) {
        return std::unexpected(make_error(StatusCode::Unsupported, "fermi_2d: layer must be zero"));
    }
    if (regs_[fermi::kRegDstDepth] != 1 || regs_[fermi::kRegSrcDepth] != 1) {
        return std::unexpected(make_error(StatusCode::Unsupported, "fermi_2d: depth must be one"));
    }
    // 缩放步长（32.32 定点）：非零（零步长 = 无穷放大，显式拒绝）。
    const u64 step_x = reg64(fermi::kRegPfmDuDx);
    const u64 step_y = reg64(fermi::kRegPfmDvDy);
    if (step_x == 0 || step_y == 0) {
        return std::unexpected(make_error(StatusCode::Unsupported, "fermi_2d: zero derivative"));
    }

    // ---- 装填表面与矩形（寄存器 → 渲染级抽象）----
    auto dst = surface_(regs_[fermi::kRegDstFormat], regs_[fermi::kRegDstLinear],
                        regs_[fermi::kRegDstBlockSize], regs_[fermi::kRegDstPitch],
                        regs_[fermi::kRegDstWidth], regs_[fermi::kRegDstHeight],
                        regs_[fermi::kRegDstAddrUpper], regs_[fermi::kRegDstAddrLower]);
    if (!dst.has_value()) {
        return std::unexpected(dst.error());
    }
    auto src = surface_(regs_[fermi::kRegSrcFormat], regs_[fermi::kRegSrcLinear],
                        regs_[fermi::kRegSrcBlockSize], regs_[fermi::kRegSrcPitch],
                        regs_[fermi::kRegSrcWidth], regs_[fermi::kRegSrcHeight],
                        regs_[fermi::kRegSrcAddrUpper], regs_[fermi::kRegSrcAddrLower]);
    if (!src.has_value()) {
        return std::unexpected(src.error());
    }

    // dst 矩形：s32 寄存器；src 坐标：32.32 定点取整部（>>32），与真实引擎一致。
    // v0.5 诚实边界：源采样原点只取整数部分（亚像素原点留待后续切片）。
    const s32 dst_x = static_cast<s32>(regs_[fermi::kRegPfmDstX0]);
    const s32 dst_y = static_cast<s32>(regs_[fermi::kRegPfmDstY0]);
    const s32 width = static_cast<s32>(regs_[fermi::kRegPfmDstWidth]);
    const s32 height = static_cast<s32>(regs_[fermi::kRegPfmDstHeight]);
    const s32 src_x = static_cast<s32>(reg64(fermi::kRegPfmSrcX0) >> 32);
    const s32 src_y = static_cast<s32>(reg64(fermi::kRegPfmSrcY0) >> 32);

    rhi::Command command{};
    command.kind = rhi::Command::Kind::Blit;
    command.src = *src;
    command.dst = *dst;
    command.src_rect = rhi::Rect{src_x, src_y, width, height};
    command.dst_rect = rhi::Rect{dst_x, dst_y, width, height};
    command.step_x = step_x;
    command.step_y = step_y;
    return command;
}

}  // namespace wrinkle::gpu
