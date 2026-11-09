#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0
#
# Wrinkle26 一键验收底座。
#
# 设计目的：让"理论强、实战弱、靠验收"的协作者也能一眼看到对错——
# 一条命令完成 配置 -> 构建 -> ctest -> 冒烟 -> 基准 -> 比对基线，
# 输出 [PASS]/[FAIL]/[WARN] 红绿报告，并以退出码反映整体状态。
#
# 用法（在 MSYS2 UCRT64 终端，且 C:\msys64\ucrt64\bin 已加入 PATH）：
#     python scripts/dev-check.py                  # 全量流程
#     python scripts/dev-check.py --no-configure   # 已配置过，跳过 cmake 配置
#     python scripts/dev-check.py --no-build       # 已构建过，跳过编译
#     python scripts/dev-check.py --update-baseline# 把本次实测写入 bench/baseline.json
#     python scripts/dev-check.py --with-vulkan    # 额外验收 vulkan preset（需联网 + 设备可选）
#
# 覆盖范围：配置 -> 构建 -> ctest -> 冒烟 -> 基准+基线比对 -> 合规门禁
#（与 .github/workflows/ci.yml 相同的许可证白名单与资产扫描）。
# --with-vulkan：额外跑 `vulkan` preset 的配置/构建/ctest（FetchContent 拉取固定
# commit 的 Vulkan-Headers）。默认不启用——保持默认验收零外部依赖；无 Vulkan
# 设备时后端用例自动 SKIP，不构成失败。显式启用时任一步失败即 FAIL。
#
# 需要 Python >= 3.9（用了 list[str] 泛型语法与 subprocess text 参数）。
#
# 退出码：0 = 全部通过（允许 WARN）；1 = 有失败项。

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys

# Windows 控制台编码不一定是 UTF-8（可能是 cp936/cp1252）。
# 只放宽 errors 策略、不改编码本身：GBK 控制台中文照常显示，
# cp1252 控制台则用占位符替代，避免 print 直接抛 UnicodeEncodeError。
for _stream in (sys.stdout, sys.stderr):
    if hasattr(_stream, "reconfigure"):
        _stream.reconfigure(errors="replace")

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PRESET = "dev"
BUILD_DIR = os.path.join(ROOT, "build", PRESET)
BASELINE_PATH = os.path.join(ROOT, "bench", "baseline.json")

# 硬预算：实测超过即判定 FAIL（阈值来源见各 bench 文件与 CMakeLists 注入值）
HARD_BUDGET = {
    "try_resolve_fast": 3.0,       # bench_memory.cpp: kCurrentBudgetNs = 3.0
    "cpu_dispatch_loop": 50.0,     # bench/CMakeLists.txt: Release/RelWithDebInfo = 50
}

# 监控指标：仅做回归比对，不直接判定失败
MONITOR = {
    "page_table_tlb_hit",
    "fastmem_direct",
    "advance_empty",
    "advance_100pend",
    "cpu_load_store_loop",
}

# 回归告警阈值：当前值 > 基线 * 该系数 即视为性能退化
REGRESSION_FACTOR = 1.2

BENCH_EXES = [
    "wrinkle_bench_memory",
    "wrinkle_bench_page_table",
    "wrinkle_bench_scheduler",
    "wrinkle_bench_cpu",
]

PASS = "PASS"
FAIL = "FAIL"
WARN = "WARN"
SKIP = "SKIP"

_bench_re = re.compile(r"bench\.(\w+)\s*:\s*([\d.]+)\s*ns/(?:op|instr)")


class ToolNotFound(Exception):
    """外部工具（cmake/ctest/bench）不存在 —— 通常是 PATH 没配好。"""


def run(cmd: list[str]):
    print(f"$ {' '.join(cmd)}")
    try:
        proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    except FileNotFoundError as exc:
        raise ToolNotFound(cmd[0]) from exc
    if proc.stdout:
        sys.stdout.write(proc.stdout)
    if proc.stderr:
        sys.stderr.write(proc.stderr)
    return proc


def find_exe(name: str):
    for ext in ("", ".exe"):
        for base in (BUILD_DIR, os.path.join(BUILD_DIR, "bench")):
            cand = os.path.join(base, name + ext)
            if os.path.isfile(cand):
                return cand
    return None


def parse_bench(out: str) -> dict[str, float]:
    return {m.group(1): float(m.group(2)) for m in _bench_re.finditer(out)}


def load_baseline() -> dict[str, float]:
    if os.path.isfile(BASELINE_PATH):
        try:
            with open(BASELINE_PATH, encoding="utf-8") as fh:
                return json.load(fh)
        except (OSError, ValueError):
            return {}
    return {}


def save_baseline(values: dict[str, float]) -> None:
    with open(BASELINE_PATH, "w", encoding="utf-8") as fh:
        json.dump(values, fh, indent=2, sort_keys=True)
        fh.write("\n")
    print(f"[info] baseline written -> {os.path.relpath(BASELINE_PATH, ROOT)}")
    print("[info] 注意：该文件是本机相关数据（已加入 .gitignore），不要提交到仓库；"
          "仓库内的事实基线以 README 与 docs/progress-log.md 的快照为准")


def report(kind: str, name: str, detail: str = "") -> str:
    line = f"[{kind}] {name}"
    if detail:
        line += f"  {detail}"
    print(line)
    return kind


