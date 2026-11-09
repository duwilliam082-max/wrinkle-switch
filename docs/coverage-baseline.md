# 行覆盖率基线（G3）

> 本文件由 `python scripts/coverage.py --update-baseline` 从实测数据生成；
> 数字不手工誊写，避免文档与代码漂移。与 `docs/cpu-coverage.md` 的
> "编码类覆盖率"是**不同口径**（本文件 = 行覆盖率）。

## 环境与命令

```text
compiler : g++ (Rev5, Built by MSYS2 project) 16.1.0
gcov     : gcov (Rev5, Built by MSYS2 project) 16.1.0
cmake    : cmake version 4.3.3
python   : 3.14.7
命令     : python scripts/coverage.py --update-baseline
```

## 口径（诚实边界）

- 执行集合：`wrinkle_unit_tests`, `wrinkle_smoke`, `wrinkle_vulkan_probe_cli`（含冒烟九帧路径与设备自检）。
- 排除：wrinkle_bench_* (-O0 下性能预算不适用)；third_party；tests；系统头文件；tools。
- 分母：<root>/src/ 下的 .cpp 与 .hpp（含模板/inline 实现）；同一文件多 TU 按行号取并集。
- 统计口径：**行覆盖率**（gcov `lines[].count > 0`），不是分支覆盖率、
  不是真实硬件一致性、不是与 G2 编码类覆盖率相同的指标。
- 分母是 gcov 标记为可执行行的集合：未被任何 TU 实例化/编译的模板与源文件
  不产生行记录，因此不进入分母（gcov 固有口径，非本项目裁剪）。
- 仅代表本机本次构建与测试执行到的路径；未被任何测试触达的代码计为未覆盖。
- CI 集成（Linux GCC job 定时汇总）尚未验证，属后续项；当前为本地可复现底座。
- MSVC / Clang(llvm-cov) 路径未实现（`WRINKLE_COVERAGE` 明确拒绝 MSVC）。

## 基线数字

**总体：3448 / 4082 行 = 84.47%**

| 模块 | 已覆盖 | 可执行行 | 覆盖率 |
|---|---:|---:|---:|
| `app` | 405 | 522 | 77.59% |
| `backend` | 537 | 669 | 80.27% |
| `core/cpu` | 355 | 433 | 81.99% |
| `core/gpu` | 822 | 958 | 85.80% |
| `core/hle` | 14 | 18 | 77.78% |
| `core/interface` | 17 | 17 | 100.00% |
| `core/kernel` | 573 | 642 | 89.25% |
| `core/loader` | 456 | 526 | 86.69% |
| `core/log` | 17 | 22 | 77.27% |
| `core/memory` | 127 | 145 | 87.59% |
| `platform` | 36 | 39 | 92.31% |
| `shader` | 89 | 91 | 97.80% |

## 最低覆盖文件（提升方向）

| 文件 | 已覆盖 | 可执行行 | 覆盖率 |
|---|---:|---:|---:|
| `src/backend/vulkan_probe.hpp` | 0 | 0 | 0.00% |
| `src/core/cpu/fixture.hpp` | 0 | 0 | 0.00% |
| `src/core/kernel/kevent.hpp` | 0 | 0 | 0.00% |
| `src/core/kernel/kprocess.hpp` | 0 | 0 | 0.00% |
| `src/core/log/log.hpp` | 3 | 6 | 50.00% |
| `src/core/cpu/fixture.cpp` | 64 | 116 | 55.17% |
| `src/core/cpu/cpu.hpp` | 8 | 14 | 57.14% |
| `src/core/gpu/macro_interpreter.hpp` | 158 | 243 | 65.02% |
| `src/core/loader/nro_program.cpp` | 70 | 103 | 67.96% |
| `src/core/memory/linear_memory.hpp` | 33 | 48 | 68.75% |
| `src/backend/render_software.hpp` | 3 | 4 | 75.00% |
| `src/app/main.cpp` | 405 | 522 | 77.59% |

## 门禁与维护

- `python scripts/coverage.py` 重跑并打印同一口径数字；
- `python scripts/coverage.py --min <float>` 启用最低阈值门禁（退出码 1）；
- 新增源文件/测试后重跑 `--update-baseline`，基线数字随之更新；
- 机器可读明细：`build/coverage/coverage-summary.json`（不写时间戳，便于比对）。
