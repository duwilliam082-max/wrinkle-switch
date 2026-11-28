// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "backend/render_vulkan.hpp"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <vector>

#include "backend/vulkan_probe.hpp"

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

#include "backend/blit_sampler.hpp"
#include "backend/draw_raster.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::render {

namespace {

// 需要的实例级与设备级入口（全部动态加载；不链接 vulkan-1.lib / libvulkan.so）。
#define VK_INSTANCE_FUNCS(X)                                                                       \
    X(vkCreateInstance)                                                                            \
    X(vkDestroyInstance)                                                                           \
    X(vkEnumeratePhysicalDevices)                                                                  \
    X(vkGetPhysicalDeviceQueueFamilyProperties)                                                    \
    X(vkGetPhysicalDeviceMemoryProperties)                                                         \
    X(vkCreateDevice)

#define VK_DEVICE_FUNCS(X)                                                                         \
    X(vkDestroyDevice)                                                                             \
    X(vkGetDeviceQueue)                                                                            \
    X(vkCreateCommandPool)                                                                         \
    X(vkDestroyCommandPool)                                                                        \
    X(vkResetCommandPool)                                                                          \
    X(vkAllocateCommandBuffers)                                                                    \
    X(vkCreateFence)                                                                               \
    X(vkDestroyFence)                                                                              \
    X(vkResetFences)                                                                               \
    X(vkWaitForFences)                                                                             \
    X(vkCreateBuffer)                                                                              \
    X(vkDestroyBuffer)                                                                             \
    X(vkGetBufferMemoryRequirements)                                                               \
    X(vkAllocateMemory)                                                                            \
    X(vkFreeMemory)                                                                                \
    X(vkBindBufferMemory)                                                                          \
    X(vkMapMemory)                                                                                 \
    X(vkUnmapMemory)                                                                               \
    X(vkBeginCommandBuffer)                                                                        \
    X(vkEndCommandBuffer)                                                                          \
    X(vkCmdFillBuffer)                                                                             \
    X(vkCmdPipelineBarrier)                                                                        \
    X(vkQueueSubmit)

struct VkFuncs {
    void* loader{nullptr};
    PFN_vkGetInstanceProcAddr gipa{};
    PFN_vkGetDeviceProcAddr gdpa{};  // 可选：loader 直接导出；缺失时回退 gipa(instance,...)
    PFN_vkCmdCopyBuffer vkCmdCopyBuffer{};  // Blit 单独加载，保持 VK_DEVICE_FUNCS 稳定
#define X(name) PFN_##name name{};
    VK_INSTANCE_FUNCS(X)
    VK_DEVICE_FUNCS(X)
#undef X
};

/// 位型复制函数指针：规避 -Wcast-function-type / -Wpedantic 告警。
template <typename Fn, typename Raw>
[[nodiscard]] Fn as_fn(Raw raw) noexcept {
    static_assert(sizeof(Fn) == sizeof(Raw));
    Fn out{};
    if (raw != nullptr) {
        std::memcpy(&out, &raw, sizeof(out));
    }
    return out;
}

[[nodiscard]] bool open_loader(VkFuncs& f) noexcept {
#ifdef _WIN32
    f.loader = reinterpret_cast<void*>(LoadLibraryA("vulkan-1.dll"));
    if (f.loader == nullptr) {
        return false;
    }
    const auto raw = GetProcAddress(static_cast<HMODULE>(f.loader), "vkGetInstanceProcAddr");
    f.gipa = as_fn<PFN_vkGetInstanceProcAddr>(raw);
    const auto gdpa_raw = GetProcAddress(static_cast<HMODULE>(f.loader), "vkGetDeviceProcAddr");
    f.gdpa = as_fn<PFN_vkGetDeviceProcAddr>(gdpa_raw);
#else
    f.loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (f.loader == nullptr) {
        return false;
    }
    void* raw = dlsym(f.loader, "vkGetInstanceProcAddr");
    f.gipa = as_fn<PFN_vkGetInstanceProcAddr>(raw);
    void* gdpa_raw = dlsym(f.loader, "vkGetDeviceProcAddr");
    f.gdpa = as_fn<PFN_vkGetDeviceProcAddr>(gdpa_raw);
#endif
    return f.gipa != nullptr;
}

void close_loader(VkFuncs& f) noexcept {
    if (f.loader == nullptr) {
        return;
    }
#ifdef _WIN32
    (void)FreeLibrary(static_cast<HMODULE>(f.loader));
#else
    (void)dlclose(f.loader);
#endif
    f.loader = nullptr;
}

/// 零初始化整个 Vulkan 结构体（避免 -Wmissing-field-initializers 且保证 pNext 为 null）。
template <typename T>
[[nodiscard]] T vk_struct(VkStructureType type) noexcept {
    T value{};
    value.sType = type;
    return value;
}

}  // namespace

