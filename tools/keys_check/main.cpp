// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// wrinkle_keys —— 用户自持资产本地自检 CLI（m3-user-assets.md §5/§6 的验收辅助）。
//
// 用法：
//   wrinkle_keys <prod.keys 路径> [固件目录]
//
// 输出只有非敏感元数据（条目数 / 密钥族 / 最大代际 / NCA 计数）。
// 本工具在结构上无法显示密钥值：它从不调用 KeyVault::find 取值，
// KeyReport 中也不存在承载值的字段。
//
// 退出码：0 = 校验通过；1 = 用法错误或 keys 解析失败；2 = 固件目录无效或为空。
#include <cstdio>
#include <string>

#include "core/loader/firmware_catalog.hpp"
#include "core/loader/key_vault.hpp"

namespace {

void print_family(const wrinkle::loader::KeyFamilySummary& family) noexcept {
    if (family.max_generation.has_value()) {
        std::printf("    %-40s x%-3u max gen 0x%02X\n", family.name.c_str(),
                    family.entry_count, *family.max_generation);
    } else {
        std::printf("    %-40s x%-3u\n", family.name.c_str(), family.entry_count);
    }
}

}  // namespace

int main(int argc, char** argv) {
    using namespace wrinkle;
    using namespace wrinkle::loader;

    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "用法: wrinkle_keys <prod.keys 路径> [固件目录]\n");
        return 1;
    }

    const std::string keys_path{argv[1]};
    KeyParseDiag diag{};
    auto vault = KeyVault::load_from_file(keys_path, &diag);
    if (!vault.has_value()) {
        if (vault.error().code == StatusCode::NotFound) {
            std::fprintf(stderr,
                         "keys: 无法打开文件（检查路径与文件名，注意 Windows 隐藏扩展名 prod.keys.txt）\n");
        } else {
            std::fprintf(stderr, "keys: 解析失败: %.*s (第 %u 行)\n",
                         static_cast<int>(vault.error().message.size()),
                         vault.error().message.data(), diag.line);
        }
        return 1;
    }

    const KeyReport& report = vault->report();
    if (report.entry_count == 0) {
        std::fprintf(stderr, "keys: 文件可读但没有任何条目\n");
        return 1;
    }

    std::printf("wrinkle_keys : 仅输出非敏感元数据，不显示、不存储任何密钥值\n");
    std::printf("  keys file    : %s\n", keys_path.c_str());
    std::printf("  entries      : %u (wildcard %u)\n", report.entry_count, report.wildcard_count);
    std::printf("  families     : %u\n", report.family_count);
    for (const KeyFamilySummary& family : report.families) {
        print_family(family);
    }

    if (argc == 3) {
        const std::string firmware_path{argv[2]};
        const auto firmware = scan_firmware_directory(firmware_path);
        if (!firmware.has_value()) {
            std::fprintf(stderr, "firmware: 目录不存在或不可读\n");
            return 2;
        }
        std::printf("  firmware dir : %s\n", firmware_path.c_str());
        std::printf("  nca files    : %u (%.1f MiB)\n", firmware->nca_count,
                    static_cast<double>(firmware->nca_bytes) / (1024.0 * 1024.0));
        std::printf("  nsp files    : %u\n", firmware->nsp_count);
        std::printf("  top dirs     : %u\n", firmware->directory_count);
        if (firmware->nca_count == 0 && firmware->nsp_count == 0) {
            std::fprintf(stderr,
                         "firmware: 目录里没有 .nca/.nsp —— 检查是否保留了 dump 工具的原始目录层级"
                         "（m3-user-assets.md §6：扁平化/改名会导致导入失败）\n");
            return 2;
        }
    }

    std::printf("  result       : OK\n");
    return 0;
}
