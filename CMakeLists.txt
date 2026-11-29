cmake_minimum_required(VERSION 3.31 FATAL_ERROR)

include(cmake/WrinkleCompiler.cmake)

project(wrinkle26
        VERSION 0.1.0
        DESCRIPTION "Wrinkle26 - C++26 Switch emulator platform (M1 skeleton)"
        HOMEPAGE_URL "https://example.invalid/wrinkle26"
        LANGUAGES CXX)

wrinkle_select_cxx_standard()          # 定义在 cmake/WrinkleCompiler.cmake：优先 C++26，自动降级 C++23

option(WRINKLE_BUILD_TESTS "Build unit tests" ON)
option(WRINKLE_BUILD_BENCH "Build micro benchmarks" ON)
option(WRINKLE_BUILD_TOOLS "Build developer tools (smoke app)" ON)
option(WRINKLE_ENABLE_SIMD "Enable std::simd data-plane paths if available" ON)

if(WRINKLE_SANITIZER)
    string(REPLACE "," ";" WRINKLE_SANITIZER_LIST "${WRINKLE_SANITIZER}")
    set(WRINKLE_APPLIED_SANITIZERS "")
    foreach(item IN LISTS WRINKLE_SANITIZER_LIST)
        if(MSVC)
            if(item STREQUAL "asan")
                add_compile_options(/fsanitize=address)
                add_link_options(/fsanitize=address)
                list(APPEND WRINKLE_APPLIED_SANITIZERS "address")
            else()
                message(WARNING "[wrinkle] MSVC 不支持 '${item}' sanitizer，跳过")
            endif()
        else()
            include(CheckCXXCompilerFlag)
            string(TOUPPER "${item}" item_upper)
            check_cxx_compiler_flag("-fsanitize=${item}" WRINKLE_SUPPORTS_${item_upper})
            if(WRINKLE_SUPPORTS_${item_upper})
                add_compile_options("-fsanitize=${item}")
                add_link_options("-fsanitize=${item}")
                list(APPEND WRINKLE_APPLIED_SANITIZERS "${item}")
            else()
                message(WARNING "[wrinkle] 当前工具链不支持 '${item}' sanitizer，跳过（CI 的 Linux/macOS job 会启用）")
            endif()
        endif()
    endforeach()

    if(WRINKLE_APPLIED_SANITIZERS)
        add_compile_options(-fno-omit-frame-pointer -g)
        message(STATUS "[wrinkle] sanitizers: ${WRINKLE_APPLIED_SANITIZERS}")
    endif()
endif()

# ---------------------------------------------------------------- 行覆盖率插桩（G3）
# 零外部依赖：GCC/Clang 自带 --coverage 与 gcov；由 scripts/coverage.py 汇总。
# 仅 coverage preset 开启；-O0 保证行号与源码一一对应（不因优化合并/删除行）。
option(WRINKLE_COVERAGE "Instrument GCC/Clang targets with --coverage for line coverage" OFF)
if(WRINKLE_COVERAGE)
    if(MSVC)
        message(FATAL_ERROR "[wrinkle] WRINKLE_COVERAGE requires GCC/Clang; MSVC is unsupported")
    endif()
    if(WRINKLE_SANITIZER)
        message(WARNING "[wrinkle] coverage + sanitizer 组合未验证；建议分别运行")
    endif()
    add_compile_options(-O0 -g --coverage)
    add_link_options(--coverage)
    message(STATUS "[wrinkle] line coverage instrumentation: ON")
endif()

# ---------------------------------------------------------------- Vulkan 依赖接入（ADR 0008 / R1.2）
# 默认 OFF：本机开发头缺失、CI 无 GPU 保障，且构建确定性要求不受网络影响。
# 启用时必须显式提供**经上游核实并固定**的 tag（不内置任何未经核实的版本号）。
option(WRINKLE_ENABLE_VULKAN "Fetch Vulkan-Headers and build the offscreen Vulkan backend" OFF)
# 默认值经 2026-11-05 `git ls-remote --tags` 核实：v1.4.321 / vulkan-sdk-1.4.321.0
# 的不可变 commit，与本机 loader 1.4.321 匹配；用 hash 而非可移动 tag 固定。
set(WRINKLE_VULKAN_HEADERS_TAG "2cd90f9d20df57eac214c148f3aed885372ddcfe" CACHE STRING
        "Pinned Vulkan-Headers commit (verified upstream 2026-11-05)")
