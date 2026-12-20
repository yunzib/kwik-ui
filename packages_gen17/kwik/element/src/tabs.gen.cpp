// C 库函数全局名（std 模块不导出 C 函数 using 声明）；string.h 无 C++ 包装，直通纯 C
#include <string.h>

#include "kwik/element/tabs.h"

#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"
#include "kwik/core/keys.h"
#include "kwik/core/types.h"
#include "kwik/core/log.h"

// ── 布局常量 ──────────────────────────────────────────────

/// 标签上下内边距 (px)
static constexpr float kTabPaddingV = 10.0f;

/// 标签左右内边距 (px，自然宽度模式下文字两侧留白)
static constexpr float kTabPaddingH = 16.0f;

/// 最小标签宽度 (px)
static constexpr float kMinTabWidth = 60.0f;

// ═══════════════════════════════════════════════════════════
// layoutTabs — 逐一排版标签文字，计算宽度
// ═══════════════════════════════════════════════════════════
void Tabs::layoutTabs(Constraints constraints) {
    auto &pipe = TextRenderPipeline::instance();
    FontId fid = pipe.activeFont();
    float availW = constraints.maxWidth;
    if (availW <= 0) availW = 200;

    std::size_t n = tp_.items.size();
    tabLayouts_.resize(n);
    tabWidths_.resize(n);
    totalContentWidth_ = 0;

    // 排版配置：单行、不换行、不限宽度
    TextLayoutConfig cfg;
    cfg.wrap = WrapMode::NoWrap;
    cfg.maxWidth = 99999;

    for (std::size_t i = 0; i < n; ++i) {
        // 对每个标签文本单独排版
        auto result = pipe.layoutText(tp_.items[i], fid, tp_.fontSize, cfg);
        pipe.ensureGlyphs(*result);
        tabLayouts_[i] = result;

        // 标签宽度 = 文字渲染宽度 + 左右 padding
        float textW = result->totalWidth;
        tabWidths_[i] = textW + kTabPaddingH * 2;
        if (tabWidths_[i] < kMinTabWidth) tabWidths_[i] = kMinTabWidth;
        totalContentWidth_ += tabWidths_[i];
    }

    // 等宽模式 (tabSpacing <= 0)：每个 tab 平分可用宽度
    if (tp_.tabSpacing <= 0 && n > 0) {
        float eachW = std::max(kMinTabWidth, availW / static_cast<float>(n));
        for (std::size_t i = 0; i < n; ++i) tabWidths_[i] = eachW;
        totalContentWidth_ = eachW * n;
    } else if (n > 0) {
        // 自然宽度 + 间距
        totalContentWidth_ += tp_.tabSpacing * (n - 1);
    }

    // 计算区域高度 (取第一行行高，所有标签同字号)
    float lineH = tp_.fontSize * 1.4f;
    if (!tabLayouts_.empty() && tabLayouts_[0] && !tabLayouts_[0]->lines.empty()) {
        lineH = tabLayouts_[0]->lines[0].height;
    }
    tabAreaHeight_ = lineH + kTabPaddingV * 2;
}

// ═══════════════════════════════════════════════════════════
// tabX — 计算第 index 个 tab 的 x 起始位置 (相对 frame.x)
// ═══════════════════════════════════════════════════════════
float Tabs::tabX(int index) const {
    if (index <= 0) return 0;
    float x = 0;
    for (int i = 0; i < index && i < static_cast<int>(tabWidths_.size()); ++i) {
        x += tabWidths_[i];
        if (tp_.tabSpacing > 0) x += tp_.tabSpacing;
    }
    return x;
}

// ═══════════════════════════════════════════════════════════
// onMeasure — 测量
//
// 总高度 = tab 条高度 + 选中内容面板高度
// 总宽度 = max(tab 条总宽, 选中内容面板宽)
// ═══════════════════════════════════════════════════════════
Size Tabs::onMeasure(Constraints constraints) {
    layoutTabs(constraints);
    float w = std::min(totalContentWidth_, constraints.maxWidth);
    float h = tabAreaHeight_;

    // 测量选中 child 作为内容区
    if (tp_.selectedIndex >= 0 && tp_.selectedIndex < static_cast<int>(children.size())) {
        float contentW = std::max(0.0f, constraints.maxWidth);
        float contentMaxH = constraints.maxHeight - tabAreaHeight_;
        if (contentMaxH < 0) contentMaxH = 0;
        Constraints childC = {0, contentW, 0, contentMaxH};
        Size childSize = children[tp_.selectedIndex]->measure(childC);
        if (childSize.width > w) w = childSize.width;
        h += childSize.height;
    }

    return constraints.constrain({w, h});
}

