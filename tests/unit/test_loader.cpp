// part A
#include "check.hpp"

#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "core/cpu/asm.hpp"
#include "core/cpu/cpu.hpp"
#include "core/interface/result.hpp"
#include "core/kernel/kernel.hpp"
#include "core/kernel/thread.hpp"
#include "core/kernel/trace.hpp"
#include "core/kernel/virtual_scheduler.hpp"
#include "core/loader/firmware_catalog.hpp"
#include "core/loader/key_vault.hpp"
#include "core/loader/nro.hpp"
#include "core/loader/nro_program.hpp"
#include "core/memory/page_table_memory.hpp"
#include "platform/file.hpp"

namespace {

using namespace wrinkle;
namespace fs = std::filesystem;

// 合成 prod.keys 文本：覆盖注释/空行/CRLF/大写十六进制/通配符/代际族。
// 全部为合成值，不是任何真实密钥材料。
constexpr std::string_view kSyntheticKeys =
    "# synthetic fixture - not real key material\n"
    "master_key_00 = 000102030405060708090A0B0C0D0E0F\n"
    "master_key_0a = 0102030405060708090A0B0C0D0E0F10\n"
    "titlekek_00 = 11223344\n"
    "package2_key = AABBCCDDEEFF0011\n"
    "*derived_flag_entry = 00112233\n"
    "\n"
    "; comment lines are ignored\n"
    "aes_kek_generation_source = 5501F29A93E6D25B7C9B814E7F98A021\n";

void test_parse_basic() {
    auto vault = loader::KeyVault::parse(kSyntheticKeys);
    WRINKLE_CHECK(vault.has_value());
    WRINKLE_CHECK_EQ(vault->report().entry_count, 6U);
    WRINKLE_CHECK_EQ(vault->report().wildcard_count, 1U);
    WRINKLE_CHECK_EQ(vault->report().family_count, 5U);

    const auto master_0a = vault->find("master_key_0a");
    WRINKLE_CHECK(master_0a.has_value());
    WRINKLE_CHECK_EQ(master_0a->size(), std::size_t{16});
    WRINKLE_CHECK_EQ((*master_0a)[0], std::byte{0x01});
    WRINKLE_CHECK_EQ((*master_0a)[15], std::byte{0x10});

    // 查询区分大小写；未知键名返回空；通配符前缀剥离后按裸名可查。
    WRINKLE_CHECK(!vault->find("MASTER_KEY_0A").has_value());
    WRINKLE_CHECK(!vault->find("nonexistent").has_value());
    WRINKLE_CHECK(vault->find("derived_flag_entry").has_value());
}

void test_parse_families() {
    auto vault = loader::KeyVault::parse(kSyntheticKeys);
    WRINKLE_CHECK(vault.has_value());
    const loader::KeyReport& report = vault->report();

    // 同族代际合并：master_key_00 + master_key_0a → master_key x2，最大代际 0x0A。
    const auto* master = report.find_family("master_key");
    WRINKLE_CHECK(master != nullptr);
    WRINKLE_CHECK_EQ(master->entry_count, 2U);
    WRINKLE_CHECK(master->max_generation.has_value());
    WRINKLE_CHECK_EQ(*master->max_generation, 0x0AU);

    // 无代际后缀的键单独成族；族列表按名称升序（确定性输出）。
    const auto* package2 = report.find_family("package2_key");
    WRINKLE_CHECK(package2 != nullptr);
    WRINKLE_CHECK_EQ(package2->entry_count, 1U);
    WRINKLE_CHECK(!package2->max_generation.has_value());
    WRINKLE_CHECK(report.families.size() >= 2);
    WRINKLE_CHECK(report.families[0].name < report.families[1].name);
    WRINKLE_CHECK(report.find_family("no_such_family") == nullptr);
}

void test_parse_tolerances() {
    // BOM + CRLF + 制表符 + 行内注释 + 大写十六进制。
    const std::string crlf = "\xEF\xBB\xBF"
                             "alpha = \t0A0B0C0D   # trailing comment\r\n"
                             "; comment line\r\n"
                             "beta=0E0F\r\n";
    auto vault = loader::KeyVault::parse(crlf);
    WRINKLE_CHECK(vault.has_value());
    WRINKLE_CHECK_EQ(vault->report().entry_count, 2U);
    const auto alpha = vault->find("alpha");
    WRINKLE_CHECK(alpha.has_value());
    WRINKLE_CHECK_EQ(alpha->size(), std::size_t{4});
    WRINKLE_CHECK_EQ((*alpha)[0], std::byte{0x0A});
    WRINKLE_CHECK(vault->find("beta").has_value());
}

void test_parse_errors() {
    using loader::KeyParseDiag;
    using loader::KeyVault;

    // 缺少 '='：报告行号；未传 diag 时不写入。
    {
        KeyParseDiag untouched{};
        auto r = KeyVault::parse("good = 0102\nbroken line here\n");
        WRINKLE_CHECK(!r.has_value());
        WRINKLE_CHECK_EQ(r.error().code, StatusCode::InvalidArgument);
        WRINKLE_CHECK_EQ(untouched.line, 0U);
    }
    {
        KeyParseDiag diag{};
        auto r = KeyVault::parse("a = 0102\nno_equals_here\n", &diag);
        WRINKLE_CHECK(!r.has_value());
        WRINKLE_CHECK_EQ(diag.line, 2U);
    }

    // 非法键名（数字开头）与重复键名（拒绝静默覆盖，m3-user-assets.md §6 易错点）。
    {
        KeyParseDiag diag{};
        auto r = KeyVault::parse("1bad = 0102\n", &diag);
        WRINKLE_CHECK(!r.has_value());
        WRINKLE_CHECK_EQ(diag.line, 1U);
    }
    {
        KeyParseDiag diag{};
        auto r = KeyVault::parse("dup = 0102\ndup = 0304\n", &diag);
        WRINKLE_CHECK(!r.has_value());
        WRINKLE_CHECK_EQ(diag.line, 2U);
        WRINKLE_CHECK(std::string_view{diag.name} == "dup");
    }

    // 空值 / 奇数长度 / 非十六进制 / 超长。
    {
        KeyParseDiag diag{};
        WRINKLE_CHECK(!KeyVault::parse("k =\n", &diag).has_value());
        WRINKLE_CHECK(!KeyVault::parse("k = 012\n", &diag).has_value());
        WRINKLE_CHECK(!KeyVault::parse("k = 01ZZ\n", &diag).has_value());
        const std::string too_long = "k = " + std::string(514, 'a') + "\n";
        auto r = KeyVault::parse(too_long, &diag);
        WRINKLE_CHECK(!r.has_value());
        WRINKLE_CHECK_EQ(r.error().code, StatusCode::OutOfRange);
    }

    // 全有或全无：坏行之前的合法行也不算数。
    {
        auto r = KeyVault::parse("good = 0102\nbad line\n");
        WRINKLE_CHECK(!r.has_value());
    }
}

void test_load_from_file() {
    constexpr const char* kPath = "wrinkle_loader_test_tmp.keys";
    const auto bytes = std::as_bytes(std::span{std::string_view{kSyntheticKeys}});
    WRINKLE_CHECK(platform::write_file(kPath, bytes));

    auto vault = loader::KeyVault::load_from_file(kPath);
    WRINKLE_CHECK(vault.has_value());
    WRINKLE_CHECK_EQ(vault->report().entry_count, 6U);

    auto missing = loader::KeyVault::load_from_file("wrinkle_loader_missing.keys");
    WRINKLE_CHECK(!missing.has_value());
    WRINKLE_CHECK_EQ(missing.error().code, StatusCode::NotFound);

    // WRINKLE-1 回归：文件加载路径必须透传 diag（行号到达调用方/CLI）。
    {
        constexpr const char* kBadPath = "wrinkle_loader_test_tmp_bad.keys";
        const std::string bad_text = "good = 0102\nbroken line here\n";
        WRINKLE_CHECK(platform::write_file(
            kBadPath, std::as_bytes(std::span{std::string_view{bad_text}})));
        loader::KeyParseDiag file_diag{};
        auto bad = loader::KeyVault::load_from_file(kBadPath, &file_diag);
        WRINKLE_CHECK(!bad.has_value());
        WRINKLE_CHECK_EQ(bad.error().code, StatusCode::InvalidArgument);
        WRINKLE_CHECK_EQ(file_diag.line, 2U);
        WRINKLE_CHECK_EQ(std::remove(kBadPath), 0);
    }

    WRINKLE_CHECK_EQ(std::remove(kPath), 0);
}

void test_parse_edge_cases() {
    using loader::KeyParseDiag;
    using loader::KeyVault;

    // WRINKLE-2：空 / 仅注释 / 仅 BOM → 解析成功但 0 条目（CLI 层据此退出 1）。
    {
        auto empty = KeyVault::parse("");
        WRINKLE_CHECK(empty.has_value());
        WRINKLE_CHECK_EQ(empty->report().entry_count, 0U);
        auto comments = KeyVault::parse("# only\n; comments\n\n");
        WRINKLE_CHECK(comments.has_value());
        WRINKLE_CHECK_EQ(comments->report().entry_count, 0U);
        auto bom_only = KeyVault::parse("\xEF\xBB\xBF");
        WRINKLE_CHECK(bom_only.has_value());
        WRINKLE_CHECK_EQ(bom_only->report().entry_count, 0U);
    }

    // WRINKLE-3：超长键名（>63 字符 diag 缓冲）——成功解析可查；失败时截断且不越界。
    {
        const std::string long_name(80, 'a');
        auto ok = KeyVault::parse(long_name + " = 0102\n");
        WRINKLE_CHECK(ok.has_value());
        WRINKLE_CHECK(ok->find(long_name).has_value());
    }
    {
        KeyParseDiag diag{};
        const std::string long_name(80, 'a');
        auto r = KeyVault::parse(long_name + " = 01ZZ\n", &diag);
        WRINKLE_CHECK(!r.has_value());
        const std::string_view stored{diag.name};
        WRINKLE_CHECK_EQ(stored.size(), std::size_t{63});
        WRINKLE_CHECK(stored == std::string_view{long_name}.substr(0, 63));
    }
}

void test_firmware_catalog() {
    // 构造合成固件布局：00/xx.nca、01/yy.NCA（大写扩展）、01/sub/zz.nca、top.nsp。
    const std::string root = "wrinkle_loader_test_tmp_fw";
    std::error_code ec;
    fs::remove_all(root, ec);
    WRINKLE_CHECK(fs::create_directories(root + "/00", ec));
    WRINKLE_CHECK(fs::create_directories(root + "/01/sub", ec));

    const auto fill = [&](const std::string& path, std::size_t n) {
        WRINKLE_CHECK(platform::write_file(path, std::vector<std::byte>(n, std::byte{0xA5})));
    };
    fill(root + "/00/aaaa.nca", 1000);
    fill(root + "/01/bbbb.NCA", 2000);
    fill(root + "/01/sub/cccc.nca", 3000);
    fill(root + "/sysupdate.nsp", 4096);
    fill(root + "/notes.txt", 16);  // 非目标扩展，不计入

    auto report = loader::scan_firmware_directory(root);
    WRINKLE_CHECK(report.has_value());
    WRINKLE_CHECK_EQ(report->nca_count, 3U);
    WRINKLE_CHECK_EQ(report->nsp_count, 1U);
    WRINKLE_CHECK_EQ(report->directory_count, 2U);
    WRINKLE_CHECK_EQ(report->nca_bytes, u64{6000});

    // 目录不存在 → NotFound；随后清理。
    auto missing = loader::scan_firmware_directory("wrinkle_loader_missing_fw");
    WRINKLE_CHECK(!missing.has_value());
    WRINKLE_CHECK_EQ(missing.error().code, StatusCode::NotFound);

    WRINKLE_CHECK(fs::remove_all(root, ec) > 0);
}

// ---- NRO 解析 + MOD0 重定位（地基线 G1.3）----

/// 统一取错误码（成功返回 Ok，便于断言"必须成功/必须失败"）。
template <typename T>
StatusCode nro_code(const Result<T>& result) noexcept {
    return result.has_value() ? StatusCode::Ok : result.error().code;
}

/// 写小端 u32/u64 到合成镜像。
void put32(std::vector<std::byte>& bytes, u64 at, u32 value) noexcept {
    for (u32 i = 0; i < 4; ++i) {
        bytes[static_cast<std::size_t>(at + i)] = static_cast<std::byte>((value >> (8 * i)) & 0xFFu);
    }
}
void put64(std::vector<std::byte>& bytes, u64 at, u64 value) noexcept {
    for (u32 i = 0; i < 8; ++i) {
        bytes[static_cast<std::size_t>(at + i)] = static_cast<std::byte>((value >> (8 * i)) & 0xFFu);
    }
}
u64 get64(const std::vector<std::byte>& bytes, u64 at) noexcept {
    u64 value = 0;
    for (u32 i = 0; i < 8; ++i) {
        value |= static_cast<u64>(std::to_integer<u8>(bytes[static_cast<std::size_t>(at + i)]))
                 << (8 * i);
    }
    return value;
}

/// 合成 NRO：头(0x80) + MOD0(0x80) + .dynamic(0x9C) + RELA(0x180) +
/// RELR(0x200) + 数据目标(0x300..0x330)，file_size=0x400。
/// 全部合成字节，不含任何真实主机内容。
std::vector<std::byte> make_nro_fixture(bool with_mod0) {
    std::vector<std::byte> bytes(0x400, std::byte{});
    put32(bytes, 0x00, 0x14000002u);  // 入口指令（B +8）
    put32(bytes, 0x04, with_mod0 ? 0x80u : 0u);
    put32(bytes, 0x08, 0x454D4F48u);  // 'HOME'
    put32(bytes, 0x0C, 0x57455242u);  // 'BREW'
    put32(bytes, 0x10, loader::kNroMagic);
    put32(bytes, 0x18, 0x400u);  // file_size
    put32(bytes, 0x20, 0x80);    // text.offset
    put32(bytes, 0x24, 0x80);    // text.size
    put32(bytes, 0x28, 0x100);   // ro.offset
    put32(bytes, 0x2C, 0x80);    // ro.size
    put32(bytes, 0x30, 0x180);   // data.offset
    put32(bytes, 0x34, 0x280);   // data.size
    put32(bytes, 0x38, 0x40);    // header bss_size（MOD0 存在时被覆盖）

    // MOD0：dynamic 在 MOD0+0x1C = 0x9C；bss 区间 0x400..0x500。
    put32(bytes, 0x80, loader::kMod0Magic);
    put32(bytes, 0x84, 0x1C);
    put32(bytes, 0x88, 0x400);
    put32(bytes, 0x8C, 0x500);
    put32(bytes, 0x90, 0);
    put32(bytes, 0x94, 0);
    put32(bytes, 0x98, 0x400);  // module_offset

    // .dynamic：RELA + RELR + DT_NULL。
    put64(bytes, 0x9C + 0 * 16, loader::kDtRela);
    put64(bytes, 0x9C + 0 * 16 + 8, 0x180);
    put64(bytes, 0x9C + 1 * 16, loader::kDtRelasz);
    put64(bytes, 0x9C + 1 * 16 + 8, 48);
    put64(bytes, 0x9C + 2 * 16, loader::kDtRelaent);
    put64(bytes, 0x9C + 2 * 16 + 8, 24);
    put64(bytes, 0x9C + 3 * 16, loader::kDtRelr);
    put64(bytes, 0x9C + 3 * 16 + 8, 0x200);
    put64(bytes, 0x9C + 4 * 16, loader::kDtRelrsz);
    put64(bytes, 0x9C + 4 * 16 + 8, 16);
    put64(bytes, 0x9C + 5 * 16, loader::kDtRelrent);
    put64(bytes, 0x9C + 5 * 16 + 8, 8);
    put64(bytes, 0x9C + 6 * 16, loader::kDtNull);
    put64(bytes, 0x9C + 6 * 16 + 8, 0);

    // RELA×2：目标 0x300/0x308，addend 0x40/0x80。
    put64(bytes, 0x180 + 0 * 24, 0x300);
    put64(bytes, 0x180 + 0 * 24 + 8, loader::kRelocRelative);
    put64(bytes, 0x180 + 0 * 24 + 16, 0x40);
    put64(bytes, 0x180 + 1 * 24, 0x308);
    put64(bytes, 0x180 + 1 * 24 + 8, loader::kRelocRelative);
    put64(bytes, 0x180 + 1 * 24 + 16, 0x80);

    // RELR×2：偶数项 0x310（应用后 where=0x318）；位图 bit0/bit2 → 0x318/0x328。
    put64(bytes, 0x200, 0x310);
    put64(bytes, 0x208, 1u | (1ULL << 1) | (1ULL << 3));
    // RELR 目标处旧值（偶数项应用 = 旧值 + base）。
    put64(bytes, 0x310, 0x1000);
    put64(bytes, 0x318, 0x20);
    put64(bytes, 0x328, 0x30);
    return bytes;
}

void test_nro_relocation_golden() {
    constexpr VAddr kBase = 0x1'0000'0000ULL;
    const auto bytes = make_nro_fixture(true);
    auto module = loader::parse_nro(bytes, kBase);
    WRINKLE_CHECK(module.has_value());
    if (!module.has_value()) {
        return;
    }
    const auto& info = module->info;
    WRINKLE_CHECK_EQ(info.entry, kBase);
    WRINKLE_CHECK_EQ(info.file_size, 0x400u);
    WRINKLE_CHECK(info.homebrew_marker);
    WRINKLE_CHECK(info.has_mod0);
    WRINKLE_CHECK_EQ(info.bss_size, 0x100u);              // MOD0 bss_end−bss_start
    WRINKLE_CHECK_EQ(info.image_size, 0x2000u);           // 0x1000 文件 + 0x1000 bss
    WRINKLE_CHECK_EQ(info.segments[0].file_offset, 0x80u);
    WRINKLE_CHECK_EQ(info.segments[2].size, 0x280u);
    WRINKLE_CHECK_EQ(info.relocations_applied, 5u);       // 2 RELA + 1 偶数 RELR + 2 位图

    // 重定位黄金：RELA = base + addend；RELR = 旧值 + base。
    WRINKLE_CHECK_EQ(get64(module->image, 0x300), kBase + 0x40);
    WRINKLE_CHECK_EQ(get64(module->image, 0x308), kBase + 0x80);
    WRINKLE_CHECK_EQ(get64(module->image, 0x310), kBase + 0x1000);
    WRINKLE_CHECK_EQ(get64(module->image, 0x318), kBase + 0x20);
    WRINKLE_CHECK_EQ(get64(module->image, 0x328), kBase + 0x30);
    // 位图未命中位不得改动（0x320 保持零）。
    WRINKLE_CHECK_EQ(get64(module->image, 0x320), 0u);

    // 确定性：同输入双跑镜像逐字节一致。
    auto replay = loader::parse_nro(bytes, kBase);
    WRINKLE_CHECK(replay.has_value());
    WRINKLE_CHECK(replay->image == module->image);
    WRINKLE_CHECK_EQ(replay->info.relocations_applied, 5u);
}

void test_nro_without_mod0() {
    // 无 MOD0：头 bss 生效、无重定位、镜像仍页对齐。
    const auto bytes = make_nro_fixture(false);  // mod_offset = 0（.dynamic 残留不消费）
    auto module = loader::parse_nro(bytes, 0x8000'0000ULL);
    WRINKLE_CHECK(module.has_value());
    WRINKLE_CHECK(!module->info.has_mod0);
    WRINKLE_CHECK_EQ(module->info.bss_size, 0x40u);
    WRINKLE_CHECK_EQ(module->info.image_size, 0x2000u);  // 0x1000 + 0x1000
    WRINKLE_CHECK_EQ(module->info.relocations_applied, 0u);
    WRINKLE_CHECK_EQ(get64(module->image, 0x300), 0u);   // 重定位表未被应用
}

void test_nro_validation() {
    constexpr VAddr kBase = 0x1'0000'0000ULL;
    // 短于头 / 坏 magic / file_size 越界 / 段越界 / MOD0 坏 magic。
    {
        const std::vector<std::byte> tiny(0x40, std::byte{});
        auto r = loader::parse_nro(tiny, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::InvalidArgument);
    }
    {
        auto bytes = make_nro_fixture(true);
        put32(bytes, 0x10, 0xDEADBEEFu);
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::InvalidArgument);
    }
    {
        auto bytes = make_nro_fixture(true);
        put32(bytes, 0x18, 0x1000u);  // file_size > 实际字节
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::InvalidArgument);
    }
    {
        auto bytes = make_nro_fixture(true);
        put32(bytes, 0x34, 0x1000u);  // data.size 越出 file_size
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::InvalidArgument);
    }
    {
        auto bytes = make_nro_fixture(true);
        put32(bytes, 0x80, 0xDEADBEEFu);  // MOD0 magic 坏
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::InvalidArgument);
    }
    // 未支持的 RELA 类型（R_AARCH64_ABS64=257）→ Unsupported。
    {
        auto bytes = make_nro_fixture(true);
        put64(bytes, 0x180 + 8, 257);
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::Unsupported);
    }
    // DT_RELAENT 异常 → Unsupported；DT_RELASZ 非 24 倍数 → InvalidArgument。
    {
        auto bytes = make_nro_fixture(true);
        put64(bytes, 0x9C + 2 * 16 + 8, 16);
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::Unsupported);
    }
    {
        auto bytes = make_nro_fixture(true);
        put64(bytes, 0x9C + 1 * 16 + 8, 47);
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::InvalidArgument);
    }
    // 重定位目标越出镜像 → OutOfRange。
    {
        auto bytes = make_nro_fixture(true);
        put64(bytes, 0x180, 0x1FF9);  // +8 越过 0x2000
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::OutOfRange);
    }
    // .dynamic 指到 file_size 之外 → OutOfRange。
    {
        auto bytes = make_nro_fixture(true);
        put32(bytes, 0x84, 0x400);  // MOD0 + 0x400 = 0x480 > file_size 0x400
        auto r = loader::parse_nro(bytes, kBase);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::OutOfRange);
    }
}