if(WRINKLE_ENABLE_VULKAN)
    if(WRINKLE_VULKAN_HEADERS_TAG STREQUAL "")
        message(FATAL_ERROR "[wrinkle] WRINKLE_ENABLE_VULKAN requires WRINKLE_VULKAN_HEADERS_TAG "
                            "(pinned upstream commit; verify with git ls-remote --tags first)")
    endif()
    # P1-8 供应链确定性 / 离线构建：
    # 设置 FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS 指向**与该固定 commit 一致**的本地
    # 源码树即可完全跳过网络（CI 断网、隔离网络、可复现构建）。调用方负责内容一致性；
    # 这里校验目录形态，避免拼写错误导致静默使用别的头。
    # 注意：FetchContent 会把该 cache 变量预声明为**空值**，因此必须判非空，
    # 不能用 if(DEFINED ...)，否则常规联网配置会被误判为离线覆盖而失败。
    if(NOT "${FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS}" STREQUAL "")
        if(NOT EXISTS "${FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS}/include/vulkan/vulkan_core.h")
            message(FATAL_ERROR "[wrinkle] FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS points to an "
                                "incomplete Vulkan-Headers tree: "
                                "${FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS}")
        endif()
        message(STATUS "[wrinkle] Vulkan-Headers offline override: "
                       "${FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS} (network fetch skipped)")
    else()
        message(STATUS "[wrinkle] Vulkan-Headers: first configure fetches GitHub "
                       "(GIT_TAG ${WRINKLE_VULKAN_HEADERS_TAG}); for offline builds set "
                       "FETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS to a matching source tree")
    endif()
    include(FetchContent)
    FetchContent_Declare(vulkan_headers
            GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
            GIT_TAG ${WRINKLE_VULKAN_HEADERS_TAG})
    FetchContent_MakeAvailable(vulkan_headers)
    message(STATUS "[wrinkle] Vulkan-Headers pinned: ${WRINKLE_VULKAN_HEADERS_TAG}")
endif()

# ---------------------------------------------------------------- 公共编译属性
add_library(wrinkle_warnings INTERFACE)
wrinkle_apply_common_options(wrinkle_warnings)

# ---------------------------------------------------------------- 接口层（头文件）
add_library(wrinkle_core_interface INTERFACE)
target_include_directories(wrinkle_core_interface INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)
target_link_libraries(wrinkle_core_interface INTERFACE wrinkle_warnings)

# ---------------------------------------------------------------- 平台抽象层
add_library(wrinkle_platform STATIC
        src/platform/file.cpp
        src/platform/time.cpp)
