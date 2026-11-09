// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 用户自持系统固件 dump 的结构化只读扫描（Loader/Crypto 首片）。
//
// 边界：只统计文件名扩展与目录结构等**非敏感元数据**，不读取、不解析任何
// 内容本体；真实导入（NCA 解析 / 系统档案装载）属于后续里程碑。
// 合规事实见 docs/m3-user-assets.md：固件必须来自用户自己主机的 dump，
// 位于仓库外目录；本模块绝不生成、修改或分发固件内容。
#pragma once

#include <string_view>

#include "core/interface/result.hpp"

namespace wrinkle::loader {

/// 固件目录的非敏感结构报告。
struct FirmwareReport {
    u32 nca_count{0};        // 递归统计的 .nca 文件数（大小写不敏感）
    u32 nsp_count{0};        // 递归统计的 .nsp 文件数（系统更新包形态）
    u32 directory_count{0};  // 顶层子目录数（Ryujinx 布局为 00/ 01/ ...）
    u64 nca_bytes{0};        // .nca 总字节数
};

/// 扫描固件 dump 目录（保留原始层级，见 m3-user-assets.md §6）。
/// 目录不存在 → NotFound。
Result<FirmwareReport> scan_firmware_directory(std::string_view path);

}  // namespace wrinkle::loader
