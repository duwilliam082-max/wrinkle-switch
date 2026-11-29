// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
// P2-1：把原 app 中只靠"退出码 + 人工看输出"的九帧断言，变成 ctest 约束。
#include "../unit/check.hpp"

#include "app/smoke_scenarios.hpp"

using namespace wrinkle;

namespace {

void test_smoke_golden_anchors() {
    auto result = run_all_scenarios();
    WRINKLE_CHECK(result.has_value());
    if (!result.has_value()) {
        return;
    }
    const SmokeResult& smoke = *result;

    WRINKLE_CHECK_EQ(smoke.sum, 55ull);
    WRINKLE_CHECK(smoke.gpu_backend == "null");
    WRINKLE_CHECK(smoke.arm64_instructions > 0u);

    // 九项锚点逐位黄金：与 docs/remediation-plan.md §0.2 及冒烟 print 一致。
    WRINKLE_CHECK_EQ(smoke.m3_frame_hash, 0x61D05E6725BD8325ull);
    WRINKLE_CHECK_EQ(smoke.m3_composite_hash, 0xCA2A401759DBAF25ull);
    WRINKLE_CHECK_EQ(smoke.m3_macro_value, 0x00000025u);
    WRINKLE_CHECK_EQ(smoke.m3_triangle_hash, 0x44618CCE24926125ull);
    WRINKLE_CHECK_EQ(smoke.m3_indexed_hash, 0x83B8F37DDC322325ull);
    WRINKLE_CHECK_EQ(smoke.m3_blend_hash, 0x83E03896B8BE9B25ull);
    WRINKLE_CHECK_EQ(smoke.m3_depth_hash, 0xA4A997347FF28325ull);
    WRINKLE_CHECK_EQ(smoke.m3_shader_hash, 0xBF1A78807BB46CE5ull);
    WRINKLE_CHECK_EQ(smoke.m3_clear_hash, 0xEBDAB59BF2A02325ull);
    std::printf("[PASS] integration: 9 golden anchors bit-identical\n");
}

}  // namespace

int run_integration_suite() {
    test_smoke_golden_anchors();
    return wrinkle::test::failure_counter();
}

int main() {
    return run_integration_suite();
}
