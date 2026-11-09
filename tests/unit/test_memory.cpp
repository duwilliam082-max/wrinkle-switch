// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "check.hpp"

#include <cstdint>
#include <cstring>

#include "core/interface/imemory.hpp"
#include "core/memory/linear_memory.hpp"

namespace {

using namespace wrinkle;

void test_fast_path_resolution() {
    LinearMapMemory memory{0x4000'0000ULL, 0x1000};
    auto* pointer = memory.try_resolve_fast(0x4000'0100ULL);
    WRINKLE_CHECK(pointer != nullptr);
    WRINKLE_CHECK_EQ(memory.try_resolve_fast(0x4000'2000ULL), nullptr);
    WRINKLE_CHECK_EQ(memory.try_resolve_fast(0x3000'0000ULL), nullptr);
}

void test_roundtrip() {
    LinearMapMemory memory{0x1000'0000ULL, 0x40};

    const u32 value = 0x1234'5678u;
    const auto write_status = memory.write(0x1000'0010ULL,
                                           ConstByteSpan{reinterpret_cast<const std::byte*>(&value),
                                                         sizeof(value)});
    WRINKLE_CHECK(write_status.has_value());

    u32 read_back = 0;
    const auto read_status = memory.read(0x1000'0010ULL,
                                         ByteSpan{reinterpret_cast<std::byte*>(&read_back),
                                                  sizeof(read_back)});
    WRINKLE_CHECK(read_status.has_value());
    WRINKLE_CHECK_EQ(read_back, value);
}

void test_unmapped_reports_error() {
    LinearMapMemory memory{0x2000'0000ULL, 0x10};

    u32 scratch = 0;
    const auto status = memory.read(0x2000'1000ULL,
                                    ByteSpan{reinterpret_cast<std::byte*>(&scratch), sizeof(scratch)});
    WRINKLE_CHECK(!status.has_value());
    WRINKLE_CHECK_EQ(status.error().code, StatusCode::UnmappedAddress);
}

void test_write_triggers_invalidation_hook() {
    LinearMapMemory memory{0x5000'0000ULL, 0x100};
    const u64 before = memory.invalidation_count();

    const u64 payload = 0xAABB'CCDD'1122'3344ULL;
    (void)memory.write(0x5000'0000ULL,
                       ConstByteSpan{reinterpret_cast<const std::byte*>(&payload), sizeof(payload)});

    WRINKLE_CHECK_EQ(memory.invalidation_count(), before + 1);
    WRINKLE_CHECK_EQ(memory.last_reason(), InvalidationReason::Write);
}

void test_memory_type_reporting() {
    LinearMapMemory memory{0x6000'0000ULL, 0x80};
    WRINKLE_CHECK_EQ(memory.type_of(0x6000'0040ULL), MemoryType::Normal);
    WRINKLE_CHECK_EQ(memory.type_of(0x7000'0000ULL), MemoryType::Unmapped);
}

}  // namespace

int run_memory_suite() {
    test_fast_path_resolution();
    test_roundtrip();
    test_unmapped_reports_error();
    test_write_triggers_invalidation_hook();
    test_memory_type_reporting();
    return wrinkle::test::failure_counter();
}