// ---- G1.4 装载执行闭环 ----

namespace asm64 = wrinkle::asm64;

constexpr VAddr kNroCodePage = 0x1'0000'0000ULL;
constexpr VAddr kNroDataPage = 0x2'0000'0000ULL;
constexpr VAddr kNroLoadBase = 0x3'0000'0000ULL;

/// 装载闭环 harness：内存 / CPU / 虚拟时钟 / 内核 / 轨迹接收端。
struct NroGuestEnv {
    PageTableMemory memory;
    std::vector<std::byte> code_page;
    std::vector<std::byte> data_page;
    CpuBackend cpu;
    VirtualScheduler clock;
    Kernel kernel;
    TraceStore store;

    NroGuestEnv()
        : code_page(PageTableMemory::kPageSize, std::byte{}),
          data_page(PageTableMemory::kPageSize, std::byte{}),
          cpu(memory), clock(RunMode::Deterministic), kernel(cpu, memory, clock) {
        (void)memory.map(kNroCodePage, code_page.data(), code_page.size(),
                         MemFlags::Read | MemFlags::Write | MemFlags::Execute, MemoryType::Code);
        (void)memory.map(kNroDataPage, data_page.data(), data_page.size(),
                         MemFlags::Read | MemFlags::Write, MemoryType::Normal);
        kernel.set_trace_sink(&store);
    }
};

