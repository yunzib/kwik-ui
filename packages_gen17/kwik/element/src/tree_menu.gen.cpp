// ============================================================================
// tree_menu.cpp — TreeMenu 树形菜单实现
//
// 三块核心：
//   ① 数据/可见行 — 构造 / applyTreeMenuProps / toggleExpand → rebuildRows 扁平化
//      （同构重喂保留运行时态与行身份；受控 expanded/checked lastParsed 门）
//   ② 行渲染     — TreeRowView：缩进 → 箭头 → 勾选框 → 图标 → 标签
//   ③ 级联勾选   — toggleCheck：子树递归设置 + 自底向上重算半选态
//   ④ 事件通报   — onTreeExpand（开合翻转后）/ onTreeSelect（行区点击）+ onChange 勾选族
// ============================================================================
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

#include "kwik/element/tree_menu.h"

#include "kwik/element/view.h"
#include "kwik/element/scroll_view.h"
#include "kwik/core/props.h"
#include "kwik/core/log.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"
#include "kwik/core/keys.h"

#include "kwik/std_umbrella.h"

// ════════════════════════════════════════════════════════
// TreeRowView — 单行控件（本 TU 内部实现，不导出）
// 作为 ScrollView 的子节点参与滚动/裁剪/命中。
// ════════════════════════════════════════════════════════
namespace {

class TreeRowView : public View {
public:
    TreeRowView(TreeMenu &owner, TreeNodeData *node, int depth) : owner_(owner), node_(node), depth_(depth) {}

    bool matches(TreeNodeData *n) const { return node_ == n; }
    TreeNodeData *node() const { return node_; }
    void markUnused() {
        used_ = false;
        hovered_ = false;
        pressed_ = false;
    }    // 重建时清悬停/按下，杜绝残留
    bool isHovered() const { return hovered_; }    // 供 TreeMenu 集中仲裁扫描
    void applyRow(int idx, int depth) {
        used_ = true;
        depth_ = depth;
        props.visible = true;
        props.y = float(idx) * owner_.treeProps().rowHeight;
    }
    void applyHidden() {
        if (!used_) {
            props.visible = false;
            hovered_ = false;
            pressed_ = false;
        }    // 隐藏行也清悬停/按下（双保险）
    }

protected:
    // 行宽铺满内容区，行高固定（rowHeight）
    Size onMeasure(Constraints constraints) override {
        float w = props.width.value_or(constraints.maxWidth);
        float h = props.height.value_or(owner_.treeProps().rowHeight);
        return constraints.constrain({w, h});
    }

    // 行矩形内命中自身（滚动偏移已由 ScrollView::hitTest 换算）
    EventTarget *hitTest(Point p) override {
        if (!props.visible) return nullptr;
        if (!hitTestSelfAllowed()) return nullptr;    // pointerEvents 放行（行不吞点）
        return frame.contains(p) ? this : nullptr;
    }

    bool onEvent(const DispatchEvent &event) override {
        switch (event.type) {
        case DispatchEvent::Type::Tap: {
            // 点击行同步键盘活动行（焦点高亮/后续方向键锚点）
            owner_.setActiveNode(node_);
            // 局部 x = 屏幕 x - 行 x（direction=vertical，scrollX 恒 0，无需加滚动偏移）
            float lx = event.globalX - frame.x;
            float indentW = float(depth_) * owner_.treeProps().indent;
            if (owner_.treeProps().showCheckbox) {
                const float kBox = 16.0f;
                float bx = indentW + 24.0f;           // 与 onDraw 勾选框 x 一致
                if (lx >= bx && lx <= bx + kBox) {    // 勾选框热区 → 级联勾选
                    owner_.toggleCheck(node_, !node_->checked);
                    return true;
                }
            }
            owner_.toggleExpand(node_);    // 行其余区域 → 展开/折叠（非叶生效）
            owner_.fireRowTap(*node_);     // 单行点击通报（叶/非叶都发；勾选框热区不发——勾选已走 onChange 通报族）
            return true;
        }
        case DispatchEvent::Type::HoverMove:
            if (!hovered_) {
                hovered_ = true;
                markDirty();
            }
            return false;    // 不吞没，继续冒泡
        case DispatchEvent::Type::HoverLeave:
            if (hovered_) {
                hovered_ = false;
                markDirty();
            }
            return false;
        case DispatchEvent::Type::PointerDown:
            if (!pressed_) {
                pressed_ = true;
                markDirty();
            }
            break;
        case DispatchEvent::Type::PointerUp:
        case DispatchEvent::Type::PointerCancel:
            if (pressed_) {
                pressed_ = false;
                markDirty();
            }
            break;
        default: break;
        }
        return View::onEvent(event);
    }

