#ifndef KWIK_ELEMENT_TEXT_DISPLAY_H
#define KWIK_ELEMENT_TEXT_DISPLAY_H
// ============================================================================
// 模块: kwik.element.text_display
// 文本显示投影原语 — DisplayMap（模型字节 ↔ 显示字节）与 TextOverlay（paint-only）
//
// 边界：
//   DisplayMap 是模型 UTF-8 字节 ↔ 显示 UTF-8 字节的唯一投影入口；折叠/隐藏
//   （replacement 为空）、替换显示（replacement 非空）均通过它映射；无区间时
//   identity 零分配直通。模型侧始终是模型字节偏移，不因显示折叠而改写文档。
//   TextOverlay 只承载绘制期装饰数据（span/行填充），不进入模型、撤销、复制；
//   语法高亮/搜索/诊断/括号匹配等由扩展生成后交给绘制层。
// ============================================================================

#include "kwik/core/types.h"
#include "kwik/std_umbrella.h"

// ── DisplayMap ──────────────────────────────────────────────────────────────
/**
 * @brief 一段模型区间 → 显示替换
 *
 * 语义：模型区间 [start, end) 在显示层替换为 replacement 的字节内容。
 * replacement 为空 = concealed（折叠/隐藏，不产生显示字节）。
 * 区间按模型 UTF-8 字节偏移；零长度/反向/越界区间在规范化时丢弃或裁剪。
 */
struct DisplaySpan {
    std::size_t start = 0;
    std::size_t end = 0;
    std::string replacement;
};

/**
 * @brief 模型文本 ↔ 显示文本投影映射
 *
 * identity 快路径（spans 为空）所有操作 O(1) 零分配。区间经 setSpans
 * 规范化（排序、裁剪重叠、丢弃空区间）；查询时按当前 model 长度再裁剪。
 */
class DisplayMap {
public:
    DisplayMap() = default;

    bool isIdentity() const { return spans_.empty(); }
    std::size_t spanCount() const { return spans_.size(); }
    const std::vector<DisplaySpan> &spans() const { return spans_; }

    /** @brief 设置变换区间（排序；重叠部分截断到已占末尾；空/反向区间丢弃） */
    void setSpans(std::vector<DisplaySpan> spans);
    void clear() { spans_.clear(); }

    /** @brief 显示字节总长（identity = model.size()；越界区间按 model 长度裁剪） */
    std::size_t displaySize(std::string_view model) const;

    /** @brief 模型字节偏移 → 显示字节偏移（隐藏/替换内部夹紧到区间起点显示位） */
    std::size_t modelToDisplay(std::string_view model, std::size_t modelOff) const;

    /** @brief 显示字节偏移 → 模型字节偏移（替换内部 → 区间起点；替换末尾 → 区间末尾） */
    std::size_t displayToModel(std::string_view model, std::size_t displayOff) const;

    /**
     * @brief 右偏显示偏移 → 模型字节偏移（隐藏折叠边界落到隐藏区间末尾）
     *
     * 与 displayToModel 仅在 concealed 折叠边界（displayOff == 隐藏区间显示位）
     * 有差别：右偏跳过隐藏区间（含相邻隐藏链），供折叠后可见行起始/模型行号
     * 定位使用；其余位置同 displayToModel。
     */
    std::size_t displayToModelRight(std::string_view model, std::size_t displayOff) const;

    /** @brief 构造显示串（identity 直接 assign；输出串复用调用方存储） */
    void buildDisplay(std::string_view model, std::string &out) const;

private:
    std::vector<DisplaySpan> spans_;
};

// ── TextOverlay（paint-only 装饰）───────────────────────────────────────────
/**
 * @brief 绘制期 span 装饰：文字前景/背景/下划线（不进入模型/撤销/复制）
 */
struct TextOverlaySpan {
    std::size_t start = 0;          ///< 模型 UTF-8 字节区间 [start, end)
    std::size_t end = 0;
    Color foreground{0, 0, 0, 0};   ///< 透明 = 不覆盖文字色
    Color background{0, 0, 0, 0};   ///< 透明 = 无背景
    bool underline = false;
    std::uint8_t priority = 0;      ///< 数值大者后绘制（覆盖）
};

/**
 * @brief 绘制期行背景填充（如活动行/搜索行；模型字节区间）
 */
struct TextOverlayLineFill {
    std::size_t start = 0;          ///< 模型 UTF-8 字节区间（整行起止字节）
    std::size_t end = 0;
    Color background{0, 0, 0, 0};
    std::uint8_t priority = 0;
};

/**
 * @brief 渲染期装饰集合（paint-only）：由扩展按可见区域/版本生成并缓存，
 *        不参与文本模型、撤销历史或复制粘贴。
 */
struct TextOverlay {
    std::vector<TextOverlaySpan> spans;
    std::vector<TextOverlayLineFill> lineFills;

    bool empty() const { return spans.empty() && lineFills.empty(); }
    void clear() {
        spans.clear();
        lineFills.clear();
    }
};
#endif // KWIK_ELEMENT_TEXT_DISPLAY_H
