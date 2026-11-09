// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// NRO 解析 + MOD0 重定位（地基线 G1.3）。
//
// 定位：纯函数式装载前处理——输入合成/自持的 NRO 字节流与装载基址，
// 输出"可直接映射进进程地址空间"的页对齐镜像（含 .bss 零填充 + 重定位已应用）。
// 不触碰内核、不触碰 IMemory（G1.4 装载闭环负责"登记区域 + 映射 + 建线程"）。
//
// 事实来源（重述自公开格式定义与参考实现的头结构；代码全部自研）：
//   * NroHeader 0x80B：+0x00 入口指令（通常是 B +8）/ +0x04 MOD0 偏移 /
//     +0x08 'HOME' / +0x0C 'BREW' / +0x10 'NRO0' / +0x18 file_size /
//     +0x20..0x37 三段 {offset,size}（text / ro / data）/ +0x38 bss_size；
//   * ModHeader 0x1CB：magic 'MOD0' / dynamic_offset / bss_start / bss_end /
//     unwind_start / unwind_end / module_offset（bss 尺寸以 bss_end−bss_start 为准）；
//   * .dynamic 位于 MOD0 + dynamic_offset，16B/项 {d_tag(s64), d_val(u64)}，
//     DT_NULL=0 终止；DT_RELA=7 / DT_RELASZ=8 / DT_RELAENT=9 /
//     DT_RELRSZ=35 / DT_RELR=36 / DT_RELRENT=37；
//   * Elf64_Rela 24B {r_offset, r_info, r_addend}；类型 = r_info & 0xFFFFFFFF、
//     符号下标 = r_info >> 32；R_AARCH64_RELATIVE = 1027。
//
// v0 重定位契约（文档化）：
//   * RELATIVE：*(u64*)(image + r_offset) = load_base + r_addend（标准 ELF 语义）；
//     参考实现的 JIT 模块路径采用"读旧值 + addend"的自身约定——本项目按公开
//     标准实现，合成 fixture 钉死。
//   * RELR：按 gABI 位图——偶数项给出目标地址并应用，奇数项为 63 位位图，
//     命中位在 where + bit*8 处应用；RELR 应用 = 旧值 + load_base。
//     （参考 JIT 路径的位图循环按其自身下标约定实现，本项目按公开规则。）
//   * 其他重定位类型（ABS64 / GLOB_DAT / JUMP_SLOT / TLS 等）→ Unsupported，
//     绝不静默跳过；需符号解析的形态待 G1.4 之后按需扩展。
//   * dynamic 的未识别 tag 按 ELF 惯例忽略（与"未知寄存器报错"不是同一类：
//     dynamic 是开放标签集）。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/interface/result.hpp"

namespace wrinkle::loader {

/// NRO 页粒度（与 kRegionPageBytes 对应；测试用 static_assert 互锁）。
inline constexpr u64 kNroPageBytes = 0x1000;
/// 镜像大小防御上限（避免畸形 file_size/bss_size 触发巨额分配）。
inline constexpr u64 kNroMaxImageBytes = 64ULL * 1024 * 1024;

/// 头字段常量（事实）。
inline constexpr u32 kNroMagic = 0x30524F4Eu;    // 'NRO0'（小端）
inline constexpr u32 kMod0Magic = 0x30444F4Du;   // 'MOD0'（小端）
inline constexpr u32 kNroHeaderBytes = 0x80;
inline constexpr u32 kMod0HeaderBytes = 0x1C;

/// ELF dynamic / 重定位常量（事实）。
inline constexpr u64 kDtNull = 0;
inline constexpr u64 kDtRela = 7;
inline constexpr u64 kDtRelasz = 8;
inline constexpr u64 kDtRelaent = 9;
inline constexpr u64 kDtRelrsz = 35;
inline constexpr u64 kDtRelr = 36;
inline constexpr u64 kDtRelrent = 37;
inline constexpr u64 kElf64RelaBytes = 24;
inline constexpr u64 kElf64RelrBytes = 8;
inline constexpr u64 kRelocRelative = 1027;  // R_AARCH64_RELATIVE

/// 页对齐（装载器与解析器共用同一口径）。
[[nodiscard]] constexpr u64 align_up_nro(u64 value, u64 alignment = kNroPageBytes) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

/// 段记录（文件内偏移 + 字节数）。
struct NroSegment {
    u32 file_offset{0};
    u32 size{0};
};

/// 解析结果（全部为事实字段；不持有指针，可拷贝）。
struct NroInfo {
    u32 entry_insn{0};      // 头 +0x00 的入口指令字
    VAddr entry{0};         // 进程入口 = load_base（NRO 第一条指令在基址处）
    u32 file_size{0};
    u32 mod_offset{0};
    bool homebrew_marker{false};  // 'HOME' + 'BREW'
    std::array<NroSegment, 3> segments{};  // text / rodata / data
    u32 header_bss_size{0};
    u32 bss_size{0};        // MOD0 存在时取 bss_end−bss_start，否则取头字段
    bool has_mod0{false};
    u32 dynamic_offset{0};  // 相对 MOD0 起点
    u32 bss_start{0};
    u32 bss_end{0};
    u32 unwind_start{0};
    u32 unwind_end{0};
    u32 module_offset{0};
    u64 image_size{0};       // 页对齐文件镜像 + 页对齐 bss
    u32 relocations_applied{0};
};

/// 已装载镜像（image 已页对齐、bss 清零、重定位已应用）。
struct NroModule {
    NroInfo info{};
    std::vector<std::byte> image{};
};

/// 解析 NRO + 应用 MOD0 重定位。断言式：任何畸形字段 / 越界 / 未支持类型显式报错。
[[nodiscard]] Result<NroModule> parse_nro(std::span<const std::byte> bytes,
                                          VAddr load_base) noexcept;

}  // namespace wrinkle::loader