    void onDraw(Graphics &g) override {
        if (!props.visible) return;
        g.save();    // transform/opacity 由 View::encodeList 统一应用

        const TreeMenuProps &tp = owner_.treeProps();
        float rowH = tp.rowHeight;
        float indentW = float(depth_) * tp.indent;
        const bool focusedRow = owner_.isNodeFocused(node_);

        // ① 焦点行/悬停/按下高亮（整行）：焦点行优先（checkboxColor 低透明底，底部统一描 2px 焦点环）；
        //    按下态在 hoverBackground 上压暗（透明=关 opt-in 保持）
        if (focusedRow) {
            Color focusBg{tp.checkboxColor.r, tp.checkboxColor.g, tp.checkboxColor.b, 44};
            g.drawRoundedRect(frame, 4.0f, focusBg);
        } else if (pressed_ && tp.hoverBackground.isVisible()) {
            g.drawRoundedRect(frame, 0.0f, interactionTone(tp.hoverBackground, 0.80f));
        } else if (hovered_ && tp.hoverBackground.isVisible()) {
            g.drawRoundedRect(frame, 0.0f, tp.hoverBackground);
        }

        auto &pipe = TextRenderPipeline::instance();
        FontId fid = pipe.activeFont();

        // ② 展开箭头（仅非叶节点）—— ▼ 展开 / ▶ 折叠
        if (!node_->children.empty()) {
            TextLayoutConfig cfg;
            cfg.maxWidth = 20.0f;
            auto ar = pipe.layoutText(node_->expanded ? "\xE2\x96\xBC" : "\xE2\x96\xB6", fid, rowH * 0.5f, cfg);
            pipe.ensureGlyphs(*ar);
            if (ar && !ar->glyphs.empty()) {
                g.save();
                g.translate(frame.x + indentW + 2.0f, frame.y + (rowH - ar->totalHeight) * 0.5f);
                g.drawTextCached(ar->glyphs, tp.arrowColor);
                g.restore();
            }
        }

        // ③ 勾选框（多选级联）—— ✓ 选中 / 短横线半选 / 空心未选
        if (tp.showCheckbox) {
            const float kBox = 16.0f;
            float bx = frame.x + indentW + 24.0f;
            float by = frame.y + (rowH - kBox) * 0.5f;
            Rect br{bx, by, kBox, kBox};
            if (node_->indeterminate) {
                // 半选态：实心填充 + 短横线（不依赖字形，规避字体覆盖问题）
                g.drawRoundedRect(br, 4.0f, tp.checkboxColor);
                g.drawRect({bx + 4.0f, by + (kBox - 2.0f) * 0.5f, kBox - 8.0f, 2.0f}, theme().colors.onPrimary);
            } else {
                g.drawRoundedRect(br, 4.0f, node_->checked ? tp.checkboxColor : theme().colors.surface);
                g.drawRoundedRectStroke(br, 4.0f, tp.checkboxColor, 1.5f);
                if (node_->checked) {
                    TextLayoutConfig cfg;
                    cfg.maxWidth = kBox;
                    auto mk = pipe.layoutText("\xE2\x9C\x93", fid, kBox * 0.75f, cfg);    // ✓ U+2713
                    pipe.ensureGlyphs(*mk);
                    if (mk && !mk->glyphs.empty()) {
                        g.save();
                        g.translate(bx + (kBox - mk->totalWidth) * 0.5f, by + kBox * 0.5f - mk->totalHeight * 0.5f);
                        g.drawTextCached(mk->glyphs, theme().colors.onPrimary);
                        g.restore();
                    }
                }
            }
        }

        // ④ 节点图标字形（可选）
        float textX = frame.x + indentW + (tp.showCheckbox ? 48.0f : 26.0f);
        if (tp.showIcon && !node_->icon.empty()) {
            TextLayoutConfig cfg;
            cfg.maxWidth = 24.0f;
            auto ic = pipe.layoutText(node_->icon.c_str(), fid, rowH * 0.6f, cfg);
            pipe.ensureGlyphs(*ic);
            if (ic && !ic->glyphs.empty()) {
                g.save();
                g.translate(textX, frame.y + (rowH - ic->totalHeight) * 0.5f);
                g.drawTextCached(ic->glyphs, tp.iconColor);
                g.restore();
                textX += 22.0f;
            }
        }

        // ⑤ 标签文本
        TextLayoutConfig cfg;
        cfg.maxWidth = std::max(0.0f, frame.right() - textX - 4.0f);
        auto tr = pipe.layoutText(node_->title.c_str(), fid, rowH * 0.55f, cfg);
        pipe.ensureGlyphs(*tr);
        if (tr && !tr->glyphs.empty()) {
            g.save();
            g.translate(textX, frame.y + (rowH - tr->totalHeight) * 0.5f);
            g.drawTextCached(tr->glyphs, tp.textColor);
            g.restore();
        }

        // ⑥ 焦点行 2px 主题主色描边（与统一焦点环同色；由 TreeMenu 自绘，基类不叠外框）
        if (focusedRow) {
            Rect ring{frame.x + 1.0f, frame.y + 1.0f, frame.width - 2.0f, frame.height - 2.0f};
            g.drawRoundedRectStroke(ring, 3.0f, theme().colors.primary, 2.0f);
        }

        g.restore();
    }

private:
    TreeMenu &owner_;         // 关联树控件（非拥有）
    TreeNodeData *node_;      // 指向 TreeMenu::nodes_ 内的节点（非拥有）
    int depth_ = 0;           // 缩进级数
    bool hovered_ = false;    // 悬停高亮
    bool pressed_ = false;    // 行按下态（子区域 pressed，PointerDown→Up/Cancel 清位）
    bool used_ = false;
};

}    // namespace

