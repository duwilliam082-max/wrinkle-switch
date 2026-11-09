// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Gpu —— GPU 前端 v0（M3 合成路径）：pushbuffer 命令处理器 + 帧生命周期。
//
// 职责（对齐 project-plan.md 架构表"GPU 前端"行）：
//   1. 以真实命令字位域格式解码 pushbuffer（见 command.hpp）；
//   2. puller（method < 0x40）路由：BindObject 绑定子通道 → 引擎类；
//   3. 引擎方法路由到子通道绑定的引擎（v0：Fermi2D），未知 puller 方法显式报错；
//   4. 帧生命周期 tick(frame_id)：[Clear(render target)] + 引擎累积的 RHI 命令
//      一次性提交给 IRenderBackend，随后对帧目标做 FNV-1a 哈希并发 Frame 轨迹事件。
//
// 观测：每次方法调用发一条 Gpu 轨迹事件（方法号 + 子通道 + 参数），
// 每帧结束发一条 Frame 事件（frame_id + 帧哈希）——直接复用 M2.5 的
// Record/Replay/Trace 工具链（replay::IRecordReplaySink），无 sink 时零热路径税。
//
// v0 主机侧绑定（诚实边界）：set_render_target / set_clear_color 模拟显示合成器
// 绑定帧缓冲；真实路径在 M4（VI/显示服务）接入后由 guest 侧驱动，届时替换。
#pragma once

#include <array>
#include <span>
#include <vector>

#include "core/gpu/command.hpp"
#include "core/gpu/fermi_2d.hpp"
#include "core/gpu/gpu_memory.hpp"
#include "core/gpu/maxwell_3d.hpp"
#include "core/interface/subsystems.hpp"
#include "core/kernel/trace.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::gpu {

class Gpu final : public IGpu {
public:
    explicit Gpu(Memory& memory) noexcept;

    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;

    // ---- IGpu ----
    Status bind_backend(IRenderBackend& backend) noexcept final;
    Status tick(u64 frame_id) noexcept final;
    Status submit_command_list(std::span<const u32> words) noexcept final;

    // ---- v0 主机侧绑定 ----
    /// 绑定帧目标（校验范围与 pitch 一致性）。tick 的 Clear 与帧哈希都作用于它。
    [[nodiscard]] Status set_render_target(const rhi::SurfaceDesc& desc) noexcept;
    /// 帧起始清屏色（RGBA8 打包 A<<24|B<<16|G<<8|R）。默认不透明黑。
    void set_clear_color(u32 rgba) noexcept { clear_color_ = rgba; }

    // ---- 观测（M2.5 同款接入）----
    void set_trace_sink(replay::IRecordReplaySink* sink) noexcept { trace_sink_ = sink; }

    [[nodiscard]] bool has_frame_hash() const noexcept { return has_frame_hash_; }
    [[nodiscard]] u64 last_frame_hash() const noexcept { return last_frame_hash_; }
    [[nodiscard]] u64 frame_count() const noexcept { return frame_count_; }
    [[nodiscard]] u64 method_call_count() const noexcept { return method_calls_; }
    [[nodiscard]] u32 bound_engine(u32 subchannel) const noexcept {
        return subchannels_[subchannel];
    }
    [[nodiscard]] const Fermi2D& fermi_2d() const noexcept { return fermi_2d_; }
    [[nodiscard]] const Maxwell3D& maxwell_3d() const noexcept { return maxwell_3d_; }

private:
    /// 单次方法调用：发轨迹事件 + 路由（puller 或引擎）。
    /// is_last_call：当前命令字的数据字已耗尽（Maxwell3D 宏在此时执行）。
    [[nodiscard]] Status call_method_(u32 method, u32 subchannel, u32 argument,
                                       bool is_last_call) noexcept;
    /// puller（宿主级）方法：BindObject / Nop / WaitForIdle；未知 → 报错。
    [[nodiscard]] Status puller_method_(u32 method, u32 subchannel, u32 argument) noexcept;
    /// 引擎方法：路由到子通道绑定的引擎；未绑定 → 报错。
    [[nodiscard]] Status engine_method_(u32 method, u32 subchannel, u32 argument,
                                         bool is_last_call) noexcept;
    /// 宏发射回放：宏 Send 的方法写入经正常路径分发（进轨迹 + 写寄存器）。
    /// 宏调用宏 → 显式报错（防递归失控）。
    [[nodiscard]] Status drain_macro_emissions_(u32 subchannel) noexcept;
    /// 发一条轨迹事件（无 sink 直接返回）。tick 取事件序号（确定性，无时钟耦合）。
    [[nodiscard]] Status emit_(TraceEvent& event) noexcept;

    Memory& memory_;
    IRenderBackend* backend_{nullptr};

    // 子通道 → 引擎类号（0 = 未绑定）
    std::array<u32, kMaxSubchannels> subchannels_{};

    // pushbuffer 解码状态（跨 submit_command_list 保留：真实命令流可分段提交）
    u32 method_{0};
    u32 subchannel_{0};
    u32 method_count_{0};
    bool non_incrementing_{false};
    bool increment_once_{false};

    Fermi2D fermi_2d_{};
    Maxwell3D maxwell_3d_{};

    // 帧命令缓冲（引擎翻译产物；tick 后清空）
    std::vector<rhi::Command> frame_commands_;
    std::vector<rhi::Command> pass_buffer_;  // tick 用复用缓冲，避免每帧分配

    rhi::SurfaceDesc render_target_{};
    bool has_render_target_{false};
    u32 clear_color_{0xFF00'0000u};  // 不透明黑（A<<24|B<<16|G<<8|R）

    replay::IRecordReplaySink* trace_sink_{nullptr};
    u64 event_seq_{0};        // 轨迹事件序号（G/Frame 共用，确定性）
    u64 frame_count_{0};
    u64 method_calls_{0};
    u64 last_frame_hash_{0};
    bool has_frame_hash_{false};
};

}  // namespace wrinkle::gpu
