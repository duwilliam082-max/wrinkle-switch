// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// MME（Maxwell Macro Engine）解释器 v0 —— 宏机制的地基（M3.2 切片）。
//
// 指令集事实（重述自公开的 Maxwell MME 编码与行为；参考实现仅用于核对语义，未搬运代码）：
//   1. 指令是 32 位；宏程序 = u32 字数组，pc 为字节偏移（每指令 +4）；
//   2. 位域：operation bits 0:2；result_operation bits 4:6；branch_condition bit 4；
//      branch_annul bit 5（置位则分支无延迟槽）；is_exit bit 7；dst bits 8:10；
//      src_a bits 11:13；src_b bits 14:16；s18 立即数 bits 14:31（与 src_b/alu_op 交叠）；
//      alu_operation bits 17:21；位域指令的 bf_src_bit 17:21 / bf_size 22:26 / bf_dst_bit 27:31；
//   3. 寄存器 R0..R7，R0 硬连线为零（写被忽略）；
//   4. 实参装载：params[0] → R1，参数游标从 1 起；
//   5. 分支带延迟槽：非 annul 分支先执行下一条指令再跳转；EXIT 也带延迟槽，
//      延迟槽内的 EXIT 被忽略、延迟槽内的分支非法；
//   6. Send 用 method_address（bits 0:11 地址 + bits 12:17 增量）发射引擎方法，
//      发射后地址 += 增量（12 位回绕）；
//   7. 分支目标 = 分支指令基址 + s18 立即数 × 4（字节）。
//
// v0 诚实边界：宏程序上传为平坦宏内存（无按起始指针分桶）；参数必须在单个命令字内
// 交付完毕；步数上限 0x100000（防失控循环，超限显式报错）；所有非法编码/越界/参数
// 耗尽均显式报错（断言式，不静默）。
#pragma once

