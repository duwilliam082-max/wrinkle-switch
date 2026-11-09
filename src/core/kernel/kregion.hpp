// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 内存区域（地基线 G1.2）——进程视角的区域记录与 R/W/X 权限。
//
// v0 语义（断言式、文档化）：
//   * 区域是"进程地址空间的记录"（纯记录层）：底层页映射仍由宿主/装载器经
//     IMemory::map 完成（带宿主缓冲），本层登记"哪些地址、什么状态、什么权限"——
//     G1.4 装载闭环时两层串联（装载器 = 底层映射 + 区域登记 + 断言代码段有 X 权限）；
//   * 状态/权限枚举值与字段顺序对齐真实 ABI（svc_types.h 的事实重述）：
//     MemoryState{Free=0x00, Code=0x03, CodeData=0x04, Normal=0x05, Stack=0x0B}、
//     MemoryPermission{Read=1<<0, Write=1<<1, Execute=1<<2}、
//     MemoryInfo{base, size, state, attribute, permission, ipc, device, padding}（40 字节）；
//   * 未映射地址的 QueryMemory 返回 state=Free + 其余全零（真实语义）；
//   * v0 边界：SVC 号沿用自制 V0 约定空间（QueryMemory=0x06；真实 Horizon 号
//     对齐属 M4 SVC 面重建）；运行期取指守卫（未标记 X 的区域执行 → 故障）需
//     IMemory 权限强制、涉热路径评审——标注为后续切片，当前守卫在装载期断言。
#pragma once

#include <cstdint>

namespace wrinkle {

/// 区域页粒度（与 PageTableMemory 页对齐对应；测试用 static_assert 互锁）。
inline constexpr u64 kRegionPageBytes = 0x1000;

/// 区域权限（位标志；值对齐真实 MemoryPermission）。
namespace region {
inline constexpr u32 kPermRead = 1u << 0;
inline constexpr u32 kPermWrite = 1u << 1;
inline constexpr u32 kPermExecute = 1u << 2;
}  // namespace region

/// 区域状态（值对齐真实 MemoryState；仅收录 v0 用到的）。
namespace region {
inline constexpr u32 kStateFree = 0x00;      // 未映射
inline constexpr u32 kStateCode = 0x03;      // 代码（R+X）
inline constexpr u32 kStateCodeData = 0x04;  // 代码数据
inline constexpr u32 kStateNormal = 0x05;    // 普通数据
inline constexpr u32 kStateStack = 0x0B;     // 线程栈
}  // namespace region

/// 进程区域记录（只增的稳定表项；宿主侧登记，SVC 侧查询）。
struct KRegion {
    VAddr base{0};
    u64 size{0};
    u32 state{region::kStateFree};
    u32 perms{0};
};

/// QueryMemory 的输出 ABI（字段与顺序对齐真实 MemoryInfo；attribute/计数 v0 恒零）。
struct MemoryInfo {
    u64 base_address{0};
    u64 size{0};
    u32 state{region::kStateFree};
    u32 attribute{0};
    u32 permission{0};
    u32 ipc_count{0};
    u32 device_count{0};
    u32 padding{0};
};
static_assert(sizeof(MemoryInfo) == 40);

}  // namespace wrinkle