// ════════════════════════════════════════════════════════
// 构造 — 方向强制 vertical + 初始重建可见行
// ════════════════════════════════════════════════════════
TreeMenu::TreeMenu(ViewProps vp, ScrollViewProps sp, TreeMenuProps tp) :
    ScrollView(std::move(vp),
               [&] {
                   sp.direction = ScrollDirection::Vertical;
                   return sp;
               }()),
    tp_(std::move(tp)) {
    nodes_ = tp_.nodes;    //  构造期必须先复制初始数据（reconcile 路径才会走到 applyTreeMenuProps）
    applyTreeMenuProps(tp_);    // 首装统一入口：受控 expanded/checked 键首装即应用（内部 rebuildRows）
}

// ════════════════════════════════════════════════════════
// 可见行重建 — DFS 扁平化（跳过折叠子树）
// ════════════════════════════════════════════════════════
void TreeMenu::rebuildRows() {
    for (auto &c : children)
        if (auto *r = dynamic_cast<TreeRowView *>(c.get())) r->markUnused();

    visibleRows_.clear();    // 可见行序随 DFS 重建（行对象复用，身份不变）
    int idx = 0;
    std::function<void(TreeNodeData &, int)> dfs = [&](TreeNodeData &n, int depth) {
        TreeRowView *row = nullptr;
        for (auto &c : children) {
            auto *r = dynamic_cast<TreeRowView *>(c.get());
            if (r && r->matches(&n)) {
                row = r;
                break;
            }
        }
        if (!row) {
            auto nu = std::make_unique<TreeRowView>(*this, &n, depth);
            row = nu.get();
            addChild(std::move(nu));    // ← 用 addChild 设置 parent_，滚轮父链才能找到 TreeMenu
        }
        row->applyRow(idx++, depth);
        visibleRows_.push_back(row);
        if (n.expanded)
            for (auto &c : n.children) dfs(c, depth + 1);
    };
    for (auto &root : nodes_) dfs(root, 0);

    for (auto &c : children)
        if (auto *r = dynamic_cast<TreeRowView *>(c.get())) r->applyHidden();

    // 展开/折叠或重排后活动行可能被隐藏：聚焦中回落到最近可见祖先/首行，
    // 并挂起 reveal（新行 frame 与 contentSize 要等 onLayout 后才更新）
    if (focused_) normalizeActiveRow();
    requestLayout();
    markAllMeasureDirty();    // 行 needsMeasure_=true → View::layout childChanged 成立 → onLayout 重排行
    markAllDirty();
}