#include <optional>
#include <span>

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle::gpu::macro {

inline constexpr u32 kRegisterCount = 8;
inline constexpr u32 kMaxSteps = 0x100000;  // 失控循环防护（显式报错）

enum class Operation : u32 {
    Alu = 0,
    AddImmediate = 1,
    ExtractInsert = 2,
    ExtractShiftLeftImmediate = 3,
    ExtractShiftLeftRegister = 4,
    Read = 5,
    Unused = 6,  // 无效编码
    Branch = 7,
};

enum class AluOperation : u32 {
    Add = 0,
    AddCarry = 1,
    Sub = 2,
    SubBorrow = 3,
    // 4..7 无效编码
    Xor = 8,
    Or = 9,
    And = 10,
    AndNot = 11,
    Nand = 12,
};

enum class ResultOperation : u32 {
    IgnoreAndFetch = 0,
    Move = 1,
    MoveAndSetMethod = 2,
    FetchAndSend = 3,
    MoveAndSend = 4,
    FetchAndSetMethod = 5,
    MoveAndSetMethodFetchAndSend = 6,
    MoveAndSetMethodSend = 7,
};

enum class BranchCondition : u32 {
    Zero = 0,
    NotZero = 1,
};

/// 32 位 MME 指令位域抽取（只提供事实抽取，不持状态）。
struct Opcode {
    Opcode() = default;

    [[nodiscard]] static constexpr Operation operation(u32 raw) noexcept {
        return static_cast<Operation>(raw & 0x7u);
    }
    [[nodiscard]] static constexpr ResultOperation result_operation(u32 raw) noexcept {
        return static_cast<ResultOperation>((raw >> 4) & 0x7u);
    }
    [[nodiscard]] static constexpr BranchCondition branch_condition(u32 raw) noexcept {
        return static_cast<BranchCondition>((raw >> 4) & 0x1u);
    }
    [[nodiscard]] static constexpr bool branch_annul(u32 raw) noexcept {
        return (raw & 0x20u) != 0;
    }
    [[nodiscard]] static constexpr bool is_exit(u32 raw) noexcept { return (raw & 0x80u) != 0; }
    [[nodiscard]] static constexpr u32 dst(u32 raw) noexcept { return (raw >> 8) & 0x7u; }
    [[nodiscard]] static constexpr u32 src_a(u32 raw) noexcept { return (raw >> 11) & 0x7u; }
    [[nodiscard]] static constexpr u32 src_b(u32 raw) noexcept { return (raw >> 14) & 0x7u; }
    /// s18 立即数（bits 14:31，与 src_b / alu_operation 交叠）。
    [[nodiscard]] static constexpr s32 immediate(u32 raw) noexcept {
        const u32 field = (raw >> 14) & 0x3FFFFu;
        return static_cast<s32>(field << 14) >> 14;  // 顶位送 bit31 后算术右移（符号扩展）
    }
    [[nodiscard]] static constexpr AluOperation alu_operation(u32 raw) noexcept {
        return static_cast<AluOperation>((raw >> 17) & 0x1Fu);
    }
    [[nodiscard]] static constexpr u32 bf_src_bit(u32 raw) noexcept { return (raw >> 17) & 0x1Fu; }
    [[nodiscard]] static constexpr u32 bf_size(u32 raw) noexcept { return (raw >> 22) & 0x1Fu; }
    [[nodiscard]] static constexpr u32 bf_dst_bit(u32 raw) noexcept { return (raw >> 27) & 0x1Fu; }
    [[nodiscard]] static constexpr u32 bitfield_mask(u32 raw) noexcept {
        return (1u << bf_size(raw)) - 1u;
    }
};

/// 方法地址寄存器：bits 0:11 地址 + bits 12:17 增量。
struct MethodAddress {
    MethodAddress() = default;

    [[nodiscard]] static constexpr u32 address(u32 raw) noexcept { return raw & 0xFFFu; }
    [[nodiscard]] static constexpr u32 increment(u32 raw) noexcept { return (raw >> 12) & 0x3Fu; }
    /// 发射后推进：地址 += 增量（12 位回绕，增量位保持）。
    [[nodiscard]] static constexpr u32 advanced(u32 raw) noexcept {
        const u32 inc = increment(raw);
        return (inc << 12) | ((address(raw) + inc) & 0xFFFu);
    }
};

/// MME 解释器：纯状态机 + 静态分发的宿主接口。
/// Engine 需提供：`Status macro_send(u32 method, u32 value)` 与
/// `Result<u32> macro_read(u32 method)`（模板实例化时静态绑定，零虚调用）。
template <typename Engine>
class Interpreter final {
public:
    Interpreter() = default;
    Interpreter(const Interpreter&) = delete;
    Interpreter& operator=(const Interpreter&) = delete;

    /// 执行一段宏程序：code = 宏内存，start = 起始字偏移，params = 宏参数。
    /// params[0] 装入 R1；运行至 EXIT（含延迟槽）或出错。
    [[nodiscard]] Status execute(std::span<const u32> code, u32 start,
                                 std::span<const u32> params, Engine& engine) noexcept {
        if (params.empty()) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "macro: invocation requires a parameter"));
        }
        for (u32& value : registers_) {  // 原始数组不支持赋值：逐元素清零
            value = 0;
        }
        pc_ = start * 4;
        method_address_ = 0;
        delayed_pc_.reset();
        next_parameter_ = 1;
        carry_ = false;
        steps_ = 0;
        sends_ = 0;
        params_ = params;
        registers_[1] = params[0];

        bool keep = true;
        while (keep) {
            if (auto status = step_(code, engine, false, keep); !status.has_value()) {
                return status;
            }
            if (steps_ > kMaxSteps) {
                return std::unexpected(
                    make_error(StatusCode::Timeout, "macro: step limit exceeded"));
            }
        }
        return {};
    }

    // ---- 观测（测试 / 调试）----
    [[nodiscard]] u32 reg(u32 id) const noexcept { return registers_[id & 0x7u]; }
    [[nodiscard]] u32 method_address() const noexcept { return method_address_; }
    [[nodiscard]] u32 steps() const noexcept { return steps_; }
    [[nodiscard]] u32 sends() const noexcept { return sends_; }
    [[nodiscard]] bool carry() const noexcept { return carry_; }

private:
    [[nodiscard]] Status step_(std::span<const u32> code, Engine& engine, bool is_delay_slot,
                               bool& keep) noexcept;
    [[nodiscard]] Status alu_(AluOperation operation, u32 a, u32 b, u32& out) noexcept;
    [[nodiscard]] Status process_result_(u32 raw, Engine& engine, u32 result) noexcept;
    [[nodiscard]] Result<u32> fetch_parameter_() const noexcept;
    [[nodiscard]] Status send_(Engine& engine, u32 value) noexcept;

    [[nodiscard]] u32 reg_(u32 id) const noexcept { return registers_[id & 0x7u]; }
    void set_reg_(u32 id, u32 value) noexcept {
        if (id != 0) {  // R0 硬连线为零：写被忽略
            registers_[id & 0x7u] = value;
        }
    }

    u32 registers_[kRegisterCount]{};
    u32 pc_{0};             // 字节偏移
    u32 method_address_{0};
    std::optional<u32> delayed_pc_{};
    mutable u32 next_parameter_{1};
    mutable bool carry_{false};
    u32 steps_{0};
    u32 sends_{0};
    std::span<const u32> params_{};
};

