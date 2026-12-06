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

    // ── 行控件（同 TU TreeRowView）调用的公共接口 ──
    /// @brief 展开/折叠节点（叶节点忽略；翻转后通报 onTreeExpand）
    void toggleExpand(TreeNodeData *n);
    /// @brief 勾选/取消节点（含子孙级联 + 祖先半选态推导）
    void toggleCheck(TreeNodeData *n, bool val);
    /// @brief 单行点击通报（行区命中；勾选框热区不发——勾选走 onChange 通报族）
    void fireRowTap(const TreeNodeData &n);

protected:
    /// @brief 悬停行集中仲裁（HoverMove 冒泡至此；悬停行变化 → ③态整区重绘，清缓存灰底残留）
    bool onEvent(const DispatchEvent &event) override;

private:
    View *hoveredRow_ = nullptr;    // 当前悬停行（③态触发用）

    void rebuildRows();                                            // DFS 扁平化可见节点 → 重建行子节点
    void fireChange();                                             // 收集勾选 key 触发 onChange
    bool applyCheckedSet(const std::vector<std::string> &want);    // 覆盖勾选集合（含级联推导）
    static void setCheckedRecursive(TreeNodeData &n, bool val);    // 子树级联设置
    static bool recomputeCascade(TreeNodeData &n);                 // 自底向上重算半选态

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
