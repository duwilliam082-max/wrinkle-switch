// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "check.hpp"

#include <cstdio>
#include <string>

#include "platform/file.hpp"
#include "platform/time.hpp"

namespace {

using namespace wrinkle;

void test_steady_clock_monotonic() {
    const auto first = platform::steady_nanoseconds();
    const auto second = platform::steady_nanoseconds();
    WRINKLE_CHECK(second >= first);
}

void test_user_data_dir_nonempty() {
    const std::string dir = platform::user_data_dir();
    WRINKLE_CHECK(!dir.empty());
}

void test_read_missing_file_fails_gracefully() {
    const auto contents = platform::read_file("this/path/definitely/does/not/exist.bin");
    WRINKLE_CHECK(!contents.has_value());
    WRINKLE_CHECK(!platform::exists("this/path/definitely/does/not/exist.bin"));
}

}  // namespace

int run_platform_suite() {
    test_steady_clock_monotonic();
    test_user_data_dir_nonempty();
    test_read_missing_file_fails_gracefully();
    return wrinkle::test::failure_counter();
}
