// ============================================================================
// 模块实现: kwik.element.spinbox
//
// 实现要点:
//   1. 构造时创建内部 Input (type:"number"), 复用数字模式全部能力
//   2. 边框/箭头由 SpinBox 统一绘制 (内部 Input 无边框透明)
//   3. Tap 命中右缘箭头区 → 步进; Hover 高亮箭头
//   4. 值流: 字段 onChange 实时解析 → value/binding/onChange; 箭头 → clamp + 回写
//
// Bug修复记录:
//   [Bug1] onLayout: 字段铺满 SpinBox 全高度 (不再减 padding.vertical)
//          构造: setChromeSuppressed(true) 托管内部 Input 外观 → 不画自身背景/边框/聚焦框
//          → 消除 "小条" + 数字裁切不完整
//   [Bug2] onDraw: 加 graphics.save()/restore() — 消除父级②透传 noop 抑制
//          (progressring.cpp:57 同款保护, 注释: "消除父级②透传的 noop")
//          drawArrow: fillPath 三角形 → TextRenderPipeline ▲/▼ 文字
//          (datepicker.cpp:450-461 同款模式, 已验证稳定)
//          → 消除 hover 时箭头消失
// ============================================================================
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

#include "kwik/element/spinbox.h"
#include "kwik/element/view.h"
#include "kwik/element/input.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/core/log.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

// ── 内部工具: double → 最短文本 ──
// 与 Input::formatNumber 相同算法, 避免依赖其私有静态方法
static std::string fmtNum(double v) {
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, res.ptr);
}

// ============================================================================
// 构造
// ============================================================================
SpinBox::SpinBox() : SpinBox(ViewProps{}, SpinBoxProps{}) {}

SpinBox::SpinBox(ViewProps vp, SpinBoxProps sp)
    : View(std::move(vp)), sp_(std::move(sp)), lastParsedValue_(sp_.value), lastParsedProps_(sp_) {
    // 颜色默认留透明哨兵，由 resolveThemeDefaults 按主题 surface/outline 回填
    if (props.borderWidth == 0) props.borderWidth = 1.0f;
    if (props.borderRadius == 0) props.borderRadius = 4.0f;
    if (props.padding.left == 0 && props.padding.top == 0 && props.padding.right == 0 && props.padding.bottom == 0)
        props.padding = EdgeInsets{8, 12, 8, 12};

    // ── 创建内部数字输入字段 ──
    // 复用 Input 数字模式 (type:"number") 的过滤/光标/IME/焦点/提交校验;
    // min/max/step 下传给 Input, 使其在失焦/回车时自行 clamp + 对齐
    InputProps ip;
    ip.isNumber = true;
    ip.min = sp_.min;
    ip.max = sp_.max;
    ip.step = sp_.step;
    ip.placeholder = sp_.placeholder;
    ip.fontSize = sp_.fontSize;
    ip.textColor = sp_.textColor;
    ip.placeholderColor = sp_.placeholderColor;
    ip.cursorColor = sp_.cursorColor;
    ip.readOnly = sp_.readOnly;
    ip.value = fmtNum(sp_.value);

    // [Bug1修复] Input 聚焦框设透明:
    //   Input::onDraw 中 if(focused_) drawRoundedRectStroke(frame, ..., focusedBorderColor, 2.0f)
    //   会围绕字段画自身聚焦边框 → 形成视觉 "小条"
    //   设为透明 → Input 不画自身聚焦框; SpinBox::onDraw 122 行统一画整体聚焦边框
    ip.focusedBorderColor = Color{0, 0, 0, 0};

    ViewProps fvp;
    fvp.background = Color{0, 0, 0, 0};   // 透明, 背景由 SpinBox 统一画
    fvp.borderWidth = 0;                  // 无边框, 边框由 SpinBox 统一画
    // Input 自身 padding: 水平 12/10 提供文字内缩; 垂直 0 → 文本在 SpinBox 全高度内垂直居中
    fvp.padding = EdgeInsets{12, 0, 10, 0};

    auto field = std::make_unique<Input>(std::move(fvp), std::move(ip));
    field_ = field.get();
    // 内部 Input 由 SpinBox 托管外观：主题解析不得恢复其自绘边框/背景/聚焦框
    field_->setChromeSuppressed(true);
    // 字段文本每键变化 → 实时解析并同步 value (不做 clamp, 避免打断输入;
    // clamp/snap 由 Input 数字模式在失焦/回车提交时完成)
    field_->handlers.onChange = [this](const ChangeArgs &) { onFieldChange(); };
    addChild(std::move(field));
    syncFieldStyle();
}

