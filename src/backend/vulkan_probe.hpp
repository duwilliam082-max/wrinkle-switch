// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// R1.2 Step 0：Vulkan 设备就绪自检（零外部依赖）。
//
// 为什么存在：ADR 0008 批准的正式后端需要 Vulkan-Headers（本机开发头缺失），
// 但"是否值得启用 Vulkan 路径"必须先有可判定事实——尤其在 CI（无 GPU 保障）。
// 本模块**动态加载系统 Vulkan loader**（Windows: vulkan-1.dll / POSIX: libvulkan.so.1），
// 只使用公开 C ABI 的最小子集创建 instance 并枚举物理设备，不需要任何 SDK/头文件，
// 因此可在纯软件构建里编译、在无设备环境里优雅降级。
//
// 事实来源（Vulkan 公开 ABI）：
//   * vkGetInstanceProcAddr 由 loader 导出；其余入口经它获取；
//   * VkApplicationInfo / VkInstanceCreateInfo 的字段顺序与 sType 值（0 / 1）；
//   * VkPhysicalDeviceProperties 前缀字段偏移：apiVersion@0、driverVersion@4、
//     vendorID@8、deviceID@12、deviceType@16、deviceName@20（VK_MAX_PHYSICAL_DEVICE_NAME_SIZE=256）；
//   * API 版本编码：major=bits31:22、minor=bits21:12、patch=bits11:0。
//
// 诚实边界：本模块**不是**渲染后端，不创建 device/queue/image，不执行 RHI 命令；
// 它只提供"设备是否可用 + 驱动报告的版本"这一降级判据。结构体按公开 ABI 手写，
// 通过 CLI 与系统 vulkaninfo 的输出对照验证；若未来官方头引入，正式后端改用官方头。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/interface/result.hpp"

namespace wrinkle::render {

/// vkGetPhysicalDeviceProperties 输出缓冲的最小安全大小（真实结构约 820B）。
inline constexpr std::size_t kVkDevicePropertiesBufferBytes = 1024;

struct VulkanDeviceInfo {
    u32 api_version{0};  // Vulkan 编码版本号
    u32 vendor_id{0};
    u32 device_id{0};
    std::string device_name{};
};

struct VulkanProbeReport {
    u32 instance_api_version{0};  // 0 = loader 未提供 vkEnumerateInstanceVersion
    std::vector<VulkanDeviceInfo> devices{};
    /// 非空 = loader 缺失/入口缺失/instance 创建失败（降级信息，不是进程级错误）。
    std::string loader_error{};
};

/// 纯函数：从 vkGetPhysicalDeviceProperties 的原始缓冲解析前缀字段（CI 可测，不需 GPU）。
[[nodiscard]] VulkanDeviceInfo parse_device_properties(std::span<const std::byte> props) noexcept;

/// 纯函数：Vulkan 编码版本号 → "major.minor.patch"。
[[nodiscard]] std::string format_api_version(u32 version) noexcept;

/// 动态加载 loader → 创建 instance → 枚举物理设备。
/// 无 loader / 无设备均返回成功报告（loader_error / 空 devices），便于调用方降级。
/// 仅当宿主内存分配等异常情况才返回错误。
[[nodiscard]] Result<VulkanProbeReport> probe_vulkan_devices() noexcept;

}  // namespace wrinkle::render
