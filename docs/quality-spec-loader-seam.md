# M3 资产接缝：质量规格与验收标准

> 状态：生效中（2026-10-31 定稿）。本文件是 loader 接缝全部产出的可执行验收依据，
> 后续同类切片以此文件为模板展开。
> 依据：docs/project-plan.md（模块边界与热路径约束）、docs/m3-user-assets.md（资产合规红线）。

## 1. 目标与适用范围

**目标**：用户自持资产（prod.keys / 固件 dump）的导入接缝达到工业级——可验证、可回归、
可审计、密钥零外泄，且不引入任何热路径开销。

**范围外**：NCA 内容解析、固件导入执行、KMS/密钥派生（后续切片，另立规格）。

**范围内产出（共 10 项）**：`src/core/loader/key_vault.hpp/.cpp`、
`src/core/loader/firmware_catalog.hpp/.cpp`、`tools/keys_check/main.cpp`（`wrinkle_keys` CLI）、
`tests/unit/test_loader.cpp`、`tests/unit/test_scheduler.cpp`（套件注册）、
根 `CMakeLists.txt`、`tests/CMakeLists.txt`、`docs/m3-user-assets.md` §1 状态段、
`docs/progress-log.md` 验收记录、本规格文件。

## 2. 可量化质量指标与验收标准（硬门禁）

| 维度 | 量化指标 | 验收标准 | 验证方式 |
|---|---|---|---|
| 正确性 | ctest | 全套件通过（当前基线 5/5，含 loader 用例） | `ctest --preset dev` |
| 正确性 | 单元用例数 | loader 用例 ≥8 组，覆盖 §4 全部"必须覆盖"项 | ctest 输出 |
| 正确性 | CLI 端到端 | 4 场景退出码：成功=0 / 文件缺失=1 / 解析错误=1 且行号正确 / 固件空目录=2 | 真实入口运行 |
| 正确性 | C++23 降级 | `cxx23-fallback` 配置→构建→ctest 全绿 | preset 实测 |
| 性能 | 全局预算不回退 | `try_resolve_fast`≤3ns、`cpu_dispatch_loop`≤50ns | bench 实测 |
| 性能 | 解析吞吐（新增） | 200 条 prod.keys 解析 < 1 ms | 实测计时 |
| 稳定性 | 零警告构建 | dev / release-thinlto / cxx23-fallback 三 preset 均 0 警告 | 构建输出 |
| 稳定性 | 确定性回归 | smoke 三帧哈希锚点逐位不变 | smoke 双跑 |
| 稳定性 | sanitizer | asan/ubsan/tsan 由 CI Linux job 执行（本机 MSYS2 不支持，自动跳过） | CI |
| 安全性 | 键值零外泄 | KeyReport/KeyParseDiag 无承载键值的字段；CLI 不调用取值接口；错误消息全静态字面量 | 代码审查 |
| 安全性 | 资产红线 | 仓库零密钥/固件内容；测试全合成假值 | scan-assets=0 findings |
| 可维护性 | 许可合规 | 全文件 SPDX 头；REUSE lint 通过 | CI；本地无工具则人工核对 |
| 可维护性 | 依赖方向 | loader → platform 单向，不依赖 kernel/gpu/hle | include 审查 |
| 可观测性 | 错误契约 | 失败 = StatusCode + 静态消息 + diag{行号,键名}；CLI 退出码 0/1/2 | 审查 + CLI 实测 |


## 3. 必须满足的规范与约束

1. 接口契约：错误传播只用 `Result<T>`/`Status`（`std::expected`），禁用异常；`Error.message` 只允许静态字面量，动态上下文（行号/键名）一律走 `KeyParseDiag` 结构化字段。
2. 解析语义：全有或全无——任何一行非法即整体失败并给出首个错误行号与键名；禁止静默跳过坏行。
3. 错误处理：文件缺失 NotFound；语法/语义错误 InvalidArgument；值超限 OutOfRange。
4. 日志与监控：本模块零日志（键值外泄面为零）；CLI 只输出非敏感元数据；观测靠返回值与退出码。
5. 测试覆盖：§4 每个边界场景至少一个用例；错误路径必须断言 diag；文件加载路径与内存 parse 路径分别覆盖（缺陷 WRINKLE-1 教训）。
6. 文档完备性：公共类型有职责注释；合规边界写在头注释；验收记录进 progress-log。


## 4. 边界条件与异常场景清单

