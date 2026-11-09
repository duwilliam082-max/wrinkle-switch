// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Maxwell3D —— 3D 引擎 v0 骨架（M3.2 切片）。
//
// 寄存器偏移以"方法号（字偏移）"表达，事实重述自公开的 Maxwell 3D 引擎文档结构
// （参考实现仅用于核对偏移与机制，未搬运代码）：
//   nop @ byte 0x0100（word 0x40）；notify @ 0x0104（0x41，2 字）；
//   wait_for_idle @ 0x0110（0x44）；load_mme @ 0x0114（0x45..0x48）；
//   shadow_ram_control @ 0x0124（0x49）；go_idle @ 0x013C（0x4F）。
//
// 宏机制事实：
//   1. 方法 ≥ 0xE00 为宏调用垫（pad）；入口号 = ((method - 0xE00) >> 1) & 0x7F；
//      每垫占两个方法号（偶数垫 = 调用，奇数 = 参数续写——v0 不支持，显式报错）；
//   2. 宏上传：写 load_mme.instruction（0x46）把数据字追加到宏内存，
//      指针 load_mme.instruction_ptr（0x45）自增；
//   3. 宏绑定：写 load_mme.start_address（0x48）把数据（宏起始字偏移）记入
//      绑定表，游标 load_mme.start_address_ptr（0x47）自增；
//   4. 宏调用：命令字的数据字即宏参数（params[0] 自动装入 R1），
//      数据字耗尽（is_last_call）时执行宏；
//   5. 宏发射（Send）的方法写入被缓冲，由 Gpu 在宏执行后经正常方法路径回放
//      （进轨迹 + 写寄存器）；宏调用宏 → 显式报错（防递归失控）。
//
// M3.3 起接入 3D 绘制路径 v0：写 draw.end 触发绘制翻译（断言式语义子集——
// Triangles/Strip/Fan 拓扑、索引绘制、流 0、rt[0] RGBA8 Pitch、视口 0 标准变换），
// 产出 RHI DrawTriangles 命令。M3.5：属性任意槽绑定（扫描 32 槽按格式识别
// 位置/颜色）+ 帧缓冲混合（D3D/GL 编码归一化到 RHI 规范枚举）。
// 骨架的既有验收面保持：宏程序可上传、绑定、确定性执行，
// 其发射的方法写入进引擎寄存器与轨迹（宏发射 draw.end 同样触发绘制——真实流形态）。
// 未知寄存器写一律 OutOfRange（断言式，不静默吞掉）。
// 其余 3D 管线语义（深度 / 着色器绑定 / 多顶点流 / 多渲染目标）属后续切片。
#pragma once

#include <array>
#include <bit>
#include <optional>
#include <utility>
#include <vector>

#include "core/gpu/macro_interpreter.hpp"
#include "core/interface/result.hpp"
#include "core/interface/types.hpp"
#include "rhi/rhi.hpp"

