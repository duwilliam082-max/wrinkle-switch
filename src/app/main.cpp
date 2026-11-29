// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// headless smoke 薄驱动：参数 → 场景 → 摘要。集成断言在 tests/integration/。
#include "app/smoke_scenarios.hpp"

int main() {
    auto result = wrinkle::run_all_scenarios();
    if (!result.has_value()) {
        return 1;
    }
    wrinkle::print_smoke_summary(*result);
    return 0;
}
