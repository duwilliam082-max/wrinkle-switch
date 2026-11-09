// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// 用户自持密钥文件的解析与内存驻留（Loader/Crypto 首片，见 docs/project-plan.md 模块表）。
//
// 合规事实（docs/m3-user-assets.md）：
//   * 本模块只接受"用户从自己主机 dump"的外部文件（文本格式 `键名 = 十六进制值`，
//     即 Lockpick_RCM 等标准工具的输出格式）；密钥值只在内存驻留，
//     绝不内联、入库、写日志，也不出现在任何报告或摘要中。
//   * KeyReport / KeyParseDiag 只承载键名（公开命名约定）与计数/代际（非敏感元数据）。
//   * 错误消息全部为静态字面量，绝不包含键值。
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/interface/result.hpp"

namespace wrinkle::loader {

/// 解析失败时的结构化诊断（非敏感：只含行号与键名，超长键名截断）。
struct KeyParseDiag {
    u32 line{0};
    char name[64]{};  // NUL 结尾；可能为空串
};

/// 单个密钥族的非敏感摘要。族名 = 去掉 "_<两位十六进制代际>" 后缀的键名，
/// 例：`master_key_0a` → 族 `master_key`，代际 0x0A。
struct KeyFamilySummary {
    std::string name;
    u32 entry_count{0};
    std::optional<u32> max_generation;  // 仅当代际后缀存在时非空（0x00..0xFF）
};

/// 解析结果的非敏感报告：只含计数、族与代际，绝无键值。
struct KeyReport {
    u32 entry_count{0};
    u32 wildcard_count{0};                   // 带 '*' 前缀的条目（工具的派生标记）
    u32 family_count{0};
    std::vector<KeyFamilySummary> families;  // 按族名升序（确定性输出）

    /// 指定族名的摘要；不存在返回 nullptr。
    [[nodiscard]] const KeyFamilySummary* find_family(std::string_view name) const noexcept;
};

/// 内存中的密钥表。构造即解析完成；查询是冷路径线性查找。
class KeyVault {
public:
    /// 从文件加载（prod.keys / title.keys 同一文本格式）。路径不存在 → NotFound。
    /// diag 可为 nullptr；解析错误的行号/键名经此透传给调用方（缺陷 WRINKLE-1 修复）。
    static Result<KeyVault> load_from_file(std::string_view path,
                                           KeyParseDiag* diag = nullptr);

    /// 从文本解析。source 仅用于未来诊断扩展；diag 可为 nullptr（不要时省分配）。
    /// 解析是全有或全无：任何一行非法即整体失败（拒绝"静默跳过坏行"），
    /// 与 m3-user-assets.md §6"用编辑器重排/改文件导致条目丢失"的易错点对齐。
    static Result<KeyVault> parse(std::string_view text, KeyParseDiag* diag = nullptr);

    KeyVault() = default;

    /// 精确键名查询（区分大小写；值只进内存）。
    [[nodiscard]] std::optional<ConstByteSpan> find(std::string_view name) const noexcept;

    [[nodiscard]] const KeyReport& report() const noexcept { return report_; }

private:
    struct Entry {
        std::string name;
        std::vector<std::byte> value;
    };
    std::vector<Entry> entries_;  // 按出现顺序
    KeyReport report_;
};

}  // namespace wrinkle::loader
