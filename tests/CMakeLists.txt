# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0
#
# M1 阶段刻意不引入 GoogleTest：保持零外部依赖、可离线构建。
# 后续替换为 GoogleTest 时，只需改本文件，用例代码无需变动。

add_executable(wrinkle_tests
        unit/check.hpp
        unit/test_memory.cpp
        unit/test_platform.cpp
        unit/test_scheduler.cpp
        unit/test_page_table.cpp
        unit/test_virtual_scheduler.cpp
        unit/test_cpu_fixture.cpp
        unit/test_kernel.cpp
        unit/test_cpu_backend_interface.cpp
        unit/test_trace.cpp
        unit/test_gpu.cpp
        unit/test_shader_frontend.cpp
        unit/test_loader.cpp
        unit/test_vulkan_probe.cpp
        unit/test_vulkan_backend.cpp
        unit/test_blit_sampler.cpp
        unit/test_draw_raster.cpp)

target_include_directories(wrinkle_tests PRIVATE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>)

target_link_libraries(wrinkle_tests PRIVATE wrinkle_core_interface wrinkle_platform wrinkle_log wrinkle_cpu
        wrinkle_kernel wrinkle_hle wrinkle_gpu wrinkle_render_sw wrinkle_shader wrinkle_loader
        wrinkle_vulkan_probe wrinkle_blit_sampler wrinkle_draw_raster wrinkle_warnings)

if(WRINKLE_ENABLE_VULKAN)
    target_link_libraries(wrinkle_tests PRIVATE wrinkle_render_vk)
endif()

add_test(NAME wrinkle_unit_tests COMMAND wrinkle_tests)

# P2-1：集成验证（九帧黄金锚点、多线程/IPC/轨迹场景）从 app 输出提升为 ctest 断言。
add_executable(wrinkle_integration_tests
        unit/check.hpp
        integration/test_smoke_scenarios.cpp)
target_include_directories(wrinkle_integration_tests PRIVATE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>)
target_link_libraries(wrinkle_integration_tests PRIVATE wrinkle_smoke_scenarios wrinkle_warnings)
add_test(NAME wrinkle_integration_tests COMMAND wrinkle_integration_tests)
