// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

#include "kwik/element/button.h"
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"
#include "kwik/core/log.h"
#include "kwik/core/color_parser.h"

#include "kwik/std_umbrella.h"

// ============================================================================
// Button::onMeasure — 内容感知测量
// ============================================================================
Size Button::onMeasure(Constraints constraints) {
    if (!children.empty() || text_.text.empty()) return View::onMeasure(constraints);
    auto &pipe = TextRenderPipeline::instance();
    FontId fid = pipe.loadFont(text_.fontFamily);
    if (fid == kInvalidFontId) fid = pipe.activeFont();
    TextLayoutConfig cfg;
    cfg.maxWidth = constraints.maxWidth;
    cfg.fontWeight = static_cast<int>(text_.fontWeight);    // 真实字重选面进入排版缓存键
    cfg.fontStyle = static_cast<int>(text_.fontStyle);

    if (!textResult_ || !textResult_->matchesKey(text_.text, fid, text_.fontSize, cfg)) {
        textResult_ = pipe.layoutText(text_.text, fid, text_.fontSize, cfg);
    }
    // 字形缺席（无字体/塑形失败/字体未就绪）：显式 width/height 仍须兑现，
    // 文本贡献回退估算——此前直接 constrain({0,0}) 把显式尺寸一并吞掉，
    // 按钮量成零尺寸即从页面消失（布局/命中/绘制全线失效）
    // 尺寸口径 border-box：显式 width/height = 含 padding 的总尺寸（与
    // base View/FlexLayout 统一）；自适应路径仍为 内容 + padding
    Size out;
    if (!textResult_ || textResult_->glyphs.empty()) {
        float w = props.width.has_value()
                      ? *props.width
                      : (static_cast<float>(text_.text.size()) * text_.fontSize * 0.6f
                         + props.padding.horizontal());
        float h = props.height.has_value()
                      ? *props.height
                      : (std::max(text_.fontSize * 1.4f, 16.0f) + props.padding.vertical());
        out = constraints.constrain({w, h});
        return out;
    }

    float w = textResult_->totalWidth + props.padding.horizontal();
    float h = std::max(textResult_->totalHeight, 16.0f) + props.padding.vertical();
    if (props.width.has_value()) w = *props.width;
    if (props.height.has_value()) h = *props.height;
    return constraints.constrain({w, h});
}

// ============================================================================
// Button::onEvent — 统一交互态（View::updateInteractionState）
//   按下/悬停/抬起/取消语义（含松开在按钮上回 Hovered、PointerCancel 复位）
//   由基类统一维护，Button 不再自持状态枚举副本。
// ============================================================================
bool Button::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    updateInteractionState(event);    // 幂等：基类 onEvent 亦兜底调用
    return View::onEvent(event);
}

// ============================================================================
// Button::interactionStyleFor — 通用样式 + 旧 7 键兼容合并
//   通用 ViewProps.hover / pressed 显式字段优先；旧 ButtonStateProps 可见色/
//   已设阴影作为回退，pressedScale 映射 pressed.scale（基类 activeScale 统用）。
// ============================================================================
InteractionStyle Button::interactionStyleFor(bool pressed) const {
    InteractionStyle st = View::interactionStyleFor(pressed);
    if (pressed) {
        if (!st.hasBackground && button_.pressedBackground.isVisible()) {
            st.background = button_.pressedBackground;
            st.hasBackground = true;
        }
        if (!st.hasBorderColor && button_.pressedBorderColor.isVisible()) {
            st.borderColor = button_.pressedBorderColor;
            st.hasBorderColor = true;
        }
        if (!st.shadow.has_value() && button_.pressedShadow.has_value()) st.shadow = button_.pressedShadow;
        if (st.scale == 1.0f && button_.pressedScale > 0.0f) st.scale = button_.pressedScale;
    } else {
        if (!st.hasBackground && button_.hoverBackground.isVisible()) {
            st.background = button_.hoverBackground;
            st.hasBackground = true;
        }
        if (!st.hasBorderColor && button_.hoverBorderColor.isVisible()) {
            st.borderColor = button_.hoverBorderColor;
            st.hasBorderColor = true;
        }
        if (!st.shadow.has_value() && button_.hoverShadow.has_value()) st.shadow = button_.hoverShadow;
    }
    return st;
}

// ============================================================================
// Button::keyboardActivate — 键盘激活（Enter/Space）：以中心点触发 onClick
// 与指针点击同槽（handlers.onClick）；坐标口径同 View::onEvent：
// global = local + frame - scrollCompensation
// ============================================================================
bool Button::keyboardActivate() {
    if (!handlers.onClick) return false;
    Point comp = scrollCompensationOf(*this);
    float cx = frame.width * 0.5f;
    float cy = frame.height * 0.5f;
    return handlers.onClick(PointerArgs{cx, cy, frame.x + cx - comp.x, frame.y + cy - comp.y});
}