namespace wrinkle::gpu {

/// maxwell_3d 寄存器与宏机制事实值。
namespace maxwell {

inline constexpr u32 kNumRegisters = 0xE00;        // 常规寄存器文件（宏垫不占其中）
inline constexpr u32 kMacroRegistersStart = 0xE00; // 首个宏调用垫
inline constexpr u32 kMacroEntryCount = 0x80;      // 宏绑定表大小
inline constexpr u32 kMaxMacroCodeWords = 0x10000; // 宏内存上限（字数）
inline constexpr u32 kUnboundMacro = 0xFFFF'FFFFu; // 绑定表哨兵

// 关键寄存器方法号（事实；完整语义表见 kMaxwellRegisters）。
inline constexpr u32 kRegNop = 0x40;              // byte 0x0100
inline constexpr u32 kRegNotify = 0x41;           // byte 0x0104
inline constexpr u32 kRegWaitForIdle = 0x44;      // byte 0x0110
inline constexpr u32 kRegLoadMmeInstrPtr = 0x45;  // byte 0x0114
inline constexpr u32 kRegLoadMmeInstr = 0x46;     // 写 → 上传宏代码字
inline constexpr u32 kRegLoadMmeStartPtr = 0x47;
inline constexpr u32 kRegLoadMmeStartAddr = 0x48; // 写 → 绑定宏
inline constexpr u32 kRegShadowRamControl = 0x49; // byte 0x0124
inline constexpr u32 kRegGoIdle = 0x4F;           // byte 0x013C

// ---- 3D 绘制路径事实（M3.3，偏移重述自公开的 Maxwell 3D 寄存器布局）----
// 渲染目标 rt[0]（RenderTargetConfig，16 字/RT）@ byte 0x0800。
inline constexpr u32 kRegRt0AddrUpper = 0x200;
inline constexpr u32 kRegRt0AddrLower = 0x201;
inline constexpr u32 kRegRt0Width = 0x202;
inline constexpr u32 kRegRt0Height = 0x203;
inline constexpr u32 kRegRt0Format = 0x204;
inline constexpr u32 kRtFormatA8R8G8B8Unorm = 0xCF;  // Tegra::RenderTargetFormat 共享枚举
// 视口 0（ViewportTransform，8 字/视口）@ byte 0x0A00。
inline constexpr u32 kRegViewport0ScaleX = 0x280;
inline constexpr u32 kRegViewport0ScaleY = 0x281;
inline constexpr u32 kRegViewport0ScaleZ = 0x282;
inline constexpr u32 kRegViewport0TranslateX = 0x283;
inline constexpr u32 kRegViewport0TranslateY = 0x284;
inline constexpr u32 kRegViewport0TranslateZ = 0x285;
// 顶点缓冲范围（VertexBuffer）@ byte 0x0D74。
inline constexpr u32 kRegVertexBufferFirst = 0x35D;
inline constexpr u32 kRegVertexBufferCount = 0x35E;
// 顶点属性格式（VertexAttribute，每属性 1 字：buffer bits 0:4、constant bit 6、
// offset bits 7:20、size bits 21:26、type bits 27:29）@ byte 0x1160（32 槽）。
inline constexpr u32 kRegVertexAttrib0 = 0x458;
inline constexpr u32 kNumVertexAttributes = 32;
inline constexpr u32 kAttribSizeInvalid = 0x0;    // size = Invalid → 该槽未用
inline constexpr u32 kAttribSizeR32G32 = 0x04;    // 2 × f32
inline constexpr u32 kAttribSizeR8G8B8A8 = 0x0A;  // 4 × u8
inline constexpr u32 kAttribTypeUnorm = 2;
inline constexpr u32 kAttribTypeFloat = 7;
// 绘制（Draw，2 字）@ byte 0x1614：end 写触发绘制；begin 的 bits 0:15 为拓扑。
inline constexpr u32 kRegDrawEnd = 0x585;
inline constexpr u32 kRegDrawBegin = 0x586;
inline constexpr u32 kTopologyTriangles = 0x4;
inline constexpr u32 kTopologyTriangleStrip = 0x5;
inline constexpr u32 kTopologyTriangleFan = 0x6;
// 顶点流 0（VertexStream，4 字/流）@ byte 0x1C00：stride bits 0:12、enable bit 12。
inline constexpr u32 kRegVertexStream0Layout = 0x700;
inline constexpr u32 kRegVertexStream0AddrUpper = 0x701;
inline constexpr u32 kRegVertexStream0AddrLower = 0x702;
// 索引缓冲（IndexBuffer，8 字）@ byte 0x17C8：start/limit 地址、format、first、count。
// IndexFormat：U8=0x0、U16=0x1、U32=0x2。index_buffer.count ≠ 0 → 索引绘制。
inline constexpr u32 kRegIndexBufferStartHigh = 0x5F2;
inline constexpr u32 kRegIndexBufferStartLow = 0x5F3;
inline constexpr u32 kRegIndexBufferLimitHigh = 0x5F4;
inline constexpr u32 kRegIndexBufferLimitLow = 0x5F5;
inline constexpr u32 kRegIndexBufferFormat = 0x5F6;
inline constexpr u32 kRegIndexBufferFirst = 0x5F7;
inline constexpr u32 kRegIndexBufferCount = 0x5F8;
inline constexpr u32 kIndexFormatUnsignedByte = 0x0;
inline constexpr u32 kIndexFormatUnsignedShort = 0x1;
inline constexpr u32 kIndexFormatUnsignedInt = 0x2;
// ---- 深度（M3.6，事实重述自公开布局）----
// Zeta（5 字）@ byte 0x0FE0：address_high/low、format、tile_mode、array_pitch。
inline constexpr u32 kRegZetaAddrUpper = 0x3F8;
inline constexpr u32 kRegZetaAddrLower = 0x3F9;
inline constexpr u32 kRegZetaFormat = 0x3FA;
inline constexpr u32 kRegZetaTileMode = 0x3FB;
inline constexpr u32 kRegZetaArrayPitch = 0x3FC;
// ZetaSize（3 字）@ byte 0x1228：width、height、depth/dim_control。
inline constexpr u32 kRegZetaWidth = 0x48A;
inline constexpr u32 kRegZetaHeight = 0x48B;
inline constexpr u32 kZetaFormatZ32Float = 0xA;  // Tegra::DepthFormat::Z32_FLOAT
// 深度测试 / zeta 绑定 / 清除值：ComparisonOp 编码 D3D 1..8 / GL 0x200..0x207。
inline constexpr u32 kRegDepthTestEnable = 0x4B3;   // byte 0x12CC
inline constexpr u32 kRegDepthTestFunc = 0x4C3;     // byte 0x130C
inline constexpr u32 kRegDepthWriteEnabled = 0x4BA; // byte 0x12E8
inline constexpr u32 kRegZetaEnable = 0x54E;        // byte 0x1538
inline constexpr u32 kRegClearDepth = 0x364;        // byte 0x0D90（f32 位型）
inline constexpr u32 kAttribSizeR32G32B32A32 = 0x01;  // 4 × f32（带 Z 的位置）
// ---- 顶点着色器（M3.7，事实重述自公开布局）----
// program_region（u64）@ byte 0x1608；pipelines[6]（每 0x40 字节 = 16 字）@ byte 0x2000：
// word0 = enable(bit0) + program(bits4:7, ShaderType)；word1 = offset（程序区内字节偏移）；
// word3 = register_count；word4 = binding_group。ShaderType：VertexA=0..Pixel=5，
// 其中 VertexB 恒启用（enable 位不是其生效条件）。
inline constexpr u32 kRegProgramRegionUpper = 0x602;
inline constexpr u32 kRegProgramRegionLower = 0x603;
inline constexpr u32 kPipelineCount = 6;
inline constexpr u32 kPipelineStride = 16;  // 字/管线
inline constexpr u32 kRegPipeline0 = 0x800;
inline constexpr u32 kShaderTypeVertexB = 1;
// ---- 混合（M3.5，事实重述自公开布局）----
// Blend（17 字）@ byte 0x133C：separate_alpha/color_op/color_source/color_dest/
// alpha_op/alpha_source/enable_global_color_key/alpha_dest/single_rop_control_enable/
// enable[0..7]。方程编码：Add = 1（D3D）/ 0x8006（GL）等；因子编码见 map_blend_*。
inline constexpr u32 kRegBlendPerTargetEnabled = 0x4B9;  // byte 0x12E4
inline constexpr u32 kRegBlendSeparateAlpha = 0x4CF;
inline constexpr u32 kRegBlendColorOp = 0x4D0;
inline constexpr u32 kRegBlendColorSource = 0x4D1;
inline constexpr u32 kRegBlendColorDest = 0x4D2;
inline constexpr u32 kRegBlendAlphaOp = 0x4D3;
inline constexpr u32 kRegBlendAlphaSource = 0x4D4;
inline constexpr u32 kRegBlendAlphaDest = 0x4D6;
inline constexpr u32 kRegBlendEnable0 = 0x4D8;  // enable[0]；enable[1..7] = 0x4D9..0x4DF
// blend_per_target[0]（BlendPerTarget，8 字/目标）@ byte 0x1E00：
// separate_alpha/color_op/color_source/color_dest/alpha_op/alpha_source/alpha_dest/pad。
inline constexpr u32 kRegBlendPerTarget0SeparateAlpha = 0x780;
inline constexpr u32 kRegBlendPerTarget0ColorOp = 0x781;
inline constexpr u32 kRegBlendPerTarget0ColorSource = 0x782;
inline constexpr u32 kRegBlendPerTarget0ColorDest = 0x783;
inline constexpr u32 kRegBlendPerTarget0AlphaOp = 0x784;
inline constexpr u32 kRegBlendPerTarget0AlphaSource = 0x785;
inline constexpr u32 kRegBlendPerTarget0AlphaDest = 0x786;

}  // namespace maxwell

/// 寄存器语义数据表：方法号 → 名称。表外的方法号即"未知"，写入报错。
struct MaxwellRegisterDesc {
    u32 method;
    const char* name;
};

inline constexpr MaxwellRegisterDesc kMaxwellRegisters[]{
    {0x40, "nop"},
    {0x41, "notify"},     {0x42, "notify.pad"},
    {0x44, "wait_for_idle"},
    {0x45, "load_mme.instruction_ptr"}, {0x46, "load_mme.instruction"},
    {0x47, "load_mme.start_address_ptr"}, {0x48, "load_mme.start_address"},
    {0x49, "shadow_ram_control"},
    {0x4F, "go_idle"},
    // 3D 绘制路径（M3.3）
    {0x200, "rt0.addr_upper"},  {0x201, "rt0.addr_lower"},
    {0x202, "rt0.width"},       {0x203, "rt0.height"},
    {0x204, "rt0.format"},
    {0x280, "viewport0.scale_x"},      {0x281, "viewport0.scale_y"},
    {0x282, "viewport0.scale_z"},      {0x283, "viewport0.translate_x"},
    {0x284, "viewport0.translate_y"},  {0x285, "viewport0.translate_z"},
    {0x35D, "vertex_buffer.first"},    {0x35E, "vertex_buffer.count"},
    {0x364, "clear_depth"},
    {0x3F8, "zeta.addr_upper"},        {0x3F9, "zeta.addr_lower"},
    {0x3FA, "zeta.format"},            {0x3FB, "zeta.tile_mode"},
    {0x3FC, "zeta.array_pitch"},
    {0x48A, "zeta_size.width"},        {0x48B, "zeta_size.height"},
    {0x48C, "zeta_size.depth"},
    {0x458, "vertex_attrib[0]"},       {0x459, "vertex_attrib[1]"},
    {0x45A, "vertex_attrib[2]"},       {0x45B, "vertex_attrib[3]"},
    {0x45C, "vertex_attrib[4]"},       {0x45D, "vertex_attrib[5]"},
    {0x45E, "vertex_attrib[6]"},       {0x45F, "vertex_attrib[7]"},
    {0x460, "vertex_attrib[8]"},       {0x461, "vertex_attrib[9]"},
    {0x462, "vertex_attrib[10]"},      {0x463, "vertex_attrib[11]"},
    {0x464, "vertex_attrib[12]"},      {0x465, "vertex_attrib[13]"},
    {0x466, "vertex_attrib[14]"},      {0x467, "vertex_attrib[15]"},
    {0x468, "vertex_attrib[16]"},      {0x469, "vertex_attrib[17]"},
    {0x46A, "vertex_attrib[18]"},      {0x46B, "vertex_attrib[19]"},
    {0x46C, "vertex_attrib[20]"},      {0x46D, "vertex_attrib[21]"},
    {0x46E, "vertex_attrib[22]"},      {0x46F, "vertex_attrib[23]"},
    {0x470, "vertex_attrib[24]"},      {0x471, "vertex_attrib[25]"},
    {0x472, "vertex_attrib[26]"},      {0x473, "vertex_attrib[27]"},
    {0x474, "vertex_attrib[28]"},      {0x475, "vertex_attrib[29]"},
    {0x476, "vertex_attrib[30]"},      {0x477, "vertex_attrib[31]"},
    {0x4B9, "blend_per_target_enabled"},
    {0x4B3, "depth_test_enable"},      {0x4BA, "depth_write_enabled"},
    {0x4C3, "depth_test_func"},
    {0x4CF, "blend.separate_alpha"},   {0x4D0, "blend.color_op"},
    {0x4D1, "blend.color_source"},     {0x4D2, "blend.color_dest"},
    {0x4D3, "blend.alpha_op"},         {0x4D4, "blend.alpha_source"},
    {0x4D5, "blend.enable_global_color_key"}, {0x4D6, "blend.alpha_dest"},
    {0x4D7, "blend.single_rop_control_enable"}, {0x4D8, "blend.enable[0]"},
    {0x585, "draw.end"},               {0x586, "draw.begin"},
    {0x54E, "zeta_enable"},
    {0x602, "program_region.upper"},   {0x603, "program_region.lower"},
    {0x5F2, "index_buffer.start_addr_high"}, {0x5F3, "index_buffer.start_addr_low"},
    {0x5F4, "index_buffer.limit_addr_high"},  {0x5F5, "index_buffer.limit_addr_low"},
    {0x5F6, "index_buffer.format"},
    {0x5F7, "index_buffer.first"},     {0x5F8, "index_buffer.count"},
    {0x700, "vertex_stream0.layout"},  {0x701, "vertex_stream0.addr_upper"},
    {0x702, "vertex_stream0.addr_lower"}, {0x703, "vertex_stream0.frequency"},
    {0x780, "blend_per_target[0].separate_alpha"}, {0x781, "blend_per_target[0].color_op"},
    {0x782, "blend_per_target[0].color_source"},   {0x783, "blend_per_target[0].color_dest"},
    {0x784, "blend_per_target[0].alpha_op"},       {0x785, "blend_per_target[0].alpha_source"},
    {0x786, "blend_per_target[0].alpha_dest"},
    {0x800, "pipeline[0].enable"},     {0x801, "pipeline[0].offset"},
    {0x802, "pipeline[0].reserved"},   {0x803, "pipeline[0].register_count"},
    {0x804, "pipeline[0].binding_group"},
    {0x810, "pipeline[1].enable"},     {0x811, "pipeline[1].offset"},
    {0x812, "pipeline[1].reserved"},   {0x813, "pipeline[1].register_count"},
    {0x814, "pipeline[1].binding_group"},
    {0x820, "pipeline[2].enable"},     {0x821, "pipeline[2].offset"},
    {0x822, "pipeline[2].reserved"},   {0x823, "pipeline[2].register_count"},
    {0x824, "pipeline[2].binding_group"},
    {0x830, "pipeline[3].enable"},     {0x831, "pipeline[3].offset"},
    {0x832, "pipeline[3].reserved"},   {0x833, "pipeline[3].register_count"},
    {0x834, "pipeline[3].binding_group"},
    {0x840, "pipeline[4].enable"},     {0x841, "pipeline[4].offset"},
    {0x842, "pipeline[4].reserved"},   {0x843, "pipeline[4].register_count"},
    {0x844, "pipeline[4].binding_group"},
    {0x850, "pipeline[5].enable"},     {0x851, "pipeline[5].offset"},
    {0x852, "pipeline[5].reserved"},   {0x853, "pipeline[5].register_count"},
    {0x854, "pipeline[5].binding_group"},
};

/// 查寄存器名；未知返回 nullptr。
[[nodiscard]] constexpr const char* maxwell_register_name(u32 method) noexcept {
    for (const MaxwellRegisterDesc& desc : kMaxwellRegisters) {
        if (desc.method == method) {
            return desc.name;
        }
    }
    return nullptr;
}

class Maxwell3D final {
public:
    Maxwell3D();

