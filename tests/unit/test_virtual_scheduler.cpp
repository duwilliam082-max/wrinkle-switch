// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0

#include "check.hpp"

#include <atomic>

#include "core/interface/ischeduler.hpp"
#include "core/kernel/virtual_scheduler.hpp"

namespace {

using namespace wrinkle;

namespace {
std::atomic<int> g_fired_count{0};
std::atomic<u64> g_fired_order[8]{};

void record_fire(void* ctx) {
    const auto id = reinterpret_cast<u64>(ctx);
    const auto index = g_fired_count.fetch_add(1, std::memory_order_acq_rel);
    if (index < 8) {
        g_fired_order[index] = id;
    }
}
}  // namespace

void reset_trace() {
    g_fired_count.store(0, std::memory_order_release);
    for (auto& item : g_fired_order) {
        item = 0;
    }
}

void test_advance_no_callbacks() {
    VirtualScheduler s{RunMode::Deterministic};
    WRINKLE_CHECK_EQ(s.now(), 0u);
    WRINKLE_CHECK(s.advance(16).has_value());
    WRINKLE_CHECK_EQ(s.now(), 16u);
    WRINKLE_CHECK_EQ(s.fired_count(), 0u);
}

void test_callbacks_fire_in_time_order() {
    reset_trace();
    VirtualScheduler s{RunMode::Deterministic};
    // 三个回调分别排在 now=20 / now=10 / now=30；验证按时间顺序触发
    const auto id_a = s.schedule(20, record_fire, reinterpret_cast<void*>(1));
    const auto id_b = s.schedule(10, record_fire, reinterpret_cast<void*>(2));
    const auto id_c = s.schedule(30, record_fire, reinterpret_cast<void*>(3));
    WRINKLE_CHECK(id_a != id_b);
    WRINKLE_CHECK(id_b != id_c);

    // advance 到 15：只触发 id_b
    WRINKLE_CHECK(s.advance(15).has_value());  // now=15
    WRINKLE_CHECK_EQ(s.fired_count(), 1u);
    // advance 到 25：触发 id_a
    WRINKLE_CHECK(s.advance(10).has_value());  // now=25
    WRINKLE_CHECK_EQ(s.fired_count(), 2u);
    // advance 到 35：触发 id_c
    WRINKLE_CHECK(s.advance(10).has_value());  // now=35
    WRINKLE_CHECK_EQ(s.fired_count(), 3u);

    WRINKLE_CHECK_EQ(g_fired_order[0], 2u);  // 排在 now=10
    WRINKLE_CHECK_EQ(g_fired_order[1], 1u);  // 排在 now=20
    WRINKLE_CHECK_EQ(g_fired_order[2], 3u);  // 排在 now=30
}

void test_past_time_fires_immediately() {
    reset_trace();
    VirtualScheduler s{RunMode::Deterministic};
    s.schedule(0, record_fire, reinterpret_cast<void*>(7));  // now=0 → 立即排到 now
    WRINKLE_CHECK_EQ(s.fired_count(), 0u);
    WRINKLE_CHECK(s.advance(1).has_value());  // 任何推进都应触发
    WRINKLE_CHECK_EQ(s.fired_count(), 1u);
    WRINKLE_CHECK_EQ(g_fired_order[0], 7u);
}

void test_cancel_prevents_firing() {
    reset_trace();
    VirtualScheduler s{RunMode::Deterministic};
    const auto id = s.schedule(10, record_fire, reinterpret_cast<void*>(9));
    WRINKLE_CHECK(s.cancel(id).has_value());
    WRINKLE_CHECK(s.advance(20).has_value());
    WRINKLE_CHECK_EQ(s.fired_count(), 0u);
}

void test_performance_mode_keeps_semantics() {
    reset_trace();
    VirtualScheduler s{RunMode::Performance};
    s.schedule(5, record_fire, reinterpret_cast<void*>(1));
    WRINKLE_CHECK(s.advance(10).has_value());
    WRINKLE_CHECK_EQ(s.fired_count(), 1u);
}

}  // namespace

int run_virtual_scheduler_suite() {
    test_advance_no_callbacks();
    test_callbacks_fire_in_time_order();
    test_past_time_fires_immediately();
    test_cancel_prevents_firing();
    test_performance_mode_keeps_semantics();
    return wrinkle::test::failure_counter();
}
