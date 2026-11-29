// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "core/gpu/gpu.hpp"

namespace wrinkle::gpu {

Gpu::Gpu(Memory& memory) noexcept : memory_{memory} {}

Status Gpu::bind_backend(IRenderBackend& backend) noexcept {
    // W1 能力协商（绑定期）：帧目标恒为 Pitch（set_render_target 强制），后端连
    // Pitch 都不支持时立即拒绝，避免后续每帧执行到一半才 Unsupported。
    if (!backend.supports(rhi::Layout::Pitch)) {
        return std::unexpected(make_error(StatusCode::Unsupported,
                                          "gpu: backend lacks Pitch layout capability"));
    }
    backend_ = &backend;
    return {};
}

Status Gpu::set_render_target(const rhi::SurfaceDesc& desc) noexcept {
    if (desc.format != rhi::Format::Rgba8Unorm) {
        return std::unexpected(make_error(StatusCode::Unsupported, "gpu: render target must be RGBA8"));
    }
    // 帧哈希按"pitch × height 线性行"口径计算——帧目标必须为 Pitch 布局。
    if (desc.layout != rhi::Layout::Pitch) {
        return std::unexpected(
            make_error(StatusCode::Unsupported, "gpu: render target must be Pitch layout"));
    }
    // P2-4：width 为 guest 可控 u32；u32 乘法在 width=0x40000000 时回绕为 0 会
    // 绕过校验。先升 u64 再比较（pitch 本身是 u32，比较结果无窄化）。
    const u64 row_bytes = static_cast<u64>(desc.width) * 4u;
    if (desc.width == 0 || desc.height == 0 || desc.pitch < row_bytes) {
        return std::unexpected(make_error(StatusCode::InvalidArgument, "gpu: bad render target geometry"));
    }
    const u64 bytes = static_cast<u64>(desc.pitch) * static_cast<u64>(desc.height);
    if (auto check = memory_.check_range(desc.addr, bytes); !check.has_value()) {
        return check;
    }
    render_target_ = desc;
    has_render_target_ = true;
    return {};
}

Status Gpu::emit_(TraceEvent& event) noexcept {
    ++event_seq_;
    // P2-7：GPU/Frame 事件使用独立序号字段；tick 只保留内核虚拟时钟语义。
    event.gpu_seq = event_seq_;
    if (trace_sink_ == nullptr) {
        return {};
    }
    return trace_sink_->emit(event);
}

Status Gpu::call_method_(u32 method, u32 subchannel, u32 argument, bool is_last_call) noexcept {
    // 先发观测事件（与内核 SVC 的"入口观测"同款顺序），再执行。
    TraceEvent event{};
    event.kind = TraceEventKind::Gpu;
    event.gpu_method = method;
    event.gpu_subchannel = subchannel;
    event.gpu_argument = argument;
    if (auto status = emit_(event); !status.has_value()) {
        return status;
    }
    ++method_calls_;

    if (method < kNonPullerMethods) {
        return puller_method_(method, subchannel, argument);
    }
    return engine_method_(method, subchannel, argument, is_last_call);
}

Status Gpu::puller_method_(u32 method, u32 subchannel, u32 argument) noexcept {
    switch (method) {
    case puller::kBindObject:
        if (subchannel >= kMaxSubchannels) {
            return std::unexpected(make_error(StatusCode::OutOfRange, "gpu: subchannel out of range"));
        }
        subchannels_[subchannel] = argument;
        return {};
    case puller::kNop:
    case puller::kWaitForIdle:
        return {};
    default:
        return std::unexpected(make_error(StatusCode::OutOfRange, "gpu: unknown puller method"));
    }
}

Status Gpu::engine_method_(u32 method, u32 subchannel, u32 argument, bool is_last_call) noexcept {
    if (subchannel >= kMaxSubchannels) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "gpu: subchannel out of range"));
    }
    switch (subchannels_[subchannel]) {
    case engine_class::kFermi2D: {
        auto result = fermi_2d_.call_method(method, argument);
        if (!result.has_value()) {
            return std::unexpected(result.error());
        }
        if (result->has_value()) {
            frame_commands_.push_back(**result);
        }
        return {};
    }
    case engine_class::kMaxwell3D: {
        auto result = maxwell_3d_.call_method(method, argument, is_last_call);
        if (!result.has_value()) {
            return std::unexpected(result.error());
        }
        if (result->has_value()) {
            frame_commands_.push_back(**result);
        }
        return drain_macro_emissions_(subchannel);
    }
    case 0:
        return std::unexpected(make_error(StatusCode::Unsupported, "gpu: subchannel not bound"));
    default:
        return std::unexpected(make_error(StatusCode::Unsupported, "gpu: engine class not implemented"));
    }
}

Status Gpu::drain_macro_emissions_(u32 subchannel) noexcept {
    // take 语义：取走队列再逐条回放——回放期间的重入 drain 只会看到空队列，
    // 递归深度因此有界（宏调用宏另由垫方法号检查显式拒绝）。
    const std::vector<std::pair<u32, u32>> emissions = maxwell_3d_.take_emitted_methods();
    for (const auto& [emitted_method, value] : emissions) {
        if (emitted_method >= maxwell::kMacroRegistersStart) {
            return std::unexpected(
                make_error(StatusCode::Unsupported, "gpu: macro cannot invoke a macro"));
        }
        if (auto status = call_method_(emitted_method, subchannel, value, true);
            !status.has_value()) {
            return status;
        }
    }
    return {};
}