struct VulkanBackend::Impl {
    gpu::Memory& memory;
    VkFuncs f{};
    VkInstance instance{VK_NULL_HANDLE};
    VkPhysicalDevice physical{VK_NULL_HANDLE};
    VkDevice device{VK_NULL_HANDLE};
    VkQueue queue{VK_NULL_HANDLE};
    u32 queue_family{0};
    VkCommandPool pool{VK_NULL_HANDLE};
    VkCommandBuffer cmd{VK_NULL_HANDLE};
    VkFence fence{VK_NULL_HANDLE};
    VkBuffer buffer{VK_NULL_HANDLE};            // GPU 写 / CPU 读回
    VkDeviceMemory buffer_memory{VK_NULL_HANDLE};
    VkBuffer staging{VK_NULL_HANDLE};           // CPU 写采样结果 / GPU 读
    VkDeviceMemory staging_memory{VK_NULL_HANDLE};
    VkDeviceSize buffer_size{0};
    VkPhysicalDeviceMemoryProperties mem_props{};
    bool initialized{false};
    u64 submits{0};
    u64 clears{0};
    u64 blits{0};
    u64 draws{0};
    u64 presents{0};

    explicit Impl(gpu::Memory& mem) noexcept : memory(mem) {}

    [[nodiscard]] Status fail(std::string_view what, StatusCode code = StatusCode::Unsupported) noexcept {
        return std::unexpected(make_error(code, what));
    }

    [[nodiscard]] u32 find_memory_type(u32 bits, VkMemoryPropertyFlags flags) const noexcept {
        for (u32 i = 0; i < mem_props.memoryTypeCount; ++i) {
            if ((bits & (1u << i)) != 0 &&
                (mem_props.memoryTypes[i].propertyFlags & flags) == flags) {
                return i;
            }
        }
        return std::numeric_limits<u32>::max();
    }

    void destroy_buffer() noexcept {
        if (buffer != VK_NULL_HANDLE) {
            f.vkDestroyBuffer(device, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
        }
        if (buffer_memory != VK_NULL_HANDLE) {
            f.vkFreeMemory(device, buffer_memory, nullptr);
            buffer_memory = VK_NULL_HANDLE;
        }
        if (staging != VK_NULL_HANDLE) {
            f.vkDestroyBuffer(device, staging, nullptr);
            staging = VK_NULL_HANDLE;
        }
        if (staging_memory != VK_NULL_HANDLE) {
            f.vkFreeMemory(device, staging_memory, nullptr);
            staging_memory = VK_NULL_HANDLE;
        }
        buffer_size = 0;
    }

    [[nodiscard]] Status create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                       VkBuffer& out, VkDeviceMemory& out_memory) noexcept {
        auto info = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        info.size = size;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (f.vkCreateBuffer(device, &info, nullptr, &out) != VK_SUCCESS) {
            return fail("vulkan: vkCreateBuffer failed", StatusCode::Internal);
        }
        VkMemoryRequirements req{};
        f.vkGetBufferMemoryRequirements(device, out, &req);
        const u32 type = find_memory_type(
            req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type == std::numeric_limits<u32>::max()) {
            return fail("vulkan: no host-visible coherent memory type");
        }
        auto alloc = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = type;
        if (f.vkAllocateMemory(device, &alloc, nullptr, &out_memory) != VK_SUCCESS) {
            return fail("vulkan: vkAllocateMemory failed", StatusCode::Internal);
        }
        if (f.vkBindBufferMemory(device, out, out_memory, 0) != VK_SUCCESS) {
            return fail("vulkan: vkBindBufferMemory failed", StatusCode::Internal);
        }
        return {};
    }

