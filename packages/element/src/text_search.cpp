// ============================================================================
// text_search.cpp — 可查找文本组件枚举实现
// ============================================================================
module kwik.element.text_search;

import kwik.element.view;
import std;

void collectTextSearchIds(View &root, std::vector<std::string> &out) {
    if (dynamic_cast<TextSearchTarget *>(&root) && !root.props.id.empty()) out.push_back(root.props.id);
    for (auto &ch : root.children)
        if (ch && ch->props.visible) collectTextSearchIds(*ch, out);
}