// ════════════════════════════════════════════════════════
// applyTreeMenuProps — reconcile 原地覆盖
// 重喂语义：同构树（同位同标识，key 缺省回退 title）保留运行时布尔态与
// 行身份——行复用走 rebuildRows 的 matches()（按节点指针匹配），不再整树
// clear；静态字段（title/icon）就地同步；节点内 checked/expanded 仅首装种子
// （JS 重喂不回灌内部态）。异构 = 数据换树，旧行销毁整树重建（原语义）。
// 受控 expanded/checked：值变更（或换树后强制）才应用——lastParsed 门。
// ════════════════════════════════════════════════════════
void TreeMenu::applyTreeMenuProps(const TreeMenuProps &tp) {
    tp_ = tp;
    const bool shapeKept = sameShape(nodes_, tp.nodes);    // 必须先于 nodes_ 覆盖判定
    if (shapeKept) {
        for (std::size_t i = 0; i < nodes_.size(); ++i) syncTreeData(nodes_[i], tp.nodes[i]);
    } else {
        // 运行时树整体替换：先清活动节点/可见行（旧节点指针随 nodes_ 覆盖失效）
        activeNode_ = nullptr;
        visibleRows_.clear();
        nodes_ = tp.nodes;    // 运行时树整体替换（旧行先于本句被 children.clear() 销毁，无悬垂）
    }

    // ── 受控键应用：门 = 值变更；换树（!shapeKept）后强制重应用（新树态取种子）──
    if (tp.checkedControlled && (!shapeKept || tp.checked != lastParsedChecked_)) {
        applyCheckedSet(splitCsv(tp.checked));    // 整集合覆盖口径（同 setProp("checked")，含级联+半选推导）
        lastParsedChecked_ = tp.checked;
    }
    if (tp.expandedControlled && (!shapeKept || tp.expanded != lastParsedExpanded_)) {
        if (applyExpandedMap(tp.expanded)) markAllDirty();    // 逐键覆盖口径（未列键保持运行时态；箭头字形随态重绘）
        lastParsedExpanded_ = tp.expanded;
    }

    if (shapeKept) {
        rebuildRows();       // 行按 matches 复用——身份不变；展开态变化联动可见行增减
    } else {
        activeNode_ = nullptr;
        visibleRows_.clear();
        children.clear();    // 数据替换 → 旧行销毁（此路径 eventRouter 已 reset，安全）
        rebuildRows();
    }
}

// ════════════════════════════════════════════════════════
// resolveThemeDefaults — 颜色主题解析
//   token 优先（@xxx → 对应字段）；未给 token 且仍透明哨兵 → 语义主题回填：
//   textColor→onSurface、iconColor/arrowColor→onSurfaceVariant、
//   checkboxColor→primary、hoverBackground→surfaceVariant。
//   行控件 onDraw 每帧活读 treeProps()，本函数更新后下一次绘制即生效；
//   reconcile 每轮 applyTreeMenuProps 重置哨兵后重放，主题切换即跟随。
// ════════════════════════════════════════════════════════
void TreeMenu::resolveThemeDefaults() {
    ScrollView::resolveThemeDefaults();    // 滚动条颜色随主题（sp_ 同款解析）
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
    if (!c("textColor", tp_.textColor))
        if (tp_.textColor.isTransparent()) tp_.textColor = t.colors.onSurface;
    if (!c("iconColor", tp_.iconColor))
        if (tp_.iconColor.isTransparent()) tp_.iconColor = t.colors.onSurfaceVariant;
    if (!c("checkboxColor", tp_.checkboxColor))
        if (tp_.checkboxColor.isTransparent()) tp_.checkboxColor = t.colors.primary;
    if (!c("hoverBackground", tp_.hoverBackground))
        if (tp_.hoverBackground.isTransparent()) tp_.hoverBackground = t.colors.surfaceVariant;
    if (!c("arrowColor", tp_.arrowColor))
        if (tp_.arrowColor.isTransparent()) tp_.arrowColor = t.colors.onSurfaceVariant;
}

// ════════════════════════════════════════════════════════
// 键盘导航（H7）—— 可见行序/活动节点/焦点行 reveal
// ════════════════════════════════════════════════════════
int TreeMenu::rowIndexOf(const TreeNodeData *n) const {
    if (!n) return -1;
    for (std::size_t i = 0; i < visibleRows_.size(); ++i) {
        auto *row = static_cast<TreeRowView *>(visibleRows_[i]);
        if (row->node() == n) return static_cast<int>(i);
    }
    return -1;
}