Status Gpu::submit_command_list(std::span<const u32> words) noexcept {
    std::size_t index = 0;
    while (index < words.size()) {
        if (method_count_ > 0) {
            // 数据字：写入当前活动方法。命令字数据耗尽即 is_last_call
            // （Maxwell3D 宏参数齐备的执行时机，与真实机制一致）。
            const bool is_last_call = method_count_ == 1;
            const u32 argument = words[index++];
            if (auto status = call_method_(method_, subchannel_, argument, is_last_call);
                !status.has_value()) {
                return status;
            }
            if (!non_incrementing_) {
                ++method_;
                if (increment_once_) {
                    non_incrementing_ = true;
                }
            }
            --method_count_;
            continue;
        }

        // 新命令字。
        const u32 raw = words[index++];
        switch (CommandWord::mode(raw)) {
        case SubmissionMode::Increasing:
            method_ = CommandWord::method(raw);
            subchannel_ = CommandWord::subchannel(raw);
            method_count_ = CommandWord::count(raw);
            non_incrementing_ = false;
            increment_once_ = false;
            break;
        case SubmissionMode::NonIncreasing:
            method_ = CommandWord::method(raw);
            subchannel_ = CommandWord::subchannel(raw);
            method_count_ = CommandWord::count(raw);
            non_incrementing_ = true;
            increment_once_ = false;
            break;
        case SubmissionMode::IncreaseOnce:
            method_ = CommandWord::method(raw);
            subchannel_ = CommandWord::subchannel(raw);
            method_count_ = CommandWord::count(raw);
            non_incrementing_ = false;
            increment_once_ = true;
            break;
        case SubmissionMode::Inline: {
            // count 位域即数据参数，单次写入（is_last_call 恒真）。
            method_ = CommandWord::method(raw);
            subchannel_ = CommandWord::subchannel(raw);
            const u32 argument = CommandWord::count(raw);
            if (auto status = call_method_(method_, subchannel_, argument, true);
                !status.has_value()) {
                return status;
            }
            non_incrementing_ = true;
            increment_once_ = false;
            break;
        }
        case SubmissionMode::IncreasingOld:
        case SubmissionMode::NonIncreasingOld:
            // 传统模式：现代流不出现；与参考实现一致地跳过该命令字。
            break;
        default:
            // 未定义的提交模式（6 / 7）：绝不静默吞掉，与项目断言式策略一致。
            return std::unexpected(
                make_error(StatusCode::Unsupported, "gpu: unsupported submission mode"));
        }
    }
    return {};
}

Status Gpu::tick(u64 frame_id) noexcept {
    if (backend_ == nullptr) {
        // 帧无法开始：丢弃已累积命令，避免残留到后续帧被重复提交 / 无限累积。
        frame_commands_.clear();
        return std::unexpected(make_error(StatusCode::Internal, "gpu: no render backend bound"));
    }

    // 组帧：[Clear(帧目标，含 zeta 深度清除)] + 引擎累积的 RHI 命令。
    pass_buffer_.clear();
    if (has_render_target_) {
        rhi::Command clear{};
        clear.kind = rhi::Command::Kind::Clear;
        clear.color = clear_color_;
        clear.dst = render_target_;
        if (maxwell_3d_.zeta_enabled()) {
            clear.depth = maxwell_3d_.zeta_surface();
            clear.depth_clear = maxwell_3d_.clear_depth_value();
        }
        pass_buffer_.push_back(clear);
    }
    for (const rhi::Command& command : frame_commands_) {
        pass_buffer_.push_back(command);
    }
    // 命令已转入本帧 pass：无论本帧后续成功或失败都不再残留，
    // 否则失败路径会让同一批命令在下一帧被重复提交（重复 blit）。
    frame_commands_.clear();

    RenderPassView pass{};
    pass.command_offset = 0;
    pass.command_count = static_cast<u32>(pass_buffer_.size());
    pass.frame_id = frame_id;
    pass.commands = pass_buffer_.empty() ? nullptr : pass_buffer_.data();

    // W1 能力协商（提交前）：所有命令的 src/dst Layout 必须由后端支持，
    // 否则在调用 submit 之前早失败——同一命令流在两后端"一个画、一个拒绝"
    // 的边界泄漏由此闭合（后端自身的 Layout 拒绝保留为第二道防线）。
    const auto* commands = static_cast<const rhi::Command*>(pass.commands);
    for (u32 i = 0; i < pass.command_count; ++i) {
        if (!backend_->supports(commands[i].dst.layout)) {
            return std::unexpected(make_error(
                StatusCode::Unsupported, "gpu: backend does not support target layout"));
        }
        if (commands[i].kind == rhi::Command::Kind::Blit &&
            !backend_->supports(commands[i].src.layout)) {
            return std::unexpected(make_error(
                StatusCode::Unsupported, "gpu: backend does not support blit source layout"));
        }
    }

    if (auto status = backend_->submit(pass); !status.has_value()) {
        return status;
    }

    // 帧哈希 + Frame 轨迹事件：确定性输出的"指纹"直接进 Record/Replay。
    if (has_render_target_) {
        const u64 bytes = static_cast<u64>(render_target_.pitch) *
                          static_cast<u64>(render_target_.height);
        auto digest = memory_.hash(render_target_.addr, bytes);
        if (!digest.has_value()) {
            return std::unexpected(digest.error());
        }
        last_frame_hash_ = *digest;
        has_frame_hash_ = true;

        TraceEvent event{};
        event.kind = TraceEventKind::Frame;
        event.frame_id = frame_id;
        event.frame_hash = last_frame_hash_;
        if (auto status = emit_(event); !status.has_value()) {
            return status;
        }
    }

    if (auto status = backend_->present(frame_id); !status.has_value()) {
        return status;
    }

    ++frame_count_;
    return {};
}

}  // namespace wrinkle::gpu