// ============================================================================
// onMeasure — 字段测量 + 箭头区宽度
// ============================================================================
Size SpinBox::onMeasure(Constraints constraints) {
    float aw = sp_.arrowsWidth;
    Size fieldSize{0, sp_.fontSize * 1.4f + 8.0f};
    if (field_) {
        // 字段约束 = 自身约束内缩 padding 后再扣掉箭头区宽
        Constraints cc = constraints.inset(props.padding);
        cc.maxWidth = std::max(0.0f, cc.maxWidth - aw);
        fieldSize = field_->measure(cc);
    }
    float w = props.width.value_or(fieldSize.width + props.padding.horizontal() + aw);
    // [Bug1修复] 高度不加 padding.vertical: 字段铺满 SpinBox 全高度
    // (onLayout 中字段 y=frame.y, h=frame.height, 不减 padding)
    float h = props.height.value_or(fieldSize.height + props.padding.vertical());
    return constraints.constrain({w, h});
}

// ============================================================================
// onLayout — 字段铺满 SpinBox, 箭头区留右缘
// ============================================================================
void SpinBox::onLayout() {
    View::onLayout();
    if (!field_) return;

    // [Bug1修复] 字段占满整个 SpinBox 高度 (不减 SpinBox padding):
    //   旧: x=frame.x+padding.left, h=frame.height-padding.vertical → 36-24=12px → 文字裁切
    //   新: x=frame.x, h=frame.height → 36px → 字段内 text 垂直居中无裁切
    //   Input 自身 padding {0,12,0,10} 处理水平内缩 (左侧 12px, 右侧 10px), 垂直为 0
    float x = frame.x;
    float y = frame.y;
    float w = frame.width - sp_.arrowsWidth;
    float h = frame.height;
    field_->layout(Rect{x, y, std::max(0.0f, w), std::max(0.0f, h)});
}

// ============================================================================
// onDraw — 合成边框 + 分隔线 + 上下箭头
// ============================================================================
void SpinBox::onDraw(Graphics &graphics) {
    // ── 基类绘制: 背景/渐变/边框/阴影 ──
    View::onDraw(graphics);

    float aw = sp_.arrowsWidth;
    if (aw <= 0) return;

    // [Bug2修复] graphics.save() — 新建录制域, 消除父级②透传的 noop:
    //   当 SpinBox 自身未脏但子树脏时 (如 Input 光标闪烁), SpinBox 走②透传路径,
    //   此时 currentState_.noop = true, 后续 drawSegment/fillPath 全部被抑制不录制.
    //   save() 重置 noop=false, 确保分隔线 + 箭头始终被录制到命令树.
    //   参考: progressring.cpp:57 — "新录制域，消除父级②透传的 noop"
    graphics.save();

    // ── 聚焦边框覆盖: 聚焦时边框换高亮色 ──
    if (field_ && field_->isFocused() && props.borderWidth > 0)
        graphics.drawRoundedRectStroke(frame, props.borderRadius, sp_.focusedBorderColor, props.borderWidth);

    // ── 箭头区与字段区分隔线（主题分割线色）──
    float ax = frame.x + frame.width - aw;
    graphics.drawSegment(ax, frame.y + 2, ax, frame.y + frame.height - 2, 0.5f, theme().colors.divider);

    // ── 上/下箭头 (各自占据右缘区上/下半) ──
    float halfH = frame.height * 0.5f;
    drawArrow(graphics, true, Rect{ax, frame.y, aw, halfH});
    drawArrow(graphics, false, Rect{ax, frame.y + halfH, aw, halfH});

    // [Bug2修复] 与 save() 配对 — 恢复到基类 View::onDraw 之后的状态
    graphics.restore();
}

