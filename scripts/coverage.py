#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
# SPDX-License-Identifier: MIT OR Apache-2.0
#
# G3 行覆盖率度量底座（零外部依赖）。
#
# 用法（MSYS2 UCRT64 终端，C:\msys64\ucrt64\bin 已在 PATH）：
#     python scripts/coverage.py                     # 配置 + 构建 + 测试 + 汇总 + 报告
#     python scripts/coverage.py --no-configure      # 复用已配置的 coverage preset
#     python scripts/coverage.py --no-build          # 复用已构建的插桩产物
#     python scripts/coverage.py --no-test           # 只重新汇总已有 .gcda
#     python scripts/coverage.py --update-baseline   # 把实测数字写入 docs/coverage-baseline.md
#     python scripts/coverage.py --min 40            # 行覆盖率门禁（低于阈值退出 1）
#
# 流程与口径（重要，详见 docs/coverage-baseline.md）：
#   1. coverage preset = -O0 -g --coverage（GCC/Clang 自带，无 lcov/gcovr 依赖）；
#   2. 每次测试前清除旧 .gcda，避免陈旧数据混入；
#   3. 执行 = ctest 的 wrinkle_unit_tests + wrinkle_smoke（冒烟九帧路径）
#      + wrinkle_vulkan_probe_cli（R1.2 设备就绪自检；无设备时走降级路径）。
#      **性能 bench 被排除**：-O0 下 try_resolve_fast 实测 4.368 ns/op 超过
#      3.0 ns/op 硬预算（性能门禁，非功能缺陷），其失败不代表覆盖率失败；
#   4. gcov -j --json-format 对每个 .gcno 生成 JSON.gz；只统计 <root>/src/ 下的
#      项目源码（含 .hpp 的模板/inline 实现），系统头文件与测试代码不入分母；
#   5. 同一源文件被多个 TU 编译时按行号取并集（覆盖任一即记为已覆盖）。
#
# 产物：build/coverage/coverage-summary.json（机器可读，不写时间戳以保证可比对）。
# 退出码：0 = 通过（含 --min 达标）；1 = 工具链/构建/测试/门禁失败。
#
# 需要 Python >= 3.9。

from __future__ import annotations

import argparse
import gzip
import json
import os
import shutil
import subprocess
import sys
import tempfile
from collections import defaultdict

for _stream in (sys.stdout, sys.stderr):
    if hasattr(_stream, "reconfigure"):
        _stream.reconfigure(errors="replace")

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PRESET = "coverage"
BUILD_DIR = os.path.join(ROOT, "build", PRESET)
SUMMARY_PATH = os.path.join(BUILD_DIR, "coverage-summary.json")
BASELINE_PATH = os.path.join(ROOT, "docs", "coverage-baseline.md")

PASS = "[PASS]"
FAIL = "[FAIL]"


