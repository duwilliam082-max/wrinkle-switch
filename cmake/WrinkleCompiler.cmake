# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0
#
# C++ 标准选择与编译选项：优先 C++26，自动降级到 C++23，并提供 Tier-2 特性的 feature-test 宏开关。

include(CheckCXXSourceCompiles)
include(CheckIncludeFileCXX)

function(wrinkle_select_cxx_standard)
    set(WRINKLE_CXX_STANDARD "" CACHE STRING "Force a specific C++ standard (26 or 23). Empty = auto-detect")

    if(WRINKLE_CXX_STANDARD STREQUAL "")
        # 探测 -std=c++26 是否可用（check_cxx_source_compiles 会沿用当前作用域的 CMAKE_CXX_STANDARD）
        set(CMAKE_CXX_STANDARD 26)
        check_cxx_source_compiles("int main() { return 0; }" WRINKLE_HAS_CXX26)
        if(WRINKLE_HAS_CXX26)
            set(WRINKLE_CXX_STANDARD 26)
        else()
            set(CMAKE_CXX_STANDARD 23)
            check_cxx_source_compiles("int main() { return 0; }" WRINKLE_HAS_CXX23)
            set(WRINKLE_CXX_STANDARD 23)
            message(STATUS "[wrinkle] C++26 unavailable, falling back to C++23 (Tier-B features disabled)")
        endif()
    endif()

    set(CMAKE_CXX_STANDARD ${WRINKLE_CXX_STANDARD} PARENT_SCOPE)
    set(CMAKE_CXX_STANDARD_REQUIRED ON PARENT_SCOPE)
    set(CMAKE_CXX_EXTENSIONS OFF PARENT_SCOPE)

    # Tier-B：仅在真正可用时才启用的 C++26 特性开关
    set(CMAKE_CXX_STANDARD ${WRINKLE_CXX_STANDARD})
    check_include_file_cxx("simd" WRINKLE_HAVE_LIB_SIMD_HEADER)
    if(WRINKLE_HAVE_LIB_SIMD_HEADER)
        check_cxx_source_compiles([=[
            #include <simd>
            #include <algorithm>
            int main() {
                std::simd::native_simd<int> v(1);
                return std::simd::reduce(v) == 1 ? 0 : 1;
            }
        ]=] WRINKLE_HAVE_STD_SIMD)
    endif()

    # 回传给调用方作用域，供 wrinkle_apply_common_options 使用
    set(WRINKLE_CXX_STANDARD ${WRINKLE_CXX_STANDARD} PARENT_SCOPE)
    set(WRINKLE_HAVE_LIB_SIMD_HEADER ${WRINKLE_HAVE_LIB_SIMD_HEADER} PARENT_SCOPE)
    set(WRINKLE_HAVE_STD_SIMD ${WRINKLE_HAVE_STD_SIMD} PARENT_SCOPE)

    message(STATUS "[wrinkle] C++ standard      : ${WRINKLE_CXX_STANDARD}")
    message(STATUS "[wrinkle] std::simd usable  : ${WRINKLE_HAVE_STD_SIMD}")
endfunction()

function(wrinkle_apply_common_options target)
    if(MSVC)
        target_compile_options(${target} INTERFACE /W4 /permissive- /Zc:preprocessor)
        target_compile_definitions(${target} INTERFACE _CRT_SECURE_NO_WARNINGS=1)
    else()
        target_compile_options(${target} INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    endif()

    target_compile_features(${target} INTERFACE cxx_std_23)

    # Tier-B 开关暴露给源码，源码侧再用 <=feature-test 宏做二次判断
    if(WRINKLE_ENABLE_SIMD AND WRINKLE_HAVE_STD_SIMD)
        target_compile_definitions(${target} INTERFACE WRINKLE_ENABLE_STD_SIMD=1)
    endif()

    if(WRINKLE_CXX_STANDARD GREATER_EQUAL 26)
        target_compile_definitions(${target} INTERFACE WRINKLE_TARGET_CXX26=1)
    endif()
endfunction()