/// 可执行合成 NRO：
///   0x00 B→0x80（入口指令）；0x80 真实机器码（读回重定位结果 → Exit 退出码）；
///   0x100 MOD0；0x11C .dynamic；0x1A0 RELA×2；0x200 RELR×2；0x300 数据目标。
std::vector<std::byte> make_executable_nro() {
    std::vector<std::byte> bytes(0x400, std::byte{});
    put32(bytes, 0x00, asm64::b(0x20));  // 跳到 0x80（imm26 = 0x20 指令）
    put32(bytes, 0x04, 0x100);           // MOD0 偏移
    put32(bytes, 0x08, 0x454D4F48u);
    put32(bytes, 0x0C, 0x57455242u);
    put32(bytes, 0x10, loader::kNroMagic);
    put32(bytes, 0x18, 0x400);
    put32(bytes, 0x20, 0x80);   // text.offset
    put32(bytes, 0x24, 0x280);  // text.size
    put32(bytes, 0x28, 0x300);  // ro.offset
    put32(bytes, 0x2C, 0x40);   // ro.size
    put32(bytes, 0x30, 0x340);  // data.offset
    put32(bytes, 0x34, 0xC0);   // data.size
    put32(bytes, 0x38, 0x40);   // header bss_size

    // 代码：x1 = base+0x300；x0 = [x1]（RELA 写入的 base+0x40）；Exit(x0)。
    const std::array<u32, 5> code{
        asm64::movz(1, 0x0300),
        asm64::movk(1, 0, 1),
        asm64::movk(1, 3, 2),  // x1 = 0x3'0000'0300
        asm64::ldr_imm(0, 1, 0),
        asm64::svc(0),
    };
    for (u32 i = 0; i < code.size(); ++i) {
        put32(bytes, 0x80 + i * 4, code[i]);
    }

    // MOD0 @0x100：dynamic 在 0x11C；bss 0x400..0x500。
    put32(bytes, 0x100, loader::kMod0Magic);
    put32(bytes, 0x104, 0x1C);
    put32(bytes, 0x108, 0x400);
    put32(bytes, 0x10C, 0x500);
    put32(bytes, 0x110, 0);
    put32(bytes, 0x114, 0);
    put32(bytes, 0x118, 0x400);

    // .dynamic @0x11C（8 项）。
    put64(bytes, 0x11C + 0 * 16, loader::kDtRela);
    put64(bytes, 0x11C + 0 * 16 + 8, 0x1A0);
    put64(bytes, 0x11C + 1 * 16, loader::kDtRelasz);
    put64(bytes, 0x11C + 1 * 16 + 8, 48);
    put64(bytes, 0x11C + 2 * 16, loader::kDtRelaent);
    put64(bytes, 0x11C + 2 * 16 + 8, 24);
    put64(bytes, 0x11C + 3 * 16, loader::kDtRelr);
    put64(bytes, 0x11C + 3 * 16 + 8, 0x200);
    put64(bytes, 0x11C + 4 * 16, loader::kDtRelrsz);
    put64(bytes, 0x11C + 4 * 16 + 8, 16);
    put64(bytes, 0x11C + 5 * 16, loader::kDtRelrent);
    put64(bytes, 0x11C + 5 * 16 + 8, 8);
    put64(bytes, 0x11C + 6 * 16, loader::kDtNull);
    put64(bytes, 0x11C + 6 * 16 + 8, 0);

    // RELA×2 @0x1A0：目标 0x300/0x308。
    put64(bytes, 0x1A0, 0x300);
    put64(bytes, 0x1A0 + 8, loader::kRelocRelative);
    put64(bytes, 0x1A0 + 16, 0x40);
    put64(bytes, 0x1A0 + 24, 0x308);
    put64(bytes, 0x1A0 + 32, loader::kRelocRelative);
    put64(bytes, 0x1A0 + 40, 0x80);

    // RELR×2 @0x200。
    put64(bytes, 0x200, 0x310);
    put64(bytes, 0x208, 1u | (1ULL << 1) | (1ULL << 3));
    put64(bytes, 0x310, 0x1000);
    put64(bytes, 0x318, 0x20);
    put64(bytes, 0x328, 0x30);
    return bytes;
}

