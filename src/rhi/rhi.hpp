// SPDX-FileCopyrightText: Copyright 2026 Wrinkle26 Contributors
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// RHI v0 —— 渲染硬件抽象的命令层（M3 合成路径）。
//
// 设计约束（对齐 project-plan.md 架构表）：
//   1. RHI 不理解 Maxwell/Fermi 寄存器语义：只接受"清屏 / 表面块传送"这类渲染级命令。
//   2. 命令是 POD（可 memcpy、可观测、可跨 ABI/RPC），由 GPU 前端翻译产生，
//      经 RenderPassView 提交给 IRenderBackend（见 core/interface/subsystems.hpp）。
//   3. SurfaceDesc 描述"显存里的一块表面"（地址/间距/尺寸/格式），这是渲染级事实，
//      不是引擎寄存器布局——引擎寄存器 → SurfaceDesc 的翻译发生在 GPU 前端。
#pragma once

#include <type_traits>

#include "core/interface/types.hpp"

namespace wrinkle::rhi {

/// v0 支持的表面格式。后续按 2D/3D 引擎格式表增量解锁（事实值见各引擎头）。
enum class Format : u32 {
    Unknown = 0,
    Rgba8Unorm = 1,  // 4 字节/像素；内存字节序 R,G,B,A
};

[[nodiscard]] constexpr u32 bytes_per_pixel(Format format) noexcept {
    return format == Format::Rgba8Unorm ? 4u : 0u;
}

/// 表面内存布局（渲染级抽象；枚举值对齐 2D 引擎的 layout 寄存器语义）。
enum class Layout : u32 {
    BlockLinear = 0,  // GOB 交织（地址算法见 core/gpu/texture/swizzle.hpp）
    Pitch = 1,        // 逐行线性
};

/// 像素矩形。硬件 blit 允许负坐标与裁剪，但 v0 软件后端采取断言式策略：
/// 只接受完全落在表面内的正矩形，越界即报错，绝不静默裁剪。
struct Rect {
    s32 x{0};
    s32 y{0};
    s32 w{0};
    s32 h{0};
};

/// DrawTriangles 的顶点引用与视口（渲染级抽象）。
/// 顶点数据留在显存（与 blit 的表面引用同构——后端执行期读取）；
/// v0 顶点布局固定为"位置 2×f32 + 颜色 RGBA8 UNorm"两个属性槽。

/// 图元拓扑（枚举值对齐 3D 引擎 draw.begin 的拓扑字段）。
enum class Topology : u32 {
    Triangles = 4,      // 每 3 个连续顶点一个三角形（count 须为 3 的倍数）
    TriangleStrip = 5,  // 连接带：三角形 t = (v[t], v[t+1], v[t+2])
    TriangleFan = 6,    // 扇形：三角形 t = (v[0], v[t+1], v[t+2])
};

/// 索引格式（枚举值对齐 3D 引擎 IndexFormat）。
enum class IndexFormat : u32 {
    UnsignedByte = 0,
    UnsignedShort = 1,
    UnsignedInt = 2,
};

/// 混合方程（规范化枚举——引擎负责把硬件的 D3D/GL 两种编码映射到此）。
enum class BlendEquation : u32 {
    Add = 0,
    Subtract = 1,
    ReverseSubtract = 2,
    Min = 3,
    Max = 4,
};

/// 混合因子（规范化枚举）。逐通道求值：颜色因子取对应通道，
/// Alpha 因子取 Alpha 标量（GL 语义，对 Alpha 通道同样成立）。
enum class BlendFactor : u32 {
    Zero = 0,
    One = 1,
    SourceColor = 2,
    OneMinusSourceColor = 3,
    SourceAlpha = 4,
    OneMinusSourceAlpha = 5,
    DestColor = 6,
    OneMinusDestColor = 7,
    DestAlpha = 8,
    OneMinusDestAlpha = 9,
};

/// 帧缓冲混合状态（DrawTriangles 时生效）。
/// enable == 0 → 覆盖写（源像素直接写入）；非 0 → 按方程/因子混合。
/// R/G/B 通道用 color_*，A 通道用 alpha_*（分离混合语义）。
struct BlendDesc {
    u32 enable{0};
    BlendEquation color_op{BlendEquation::Add};
    BlendFactor color_source{BlendFactor::One};
    BlendFactor color_dest{BlendFactor::Zero};
    BlendEquation alpha_op{BlendEquation::Add};
    BlendFactor alpha_source{BlendFactor::One};
    BlendFactor alpha_dest{BlendFactor::Zero};
};

/// 深度比较（规范化；引擎负责把硬件的 D3D/GL 编码映射到此）。
enum class CompareOp : u32 {
    Never = 0,
    Less = 1,
    Equal = 2,
    LessEqual = 3,
    Greater = 4,
    NotEqual = 5,
    GreaterEqual = 6,
    Always = 7,
};

/// 深度测试状态 + zeta 表面引用（v0 契约：Z32F、Pitch、pitch = width × 4）。
/// Clear 命令复用本结构：addr != 0 即清除深度（enable 字段不参与清除）。
struct DepthDesc {
    u32 enable{0};         // 深度测试开关（DrawTriangles 时）
    u32 write_enable{0};   // 通过后写深度
    CompareOp func{CompareOp::Less};
    u64 addr{0};           // zeta 表面地址（0 = 未配置）
    u32 width{0};
    u32 height{0};
};

/// 顶点着色器引用（M3.7）：显存中的 u64 指令流（Maxwell ISA 编码，
/// 逐条解码至 EXIT；上限 instruction_cap 防失控）。
/// v0 着色器契约（输入/输出寄存器布局）：R1/R2/R3/R4 = 位置 x/y/z/w 位型、
/// R5 = 颜色 RGBA8；输出同构（R1-R4 = NDC 位置、R5 = 颜色）。
struct ShaderDesc {
    u32 enabled{0};
    u64 addr{0};                     // 指令流地址（program_region + offset）
    u32 instruction_cap{0x10000};    // 解码上限（无 EXIT 则报错）
};

struct DrawDesc {
    u64 vertex_addr{0};     // 顶点流地址（gpu::Memory）
    u32 vertex_stride{0};   // 字节/顶点
    u32 vertex_first{0};    // 首顶点索引（非索引绘制时枚举起点）
    u32 vertex_count{0};    // 顶点数（非索引绘制；索引绘制时忽略）
    u32 position_offset{0}; // 位置属性字节偏移（2×f32）
    u32 color_offset{0};    // 颜色属性字节偏移（4×u8 UNorm）
    float viewport_scale_x{0.0f};
    float viewport_scale_y{0.0f};
    float viewport_translate_x{0.0f};
    float viewport_translate_y{0.0f};
    // ---- 深度（M3.6）----
    u32 position_components{2};  // 位置分量数：2 = x,y；4 = x,y,z,w（z 参与深度，w 忽略）
    float viewport_scale_z{0.0f};
    float viewport_translate_z{0.0f};
    DepthDesc depth_test{};
    // ---- 顶点着色器（M3.7）----
    ShaderDesc vertex_shader{};
    // ---- 索引绘制（M3.4）：index_count == 0 → 非索引 ----
    u64 index_addr{0};      // 索引缓冲地址
    u32 index_first{0};     // 首索引（按元素计数）
    u32 index_count{0};     // 索引数
    IndexFormat index_format{IndexFormat::UnsignedShort};
    Topology topology{Topology::Triangles};
    // ---- 帧缓冲混合（M3.5）----
    BlendDesc blend{};
};

/// 显存表面描述（渲染级抽象，非引擎寄存器布局）。
struct SurfaceDesc {
    u64 addr{0};     // GPU 显存偏移（gpu::Memory）
    u32 width{0};    // 像素
    u32 height{0};   // 像素
    u32 pitch{0};    // Pitch：字节/行（≥ width * bytes_per_pixel）；BlockLinear：忽略（步长由 width 派生）
    Format format{Format::Unknown};
    Layout layout{Layout::Pitch};
    u32 block_height_log2{0};  // BlockLinear：垂直方向每 block 的 GOB 数 = 2^v（Pitch 时忽略）
};

/// RHI 命令（POD、固定大小）。RenderPassView::command_count 按本类型计数。
struct Command {
    enum class Kind : u32 {
        Clear = 1,        // 用 color 填充 dst 表面的像素区（间距填充字节不动，保持确定性）
        Blit = 2,         // src_rect → dst_rect 的块传送 / 最近邻缩放
        DrawTriangles = 3, // draw 引用的显存顶点按视口变换后光栅化到 dst（v0：2 属性槽）
    };

