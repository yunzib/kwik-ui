#ifndef KWIK_ELEMENT_TEXT_SEARCH_H
#define KWIK_ELEMENT_TEXT_SEARCH_H
// ============================================================================
// 模块: kwik.element.text_search
// 文本查找/定位能力接口 — 让 bridge 的 findText/highlightAll/revealText 等
// 命令面向能力而非具体组件类型（RichText / TextEditor 实现，后续可扩展）。
// ============================================================================

#include "kwik/core/types.h"
#include "kwik/element/view.h"
#include "kwik/std_umbrella.h"

class TextSearchTarget {
public:
    virtual ~TextSearchTarget() = default;
    virtual std::size_t find(const std::string &needle, std::size_t from = 0) const = 0;
    virtual std::size_t findPrev(const std::string &needle, std::size_t before = std::string::npos) const = 0;
    virtual std::size_t highlightAll(const std::string &needle) = 0;
    virtual void setActiveMatch(std::size_t start, std::size_t len) = 0;
    virtual void clearHighlight() = 0;
    virtual Rect offsetRect(std::size_t byteOffset) const = 0;
    /** @brief 组件自身滚动到字节偏移可见（内部滚动组件覆写；成功返回 true，外层 ScrollView 由 bridge 兜底） */
    virtual bool revealByte(std::size_t byteOffset) { (void)byteOffset; return false; }
};

/** @brief 先序收集子树内带 id 的可查找文本组件（文档序；隐藏子树跳过） */
void collectTextSearchIds(View &root, std::vector<std::string> &out);
#endif // KWIK_ELEMENT_TEXT_SEARCH_H
