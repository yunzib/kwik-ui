/**
 * @brief 圆角裁剪 SDF 公共段（0.2.10：SDF 片元覆盖率取代 stencil-then-cover 全路径）
 *
 * 裁剪盒 = 宿主烘焙的物理屏幕空间圆角矩形（VulkanClipManager::SdfClip）：
 * clipBox = (cx, cy, halfW, halfH)，clipRadius = 圆角半径；halfW < 0 为
 * "无裁剪"哨兵（覆盖率恒 1，零额外开销）。
 *
 * 坐标系：直接用 SV_Position（像素中心 = 整数+0.5）评估。绘制侧 NDC 由
 * world 坐标直映射（rect/image/glyph/triangle 同一口径，不加半像素），
 * 内容像素中心到烘焙盒边恰为 ∓0.5：盒内首末像素 sd = -0.5 全覆盖，盒外
 * 邻像素 sd = +0.5 零覆盖，中间 1 物理像素过渡带 = 圆角抗锯齿（物理空间
 * 定宽，与 DPR 无关）。绘制侧若额外偏移半像素，内容边缘会与裁剪盒错位
 * （全屏背景在窗口首行/首列各只覆盖 50%，透出下层底色）。
 */

// ── 圆角矩形 SDF（与 rect.slang / image_common.slang 同算法）──
float clipSdRoundedRect(float2 p, float2 halfSize, float r) {
    float2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// ── 裁剪覆盖率：哨兵（halfW<0）恒 1 ──
float clipCoverage(float4 fragPosition, float4 clipBox, float clipRadius) {
    if (clipBox.z < 0.0) return 1.0;
    float cr  = min(clipRadius, min(clipBox.z, clipBox.w));
    float sdf = clipSdRoundedRect(fragPosition.xy - clipBox.xy, clipBox.zw, cr);
    return 1.0 - smoothstep(-0.5, 0.5, sdf);
}