// ═══════════════════════════════════════════════════════════
// onLayout — 子控件布局
//
// 仅选中 child 参与布局，位于 tab 条下方。
// 非选中 child 保持空 frame (0,0,0,0)，不绘制、不响应点击。
// ═══════════════════════════════════════════════════════════
void Tabs::onLayout() {
    contentAreaY_ = frame.y + tabAreaHeight_;

    int idx = tp_.selectedIndex;
    if (idx >= 0 && idx < static_cast<int>(children.size())) {
        float contentW = frame.width;
        float contentH = frame.height - tabAreaHeight_;
        if (contentH < 0) contentH = 0;
        Rect childFrame = {frame.x, contentAreaY_, contentW, contentH};
        children[idx]->layout(childFrame);
    }
    // 非选中面板 frame 归零：切换后旧面板若保留旧 frame，基类 hitTest
    // 仍会命中（隐形面板吃点击/聚焦）
    for (int i = 0; i < static_cast<int>(children.size()); ++i) {
        if (i == idx) continue;
        auto &c = children[i];
        if (c->frame.width != 0 || c->frame.height != 0 || c->frame.x != 0 || c->frame.y != 0) {
            c->layout(Rect{0, 0, 0, 0});
        }
    }
}

// ═══════════════════════════════════════════════════════════
// onDraw — 绘制
//
// 绘制顺序:
//   1. 背景 + 边框 (复制 View::onDraw 的前半段)
//   2. tab 条 (现有绘制逻辑)
//   3. 仅选中 child (调用 child->draw)
//
// 不调用 View::onDraw，避免非选中 child 被绘制。
// ═══════════════════════════════════════════════════════════
void Tabs::onDraw(Graphics &graphics) {
    // Log::debug("onDraw entry sel={} childs={}", tp_.selectedIndex, children.size());
    graphics.save();

    // ── 通用变换 ──
    if (props.transform.has_value()) {
        auto &t = *props.transform;
        graphics.translate(t.translateX, t.translateY);
        if (t.rotate != 0.0f || t.scale != 1.0f) {
            float cx = frame.x + frame.width * 0.5f;
            float cy = frame.y + frame.height * 0.5f;
            graphics.translate(cx, cy);
            graphics.rotate(t.rotate);
            graphics.scale(t.scale, t.scale);
            graphics.translate(-cx, -cy);
        }
    }
    
    if (props.opacity < 1.0f) {
        graphics.setOpacity(props.opacity);
    }

    // ── 阴影 / 背景 / 边框（统一交互态样式覆盖 + 默认状态层）──
    if (auto shadow = interactionShadow(props.shadow); shadow.has_value()) {
        graphics.drawShadow(frame, props.borderRadius, *shadow);
    }
    Color baseBg = interactionBackground(props.background);
    if (baseBg.isVisible()) {
        graphics.drawRoundedRect(frame, props.borderRadius, baseBg);
    }
    drawStateLayer(graphics);
    if (props.borderWidth > 0) {
        graphics.drawRoundedRectStroke(frame, props.borderRadius, interactionBorderColor(props.borderColor),
                                       props.borderWidth);
    }

    // ═══════════════════════════════════════════════════════
    // tab 条绘制
    // ═══════════════════════════════════════════════════════
    // 防御：items 增多后重测前 tabWidths_/tabLayouts_ 仍为旧尺寸（apply 已
    // requestLayout，正常下一帧 layoutTabs 同步；窗口期按旧向量长度截断防越界）
    std::size_t n = std::min({tp_.items.size(), tabWidths_.size(), tabLayouts_.size()});
    float drawY = frame.y + kTabPaddingV;

    for (std::size_t i = 0; i < n; ++i) {
        float x0 = frame.x + tabX(static_cast<int>(i));
        float w = tabWidths_[i];
        float h = tabAreaHeight_;

        // ── tab 背景 ──
        Color bg = (static_cast<int>(i) == tp_.selectedIndex)
                       ? tp_.activeTabBackground
                       : tp_.tabBackground;
        if (bg.a > 0) {
            graphics.drawRect({x0, frame.y, w, h}, bg);
        }
        // 默认 hover/pressed 状态层（标签子区域）：主题主色低透明圆角叠层
        if (static_cast<int>(i) == hoveredTab_ || static_cast<int>(i) == pressedTab_) {
            Color tint = tp_.activeColor.isVisible() ? tp_.activeColor : tp_.tabColor;
            tint.a = static_cast<std::uint8_t>(static_cast<int>(i) == pressedTab_ ? 44 : 22);
            if (tint.a > 0) {
                graphics.drawRoundedRect({x0 + 2.0f, frame.y + 2.0f, std::max(0.0f, w - 4.0f), std::max(0.0f, h - 4.0f)},
                                         4.0f, tint);
            }
        }

        // ── 文字 ──
        auto &result = tabLayouts_[i];
        if (result && !result->glyphs.empty()) {
            Color color = (static_cast<int>(i) == tp_.selectedIndex)
                              ? tp_.activeColor
                              : tp_.tabColor;

            float textW = result->totalWidth;
            float textX = x0 + (w - textW) * 0.5f;
            float textY = drawY;

            graphics.save();
            graphics.translate(textX, textY);
            graphics.drawTextCached(result->glyphs, color);
            graphics.restore();
        }

        // ── 底部指示线（选中项） ──
        if (static_cast<int>(i) == tp_.selectedIndex) {
            float lineY = frame.y + h - tp_.indicatorHeight;
            float indicatorW;
            if (tp_.tabSpacing <= 0) {
                indicatorW = std::min(w, 60.0f);
            } else {
                indicatorW = w;
            }
            float offset = (w - indicatorW) * 0.5f;
            graphics.drawRect({x0 + offset, lineY, indicatorW, tp_.indicatorHeight},
                              tp_.indicatorColor);
        }
    }
    // Log::debug("before clip+child draw");
    // ═══════════════════════════════════════════════════════
    // 裁剪内容区 + 仅绘制选中 child
    // ═══════════════════════════════════════════════════════
    if (tp_.selectedIndex >= 0 && tp_.selectedIndex < static_cast<int>(children.size())) {
        // 内容区 = frame - tab 条高度，child 只能画在这个范围内
        float contentH = frame.height - tabAreaHeight_;
        if (contentH > 0) {
            graphics.save();
            // 裁剪矩形 = 内容区（与 onLayout 中 child 的 frame 一致）
            graphics.clipRoundedRect({frame.x, contentAreaY_, frame.width, contentH}, 0);
            // Log::debug("before child->draw");
            children[tp_.selectedIndex]->draw(graphics);
            // Log::debug("after child->draw");
            graphics.restore();
        }
    }

    graphics.restore();
}

