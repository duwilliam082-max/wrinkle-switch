// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Fermi2D —— 2D 引擎 v0（M3 合成路径）。
//
// 寄存器偏移全部以"方法号（字偏移）"表达，事实重述自公开的 G80_2D 引擎文档结构
// （参考实现仅用于核对偏移与触发点，未搬运代码）：
//   dst 表面 @ 0x80..0x89；src 表面 @ 0x8C..0x95；operation @ 0xAB；
//   pixels_from_memory @ 0x220 起（dst 矩形 0x22C..0x22F；du/dv 与 src 坐标 0x230..0x237）。
//   Blit 触发点：写 0x237（pixels_from_memory.src_y0 的高字）——与真实引擎一致。
//
// 断言式状态跟踪（R3 缓解策略）：v0.5 支持的语义子集——operation=SrcCopy、
// 双表面 RGBA8(0xCF)、Pitch 或 BlockLinear 布局（block_width/depth 必须为 0）、
// layer=0、depth=1、非零 du/dv（任意正缩放，32.32 定点）。
// 任何偏离都显式报错，绝不静默猜行为。
// 未知寄存器写一律 OutOfRange——宁可快速失败，也不静默吞掉。
#pragma once

#include <optional>

#include "core/gpu/command.hpp"
#include "core/interface/result.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::gpu {

/// fermi_2d 寄存器事实值。
namespace fermi {

inline constexpr u32 kNumRegisters = 0x258;      // 寄存器文件大小（字数）
inline constexpr u32 kRtFormatRgba8Unorm = 0xCF; // RenderTargetFormat::A8R8G8B8_UNORM
inline constexpr u32 kLayoutBlockLinear = 0;     // MemoryLayout::BlockLinear
inline constexpr u32 kLayoutPitch = 1;           // MemoryLayout::Pitch
inline constexpr u32 kOperationSrcCopy = 3;      // Operation::SrcCopy
inline constexpr u32 kBlitTrigger = 0x237;       // pixels_from_memory.src_y0 高字 → 触发 Blit

// 关键寄存器方法号（事实；完整语义表见 kFermiRegisters）。
inline constexpr u32 kRegDstFormat = 0x80;
inline constexpr u32 kRegDstLinear = 0x81;
inline constexpr u32 kRegDstBlockSize = 0x82;
inline constexpr u32 kRegDstDepth = 0x83;
inline constexpr u32 kRegDstLayer = 0x84;
inline constexpr u32 kRegDstPitch = 0x85;
inline constexpr u32 kRegDstWidth = 0x86;
inline constexpr u32 kRegDstHeight = 0x87;
inline constexpr u32 kRegDstAddrUpper = 0x88;
inline constexpr u32 kRegDstAddrLower = 0x89;
inline constexpr u32 kRegSrcFormat = 0x8C;
inline constexpr u32 kRegSrcLinear = 0x8D;
inline constexpr u32 kRegSrcBlockSize = 0x8E;
inline constexpr u32 kRegSrcDepth = 0x8F;
inline constexpr u32 kRegSrcLayer = 0x90;
inline constexpr u32 kRegSrcPitch = 0x91;
inline constexpr u32 kRegSrcWidth = 0x92;
inline constexpr u32 kRegSrcHeight = 0x93;
inline constexpr u32 kRegSrcAddrUpper = 0x94;
inline constexpr u32 kRegSrcAddrLower = 0x95;
inline constexpr u32 kRegOperation = 0xAB;
inline constexpr u32 kRegPfmDstX0 = 0x22C;
inline constexpr u32 kRegPfmDstY0 = 0x22D;
inline constexpr u32 kRegPfmDstWidth = 0x22E;
inline constexpr u32 kRegPfmDstHeight = 0x22F;
inline constexpr u32 kRegPfmDuDx = 0x230;
inline constexpr u32 kRegPfmDvDy = 0x232;
inline constexpr u32 kRegPfmSrcX0 = 0x234;
inline constexpr u32 kRegPfmSrcY0 = 0x236;

}  // namespace fermi

/// 寄存器语义数据表：方法号 → 名称。表外的方法号即"未知"，写入报错。
struct FermiRegisterDesc {
    u32 method;
    const char* name;
};

