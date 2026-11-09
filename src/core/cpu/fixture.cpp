// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// fixture 框架实现。参见 fixture.hpp 的设计说明。
#include "core/cpu/fixture.hpp"

#include <cstdio>
#include <cstring>
#include <string>

namespace wrinkle {

namespace {

void store_u32(std::byte* buffer, u32 value) noexcept {
    buffer[0] = static_cast<std::byte>(value & 0xFFu);
    buffer[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    buffer[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
    buffer[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
}

std::string format_u64(u64 value) {
    char buffer[32]{};
    (void)std::snprintf(buffer, sizeof(buffer), "%llu (0x%llx)",
                        static_cast<unsigned long long>(value),
                        static_cast<unsigned long long>(value));
    return buffer;
}

}  // namespace

FixtureResult run_cpu_fixture(const CpuFixture& fixture) {
    FixtureResult result{};
    result.x.assign(32, 0);

    // ---- 搭建最小客户机内存：代码页 / 数据页 / 栈页 ----
    PageTableMemory memory;
    std::vector<std::byte> code_backing(PageTableMemory::kPageSize, std::byte{});
    std::vector<std::byte> data_backing(PageTableMemory::kPageSize, std::byte{});
    std::vector<std::byte> stack_backing(PageTableMemory::kPageSize, std::byte{});

    const auto map_status = memory.map(kFixtureCodeBase, code_backing.data(), code_backing.size(),
                                        MemFlags::Read | MemFlags::Write | MemFlags::Execute,
                                        MemoryType::Code);
    if (!map_status.has_value()) {
        result.ok = false;
        result.message = "failed to map code page";
        return result;
    }
    if (!memory.map(kFixtureDataBase, data_backing.data(), data_backing.size(),
                    MemFlags::Read | MemFlags::Write, MemoryType::Normal)
             .has_value()) {
        result.ok = false;
        result.message = "failed to map data page";
        return result;
    }
    (void)memory.map(kFixtureStackBase, stack_backing.data(), stack_backing.size(),
                     MemFlags::Read | MemFlags::Write, MemoryType::Normal);

    // ---- 装载指令 ----
    if (fixture.code.size() * 4 > code_backing.size()) {
        result.ok = false;
        result.message = "code section overflows one page";
        return result;
    }
    for (std::size_t i = 0; i < fixture.code.size(); ++i) {
        store_u32(code_backing.data() + i * 4, fixture.code[i]);
    }

    // ---- 装载初始内存 ----
    for (const auto& item : fixture.init_mem) {
        u64 value = item.value;
        const auto status = memory.write(item.addr,
                                         ConstByteSpan{reinterpret_cast<const std::byte*>(&value), 8});
        if (!status.has_value()) {
            result.ok = false;
            result.message = "failed to write initial memory";
            return result;
        }
    }

    // ---- 建立 CPU 并设置初始状态 ----
    CpuBackend cpu{memory};
    for (const auto& item : fixture.initial_x) {
        cpu.regs().write(item.index, item.value);
    }
    cpu.regs().pc = kFixtureCodeBase;

    // ---- 执行 ----
    const auto run = cpu.run_slice(fixture.max_steps);

    result.steps = cpu.executed_ticks();
    result.svc_count = cpu.svc_count();
    result.pc = cpu.regs().pc;
    result.nzcv = cpu.regs().nzcv;
    result.halted = cpu.halted();
    for (unsigned i = 0; i < 32; ++i) {
        result.x[i] = cpu.regs().x[i];
    }
    result.faulted = !run.has_value() && cpu.last_error() == "memory fault";

    // "跑出代码段"是一种正常结束：PC 越过代码段末尾时取到的是填充的 0x00000000，
    // 译码器会报未实现指令，但这不是 fixture 的失败。
    const VAddr code_end = kFixtureCodeBase + fixture.code.size() * 4;
    const bool unknown_error = !run.has_value() && cpu.last_error() == "unknown instruction";
    const bool fault_error = !run.has_value() && cpu.last_error() == "memory fault";
    const bool fell_off_end = unknown_error && cpu.regs().pc >= code_end;
    result.fell_off_end = fell_off_end;

    if (fell_off_end) {
        // 正常结束，继续比对期望
    } else if (fixture.expect_unknown) {
        if (!unknown_error) {
            result.ok = false;
            result.message = "expected an unimplemented-instruction error, but the slice completed";
            return result;
        }
    } else if (fixture.expect_fault) {
        if (!fault_error) {
            result.ok = false;
            result.message = "expected a memory fault, but the slice completed";
            return result;
        }
    } else {
        if (!run.has_value()) {
            result.ok = false;
            result.message = std::string{"execution failed: "} + std::string{cpu.last_error()};
            return result;
        }
    }

    // ---- 比对期望 ----
    for (const auto& item : fixture.expect_x) {
        const u64 actual = result.x[item.index];
        if (actual != item.value) {
            result.ok = false;
            result.message = "register x" + std::to_string(item.index) + " expected " +
                             format_u64(item.value) + " but got " + format_u64(actual);
            return result;
        }
    }

    if (fixture.expect_pc.has_value() && result.pc != *fixture.expect_pc) {
        result.ok = false;
        result.message = "pc expected " + format_u64(*fixture.expect_pc) + " but got " +
                         format_u64(result.pc);
        return result;
    }

    if (fixture.expect_nzcv.has_value() && result.nzcv != *fixture.expect_nzcv) {
        result.ok = false;
        result.message = "nzcv expected " + format_u64(*fixture.expect_nzcv) + " but got " +
                         format_u64(result.nzcv);
        return result;
    }

    if (fixture.expect_svc_count.has_value() && result.svc_count != *fixture.expect_svc_count) {
        result.ok = false;
        result.message = "svc_count expected " + format_u64(*fixture.expect_svc_count) +
                         " but got " + format_u64(result.svc_count);
        return result;
    }

    if (fixture.expect_halted != result.halted) {
        result.ok = false;
        result.message = fixture.expect_halted ? "expected the program to halt"
                                               : "expected the program to keep running";
        return result;
    }

    for (const auto& item : fixture.expect_mem) {
        u64 actual = 0;
        const auto status = memory.read(item.addr, ByteSpan{reinterpret_cast<std::byte*>(&actual), 8});
        if (!status.has_value()) {
            result.ok = false;
            result.message = "failed to read back expected memory";
            return result;
        }
        if (actual != item.value) {
            result.ok = false;
            result.message = "memory at 0x" + format_u64(item.addr) + " expected " +
                             format_u64(item.value) + " but got " + format_u64(actual);
            return result;
        }
    }

    return result;
}

}  // namespace wrinkle
