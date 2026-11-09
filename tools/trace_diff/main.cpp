// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// M2.5 · 轨迹 Differ CLI。
// 用法：wrinkle_trace_diff <traceA> <traceB>
//   一致 → 退出码 0，打印事件数；
//   分叉 → 退出码 1，打印首次分叉事件下标与两侧行；
//   用法错误/读取失败 → 退出码 2。
#include <cstdio>
#include <string>
#include <vector>

#include "core/kernel/trace.hpp"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <traceA> <traceB>\n", argv[0]);
        return 2;
    }

    auto a = wrinkle::load_trace_lines(argv[1]);
    auto b = wrinkle::load_trace_lines(argv[2]);
    if (!a.has_value() || !b.has_value()) {
        std::fprintf(stderr, "error: cannot read trace files (%s / %s)\n", argv[1], argv[2]);
        return 2;
    }

    const wrinkle::TraceDiff diff = wrinkle::diff_traces(*a, *b);
    if (diff.identical) {
        std::printf("traces identical (%zu events)\n", a->size());
        return 0;
    }

    std::printf("DIFF at event #%zu\n", diff.first_divergence);
    std::printf("  left : %s\n", diff.left.c_str());
    std::printf("  right: %s\n", diff.right.c_str());
    return 1;
}