    Maxwell3D(const Maxwell3D&) = delete;
    Maxwell3D& operator=(const Maxwell3D&) = delete;

    /// 单方法写。is_last_call：本命令字的数据字已耗尽（宏参数齐备即执行）。
    /// 写 draw.end 触发绘制翻译——返回产生的 RHI 命令（与 Fermi2D 的 blit 同构）。
    [[nodiscard]] Result<std::optional<rhi::Command>> call_method(u32 method, u32 argument,
                                                                  bool is_last_call) noexcept;

    /// 读寄存器（观测 / 测试用；调用方保证 method < kNumRegisters）。
    [[nodiscard]] u32 reg(u32 method) const noexcept { return regs_[method]; }
    /// 宏绑定表（观测 / 测试用；entry < kMacroEntryCount）。
    [[nodiscard]] u32 macro_position(u32 entry) const noexcept {
        return macro_positions_[entry];
    }
    /// zeta 绑定开关（Gpu::tick 据此组深度清除）。
    [[nodiscard]] bool zeta_enabled() const noexcept {
        return regs_[maxwell::kRegZetaEnable] != 0;
    }
    /// zeta 表面引用（不校验——清除与绘制路径各自校验）。
    [[nodiscard]] rhi::DepthDesc zeta_surface() const noexcept;
    /// 深度清除值（f32 位型寄存器）。
    [[nodiscard]] float clear_depth_value() const noexcept {
        return std::bit_cast<float>(regs_[maxwell::kRegClearDepth]);
    }
    /// 宏发射队列（Gpu 在宏执行后回放；回放走正常方法路径 → 进轨迹）。
    [[nodiscard]] const std::vector<std::pair<u32, u32>>& emitted_methods() const noexcept {
        return emitted_;
    }
    /// 取走发射队列（回放方逐条分发；取走后为空——防止回放期间重入同一队列）。
    [[nodiscard]] std::vector<std::pair<u32, u32>> take_emitted_methods() noexcept {
        std::vector<std::pair<u32, u32>> result;
        result.swap(emitted_);
        return result;
    }
    void clear_emitted() noexcept { emitted_.clear(); }

