// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// R1.2 Step 0 用例：设备属性解析黄金（CI 可跑，不需 GPU）+ 版本解码 + 降级路径。
#include "check.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "backend/vulkan_probe.hpp"

namespace {

using namespace wrinkle;

void put32(std::vector<std::byte>& bytes, std::size_t at, u32 value) noexcept {
    for (u32 i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::byte>((value >> (8 * i)) & 0xFFu);
    }
}

void test_parse_device_properties_golden() {
    // 合成 VkPhysicalDeviceProperties 前缀（公开 ABI 偏移）：api@0 / vendor@8 /
    // device@12 / name@20，api=1.4.325 → (1<<22)|(4<<12)|325 = 0x00404145。
    std::vector<std::byte> props(render::kVkDevicePropertiesBufferBytes, std::byte{});
    put32(props, 0, 0x00404145u);
    put32(props, 4, 0x12345678u);  // driverVersion（不消费）
    put32(props, 8, 0x10DEu);
    put32(props, 12, 0x28A0u);
    constexpr const char* kName = "NVIDIA GeForce RTX 4060 Laptop GPU";
    std::memcpy(props.data() + 20, kName, std::strlen(kName));

    const auto info = render::parse_device_properties(props);
    WRINKLE_CHECK_EQ(info.api_version, 0x00404145u);
    WRINKLE_CHECK_EQ(info.vendor_id, 0x10DEu);
    WRINKLE_CHECK_EQ(info.device_id, 0x28A0u);
    WRINKLE_CHECK(info.device_name == kName);

    // 短缓冲：不越界、不崩溃，已存在字段仍可读，名称为空。
    std::array<std::byte, 24> short_props{};
    const auto short_info = render::parse_device_properties(short_props);
    WRINKLE_CHECK_EQ(short_info.api_version, 0u);
    WRINKLE_CHECK(short_info.device_name.empty());

    // 无 NUL 的 256 字节名称：必须在缓冲边界处截断，不读越界。
    std::vector<std::byte> no_nul(20 + 256, std::byte{'A'});
    const auto truncated = render::parse_device_properties(no_nul);
    WRINKLE_CHECK_EQ(truncated.device_name.size(), std::size_t{256});
}

void test_format_api_version() {
    WRINKLE_CHECK(render::format_api_version(0x00404145u) == "1.4.325");
    WRINKLE_CHECK(render::format_api_version(0x00400000u) == "1.0.0");
    WRINKLE_CHECK(render::format_api_version(0x00403000u) == "1.3.0");
    WRINKLE_CHECK(render::format_api_version(0u) == "0.0.0");
}

void test_probe_degrades_gracefully() {
    const auto report = render::probe_vulkan_devices();
    WRINKLE_CHECK(report.has_value());
    if (!report.has_value()) {
        return;
    }
    if (!report->loader_error.empty()) {
        // 无 loader / 入口缺失 / instance 创建失败 → 明确降级，不产生幽灵设备。
        WRINKLE_CHECK(report->devices.empty());
        return;
    }
    // 有设备时做弱一致性断言（CI 无设备不因此失败）。
    for (const auto& device : report->devices) {
        WRINKLE_CHECK(device.api_version != 0u);
        WRINKLE_CHECK(!device.device_name.empty());
    }
}

}  // namespace

int run_vulkan_probe_suite() {
    test_parse_device_properties_golden();
    test_format_api_version();
    test_probe_degrades_gracefully();
    return wrinkle::test::failure_counter();
}
