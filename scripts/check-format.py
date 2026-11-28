#!/usr/bin/env python3
"""SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
SPDX-License-Identifier: MIT OR Apache-2.0

clang-format 门禁（P1-4a）：只检查**改动的 .cpp/.hpp**，不做全仓 reformat
（红线见 docs/remediation-plan.md §3 P1-4：15,550 行全量 diff 会淹没 review）。

改动文件来源（有 VCS 时）：
    git diff --name-only <base> -- '*.cpp' '*.hpp'   已跟踪改动
    + git status --short 的未跟踪新增源码
无 git 或需要显式指定时用 --files。

工具策略（诚实降级，不静默）：
    * clang-format 缺失 → 默认 [SKIP]（本地友好，退出 0，打印安装指引）；
    * --require-tool（CI 用）→ 缺失即 FAIL 退出 1。CI 会先
      `pip install clang-format==18.1.8`（固定版本），因此"缺失"在 CI 上
      意味着安装失败，必须红，不允许门禁空转。

用法:
    python scripts/check-format.py                       # 相对 HEAD 的改动
    python scripts/check-format.py --base origin/main    # PR 场景
    python scripts/check-format.py --files a.cpp b.hpp   # 显式清单（无 git/离线）
    python scripts/check-format.py --require-tool        # CI：工具缺失即失败
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys

PINNED_INSTALL = "pip install clang-format==18.1.8"


def repo_root() -> str:
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def changed_files(base: str, root: str, require_base: bool = False) -> list[str]:
    """已跟踪改动 + 未跟踪新增的 .cpp/.hpp。

    require_base=True（CI --require-tool）：base 无效即抛 RuntimeError ——
    门禁不允许把 "diff 失败" 静默降级成 "没有改动文件" 而空转（审计 P1-1）。
    本地默认模式仍可 WARN 降级，用 status 里的未跟踪源码兜底。
    """
    files: list[str] = []
    diff = subprocess.run(["git", "diff", "--name-only", base, "--", "*.cpp", "*.hpp"],
                          cwd=root, capture_output=True, text=True)
    if diff.returncode != 0:
        detail = (diff.stderr or "").strip().splitlines()
        reason = f"git diff {base} 失败" + (f"：{detail[0]}" if detail else "")
        if require_base:
            raise RuntimeError(reason)
        print(f"[WARN] {reason}；仅用 status 兜底")
    files.extend(line for line in diff.stdout.splitlines() if line)
    status = subprocess.run(["git", "status", "--short"], cwd=root,
                            capture_output=True, text=True)
    if status.returncode == 0:
        for line in status.stdout.splitlines():
            if line.startswith("??"):
                candidate = line[3:].strip().strip('"')
                if candidate.endswith((".cpp", ".hpp")):
                    files.append(candidate)
    return sorted(set(files))


def main() -> int:
    parser = argparse.ArgumentParser(description="Wrinkle26 clang-format gate (P1-4a)")
    parser.add_argument("--base", default="HEAD",
                        help="git diff 的基线（默认 HEAD = 当前未提交改动）")
    parser.add_argument("--files", nargs="*",
                        help="显式文件清单（无 git / 离线场景）")
    parser.add_argument("--require-tool", action="store_true",
                        help="工具缺失即失败（CI 用；本地默认 SKIP）")
    args = parser.parse_args()

    root = repo_root()
    tool = shutil.which("clang-format")
    if tool is None:
        message = f"clang-format 不可用；固定版本安装：{PINNED_INSTALL}"
        if args.require_tool:
            print(f"FAIL  {message}")
            return 1
        print(f"[SKIP] {message}")
        return 0

    if args.files is not None:
        files = list(args.files)
    elif shutil.which("git") is not None:
        try:
            files = changed_files(args.base, root, require_base=args.require_tool)
        except RuntimeError as exc:
            print(f"FAIL  {exc} —— 格式门禁不允许在 base 不可用时静默跳过（审计 P1-1）")
            return 1
    else:
        print("[SKIP] 无 git 且未提供 --files；无可检查对象")
        return 0

    files = sorted(f.replace("\\", "/") for f in set(files)
                   if f.endswith((".cpp", ".hpp"))
                   and os.path.isfile(os.path.join(root, f)))
    if not files:
        print("[SKIP] 无改动的 .cpp/.hpp 文件")
        return 0

    nonconforming = 0
    for name in files:
        proc = subprocess.run(
            [tool, "--dry-run", "-Werror", "--style=file", name],
            cwd=root, capture_output=True, text=True)
        if proc.returncode != 0:
            nonconforming += 1
            print(f"FAIL  {name} 不符合 .clang-format")
            for line in proc.stderr.splitlines()[:4]:
                print(f"      {line}")

    print(f"\ncheck-format: {nonconforming} 个文件不合规（共检查 {len(files)} 个）")
    return 1 if nonconforming else 0


if __name__ == "__main__":
    sys.exit(main())
