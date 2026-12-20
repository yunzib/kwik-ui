// ============================================================================
// progressring.cpp — ProgressRing 圆环进度控件
//
// 视觉: 外层背景环 + 内层进度环（沿弧渐变、两端圆头）
// 渲染: Graphics::fillRing SDF 管线（UberSDF 同款）——每环仅 6 顶点 1 个 quad，
//       圆度/渐变/端帽全在 fragment 逐像素计算，零折线细分，无 miter 接缝
// 交互: 无（只读展示组件）
// ============================================================================

// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>


#include "kwik/element/progressring.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/path.h"
#include "kwik/core/ring_geom.h"
#include "kwik/render/graphics.h"
#include "kwik/render/command.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"

#include "kwik/std_umbrella.h"



// ============================================================================
// onMeasure — 尺寸测量
//
// 默认 120×120 正方形（圆环半径 = min(宽,高)/2，居中）
// ============================================================================
Size ProgressRing::onMeasure(Constraints constraints) {
    float w = 120.0f;
    float h = 120.0f;
    if (props.width.has_value()) w = *props.width;
    if (props.height.has_value()) h = *props.height;
    return constraints.constrain({w, h});
}

// ============================================================================
// onDraw — 绘制双层圆环
//
// ① 外环: 背景轨道（trackColor 单色弧线管线，全扫角）
// ② 内环: 进度环（96 色带短弧管线，startColor→endColor 逐段取色渐变）
//         roundCap=true 时两端各画一个圆头圆点（直径 = 带宽）
// 渲染: Graphics::strokePath 管线（gauge 已验证稳定），绕开逐段胶囊 drawSegment
//       （该方案在本渲染器上曾出现小方块/进度环消失）
// ============================================================================
void ProgressRing::onDraw(Graphics &graphics) {
    View::onDraw(graphics);

    graphics.save();    // 新录制域，消除父级②透传的 noop（否则 track/色带全部被抑制不提交）

    float l = frame.x + props.padding.left;
    float t = frame.y + props.padding.top;
    float w = frame.width - props.padding.horizontal();
    float h = frame.height - props.padding.vertical();
    if (w < 1.0f || h < 1.0f) return;

    // 中心/半径/角度/带宽统一走共享几何（ring_geom，与扩展 Chart gauge 同源）
    RingCenter c = ringCenterOf(l, t, w, h);
    if (c.r < 6.0f) return;

    const float PI = std::acos(-1.0f);
    float a0 = pp_.startAngle * (PI / 180.0f);
    float a1 = a0 + pp_.sweep * (PI / 180.0f);

    // 外环（像素带宽口径：外缘留 2px 边距）；内环与外环同中径（嵌入式）
    RingBand track = ringBandByThickness(c.r, pp_.trackThickness);
    float rT = track.midR;
    float rP = rT;
    if (rP - pp_.thickness * 0.5f < 2.0f) return;    // 空间不足（组件过小）

    // ── ① 外环：背景轨道（SDF 全扫角，单色 color0==color1）──
    //    sweep=360° 时 span=2π，fragment 跳过角度裁剪 → 闭合无缝；
    //    sweep<360° 时两端按 roundCap 收口
    graphics.fillRing(c.cx, c.cy, track.midR, track.halfW, a0, a1,
                      pp_.trackColor, pp_.trackColor, pp_.roundCap);

    // ── ② 内环：进度段（SDF 渐变弧，color0@a0 → color1@va）──
    //    渐变范围随 fillRatio 伸缩；两端圆头由 fragment 端帽圆盘完成
    float fillRatio = std::clamp(ratio(), 0.0f, 1.0f);
    float va = a0 + (a1 - a0) * fillRatio;
    if (fillRatio > 1e-4f) {
        graphics.fillRing(c.cx, c.cy, rP, pp_.thickness * 0.5f, a0, va,
                          pp_.startColor, pp_.endColor, pp_.roundCap);
    }

    graphics.restore();
}

// ============================================================================
// resolveThemeDefaults — 颜色主题解析
//   token 优先（@xxx → 对应字段）；未给 token 且仍透明 → 语义主题回填：
//   trackColor→outline（保持浅底可见的轨道轮廓）、startColor/endColor→primary
//   （主题默认单色进度环；渐变显式传色或 @token）。字面色非透明不覆盖。
// ============================================================================
void ProgressRing::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;
    auto c = [&](const char *p, Color &v) {
        auto it = tokens.find(p);
        if (it != tokens.end()) {
            if (auto tv = t.resolveToken(it->second)) {
                v = *tv;
                return true;
            }
        }
        return false;
    };
    if (!c("trackColor", pp_.trackColor))
        if (pp_.trackColor.isTransparent()) pp_.trackColor = t.colors.outline;
    if (!c("startColor", pp_.startColor))
        if (pp_.startColor.isTransparent()) pp_.startColor = t.colors.primary;
    if (!c("endColor", pp_.endColor))
        if (pp_.endColor.isTransparent()) pp_.endColor = t.colors.primary;
}

// ============================================================================
// getProperty — getProp("ringId", "value") 支持
// ============================================================================
std::string ProgressRing::getProperty(const char *name) const {
    if (strcmp(name, "value") == 0) { return std::to_string(pp_.value); }
    if (strcmp(name, "min") == 0) { return std::to_string(pp_.min); }
    if (strcmp(name, "max") == 0) { return std::to_string(pp_.max); }
    if (strcmp(name, "trackThickness") == 0) { return std::to_string(pp_.trackThickness); }
    return View::getProperty(name);
}



// ============================================================================
// setPropertyTyped — 类型安全增量更新（ref 绑定链路）
// ============================================================================
bool ProgressRing::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "value") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		pp_.value = *v;
		markDirty();
		return true;
	}
    // 外环样式动态更新（ref 绑定 / setProp typed）
    if (strcmp(name, "trackColor") == 0) {
        if (auto *c = std::get_if<Color>(&value)) {
            pp_.trackColor = *c;
            markDirty();
            return true;
        }
        return false;
    }
    if (strcmp(name, "trackThickness") == 0) {
        // typedToFloat 覆盖 double/string 双形态——命令式 setProp 传
        // '4' 字符串此前被 get_if<double> 拒绝（静默无效）
        auto v = typedToFloat(value);
        if (!v) { return false; }
        pp_.trackThickness = *v;
        markDirty();
        return true;
    }
    // min / max：自旧字符串版平移（typed 原缺失）
	if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		if (strcmp(name, "min") == 0) { pp_.min = *v; }
		else { pp_.max = *v; }
		markDirty();
		return true;
	}
    return View::setPropertyTyped(name, value);
}