template <typename Engine>
Status Interpreter<Engine>::step_(std::span<const u32> code, Engine& engine, bool is_delay_slot,
                                  bool& keep) noexcept {
    const u32 base = pc_;
    if ((pc_ & 0x3u) != 0 || (pc_ >> 2) >= code.size()) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "macro: pc out of range"));
    }
    const u32 raw = code[pc_ >> 2];
    pc_ += 4;
    ++steps_;
    // 分支延迟槽：先取指，再把 pc 置为分支目标。
    if (delayed_pc_.has_value()) {
        if (!is_delay_slot) {
            return std::unexpected(
                make_error(StatusCode::Internal, "macro: delayed pc outside delay slot"));
        }
        pc_ = *delayed_pc_;
        delayed_pc_.reset();
    }

    switch (Opcode::operation(raw)) {
    case Operation::Alu: {
        u32 result = 0;
        if (auto status = alu_(Opcode::alu_operation(raw), reg_(Opcode::src_a(raw)),
                               reg_(Opcode::src_b(raw)), result);
            !status.has_value()) {
            return status;
        }
        if (auto status = process_result_(raw, engine, result); !status.has_value()) {
            return status;
        }
        break;
    }
    case Operation::AddImmediate: {
        const u32 result =
            reg_(Opcode::src_a(raw)) + static_cast<u32>(Opcode::immediate(raw));
        if (auto status = process_result_(raw, engine, result); !status.has_value()) {
            return status;
        }
        break;
    }
    case Operation::ExtractInsert: {
        const u32 mask = Opcode::bitfield_mask(raw);
        u32 dst_value = reg_(Opcode::src_a(raw));
        u32 src_value = (reg_(Opcode::src_b(raw)) >> Opcode::bf_src_bit(raw)) & mask;
        dst_value &= ~(mask << Opcode::bf_dst_bit(raw));
        dst_value |= src_value << Opcode::bf_dst_bit(raw);
        if (auto status = process_result_(raw, engine, dst_value); !status.has_value()) {
            return status;
        }
        break;
    }
    case Operation::ExtractShiftLeftImmediate: {
        // 移位量来自 guest 可控寄存器；C++ 中 u32 移位 >= 32 是未定义行为。
        // 取低 5 位既消除 UB，又与 x86 上既有行为一致（不改变冒烟帧哈希锚点）。
        // 契约钉死在 test_macro_shift_ub_boundaries；若真实 MME 对 >=32 的语义为
        // "结果置 0"，须另立 fixture 并同步更新本契约（见 remediation-plan P0-1）。
        const u32 shift = reg_(Opcode::src_a(raw)) & 31u;
        const u32 result = ((reg_(Opcode::src_b(raw)) >> shift) & Opcode::bitfield_mask(raw))
                           << Opcode::bf_dst_bit(raw);
        if (auto status = process_result_(raw, engine, result); !status.has_value()) {
            return status;
        }
        break;
    }
    case Operation::ExtractShiftLeftRegister: {
        const u32 shift = reg_(Opcode::src_a(raw)) & 31u;  // 同上：消除 guest 可控 UB
        const u32 result = ((reg_(Opcode::src_b(raw)) >> Opcode::bf_src_bit(raw)) &
                            Opcode::bitfield_mask(raw))
                           << shift;
        if (auto status = process_result_(raw, engine, result); !status.has_value()) {
            return status;
        }
        break;
    }
    case Operation::Read: {
        auto value = engine.macro_read(reg_(Opcode::src_a(raw)) +
                                       static_cast<u32>(Opcode::immediate(raw)));
        if (!value.has_value()) {
            return std::unexpected(value.error());
        }
        if (auto status = process_result_(raw, engine, *value); !status.has_value()) {
            return status;
        }
        break;
    }
    case Operation::Branch: {
        if (is_delay_slot) {
            return std::unexpected(
                make_error(StatusCode::InvalidArgument, "macro: branch in delay slot"));
        }
        const u32 value = reg_(Opcode::src_a(raw));
        const bool taken =
            Opcode::branch_condition(raw) == BranchCondition::NotZero ? value != 0 : value == 0;
        if (taken) {
            const s32 target =
                static_cast<s32>(base) + Opcode::immediate(raw) * 4;
            if (Opcode::branch_annul(raw)) {
                pc_ = static_cast<u32>(target);  // 无延迟槽：直接跳转
                keep = true;
                return {};
            }
            delayed_pc_ = static_cast<u32>(target);
            // 先执行延迟槽（下一条指令），其后 pc 已指向分支目标。
            bool slot_keep = true;
            if (auto status = step_(code, engine, true, slot_keep); !status.has_value()) {
                return status;
            }
            keep = slot_keep;
            return {};
        }
        break;
    }
    case Operation::Unused:
        return std::unexpected(make_error(StatusCode::Unsupported, "macro: unused operation"));
    }

    // EXIT 带延迟槽：延迟槽内的 EXIT 被忽略。
    if (Opcode::is_exit(raw) && !is_delay_slot) {
        bool slot_keep = true;
        if (auto status = step_(code, engine, true, slot_keep); !status.has_value()) {
            return status;
        }
        keep = false;  // 延迟槽已执行，程序终止
        return {};
    }
    keep = true;
    return {};
}

