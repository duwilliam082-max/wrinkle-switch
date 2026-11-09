// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// R1.2 Step 0 CLI：设备就绪自检（零外部依赖）。
// 无 loader / 无设备时输出降级信息并返回 0（CI 友好），不视为失败。

#include <cstdio>

#include "backend/vulkan_probe.hpp"

int main() {
    const auto report = wrinkle::render::probe_vulkan_devices();
    if (!report.has_value()) {
        std::printf("vulkan probe: internal error\n");
        return 1;
    }
    if (!report->loader_error.empty()) {
        std::printf("vulkan loader: unavailable (%s)\n", report->loader_error.c_str());
        std::printf("devices: 0 (degrade to software backend)\n");
        return 0;
    }

    std::printf("vulkan instance api: %s\n",
                wrinkle::render::format_api_version(report->instance_api_version).c_str());
    std::printf("devices: %zu\n", report->devices.size());
    for (std::size_t i = 0; i < report->devices.size(); ++i) {
        const auto& device = report->devices[i];
        std::printf("  [%zu] %s | api=%s | vendor=0x%08X | device=0x%08X\n", i,
                    device.device_name.c_str(),
                    wrinkle::render::format_api_version(device.api_version).c_str(),
                    device.vendor_id, device.device_id);
    }
    return 0;
}