// ============================================================================
// drawArrow — 绘制单个箭头 (▲ / ▼ 文字三角形)
//
// [Bug2修复] 旧版使用 fillPath 三角形:
//   - fillPath 三角形的 AA feather h = sc * twiceArea / edgeLen ≈ 6px
//     对于 6px 高的微型三角形, AA 覆盖率极低 → 渲染为半透明/不可见
//   - 且在②透传路径下被 noop 抑制, 即使缓存也可能被 underlay 擦除
//
// 新版改用 TextRenderPipeline 文字三角形 (▲ / ▼):
//   - datepicker.cpp:450-461 已验证的稳定模式 (drawTextCached + save/restore)
//   - 字形在字体栅格化阶段确定, 无运行时 AA feather 问题
//   - 在 graphics.save() 域内录制, 不受②透传 noop 影响
// ============================================================================
void SpinBox::drawArrow(Graphics &g, bool up, const Rect &region) {
    // hover / pressed 高亮: 命中哪半区用哪色；按下在 hover 色上再压暗
    const int which = up ? 1 : 2;
    Color col = sp_.arrowColor;
    if (arrowPressed_ == which)
        col = interactionTone(sp_.arrowHoverColor, 0.78f);
    else if (arrowHovered_ == which)
        col = sp_.arrowHoverColor;

    // ▲ (U+25B2) / ▼ (U+25BC) — 与 datepicker 的 ‹/› 同款文字渲染模式
    const char *glyph = up ? "\xE2\x96\xB2" : "\xE2\x96\xBC";

    auto &pipe = TextRenderPipeline::instance();
    TextLayoutConfig cfg;
    cfg.maxWidth = region.width;    // 限制文字宽度不超过箭头区
    auto r = pipe.layoutText(glyph, pipe.activeFont(), 12.0f, cfg);
    pipe.ensureGlyphs(*r);

    // 保存/恢复: translate 定位 + 绘制, 避免污染父级坐标系
    g.save();
    g.translate(region.x + (region.width - r->totalWidth) * 0.5f,
                region.y + (region.height - r->totalHeight) * 0.5f);
    g.drawTextCached(r->glyphs, col);
    g.restore();
}

// ============================================================================
// onEvent — Tap 命中箭头步进 / Hover 高亮
// ============================================================================
bool SpinBox::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    updateInteractionState(event);    // 通用 hover/pressed 态跟踪（显式样式可用）
    // 事件 global 是滚动视口域，frame 是未滚动域——上溯滚动容器补偏移
    //（ScrollView 内滚动后箭头半区命中/hover 高亮判定不断偏；scroll=0 恒 0）
    Point comp = scrollCompensationOf(*this);
    switch (event.type) {
    case DispatchEvent::Type::Tap: {
        // 命中右缘箭头区 → 步进; 字段区由内部 Input 命中处理, 不会到这里
        float lx = event.globalX + comp.x - frame.x;
        float ly = event.globalY + comp.y - frame.y;
        if (arrowPressed_ != 0) {
            arrowPressed_ = 0;
            markDirty();
        }
        if (lx >= frame.width - sp_.arrowsWidth) {
            bool up = ly < frame.height * 0.5f;
            stepArrow(up ? +1 : -1);
            return true;
        }
        break;
    }
    case DispatchEvent::Type::PointerDown: {
        float lx = event.globalX + comp.x - frame.x;
        float ly = event.globalY + comp.y - frame.y;
        int hit = lx >= frame.width - sp_.arrowsWidth ? (ly < frame.height * 0.5f ? 1 : 2) : 0;
        if (hit != arrowPressed_) {
            arrowPressed_ = hit;
            markDirty();
        }
        break;
    }
    case DispatchEvent::Type::PointerUp:
    case DispatchEvent::Type::PointerCancel:
        if (arrowPressed_ != 0) {
            arrowPressed_ = 0;
            markDirty();
        }
        break;
    case DispatchEvent::Type::HoverMove: {
        // 箭头 hover 高亮 (字段区命中 Input, 不会到这里)
        float lx = event.globalX + comp.x - frame.x;
        float ly = event.globalY + comp.y - frame.y;
        int old = arrowHovered_;
        if (lx >= frame.width - sp_.arrowsWidth)
            arrowHovered_ = (ly < frame.height * 0.5f) ? 1 : 2;
        else
            arrowHovered_ = 0;
        if (arrowHovered_ != old) markDirty();
        // [Bug2修复] return false: 不吞 HoverMove 事件
        //   datepicker.cpp:240, tree_menu.cpp:284 均返回 false
        //   返回 true 会阻止事件冒泡到父级, 可能干扰框架的 hover 追踪
        return false;
    }
    case DispatchEvent::Type::HoverLeave:
        if (arrowHovered_ != 0) { arrowHovered_ = 0; markDirty(); }
        // [Bug2修复] 同上, return false 匹配 datepicker/tree_menu 惯例
        return false;
    default: break;
    }
    return View::onEvent(event);
}

// ============================================================================
// 数值操作
// ============================================================================
float SpinBox::clampValue(float v) const {
    if (sp_.min) v = std::max(v, *sp_.min);
    if (sp_.max) v = std::min(v, *sp_.max);
    return v;
}

void SpinBox::stepArrow(int dir) {
    if (sp_.readOnly) return;    // 只读禁箭头
    float delta = (sp_.step && *sp_.step > 0) ? *sp_.step : 1.0f;
    sp_.value = clampValue(sp_.value + dir * delta);
    syncFieldText();
    if (binding_) binding_->setFloat(bindKey_, sp_.value);
    fireChange();
    markDirty();
}

