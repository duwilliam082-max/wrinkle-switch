# M3 用户自持资产准备指南：`prod.keys` + 系统固件

> 适用对象：Wrinkle26 M3 及后续需要真实系统内容的本地验证。
> 核实日期：2026-10-27。
>
> 合规红线：只使用你**合法拥有的 Switch 主机和内容自行转储**的文件；不得从网站、网盘、群聊或“整合包”获取密钥/固件，不得转发给他人。密钥、固件、游戏 dump、PRODINFO 等一律不得进入仓库、公开 CI、Issue/PR、Release 或聊天内容。具体法律要求因地区而异，本指南是工程与合规流程说明，不是法律意见。

## 1. 总体目标与适用边界

这一大类称为“**用户自持设备资产**”，目标是：

1. 为 Loader/Crypto、系统档案及真实内容验证提供合法、完整的本地输入。
2. 固定密钥代际、固件版本与来源记录，使 M3 的图形结果可复现、可回放、可定位回归。
3. 把敏感/版权资产与源码、测试产物和公开发布彻底隔离，维持“资产零收录”。

需要区分两种开发场景：

- **纯 GPU 前端、Shader/RHI、合成命令流和自制 homebrew 测试**：不需要 `prod.keys` 或固件，应优先使用可入库的合成 fixture。
- **真实系统内容、固件系统档案及后续兼容性验证**：才需要本指南的本地资产。项目计划把 M3 的真实内容验证作为首次需要用户自持资产的节点。

**当前实现状态（2026-10-31 更新）**：导入接缝 v0 已落地——`src/core/loader/` 提供 `KeyVault`（`prod.keys` 文本解析，密钥值只驻留内存）与 `FirmwareCatalog`（固件目录结构扫描），并附带 `wrinkle_keys` 自检 CLI：`wrinkle_keys <prod.keys 路径> [固件目录]` 输出条目数/密钥族/最大代际/NCA 计数等**非敏感元数据**，可用于本指南 §5/§6 的本地验收。边界：NCA 内容解析与真实导入尚未实现，配置项与最终放置位置仍未定稿。后文 Ryujinx/Ryubing 菜单仅用于参考实现验证，不能套写成 Wrinkle26 已支持的步骤。

## 2. 全部准备物

### 2.1 必需资产

| 准备物 | 内容与格式 | 来源要求 | 命名要求 |
|---|---|---|---|
| `prod.keys` | 工具生成的纯文本 `键名 = 十六进制值` 行；保留原文件，不手工增删条目 | 从你自己的主机导出；覆盖目标固件所需的密钥代际 | 文件名严格为 `prod.keys`，不是 `prod.keys.txt`、JSON 或 Word 文档 |
| 系统固件原始 dump | 保留工具输出的完整目录树和内部文件名；可能包含大量系统内容文件 | 从你自己的主机系统内容导出；版本与待验证内容匹配 | 原始文件和内部目录不改名；外层目录按版本组织 |
| 固件导入包（按需） | 将原始 dump 无损整理为目标模拟器接受的 ZIP；ZIP 内保持原目录层级 | 只能由上述自有 dump 生成 | 建议 `firmware-<版本>.zip`，例如使用实际版本号替换占位符 |

### 2.2 可选或隔离项

| 项目 | 本次是否需要 | 说明 |
|---|---|---|
| `title.keys` | 通常不作为 M3 图形底层的必需项 | 仅当验证你自己已安装、带标题权利的内容时按需要准备；不能替代 `prod.keys` |
| `dev.keys` | 不需要 | 某些工具会同时导出；不要导入、提交或在聊天中展示，隔离保存 |
| 未裁剪 XCI | 不作为 Wrinkle26 的默认固件输入 | Ryujinx/Ryubing 可用自有、未裁剪的近期卡带 XCI 安装固件；这属于该模拟器的替代路径 |
| PRODINFO、主机序列号、账号/存档 | 不需要 | 属于额外敏感信息，不为本次准备而复制或提供 |