// ═══════════════════════════════════════════════════════════
// onEvent — 事件处理（统一 hover/pressed + 标签子区域 hovered/pressed 索引）
// ═══════════════════════════════════════════════════════════
bool Tabs::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    updateInteractionState(event);    // 通用态跟踪（PointerDown/Up/Cancel 提前处理）
    Point comp = scrollCompensationOf(*this);
    auto localOf = [&]() -> Point {
        return {event.globalX + comp.x - frame.x, event.globalY + comp.y - frame.y};
    };

    if (event.type == DispatchEvent::Type::HoverMove) {
        Point lp = localOf();
        int hit = hitTestTab(lp.x, lp.y);
        if (hit != hoveredTab_) {
            hoveredTab_ = hit;
            markDirty();
        }
        return false;
    }
    if (event.type == DispatchEvent::Type::HoverLeave) {
        if (hoveredTab_ != -1) {
            hoveredTab_ = -1;
            markDirty();
        }
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::PointerDown) {
        Point lp = localOf();
        int hit = hitTestTab(lp.x, lp.y);
        if (hit >= 0 && hit != pressedTab_) {
            pressedTab_ = hit;
            markDirty();
        }
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::PointerUp || event.type == DispatchEvent::Type::PointerCancel) {
        if (pressedTab_ != -1) {
            pressedTab_ = -1;
            markDirty();
        }
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::KeyAction) {
        // 键盘切页（标签条聚焦时）：←/↑ 上一页、→/↓ 下一页、Home/End 首末
        const int n = static_cast<int>(tp_.items.size());
        if (n > 0) {
            const std::uint32_t key = event.keyCode;
            int target = tp_.selectedIndex;
            if (key == keyValue(Key::ArrowLeft) || key == keyValue(Key::ArrowUp)) target -= 1;
            else if (key == keyValue(Key::ArrowRight) || key == keyValue(Key::ArrowDown)) target += 1;
            else if (key == keyValue(Key::Home)) target = 0;
            else if (key == keyValue(Key::End)) target = n - 1;
            else return View::onEvent(event);
            target = std::clamp(target, 0, n - 1);
            if (target != tp_.selectedIndex) setSelectedIndex(target);
            return true;
        }
    }
    if (event.type == DispatchEvent::Type::Tap) {
        // 点击命中换算补滚动差（同 Slider/SpinBox 箭头命中与 Expansion 头行
        // 带的同族修复）：Tap 的 global 是滚动视口域、frame 是未滚动域，
        // ScrollView 内滚动后漏补会整体偏差一个滚差——长页滚动后点击标签
        // 无响应（近首屏不滚动时无症状掩盖，docsite Tabs 页 §2 即此症状）
        Point lp = localOf();
        int hit = hitTestTab(lp.x, lp.y);
        if (pressedTab_ != -1) {
            pressedTab_ = -1;
            markDirty();
        }
        if (hit >= 0 && hit < static_cast<int>(tp_.items.size())) {
            if (hit != tp_.selectedIndex) {
                setSelectedIndex(hit);
                return true;
            }
        }
    }
    return View::onEvent(event);
}

