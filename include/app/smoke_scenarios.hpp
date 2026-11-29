// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
// P2-1：headless smoke 的场景实现与 app 薄驱动分离。
// 场景结果结构化后，集成测试可直接用 check.hpp 断言九项锚点，
// 不再只靠"程序退出码 + 人工看打印"。
#pragma once

#include <string>

#include "core/interface/result.hpp"
#include "core/interface/types.hpp"

namespace wrinkle {

struct SmokeResult {
    u64 sum{0};
    u64 arm64_instructions{0};
    u64 submit_count{0};
    u64 present_count{0};
    std::string gpu_backend{};
    // M3 九项锚点（黄金值见 tests/integration/test_smoke_scenarios.cpp）
    u64 m3_frame_hash{0};
    u64 m3_composite_hash{0};
    u32 m3_macro_value{0};
    u64 m3_triangle_hash{0};
    u64 m3_indexed_hash{0};
    u64 m3_blend_hash{0};
    u64 m3_depth_hash{0};
    u64 m3_shader_hash{0};
    u64 m3_clear_hash{0};
    u64 trace_records{0};
};

[[nodiscard]] Result<SmokeResult> run_all_scenarios();
void print_smoke_summary(const SmokeResult& result);

}  // namespace wrinkle