    Kind kind{Kind::Clear};
    /// Clear 填充色：RGBA8 打包为 A<<24 | B<<16 | G<<8 | R。
    /// 小端宿主直接按 u32 写入后，内存字节序即 R,G,B,A。
    u32 color{0};

    SurfaceDesc src{};   // Blit 源表面
    SurfaceDesc dst{};   // Clear / Blit / DrawTriangles 目标表面
    Rect src_rect{};     // Blit 源采样窗口：x/y 为采样原点整数部分；w/h 为名义尺寸（与 dst 同尺寸，实际采样范围由 step 决定且逐采样点校验）
    Rect dst_rect{};     // Blit 目标矩形
    /// 缩放步长（32.32 定点）：目标每前进一步，源前进的像素数。
    /// 最近邻采样：sample = src_rect.x + ((dst_x - dst_rect.x) * step_x >> 32)。
    /// 默认 1<<32 = 1:1 块传送。
    u64 step_x{1ULL << 32};
    u64 step_y{1ULL << 32};

    /// DrawTriangles：顶点引用与视口（其余字段不参与）。
    DrawDesc draw{};

    /// Clear：深度清除（depth.addr != 0 时同时把 zeta 表面填 depth_clear 的位型）。
    /// DrawTriangles：不参与（深度测试状态在 draw.depth_test）。
    DepthDesc depth{};
    float depth_clear{1.0f};
};

static_assert(std::is_trivially_copyable_v<Command>, "RHI command must be POD");
static_assert(std::is_trivially_copyable_v<SurfaceDesc>, "SurfaceDesc must be POD");
static_assert(std::is_trivially_copyable_v<Rect>, "Rect must be POD");

}  // namespace wrinkle::rhi