int TreeMenu::activeRowIndex() const {
    return rowIndexOf(activeNode_);
}

TreeNodeData *TreeMenu::parentOf(TreeNodeData *n) {
    if (!n) return nullptr;
    std::function<TreeNodeData *(TreeNodeData &)> find = [&](TreeNodeData &cur) -> TreeNodeData * {
        for (auto &c : cur.children) {
            if (&c == n) return &cur;
            if (TreeNodeData *p = find(c)) return p;
        }
        return nullptr;
    };
    for (auto &root : nodes_) {
        if (TreeNodeData *p = find(root)) return p;
    }
    return nullptr;
}

void TreeMenu::normalizeActiveRow() {
    if (visibleRows_.empty()) {
        activeNode_ = nullptr;
        revealPending_ = false;
        return;
    }
    if (rowIndexOf(activeNode_) >= 0) {
        if (focused_) revealPending_ = true;
        return;
    }
    // 活动节点不可见（祖先折叠/初次聚焦）：沿父链回落最近可见祖先，否则首行
    TreeNodeData *n = activeNode_;
    while (n) {
        TreeNodeData *p = parentOf(n);
        if (!p) break;
        n = p;
        if (rowIndexOf(n) >= 0) {
            activeNode_ = n;
            if (focused_) revealPending_ = true;
            return;
        }
    }
    activeNode_ = static_cast<TreeRowView *>(visibleRows_.front())->node();
    if (focused_) revealPending_ = true;
}

void TreeMenu::revealActiveRowNow() {
    if (!focused_) return;
    int idx = activeRowIndex();
    if (idx < 0) return;
    auto *row = static_cast<TreeRowView *>(visibleRows_[idx]);
    ensureVisible(row->frame);    // ScrollView 视口带最小位移 + 打断 fling/回弹 + clamp
}

void TreeMenu::setActiveNode(TreeNodeData *n) {
    if (activeNode_ == n) {
        if (focused_) revealActiveRowNow();
        return;
    }
    activeNode_ = n;
    markAllDirty();    // 焦点行高亮切换（旧行/新行一并重录）
    if (focused_) revealActiveRowNow();
}

void TreeMenu::onLayout() {
    ScrollView::onLayout();    // 行 frame / contentSize_ 更新 + 滚动 clamp
    if (revealPending_) {
        revealPending_ = false;
        if (focused_) revealActiveRowNow();    // 扩展/折叠后新行已落位，再确保活动行入视口
    }
}

bool TreeMenu::handleKeyAction(std::uint32_t key) {
    const int n = static_cast<int>(visibleRows_.size());
    if (n == 0) return false;
    // ↑/↓：在可见行序中移动活动行（首尾夹紧不环绕）；无活动行时从首/末起步
    if (key == keyValue(Key::ArrowUp) || key == keyValue(Key::ArrowDown)) {
        const bool down = key == keyValue(Key::ArrowDown);
        int idx = activeRowIndex();
        if (idx < 0) idx = down ? -1 : n;
        int next = std::clamp(idx + (down ? 1 : -1), 0, n - 1);
        TreeNodeData *target = static_cast<TreeRowView *>(visibleRows_[next])->node();
        if (target != activeNode_) setActiveNode(target);
        else revealActiveRowNow();
        return true;
    }
    // Home/End：可见行首/末
    if (key == keyValue(Key::Home) || key == keyValue(Key::End)) {
        TreeNodeData *target =
            static_cast<TreeRowView *>(visibleRows_[key == keyValue(Key::Home) ? 0 : n - 1])->node();
        if (target != activeNode_) setActiveNode(target);
        else revealActiveRowNow();
        return true;
    }
    int idx = activeRowIndex();
    if (idx < 0) return false;
    TreeNodeData *node = activeNode_;
    if (!node) return false;

    if (key == keyValue(Key::ArrowLeft)) {    // ←：展开的非叶折叠；否则回到父节点
        if (!node->children.empty() && node->expanded) {
            toggleExpand(node);    // 活动行保持自身；rebuildRows 挂起 reveal、onLayout 后定位
            return true;
        }
        if (TreeNodeData *p = parentOf(node)) setActiveNode(p);
        return true;
    }
    if (key == keyValue(Key::ArrowRight)) {    // →：折叠的非叶展开；已展开则进入首个子节点
        if (!node->children.empty() && !node->expanded) {
            toggleExpand(node);    // 活动行保持自身；展开子行由 onLayout 后 reveal
            return true;
        }
        if (!node->children.empty() && node->expanded && idx + 1 < n) {
            TreeNodeData *child = static_cast<TreeRowView *>(visibleRows_[idx + 1])->node();
            if (child && parentOf(child) == node) setActiveNode(child);
        }
        return true;
    }
    if (key == keyValue(Key::Enter)) {    // Enter：同指针点击行区（非叶展开折叠 + onTreeExpand + onTreeSelect）
        toggleExpand(node);
        fireRowTap(*node);
        return true;
    }
    if (key == keyValue(Key::Space)) {    // Space：显示勾选框时切换级联勾选（同勾选框热区，不发 onTreeSelect）
        if (!tp_.showCheckbox) return false;
        toggleCheck(node, !node->checked);
        return true;
    }
    return false;
}

