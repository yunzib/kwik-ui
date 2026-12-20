#ifndef KWIK_ELEMENT_TREE_MENU_H
#define KWIK_ELEMENT_TREE_MENU_H
// ============================================================================
// tree_menu.cppm — TreeMenu 树形菜单模块接口
//
// 设计：TreeMenu 继承 ScrollView，复用裁剪视口 / 滚动偏移 / 滚动条 / 滚轮 /
//       内容命中。树逻辑在子类叠加：
//         - 数据：TreeNodeData 递归树（JS nodes 解析，兼作运行时树）
//         - 可见行：DFS 扁平化 → 每行一个 TreeRowView（ScrollView 子节点）
//         - 交互：勾选框 = 级联多选；行其余区域 = 展开/折叠
//         - 通报：onTreeExpand/onTreeSelect + 受控 expanded/checked
//           （受控键存在即受控；同构重喂保留运行时态与行身份）
// 注意：TreeMenu 不接受 JS children（数据走 nodes），reconcile 时行由内部重建。
// ============================================================================

#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/props.h"
#include "kwik/render/graphics.h"
#include "kwik/element/view.h"
#include "kwik/element/scroll_view.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

class TreeMenu : public ScrollView {
public:
    TreeMenu() = default;

    /**
     * @brief 构造树形菜单（定义在 .cpp，初始即重建可见行）
     * @param vp 通用 View 属性
     * @param sp 滚动属性（direction 强制 vertical，避免误设横轴破坏树布局）
     * @param tp 树专有属性（含初始 nodes 数据）
     */
    explicit TreeMenu(ViewProps vp, ScrollViewProps sp = {}, TreeMenuProps tp = {});

    ElementType type() const override { return ElementType::TreeMenu; }

    /// @brief 当前树配置（reconcile 用）
    const TreeMenuProps &treeProps() const { return tp_; }

    /// @brief 增量更新树属性（reconcile 原地覆盖，重建可见行）
    void applyTreeMenuProps(const TreeMenuProps &tp);

    // ── 属性读写（getProp/setProp 支持 checked/expanded）──
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    /** @brief 主题 token 解析 + 五个颜色字段默认哨兵回填
     *  （textColor→onSurface，iconColor/arrowColor→onSurfaceVariant，
     *   checkboxColor→primary，hoverBackground→surfaceVariant） */
    void resolveThemeDefaults() override;

    // ── 行控件（同 TU TreeRowView）调用的公共接口 ──
    /// @brief 展开/折叠节点（叶节点忽略；翻转后通报 onTreeExpand）
    void toggleExpand(TreeNodeData *n);
    /// @brief 勾选/取消节点（含子孙级联 + 祖先半选态推导）
    void toggleCheck(TreeNodeData *n, bool val);
    /// @brief 单行点击通报（行区命中；勾选框热区不发——勾选走 onChange 通报族）
    void fireRowTap(const TreeNodeData &n);

    // ── 键盘导航（H7：上下/左右/Home/End/Enter/Space + 焦点行 reveal）──
    /// @brief 当前键盘活动节点（无则 nullptr；树失焦后保留记忆，重新聚焦校验可见性）
    const TreeNodeData *activeNode() const { return activeNode_; }
    /// @brief 树当前是否持有键盘焦点（行焦点高亮判据）
    bool hasActiveFocus() const { return focused_; }
    /// @brief 设置活动节点（点击行/方向键共用入口：刷新行高亮并按需 reveal）
    void setActiveNode(TreeNodeData *n);
    /// @brief 节点是否为当前焦点行（TreeRowView 绘制焦点高亮查询）
    bool isNodeFocused(const TreeNodeData *n) const { return focused_ && activeNode_ == n; }

protected:
    /// @brief 悬停行集中仲裁（HoverMove 冒泡至此；悬停行变化 → ③态整区重绘，清缓存灰底残留）
    /// + 焦点事件/键盘导航（H7）
    bool onEvent(const DispatchEvent &event) override;
    /// @brief 布局后处理挂起的活动行 reveal（扩展/折叠新增行 frame 更新后再滚动定位）
    void onLayout() override;
    /// 焦点环由焦点行自绘（TreeRowView 行内 2px #4285F4 描边），基类不再画整树外框
    bool drawsOwnFocusIndicator() const override { return true; }

private:
    View *hoveredRow_ = nullptr;    // 当前悬停行（③态触发用）
    std::vector<View *> visibleRows_;    // 可见行（DFS 顺序，元素均为 TreeRowView*；重建时更新）
    bool focused_ = false;               // 键盘焦点态（FocusGained/Lost 维护）
    TreeNodeData *activeNode_ = nullptr; // 活动节点（行焦点高亮与方向键锚点；指针归 nodes_ 所有）
    bool revealPending_ = false;         // 等下一次 onLayout 后 reveal 活动行

    void rebuildRows();                                            // DFS 扁平化可见节点 → 重建行子节点
    void fireChange();                                             // 收集勾选 key 触发 onChange
    bool applyCheckedSet(const std::vector<std::string> &want);    // 覆盖勾选集合（含级联推导）
    static void setCheckedRecursive(TreeNodeData &n, bool val);    // 子树级联设置
    static bool recomputeCascade(TreeNodeData &n);                 // 自底向上重算半选态

    // ── 键盘导航助手（H7）──
    int rowIndexOf(const TreeNodeData *n) const;    // 节点在 visibleRows_ 的序号（-1=不可见/空）
    int activeRowIndex() const;                     // 活动行序号（-1=无活动行）
    TreeNodeData *parentOf(TreeNodeData *n);        // 查找父节点（根返回 nullptr）
    void normalizeActiveRow();                      // 活动节点不可见时回落到最近可见祖先/首行
    void revealActiveRowNow();                      // 立即 ensureVisible（frame 已布局时）
    bool handleKeyAction(std::uint32_t key);        // 方向键/Home/End/Enter/Space 处理（返回是否消费）

    // ── 事件面 + 受控键 + 同构重喂助手（通报不改 onChange/fireChange 语义）──
    static std::string nodeKeyOf(const TreeNodeData &n);           // key 缺省回退 title（onChange/getProp 同口径）
    void fireTreeExpand(const TreeNodeData &n);                    // 单节点展开通报（toggleExpand 翻转后直派）
    static bool sameShape(const std::vector<TreeNodeData> &a, const std::vector<TreeNodeData> &b);
    static void syncTreeData(TreeNodeData &dst, const TreeNodeData &src);    // 同构下同步静态字段（title/icon，布尔态不动）
    bool applyExpandedMap(const std::string &map);                 // 受控展开："a:1,b:0" 逐键覆盖（未列/失配键不动），返回是否有状态翻转
    static std::vector<std::string> splitCsv(const std::string &s);    // CSV 切分（PropBus "checked" 共用）

    TreeMenuProps tp_;                   // 树配置（含初始数据）
    std::vector<TreeNodeData> nodes_;    // 运行时树（复制自 tp_.nodes，行持有其指针）
    std::string lastParsedChecked_;      // 受控勾选 lastParsed 门（同值重喂不回灌运行时态）
    std::string lastParsedExpanded_;     // 受控展开 lastParsed 门
};
#endif // KWIK_ELEMENT_TREE_MENU_H
