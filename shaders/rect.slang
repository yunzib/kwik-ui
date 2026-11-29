/**
 * @brief 圆角矩形着色器
 *
 * 支持 Fill(0) / Stroke(1) / Shadow(2) 三种绘制模式。
 * Push constants 布局 128 bytes，与 C++ PushConstants 对齐（已满额——
 * 0.2.10 SDF 圆角裁剪盒走 set 0 binding 0 的 clip UBO，每绘制按帧槽绑定）。
 */
#include "clip_common.slang"

// ── Push Constants ───────────────────────────────────────────
struct RectPushConstants {
    float2 topLeft;
    float2 size;
    float4 fillColor;
    float radius;
    float borderWidth;
    float _pad0;
    float _pad1;
    float4 borderColor;
    float opacity;
    uint  drawMode;        // 0=fill 1=stroke 2=shadow 3=segment 4=linear渐变 5=radial渐变
    float2 shadowOffset;   // 渐变复用：linear=起点 / radial=中心（相对 rect 左上）
    float shadowBlur;
    float sdfOffset;       // AA 外扩量：quad 外扩 e、size/radius 同步放大后，SDF 加回 e
                           // （圆角矩形 SDF 精确性质：sd(p,hs+e,r+e)=sd(p,hs,r)-e）。
                           // 栅格化只覆盖像素中心在 quad 内的片元，外扩给 AA 过渡带
                           // 外侧半带留出片元；shadow/segment 不外扩传 0
    float2 viewportSize;
    float m00, m01, m02;
    float m10, m11, m12;
    float2 gradientVec;    // ← 渐变：linear=终点-起点向量 / radial=(半径,0)
};

[[vk::push_constant]] ConstantBuffer<RectPushConstants> pc;

// ── SDF 圆角裁剪 UBO（set 0 binding 0，fragment；0.2.10）────────
// box=(cx,cy,halfW,halfH) 物理屏幕空间（halfW<0 = 无裁剪哨兵）、misc.x=radius，
// 32B 槽（3 帧槽 × 256B 步距，host-coherent，见 vulkan_rect_renderer.cpp）
struct ClipData {
    float4 box;
    float4 misc;
};
[[vk::binding(0, 0)]] ConstantBuffer<ClipData> clipUBO;

// ── Vertex → Fragment 传参 ─────────────────────────────────
struct VertOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 fragPos;
    [[vk::location(1)]] float4 fragFillColor;
    [[vk::location(2)]] float2 fragSize;
    [[vk::location(3)]] float  fragRadius;
    [[vk::location(4)]] float  fragBorderWidth;
    [[vk::location(5)]] float4 fragBorderColor;
    [[vk::location(6)]] float  fragOpacity;
    [[vk::location(7)]] uint   fragDrawMode;
    [[vk::location(8)]] float2 fragShadowOffset;
    [[vk::location(9)]] float  fragShadowBlur;
    [[vk::location(10)]] float2 fragViewportSize;
    [[vk::location(11)]] float2 fragGradientVec;
    [[vk::location(12)]] float  fragSdfOffset;
};

// ── 顶点着色器 ──────────────────────────────────────────────
[shader("vertex")]
VertOutput vertexMain(float2 inPosition : ATTR0) {
    VertOutput o;
    float2 local = pc.topLeft + inPosition * pc.size;
    // 矩阵变换：world = M * local
    float2 world = float2(pc.m00 * local.x + pc.m01 * local.y + pc.m02,
                          pc.m10 * local.x + pc.m11 * local.y + pc.m12);
    float2 ndc = (world + 0.5) / pc.viewportSize * 2.0 - 1.0;
    o.position = float4(ndc, 0.0, 1.0);
    o.fragPos          = inPosition;
    o.fragFillColor    = pc.fillColor;
    o.fragSize         = pc.size;
    o.fragRadius       = pc.radius;
    o.fragBorderWidth  = pc.borderWidth;
    o.fragBorderColor  = pc.borderColor;
    o.fragOpacity      = pc.opacity;
    o.fragDrawMode     = pc.drawMode;
    o.fragShadowOffset = pc.shadowOffset;
    o.fragGradientVec = pc.gradientVec;
    o.fragShadowBlur   = pc.shadowBlur;
    o.fragViewportSize = pc.viewportSize;
    o.fragSdfOffset    = pc.sdfOffset;
    return o;
}