def main() -> int:
    ap = argparse.ArgumentParser(description="Wrinkle26 一键验收脚本")
    ap.add_argument("--no-configure", action="store_true", help="跳过 cmake 配置")
    ap.add_argument("--no-build", action="store_true", help="跳过 cmake 构建")
    ap.add_argument("--update-baseline", action="store_true",
                    help="把本次实测写入 bench/baseline.json")
    ap.add_argument("--with-vulkan", action="store_true",
                    help="额外验收 vulkan preset（需联网拉取固定 commit 的 Vulkan-Headers）")
    args = ap.parse_args()

    results: list[str] = []
    print("=" * 64)
    print(f"Wrinkle26 dev-check  (preset={PRESET})")
    print("=" * 64)

    # 1) 配置
    if not args.no_configure:
        proc = run(["cmake", "--preset", PRESET])
        results.append(report("PASS" if proc.returncode == 0 else "FAIL", "configure"))
        if proc.returncode != 0:
            return summarise(results)
    else:
        print("[info] 跳过配置（--no-configure）")

    # 2) 构建
    if not args.no_build:
        proc = run(["cmake", "--build", "--preset", PRESET])
        results.append(report("PASS" if proc.returncode == 0 else "FAIL", "build"))
        if proc.returncode != 0:
            return summarise(results)
    else:
        print("[info] 跳过构建（--no-build）")

    # 3) ctest
    proc = run(["ctest", "--preset", PRESET, "--output-on-failure"])
    if proc.returncode == 0:
        results.append(report("PASS", "ctest", "全部测试通过"))
    else:
        # 提取失败数用于详情（ctest 的失败行形如 "...***Failed    0.47 sec"）
        failed = len(re.findall(r"\*\*\*Failed", proc.stdout + proc.stderr))
        results.append(report("FAIL", "ctest", f"{failed} 项失败" if failed else "返回非零"))

    # 4) 冒烟程序
    smoke = find_exe("wrinkle_smoke")
    if smoke is None:
        results.append(report("SKIP", "wrinkle_smoke", "未找到可执行文件（先构建）"))
    else:
        proc = run([smoke])
        ok = proc.returncode == 0 and "sum 1..10" in proc.stdout and "wrinkle26 smoke OK" in proc.stdout
        results.append(report("PASS" if ok else "FAIL", "wrinkle_smoke",
                              "sum 1..10 正确" if ok else "未输出预期结果"))

    # 5) 基准 + 基线比对
    baseline = load_baseline()
    measured: dict[str, float] = {}
    for exe in BENCH_EXES:
        path = find_exe(exe)
        if path is None:
            results.append(report("SKIP", exe, "未找到可执行文件（先构建）"))
            continue
        proc = run([path])
        vals = parse_bench(proc.stdout)
        if not vals:
            results.append(report("WARN", exe, "未能解析基准输出"))
            continue
        for metric, value in vals.items():
            measured[metric] = value
            if metric in HARD_BUDGET:
                status = "PASS" if value <= HARD_BUDGET[metric] else "FAIL"
                detail = f"{value:.3f} ns (预算 {HARD_BUDGET[metric]:.1f})"
            elif metric in baseline:
                regressed = value > baseline[metric] * REGRESSION_FACTOR
                status = "WARN" if regressed else "PASS"
                detail = f"{value:.3f} ns (基线 {baseline[metric]:.3f})" + (
                    " 性能退化!" if regressed else "")
            else:
                status = "PASS"
                detail = f"{value:.3f} ns (无基线，仅记录)"
            results.append(report(status, f"bench.{metric}", detail))

    # 6) 可选：vulkan preset 全链验收（显式 --with-vulkan 才启用）
    if args.with_vulkan:
        for label, cmd in (
                ("vulkan/configure", ["cmake", "--preset", "vulkan"]),
                ("vulkan/build", ["cmake", "--build", "--preset", "vulkan"]),
                ("vulkan/ctest", ["ctest", "--preset", "vulkan", "--output-on-failure"])):
            proc = run(cmd)
            results.append(report("PASS" if proc.returncode == 0 else "FAIL", label))
            if proc.returncode != 0:
                break  # 后续步骤依赖前一步产物，停止但不跳过合规门禁

    # 7) 合规门禁（与 CI 完全相同的两个检查，本地提前拦截）
    for script, script_args in (("check-licenses.py", ["docs/deps-license.csv"]),
                                ("scan-assets.py", ["."])):
        proc = run([sys.executable, os.path.join(ROOT, "scripts", script), *script_args])
        results.append(report("PASS" if proc.returncode == 0 else "FAIL",
                              f"compliance/{script}"))

    if args.update_baseline and measured:
        save_baseline(measured)

    return summarise(results)


def summarise(results: list[str]) -> int:
    print("=" * 64)
    n_fail = results.count(FAIL)
    n_warn = results.count(WARN)
    n_skip = results.count(SKIP)
    verdict = "ALL PASS" if n_fail == 0 and n_warn == 0 else (
        "HAS FAILURES" if n_fail else "HAS WARNINGS")
    print(f"结果: {verdict}  (FAIL={n_fail} WARN={n_warn} SKIP={n_skip})")
    print("=" * 64)
    return 1 if n_fail else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ToolNotFound as exc:
        print(f"\n[FAIL] 找不到工具: {exc}")
        print("       请确认 cmake/ninja/ctest 可用（MSYS2 UCRT64 需把 C:\\msys64\\ucrt64\\bin "
              "加入 PATH）")
        sys.exit(1)
