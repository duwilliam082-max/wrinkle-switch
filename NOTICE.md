# NOTICE

**Wrinkle26** — 一个以 C++26 编写的全新、独立的主机模拟平台。

Copyright 2026 Wrinkle26 Contributors

本项目主体采用 **双许可 MIT OR Apache-2.0**（详见 `LICENSE`）。

---

## 1. 关于参考实现（重要声明）

本仓库的 `third_party/reference/` 目录存放第三方开源模拟器源码的**只读快照**，仅用于：

- 工程结构、规模与耦合度的量化分析；
- 文档中对既有实现的对比与引用（见 `docs/yuzu-analysis.md`）。

该目录：

- **不参与任何 CMake 构建**（不在任何 `target_sources` / `target_link_libraries` 中）；
- **不被提交到版本库**（已在 `.gitignore` 中排除）；
- 许可证为 **GPL-3.0-or-later**（原始 yuzu 主体为 GPL-2.0-or-later）；
- Wrinkle26 本体的任何代码都不是从这些源码复制或翻译而来的。

贡献者在实现新模块时，应避免直接参考上述源码的文本结构；
请以公开硬件文档、标准文献、社区资料与真机验证为准。
（详见 `docs/feasibility.md` §7.3 的"数据表化重述"方法论边界。）

## 2. 实体资产零收录

Wrinkle26 **不提供、不收录、不以任何方式分发**以下资产：

- 加解密密钥（prod.keys / title.keys 等）
- 固件与系统档案（system archives / prodinfo）
- 游戏镜像及其衍生物
- 图标、封面、字体等版权素材

运行时所需的上述资产必须由用户自行提供，并从用户数据目录加载。

## 3. 第三方库

依赖清单与许可证见 `docs/deps-license.csv`，由 `scripts/check-licenses.py` 在 CI 中校验。