// ── 圆角矩形 SDF ───────────────────────────────────────────
float sdRoundedRect(float2 p, float2 halfSize, float r) {
    float2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// 点到线段的精确欧几里得距离（与 EUI-NEO polygon.frag 同款）
float sdSegment(float2 p, float2 a, float2 b) {
    float2 ab = b - a;
    float t = clamp(dot(p - a, ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
    return length(p - (a + ab * t));
}

// ── 片段着色器 ──────────────────────────────────────────────
[shader("fragment")]
float4 fragmentMain(VertOutput input) : SV_Target0 {
    float2 center  = input.fragSize * 0.5;
    float  cr      = min(input.fragRadius, min(input.fragSize.x, input.fragSize.y) * 0.5);
    float2 pos     = input.fragPos * input.fragSize;
    // quad 已外扩 sdfOffset、size/radius 同步放大 → SDF 加回偏移 = 原始形状 SDF
    // （sd(p,hs+e,r+e)=sd(p,hs,r)-e 的精确逆运算），AA 过渡带两侧均有片元
    float  sdf     = sdRoundedRect(pos - center, input.fragSize * 0.5, cr) + input.fragSdfOffset;

    // 1 pixel NDC → 自适应抗锯齿
    float rawAA = length(fwidth(pos));
    float aa    = clamp(rawAA, 0.10, 0.6);

    // SDF 圆角裁剪覆盖率（UBO 哨兵 halfW<0 时恒 1），乘入各 mode 输出
    float clipCov = clipCoverage(input.position, clipUBO.box, clipUBO.misc.x);

    if (input.fragDrawMode == 3u) {
        // ── 胶囊（线段 + round cap）：fragBorderColor 复用为端点 a/b ──
        float2 a = input.fragBorderColor.xy;
        float2 b = input.fragBorderColor.zw;
        float sdfSeg = sdSegment(pos, a, b) - input.fragRadius;
        float alpha = (1.0 - smoothstep(-aa, aa, sdfSeg)) * input.fragOpacity;
        return float4(input.fragFillColor.rgb, input.fragFillColor.a * alpha * clipCov);
    }

    if (input.fragDrawMode == 4u) {
        // ── 线性渐变：pos 在 gradientVec 上的投影比例 t → color0↔color1 插值 ──
        float2 d = input.fragGradientVec;
        float t = clamp(dot(pos - input.fragShadowOffset, d) / max(dot(d, d), 1e-6), 0.0, 1.0);
        float4 col = lerp(input.fragFillColor, input.fragBorderColor, t);
        float alpha = (1.0 - smoothstep(-aa, aa, sdf)) * input.fragOpacity;
        return float4(col.rgb, col.a * alpha * clipCov);
    }
    if (input.fragDrawMode == 5u) {
        // ── 径向渐变：中心距离 / 半径 → t → 插值 ──
        float2 c = input.fragShadowOffset;
        float r = max(input.fragGradientVec.x, 1e-4);
        float t = clamp(length(pos - c) / r, 0.0, 1.0);
        float4 col = lerp(input.fragFillColor, input.fragBorderColor, t);
        float alpha = (1.0 - smoothstep(-aa, aa, sdf)) * input.fragOpacity;
        return float4(col.rgb, col.a * alpha * clipCov);
    }

    if (input.fragDrawMode == 2u) {
        // ── 阴影：单层高斯，quad 已按 pad 四周扩边（C++ 端 offset 折入 topLeft）──
        //    轮廓 = 原矩形圆角（radius 钳到 shadowHalf），扩边量经 gradientVec.x
        //    回传，SDF 半径缩回原矩形几何（扩边只扩 raster 区域不扩形状）。
        //    spread 经 gradientVec.y 回传（CSS 第 4 值）：SDF 平行偏移
        //    d -= spread——正值轮廓外扩（圆角随同 +spread），负值收缩
        //    （单边阴影：三边退进本体只露偏移侧）。
        //    衰减 = exp(−max(d,0)²/2σ²)，σ = blur/2（CSS 规范 blur = 2σ）：
        //    d<0（内部）钳到 0 → fall≡1——未钳位时 d² 让剪影内部向中心指数
        //    衰减成空心环，blur=0 硬阴影只剩发丝轮廓；外形外过渡带 ≈ blur，
        //    角落无台阶；blur=0 退化为 aa 级硬边─────────────────────
        float  pad    = input.fragGradientVec.x;
        float  spread = input.fragGradientVec.y;
        float2 shadowHalf = input.fragSize * 0.5 - float2(pad, pad);
        float  sr = min(input.fragRadius, min(shadowHalf.x, shadowHalf.y));
        float d = sdRoundedRect(pos - input.fragSize * 0.5, shadowHalf, sr) - spread;
        float dd = max(d, 0.0);
        float  sigma = max(input.fragShadowBlur, aa) * 0.5;
        float fall = exp(-dd * dd / (2.0 * sigma * sigma));
        float alpha = fall * input.fragOpacity;
        return float4(input.fragFillColor.rgb, input.fragFillColor.a * alpha * clipCov);
    } else if (input.fragDrawMode == 1u) {
        // ── 描边 ──────────────────────────────────────────────
        float2 innerHalf  = float2(0.5) - input.fragBorderWidth / input.fragSize;
        float2 innerSize  = input.fragSize * innerHalf;
        float  innerR     = max(cr - input.fragBorderWidth, 0.0);
        float  innerSDF   = sdRoundedRect(pos - center, innerSize, innerR) + input.fragSdfOffset;
        float  outerAlpha = 1.0 - smoothstep(-aa, aa, sdf);
        float  innerAlpha = 1.0 - smoothstep(-aa, aa, innerSDF);
        float  borderAlpha = (outerAlpha - innerAlpha) * input.fragOpacity;
        return float4(input.fragBorderColor.rgb, input.fragBorderColor.a * borderAlpha * clipCov);
    } else {
        // ── 填充 ──────────────────────────────────────────────
        float alpha = (1.0 - smoothstep(-aa, aa, sdf)) * input.fragOpacity;
        return float4(input.fragFillColor.rgb, input.fragFillColor.a * alpha * clipCov);
    }
}