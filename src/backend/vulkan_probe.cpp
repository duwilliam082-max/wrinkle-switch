// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/vulkan_probe.hpp"

#include <array>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace wrinkle::render {

namespace {

constexpr u32 kVkStructureTypeApplicationInfo = 0;
constexpr u32 kVkStructureTypeInstanceCreateInfo = 1;
constexpr u32 kVkApiVersion10 = 1u << 22;  // VK_API_VERSION_1_0
constexpr int kVkSuccess = 0;
constexpr std::size_t kVkDeviceNameOffset = 20;
constexpr std::size_t kVkDeviceNameBytes = 256;

// 公开 ABI 的最小手写声明（不引入任何外部头）。
struct VkApplicationInfoAbi {
    u32 s_type;
    const void* next;
    const char* application_name;
    u32 application_version;
    const char* engine_name;
    u32 engine_version;
    u32 api_version;
};

struct VkInstanceCreateInfoAbi {
    u32 s_type;
    const void* next;
    u32 flags;
    const VkApplicationInfoAbi* application_info;
    u32 enabled_layer_count;
    const char* const* enabled_layer_names;
    u32 enabled_extension_count;
    const char* const* enabled_extension_names;
};

using VkInstanceHandle = void*;
using VkPhysicalDeviceHandle = void*;

using FnGetInstanceProcAddr = void* (*)(VkInstanceHandle, const char*);
using FnEnumerateInstanceVersion = int (*)(u32*);
using FnCreateInstance = int (*)(const VkInstanceCreateInfoAbi*, const void*, VkInstanceHandle*);
using FnDestroyInstance = void (*)(VkInstanceHandle, const void*);
using FnEnumeratePhysicalDevices = int (*)(VkInstanceHandle, u32*, VkPhysicalDeviceHandle*);
using FnGetPhysicalDeviceProperties = void (*)(VkPhysicalDeviceHandle, void*);

[[nodiscard]] u32 read_u32_le(std::span<const std::byte> bytes, std::size_t at) noexcept {
    if (at + 4 > bytes.size()) {
        return 0;
    }
    u32 value = 0;
    for (u32 i = 0; i < 4; ++i) {
        value |= static_cast<u32>(std::to_integer<u8>(bytes[at + i])) << (8 * i);
    }
    return value;
}

/// 位型转换 loader 返回的入口地址（POSIX dlsym / Win32 GetProcAddress 惯例）。
/// 用 memcpy 而非 reinterpret_cast：避开 -Wcast-function-type 与 -Wpedantic 的
/// 函数/对象指针转换告警；目标平台函数指针与 void* 等宽（static_assert 守卫）。
template <typename Fn>
[[nodiscard]] Fn as_fn(void* raw) noexcept {
    static_assert(sizeof(Fn) == sizeof(void*));
    Fn result{};
    if (raw != nullptr) {
        std::memcpy(&result, &raw, sizeof(result));
    }
    return result;
}

struct Loader {
    void* handle{nullptr};
    FnGetInstanceProcAddr get_proc{nullptr};

    [[nodiscard]] bool open() noexcept {
#ifdef _WIN32
        handle = reinterpret_cast<void*>(LoadLibraryA("vulkan-1.dll"));
        if (handle == nullptr) {
            return false;
        }
        void* raw = reinterpret_cast<void*>(
            GetProcAddress(static_cast<HMODULE>(handle), "vkGetInstanceProcAddr"));
#else
        handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (handle == nullptr) {
            return false;
        }
        void* raw = dlsym(handle, "vkGetInstanceProcAddr");
#endif
        get_proc = as_fn<FnGetInstanceProcAddr>(raw);
        return get_proc != nullptr;
    }

    void close() noexcept {
        if (handle == nullptr) {
            return;
        }
#ifdef _WIN32
        (void)FreeLibrary(static_cast<HMODULE>(handle));
#else
        (void)dlclose(handle);
#endif
        handle = nullptr;
        get_proc = nullptr;
    }
};

}  // namespace