// ════════════════════════════════════════════════════════
// onEvent — 焦点态 + 键盘导航 + 悬停行集中仲裁（HoverMove 从行冒泡上来）
// 行级 hovered_ 保证同时至多一行，此处仅检测悬停行是否变化：
// 变化 → 自身 markDirty() → ③态整区底图擦除 + 全量重录，
// 清除滚轮 ③态帧烘焙进缓存画布的旧灰底残留（修复多行灰底）。
// 其余事件（滚动条拖拽等）委托 ScrollView::onEvent，行为不变。
// ════════════════════════════════════════════════════════
bool TreeMenu::onEvent(const DispatchEvent &event) {
    updateInteractionState(event);    // 容器级通用态跟踪（显式 hover/pressed 样式可用）
    if (event.type == DispatchEvent::Type::FocusGained) {
        focused_ = true;
        normalizeActiveRow();    // 记忆活动行仍可见则保留；否则回落可见祖先/首行
        markAllDirty();
        int idx = activeRowIndex();
        bool laidOut = idx >= 0 && static_cast<TreeRowView *>(visibleRows_[idx])->frame.height > 0.0f;
        if (laidOut) {
            revealPending_ = false;
            revealActiveRowNow();
        } else {
            revealPending_ = activeNode_ != nullptr;
            requestLayout();
        }
        return ScrollView::onEvent(event);    // 基类置 keyboardFocused_ + JS onFocus 槽
    }
    if (event.type == DispatchEvent::Type::FocusLost) {
        focused_ = false;
        revealPending_ = false;
        markAllDirty();    // 清焦点行高亮
        return ScrollView::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::KeyAction && isEnabled() && focused_) {
        if (handleKeyAction(event.keyCode)) return true;
    }
    if (event.type == DispatchEvent::Type::HoverMove) {
        TreeRowView *row = nullptr;
        for (auto &c : children) {    // 行级 HoverMove 先于冒泡置位，扫描唯一悬停行
            auto *r = dynamic_cast<TreeRowView *>(c.get());
            if (r && r->props.visible && r->isHovered()) {
                row = r;
                break;
            }
        }
        if (row != hoveredRow_) {    // 悬停行变化 → ③态整区重绘
            hoveredRow_ = row;
            markDirty();
        }
        return false;    // 保持原冒泡语义
    }
    return ScrollView::onEvent(event);
}

// ════════════════════════════════════════════════════════
// toggleExpand — 展开/折叠（非叶节点）
// ════════════════════════════════════════════════════════
void TreeMenu::toggleExpand(TreeNodeData *n) {
    if (!n || n->children.empty()) return;
    n->expanded = !n->expanded;
    rebuildRows();
    fireTreeExpand(*n);    // 单节点展开通报（受控应用/换树不在此路径，不回发）
}

// ════════════════════════════════════════════════════════
// 级联勾选
// ════════════════════════════════════════════════════════
void TreeMenu::setCheckedRecursive(TreeNodeData &n, bool val) {
    n.checked = val;
    n.indeterminate = false;
    for (auto &c : n.children) setCheckedRecursive(c, val);
}

