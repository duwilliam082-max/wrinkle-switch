/* SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
 * SPDX-License-Identifier: MIT OR Apache-2.0
 *
 * 插件 SDK 的稳定 C ABI。第三方可用任何编译器编译插件，无需与本仓库使用同一工具链。
 */
#ifndef WRINKLE_ABI_PLUGIN_H
#define WRINKLE_ABI_PLUGIN_H

#include <stdint.h>

#include "wrinkle/abi/version.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum WrinkleResult {
    WRINKLE_OK = 0,
    WRINKLE_ERR_INVALID_ARGUMENT = 1,
    WRINKLE_ERR_UNSUPPORTED = 2,
    WRINKLE_ERR_VERSION_MISMATCH = 3,
    WRINKLE_ERR_BUSY = 4,
    WRINKLE_ERR_INTERNAL = 5
} WrinkleResult;

typedef enum WrinkleCapability {
    WRINKLE_CAP_RENDER = 1u << 0,
    WRINKLE_CAP_AUDIO = 1u << 1,
    WRINKLE_CAP_INPUT = 1u << 2,
    WRINKLE_CAP_UI = 1u << 3,
    WRINKLE_CAP_TOOL = 1u << 4,
    WRINKLE_CAP_SCRIPT = 1u << 5
} WrinkleCapability;

/* 宿主侧能力表：插件通过它调用回模拟器内核，避免插件直接链接 core */
typedef struct WrinkleHost {
    uint32_t struct_size;
    uint32_t caps_mask;
    void* user_data;
    WrinkleResult (*log)(void* user_data, int level, const char* message);
    WrinkleResult (*submit_trace)(void* user_data, const void* bytes, uint32_t size);
} WrinkleHost;

typedef struct WrinklePluginDesc {
    uint32_t abi_version; /* 必须为 WRINKLE_ABI_VERSION */
    uint32_t struct_size; /* sizeof(WrinklePluginDesc)，用于向前兼容 */
    uint32_t caps;
    const char* name;
    const char* vendor;
    uint32_t reserved[4];
    WrinkleResult (*init)(const WrinkleHost* host, void** out_user);
    void (*shutdown)(void* user);
} WrinklePluginDesc;

/* 插件必须导出的唯一符号 */
WrinkleResult wrinkle_plugin_register(const WrinklePluginDesc** out_desc);

#ifdef __cplusplus
}
#endif

#endif /* WRINKLE_ABI_PLUGIN_H */