inline constexpr FermiRegisterDesc kFermiRegisters[]{
    {0x40, "no_operation"},
    {0x44, "wait_for_idle"},
    {0x80, "dst.format"},    {0x81, "dst.linear"},   {0x82, "dst.block_size"},
    {0x83, "dst.depth"},     {0x84, "dst.layer"},    {0x85, "dst.pitch"},
    {0x86, "dst.width"},     {0x87, "dst.height"},   {0x88, "dst.addr_upper"},
    {0x89, "dst.addr_lower"},
    {0x8C, "src.format"},    {0x8D, "src.linear"},   {0x8E, "src.block_size"},
    {0x8F, "src.depth"},     {0x90, "src.layer"},    {0x91, "src.pitch"},
    {0x92, "src.width"},     {0x93, "src.height"},   {0x94, "src.addr_upper"},
    {0x95, "src.addr_lower"},
    {0xA0, "clip.x0"},       {0xA1, "clip.y0"},      {0xA2, "clip.width"},
    {0xA3, "clip.height"},
    {0xAB, "operation"},
    {0x220, "pfm.block_shape"},  {0x221, "pfm.corral_size"},
    {0x222, "pfm.safe_overlap"}, {0x223, "pfm.sample_mode"},
    {0x22C, "pfm.dst_x0"},       {0x22D, "pfm.dst_y0"},
    {0x22E, "pfm.dst_width"},    {0x22F, "pfm.dst_height"},
    {0x230, "pfm.du_dx.lo"},     {0x231, "pfm.du_dx.hi"},
    {0x232, "pfm.dv_dy.lo"},     {0x233, "pfm.dv_dy.hi"},
    {0x234, "pfm.src_x0.lo"},    {0x235, "pfm.src_x0.hi"},
    {0x236, "pfm.src_y0.lo"},    {0x237, "pfm.src_y0.hi"},
};

/// 查寄存器名；未知返回 nullptr。
[[nodiscard]] constexpr const char* fermi_register_name(u32 method) noexcept {
    for (const FermiRegisterDesc& desc : kFermiRegisters) {
        if (desc.method == method) {
            return desc.name;
        }
    }
    return nullptr;
}

/// Fermi2D 引擎：寄存器文件 + "寄存器写 → RHI 命令"的翻译器。
/// 无自有 I/O 与显存访问——blit 语义被翻译成 rhi::Command 交给后端执行，
/// 引擎本身保持纯状态机（可单测、可确定性回放）。
class Fermi2D final {
public:
    Fermi2D() = default;
    Fermi2D(const Fermi2D&) = delete;
    Fermi2D& operator=(const Fermi2D&) = delete;

    /// 写一个方法。若本次写入落在触发点（0x237）则返回翻译好的 RHI Blit 命令。
    /// 未知寄存器 / 超出寄存器文件 → OutOfRange（断言式，不静默忽略）。
    [[nodiscard]] Result<std::optional<rhi::Command>> call_method(u32 method, u32 argument) noexcept;

    /// 读寄存器（观测 / 测试用；调用方保证 method < fermi::kNumRegisters）。
    [[nodiscard]] u32 reg(u32 method) const noexcept { return regs_[method]; }

private:
    /// 触发点：把当前寄存器状态翻译成 RHI Blit。任何 v0.5 不支持的语义显式报错。
    [[nodiscard]] Result<rhi::Command> build_blit_() noexcept;

    /// 寄存器组 → 渲染级表面描述（layout / block_size 一并翻译与校验）。
    [[nodiscard]] Result<rhi::SurfaceDesc> surface_(u32 format, u32 layout, u32 block_size,
                                                    u32 pitch, u32 width, u32 height,
                                                    u32 addr_upper, u32 addr_lower) const noexcept;

    [[nodiscard]] u64 reg64(u32 method) const noexcept {
        return static_cast<u64>(regs_[method]) | (static_cast<u64>(regs_[method + 1]) << 32);
    }

    u32 regs_[fermi::kNumRegisters]{};
};

}  // namespace wrinkle::gpu
