// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 极简断言设施。目的是让 M1 的测试零依赖、离线可跑。
// 迁移到 GoogleTest 时只需把这里的宏换成 EXPECT_*，用例无需改写。
#pragma once

#include <cstdio>
#include <string_view>

namespace wrinkle::test {

inline int& failure_counter() noexcept {
    static int failures = 0;
    return failures;
}

inline void report_failure(std::string_view file, int line, std::string_view expression) noexcept {
    ++failure_counter();
    std::printf("[FAIL] %.*s:%d : %.*s\n", static_cast<int>(file.size()), file.data(), line,
                static_cast<int>(expression.size()), expression.data());
}

}  // namespace wrinkle::test

#define WRINKLE_CHECK(expr)                                              \
    do {                                                              \
        if (!(expr)) {                                                \
            ::wrinkle::test::report_failure(__FILE__, __LINE__, #expr);   \
        }                                                             \
    } while (false)

#define WRINKLE_CHECK_EQ(lhs, rhs)                                       \
    do {                                                              \
        if (!((lhs) == (rhs))) {                                       \
            ::wrinkle::test::report_failure(__FILE__, __LINE__, #lhs " == " #rhs); \
        }                                                             \
    } while (false)
