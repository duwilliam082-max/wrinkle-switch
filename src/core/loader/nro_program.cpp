// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/loader/nro_program.hpp"

#include <utility>

namespace wrinkle::loader {

NroProgram::~NroProgram() noexcept {
    unload();
}

NroProgram::NroProgram(NroProgram&& other) noexcept
    : kernel_(other.kernel_), memory_(other.memory_), image_(std::move(other.image_)),
      regions_(std::move(other.regions_)), base_(other.base_), size_(other.size_),
      process_(other.process_), thread_handle_(other.thread_handle_), info_(other.info_),
      mapped_(other.mapped_), active_(other.active_) {
    other.active_ = false;  // 源对象不再持有资源（避免双重卸载）
    other.mapped_ = false;
    other.regions_.clear();
    other.kernel_ = nullptr;
    other.memory_ = nullptr;
}

NroProgram& NroProgram::operator=(NroProgram&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    unload();
    kernel_ = other.kernel_;
    memory_ = other.memory_;
    image_ = std::move(other.image_);
    regions_ = std::move(other.regions_);
    base_ = other.base_;
    size_ = other.size_;
    process_ = other.process_;
    thread_handle_ = other.thread_handle_;
    info_ = other.info_;
    mapped_ = other.mapped_;
    active_ = other.active_;
    other.active_ = false;
    other.mapped_ = false;
    other.regions_.clear();
    other.kernel_ = nullptr;
    other.memory_ = nullptr;
    return *this;
}

void NroProgram::unload() noexcept {
    if (!active_) {
        return;
    }
    // 逆序卸载：先撤区域记录，再撤底层映射（不依赖 Kernel/Memory 之外状态）。
    for (auto it = regions_.rbegin(); it != regions_.rend(); ++it) {
        if (kernel_ != nullptr) {
            (void)kernel_->unmap_region(process_, *it);
        }
    }
    regions_.clear();
    if (mapped_ && memory_ != nullptr) {
        (void)memory_->unmap(base_, static_cast<std::size_t>(size_));
        mapped_ = false;
    }
    active_ = false;
}

Result<NroProgram> load_nro(Kernel& kernel, IMemory& memory, std::span<const std::byte> bytes,
                            VAddr load_base, u32 process, const NroLoadConfig& config) noexcept {
    // ---- 前置断言 ----
    if (process >= kernel.process_count()) {
        return std::unexpected(
            make_error(StatusCode::OutOfRange, "nro_load: bad process index"));
    }
    if ((load_base % kNroPageBytes) != 0) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro_load: base not page-aligned"));
    }
    if ((config.code_perms & region::kPermExecute) == 0) {
        return std::unexpected(make_error(
            StatusCode::PermissionDenied, "nro_load: code region lacks execute permission"));
    }

    auto parsed = parse_nro(bytes, load_base);
    if (!parsed.has_value()) {
        return std::unexpected(parsed.error());
    }
    if (parsed->info.segments[0].size == 0) {
        return std::unexpected(
            make_error(StatusCode::InvalidArgument, "nro_load: empty text segment"));
    }

    const u64 file_image = align_up_nro(parsed->info.file_size);
    const u64 bss_image = align_up_nro(parsed->info.bss_size);
    if (parsed->image.size() != file_image + bss_image) {
        return std::unexpected(make_error(StatusCode::Internal, "nro_load: image size mismatch"));
    }

    NroProgram program{};
    program.kernel_ = &kernel;
    program.memory_ = &memory;
    program.base_ = load_base;
    program.size_ = parsed->image.size();
    program.process_ = process;
    program.info_ = parsed->info;
    // 关键：先把镜像搬进最终宿主缓冲，再取其 data() 建映射——绝不悬垂。
    program.image_ = std::make_unique<std::vector<std::byte>>(std::move(parsed->image));

    // ---- 区域登记（G1.2 记录层）----
    auto status = kernel.map_region(process, load_base, file_image, region::kStateCode,
                                    config.code_perms);
    if (!status.has_value()) {
        return std::unexpected(status.error());
    }
    program.regions_.push_back(load_base);
    if (bss_image != 0) {
        status = kernel.map_region(process, load_base + file_image, bss_image,
                                   region::kStateNormal, config.data_perms);
        if (!status.has_value()) {
            program.active_ = true;
            program.unload();
            return std::unexpected(status.error());
        }
        program.regions_.push_back(load_base + file_image);
    }

    // ---- 底层映射（一次覆盖整个镜像；flags 全开——运行期强制属后续切片）----
    constexpr MemFlags kFlags = MemFlags::Read | MemFlags::Write | MemFlags::Execute;
    auto mapped = memory.map(load_base, program.image_->data(), program.image_->size(), kFlags,
                             MemoryType::Code);
    if (!mapped.has_value()) {
        program.active_ = true;
        program.unload();
        return std::unexpected(mapped.error());
    }
    program.mapped_ = true;

    // ---- 进程内建入口线程（G1.1 进程域）----
    auto thread = kernel.create_thread_in_process(process, program.info_.entry, config.priority);
    if (!thread.has_value()) {
        program.active_ = true;
        program.unload();
        return std::unexpected(thread.error());
    }
    program.thread_handle_ = *thread;
    program.active_ = true;
    return program;
}

}  // namespace wrinkle::loader
