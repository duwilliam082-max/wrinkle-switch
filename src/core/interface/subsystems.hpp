// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// CPU / GPU / 服务注册表 / Trace 的最小契约。
// M1 阶段它们只表达"接口面"，实现由后续里程碑填充；
// 这样做的目的只有一个：让依赖方向从第一天起就是单向的（实现依赖接口，而非相反）。
#pragma once

#include <string_view>

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle {

// ------------------------------------------------------------------ CPU
// CPU 后端 façade：core（内核、调度）只看到这一层，具体实现（解释器 / dynarmic / 自研 JIT）
// 在 plugin 侧完成。M2-B 切片二把 SVC 陷入所需的接缝方法上提到本接口，使内核与具体后端解耦，
// 从而 dynarmic 后端可平行替换解释器而不动内核。
// 接口层仅前向声明 Regs，不引入具体 cpu 类型（依赖方向：cpu → 接口，而非相反）。
struct Regs;

struct ICpuBackend {
    ICpuBackend() = default;
    ICpuBackend(const ICpuBackend&) = delete;
    ICpuBackend& operator=(const ICpuBackend&) = delete;
    virtual ~ICpuBackend() = default;

    /// 上一个 run_slice 的结束原因。内核据此区分"SVC 陷入"与"预算耗尽"，
    /// 避免 SVC 恰好落在片尾时被误当作预算耗尽而丢失陷入。
    enum class StopReason {
        Budget,  // 时间片指令数用完（或被 pause()）
        Svc,     // 执行了 SVC
        Halted,  // 执行了 HLT
    };

    /// 执行到给定虚拟时间片；返回实际消耗的 ticks。结束原因由 stop_reason() 区分。
    virtual Result<u64> run_slice(u64 max_ticks) noexcept = 0;

    virtual void invalidate_code_range(VAddr begin, VAddr end) noexcept = 0;
    virtual void pause() noexcept = 0;
    [[nodiscard]] virtual bool paused() const noexcept = 0;

    /// 解除暂停（M2-A 只用于测试与冒烟：SVC 陷入后由宿主决定是否继续）。
    virtual void resume() noexcept = 0;

    /// 上一个 run_slice 的结束原因（见 StopReason）。
    [[nodiscard]] virtual StopReason stop_reason() const noexcept = 0;

    /// 最近一次 SVC 的 imm16（SVC 号）。仅当 stop_reason() == Svc 时有意义。
    [[nodiscard]] virtual u64 svc_imm() const noexcept = 0;

    /// 当前寄存器上下文（线程切换的唯一事实源栖身地）。
    [[nodiscard]] virtual Regs& regs() noexcept = 0;
    [[nodiscard]] virtual const Regs& regs() const noexcept = 0;

    [[nodiscard]] virtual bool halted() const noexcept = 0;
    [[nodiscard]] virtual std::string_view last_error() const noexcept = 0;
};

// ------------------------------------------------------------------ GPU / RHI
/// 渲染 pass 视图：刻意做成 POD，便于序列化进 Trace 与 RPC。
struct RenderPassView {
    u32 command_offset{0};
    u32 command_count{0};
    u64 frame_id{0};
    const void* commands{nullptr};
};

struct IRenderBackend {
    IRenderBackend() = default;
    IRenderBackend(const IRenderBackend&) = delete;
    IRenderBackend& operator=(const IRenderBackend&) = delete;
    virtual ~IRenderBackend() = default;

    virtual Status submit(RenderPassView pass) noexcept = 0;
    virtual Status present(u64 frame_id) noexcept = 0;
    [[nodiscard]] virtual std::string_view backend_name() const noexcept = 0;
};

/// GPU 前端只看得到这组命令；它不知道后端是 Vulkan 还是别的。
struct IGpu {
    IGpu() = default;
    IGpu(const IGpu&) = delete;
    IGpu& operator=(const IGpu&) = delete;
    virtual ~IGpu() = default;

    virtual Status bind_backend(IRenderBackend& backend) noexcept = 0;
    virtual Status tick(u64 frame_id) noexcept = 0;

    /// M3：提交一段 pushbuffer 命令字流（32 位字；位域格式见 core/gpu/command.hpp）。
    /// 解码状态跨调用保留——真实命令流允许分段提交。
    virtual Status submit_command_list(std::span<const u32> words) noexcept = 0;
};

// ------------------------------------------------------------------ HLE 服务注册表
/// 服务应以数据表（YAML/CSV → 生成代码）注册，禁止在 core 里散落 if-else。
struct IServiceRegistry {
    IServiceRegistry() = default;
    IServiceRegistry(const IServiceRegistry&) = delete;
    IServiceRegistry& operator=(const IServiceRegistry&) = delete;
    virtual ~IServiceRegistry() = default;

    virtual Status register_service(std::string_view name, u64 command_table_id) noexcept = 0;
    [[nodiscard]] virtual bool has_service(std::string_view name) const noexcept = 0;
};

// ------------------------------------------------------------------ Trace
// 注：此处的 ITrace 是"环形缓冲高频追踪"子系统接口，与 M2.5 的 Record/Replay 无关。
//     确定性回放的接收端是 core/kernel/trace.hpp 的 `wrinkle::replay::IRecordReplaySink`，
//     二者命名相近纯属巧合，请勿混淆。
enum class TraceLevel : u8 {
    Off = 0,
    Critical,
    Summary,
    Verbose,
};

struct ITrace {
    ITrace() = default;
    ITrace(const ITrace&) = delete;
    ITrace& operator=(const ITrace&) = delete;
    virtual ~ITrace() = default;

    /// ring-buffer 写入，必须是无锁且恒开销；高频 IPC 靠采样而非逐条记录。
    virtual void emit(TraceLevel level, std::string_view channel, ConstByteSpan payload) noexcept = 0;
    virtual void set_level(TraceLevel level) noexcept = 0;
};

}  // namespace wrinkle