### 2.3 设备、工具与记录材料

- 你合法拥有的 Nintendo Switch；导出方式取决于机型和现有 homebrew 条件。Ryubing 的密钥指南要求 unpatched/modchipped Switch，其他机型不要强行套用。
- 一台 Windows PC、可靠的 microSD 卡与读卡器/受支持 USB 连接；Ryubing 密钥指南建议 microSD 64GB+，固件和备份还应预留更多空间。
- 稳定的供电与存储；操作前按所用指南完成必要备份，不在断电、存储异常时写入或导出。
- 官方/项目文档指向的工具：homebrew 环境参考 NH Switch Guide；密钥导出参考 Lockpick_RCM；系统更新导出参考 nxdumptool。不要使用来历不明的预打包工具。
- PowerShell `Get-FileHash` 或等效 SHA-256 工具。
- 一份**不含秘密值**的清单：主机别名、机型、系统版本、工具名称与版本、导出日期、文件名、大小、哈希、备注。不要在清单中填写序列号、账号或任何密钥值。

## 3. 推荐命名与组织方式

将资产放在**仓库外**，例如 `D:\wrinkle26-data\`，不要放进 `D:\wrinkle-switch\`。路径尽量使用 ASCII，避免空格和特殊字符。

```text
D:\wrinkle26-data\
└── console-a\                       # 自定义别名，不写序列号
    ├── 01-keys\
    │   ├── prod.keys               # 必需
    │   └── title.keys              # 可选，仅在对应场景需要时放置
    ├── 02-firmware\
    │   ├── raw\                    # 原始 dump，只读保存，保持完整目录树
    │   │   └── <工具原始输出>
    │   └── packages\
    │       └── firmware-<版本>.zip  # 仅按目标模拟器要求打包
    └── 03-manifest\
        ├── manifest.txt            # 非敏感元数据
        └── SHA256SUMS.txt          # 本地完整性校验，不公开发布
