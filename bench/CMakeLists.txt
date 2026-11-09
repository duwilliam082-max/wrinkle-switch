# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0
#
# 微型基准：保持零依赖。每个可执行文件只含一个 main()。

# 复用一份公共编译设置
function(wrinkle_add_bench target source)
    add_executable(${target} ${source})
    target_include_directories(${target} PRIVATE
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../src>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>)
    target_link_libraries(${target} PRIVATE wrinkle_core_interface wrinkle_platform wrinkle_cpu wrinkle_warnings)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

wrinkle_add_bench(wrinkle_bench_memory bench_memory.cpp)
wrinkle_add_bench(wrinkle_bench_page_table bench_page_table.cpp)
wrinkle_add_bench(wrinkle_bench_scheduler bench_scheduler.cpp)
wrinkle_add_bench(wrinkle_bench_cpu bench_cpu.cpp)

# CPU 基准的预算阈值按构建类型区分：Debug（含 sanitizer）下解释器会慢一个量级。
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    target_compile_definitions(wrinkle_bench_cpu PRIVATE WRINKLE_CPU_BENCH_BUDGET_NS=2000.0)
else()
    target_compile_definitions(wrinkle_bench_cpu PRIVATE WRINKLE_CPU_BENCH_BUDGET_NS=50.0)
endif()