// ═══════════════════════════════════════════════════════════
// hitTestTab — 局部坐标命中检测
// ═══════════════════════════════════════════════════════════
int Tabs::hitTestTab(float localX, float localY) const {
    // 与 onDraw 同防线：重测同步前的窗口期按旧向量长度截断，新 tab 下帧出现
    std::size_t n = std::min({tp_.items.size(), tabWidths_.size(), tabLayouts_.size()});
    for (std::size_t i = 0; i < n; ++i) {
        float x0 = tabX(static_cast<int>(i));
        float x1 = x0 + tabWidths_[i];
        if (localX >= x0 && localX < x1 &&
            localY >= 0 && localY < tabAreaHeight_) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// ═══════════════════════════════════════════════════════════
// fireChange — 触发 onChange 回调
//
// 引擎中立调用; JS 侧收到 { value: string, index: number }
// (契约由 bridge/event_adapter 保证)
// ═══════════════════════════════════════════════════════════
void Tabs::fireChange() {
    if (handlers.onChange) {
        handlers.onChange(ChangeArgs{TypedProp{tp_.items[tp_.selectedIndex]}, tp_.selectedIndex});
    }
}

// ═══════════════════════════════════════════════════════════
// setSelectedIndex — 设置选中索引
//
// 触发: requestLayout (重测内容区) + fireChange
// ═══════════════════════════════════════════════════════════
void Tabs::setSelectedIndex(int index) {
    if (index < 0 || index >= static_cast<int>(tp_.items.size())) return;
    if (index == tp_.selectedIndex) return;
    tp_.selectedIndex = index;

    // 立即测量+布局新选中 child（框架的 requestLayout 可能不被主循环消费）
    contentAreaY_ = frame.y + tabAreaHeight_;
    if (index >= 0 && index < static_cast<int>(children.size())) {
        float contentW = frame.width;
        float contentH = frame.height - tabAreaHeight_;
        if (contentH < 0) contentH = 0;
        Constraints childC = {0, contentW, 0, contentH};
        children[index]->measure(childC);
        children[index]->layout({frame.x, contentAreaY_, contentW, contentH});
    }
    // 非选中面板 frame 归零（与 onLayout 同理：旧面板保留 frame 会吃点击）
    for (int i = 0; i < static_cast<int>(children.size()); ++i) {
        if (i == index) continue;
        auto &c = children[i];
        if (c->frame.width != 0 || c->frame.height != 0 || c->frame.x != 0 || c->frame.y != 0) {
            c->layout(Rect{0, 0, 0, 0});
        }
    }

    markDirty();
    requestLayout();
    fireChange();
}

// ═══════════════════════════════════════════════════════════
// applyTabsProps — reconcile 属性覆盖（selectedIndex 受控回写门）
// ═══════════════════════════════════════════════════════════
// 同 StackIndex/Slider/Dropdown/SpinBox 的门控纪律：本次解析值与上轮相同
// = rebuild 未声明新 selectedIndex（onChange 回显写 State、无关 State 变更
// 等触发 rebuild 的常见路径）→ 保留点击/setProp 的命令式运行值。门控缺失
// 时声明式初值（JS 字面量 selectedIndex:0）每轮 reconcile 强制接管：点击
// 切到 2 → onChange 写 State → rebuild 立刻弹回 0，命令式通路形同虚设
// （docsite pages/tabs.js 与 test/ui/tabs.js 演示均此症状）
void Tabs::applyTabsProps(TabsProps tp) {
    bool indexFresh = (tp.selectedIndex != lastParsedIndex_);
    lastParsedIndex_ = tp.selectedIndex;
    int runtime = tp_.selectedIndex;    // 命令式运行值（须在覆盖前捕获）
    bool indexTookOver = false;
    if (indexFresh && tp.selectedIndex != runtime) {
        indexTookOver = true;           // 声明式 selectedIndex 实际变更 → 接管
    } else {
        tp.selectedIndex = runtime;     // 未声明新值：恢复运行值（解析值即运行值：还原无变化）
    }
    tp_ = std::move(tp);
    if (indexTookOver) {
        // 声明式切换 → 立即测量新选中面板（此前可能从未参与测量，同
        // setSelectedIndex 措施）+ onLayout 全量重排（新面板落位 + 其余
        // 面板 frame 归零防吃点击）；不发 onChange——非用户操作，State 源
        // 已持有同一值（回声链由 State 端自行闭环）
        int idx = tp_.selectedIndex;
        if (idx >= 0 && idx < static_cast<int>(children.size())) {
            float contentH = frame.height - tabAreaHeight_;
            if (contentH < 0) contentH = 0;
            Constraints childC = {0, frame.width, 0, contentH};
            children[idx]->measure(childC);
        }
        onLayout();
    }
    markDirty();
    requestLayout();
}

// ═══════════════════════════════════════════════════════════
// getProperty / setProperty — PropBus 支持
// ═══════════════════════════════════════════════════════════
std::string Tabs::getProperty(const char *name) const {
    if (strcmp(name, "selectedIndex") == 0) {
        return std::to_string(tp_.selectedIndex);
    }
    if (strcmp(name, "value") == 0) {
        if (tp_.selectedIndex >= 0 && tp_.selectedIndex < static_cast<int>(tp_.items.size())) {
            return tp_.items[tp_.selectedIndex];
        }
        return "";
    }
    return View::getProperty(name);
}

bool Tabs::setPropertyTyped(const char* name, const TypedProp& value) {
	if (strcmp(name, "selectedIndex") == 0) {
		int idx = -1;
		if (auto *v = std::get_if<std::int64_t>(&value)) { idx = static_cast<int>(*v); }
		else if (auto *s = std::get_if<std::string>(&value)) { idx = std::atoi(s->c_str()); }   // ← 自旧字符串版平移
		else { return false; }
		setSelectedIndex(idx);
		return true;
	}
	return View::setPropertyTyped(name, value);
}

void Tabs::resolveThemeDefaults() {
    auto& t = theme();
    auto& tokens = props.themeTokens;
    auto c = [&](const std::string& p, Color& v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) { v = *t.resolveToken(it->second); return true; }
        return false;
    };
    if (!c("tabColor", tp_.tabColor))
        if (tp_.tabColor.isTransparent())
            tp_.tabColor = t.colors.onSurfaceVariant;
    if (!c("activeColor", tp_.activeColor))
        if (tp_.activeColor.isTransparent())
            tp_.activeColor = t.colors.primary;
    if (!c("indicatorColor", tp_.indicatorColor))
        if (tp_.indicatorColor.isTransparent())
            tp_.indicatorColor = t.colors.primary;
}