void SpinBox::onFieldChange() {
    if (!field_) return;
    // 新-6 中间态门控：文本须完整解析为有限数值才更新/外发——"-"、"1e" 等
    // 输入中间态不再以 0/截断值外发（"12." 是合法 double 字面量，照常通过）
    std::string text = field_->value();
    char *end = nullptr;
    double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != 0 || !std::isfinite(v)) return;
    sp_.value = static_cast<float>(v);
    if (binding_) binding_->setFloat(bindKey_, sp_.value);
    fireChange();
}

void SpinBox::syncFieldText() {
    if (!field_) return;
    // 新-6 光标保护：字段文本与格式化值一致时不重写——setValue 会把光标
    // 顶到尾部，reconcile 每轮都走这里，"12." 等中间态输入无法继续编辑
    std::string text = fmtNum(sp_.value);
    if (field_->value() != text) {
        field_->setValue(text);
        // 值文本由内部 Input 渲染（独立显示清单）：父 markDirty 只重编自身
        // 图元，干净子级清单被保留（view.cpp 引用段语义）→ 文本不刷新
        // （非受控 SpinBox 点箭头"不动"，滚动触发烘焙容器整体重编才显示）；
        // Input::setValue 不标脏，此处必须显式标记字段重编
        field_->markDirty();
    }
}

void SpinBox::fireChange() {
    if (handlers.onChange) { handlers.onChange(ChangeArgs{TypedProp{static_cast<double>(sp_.value)}}); }
}

// ============================================================================
// getProperty / setProperty / setPropertyTyped
// ============================================================================
std::string SpinBox::getProperty(const char *name) const {
    if (strcmp(name, "value") == 0) return fmtNum(sp_.value);
    if (strcmp(name, "min") == 0) return sp_.min ? fmtNum(*sp_.min) : "";
    if (strcmp(name, "max") == 0) return sp_.max ? fmtNum(*sp_.max) : "";
    if (strcmp(name, "step") == 0) return sp_.step ? fmtNum(*sp_.step) : "";
    return View::getProperty(name);
}

// ============================================================================
// setPropertyTyped — 属性写入唯一入口（value/min/max/step）
// ============================================================================
bool SpinBox::setPropertyTyped(const char *name, const TypedProp &value) {
	// value：增量路径 double 直达；命令式路径 string/int64/double 宽容提取；
	// clamp 后经 syncFieldText 同步输入框文本（自旧字符串版平移）
	if (strcmp(name, "value") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		sp_.value = clampValue(*v);
		syncFieldText();
		markDirty();
		return true;
	}
    // min/max/step：自旧字符串版平移（typed 原缺失）
	if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0 || strcmp(name, "step") == 0) {
		auto v = typedToFloat(value);
		if (!v) { return false; }
		if (strcmp(name, "min") == 0) { sp_.min = *v; }
		else if (strcmp(name, "max") == 0) { sp_.max = *v; }
		else { sp_.step = *v; }
		// 约束命令式变更：与 applySpinBoxProps 同口径——推送内部字段并重夹当前值
		if (field_) { field_->setNumberConstraints(sp_.min, sp_.max, sp_.step); }
		sp_.value = clampValue(sp_.value);
		syncFieldText();
		markDirty();
		return true;
	}
	return View::setPropertyTyped(name, value);
}

