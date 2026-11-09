// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 页表内存基准：对比 fastmem 窗口、TLB 命中、TLB 未命中三种路径的开销。
#include <cstdio>
#include <vector>

#include "core/memory/page_table_memory.hpp"
#include "platform/time.hpp"

namespace {

using namespace wrinkle;

struct BenchResult {
    const char* name{};
    double ns_per_op{};
    u64 ops{};
};

BenchResult measure(PageTableMemory& mem, VAddr base, u64 iterations, const char* name) {
    BenchResult result{};
    result.name = name;

    const auto start = platform::steady_nanoseconds();
    u64 hits = 0;
    for (u64 i = 0; i < iterations; ++i) {
        // 在同一页内循环：保证 TLB 命中；测试地址算术 + TLB 比较的纯开销
        const VAddr address = base + (i & 0xFF);
        hits += mem.try_resolve_fast(address) != nullptr ? 1 : 0;
    }
    const auto elapsed = platform::steady_nanoseconds() - start;

    result.ops = hits;
    result.ns_per_op = hits == 0 ? 0.0
                                 : static_cast<double>(elapsed) / static_cast<double>(hits);
    return result;
}

void print_result(const BenchResult& result) {
    std::printf("bench.%-22s : %.3f ns/op (%llu ops)\n", result.name, result.ns_per_op,
                static_cast<unsigned long long>(result.ops));
}

}  // namespace

int main() {
    constexpr u64 kIterations = 5'000'000;
    PageTableMemory mem;

    std::vector<std::byte> backing(8 * PageTableMemory::kPageSize, std::byte{});
    constexpr VAddr kBase = 0x1000'0000ULL;
    (void)mem.map(kBase, backing.data(), backing.size(), MemFlags::Read | MemFlags::Write,
                  MemoryType::Normal);

    // 预热
    (void)measure(mem, kBase, 1000, "warmup");

    // 1) 页表路径（含 TLB 命中）
    BenchResult r1 = measure(mem, kBase, kIterations, "page_table_tlb_hit");

    // 2) fastmem 窗口路径（零查表）
    mem.enable_fastmem(0x8000'0000ULL, backing.data(), backing.size());
    BenchResult r2 = measure(mem, 0x8000'0000ULL, kIterations, "fastmem_direct");
    mem.disable_fastmem();

    print_result(r1);
    print_result(r2);

    return 0;
}