// ============================================================================
// Button::onDraw — 统一交互态样式绘制 + 文字渲染
//   View::interactionBackground/BorderColor/Shadow 统一解析通用 hover/pressed
//   样式与旧 ButtonStateProps；按下缩放/三态阴影外延由 View 基类统一处理
//   （activeScale / effectBounds 经 interactionStyleFor 取值）。
// ============================================================================
void Button::onDraw(Graphics &graphics) {
    graphics.save();    // transform/opacity 由 View::encodeList 统一应用

    Color bg = interactionBackground(props.background);
    Color borderColor = interactionBorderColor(props.borderColor);
    std::optional<Shadow> shadow = interactionShadow(props.shadow);

    Rect drawRect = frame;
    if (shadow.has_value()) { graphics.drawShadow(drawRect, props.borderRadius, *shadow); }
    if (bg.isVisible()) { graphics.drawRoundedRect(drawRect, props.borderRadius, bg); }
    if (props.borderWidth > 0 && props.borderStyle != BorderStyle::None) {
        graphics.drawRoundedRectStroke(drawRect, props.borderRadius, borderColor, props.borderWidth);
    }

    Rect contentRect = {frame.x + props.padding.left, frame.y + props.padding.top,
                        frame.width - props.padding.horizontal(), frame.height - props.padding.vertical()};
    // 子级裁剪仅由显式 overflow:"hidden" 开启（替代旧 borderRadius 隐式裁剪）
    if (props.overflow == Overflow::Hidden) { graphics.clipRoundedRect(contentRect, props.borderRadius); }

    for (auto &child : children) { child->draw(graphics); }

    // [改] token → shared_ptr, GlyphDrawData batch → drawTextCached
    if (!text_.text.empty() && textResult_ && !textResult_->glyphs.empty()) {
        auto &pipe = TextRenderPipeline::instance();
        pipe.ensureGlyphs(*textResult_);
        float contentW = frame.width - props.padding.horizontal();
        float contentH = frame.height - props.padding.vertical();
        float textX = frame.x + props.padding.left + (contentW - textResult_->totalWidth) * 0.5f;
        float textY = frame.y + props.padding.top + (contentH - textResult_->totalHeight) * 0.5f;
        graphics.save();
        graphics.translate(textX, textY);
        graphics.drawTextCached(textResult_->glyphs, text_.textColor);
        graphics.restore();
    }

    graphics.restore();
}

std::string Button::getProperty(const char *name) const {
    if (strcmp(name, "fontFamily") == 0) return text_.fontFamily;
    if (strcmp(name, "fontWeight") == 0) return fontWeightName(text_.fontWeight);
    if (strcmp(name, "fontStyle") == 0) return fontStyleName(text_.fontStyle);
    return View::getProperty(name);
}

bool Button::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "text") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            text_.text = *s;
            textResult_.reset();    // ← 排版缓存废止，下次 onMeasure/onDraw 惰性重建
            markDirty();
            requestLayout();    // 文案变更可能改变自适应尺寸——只 markDirty 会尺寸陈旧到下次全量重建
            return true;
        }
        return false;
    }
    // 字体运行时映射：fontFamily / fontWeight 9 档 / fontStyle（排版缓存按 cfg 失效）
    if (strcmp(name, "fontFamily") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            text_.fontFamily = *s;
            textResult_.reset();
            markDirty();
            requestLayout();
            return true;
        }
        return false;
    }
    if (strcmp(name, "fontWeight") == 0) {
        FontWeight nw = FontWeight::Normal;
        bool ok = false;
        if (auto *s = std::get_if<std::string>(&value)) {
            ok = parseFontWeight(*s, nw);
        } else if (auto *d = std::get_if<double>(&value)) {
            if (std::isfinite(*d)) ok = parseFontWeight(std::to_string(std::lround(*d)), nw);
        } else if (auto *i = std::get_if<std::int64_t>(&value)) {
            ok = parseFontWeight(std::to_string(*i), nw);
        }
        if (!ok) return false;
        text_.fontWeight = nw;
        textResult_.reset();
        markDirty();
        requestLayout();
        return true;
    }
    if (strcmp(name, "fontStyle") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            FontStyle ns = FontStyle::Normal;
            if (!parseFontStyle(*s, ns)) return false;
            text_.fontStyle = ns;
            textResult_.reset();
            markDirty();
            requestLayout();
            return true;
        }
        return false;
    }
    // 运行期写色：JS setProp 统一走字符串路径（View::setProperty → TypedProp{string}），
    // 只认 Color 变体会全部落到"未消费属性"。字符串按 parse 同源解析。
    auto asColor = [](const TypedProp &v) -> std::optional<Color> {
        if (auto *c = std::get_if<Color>(&v)) return *c;
        if (auto *s2 = std::get_if<std::string>(&v)) return parseColor(*s2);
        return std::nullopt;
    };

    // 文字色：parse 路径写 TextContent.textColor；运行期 setProp("color") 同源
    // （此前落到 ViewProps 无此字段 → 静默无效，连接/断开等状态色改不动）
    if (strcmp(name, "color") == 0 || strcmp(name, "textColor") == 0) {
        if (auto c = asColor(value)) {
            text_.textColor = *c;
            markDirty();
            return true;
        }
        return false;
    }
    // 运行期写 background 即用户自主选择（含透明幽灵款）：置让位标记，与
    // parse 路径（props_parser:242）同语义——reconcile 主题兜底无条件补调后，
    // 运行期显式透明不被 primary 回填冲掉
    if (strcmp(name, "background") == 0 || strcmp(name, "bg") == 0
        || strcmp(name, "backgroundColor") == 0) {
        if (auto c = asColor(value)) {
            button_.hasBackground = true;
            // 运行期换底色：hover/pressed 派生色同步重推。否则悬停仍显示按
            // 旧底色推导的颜色（连接/断开切换后悬停色错乱、深底深字看似消失）
            auto darken = [](Color col, float f) {
                return Color{static_cast<std::uint8_t>(col.r * f), static_cast<std::uint8_t>(col.g * f),
                             static_cast<std::uint8_t>(col.b * f), col.a};
            };
            if (!c->isTransparent()) {
                button_.hoverBackground = darken(*c, 0.80f);
                button_.pressedBackground = darken(*c, 0.62f);
            } else {
                button_.hoverBackground = Color{0, 0, 0, 0};
                button_.pressedBackground = Color{0, 0, 0, 0};
            }
            markDirty();
        }
    }
    return View::setPropertyTyped(name, value);
}

