// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 虚拟时钟/调度器用点。
// 这是"确定性模式"的地基：时间推进必须完全可控，且与宿主时钟无关。
#include "check.hpp"

#include <cstdio>

#include "core/interface/ischeduler.hpp"

// 其它 suite 的入口（定义在 test_memory.cpp / test_platform.cpp / 新增文件）
int run_memory_suite();
int run_platform_suite();
int run_page_table_suite();
int run_virtual_scheduler_suite();
int run_cpu_fixture_suite();
int run_kernel_suite();
int run_cpu_backend_suite();
int run_trace_suite();
int run_gpu_suite();
int run_shader_frontend_suite();
int run_loader_suite();
int run_vulkan_probe_suite();
int run_vulkan_backend_suite();
int run_blit_sampler_suite();
int run_draw_raster_suite();

namespace {

using namespace wrinkle;

class TestScheduler final : public IScheduler {
public:
    explicit TestScheduler(RunMode mode) : mode_{mode} {}

    [[nodiscard]] RunMode mode() const noexcept final { return mode_; }
    [[nodiscard]] VirtualTime now() const noexcept final { return now_; }
    Status advance(VirtualTime ticks) noexcept final {
        now_ += ticks;
        return {};
    }
    u64 schedule(VirtualTime, void (*)(void*), void*) noexcept final { return next_++; }
    Status cancel(u64) noexcept final { return {}; }

private:
    RunMode mode_{RunMode::Deterministic};
    VirtualTime now_{0};
    u64 next_{1};
};

void test_fixed_step_advance() {
    TestScheduler scheduler{RunMode::Deterministic};
    WRINKLE_CHECK_EQ(scheduler.mode(), RunMode::Deterministic);
    WRINKLE_CHECK_EQ(scheduler.now(), 0u);

    WRINKLE_CHECK(scheduler.advance(16).has_value());
    WRINKLE_CHECK(scheduler.advance(16).has_value());
    WRINKLE_CHECK_EQ(scheduler.now(), 32u);
}

void test_cancel_never_throws() {
    TestScheduler scheduler{RunMode::Performance};
    WRINKLE_CHECK(scheduler.cancel(0).has_value());
}

int run_scheduler_suite() {
    test_fixed_step_advance();
    test_cancel_never_throws();
    return wrinkle::test::failure_counter();
}

}  // namespace

int main() {
    // 无缓冲输出：崩溃/超时场景下日志不会滞留在用户态缓冲区，CI 更易定位。
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const int memory_failures = ::run_memory_suite();
    const int platform_failures = ::run_platform_suite();
    const int scheduler_failures = ::run_scheduler_suite();
    const int page_table_failures = ::run_page_table_suite();
    const int virtual_scheduler_failures = ::run_virtual_scheduler_suite();
    const int cpu_fixture_failures = ::run_cpu_fixture_suite();
    const int kernel_failures = ::run_kernel_suite();
    const int cpu_backend_failures = ::run_cpu_backend_suite();
    const int trace_failures = ::run_trace_suite();
    const int gpu_failures = ::run_gpu_suite();
    const int shader_frontend_failures = ::run_shader_frontend_suite();
    const int loader_failures = ::run_loader_suite();
    const int vulkan_probe_failures = ::run_vulkan_probe_suite();
    const int vulkan_backend_failures = ::run_vulkan_backend_suite();
    const int blit_sampler_failures = ::run_blit_sampler_suite();
    const int draw_raster_failures = ::run_draw_raster_suite();

    const int total = wrinkle::test::failure_counter();
    if (total != 0) {
        std::printf("wrinkle_tests FAILED (total=%d)\n", total);
        return 1;
    }

    (void)memory_failures;
    (void)platform_failures;
    (void)scheduler_failures;
    (void)page_table_failures;
    (void)virtual_scheduler_failures;
    (void)cpu_fixture_failures;
    (void)kernel_failures;
    (void)cpu_backend_failures;
    (void)trace_failures;
    (void)gpu_failures;
    (void)shader_frontend_failures;
    (void)loader_failures;
    (void)vulkan_probe_failures;
    (void)vulkan_backend_failures;
    (void)blit_sampler_failures;
    (void)draw_raster_failures;
    std::printf("wrinkle_tests: all suites OK\n");
    return 0;
}