```

原始目录保留一份只读副本；后续打包、转换和导入都从工作副本进行。不同固件版本放在不同的版本目录中，不能互相覆盖，便于 M3 做版本差分。

`manifest.txt` 可采用以下非敏感模板：

```text
console_alias: console-a
console_model: <V1 / V2 / Lite / OLED / modchip 等，不填序列号>
source: self-dumped from my own console
system_version: <主机当前版本>
firmware_version: <dump 对应版本>
key_tool: <工具名与版本>
firmware_tool: <工具名与版本>
dump_date: <YYYY-MM-DD>
notes: <sysNAND/emuNAND、目标测试等>
```

## 4. 具体操作流程

### 步骤 1：确定验证矩阵，不盲目升级主机

先记录当前系统版本和计划验证的内容，确定需要哪一组“密钥 + 固件”。不要因为教程写着“最新”就直接升级：密钥工具、homebrew 与模拟器支持可能滞后，新版本也可能引入回归。需要多个版本时分别导出、分别归档。

### 步骤 2：准备 homebrew 环境并备份

只针对自己的设备，按 NH Switch Guide 核对机型、固件支持、存储和备份要求。该指南包含机型差异和风险提示；本文不复制与设备引导/改装有关的步骤。保持设备接电，先通读当前指南再操作。主机系统更新可能影响 homebrew 或不受支持的数据，任天堂官方也对此有明确警告。

### 步骤 3：从自有主机导出密钥

在已准备好的环境中，按 Ryubing **Key Dump Guide** 使用 Lockpick_RCM：

- 从 `sysNAND` 导出本次必需的 `prod.keys`。
- 工具通常还会生成 `title.keys` 和 `dev.keys`；本次只取所需文件，其余隔离保存。
- 若确实需要导出 emuNAND 中自有内容的标题密钥，再按同一指南的 emuNAND 说明操作，并记录来源，避免混用两套环境。

把生成的文件从 microSD 的 `switch` 目录复制到上述仓库外目录。不要用手工输入、网页文本或他人文件替代工具输出。

### 步骤 4：从自有主机导出系统固件

按 Ryubing **Firmware Dump Guide**，在 Homebrew Menu 中使用 nxdumptool 的 **dump system update** 功能导出。保留完整原始输出，不要只挑“看起来需要”的文件，也不要修改内部文件名。

注意：nxdumptool 原仓库已于 2026-10-22 归档并标注项目停止维护；Ryubing 文档当前仍引用其 `nxdt_rw_poc` 路径。因此应从当前文档进入工具来源并核对状态，不要把旧视频中的下载包当作长期可靠来源。

### 步骤 5：封存原件并记录校验值

复制到 PC 后，确认复制已完成且文件非空，再安全弹出存储设备。对本地文件计算 SHA-256，例如：

```powershell
Get-FileHash -Algorithm SHA256 "D:\wrinkle26-data\console-a\01-keys\prod.keys"
Get-FileHash -Algorithm SHA256 "D:\wrinkle26-data\console-a\02-firmware\packages\firmware-<版本>.zip"
```

将哈希、文件大小和工具版本记入本地清单。哈希用于证明两次使用同一文件，**不能证明来源合法或内容完整**；完整性仍要靠 dump 工具校验和模拟器实际识别。

### 步骤 6：先用参考实现做本地可读性验证

如需确认“文件本身可被通用模拟器识别”，可在本机用 Ryujinx/Ryubing 做参考验证：

1. 通过 **File → Open Ryujinx Folder**，把 `prod.keys` 放入其 `system` 子目录；默认数据目录和 portable 模式的目录不要混淆。
2. 通过 **Tools → Install Firmware → Install from XCI/ZIP** 导入自有固件 ZIP；也可按该文档使用自有、未裁剪 XCI。
3. 重启后确认主界面能显示目标 **System Version**。

这一步只是参考实现的输入校验，不代表 Wrinkle26 已完成 Loader/Crypto 或固件支持，也不要求你把参考模拟器目录交给团队。

### 步骤 7：用于 Wrinkle26 时只交接非敏感信息

不要在此聊天、Issue、PR 或网盘中发送 `prod.keys`、固件 ZIP/目录。你应当向开发/调试人员提供的是：

- 本机绝对路径，例如 `D:\wrinkle26-data\console-a\01-keys\prod.keys`；
- 固件版本、来源工具与版本、文件大小；
- 必要的非敏感错误日志（删除密钥值、账号、序列号等内容）；
- 如有需要，本地清单中的非敏感字段。

待 M3 导入接口实现后，再由配置指向这些本地路径。真实资产测试只在本机或受控私有环境运行，公开 CI 继续使用合成 fixture/homebrew，不上传资产或包含资产的缓存与构建产物。

## 5. 完成验收清单

- [ ] 两类资产都来自自己的主机，未使用下载站、网盘或整合包。
- [ ] `prod.keys` 文件名准确、为工具原始纯文本，无多余 `.txt` 扩展名。
- [ ] 密钥覆盖目标固件所需代际；未把 `title.keys` 当作 `prod.keys`。
- [ ] 固件原始目录树完整，内部文件未改名；ZIP 由该原始 dump 生成。
- [ ] 固件版本、工具版本、日期与 SHA-256 已记录，原件有独立备份。
- [ ] 参考实现能识别固件版本，或已明确记录无法识别的原因。
- [ ] 所有资产位于仓库外；仓库 `git status` 中没有任何密钥、固件或游戏 dump。
- [ ] 日志、截图、Trace、CI 缓存和 Release 中没有密钥值或固件内容。
- [ ] 团队只收到本地路径和非敏感元数据，没有收到资产本体。

## 6. 常见注意事项与易错点

| 易错点 | 后果 | 正确做法 |
|---|---|---|
| 直接下载“通用密钥/最新固件” | 版权、恶意软件、版本不匹配和不可追溯风险 | 只从自有主机 dump；本文也不提供此类站点 |
| Windows 隐藏扩展名导致 `prod.keys.txt` | 模拟器找不到密钥 | 显示扩展名，确认文件名精确为 `prod.keys` |
| 用编辑器重排、复制到聊天或保存为带 BOM 的文本 | 条目丢失、解析失败、密钥泄露 | 保留工具原文件；调试时不展示内容 |
| 密钥过旧、固件过新 | 无法解密新密钥代际的内容 | 使用覆盖目标固件的自有新 dump，并记录版本组合 |
| 只准备 `title.keys` | 缺少通用系统密钥 | `prod.keys` 与 `title.keys` 用途不同，前者不能省略 |
| 混用 sysNAND/emuNAND 或不同主机的文件 | 标题权利、版本和来源不一致 | 同一测试矩阵固定来源，清单注明环境 |
| 扁平化固件目录、重命名内部文件或 ZIP 多套一层目录 | 导入失败或系统档案缺失 | 保留原始层级，按目标模拟器文档打包 |
| 把 Ryujinx 的 `system` 目录当成 Wrinkle26 目录 | 文件放了但本项目并未读取 | 参考实现与 Wrinkle26 分开；等待本项目配置接口 |
| 为追新立即升级主机 | homebrew 不兼容、数据风险、测试矩阵改变 | 先查当前指南，固定版本；不要盲目升级 |
| 把资产放进仓库、公开 CI 或调试附件 | 违反项目“资产零收录”红线 | 仓库外保存，公开测试只用合成/自制内容 |
| 依赖旧视频或第三方整合包 | 工具过时、链接被替换、文件被篡改 | 优先当前文字文档和项目发布页；核对维护状态 |
| 认为“最新固件一定最好” | 引入新回归且难以定位 | 保留多个已验证版本，用 Record/Replay 做差分 |

## 7. 参考网页资源（按用途选择）

以下均为**工具/流程文档或官方支持页**，不是密钥、固件或游戏下载来源。优先使用文字文档；NH Switch Guide 明确提醒视频教程容易过时且常伴随来源不明的预打包文件，因此本指南不列视频。

| 资源 | 来源与链接 | 适用场景 |
|---|---|---|
| NH Switch Guide | Nintendo Homebrew 社区协作指南：<https://switch.hacks.guide/> | 核对自有设备机型、homebrew 准备、备份和风险；不是任天堂官方文档 |
| Key Dump Guide | Ryubing Docs：<https://docs.ryujinx.app/guides/dumping/keys/> | 用 Lockpick_RCM 从自有主机导出 `prod.keys`，并确认输出文件名与 SD 卡位置 |
| Firmware Dump Guide | Ryubing Docs：<https://docs.ryujinx.app/guides/dumping/fw/> | 用 nxdumptool 的 `dump system update` 导出系统固件 |
| Setup & Configuration Guide | Ryubing Docs：<https://docs.ryujinx.app/guides/setup-guide/> | 在 Ryujinx/Ryubing 中放置 `prod.keys`、通过 XCI/ZIP 安装固件并验证 System Version；仅作参考实现流程 |
| nxdumptool 原仓库 | DarkMatterCore：<https://github.com/DarkMatterCore/nxdumptool> | 查看工具能力与源码背景；已于 2026-10-22 归档/停止维护，不作为“持续更新”的承诺 |
| Switch 系统更新支持 | 任天堂香港官方支持：<https://support.nintendo.com/hk/switch/support/system_update/index.html> | 查看系统版本和官方更新警告；**不是模拟器固件下载来源** |

## 8. 最终交接原则

你不需要、也不应该把两类文件的内容发给助手或团队。正确交付是：

> **资产本体留在你本机的仓库外目录；团队只获得本地路径、版本、来源工具、非敏感清单和错误现象。**

这样既能支持 M3 的真实内容验证，又能满足 Wrinkle26 的合规红线与确定性回归要求。