// ============================================================================
// applySpinBoxProps — reconcile 增量同步
// ============================================================================
void SpinBox::applySpinBoxProps(SpinBoxProps sp) {
    // P1a：按上轮解析原件比对——主题回填色不参与零动作判定
    const bool sameParsed = structPropsEqual(sp, lastParsedProps_);
    lastParsedProps_ = sp;
    if (sameParsed) {
        // 解析原件未变：还原主题六色槽位供 resolveThemeDefaults 重放，
        // 保留运行 value/min/max/step 与字段编辑文本
        sp_.arrowColor = sp.arrowColor;
        sp_.arrowHoverColor = sp.arrowHoverColor;
        sp_.textColor = sp.textColor;
        sp_.placeholderColor = sp.placeholderColor;
        sp_.cursorColor = sp.cursorColor;
        sp_.focusedBorderColor = sp.focusedBorderColor;
        return;
    }
    // value 门控（同 Slider/Dropdown 的受控回写门）：本次解析值与上轮解析值
    // 相同 = rebuild 未声明新 value（onChange/绑定写 State 触发的常见路径），
    // 保留运行值且不回写字段——否则未声明 value 的 SpinBox 每次 reconcile
    // 恒被打回 0（步进/输入立刻回弹）；ref 绑定的 "12." 中间态输入也会被
    // 格式化值顶掉（运行值本就来自字段，字段文本即权威）
    bool valueFresh = (sp.value != lastParsedValue_);
    lastParsedValue_ = sp.value;
    // 约束变更检测：min/max/step 任一与运行值不同才推送内部字段并重夹——
    // 内部 Input 的约束原是构造快照，运行时收紧后失焦/回车 commit 仍按旧值
    bool constraintsChanged = (sp.min != sp_.min) || (sp.max != sp_.max) || (sp.step != sp_.step);
    float runtime = sp_.value;
    sp_ = std::move(sp);
    if (!valueFresh) {
        sp_.value = runtime;
        // 约束收紧后运行值可能越界——重夹并回写字段
        if (constraintsChanged) {
            sp_.value = clampValue(sp_.value);
            syncFieldText();
        }
    } else {
        sp_.value = clampValue(sp_.value);
        syncFieldText();
    }
    if (!field_) return;
    // 同步内部字段 (已设置的约束才下发; 未设置保持构造值)。
    // min/max/step 经专用方法推送（属性串对 Input 是 no-op 且触发未知名告警）
    if (constraintsChanged) { field_->setNumberConstraints(sp_.min, sp_.max, sp_.step); }
    field_->setProperty("placeholder", sp_.placeholder.c_str());
    field_->setProperty("fontSize", fmtNum(sp_.fontSize).c_str());
    field_->setProperty("readOnly", sp_.readOnly ? "true" : "false");
    syncFieldStyle();
    markDirty();
}

// ============================================================================
// syncFieldStyle — 内部 Input 托管外观同步
//
// SpinBox 统一绘制背景/边框/聚焦框：内部 Input 始终保持 chromeSuppressed，
// 文字三色从当前解析后的 SpinBox 配色下发——避免子节点递归
// resolveThemeDefaults 恢复 Input 自带 1px 边框 + 聚焦框形成双框。
// ============================================================================
void SpinBox::syncFieldStyle() {
    if (!field_) return;
    field_->setChromeSuppressed(true);
    // 仅在解析后的颜色有效时下发（未解析的透明哨兵不覆盖内部字段现有配色）
    if (!sp_.textColor.isTransparent() || !sp_.placeholderColor.isTransparent() || !sp_.cursorColor.isTransparent())
        field_->setFieldColors(sp_.textColor, sp_.placeholderColor, sp_.cursorColor);
}

// ============================================================================
// resolveThemeDefaults — @token 主题解析
// ============================================================================
void SpinBox::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;
    auto c = [&](const std::string &p, Color &v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) {
            v = *t.resolveToken(it->second);
            return true;
        }
        return false;
    };
    if (!c("background", props.background))
        if (props.background.isTransparent()) props.background = t.colors.surface;
    if (!c("borderColor", props.borderColor))
        if (props.borderColor.isTransparent()) props.borderColor = t.colors.outline;
    if (!c("arrowColor", sp_.arrowColor))
        if (sp_.arrowColor.isTransparent()) sp_.arrowColor = t.colors.onSurfaceVariant;
    if (!c("arrowHoverColor", sp_.arrowHoverColor))
        if (sp_.arrowHoverColor.isTransparent()) sp_.arrowHoverColor = t.colors.onSurface;
    if (!c("textColor", sp_.textColor))
        if (sp_.textColor.isTransparent()) sp_.textColor = t.colors.onSurface;
    if (!c("placeholderColor", sp_.placeholderColor))
        if (sp_.placeholderColor.isTransparent()) sp_.placeholderColor = t.colors.onSurfaceVariant;
    if (!c("cursorColor", sp_.cursorColor))
        if (sp_.cursorColor.isTransparent()) sp_.cursorColor = t.colors.primary;
    if (!c("focusedBorderColor", sp_.focusedBorderColor))
        if (sp_.focusedBorderColor.isTransparent()) sp_.focusedBorderColor = t.colors.primary;
    // ── 构造期非 token 默认（reconcile props 重置会冲掉，与构造函数同语义回填）──
    // 1px outline 边框 + 4px 圆角 + 内边距是 SpinBox 构造期外观契约
    if (props.borderWidth == 0) props.borderWidth = 1.0f;
    if (props.borderRadius == 0) props.borderRadius = 4.0f;
    if (props.padding.left == 0 && props.padding.top == 0 && props.padding.right == 0 && props.padding.bottom == 0)
        props.padding = EdgeInsets{8, 12, 8, 12};
    syncFieldStyle();
}