/// @brief 自底向上重算：返回 checked；父节点按子节点推导 全选/半选/未选
bool TreeMenu::recomputeCascade(TreeNodeData &n) {
    if (n.children.empty()) {
        n.indeterminate = false;
        return n.checked;
    }
    bool any = false, all = true;
    for (auto &c : n.children) {
        bool cc = recomputeCascade(c);
        any = any || cc || c.indeterminate;
        all = all && cc && !c.indeterminate;
    }
    if (!any) {
        n.checked = false;
        n.indeterminate = false;
    } else if (all) {
        n.checked = true;
        n.indeterminate = false;
    } else {
        n.checked = false;
        n.indeterminate = true;
    }
    return n.checked;
}

void TreeMenu::toggleCheck(TreeNodeData *n, bool val) {
    if (!n) return;
    setCheckedRecursive(*n, val);                        // ① 子树级联设置
    for (auto &root : nodes_) recomputeCascade(root);    // ② 全局自底向上推导半选态
    markAllDirty();                                      // ③ 仅状态变化，行数不变
    fireChange();
}

// ════════════════════════════════════════════════════════
// fireChange — 收集全部勾选节点 key 触发 onChange
// ════════════════════════════════════════════════════════
void TreeMenu::fireChange() {
    if (!handlers.onChange) return;
    std::vector<std::string> keys;
    std::function<void(TreeNodeData &)> dfs = [&](TreeNodeData &n) {
        if (n.checked) keys.push_back(n.key.empty() ? n.title : n.key);
        for (auto &c : n.children) dfs(c);
    };
    for (auto &root : nodes_) dfs(root);
    std::string joined;
    for (auto &k : keys) {
        if (!joined.empty()) joined += ",";
        joined += k;
    }
    handlers.onChange(ChangeArgs{TypedProp{joined}, static_cast<int>(keys.size())});
}

// ════════════════════════════════════════════════════════
// 事件面 + 同构/受控助手
// ════════════════════════════════════════════════════════

/// @brief key 缺省回退 title（与 fireChange/getProp("checked") 通报口径一致）
std::string TreeMenu::nodeKeyOf(const TreeNodeData &n) {
    return n.key.empty() ? n.title : n.key;
}

void TreeMenu::fireTreeExpand(const TreeNodeData &n) {
    if (handlers.onTreeExpand) handlers.onTreeExpand(TreeArgs{nodeKeyOf(n), n.expanded});
}

void TreeMenu::fireRowTap(const TreeNodeData &n) {
    if (handlers.onTreeSelect) handlers.onTreeSelect(TreeArgs{nodeKeyOf(n), n.expanded});
}

/// @brief 同构判定：同位同标识（key 缺省回退 title）+ 子树结构逐位一致
bool TreeMenu::sameShape(const std::vector<TreeNodeData> &a, const std::vector<TreeNodeData> &b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (nodeKeyOf(a[i]) != nodeKeyOf(b[i])) return false;
        if (!sameShape(a[i].children, b[i].children)) return false;
    }
    return true;
}

/// @brief 同构下同步静态字段：title/icon 就地刷新（行每帧读 node_->title，零额外重排）；
/// key 非空时 title 可自由变更（身份以 key 计），空键节点同构必然等价（no-op）；
/// checked/expanded/indeterminate 原样保留——运行时态为准，节点种子不回灌
void TreeMenu::syncTreeData(TreeNodeData &dst, const TreeNodeData &src) {
    dst.title = src.title;
    dst.icon = src.icon;
    for (std::size_t i = 0; i < dst.children.size(); ++i) syncTreeData(dst.children[i], src.children[i]);
}

/// @brief CSV 切分（PropBus "checked" 与受控勾选共用）：空段跳过
std::vector<std::string> TreeMenu::splitCsv(const std::string &s) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else
            cur += ch;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

