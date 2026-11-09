// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "check.hpp"

#include <cstdint>
#include <cstring>
#include <vector>

#include "core/interface/imemory.hpp"
#include "core/memory/page_table_memory.hpp"

namespace {

using namespace wrinkle;

// 提供 4KB 对齐的宿主缓冲区，并把它整段映射到一个客户机地址范围
struct BackedMemory {
    static constexpr std::size_t kSize = 8 * PageTableMemory::kPageSize;
    std::vector<std::byte> host{kSize, std::byte{0}};
};

void test_map_and_roundtrip() {
    PageTableMemory mem;
    BackedMemory backing;
    constexpr VAddr kBase = 0x1000'0000ULL;
    const auto status = mem.map(kBase, backing.host.data(), BackedMemory::kSize,
                                MemFlags::Read | MemFlags::Write, MemoryType::Normal);
    WRINKLE_CHECK(status.has_value());
    WRINKLE_CHECK_EQ(mem.mapped_pages(), 8u);

    const u32 value = 0xCAFE'BABEu;
    WRINKLE_CHECK(mem.write(kBase + 0x100,
                         ConstByteSpan{reinterpret_cast<const std::byte*>(&value), sizeof(value)})
                  .has_value());
    u32 read_back = 0;
    WRINKLE_CHECK(mem.read(kBase + 0x100,
                       ByteSpan{reinterpret_cast<std::byte*>(&read_back), sizeof(read_back)})
                  .has_value());
    WRINKLE_CHECK_EQ(read_back, value);
}

void test_cross_page_read() {
    PageTableMemory mem;
    BackedMemory backing;
    constexpr VAddr kBase = 0x2000'0000ULL;
    // 故意从页尾开始写 0x1000 字节，确保跨越两页
    const VAddr start = kBase + PageTableMemory::kPageSize - 0x10;
    WRINKLE_CHECK(mem.map(kBase, backing.host.data(), BackedMemory::kSize,
                       MemFlags::Read | MemFlags::Write, MemoryType::Normal)
                  .has_value());

    std::vector<std::byte> payload(0x1000, std::byte{0xAB});
    WRINKLE_CHECK(mem.write(start,
                         ConstByteSpan{payload.data(), payload.size()})
                  .has_value());

    std::vector<std::byte> read_back(0x1000, std::byte{0});
    WRINKLE_CHECK(mem.read(start, ByteSpan{read_back.data(), read_back.size()}).has_value());
    WRINKLE_CHECK(std::memcmp(read_back.data(), payload.data(), payload.size()) == 0);
}

void test_unmapped_fails() {
    PageTableMemory mem;
    u32 scratch = 0;
    const auto status = mem.read(0x3000'0000ULL,
                                 ByteSpan{reinterpret_cast<std::byte*>(&scratch), sizeof(scratch)});
    WRINKLE_CHECK(!status.has_value());
    WRINKLE_CHECK_EQ(status.error().code, StatusCode::UnmappedAddress);
}

void test_unmap_removes_access() {
    PageTableMemory mem;
    BackedMemory backing;
    constexpr VAddr kBase = 0x4000'0000ULL;
    WRINKLE_CHECK(mem.map(kBase, backing.host.data(), BackedMemory::kSize,
                       MemFlags::Read | MemFlags::Write, MemoryType::Normal)
                  .has_value());
    WRINKLE_CHECK(mem.unmap(kBase, BackedMemory::kSize).has_value());

    u32 scratch = 0;
    const auto status = mem.read(kBase,
                                 ByteSpan{reinterpret_cast<std::byte*>(&scratch), sizeof(scratch)});
    WRINKLE_CHECK(!status.has_value());
    WRINKLE_CHECK_EQ(mem.mapped_pages(), 0u);
}

void test_write_triggers_invalidation_hook() {
    PageTableMemory mem;
    BackedMemory backing;
    constexpr VAddr kBase = 0x5000'0000ULL;
    WRINKLE_CHECK(mem.map(kBase, backing.host.data(), BackedMemory::kSize,
                       MemFlags::Read | MemFlags::Write, MemoryType::Normal)
                  .has_value());

    const u64 before = mem.invalidation_count();
    const u32 value = 1;
    WRINKLE_CHECK(mem.write(kBase, ConstByteSpan{reinterpret_cast<const std::byte*>(&value),
                                              sizeof(value)})
                  .has_value());
    WRINKLE_CHECK_EQ(mem.invalidation_count(), before + 1);
    WRINKLE_CHECK_EQ(mem.last_reason(), InvalidationReason::Write);
}

void test_type_of_and_fastmem() {
    PageTableMemory mem;
    BackedMemory backing;
    constexpr VAddr kBase = 0x6000'0000ULL;
    WRINKLE_CHECK(mem.map(kBase, backing.host.data(), BackedMemory::kSize,
                       MemFlags::Read | MemFlags::Write, MemoryType::Device)
                  .has_value());
    WRINKLE_CHECK_EQ(mem.type_of(kBase + 0x40), MemoryType::Device);
    WRINKLE_CHECK_EQ(mem.type_of(0x7000'0000ULL), MemoryType::Unmapped);

    // fastmem 窗口：覆盖未映射的地址应能命中
    constexpr VAddr kFmBase = 0x8000'0000ULL;
    mem.enable_fastmem(kFmBase, backing.host.data(), BackedMemory::kSize);
    WRINKLE_CHECK(mem.fastmem_enabled());
    WRINKLE_CHECK(mem.try_resolve_fast(kFmBase + 0x100) != nullptr);
    WRINKLE_CHECK_EQ(mem.type_of(kFmBase), MemoryType::Unmapped);  // fastmem 不登记到页表

    mem.disable_fastmem();
    WRINKLE_CHECK_EQ(mem.try_resolve_fast(kFmBase + 0x100), nullptr);
}

}  // namespace

int run_page_table_suite() {
    test_map_and_roundtrip();
    test_cross_page_read();
    test_unmapped_fails();
    test_unmap_removes_access();
    test_write_triggers_invalidation_hook();
    test_type_of_and_fastmem();
    return wrinkle::test::failure_counter();
}