template <typename Engine>
Status Interpreter<Engine>::alu_(AluOperation operation, u32 a, u32 b, u32& out) noexcept {
    switch (operation) {
    case AluOperation::Add: {
        const u64 result = static_cast<u64>(a) + b;
        carry_ = result > 0xFFFFFFFFULL;
        out = static_cast<u32>(result);
        return {};
    }
    case AluOperation::AddCarry: {
        const u64 result = static_cast<u64>(a) + b + (carry_ ? 1ULL : 0ULL);
        carry_ = result > 0xFFFFFFFFULL;
        out = static_cast<u32>(result);
        return {};
    }
    case AluOperation::Sub: {
        const u64 result = static_cast<u64>(a) - b;
        carry_ = result < 0x1'0000'0000ULL;
        out = static_cast<u32>(result);
        return {};
    }
    case AluOperation::SubBorrow: {
        const u64 result = static_cast<u64>(a) - b - (carry_ ? 0ULL : 1ULL);
        carry_ = result < 0x1'0000'0000ULL;
        out = static_cast<u32>(result);
        return {};
    }
    case AluOperation::Xor:
        out = a ^ b;
        return {};
    case AluOperation::Or:
        out = a | b;
        return {};
    case AluOperation::And:
        out = a & b;
        return {};
    case AluOperation::AndNot:
        out = a & ~b;
        return {};
    case AluOperation::Nand:
        out = ~(a & b);
        return {};
    default:
        return std::unexpected(make_error(StatusCode::Unsupported, "macro: invalid alu operation"));
    }
}

template <typename Engine>
Status Interpreter<Engine>::process_result_(u32 raw, Engine& engine, u32 result) noexcept {
    switch (Opcode::result_operation(raw)) {
    case ResultOperation::IgnoreAndFetch: {
        auto param = fetch_parameter_();
        if (!param.has_value()) {
            return std::unexpected(param.error());
        }
        set_reg_(Opcode::dst(raw), *param);
        return {};
    }
    case ResultOperation::Move:
        set_reg_(Opcode::dst(raw), result);
        return {};
    case ResultOperation::MoveAndSetMethod:
        set_reg_(Opcode::dst(raw), result);
        method_address_ = result;
        return {};
    case ResultOperation::FetchAndSend: {
        auto param = fetch_parameter_();
        if (!param.has_value()) {
            return std::unexpected(param.error());
        }
        set_reg_(Opcode::dst(raw), *param);
        return send_(engine, result);
    }
    case ResultOperation::MoveAndSend:
        set_reg_(Opcode::dst(raw), result);
        return send_(engine, result);
    case ResultOperation::FetchAndSetMethod: {
        auto param = fetch_parameter_();
        if (!param.has_value()) {
            return std::unexpected(param.error());
        }
        set_reg_(Opcode::dst(raw), *param);
        method_address_ = result;
        return {};
    }
    case ResultOperation::MoveAndSetMethodFetchAndSend: {
        set_reg_(Opcode::dst(raw), result);
        method_address_ = result;
        auto param = fetch_parameter_();
        if (!param.has_value()) {
            return std::unexpected(param.error());
        }
        return send_(engine, *param);
    }
    case ResultOperation::MoveAndSetMethodSend:
        set_reg_(Opcode::dst(raw), result);
        method_address_ = result;
        return send_(engine, (result >> 12) & 0x3Fu);
    }
    return {};
}

template <typename Engine>
Result<u32> Interpreter<Engine>::fetch_parameter_() const noexcept {
    if (next_parameter_ >= params_.size()) {
        return std::unexpected(make_error(StatusCode::OutOfRange, "macro: parameter exhausted"));
    }
    return params_[next_parameter_++];
}

template <typename Engine>
Status Interpreter<Engine>::send_(Engine& engine, u32 value) noexcept {
    ++sends_;
    if (auto status = engine.macro_send(MethodAddress::address(method_address_), value);
        !status.has_value()) {
        return status;
    }
    method_address_ = MethodAddress::advanced(method_address_);
    return {};
}

}  // namespace wrinkle::gpu::macro
