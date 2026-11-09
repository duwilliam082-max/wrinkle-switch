// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// NRO 装载执行闭环（地基线 G1.4）。
//
// 职责链：parse_nro（G1.3）→ 区域登记（G1.2 的权限记录）→ IMemory::map（底层映射）
// → create_thread_in_process（G1.1 的进程域）→ 调用方 run() 真实执行。
//
// 生命周期硬约束（扎实地基的关键）：PageTableMemory::map 保存宿主指针且**不复制**，
// 因此镜像缓冲必须在整个执行期存活；NroProgram 以 unique_ptr<vector> 持有它——
// 移动只转移 vector 对象的所有权，缓冲区地址不变，映射指针不会悬垂。
// 析构/失败回滚：按登记逆序 unmap_region + IMemory::unmap（事务性）。
// 调用方必须保证 Kernel / IMemory 的生命周期长于 NroProgram。
//
// v0 契约（文档化）：
//   * 区域划分：文件镜像页 = Code 区（默认 R+X），bss 页 = Normal 区（默认 R+W）；
//     装载期断言代码段非空且 Code 区带 X 权限（否则 PermissionDenied）；
//   * 底层映射一次覆盖整个镜像，flags 全开（Read|Write|Execute）——运行期权限
//     强制属 G1.2 已标注的后续切片（需热路径评审），本层的权限是记录 + 装载期守卫；
//   * 进程入口 = load_base（NRO 镜像偏移 0x00 处的第一条指令，合成 fixture 为 B 跳转）；
//   * 单进程单模块：同一 process 重复装载会因区域重叠被显式拒绝。
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "core/interface/imemory.hpp"
#include "core/interface/result.hpp"
#include "core/kernel/kernel.hpp"
#include "core/kernel/kregion.hpp"
#include "core/loader/nro.hpp"

namespace wrinkle::loader {

/// 装载配置（默认值即 v0 契约）。
struct NroLoadConfig {
    u32 priority{0x40};
    u32 code_perms{region::kPermRead | region::kPermExecute};
    u32 data_perms{region::kPermRead | region::kPermWrite};
};

/// 已装载程序（RAII 持有镜像与映射）。move-only；析构自动卸载。
class NroProgram final {
public:
    NroProgram() noexcept = default;
    ~NroProgram() noexcept;

    NroProgram(const NroProgram&) = delete;
    NroProgram& operator=(const NroProgram&) = delete;
    NroProgram(NroProgram&& other) noexcept;
    NroProgram& operator=(NroProgram&& other) noexcept;

    [[nodiscard]] bool loaded() const noexcept { return active_; }
    [[nodiscard]] const NroInfo& info() const noexcept { return info_; }
    [[nodiscard]] u32 process() const noexcept { return process_; }
    [[nodiscard]] u32 thread_handle() const noexcept { return thread_handle_; }
    [[nodiscard]] VAddr base() const noexcept { return base_; }
    [[nodiscard]] u64 image_size() const noexcept { return size_; }
    [[nodiscard]] const std::vector<std::byte>& image() const noexcept {
        static const std::vector<std::byte> kEmpty{};
        return image_ != nullptr ? *image_ : kEmpty;
    }

    /// 显式卸载（幂等；通常与析构二选一）。
    void unload() noexcept;

private:
    friend Result<NroProgram> load_nro(Kernel& kernel, IMemory& memory,
                                       std::span<const std::byte> bytes, VAddr load_base,
                                       u32 process, const NroLoadConfig& config) noexcept;

    Kernel* kernel_{nullptr};
    IMemory* memory_{nullptr};
    std::unique_ptr<std::vector<std::byte>> image_{};
    std::vector<VAddr> regions_{};  // 已登记区域 base（逆序卸载）
    VAddr base_{0};
    u64 size_{0};
    u32 process_{0};
    u32 thread_handle_{0};
    NroInfo info_{};
    bool mapped_{false};
    bool active_{false};
};

/// 装载 NRO 到指定进程：解析 + 区域登记 + 底层映射 + 建入口线程。
/// 任何一步失败 → 完整回滚（区域记录与映射均恢复），不留半装载状态。
[[nodiscard]] Result<NroProgram> load_nro(Kernel& kernel, IMemory& memory,
                                          std::span<const std::byte> bytes, VAddr load_base,
                                          u32 process,
                                          const NroLoadConfig& config = {}) noexcept;

}  // namespace wrinkle::loader