| # | 场景 | 预期行为 | 用例状态 |
|---|---|---|---|
| 1 | UTF-8 BOM 头 | 跳过，正常解析 | 已覆盖 test_parse_tolerances |
| 2 | CRLF 行尾 / 制表符 / 多余空白 | 正常解析 | 已覆盖 test_parse_tolerances |
| 3 | `#`/`;` 整行注释、行内 `#` 注释 | 忽略 | 已覆盖 |
| 4 | `*` 通配符前缀（工具派生标记） | 剥离并计数 | 已覆盖 |
| 5 | 重复键名 | 整体拒绝 + diag{行号,键名} | 已覆盖 test_parse_errors |
| 6 | 缺 `=` / 非法键名 / 空值 / 奇数位 hex / 非 hex 字符 / 值超过 256 字节 | 整体拒绝 + diag 行号 | 已覆盖（6 类各一断言） |
| 7 | 空 / 仅注释 / 仅 BOM 的文件 | 0 条目解析成功（CLI 退出 1） | 本次补（WRINKLE-2） |
| 8 | 文件不存在 | NotFound | 已覆盖 |
| 9 | **文件加载路径的错误 diag 透传** | 行号正确到达 CLI | 本次修复（WRINKLE-1）+ 补用例 |
| 10 | 键名超过 diag 缓冲（63 字符） | 截断且不越界 | 本次补 |
| 11 | 固件：目录不存在 / 大写扩展 / 嵌套子目录 / 非目标扩展 | NotFound / 计入 / 计入 / 忽略 | 已覆盖 |
| 12 | 固件：空目录（0 nca/nsp） | 报告 0 计数；CLI 退出 2 | 已覆盖（CLI 侧） |
| 13 | 固件：权限拒绝子树 | 跳过该子树继续计数 | 接受差距（Windows 本机不可稳定模拟；由真实使用与 CI 覆盖） |
| 14 | 200 条规模文件解析 | < 1 ms | 本次实测 |


## 5. 交付物清单与评审验收流程

**交付物**：§1 的 10 项产出 + 本规格 + 下述验收证据记录。代码与测试在仓库内；
密钥/固件实体资产永远在仓库外（红线）。

**验收流程（按序执行，任一失败即打回）**：

1. 自查：对照本规格逐条核对实现与测试（含 include 方向、SPDX 头、错误契约）。
2. 本地门禁（全部命令与退出码记录进 progress-log）：
   - `cmake --preset dev` + `cmake --build --preset dev` → 0 警告
   - `ctest --preset dev` → 全绿
   - `cmake --preset cxx23-fallback` + 构建 + `ctest --preset cxx23-fallback` → 全绿
   - `cmake --preset release-thinlto` + 构建 → 0 警告
   - `./build/dev/wrinkle_smoke` 双跑 → 三帧哈希锚点逐位一致
   - `python scripts/scan-assets.py` → 0 findings；`python scripts/check-licenses.py docs/deps-license.csv` → 0 failure
   - `wrinkle_keys` 4 场景端到端 → 退出码契约命中，解析错误行号正确
   - 200 条合成 keys 解析计时 → < 1 ms
   - bench 预算：`cpu_dispatch_loop` ≤ 50 ns/instr，`try_resolve_fast` ≤ 3 ns
3. CI 复核（push 后自动）：Linux asan/tsan/dev/cxx23-fallback 矩阵 + Windows MSVC +
   REUSE lint（本地无 reuse 工具，以 CI 结果为准）。
4. 验收人：项目所有者（用户）。

**已知接受差距（记录在案，不阻塞验收）**：固件权限拒绝子树（场景 13）本机不可稳定模拟；
CR-only 行尾（历史 Mac 格式）会以解析错误安全失败而非容忍——两者均记录于本表。


## 6. 缺陷登记（本切片）

| ID | 缺陷 | 根因 | 状态 |
|---|---|---|---|
| WRINKLE-1 | `load_from_file` 未透传 `KeyParseDiag`，CLI 解析错误恒报「第 0 行」 | 测试覆盖了内存 parse 错误路径，未覆盖 CLI 实际走的文件加载路径 | 本次修复 + 补文件级错误用例 |
| WRINKLE-2 | 空/仅注释文件无显式用例 | 边界清单遗漏 | 本次补 |
| WRINKLE-3 | 键名超长截断无用例 | 边界清单遗漏 | 本次补 |
| WRINKLE-4 | `cxx23-fallback` 预设构建失败：`kernel/service_registry.hpp:59` 的 `std::unordered_map` 触发 GCC 16.1 libstdc++ C++23 模式静态断言（hash 不可复制构造） | 既有回归：该文件落地于 2026-10-25（M2-B 切片三），而 cxx23-fallback 上次验证绿为 10-22（早于该文件存在）；与本切片无关（编译在 kernel 即失败，未到 loader） | 已登记，待用户授权后修复（候选项：改用线性表/DispatchTable，或向 GCC 上游确认） |
