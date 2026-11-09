// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Interp —— Shader IR 的确定性软件解释器（M3 v0.5）。
//
// 定位：SPIR-V 代码生成之前的"着色器语义中间验收层"——IR 程序可在纯软件
// 环境跑通并做黄金断言（project-plan.md 的"着色器黄金/差分门禁"在跑）。
// 确定性：run() 是 (程序, 初始寄存器) 的纯函数；测试用例只使用
// 二进制精确可表示的 f32 值（小整数/半整数），规避宿主浮点环境差异。
#pragma once

#include <cstddef>
#include <span>

#include "core/interface/result.hpp"
#include "shader/ir.hpp"

namespace wrinkle::shader {

class Interp final {
public:
    Interp() = default;
    Interp(const Interp&) = delete;
    Interp& operator=(const Interp&) = delete;

    void set_reg(u8 index, u32 value) noexcept { regs_[index] = value; }
    [[nodiscard]] u32 reg(u8 index) const noexcept { return regs_[index]; }

    /// 全量复位（寄存器 + 执行状态）——逐顶点复用同一解释器时必须先复位，
    /// 否则上一顶点的寄存器残留会被程序误读。
    void reset() noexcept {
        for (u32& value : regs_) {  // 原始数组不支持赋值：逐元素清零
            value = 0;
        }
        exited_ = false;
        executed_ = 0;
    }

    /// 执行程序：逐条执行至 Exit（提前停止）或程序尾。
    /// 未显式 EXIT 的程序合法——exited() 为 false 供调用方断言。
    /// 注意：不清寄存器（调用方负责 reset() 或显式装载）。
    [[nodiscard]] Status run(std::span<const ir::Instruction> program) noexcept;

    [[nodiscard]] bool exited() const noexcept { return exited_; }
    [[nodiscard]] std::size_t executed() const noexcept { return executed_; }

private:
    u32 regs_[ir::kRegCount]{};
    bool exited_{false};
    std::size_t executed_{0};
};

}  // namespace wrinkle::shader