/// @brief 受控展开应用："a:1,b:0" 逐键置位（未列出/失配的键保持运行时态自持）。
/// 键命中即翻转或校准，返回是否有实际状态变化（供 markAllDirty 判定）
bool TreeMenu::applyExpandedMap(const std::string &map) {
    if (map.empty()) return false;
    std::function<TreeNodeData *(TreeNodeData &, const std::string &)> find =
        [&](TreeNodeData &n, const std::string &k) -> TreeNodeData * {
        if (nodeKeyOf(n) == k) return &n;
        for (auto &c : n.children)
            if (TreeNodeData *hit = find(c, k)) return hit;
        return nullptr;
    };
    bool changed = false;
    for (const auto &entry : splitCsv(map)) {
        // 段格式 key:0/1（按末两字符解析，键内含 ':' 不受影响）；缺 ":" 首段或
        // 非法旗标整段跳过（Log::warn 一次，lastParsed 门保证同值重喂不重复刷屏）
        if (entry.size() < 3 || entry[entry.size() - 2] != ':'
            || (entry.back() != '0' && entry.back() != '1')) {
            Log::warn("[TreeMenu] expanded map 段应为 key:0/1 —— 跳过: \"{}\"", entry);
            continue;
        }
        const std::string k = entry.substr(0, entry.size() - 2);
        const bool on = entry.back() == '1';
        bool hit = false;
        for (auto &root : nodes_) {
            if (TreeNodeData *n = find(root, k)) {
                if (n->expanded != on) {
                    n->expanded = on;
                    changed = true;
                }
                hit = true;
                break;
            }
        }
        if (!hit) Log::warn("[TreeMenu] expanded map 键未命中: \"{}\"", k);
    }
    if (changed) rebuildRows();    // 展开态变化 → 可见行增减（行身份仍按节点指针复用）
    return changed;
}

// ════════════════════════════════════════════════════════
// getProperty / setProperty — PropBus 支持
// ════════════════════════════════════════════════════════
std::string TreeMenu::getProperty(const char *name) const {
    if (strcmp(name, "checked") == 0) {
        // 返回逗号连接的勾选 key 列表（无 key 时回退 title）
        std::vector<std::string> keys;
        std::function<void(const TreeNodeData &)> dfs = [&](const TreeNodeData &n) {
            if (n.checked) keys.push_back(n.key.empty() ? n.title : n.key);
            for (auto &c : n.children) dfs(c);
        };
        for (auto &root : nodes_) dfs(root);
        std::string joined;
        for (auto &k : keys) {
            if (!joined.empty()) joined += ",";
            joined += k;
        }
        return joined;
    }
    if (strcmp(name, "expanded") == 0) {
        // 非叶节点全量 map "a:1,b:0"（DFS 序；与受控键格式同形——读侧输出
        // 可直接回喂 setProp("expanded")，读/写对偶）
        std::string joined;
        std::function<void(const TreeNodeData &)> dfs = [&](const TreeNodeData &n) {
            if (!n.children.empty()) {
                if (!joined.empty()) joined += ",";
                joined += nodeKeyOf(n) + ":" + (n.expanded ? "1" : "0");
            }
            for (auto &c : n.children) dfs(c);
        };
        for (auto &root : nodes_) dfs(root);
        return joined;
    }
    return ScrollView::getProperty(name);    // 继承滚动属性（scrollX/scrollY/direction）
}

/// @brief 按 key（或 title）集合覆盖勾选：命中的级联置 true，其余清空，再推导半选态
bool TreeMenu::applyCheckedSet(const std::vector<std::string> &want) {
    std::function<void(TreeNodeData &)> clear = [&](TreeNodeData &n) {
        n.checked = false;
        n.indeterminate = false;
        for (auto &c : n.children) clear(c);
    };
    for (auto &root : nodes_) clear(root);

    std::function<bool(TreeNodeData &, const std::string &)> findAndSet = [&](TreeNodeData &n,
                                                                              const std::string &key) -> bool {
        if (n.key == key || n.title == key) {
            setCheckedRecursive(n, true);
            return true;
        }
        for (auto &c : n.children)
            if (findAndSet(c, key)) return true;
        return false;
    };
    for (auto &w : want)
        for (auto &root : nodes_)
            if (findAndSet(root, w)) break;
    for (auto &root : nodes_) recomputeCascade(root);
    markAllDirty();
    return true;
}



bool TreeMenu::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "checked") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            return applyCheckedSet(splitCsv(*s));    // 整集合覆盖口径（含级联+半选推导）
        }
    }
    if (strcmp(name, "expanded") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            if (applyExpandedMap(*s)) markAllDirty();    // 逐键覆盖口径（未列/未命中键保持运行时态）
            return true;                                 // 键失配 = 已按语义就近处理（不落入通用回退链）
        }
    }
    return ScrollView::setPropertyTyped(name, value);    // 继承滚动属性写入（scrollX/scrollY/direction）
}
