/* SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
 * SPDX-License-Identifier: MIT OR Apache-2.0
 *
 * 稳定 ABI 版本号。C ABI 头必须同时满足：
 *   1. 不含任何 C++ STL 类型
 *   2. 所有结构体带 size 字段与保留位，便于只增不改地演进
 *   3. 不依赖编译器/平台特有的类型宽度之外的东西
 */
#ifndef WRINKLE_ABI_VERSION_H
#define WRINKLE_ABI_VERSION_H

/* 主版本号变化 = 允许不兼容；次版本号变化 = 向后兼容地新增 */
#define WRINKLE_ABI_VERSION_MAJOR 0
#define WRINKLE_ABI_VERSION_MINOR 1
#define WRINKLE_ABI_VERSION ((WRINKLE_ABI_VERSION_MAJOR << 16) | WRINKLE_ABI_VERSION_MINOR)

#endif /* WRINKLE_ABI_VERSION_H */
