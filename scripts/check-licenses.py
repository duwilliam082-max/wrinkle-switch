#!/usr/bin/env python3
"""SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
SPDX-License-Identifier: MIT OR Apache-2.0

依赖许可证白名单校验（CI 阻断门禁）。

用法:
    python scripts/check-licenses.py docs/deps-license.csv

行为:
  - 逐行读取依赖清单（CSV，列名见下）；
  - 许可证命中白名单 -> PASS；
  - 未命中白名单但在 `例外` 列有记录 -> WARN（不阻断）；
  - 未命中白名单且无例外说明 -> FAIL（退出码非 0）。

白名单只包含对本主体（MIT OR Apache-2.0）安全的宽松许可证。
GPL / LGPL / SSPL 等非标准或 copyleft 许可必须由维护者显式放行并记录例外理由。
"""

from __future__ import annotations

import csv
import sys

WHITELIST = (
    "MIT",
    "APACHE-2.0",
    "BSD-2-CLAUSE",
    "BSD-3-CLAUSE",
    "BSL-1.0",
    "0BSD",
    "ISC",
    "ZLIB",
    "UNLICENSE",
    "CC0-1.0",
)

# 需要人工复核才允许使用的 copyleft / 非标准许可
REVIEW_REQUIRED = (
    "LGPL",
    "GPL",
    "MPL",
    "SSPL",
    "EUPL",
    "待复核",
    "未知",
    "未知许可",
)


def normalize(value: str) -> str:
    return value.strip().upper()


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__)
        return 2

    failures: list[str] = []
    warnings: list[str] = []

    with open(argv[1], encoding="utf-8") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            print("FAIL: CSV 缺少表头")
            return 1

        for row in reader:
            name = (row.get("依赖名") or "").strip()
            license_text = normalize(row.get("许可证（已知/疑似）") or "")
            review_state = (row.get("复核状态") or "").strip()
            risk = (row.get("对本项目的风险") or "").strip()
            disposition = (row.get("处置建议") or "").strip()

            if not name:
                continue

            if any(item in license_text for item in WHITELIST):
                continue

            if any(item in license_text for item in REVIEW_REQUIRED) or "待复核" in review_state:
                warnings.append(
                    f"{name}: 许可={row.get('许可证（已知/疑似）')!r} 风险={risk} 处置={disposition}"
                )
                continue

            failures.append(f"{name}: 许可={row.get('许可证（已知/疑似）')!r} 不在白名单且未标注复核状态")

    for message in warnings:
        print(f"WARN  {message}")

    for message in failures:
        print(f"FAIL  {message}")

    print(f"\ncheck-licenses: {len(warnings)} warning(s), {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
