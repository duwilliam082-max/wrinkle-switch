#!/usr/bin/env python3
"""SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
SPDX-License-Identifier: MIT OR Apache-2.0

架构门禁（P1-3）：模块单向依赖的可执行检查（CI 阻断）。

规则依据 docs/remediation-plan.md §3 P1-3。判定口径：CMake target 依赖是权威；
本脚本用文本扫描 `#include "..."` 近似实现，并把既存的「接口数据结构复用」
登记为白名单（例外精确到 文件 × 具体 include 路径，白名单之外仍按规则拒绝）：

  1. src/core/kernel/** 不得 include backend/ shader/ core/cpu/
     例外: src/core/kernel/thread.hpp -> core/cpu/registers.hpp（纯 POD 寄存器结构）
  2. src/core/gpu/**    不得 include backend/ core/kernel/
     例外: src/core/gpu/gpu.hpp -> core/kernel/trace.hpp（trace 已独立成 wrinkle_trace
     库，gpu 不链接 kernel；目录前缀相同但 target 依赖合法）
  3. src/shader/**      不得 include core/gpu/ core/kernel/ backend/
  4. src/core/**        不得 include backend/（对 1/2 的超集，双保险）
  5. 任何 CMakeLists.txt 不得引用 third_party/reference（参考源码绝不入构建）

范围：src/ 下的 .hpp/.cpp（tests/bench/tools 不受模块规则约束）。

用法:
    python scripts/check-arch.py [根目录，默认为仓库根]

负向验证（清单验收要求，必做）:
    临时在 src/core/gpu/gpu.cpp 注入 #include "backend/render_software.hpp"
    → 本脚本必须退出 1 并给出 文件:行号 与违反的规则；移除后退出 0。
"""

from __future__ import annotations

import os
import re
import sys

INCLUDE_RE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.MULTILINE)

# (源码目录前缀, [(禁止的 include 前缀, {例外文件: {允许的 include}}), ...])
RULES: list[tuple[str, list[tuple[str, dict[str, frozenset[str]]]]]] = [
    ("src/core/kernel", [
        ("backend/", {}),
        ("shader/", {}),
        ("core/cpu/", {
            "src/core/kernel/thread.hpp": frozenset({"core/cpu/registers.hpp"}),
        }),
    ]),
    ("src/core/gpu", [
        ("backend/", {}),
        ("core/kernel/", {
            "src/core/gpu/gpu.hpp": frozenset({"core/kernel/trace.hpp"}),
        }),
    ]),
    ("src/shader", [
        ("core/gpu/", {}),
        ("core/kernel/", {}),
        ("backend/", {}),
    ]),
    ("src/core", [
        ("backend/", {}),
    ]),
]

CMAKE_BANNED = "third_party/reference"

EXCLUDED_DIRS = {".git", "build", "out", ".cache", "third_party", "__pycache__"}
SOURCE_SUFFIXES = (".hpp", ".cpp")


def iter_files(root: str):
    for current, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d not in EXCLUDED_DIRS]
        for name in files:
            yield os.path.join(current, name)


def main(argv: list[str]) -> int:
    root = argv[1] if len(argv) > 1 else \
        os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    findings: list[str] = []
    for path in iter_files(root):
        relative = os.path.relpath(path, root).replace("\\", "/")
        try:
            with open(path, encoding="utf-8") as handle:
                text = handle.read()
        except (OSError, UnicodeDecodeError):
            # 非文本/不可读文件不参与架构检查（资产类由 scan-assets.py 负责）。
            continue

        if relative.endswith("CMakeLists.txt"):
            if CMAKE_BANNED in text:
                findings.append(
                    f"{relative}: 引用了 {CMAKE_BANNED}（参考源码禁止入构建）")
            continue

        if not relative.startswith("src/") or not relative.endswith(SOURCE_SUFFIXES):
            continue

        for match in INCLUDE_RE.finditer(text):
            include = match.group(1)
            line = text.count("\n", 0, match.start()) + 1
            for directory, forbidden in RULES:
                if not relative.startswith(directory + "/"):
                    continue
                for prefix, exceptions in forbidden:
                    if not include.startswith(prefix):
                        continue
                    if include in exceptions.get(relative, frozenset()):
                        continue  # 白名单例外：接口数据结构复用，target 依赖合法
                    findings.append(
                        f"{relative}:{line}: include \"{include}\" 违反单向依赖"
                        f"（{directory} 不得依赖 {prefix.rstrip('/')}）")

    for message in findings:
        print(f"FAIL  {message}")
    print(f"\ncheck-arch: {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
