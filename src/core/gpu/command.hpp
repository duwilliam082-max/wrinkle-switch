// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// GPU pushbuffer 命令字（32 位）编解码 —— M3 合成路径的"真实命令字位域格式"。
//
// 位域事实（重述自公开的 Tegra pushbuffer 格式；参考实现仅用于核对事实，未搬运代码）：
//   bits  0:12  method      —— 方法地址（引擎寄存器空间的字偏移）
//   bits 13:15  subchannel  —— 子通道 0..7
//   bits 16:28  count       —— 方法计数（Inline 模式下为立即数参数）
//   bits 29:31  mode        —— 提交模式
//
// 提交模式语义（与参考实现行为一致）：
//   Increasing(1)     后续 count 个数据字依次写入 method, method+1, ...
//   NonIncreasing(3)  后续 count 个数据字全部写入同一 method
//   IncreaseOnce(5)   首个数据字写入 method+0 后 method 自增一次，其余写同一 method
//   Inline(4)         count 位域本身即数据参数，单次写入，无后续数据字
//   IncreasingOld(0) / NonIncreasingOld(2) —— 传统模式，现代流不出现；
//                     参考实现按"跳过该命令字"处理，v0 保持同一行为（不报错）。
//
// 分发事实：method < 0x40 → puller（宿主级方法）；method ≥ 0x40 → 子通道绑定的引擎。
#pragma once

#include "core/interface/types.hpp"

namespace wrinkle::gpu {

enum class SubmissionMode : u32 {
    IncreasingOld = 0,
    Increasing = 1,
    NonIncreasingOld = 2,
    NonIncreasing = 3,
    Inline = 4,
    IncreaseOnce = 5,
};

/// method < kNonPullerMethods 时由 puller 处理；≥ 则路由到子通道绑定的引擎。
inline constexpr u32 kNonPullerMethods = 0x40;
inline constexpr u32 kMaxSubchannels = 8;

/// puller（宿主级）方法号事实。
namespace puller {

inline constexpr u32 kBindObject = 0x0;    // 参数 = 引擎类号；绑定命令字的 subchannel
inline constexpr u32 kNop = 0x2;
inline constexpr u32 kWaitForIdle = 0x1E;

}  // namespace puller

/// 引擎类号事实（写入 BindObject 的参数）。
namespace engine_class {

inline constexpr u32 kFermi2D = 0x902D;    // 2D 引擎（M3 v0 接入）
inline constexpr u32 kMaxwell3D = 0xB197;  // 3D 引擎（后续切片接入）
inline constexpr u32 kKeplerCompute = 0xB1C0;
inline constexpr u32 kKeplerInlineToMemory = 0xA140;
inline constexpr u32 kMaxwellDmaCopy = 0xB0B5;

}  // namespace engine_class

/// 32 位命令字。只提供位域抽取 / 编码，不持有解码状态——状态机在 Gpu 中。
struct CommandWord {
    CommandWord() = default;

    [[nodiscard]] static constexpr u32 method(u32 raw) noexcept { return raw & 0x1FFFu; }
    [[nodiscard]] static constexpr u32 subchannel(u32 raw) noexcept { return (raw >> 13) & 0x7u; }
    [[nodiscard]] static constexpr u32 count(u32 raw) noexcept { return (raw >> 16) & 0x1FFFu; }
    [[nodiscard]] static constexpr SubmissionMode mode(u32 raw) noexcept {
        return static_cast<SubmissionMode>(raw >> 29);
    }

    /// 编码一个命令字（fixture 生成与测试用）。
    [[nodiscard]] static constexpr u32 encode(SubmissionMode mode, u32 method, u32 subchannel,
                                              u32 count) noexcept {
        return (static_cast<u32>(mode) << 29) | ((count & 0x1FFFu) << 16) |
               ((subchannel & 0x7u) << 13) | (method & 0x1FFFu);
    }
};

}  // namespace wrinkle::gpu