    void cleanup() noexcept {
        // 半初始化防护：设备级入口可能未全部加载，任何一步都不得解引用空函数指针。
        if (device != VK_NULL_HANDLE) {
            if (f.vkDestroyBuffer != nullptr && f.vkFreeMemory != nullptr) {
                destroy_buffer();
            }
            if (fence != VK_NULL_HANDLE && f.vkDestroyFence != nullptr) {
                f.vkDestroyFence(device, fence, nullptr);
            }
            if (pool != VK_NULL_HANDLE && f.vkDestroyCommandPool != nullptr) {
                f.vkDestroyCommandPool(device, pool, nullptr);
            }
            if (f.vkDestroyDevice != nullptr) {
                f.vkDestroyDevice(device, nullptr);
            }
        }
        if (instance != VK_NULL_HANDLE && f.vkDestroyInstance != nullptr) {
            f.vkDestroyInstance(instance, nullptr);
        }
        instance = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE;
        close_loader(f);
        initialized = false;
    }

    [[nodiscard]] Status initialize() noexcept {
        if (initialized) {
            return {};
        }
        // P1-10 健康探测（在触碰 vkCreateDevice 之前）：用零依赖的 probe（与 CLI 同源）
        // 确认 loader 可加载、instance 可创建、至少枚举到一个物理设备；失败即返回
        // Unsupported（调用方据此降级软件后端），不进入半初始化状态。
        // 诚实边界：探测**防不住 vkCreateDevice 内部的驱动级崩溃**（如 2026-11-08
        // 本机的 0xC00000FD——进程级、无法用返回值表达）；那类故障只能靠进程隔离或
        // 看门狗，见 docs/remediation-plan.md §3 P1-10。代价：一次额外的 instance
        // 创建（本机实测 <100ms），换取 loader 缺失/枚举失败等常见故障的提前降级。
        if (auto probed = probe_vulkan_devices(); probed.has_value()) {
            if (!probed->loader_error.empty()) {
                return fail("vulkan: device probe failed (probe)");
            }
            if (probed->devices.empty()) {
                return fail("vulkan: no physical device (probe)");
            }
        } else {
            // W3：透传 probe 的原始错误码与消息（Error.message 是静态字面量，
            // probe 侧 make_error 的实参即字面量，可安全向上传递）；不再把
            // 宿主内存分配等真实原因笼统改写为 "crashed host allocation"。
            return std::unexpected(probed.error());
        }
        if (!open_loader(f)) {
            return fail("vulkan: loader unavailable");
        }
        // 全局命令：null instance 只保证 vkCreateInstance 等入口。
        f.vkCreateInstance = as_fn<PFN_vkCreateInstance>(
            f.gipa(VK_NULL_HANDLE, "vkCreateInstance"));
        if (f.vkCreateInstance == nullptr) {
            cleanup();
            return fail("vulkan: vkCreateInstance entry point missing");
        }

        auto app = vk_struct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        app.pApplicationName = "wrinkle26";
        app.apiVersion = VK_API_VERSION_1_0;
        auto ici = vk_struct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        ici.pApplicationInfo = &app;
        if (f.vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) {
            cleanup();
            return fail("vulkan: vkCreateInstance failed");
        }

        // 实例级命令：必须用有效 instance 查询（Vulkan 规范；与 Step 0 probe 同一事实）。
        f.vkDestroyInstance = as_fn<PFN_vkDestroyInstance>(
            f.gipa(instance, "vkDestroyInstance"));
        f.vkEnumeratePhysicalDevices = as_fn<PFN_vkEnumeratePhysicalDevices>(
            f.gipa(instance, "vkEnumeratePhysicalDevices"));
        f.vkGetPhysicalDeviceQueueFamilyProperties =
            as_fn<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
                f.gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
        f.vkGetPhysicalDeviceMemoryProperties =
            as_fn<PFN_vkGetPhysicalDeviceMemoryProperties>(
                f.gipa(instance, "vkGetPhysicalDeviceMemoryProperties"));
        f.vkCreateDevice = as_fn<PFN_vkCreateDevice>(
            f.gipa(instance, "vkCreateDevice"));
        if (f.vkDestroyInstance == nullptr || f.vkEnumeratePhysicalDevices == nullptr ||
            f.vkGetPhysicalDeviceQueueFamilyProperties == nullptr ||
            f.vkGetPhysicalDeviceMemoryProperties == nullptr ||
            f.vkCreateDevice == nullptr) {
            cleanup();
            return fail("vulkan: instance-level entry points missing");
        }

        u32 device_count = 0;
        if (f.vkEnumeratePhysicalDevices(instance, &device_count, nullptr) != VK_SUCCESS ||
            device_count == 0) {
            cleanup();
            return fail("vulkan: no physical device");
        }
        std::vector<VkPhysicalDevice> devices(device_count, VK_NULL_HANDLE);
        if (f.vkEnumeratePhysicalDevices(instance, &device_count, devices.data()) != VK_SUCCESS) {
            cleanup();
            return fail("vulkan: vkEnumeratePhysicalDevices failed");
        }

        bool found = false;
        for (const VkPhysicalDevice candidate : devices) {
            u32 family_count = 0;
            f.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, nullptr);
            std::vector<VkQueueFamilyProperties> families(family_count);
            if (family_count != 0) {
                f.vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, families.data());
            }
            for (u32 i = 0; i < family_count; ++i) {
                if ((families[i].queueFlags & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_GRAPHICS_BIT)) != 0 &&
                    families[i].queueCount > 0) {
                    physical = candidate;
                    queue_family = i;
                    found = true;
                    break;
                }
            }
            if (found) {
                break;
            }
        }
        if (!found) {
            cleanup();
            return fail("vulkan: no transfer-capable queue family");
        }
        f.vkGetPhysicalDeviceMemoryProperties(physical, &mem_props);

        float priority = 1.0f;
        auto queue_info = vk_struct<VkDeviceQueueCreateInfo>(
            VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        queue_info.queueFamilyIndex = queue_family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        auto device_info = vk_struct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        if (f.vkCreateDevice(physical, &device_info, nullptr, &device) != VK_SUCCESS) {
            cleanup();
            return fail("vulkan: vkCreateDevice failed");
        }

        // 设备级命令优先 vkGetDeviceProcAddr(device, ...)；若 loader 未导出该全局入口，
        // 回退 vkGetInstanceProcAddr(instance, ...)（规范允许按 instance 解析设备命令）。
        const auto resolve_device = [this](const char* name) noexcept -> PFN_vkVoidFunction {
            if (f.gdpa != nullptr) {
                if (auto proc = f.gdpa(device, name); proc != nullptr) {
                    return proc;
                }
            }
            return f.gipa(instance, name);
        };
#define X(name) f.name = as_fn<PFN_##name>(resolve_device(#name));
        VK_DEVICE_FUNCS(X)
#undef X
        f.vkCmdCopyBuffer = as_fn<PFN_vkCmdCopyBuffer>(resolve_device("vkCmdCopyBuffer"));
        // 全部设备级入口必须齐备，否则不进入半初始化状态。
        bool complete = true;
#define X(name) complete = complete && f.name != nullptr;
        VK_DEVICE_FUNCS(X)
#undef X
        complete = complete && f.vkCmdCopyBuffer != nullptr;
        if (!complete) {
            cleanup();
            return fail("vulkan: device entry points missing");
        }

        f.vkGetDeviceQueue(device, queue_family, 0, &queue);
        auto pool_info = vk_struct<VkCommandPoolCreateInfo>(
            VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = queue_family;
        if (f.vkCreateCommandPool(device, &pool_info, nullptr, &pool) != VK_SUCCESS) {
            cleanup();
            return fail("vulkan: vkCreateCommandPool failed");
        }
        auto alloc_info = vk_struct<VkCommandBufferAllocateInfo>(
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        alloc_info.commandPool = pool;
        alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc_info.commandBufferCount = 1;
        if (f.vkAllocateCommandBuffers(device, &alloc_info, &cmd) != VK_SUCCESS) {
            cleanup();
            return fail("vulkan: vkAllocateCommandBuffers failed");
        }
        auto fence_info = vk_struct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        if (f.vkCreateFence(device, &fence_info, nullptr, &fence) != VK_SUCCESS) {
            cleanup();
            return fail("vulkan: vkCreateFence failed");
        }
        initialized = true;
        return {};
    }

    /// 确保 dst（TRANSFER_DST）与 staging（TRANSFER_SRC）两个 HOST_VISIBLE buffer 可用。
    [[nodiscard]] Status ensure_buffers(VkDeviceSize size) noexcept {
        if (buffer != VK_NULL_HANDLE && staging != VK_NULL_HANDLE && buffer_size >= size) {
            return {};
        }
        destroy_buffer();
        if (auto status = create_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        buffer, buffer_memory);
            !status.has_value()) {
            destroy_buffer();
            return status;
        }
        if (auto status = create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                        staging, staging_memory);
            !status.has_value()) {
            destroy_buffer();
            return status;
        }
        buffer_size = size;
        return {};
    }

    [[nodiscard]] Status execute_clear(const rhi::Command& command) noexcept {
        const auto& dst = command.dst;
        if (dst.format != rhi::Format::Rgba8Unorm || dst.layout != rhi::Layout::Pitch) {
            return fail("vulkan: clear requires RGBA8 Pitch surface");
        }
        // 几何字段来自 RHI 命令（不可信输入）：所有乘法先做溢出防护，
        // 避免 u32/u64 回绕后绕过 check_range 造成越界分配或越界写显存。
        constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
        const u64 row_bytes = static_cast<u64>(dst.width) * 4u;
        if (dst.width == 0 || dst.height == 0 ||
            dst.pitch < row_bytes || row_bytes > kMaxU64 / dst.height ||
            static_cast<u64>(dst.pitch) > kMaxU64 / dst.height) {
            return fail("vulkan: bad clear geometry or size overflow",
                        StatusCode::InvalidArgument);
        }
        // 32 位宿主上 size_t 窄于 u64：行字节数还须能装进 span 长度。
        if constexpr (sizeof(std::size_t) < sizeof(u64)) {
            if (row_bytes > std::numeric_limits<std::size_t>::max()) {
                return fail("vulkan: row size exceeds host span", StatusCode::InvalidArgument);
            }
        }
        const u64 total_bytes = row_bytes * dst.height;
        const u64 span_bytes = static_cast<u64>(dst.pitch) * dst.height;
        if (auto check = memory.check_range(dst.addr, span_bytes); !check.has_value()) {
            return check;
        }
        // VkDeviceSize 与 u64 同宽；total_bytes 的乘法溢出已在上方拦截。
        if (auto status = ensure_buffers(static_cast<VkDeviceSize>(total_bytes));
            !status.has_value()) {
            return status;
        }

        // 深度清除（P1-6）：与软件后端同序——先 zeta 后颜色；zeta 校验/执行失败时
        // 颜色不清。注意这是**执行顺序一致而非原子事务**：若颜色阶段失败，zeta
        // 已写入，两后端处于相同的部分写入状态（审计 P2-5）。
        // Z32F 紧凑表面 GPU fill + 一次回写，与 fill32 同值。
        if (command.depth.addr != 0) {
            if (auto status = clear_depth_(command); !status.has_value()) {
                return status;
            }
        }

        // 整数路径：u32 直接填充，与软件后端 fill32 同值。
        if (auto status = fill_and_wait_(static_cast<VkDeviceSize>(total_bytes), command.color);
            !status.has_value()) {
            return status;
        }

        void* mapped = nullptr;
        if (f.vkMapMemory(device, buffer_memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) {
            return fail("vulkan: vkMapMemory failed", StatusCode::Internal);
        }
        const auto* src = static_cast<const std::byte*>(mapped);
        for (u32 y = 0; y < dst.height; ++y) {
            const u64 dst_addr = dst.addr + static_cast<u64>(y) * dst.pitch;
            if (auto status = memory.write(
                    dst_addr, ConstByteSpan{src + static_cast<u64>(y) * row_bytes,
                                           static_cast<std::size_t>(row_bytes)});
                !status.has_value()) {
                f.vkUnmapMemory(device, buffer_memory);
                return status;
            }
        }
        f.vkUnmapMemory(device, buffer_memory);
        ++clears;
        return {};
    }

    /// 录制并提交一次 vkCmdFillBuffer（整 buffer、给定 u32）并等待完成。
    /// Clear 的颜色与 zeta 路径共用（与 copy_and_writeback_ 统一 Blit/Draw 同理，
    /// 避免两份录制逻辑漂移）。
    [[nodiscard]] Status fill_and_wait_(VkDeviceSize total_bytes, u32 value) noexcept {
        if (f.vkResetCommandPool(device, pool, 0) != VK_SUCCESS) {
            return fail("vulkan: vkResetCommandPool failed", StatusCode::Internal);
        }
        auto begin = vk_struct<VkCommandBufferBeginInfo>(
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (f.vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) {
            return fail("vulkan: vkBeginCommandBuffer failed", StatusCode::Internal);
        }
        f.vkCmdFillBuffer(cmd, buffer, 0, total_bytes, value);
        auto barrier = vk_struct<VkBufferMemoryBarrier>(
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        barrier.buffer = buffer;
        barrier.offset = 0;
        barrier.size = VK_WHOLE_SIZE;
        f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                               0, 0, nullptr, 1, &barrier, 0, nullptr);
        if (f.vkEndCommandBuffer(cmd) != VK_SUCCESS) {
            return fail("vulkan: vkEndCommandBuffer failed", StatusCode::Internal);
        }
        if (f.vkResetFences(device, 1, &fence) != VK_SUCCESS) {
            return fail("vulkan: vkResetFences failed", StatusCode::Internal);
        }
        auto submit = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        if (f.vkQueueSubmit(queue, 1, &submit, fence) != VK_SUCCESS) {
            return fail("vulkan: vkQueueSubmit failed", StatusCode::Internal);
        }
        if (f.vkWaitForFences(device, 1, &fence, VK_TRUE, 1'000'000'000ULL) != VK_SUCCESS) {
            return fail("vulkan: fence wait failed", StatusCode::Timeout);
        }
        return {};
    }

    /// 深度清除（P1-6，M3.6 契约）：zeta 为 Z32F **紧凑**表面（无 pitch，
    /// depth_bytes = width*height*4）；GPU fill + 读回一次写回，与软件后端
    /// fill32 同值 → 双后端逐位一致。
    [[nodiscard]] Status clear_depth_(const rhi::Command& command) noexcept {
        const rhi::DepthDesc& depth = command.depth;
        if (depth.width == 0 || depth.height == 0) {
            return fail("vulkan: bad depth surface", StatusCode::InvalidArgument);
        }
        constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
        // 审计 P2-1：先证明 u32×u32×4 不会回绕（最大约 2^66），再用 depth_bytes
        // 做范围校验、分配或写回；禁止“先算后校验”。
        if (static_cast<u64>(depth.width) > kMaxU64 / 4u / depth.height) {
            return fail("vulkan: depth size overflow", StatusCode::InvalidArgument);
        }
        const u64 depth_bytes = static_cast<u64>(depth.width) * depth.height * 4u;
        // 32 位宿主 size_t 窄于 u64：span 长度须装得下；64 位上该判断恒假，
        // 用 if constexpr 消除冗余比较（审计 P2-1）。
        if constexpr (sizeof(std::size_t) < sizeof(u64)) {
            if (depth_bytes > std::numeric_limits<std::size_t>::max()) {
                return fail("vulkan: depth size exceeds host span",
                            StatusCode::InvalidArgument);
            }
        }
        if (auto check = memory.check_range(depth.addr, depth_bytes); !check.has_value()) {
            return check;
        }
        if (auto status = ensure_buffers(static_cast<VkDeviceSize>(depth_bytes));
            !status.has_value()) {
            return status;
        }
        if (auto status = fill_and_wait_(static_cast<VkDeviceSize>(depth_bytes),
                                         std::bit_cast<u32>(command.depth_clear));
            !status.has_value()) {
            return status;
        }
        void* mapped = nullptr;
        if (f.vkMapMemory(device, buffer_memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) {
            return fail("vulkan: depth map failed", StatusCode::Internal);
        }
        auto status = memory.write(
            depth.addr, ConstByteSpan{static_cast<const std::byte*>(mapped),
                                      static_cast<std::size_t>(depth_bytes)});
        f.vkUnmapMemory(device, buffer_memory);
        if (!status.has_value()) {
            return status;
        }
        return {};
    }

    [[nodiscard]] Status validate_blit_surface(const rhi::SurfaceDesc& surface) noexcept {
        if (surface.format != rhi::Format::Rgba8Unorm ||
            surface.layout != rhi::Layout::Pitch) {
            return fail("vulkan: blit requires RGBA8 Pitch surfaces");
        }
        constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
        const u64 row_bytes = static_cast<u64>(surface.width) * 4u;
        if (surface.width == 0 || surface.height == 0 ||
            static_cast<u64>(surface.pitch) < row_bytes ||
            static_cast<u64>(surface.pitch) > kMaxU64 / surface.height) {
            return fail("vulkan: bad blit surface geometry", StatusCode::InvalidArgument);
        }
        return memory.check_range(surface.addr,
                                  static_cast<u64>(surface.pitch) * surface.height);
    }

    /// Blit（Pitch→Pitch）：采样与软件后端 execute_blit_ 逐位同式（最近邻 + 32.32 step）。
    /// CPU 侧组装 staging，真实 GPU 执行 vkCmdCopyBuffer，再读回按 pitch 逐行写回显存。
    [[nodiscard]] Status execute_blit(const rhi::Command& command) noexcept {
        if (auto check = validate_blit_surface(command.src); !check.has_value()) {
            return check;
        }
        if (auto check = validate_blit_surface(command.dst); !check.has_value()) {
            return check;
        }
        const rhi::Rect& sr = command.src_rect;
        const rhi::Rect& dr = command.dst_rect;
        if (sr.w <= 0 || sr.h <= 0 || dr.w <= 0 || dr.h <= 0) {
            return fail("vulkan: empty blit rect", StatusCode::InvalidArgument);
        }
        if (sr.x < 0 || sr.y < 0 || dr.x < 0 || dr.y < 0) {
            return fail("vulkan: negative blit origin", StatusCode::OutOfRange);
        }
        const u32 udx = static_cast<u32>(dr.x);
        const u32 udy = static_cast<u32>(dr.y);
        const u32 dww = static_cast<u32>(dr.w);
        const u32 dhh = static_cast<u32>(dr.h);
        constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
        if (static_cast<u64>(udx) + dww > command.dst.width ||
            static_cast<u64>(udy) + dhh > command.dst.height) {
            return fail("vulkan: dst rect out of surface", StatusCode::OutOfRange);
        }
        if (command.step_x > kMaxU64 / dww || command.step_y > kMaxU64 / dhh) {
            return fail("vulkan: step overflow", StatusCode::OutOfRange);
        }
        const u64 row_bytes = static_cast<u64>(dww) * 4u;
        if (row_bytes > kMaxU64 / dhh ||
            row_bytes > std::numeric_limits<std::size_t>::max()) {
            return fail("vulkan: blit size overflow", StatusCode::InvalidArgument);
        }
        const u64 total_bytes = row_bytes * dhh;
        if (auto status = ensure_buffers(static_cast<VkDeviceSize>(total_bytes));
            !status.has_value()) {
            return status;
        }

        // ---- CPU 侧最近邻采样（纯函数，与软件后端同式）→ staging ----
        auto pixels = sample_blit_pixels(memory, command);
        if (!pixels.has_value()) {
            return std::unexpected(pixels.error());  // 采样失败不录命令、不写回显存
        }
        if (static_cast<u64>(pixels->size()) * 4u != total_bytes) {
            return fail("vulkan: staging size mismatch", StatusCode::Internal);
        }
        const u64 first_row_addr = command.dst.addr +
                                   static_cast<u64>(udy) * command.dst.pitch +
                                   static_cast<u64>(udx) * 4u;
        if (auto status = copy_and_writeback_(
                reinterpret_cast<const std::byte*>(pixels->data()), total_bytes, row_bytes, dhh,
                first_row_addr, command.dst.pitch);
            !status.has_value()) {
            return status;
        }
        ++blits;
        return {};
    }

    /// Blit / DrawTriangles 共用的 GPU 传输与读回路径（M-A3 统一，避免两份录制逻辑）。
    /// staging_data 为 rows 行 × row_bytes 字节的紧凑像素；dst_base 是首行写回地址，
    /// 每行按 dst_pitch 前进——间距字节不触碰（与 Clear/Blit 语义一致）。
    [[nodiscard]] Status copy_and_writeback_(const std::byte* staging_data, u64 total_bytes,
                                             u64 row_bytes, u32 rows, u64 dst_base,
                                             u64 dst_pitch) noexcept {
        if (auto status = ensure_buffers(static_cast<VkDeviceSize>(total_bytes));
            !status.has_value()) {
            return status;
        }
        void* mapped = nullptr;
        if (f.vkMapMemory(device, staging_memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) {
            return fail("vulkan: staging map failed", StatusCode::Internal);
        }
        std::memcpy(mapped, staging_data, static_cast<std::size_t>(total_bytes));
        f.vkUnmapMemory(device, staging_memory);

        // ---- GPU：staging → dst buffer ----
        if (f.vkResetCommandPool(device, pool, 0) != VK_SUCCESS) {
            return fail("vulkan: vkResetCommandPool failed", StatusCode::Internal);
        }
        auto begin = vk_struct<VkCommandBufferBeginInfo>(
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (f.vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) {
            return fail("vulkan: vkBeginCommandBuffer failed", StatusCode::Internal);
        }
        const VkBufferCopy copy{0, 0, static_cast<VkDeviceSize>(total_bytes)};
        f.vkCmdCopyBuffer(cmd, staging, buffer, 1, &copy);
        auto barrier = vk_struct<VkBufferMemoryBarrier>(
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        barrier.buffer = buffer;
        barrier.offset = 0;
        barrier.size = VK_WHOLE_SIZE;
        f.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                               0, 0, nullptr, 1, &barrier, 0, nullptr);
        if (f.vkEndCommandBuffer(cmd) != VK_SUCCESS) {
            return fail("vulkan: vkEndCommandBuffer failed", StatusCode::Internal);
        }
        auto submit_info = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &cmd;
        if (f.vkResetFences(device, 1, &fence) != VK_SUCCESS) {
            return fail("vulkan: vkResetFences failed", StatusCode::Internal);
        }
        if (f.vkQueueSubmit(queue, 1, &submit_info, fence) != VK_SUCCESS) {
            return fail("vulkan: copy submit failed", StatusCode::Internal);
        }
        if (f.vkWaitForFences(device, 1, &fence, VK_TRUE, 1'000'000'000ULL) != VK_SUCCESS) {
            return fail("vulkan: fence wait failed", StatusCode::Timeout);
        }

        // ---- 读回并逐行写回显存 ----
        void* result = nullptr;
        if (f.vkMapMemory(device, buffer_memory, 0, VK_WHOLE_SIZE, 0, &result) != VK_SUCCESS) {
            return fail("vulkan: result map failed", StatusCode::Internal);
        }
        const auto* src = static_cast<const std::byte*>(result);
        for (u32 row = 0; row < rows; ++row) {
            const u64 dst_addr = dst_base + static_cast<u64>(row) * dst_pitch;
            if (auto status = memory.write(
                    dst_addr, ConstByteSpan{src + static_cast<u64>(row) * row_bytes,
                                           static_cast<std::size_t>(row_bytes)});
                !status.has_value()) {
                f.vkUnmapMemory(device, buffer_memory);
                return status;
            }
        }
        f.vkUnmapMemory(device, buffer_memory);
        return {};
    }

    /// DrawTriangles（M-A3）：像素由共享纯函数（同一 SoftwareBackend）计算，
    /// GPU 执行 staging→dst 传输与读回写回；三命令全覆盖、双后端零语义分叉。
    [[nodiscard]] Status execute_draw(const rhi::Command& command) noexcept {
        auto pixels = render_draw_pixels(memory, command);
        if (!pixels.has_value()) {
            return std::unexpected(pixels.error());
        }
        const u64 row_bytes = static_cast<u64>(command.dst.width) * 4u;
        const u64 total_bytes = row_bytes * command.dst.height;
        if (static_cast<u64>(pixels->size()) != total_bytes) {
            return fail("vulkan: draw staging size mismatch", StatusCode::Internal);
        }
        if (auto status = copy_and_writeback_(pixels->data(), total_bytes, row_bytes,
                                              command.dst.height, command.dst.addr,
                                              command.dst.pitch);
            !status.has_value()) {
            return status;
        }
        ++draws;
        return {};
    }
};

VulkanBackend::VulkanBackend(gpu::Memory& memory) noexcept
    : impl_(std::make_unique<Impl>(memory)) {}

VulkanBackend::~VulkanBackend() noexcept {
    if (impl_) {
        impl_->cleanup();
    }
}

Status VulkanBackend::initialize() noexcept { return impl_->initialize(); }

Status VulkanBackend::submit(RenderPassView pass) noexcept {
    if (!impl_->initialized) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "vulkan: backend not initialized"));
    }
    if (pass.command_count != 0 && pass.commands == nullptr) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "vulkan: null command array"));
    }
    const auto* commands = static_cast<const rhi::Command*>(pass.commands);
    for (u32 i = 0; i < pass.command_count; ++i) {
        switch (commands[i].kind) {
        case rhi::Command::Kind::Clear:
            if (auto status = impl_->execute_clear(commands[i]); !status.has_value()) {
                return status;
            }
            break;
        case rhi::Command::Kind::Blit:
            if (auto status = impl_->execute_blit(commands[i]); !status.has_value()) {
                return status;
            }
            break;
        case rhi::Command::Kind::DrawTriangles:
            if (auto status = impl_->execute_draw(commands[i]); !status.has_value()) {
                return status;
            }
            break;
        default:
            return std::unexpected(make_error(
                StatusCode::Unsupported, "vulkan: unknown command kind"));
        }
    }
    ++impl_->submits;
    return {};
}

Status VulkanBackend::present(u64 frame_id) noexcept {
    (void)frame_id;
    ++impl_->presents;
    return {};
}

bool VulkanBackend::available() const noexcept { return impl_->initialized; }

u64 VulkanBackend::submit_count() const noexcept { return impl_->submits; }

u64 VulkanBackend::clear_count() const noexcept { return impl_->clears; }

u64 VulkanBackend::blit_count() const noexcept { return impl_->blits; }

u64 VulkanBackend::draw_count() const noexcept { return impl_->draws; }

u64 VulkanBackend::present_count() const noexcept { return impl_->presents; }

}  // namespace wrinkle::render
