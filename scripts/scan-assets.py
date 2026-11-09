#!/usr/bin/env python3
"""SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
SPDX-License-Identifier: MIT OR Apache-2.0

实体资产扫描（CI 阻断门禁）。用于防止两类东西入库：

  1. 版权资产 —— 密钥、固件、游戏镜像、系统档案等；
  2. 厂商数据的内嵌形式 —— 参考实现里有 73,436 行是把字体/系统档案写成 C++ 数组，
     本项目严禁这种做法（见 docs/yuzu-analysis.md §6.3）。

用法:
    python scripts/scan-assets.py [根目录，默认为仓库根]
"""

from __future__ import annotations

import os
import re
import sys

BANNED_EXTENSIONS = {
    ".keys", ".prodinfo", ".nsp", ".xci", ".nca", ".ncz", ".xcx",
    ".romfs", ".xcz", ".pfs0", ".hfs0", ".cia", ".3ds", ".cia",
}

# 源码中出现超长数组字面量，通常意味着"把数据编进了代码"
ARRAY_LITERAL_RE = re.compile(r"\{(?:\s*0x[0-9a-fA-F]+\s*,){64,}", re.MULTILINE)

SIZE_LIMIT_BYTES = 512 * 1024  # 单个文件 > 512KB 需人工确认
ARRAY_LIMIT_LINES = 400        # 单个 .cpp 中疑似数据表超过 400 行即告警

EXCLUDED_DIRS = {".git", "build", "out", ".cache", "third_party", "node_modules", "__pycache__"}

# 构建目录的常见变体（build-release / build-debug / cmake-build-* 等）：
# 精确名匹配会漏掉它们，导致产物二进制被当成"可疑大文件"刷屏。
EXCLUDED_DIR_PREFIXES = ("build", "cmake-build", "out")


def iter_files(root: str):
    for current, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs
                   if d not in EXCLUDED_DIRS and not d.startswith(EXCLUDED_DIR_PREFIXES)]
        for name in files:
            yield os.path.join(current, name)


def main(argv: list[str]) -> int:
    root = argv[1] if len(argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    findings: list[str] = []

    for path in iter_files(root):
        relative = os.path.relpath(path, root)

        _, extension = os.path.splitext(path)
        if extension.lower() in BANNED_EXTENSIONS:
            findings.append(f"禁止的资产类型: {relative}")
            continue

        try:
            size = os.path.getsize(path)
        except OSError:
            continue

        if size > SIZE_LIMIT_BYTES:
            findings.append(f"文件过大 ({size} bytes，需人工确认): {relative}")
            continue

        if extension.lower() not in {".c", ".cc", ".cpp", ".h", ".hpp"}:
            continue

        try:
            with open(path, encoding="utf-8", errors="ignore") as handle:
                text = handle.read()
        except OSError:
            continue

        matches = list(ARRAY_LITERAL_RE.finditer(text))
        if not matches:
            continue

        total_array_lines = sum(text.count("\n", m.start(), m.end()) for m in matches)
        if total_array_lines > ARRAY_LIMIT_LINES:
            findings.append(
                f"疑似内嵌数据表 ({total_array_lines} 行): {relative} "
                f"—— 请改为运行时从用户提供的资产加载"
            )

    for message in findings:
        print(f"FAIL  {message}")

    print(f"\nscan-assets: {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