void Button::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;

    // ── 辅助 lambda：解析 Color 类型 token ──
    auto resolveColor = [&](const std::string &prop, Color &target) {
        auto it = tokens.find(prop);
        if (it != tokens.end()) {
            if (auto v = t.resolveToken(it->second)) {
                target = *v;
                return true;
            }
        }
        return false;
    };
    // ── 辅助 lambda：解析 float 类型 token ──
    auto resolveFloat_ = [&](const std::string &prop, float &target) {
        auto it = tokens.find(prop);
        if (it != tokens.end()) {
            if (auto v = t.resolveFloat(it->second)) {
                target = *v;
                return true;
            }
        }
        return false;
    };
    // ── darker 辅助 ──
    auto darken = [](Color c, float f) {
        return Color{(std::uint8_t)(c.r * f), (std::uint8_t)(c.g * f), (std::uint8_t)(c.b * f), c.a};
    };

    // ── background：token 优先 → theme 兜底 → hardcoded 兜底 ──
    // JS 显式给了 background（哪怕透明——幽灵/描边按钮）即用户自主选择，
    // 不再兜底填 primary：否则首帧蓝底、reconcile 重置 props 后又透明的
    // 两路径不一致（docsite Button 页首帧色错缺陷）→ hasBackground 让位
    if (!resolveColor("background", props.background))
        if (props.background.isTransparent() && !button_.hasBackground)
            props.background = t.colors.primary;
    // ── textColor（@token 优先；默认透明哨兵 → 主题 onPrimary）──
    if (!resolveColor("color", text_.textColor) && !resolveColor("textColor", text_.textColor))
        if (text_.textColor.isTransparent()) text_.textColor = t.colors.onPrimary;
    // ── 旧 7 键交互态显式 token 解析（字面色/透明哨兵不受影响）──
    resolveColor("hoverBackground", button_.hoverBackground);
    resolveColor("pressedBackground", button_.pressedBackground);
    resolveColor("hoverBorderColor", button_.hoverBorderColor);
    resolveColor("pressedBorderColor", button_.pressedBorderColor);
    // ── borderRadius（float：仅 token，构造函数已设默认 6）──
    resolveFloat_("borderRadius", props.borderRadius);
    // 非 token 兜底：构造函数的默认 6 只在创建时生效，reconcile 重置 props
    // 把未显式给值的 borderRadius 打回 0（直角）——此前按钮整体隐形无人
    // 察觉。与构造函数同语义（float 无法区分"未设置"与"显式 0"，显式 0
    // 同样被抬到 6——既有已接受口径）
    if (props.borderRadius <= 0) props.borderRadius = 6.0f;
    // ── hoverBackground / pressedBackground 从 background 推导 ──
    // 让位条件是「背景透明」而非 hasBackground：透明底（幽灵/描边款）下
    // darken 推导出的是透明垃圾色须跳过；显式实心背景仍应自动派生 hover
    // 反馈（否则 background:'#2563EB' 悬停毫无背景变化——旧版行为丢失）
    if (button_.hoverBackground.isTransparent() && !props.background.isTransparent())
        button_.hoverBackground = darken(props.background, 0.80f);
    if (button_.pressedBackground.isTransparent() && !props.background.isTransparent())
        button_.pressedBackground = darken(props.background, 0.62f);
}