target_include_directories(wrinkle_platform PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_platform PUBLIC wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- 日志
add_library(wrinkle_log STATIC src/core/log/log.cpp)
target_include_directories(wrinkle_log PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_log PUBLIC wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- CPU（M2-A）
# AArch64 子集解释器 + CPU 后端 + 指令 fixture 框架。
# 依赖方向：wrinkle_cpu 只依赖 core/interface，不依赖任何平台层，因此未来可以被
# 插件侧（dynarmic / 自研 JIT）复用或替换。
add_library(wrinkle_cpu STATIC
        src/core/cpu/cpu.cpp
        src/core/cpu/aarch64_interpreter.cpp
        src/core/cpu/fixture.cpp)
target_include_directories(wrinkle_cpu PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_cpu PUBLIC wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- Trace（M2.5，M3 起独立成库）
# GPU 与内核共用 Record/Replay/Trace 工具链；拆库以保持"gpu 不依赖 kernel"的架构约束。
add_library(wrinkle_trace STATIC src/core/kernel/trace.cpp)
target_include_directories(wrinkle_trace PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_trace PUBLIC wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- 内核（M2-B V0）
# 线程/事件/句柄表/SVC 分发 + 确定性调度循环 + 统一分发表 + 服务注册表。
# 依赖方向：kernel → cpu（单向）；trace 为独立工具库（kernel 不再独占）。
add_library(wrinkle_kernel STATIC
        src/core/kernel/kernel.cpp
        src/core/kernel/service_registry.cpp)
target_include_directories(wrinkle_kernel PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_kernel PUBLIC wrinkle_cpu wrinkle_trace wrinkle_warnings)

# ---------------------------------------------------------------- HLE 服务（M2-B 切片三）
# 真实 HLE 服务骨架：业务逻辑活在 kernel 之外，仅通过 ServiceRegistry 数据表注册，
# 内核因此不持有任何具体服务逻辑（project-plan.md 模块边界约束）。
# 依赖方向：hle → kernel（单向：服务实现依赖内核接口与 IPC 封送）。
add_library(wrinkle_hle STATIC
        src/core/hle/time_service.cpp)
target_include_directories(wrinkle_hle PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_hle PUBLIC wrinkle_kernel wrinkle_warnings)

# ---------------------------------------------------------------- RHI（M3，命令类型层）
# 纯头文件层：渲染级命令 POD 与表面描述。GPU 前端与渲染后端共享的契约。
add_library(wrinkle_rhi INTERFACE)
target_include_directories(wrinkle_rhi INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_rhi INTERFACE wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- GPU 前端（M3）
# pushbuffer 命令处理器 + Fermi2D 引擎 + 显存。依赖方向：gpu → rhi/trace（不依赖 kernel）。
add_library(wrinkle_gpu STATIC
        src/core/gpu/gpu_memory.cpp
        src/core/gpu/fermi_2d.cpp
        src/core/gpu/maxwell_3d.cpp
        src/core/gpu/gpu.cpp
        src/core/gpu/texture/swizzle.cpp)
target_include_directories(wrinkle_gpu PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_gpu PUBLIC wrinkle_core_interface wrinkle_rhi wrinkle_trace
        wrinkle_warnings)

# ---------------------------------------------------------------- 软件渲染后端（M3 v0）
# 确定性软件实现：在 gpu::Memory 上执行 RHI 命令，输出可哈希（CI 可运行）。
add_library(wrinkle_render_sw STATIC src/backend/render_software.cpp)
target_include_directories(wrinkle_render_sw PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_render_sw PUBLIC wrinkle_gpu wrinkle_rhi wrinkle_shader
        wrinkle_blit_sampler wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- Blit 采样纯函数（无 GPU 依赖）
# 与 SoftwareBackend::execute_blit_ 同式，供 Vulkan 后端与单元测试共用；
# 使 Blit 语义在纯软件/CI 构建里也能做黄金对照（设备路径受阻时的验证补偿）。
add_library(wrinkle_blit_sampler STATIC src/backend/blit_sampler.cpp)
target_include_directories(wrinkle_blit_sampler PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_blit_sampler PUBLIC wrinkle_gpu wrinkle_rhi
        wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- DrawTriangles 结果纯函数（M-A3，无 GPU 依赖）
# 复用同一个 SoftwareBackend 计算像素，Vulkan 后端与单元测试共用 → 零语义分叉；
# 软件后端本身零改动，冒烟九帧哈希锚点不受影响。
add_library(wrinkle_draw_raster STATIC src/backend/draw_raster.cpp)
target_include_directories(wrinkle_draw_raster PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_draw_raster PUBLIC wrinkle_render_sw wrinkle_gpu wrinkle_rhi
        wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- Vulkan 离屏后端（ADR 0008 / R1.2 Step 1）
# 仅 WRINKLE_ENABLE_VULKAN=ON 时编译：默认构建保持零外部依赖、CI 不受网络/GPU 影响。
if(WRINKLE_ENABLE_VULKAN)
    add_library(wrinkle_render_vk STATIC src/backend/render_vulkan.cpp)
    target_include_directories(wrinkle_render_vk PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(wrinkle_render_vk PUBLIC wrinkle_gpu wrinkle_rhi
            wrinkle_blit_sampler wrinkle_draw_raster wrinkle_vulkan_probe
            wrinkle_core_interface Vulkan::Headers
            wrinkle_warnings ${CMAKE_DL_LIBS})
    target_compile_definitions(wrinkle_render_vk PUBLIC WRINKLE_HAS_VULKAN=1)
endif()

# ---------------------------------------------------------------- Vulkan 设备就绪自检（R1.2 Step 0）
# 零外部依赖：动态加载系统 loader，不要求 Vulkan-Headers；CI 无设备时优雅降级。
add_library(wrinkle_vulkan_probe STATIC src/backend/vulkan_probe.cpp)
target_include_directories(wrinkle_vulkan_probe PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_vulkan_probe PUBLIC wrinkle_core_interface wrinkle_warnings
        ${CMAKE_DL_LIBS})

# ---------------------------------------------------------------- 着色器前端（M3 骨架）
# Maxwell ISA 译码表 + 最小 IR。表驱动、零外部依赖。
add_library(wrinkle_shader STATIC
        src/shader/frontend.cpp
        src/shader/interp.cpp)
target_include_directories(wrinkle_shader PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(wrinkle_shader PUBLIC wrinkle_core_interface wrinkle_warnings)

# ---------------------------------------------------------------- Loader/Crypto 接缝（M3，用户自持资产）
# prod.keys / 固件目录的结构化只读导入。密钥值只驻留内存，绝不内联/入库/入日志
# （docs/m3-user-assets.md 合规红线）。依赖方向：loader → platform（文件 IO）。
add_library(wrinkle_loader STATIC
        src/core/loader/key_vault.cpp
        src/core/loader/firmware_catalog.cpp
        src/core/loader/nro.cpp
        src/core/loader/nro_program.cpp)
target_include_directories(wrinkle_loader PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
# G1.4：装载闭环需 Kernel（进程域/区域登记）。依赖方向 loader → kernel（无环）。
target_link_libraries(wrinkle_loader PUBLIC wrinkle_core_interface wrinkle_platform wrinkle_kernel
        wrinkle_warnings)

# ---------------------------------------------------------------- 示例：可运行的 headless smoke 应用
if(WRINKLE_BUILD_TOOLS)
    # P2-1：场景实现独立成库，app 薄驱动与集成测试共用同一份场景代码。
    add_library(wrinkle_smoke_scenarios STATIC src/app/smoke_scenarios.cpp)
    target_include_directories(wrinkle_smoke_scenarios PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(wrinkle_smoke_scenarios PUBLIC wrinkle_core_interface wrinkle_platform
            wrinkle_log wrinkle_cpu wrinkle_kernel wrinkle_hle wrinkle_gpu wrinkle_render_sw
            wrinkle_shader wrinkle_warnings)

    add_executable(wrinkle_smoke src/app/main.cpp)
    target_link_libraries(wrinkle_smoke PRIVATE wrinkle_smoke_scenarios)

    # M2.5 轨迹 Differ CLI：比对两份 trace 文件，报首次分叉点。
    add_executable(wrinkle_trace_diff tools/trace_diff/main.cpp)
    target_include_directories(wrinkle_trace_diff PRIVATE
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(wrinkle_trace_diff PRIVATE wrinkle_kernel wrinkle_warnings)

    # M3 资产自检 CLI：校验用户自持 prod.keys/固件目录，只输出非敏感元数据。
    add_executable(wrinkle_keys tools/keys_check/main.cpp)
    target_include_directories(wrinkle_keys PRIVATE
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(wrinkle_keys PRIVATE wrinkle_loader wrinkle_warnings)

    # R1.2 Step 0：设备就绪自检 CLI（ADR 0008 的降级判据）。
    add_executable(wrinkle_vulkan_probe_cli tools/vulkan_probe/main.cpp)
    target_include_directories(wrinkle_vulkan_probe_cli PRIVATE
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(wrinkle_vulkan_probe_cli PRIVATE wrinkle_vulkan_probe wrinkle_warnings)
endif()

# ---------------------------------------------------------------- 测试与基准
if(WRINKLE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(WRINKLE_BUILD_BENCH)
    add_subdirectory(bench)
endif()

# ---------------------------------------------------------------- 安装规则（供插件 SDK 使用）
install(DIRECTORY include/ DESTINATION include)
install(TARGETS wrinkle_platform wrinkle_log wrinkle_cpu ARCHIVE DESTINATION lib)