    // ---- 宏解释器宿主接口（静态分发：Interpreter<Maxwell3D> 直接调用）----
    [[nodiscard]] Status macro_send(u32 method, u32 value) noexcept;
    [[nodiscard]] Result<u32> macro_read(u32 method) const noexcept;

private:
    /// 宏垫调用：缓冲参数，is_last_call 时查绑定表并执行宏。
    [[nodiscard]] Status call_macro_(u32 method, u32 argument, bool is_last_call) noexcept;
    /// 上传一个宏代码字（instruction_ptr 自增；越界显式报错）。
    [[nodiscard]] Status upload_macro_word_(u32 data) noexcept;
    /// 绑定宏（start_address_ptr 自增；表满显式报错）。
    [[nodiscard]] Status bind_macro_(u32 start_address) noexcept;
    /// 绘制翻译：断言式校验 v0 语义子集，产出 DrawTriangles 命令。
    [[nodiscard]] Result<rhi::Command> build_draw_() noexcept;

    u32 regs_[maxwell::kNumRegisters]{};
    std::vector<u32> macro_code_{};
    std::array<u32, maxwell::kMacroEntryCount> macro_positions_{};
    u32 macro_instr_ptr_{0};
    u32 macro_start_ptr_{0};
    bool macro_pending_{false};
    u32 active_macro_pad_{0};
    std::vector<u32> macro_params_{};
    macro::Interpreter<Maxwell3D> macro_interp_{};
    std::vector<std::pair<u32, u32>> emitted_{};
};

}  // namespace wrinkle::gpu