def run(cmd: list[str], cwd: str | None = None) -> tuple[int, str]:
    try:
        proc = subprocess.run(cmd, cwd=cwd, text=True, errors="replace",
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
        return proc.returncode, proc.stdout
    except FileNotFoundError:
        return 127, f"tool not found: {cmd[0]}"


def tool_version(name: str) -> str:
    rc, out = run([name, "--version"])
    return out.splitlines()[0].strip() if rc == 0 and out.strip() else "unknown"


def clean_gcda() -> int:
    count = 0
    for base, _dirs, files in os.walk(BUILD_DIR):
        for name in files:
            if name.endswith(".gcda"):
                os.remove(os.path.join(base, name))
                count += 1
    return count


def project_rel(path: str) -> str | None:
    """把 gcov 的源文件路径归一化为 'src/...'；非项目源码返回 None。"""
    normalized = path.replace("\\", "/")
    root_prefix = ROOT.replace("\\", "/").rstrip("/") + "/src/"
    if normalized.lower().startswith(root_prefix.lower()):
        return "src/" + normalized[len(root_prefix):]
    if normalized.lower().startswith("src/"):
        return normalized
    return None


def module_of(rel: str) -> str:
    parts = rel.split("/")
    if len(parts) >= 4:       # src/<group>/<sub>/<file>
        return "/".join(parts[1:3])
    if len(parts) == 3:       # src/<group>/<file>
        return parts[1]
    return "src"


def collect() -> tuple[dict[str, dict[str, set[int]]], list[str]]:
    """返回 {rel_path: {"coverable": set, "covered": set}} 与诊断信息。"""
    gcno_files = []
    for base, _dirs, files in os.walk(BUILD_DIR):
        if "gcov-probe" in base:  # 手工探针目录，不计入
            continue
        for name in files:
            if name.endswith(".gcno"):
                gcno_files.append(os.path.join(base, name))
    gcno_files.sort()

    result: dict[str, dict[str, set[int]]] = defaultdict(
        lambda: {"coverable": set(), "covered": set()})
    diagnostics: list[str] = []

    with tempfile.TemporaryDirectory(prefix="wrinkle-gcov-") as tmp:
        for index, gcno in enumerate(gcno_files):
            out_dir = os.path.join(tmp, str(index))
            os.makedirs(out_dir, exist_ok=True)
            rc, out = run(["gcov", "-j", "--json-format", "-o", os.path.dirname(gcno), gcno],
                          cwd=out_dir)
            if rc != 0:
                diagnostics.append(f"gcov failed for {os.path.basename(gcno)}: {out.strip()[:200]}")
                continue
            for name in os.listdir(out_dir):
                if not name.endswith(".json.gz"):
                    continue
                try:
                    with gzip.open(os.path.join(out_dir, name), "rt", encoding="utf-8") as handle:
                        data = json.load(handle)
                except (OSError, json.JSONDecodeError) as exc:
                    diagnostics.append(f"bad gcov json {name}: {exc}")
                    continue
                for entry in data.get("files", []):
                    rel = project_rel(entry.get("file", ""))
                    if rel is None:
                        continue
                    bucket = result[rel]
                    for line in entry.get("lines", []):
                        count = line.get("count")
                        number = line.get("line_number")
                        if not isinstance(number, int) or not isinstance(count, (int, float)) \
                                or isinstance(count, bool):
                            continue
                        bucket["coverable"].add(number)
                        if count > 0:
                            bucket["covered"].add(number)
    return result, diagnostics


def summarize(result: dict[str, dict[str, set[int]]]) -> dict:
    total_coverable = sum(len(v["coverable"]) for v in result.values())
    total_covered = sum(len(v["covered"]) for v in result.values())
    pct = (100.0 * total_covered / total_coverable) if total_coverable else 0.0

    modules: dict[str, dict[str, int]] = defaultdict(lambda: {"coverable": 0, "covered": 0})
    for rel, bucket in result.items():
        entry = modules[module_of(rel)]
        entry["coverable"] += len(bucket["coverable"])
        entry["covered"] += len(bucket["covered"])

    files = []
    for rel, bucket in result.items():
        coverable = len(bucket["coverable"])
        covered = len(bucket["covered"])
        files.append({
            "file": rel,
            "coverable": coverable,
            "covered": covered,
            "pct": (100.0 * covered / coverable) if coverable else 0.0,
        })
    files.sort(key=lambda item: (item["pct"], item["file"]))

    return {
        "preset": PRESET,
        "toolchain": {"compiler": tool_version("g++"), "gcov": tool_version("gcov"),
                      "cmake": tool_version("cmake"), "python": sys.version.split()[0]},
        "scope": {
            "executed": ["wrinkle_unit_tests", "wrinkle_smoke", "wrinkle_vulkan_probe_cli"],
            "excluded": ["wrinkle_bench_* (-O0 下性能预算不适用)", "third_party", "tests",
                         "系统头文件", "tools"],
            "source_filter": "<root>/src/ 下的 .cpp 与 .hpp（含模板/inline 实现）",
            "aggregation": "同一文件多 TU 按行号取并集",
        },
        "total": {"coverable": total_coverable, "covered": total_covered, "pct": pct},
        "modules": dict(sorted(modules.items())),
        "files": files,
    }


def render_baseline(summary: dict) -> str:
    total = summary["total"]
    lines = [
        "# 行覆盖率基线（G3）",
        "",
        "> 本文件由 `python scripts/coverage.py --update-baseline` 从实测数据生成；",
        "> 数字不手工誊写，避免文档与代码漂移。与 `docs/cpu-coverage.md` 的",
        "> \"编码类覆盖率\"是**不同口径**（本文件 = 行覆盖率）。",
        "",
        "## 环境与命令",
        "",
        "```text",
        f"compiler : {summary['toolchain']['compiler']}",
        f"gcov     : {summary['toolchain']['gcov']}",
        f"cmake    : {summary['toolchain']['cmake']}",
        f"python   : {summary['toolchain']['python']}",
        "命令     : python scripts/coverage.py --update-baseline",
        "```",
        "",
        "## 口径（诚实边界）",
        "",
        f"- 执行集合：`{'`, `'.join(summary['scope']['executed'])}`"
        "（含冒烟九帧路径与设备自检）。",
        f"- 排除：{'；'.join(summary['scope']['excluded'])}。",
        f"- 分母：{summary['scope']['source_filter']}；{summary['scope']['aggregation']}。",
        "- 统计口径：**行覆盖率**（gcov `lines[].count > 0`），不是分支覆盖率、",
        "  不是真实硬件一致性、不是与 G2 编码类覆盖率相同的指标。",
        "- 分母是 gcov 标记为可执行行的集合：未被任何 TU 实例化/编译的模板与源文件",
        "  不产生行记录，因此不进入分母（gcov 固有口径，非本项目裁剪）。",
        "- 仅代表本机本次构建与测试执行到的路径；未被任何测试触达的代码计为未覆盖。",
        "- CI 集成（Linux GCC job 定时汇总）尚未验证，属后续项；当前为本地可复现底座。",
        "- MSVC / Clang(llvm-cov) 路径未实现（`WRINKLE_COVERAGE` 明确拒绝 MSVC）。",
        "",
        "## 基线数字",
        "",
        f"**总体：{total['covered']} / {total['coverable']} 行 = {total['pct']:.2f}%**",
        "",
        "| 模块 | 已覆盖 | 可执行行 | 覆盖率 |",
        "|---|---:|---:|---:|",
    ]
    for name, entry in summary["modules"].items():
        pct = 100.0 * entry["covered"] / entry["coverable"] if entry["coverable"] else 0.0
        lines.append(f"| `{name}` | {entry['covered']} | {entry['coverable']} | {pct:.2f}% |")

    lines += ["", "## 最低覆盖文件（提升方向）", "",
              "| 文件 | 已覆盖 | 可执行行 | 覆盖率 |", "|---|---:|---:|---:|"]
    for item in summary["files"][:12]:
        lines.append(f"| `{item['file']}` | {item['covered']} | {item['coverable']} "
                     f"| {item['pct']:.2f}% |")
    lines += ["", "## 门禁与维护", "",
              "- `python scripts/coverage.py` 重跑并打印同一口径数字；",
              "- `python scripts/coverage.py --min <float>` 启用最低阈值门禁（退出码 1）；",
              "- 新增源文件/测试后重跑 `--update-baseline`，基线数字随之更新；",
              "- 机器可读明细：`build/coverage/coverage-summary.json`（不写时间戳，便于比对）。",
              ""]
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Wrinkle26 line coverage (G3)")
    parser.add_argument("--no-configure", action="store_true")
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument("--no-test", action="store_true")
    parser.add_argument("--min", type=float, default=None, help="最低行覆盖率阈值（%%）")
    parser.add_argument("--update-baseline", action="store_true",
                        help="把实测数字写入 docs/coverage-baseline.md")
    args = parser.parse_args()

    if not args.no_configure:
        rc, out = run(["cmake", "--preset", PRESET], cwd=ROOT)
        if rc != 0:
            print(f"{FAIL} configure failed\n{out[-2000:]}")
            return 1
        print(f"{PASS} configure ({PRESET})")

    if not args.no_build:
        rc, out = run(["cmake", "--build", "--preset", PRESET], cwd=ROOT)
        if rc != 0:
            print(f"{FAIL} build failed\n{out[-2000:]}")
            return 1
        print(f"{PASS} build ({PRESET})")

    if not args.no_test:
        removed = clean_gcda()
        rc, out = run(["ctest", "--preset", PRESET, "-R", "^wrinkle_unit_tests$",
                       "--output-on-failure"], cwd=ROOT)
        if rc != 0:
            print(f"{FAIL} unit tests failed\n{out[-2000:]}")
            return 1
        print(f"{PASS} unit tests (cleared {removed} stale .gcda)")
        smoke = shutil.which(os.path.join(BUILD_DIR, "wrinkle_smoke.exe")) or \
            os.path.join(BUILD_DIR, "wrinkle_smoke")
        if os.path.exists(smoke):
            rc, out = run([smoke], cwd=ROOT)
            if rc != 0:
                print(f"{FAIL} smoke failed\n{out[-2000:]}")
                return 1
            print(f"{PASS} smoke")
        probe = os.path.join(BUILD_DIR, "wrinkle_vulkan_probe_cli.exe")
        if not os.path.exists(probe):
            probe = os.path.join(BUILD_DIR, "wrinkle_vulkan_probe_cli")
        if os.path.exists(probe):
            rc, out = run([probe], cwd=ROOT)
            if rc != 0:
                print(f"{FAIL} vulkan probe failed\n{out[-2000:]}")
                return 1
            print(f"{PASS} vulkan device probe")

    result, diagnostics = collect()
    if not result:
        print(f"{FAIL} no project source coverage found; diagnostics: {diagnostics[:5]}")
        return 1
    summary = summarize(result)

    os.makedirs(BUILD_DIR, exist_ok=True)
    with open(SUMMARY_PATH, "w", encoding="utf-8") as handle:
        json.dump(summary, handle, ensure_ascii=False, indent=2, sort_keys=True)
        handle.write("\n")

    total = summary["total"]
    print(f"{PASS} line coverage: {total['covered']}/{total['coverable']} lines "
          f"= {total['pct']:.2f}%")
    print(f"     summary: {os.path.relpath(SUMMARY_PATH, ROOT)}")
    for name, entry in summary["modules"].items():
        pct = 100.0 * entry["covered"] / entry["coverable"] if entry["coverable"] else 0.0
        print(f"     {name:<24} {pct:6.2f}%  ({entry['covered']}/{entry['coverable']})")
    if diagnostics:
        print(f"     gcov diagnostics: {len(diagnostics)} (see summary run for details)")

    if args.update_baseline:
        with open(BASELINE_PATH, "w", encoding="utf-8") as handle:
            handle.write(render_baseline(summary))
        print(f"{PASS} baseline: {os.path.relpath(BASELINE_PATH, ROOT)}")

    if args.min is not None and total["pct"] < args.min:
        print(f"{FAIL} coverage {total['pct']:.2f}% below threshold {args.min:.2f}%")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