void test_nro_load_exec_golden() {
    const auto bytes = make_executable_nro();
    NroGuestEnv env;
    auto process = env.kernel.create_process();
    WRINKLE_CHECK(process.has_value());

    auto program = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process);
    WRINKLE_CHECK(program.has_value());
    if (!program.has_value()) {
        return;
    }
    // 装载期事实：镜像 / 区域 / 进程归属。
    WRINKLE_CHECK(program->loaded());
    WRINKLE_CHECK_EQ(program->info().entry, kNroLoadBase);
    WRINKLE_CHECK_EQ(program->image_size(), 0x2000u);
    WRINKLE_CHECK_EQ(program->info().relocations_applied, 5u);
    WRINKLE_CHECK_EQ(env.kernel.region_count(*process), std::size_t{2});
    const KRegion* code = env.kernel.query_region(*process, kNroLoadBase + 0x80);
    WRINKLE_CHECK(code != nullptr);
    WRINKLE_CHECK_EQ(code->state, region::kStateCode);
    WRINKLE_CHECK_EQ(code->perms, region::kPermRead | region::kPermExecute);
    const KRegion* bss = env.kernel.query_region(*process, kNroLoadBase + 0x1000);
    WRINKLE_CHECK(bss != nullptr);
    WRINKLE_CHECK_EQ(bss->perms, region::kPermRead | region::kPermWrite);
    // 进程隔离：默认进程查不到该区域。
    WRINKLE_CHECK(env.kernel.query_region(0, kNroLoadBase + 0x80) == nullptr);
    WRINKLE_CHECK_EQ(env.kernel.thread_process(0), *process);
    WRINKLE_CHECK_EQ(env.memory.type_of(kNroLoadBase), MemoryType::Code);

    // 真实执行：入口 B → LDR 读回 RELA 结果 → Exit(x0 = base+0x40)。
    const auto result = env.kernel.run(100'000);
    WRINKLE_CHECK(result.has_value());
    WRINKLE_CHECK(env.kernel.all_terminated());
    WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, kNroLoadBase + 0x40);

    // 映射内存中的五条重定位结果（真实执行路径读到的同一份缓冲）。
    WRINKLE_CHECK_EQ(get64(program->image(), 0x300), kNroLoadBase + 0x40);
    WRINKLE_CHECK_EQ(get64(program->image(), 0x308), kNroLoadBase + 0x80);
    WRINKLE_CHECK_EQ(get64(program->image(), 0x310), kNroLoadBase + 0x1000);
    WRINKLE_CHECK_EQ(get64(program->image(), 0x318), kNroLoadBase + 0x20);
    WRINKLE_CHECK_EQ(get64(program->image(), 0x328), kNroLoadBase + 0x30);

    // 轨迹：进程创建 / 线程创建 / 上下文切换 / SVC 入口均入回放网。
    bool has_process = false;
    bool has_thread = false;
    bool has_switch = false;
    bool has_svc = false;
    for (const std::string& line : env.store.lines()) {
        has_process |= line.starts_with("P ");
        has_thread |= line.starts_with("T ");
        has_switch |= line.starts_with("W ");
        has_svc |= line.starts_with("S ");
    }
    WRINKLE_CHECK(has_process);
    WRINKLE_CHECK(has_thread);
    WRINKLE_CHECK(has_switch);
    WRINKLE_CHECK(has_svc);
}

