// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M2.5 · 记录/回放与 IPC Trace 工具链（V0）。
//
// 内核是确定性执行的（无外部时钟/中断，时间只来自虚拟调度器），因此"执行轨迹"
// 是程序输入的纯函数。M2.5 提供三件套：
//   1. 记录（Record）：内核在可观测事件点（SVC / IPC / 上下文切换 / 线程生命周期）
//      把事件发到 replay::IRecordReplaySink；TraceRecorder 写成规范文本文件。
//   2. 回放校验（Replay）：同一程序再跑一遍，TraceVerifier 逐条比对预期轨迹，
//      首处分叉即判定失败（快速失败，便于定位回归）。
//   3. 差分（Differ）：两份轨迹文件逐行比较，报首次分叉点，供人审读。
//
// 规范文本表示是记录 / 回放比较 / Differ 三者共用的唯一真理来源，
// 故三者天然一致，且轨迹文件本身即可用普通 diff 工具审读。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/interface/result.hpp"

namespace wrinkle {

enum class TraceEventKind : std::uint8_t {
    Svc,     // 系统调用入口：记录 SVC 号与 x0..x3 入参
    Ipc,     // 一次 SendSyncRequest：命令 + 入参 + 出参 + 结果码
    Switch,  // 上下文切换：from → to 线程下标
    Thread,  // 线程生命周期：创建 / 终止
    Gpu,     // M3：一次 GPU 方法调用（方法号 + 子通道 + 参数）
    Frame,   // M3：一帧结束（frame_id + 帧内容哈希）
    Process, // 地基线 G1.1：进程生命周期（创建；payload 在 thread 字段）
};

/// 一条可观测事件。所有字段在 emit 时由内核填充；规范文本由 trace_line 生成。
///
/// 当前用"扁平结构 + kind 标签"表示所有事件类型（kind 决定哪些字段有效）。
/// 若事件种类进一步扩张、字段差异变大，再考虑改为判别联合（std::variant / 手工 tag union），
/// 当前规模无需提前抽象。
struct TraceEvent {
    TraceEventKind kind{};
    // 时间域（P2-7）：tick 仅用于内核事件，语义为 IScheduler 虚拟时钟；
    // GPU/Frame 事件改填 gpu_seq（GPU 自身事件序号），两者不混用。
    std::uint64_t tick{0};
    std::size_t thread{0};   // 当前线程下标（Switch 另用 from/to 记录）

    // Svc
    std::uint16_t svc{0};
    std::uint64_t x[4]{};

    // Ipc
    std::uint64_t cmd{0};
    std::uint64_t in_args[4]{};
    std::uint64_t out_args[4]{};
    std::uint64_t result{0};

    // Switch
    std::size_t from{0};
    std::size_t to{0};

    // Thread
    std::uint32_t state{0};  // ThreadState 枚举值

    // Gpu / Frame（P2-7）：seq 取自 GPU 自身事件序号（无内核时钟耦合），
    // 原实现误写进 tick 造成同一字段跨时间域混用，v2 起分离。
    std::uint64_t gpu_seq{0};
    std::uint32_t gpu_method{0};
    std::uint32_t gpu_subchannel{0};
    std::uint32_t gpu_argument{0};

    // Frame（M3）：一帧结束观测。frame_hash 是帧目标显存的 FNV-1a 64 指纹。
    std::uint64_t frame_id{0};
    std::uint64_t frame_hash{0};
};

/// 记录/回放事件接收端：任何"把事件导出到某处"的实现（文件 / 内存 / 回放校验器）。
///
/// 命名区分：本接口与 core/interface/subsystems.hpp 的 `ITrace`（环形缓冲高频追踪）
/// 毫无关系——二者命名相近纯属巧合。这里是确定性回放"预期 vs 实际"的逐条比对通道，
/// 所有记录器/校验器都实现它。
namespace replay {
class IRecordReplaySink {
public:
    virtual ~IRecordReplaySink() = default;

    /// 每条可观测事件调用一次。返回非 ok 可中断内核运行（用于 replay 首处分叉即停）。
    [[nodiscard]] virtual Status emit(const TraceEvent& event) noexcept = 0;
};
}  // namespace replay

/// 轨迹格式版本头（P2-13：v1→v2 一次切换，不做双格式兼容）。
/// v2：Gpu/Frame 行的序号字段从 tick= 改为 seq=；tick 仅保留内核语义。
inline constexpr std::string_view kTraceFormatHeader{"# wrinkle-trace v2"};

/// 事件的规范文本表示（确定性；记录 / 回放比较 / Differ 共用）。
[[nodiscard]] std::string trace_line(const TraceEvent& event) noexcept;

/// 从轨迹文件加载事件行（跳过 `#` 注释与空行）。供 Verifier / Differ 复用。
[[nodiscard]] Result<std::vector<std::string>> load_trace_lines(const char* path) noexcept;

/// 把事件行（不含注释头）写入文件，前缀规范头注释。
[[nodiscard]] Status save_trace_lines(const char* path,
                                      const std::vector<std::string>& lines) noexcept;

/// 内存记录器：把所有事件按规范文本累积（测试断言用，无 I/O）。
class TraceStore final : public replay::IRecordReplaySink {
public:
    [[nodiscard]] Status emit(const TraceEvent& event) noexcept override;
    [[nodiscard]] const std::vector<std::string>& lines() const noexcept { return lines_; }
    void clear() noexcept { lines_.clear(); }

private:
    std::vector<std::string> lines_;
};

/// 文件记录器：写规范文本到文件（每行一条事件）。
///
/// 刷新语义：仅析构时 fclose 刷新；emit 期间不主动 fflush。
/// 因此进程若在运行中途崩溃，尾部尚未刷出的事件会丢失（回放校验以完整轨迹为前提）。
class TraceRecorder final : public replay::IRecordReplaySink {
public:
    explicit TraceRecorder(const char* path) noexcept;
    ~TraceRecorder() override;
    [[nodiscard]] Status emit(const TraceEvent& event) noexcept override;
    [[nodiscard]] bool is_open() const noexcept { return file_ != nullptr; }

private:
    std::FILE* file_{nullptr};
};

/// 回放校验器：持有预期事件行序列；每次 emit 与预期比较，不一致即标记失败。
class TraceVerifier final : public replay::IRecordReplaySink {
public:
    explicit TraceVerifier(std::vector<std::string> expected) noexcept;
    [[nodiscard]] Status emit(const TraceEvent& event) noexcept override;

    /// 全部命中且预期被完整消费：即"已发射事件全部命中 且 预期全部被消费"。
    /// 即便不再额外比对 checked()，实时回放也能凭此捕获截断（实际发射少于预期）。
    [[nodiscard]] bool matched() const noexcept {
        return matched_ && idx_ == expected_.size();
    }
    /// 实际比对过的事件条数（应等于预期条数，否则也算分叉）。
    [[nodiscard]] std::size_t checked() const noexcept { return checked_; }

private:
    std::vector<std::string> expected_;
    std::size_t idx_{0};
    bool matched_{true};
    std::size_t checked_{0};
};

/// Differ 结果：两序列是否一致，及首次分叉位置与两侧行。
struct TraceDiff {
    bool identical{true};
    std::size_t first_divergence{0};
    std::string left;
    std::string right;
};

[[nodiscard]] TraceDiff diff_traces(const std::vector<std::string>& a,
                                    const std::vector<std::string>& b) noexcept;

}  // namespace wrinkle
