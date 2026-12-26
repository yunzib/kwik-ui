// C 库函数全局名（std 模块不导出 C 函数 using 声明）；string.h 无 C++ 包装，直通纯 C
#include <string.h>

#include "kwik/element/tabs.h"

#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"
#include "kwik/core/keys.h"
#include "kwik/core/types.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/constraints.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

// ── 布局常量 ──────────────────────────────────────────────

/// 标签上下内边距 (px)
static constexpr float kTabPaddingV = 10.0f;

/// 标签左右内边距 (px，自然宽度模式下文字两侧留白)
static constexpr float kTabPaddingH = 16.0f;

/// 最小标签宽度 (px)
static constexpr float kMinTabWidth = 60.0f;

// ═══════════════════════════════════════════════════════════
// resolvedPadding — padding 百分比基准 = 父内容宽（布局相缓存约束有界取上限；
// 无界回退自身 frame 宽，CSS containing block 口径）
// ═══════════════════════════════════════════════════════════
EdgeInsets Tabs::resolvedPadding() const {
    const Constraints &lc = lastLayoutConstraints();
    float basis = lc.maxWidth < Constraints::INF ? lc.maxWidth : frame.width;
    return props.padding.resolved(basis);
}

// ═══════════════════════════════════════════════════════════
// layoutTabs — 逐一排版标签文字，计算宽度
// ═══════════════════════════════════════════════════════════
void Tabs::layoutTabs(float availContentW) {
    auto &pipe = TextRenderPipeline::instance();
    FontId fid = pipe.activeFont();
    // 可用宽含无界哨兵（INF）时不能拿去做等分分母：回退 200 保持旧防御口径
    float availW = availContentW;
    if (!(availW > 0.0f) || availW >= Constraints::INF) availW = 200;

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
// 通用尺寸口径（border-box）：显式 px / widthPct-heightPct（基准父 content）/
// 缺省宽度填满或由标签+选中面板决定；总尺寸含 padding，内容区 = frame 扣 padding。
// 高度自动 = padding.vertical + tab 条高度 + 选中内容面板高度；min/max 钳制。
// ═══════════════════════════════════════════════════════════
Size Tabs::onMeasure(Constraints constraints) {
    // padding 百分比基准 = 父内容宽（约束无界时回退显式/百分比宽，无则 0）
    float padBasis = constraints.maxWidth < Constraints::INF
                         ? constraints.maxWidth
                         : ((props.width.has_value() || props.widthPct.has_value()) ? props.width.value_or(0.0f) : 0.0f);
    EdgeInsets pad = props.padding.resolved(padBasis);
    const float padW = pad.horizontal();
    const float padV = pad.vertical();

    const bool explicitW = props.width.has_value() || props.widthPct.has_value();
    const bool explicitH = props.height.has_value() || props.heightPct.has_value();
    auto [effW, effH] = View::resolveEffectiveSize(props, constraints);

    // 初测内容宽：显式尺寸（受父约束上限）扣 padding；否则父可用内容宽（无界回退 200）
    float initialContentW = 200.0f;
    if (explicitW && effW < Constraints::INF) {
        initialContentW = std::max(0.0f, std::min(effW, constraints.maxWidth) - padW);
    } else if (constraints.maxWidth < Constraints::INF) {
        initialContentW = std::max(0.0f, constraints.maxWidth - padW);
    }
    layoutTabs(initialContentW);

    // 选中内容区的可用高度（显式高扣 padding+tab 条；自动高沿用父约束）
    float contentMaxH = Constraints::INF;
    if (explicitH) {
        contentMaxH = std::max(0.0f, std::min(effH, constraints.maxHeight) - padV - tabAreaHeight_);
    } else if (constraints.maxHeight < Constraints::INF) {
        contentMaxH = std::max(0.0f, constraints.maxHeight - padV - tabAreaHeight_);
    }

    const int sel = tp_.selectedIndex;
    const bool hasSel = sel >= 0 && sel < static_cast<int>(children.size());
    Size childSize{0, 0};
    if (hasSel) {
        Constraints childC = {0, initialContentW, 0, contentMaxH};
        childSize = children[sel]->measure(childC);
    }

    // 尺寸决策：显式宽高直接采用；自动宽 = max(标签条, 选中面板)+padding；自动高 = tab 条+面板+padding
    float w = explicitW ? std::min(effW, constraints.maxWidth)
                        : std::max(totalContentWidth_ + padW, childSize.width + padW);
    float h = explicitH ? std::min(effH, constraints.maxHeight) : tabAreaHeight_ + childSize.height + padV;
    Size final = constraints.constrain(applySizeLimits(props, {w, h}));

    // 最终内容宽因 min/max/约束/自适应收口而与初测不同 → 按最终内容宽重排标签；
    // 选中面板同步按最终内容区重测（自动高随换行高度再收口）
    const float finalContentW = std::max(0.0f, final.width - padW);
    const bool needRelayout = std::abs(finalContentW - initialContentW) > 0.01f;
    if (needRelayout) layoutTabs(finalContentW);
    if (hasSel && (needRelayout || explicitH)) {
        float finalChildH = explicitH ? std::max(0.0f, final.height - padV - tabAreaHeight_) : contentMaxH;
        Size cs2 = children[sel]->measure(Constraints{0, finalContentW, 0, finalChildH});
        if (!explicitH) {
            Size limited = applySizeLimits(props, {final.width, tabAreaHeight_ + cs2.height + padV});
            final = constraints.constrain(limited);
        }
    }
    return final;
}

// ═══════════════════════════════════════════════════════════
// onLayout — 子控件布局
//
// 仅选中 child 参与布局，位于 tab 条下方。
// 非选中 child 保持空 frame (0,0,0,0)，不绘制、不响应点击。
// ═══════════════════════════════════════════════════════════
void Tabs::onLayout() {
    // border-box：内容区 = frame 内缩 padding，再在垂直方向扣标签条高度
    EdgeInsets pad = resolvedPadding();
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top;
    const float contentW = std::max(0.0f, frame.width - pad.horizontal());
    const float contentH = std::max(0.0f, frame.height - pad.vertical() - tabAreaHeight_);
    contentAreaY_ = contentY + tabAreaHeight_;

    int idx = tp_.selectedIndex;
    if (idx >= 0 && idx < static_cast<int>(children.size())) {
        Rect childFrame = {contentX, contentAreaY_, contentW, contentH};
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

    // transform / opacity 由 View::encodeList 统一应用（含自绘标签/内容）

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
    // border-box：标签条与内容区都以 frame 扣 padding 后的内容盒为原点
    EdgeInsets pad = resolvedPadding();
    const float originX = frame.x + pad.left;
    const float originY = frame.y + pad.top;
    const float contentW = std::max(0.0f, frame.width - pad.horizontal());
    float drawY = originY + kTabPaddingV;

    for (std::size_t i = 0; i < n; ++i) {
        float x0 = originX + tabX(static_cast<int>(i));
        float w = tabWidths_[i];
        float h = tabAreaHeight_;

        // ── tab 背景 ──
        Color bg = (static_cast<int>(i) == tp_.selectedIndex)
                       ? tp_.activeTabBackground
                       : tp_.tabBackground;
        if (bg.a > 0) {
            graphics.drawRect({x0, originY, w, h}, bg);
        }
        // 默认 hover/pressed 状态层（标签子区域）：主题主色低透明圆角叠层
        if (static_cast<int>(i) == hoveredTab_ || static_cast<int>(i) == pressedTab_) {
            Color tint = tp_.activeColor.isVisible() ? tp_.activeColor : tp_.tabColor;
            tint.a = static_cast<std::uint8_t>(static_cast<int>(i) == pressedTab_ ? 44 : 22);
            if (tint.a > 0) {
                graphics.drawRoundedRect({x0 + 2.0f, originY + 2.0f, std::max(0.0f, w - 4.0f),
                                          std::max(0.0f, h - 4.0f)},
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
            float lineY = originY + h - tp_.indicatorHeight;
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
        // 内容区 = frame 扣 padding - tab 条高度，child 只能画在这个范围内
        float contentH = frame.height - pad.vertical() - tabAreaHeight_;
        if (contentH > 0) {
            graphics.save();
            // 裁剪矩形 = 内容区（与 onLayout 中 child 的 frame 一致）
            graphics.clipRoundedRect({originX, contentAreaY_, contentW, contentH}, 0);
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
    // 与 onDraw/onLayout 同口径：标签条位于 padding 内容盒原点（扣 padding）
    EdgeInsets pad = resolvedPadding();
    const float lx = localX - pad.left;
    const float ly = localY - pad.top;
    // 与 onDraw 同防线：重测同步前的窗口期按旧向量长度截断，新 tab 下帧出现
    std::size_t n = std::min({tp_.items.size(), tabWidths_.size(), tabLayouts_.size()});
    for (std::size_t i = 0; i < n; ++i) {
        float x0 = tabX(static_cast<int>(i));
        float x1 = x0 + tabWidths_[i];
        if (lx >= x0 && lx < x1 && ly >= 0 && ly < tabAreaHeight_) {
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
    const int count = static_cast<int>(tp_.items.size());
    if (count <= 0) return;
    index = clampIndex(count, index);    // 越界输入夹紧到首/末标签
    if (index == tp_.selectedIndex) return;
    tp_.selectedIndex = index;

    // 立即测量+布局新选中 child（框架的 requestLayout 可能不被主循环消费）
    // border-box：与 onLayout 同口径，内容区 = frame 扣 padding 与标签条
    EdgeInsets pad = resolvedPadding();
    const float contentX = frame.x + pad.left;
    const float contentY = frame.y + pad.top;
    const float contentW = std::max(0.0f, frame.width - pad.horizontal());
    const float contentH = std::max(0.0f, frame.height - pad.vertical() - tabAreaHeight_);
    contentAreaY_ = contentY + tabAreaHeight_;
    if (index >= 0 && index < static_cast<int>(children.size())) {
        Constraints childC = {0, contentW, 0, contentH};
        children[index]->measure(childC);
        children[index]->layout({contentX, contentAreaY_, contentW, contentH});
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
    // P1a：按上轮解析原件比对——主题回填色不参与零动作判定
    const bool sameParsed = structPropsEqual(tp, lastParsedProps_);
    lastParsedProps_ = tp;
    const int count = static_cast<int>(tp.items.size());
    const int parsedIndex = clampIndex(count, tp.selectedIndex);
    bool indexFresh = (parsedIndex != lastParsedIndex_);
    lastParsedIndex_ = parsedIndex;
    if (sameParsed) {
        // 解析原件未变：还原主题四色/指示线槽位供 resolveThemeDefaults 重放，
        // 保留运行 selectedIndex
        tp_.tabColor = tp.tabColor;
        tp_.activeColor = tp.activeColor;
        tp_.tabBackground = tp.tabBackground;
        tp_.activeTabBackground = tp.activeTabBackground;
        tp_.indicatorColor = tp.indicatorColor;
        return;
    }
    int runtime = clampIndex(count, tp_.selectedIndex);    // 命令式运行值（夹紧到新标签数）
    bool indexTookOver = false;
    if (indexFresh && parsedIndex != runtime) {
        indexTookOver = true;           // 声明式 selectedIndex 实际变更 → 接管
        tp.selectedIndex = parsedIndex;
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
    // tab 背景默认透明（不绘制）；仅显式 @token/字面色覆盖，故无默认回填
    c("tabBackground", tp_.tabBackground);
    c("activeTabBackground", tp_.activeTabBackground);
}
