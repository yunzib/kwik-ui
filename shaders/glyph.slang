/**
 * @brief 字形着色器 (A8 位图路径)
 *
 * Sampler2DArray 为内置 combined image sampler，
 * 绑定于 binding(0,0)，与 GLSL sampler2DArray 完全等价。
 */
#include "clip_common.slang"

// ── Push Constants ───────────────────────────────────────────
struct GlyphPushConstants {
    float2 pos;
    float2 size;
    float4 uvRect;
    float4 color;
    float2 viewportSize;
    float textContrast;
    float pageIndex;
    float m00, m01, m02;    // ← 矩阵
    float m10, m11, m12;
    // ── SDF 圆角裁剪（0.2.10，物理屏幕空间；halfW<0 = 无裁剪哨兵）──
    float clipCx, clipCy, clipHalfW, clipHalfH, clipRadius;
};    // 总计 27 floats = 108B（镜像 C++ GlyphPushConstants）

[[vk::push_constant]] ConstantBuffer<GlyphPushConstants> pc;

// ── 字形位图 Combined Sampler ───────────────────────────────
[[vk::binding(0, 0)]]
Sampler2DArray glyphAtlas;

// ── Vertex → Fragment 传参 ─────────────────────────────────
struct VertOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 fragUV;
    [[vk::location(1)]] float4 fragColor;
};

// ── 顶点着色器 ──────────────────────────────────────────────
[shader("vertex")]
VertOutput vertexMain(float2 inPosition : ATTR0) {
    VertOutput o;
    float2 local = pc.pos + inPosition * pc.size;
    float2 world = float2(pc.m00 * local.x + pc.m01 * local.y + pc.m02,
                          pc.m10 * local.x + pc.m11 * local.y + pc.m12);
    // 物理像素对齐：字形按整像素栅格化（无 subpixel 偏移），若 quad 左上角落在
    // 小数像素（如布局 y=164.5 导致 top=165.5），NEAREST 采样坐标会落到纹素边界，
    // 舍入平局导致笔画错位/撕裂。将字形原点吸附到整数物理像素，保留 quad 尺寸。
    float2 glyphOrigin = float2(pc.m00 * pc.pos.x + pc.m01 * pc.pos.y + pc.m02,
                                pc.m10 * pc.pos.x + pc.m11 * pc.pos.y + pc.m12);
    world += floor(glyphOrigin + 0.5) - glyphOrigin;
    float2 ndc = world / pc.viewportSize * 2.0 - 1.0;   // 与 rect/image 同口径：world 直映射
    o.position = float4(ndc, 0.0, 1.0);
    o.fragUV = float2(lerp(pc.uvRect.x, pc.uvRect.z, inPosition.x),
                      lerp(pc.uvRect.y, pc.uvRect.w, inPosition.y));
    o.fragColor = pc.color;
    return o;
}

// ── 片段着色器 ──────────────────────────────────────────────
[shader("fragment")]
float4 fragmentMain(VertOutput input) : SV_Target0 {
    float alpha = glyphAtlas.Sample(float3(input.fragUV, pc.pageIndex)).r;
    float correctedAlpha = pow(alpha, 1.0 / pc.textContrast);
    // SDF 圆角裁剪（0.2.10）：片元覆盖率乘入 alpha（哨兵 halfW<0 时恒 1）
    float cov = clipCoverage(input.position, float4(pc.clipCx, pc.clipCy, pc.clipHalfW, pc.clipHalfH),
                             pc.clipRadius);
    return float4(pc.color.rgb, pc.color.a * correctedAlpha * cov);
}