VulkanDeviceInfo parse_device_properties(std::span<const std::byte> props) noexcept {
    VulkanDeviceInfo info{};
    info.api_version = read_u32_le(props, 0);
    info.vendor_id = read_u32_le(props, 8);
    info.device_id = read_u32_le(props, 12);
    for (std::size_t i = 0; i < kVkDeviceNameBytes; ++i) {
        const std::size_t at = kVkDeviceNameOffset + i;
        if (at >= props.size()) {
            break;
        }
        const auto value = std::to_integer<u8>(props[at]);
        if (value == 0) {
            break;
        }
        info.device_name.push_back(static_cast<char>(value));
    }
    return info;
}

std::string format_api_version(u32 version) noexcept {
    const u32 major = version >> 22;
    const u32 minor = (version >> 12) & 0x3FFu;
    const u32 patch = version & 0xFFFu;
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

Result<VulkanProbeReport> probe_vulkan_devices() noexcept {
    VulkanProbeReport report{};
    Loader loader{};
    if (!loader.open()) {
        report.loader_error = "vulkan loader unavailable / vkGetInstanceProcAddr missing";
        return report;
    }

    // Vulkan 1.1+ 入口；缺失时留 0（Vulkan 1.0 loader 的合法形态）。
    // 全局入口：null instance 查询。
    const auto enumerate_version = as_fn<FnEnumerateInstanceVersion>(
        loader.get_proc(nullptr, "vkEnumerateInstanceVersion"));
    if (enumerate_version != nullptr) {
        u32 version = 0;
        if (enumerate_version(&version) == kVkSuccess) {
            report.instance_api_version = version;
        }
    }
    const auto create_instance = as_fn<FnCreateInstance>(
        loader.get_proc(nullptr, "vkCreateInstance"));
    if (create_instance == nullptr) {
        report.loader_error = "vkCreateInstance global entry point missing";
        loader.close();
        return report;
    }

    VkApplicationInfoAbi app{};
    app.s_type = kVkStructureTypeApplicationInfo;
    app.application_name = "wrinkle26-probe";
    app.engine_name = "wrinkle26";
    app.api_version = kVkApiVersion10;

    VkInstanceCreateInfoAbi create_info{};
    create_info.s_type = kVkStructureTypeInstanceCreateInfo;
    create_info.application_info = &app;

    VkInstanceHandle instance = nullptr;
    const int created = create_instance(&create_info, nullptr, &instance);
    if (created != kVkSuccess || instance == nullptr) {
        report.loader_error = "vkCreateInstance failed (result " + std::to_string(created) + ")";
        loader.close();
        return report;
    }

    // instance 级入口：规范要求在**有效 instance** 上查询（null instance 只保证全局命令）。
    const auto destroy_instance = as_fn<FnDestroyInstance>(
        loader.get_proc(instance, "vkDestroyInstance"));
    const auto enumerate_devices = as_fn<FnEnumeratePhysicalDevices>(
        loader.get_proc(instance, "vkEnumeratePhysicalDevices"));
    const auto get_properties = as_fn<FnGetPhysicalDeviceProperties>(
        loader.get_proc(instance, "vkGetPhysicalDeviceProperties"));
    if (destroy_instance == nullptr || enumerate_devices == nullptr || get_properties == nullptr) {
        report.loader_error = "vulkan instance-level entry points missing";
        if (destroy_instance != nullptr) {
            destroy_instance(instance, nullptr);
        }
        loader.close();
        return report;
    }

    u32 count = 0;
    const int listed = enumerate_devices(instance, &count, nullptr);
    if (listed == kVkSuccess && count > 0) {
        // 上限防御：畸形驱动不应触发巨额分配。
        constexpr u32 kMaxDevices = 64;
        if (count > kMaxDevices) {
            count = kMaxDevices;
        }
        std::vector<VkPhysicalDeviceHandle> handles(count, nullptr);
        const int filled = enumerate_devices(instance, &count, handles.data());
        if (filled == kVkSuccess) {
            for (u32 i = 0; i < count && i < handles.size(); ++i) {
                if (handles[i] == nullptr) {
                    continue;
                }
                std::array<std::byte, kVkDevicePropertiesBufferBytes> props{};
                get_properties(handles[i], props.data());
                report.devices.push_back(parse_device_properties(props));
            }
        }
    }

    destroy_instance(instance, nullptr);
    loader.close();
    return report;
}

}  // namespace wrinkle::render