void test_nro_load_determinism_and_raii() {
    const auto bytes = make_executable_nro();
    // 双跑：两个独立环境，退出码 / ticks / 切换数 / 轨迹逐行一致。
    u64 first_exit = 0;
    u64 first_ticks = 0;
    u64 first_switches = 0;
    std::vector<std::string> first_trace;
    {
        NroGuestEnv env;
        auto process = env.kernel.create_process();
        WRINKLE_CHECK(process.has_value());
        auto program = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process);
        WRINKLE_CHECK(program.has_value());
        WRINKLE_CHECK(env.kernel.run(100'000).has_value());
        first_exit = env.kernel.thread_at(0).exit_code;
        first_ticks = env.kernel.total_ticks();
        first_switches = env.kernel.switch_count();
        first_trace = env.store.lines();
    }
    {
        NroGuestEnv env;
        auto process = env.kernel.create_process();
        WRINKLE_CHECK(process.has_value());
        auto program = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process);
        WRINKLE_CHECK(program.has_value());
        WRINKLE_CHECK(env.kernel.run(100'000).has_value());
        WRINKLE_CHECK_EQ(env.kernel.thread_at(0).exit_code, first_exit);
        WRINKLE_CHECK_EQ(env.kernel.total_ticks(), first_ticks);
        WRINKLE_CHECK_EQ(env.kernel.switch_count(), first_switches);
        WRINKLE_CHECK(env.store.lines() == first_trace);
    }

    // RAII 卸载：作用域退出后区域记录与底层映射均撤销。
    NroGuestEnv env;
    auto process = env.kernel.create_process();
    WRINKLE_CHECK(process.has_value());
    {
        auto program = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process);
        WRINKLE_CHECK(program.has_value());
        WRINKLE_CHECK_EQ(env.kernel.region_count(*process), std::size_t{2});
        WRINKLE_CHECK_EQ(env.memory.type_of(kNroLoadBase), MemoryType::Code);
        program->unload();
        WRINKLE_CHECK(!program->loaded());
    }
    WRINKLE_CHECK_EQ(env.kernel.region_count(*process), std::size_t{0});
    WRINKLE_CHECK_EQ(env.memory.type_of(kNroLoadBase), MemoryType::Unmapped);
}

void test_nro_load_validation() {
    const auto bytes = make_executable_nro();
    // 代码区无 X 权限 → PermissionDenied（且无半装载状态）。
    {
        NroGuestEnv env;
        auto process = env.kernel.create_process();
        WRINKLE_CHECK(process.has_value());
        loader::NroLoadConfig config;
        config.code_perms = region::kPermRead;
        auto r = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process, config);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::PermissionDenied);
        WRINKLE_CHECK_EQ(env.kernel.region_count(*process), std::size_t{0});
        WRINKLE_CHECK_EQ(env.memory.type_of(kNroLoadBase), MemoryType::Unmapped);
    }
    // 越界进程 / 非页对齐基址 / 坏 NRO → 显式错误。
    {
        NroGuestEnv env;
        auto r = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, 9);
        WRINKLE_CHECK_EQ(nro_code(r), StatusCode::OutOfRange);
        auto bad_base = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase + 1, 0);
        WRINKLE_CHECK_EQ(nro_code(bad_base), StatusCode::InvalidArgument);
        const std::vector<std::byte> tiny(0x20, std::byte{});
        auto bad_file = loader::load_nro(env.kernel, env.memory, tiny, kNroLoadBase, 0);
        WRINKLE_CHECK_EQ(nro_code(bad_file), StatusCode::InvalidArgument);
    }
    // 同进程重复装载 → 区域重叠拒绝；第一次装载状态不受影响（事务性）。
    {
        NroGuestEnv env;
        auto process = env.kernel.create_process();
        WRINKLE_CHECK(process.has_value());
        auto first = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process);
        WRINKLE_CHECK(first.has_value());
        auto second = loader::load_nro(env.kernel, env.memory, bytes, kNroLoadBase, *process);
        WRINKLE_CHECK_EQ(nro_code(second), StatusCode::InvalidArgument);
        WRINKLE_CHECK_EQ(env.kernel.region_count(*process), std::size_t{2});
        WRINKLE_CHECK_EQ(env.memory.type_of(kNroLoadBase), MemoryType::Code);
        WRINKLE_CHECK_EQ(get64(first->image(), 0x300), kNroLoadBase + 0x40);
    }
}

}  // namespace

int run_loader_suite() {
    test_parse_basic();
    test_parse_families();
    test_parse_tolerances();
    test_parse_errors();
    test_parse_edge_cases();
    test_load_from_file();
    test_firmware_catalog();
    test_nro_relocation_golden();
    test_nro_without_mod0();
    test_nro_validation();
    test_nro_load_exec_golden();
    test_nro_load_determinism_and_raii();
    test_nro_load_validation();
    return wrinkle::test::failure_counter();
}
