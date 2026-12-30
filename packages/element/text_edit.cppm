// ============================================================================
// 模块: kwik.element.text_edit
// 文本编辑内核 — 纯文本编辑状态 / 选区 / 撤销会话 / 布局查询契约
//
// 分层（依赖方向固定 ext → element → core）：
//   TextEditCore    纯文本内核：文本缓冲、选区/光标、编辑命令、UTF-8 边界
//                   （无扩展指针、无 marks/blocks/代码语义、无排版依赖）
//   TextEditSession 组合 core + 撤销/重做（变更记录 + 输入 run 合并）
//                   （后续阶段挂可选单 EditSidecar；无 sidecar 时零额外分配）
//   EditLayoutRef   视图提供的只读布局查询契约（行索引/行边界），
//                   供 Home/End/上下行移动共用同一布局来源
// ============================================================================
export module kwik.element.text_edit;

import std;

// ── UTF-8 工具（模型侧统一按 UTF-8 字节偏移；全部码点边界安全）─────────────
/** @brief UTF-8 文本码点数 */
export std::size_t utf8CharCount(std::string_view s);
/** @brief 前 maxChars 个码点占用的字节数（不拆多字节序列；超长返回 s.size()） */
export std::size_t utf8PrefixBytes(std::string_view s, std::size_t maxChars);
/** @brief 字节游标后退一个码点（pos 超出/中间态先夹紧；返回码点首字节） */
export std::size_t utf8PrevBoundary(std::string_view s, std::size_t pos);
/** @brief 字节游标前进一个码点（到文末返回 s.size()） */
export std::size_t utf8NextBoundary(std::string_view s, std::size_t pos);
/** @brief Unicode 码点 → UTF-8（非法/超范围返回空串） */
export std::string codepointToUtf8(std::uint32_t cp);
/** @brief 偏移钳制到 [0, size] 并对齐 UTF-8 码点边界（落在续字节上回退） */
export std::size_t clampUtf8Boundary(std::string_view s, std::size_t off);

// ── 编辑变更记录（模型 UTF-8 字节偏移）─────────────────────────────────────
/**
 * @brief 一次文本变更的差分记录
 *
 * 语义：在 offset 处删除 removed（旧文本片段）并插入 inserted（新文本片段）。
 * undo 逆变换 = 把 inserted 换回 removed；redo 正变换反之。
 * cursorBefore/cursorAfter 为编辑前/后选区折叠光标，撤销/重做时恢复。
 */
export struct EditDelta {
    std::size_t offset = 0;
    std::string removed;
    std::string inserted;
    std::size_t cursorBefore = 0;
    std::size_t cursorAfter = 0;

    bool textChanged() const { return !removed.empty() || !inserted.empty(); }
};

// ── 布局查询契约（视图实现；核心不拥有排版）──────────────────────────────
/**
 * @brief 只读布局查询接口 — 行级编辑命令与绘制/命中共享同一布局来源
 *
 * 行索引按可视行（含软换行/硬换行）顺序；行边界 clusterStart/clusterEnd
 * 与 TextLayoutLine 同语义（字节偏移）。实现可为适配器（视图持有）或 fake
 * （核心单测）。核心命令只经虚接口查询，不依赖 render 模块类型。
 */
export class EditLayoutRef {
public:
    virtual ~EditLayoutRef() = default;
    /** @brief 可视行数 */
    virtual int lineCount() const = 0;
    /** @brief 字节偏移所在可视行索引；无匹配返回 -1 */
    virtual int lineIndexForByte(std::size_t pos) const = 0;
    /** @brief 取第 line 行的 [clusterStart, clusterEnd) 与空行标记；越界返回 false */
    virtual bool lineBounds(int line, std::size_t &start, std::size_t &end, bool &isEmpty) const = 0;
};

// ── 纯文本编辑内核 ──────────────────────────────────────────────────────────
/**
 * @brief 纯文本编辑内核
 *
 * 持有文本缓冲（内部封装，不暴露可变 std::string&，为未来 rope/只读共享
 * 源留口）、选区锚点与光标（模型 UTF-8 字节偏移）、revision 版本号。
 * 只执行纯文本编辑命令；不记录撤销、不持有扩展/排版/样式状态。
 * 只读/密码等策略由组件在事件入口控制；外部权威写入走 setText/replaceAll。
 */
export class TextEditCore {
public:
    TextEditCore() = default;

    // ── 文本缓冲（内部封装；支持只读共享源，写时复制脱离）──
    const std::string &text() const { return shared_ ? *shared_ : text_; }
    std::size_t size() const { return text().size(); }
    bool empty() const { return text().empty(); }
    /** @brief 当前是否挂只读共享源（只读 CodeEditor 零拷贝共享大文本） */
    bool isShared() const { return shared_ != nullptr; }
    /** @brief 文本修订号（每次文本变更递增；缓存/显示投影失效依据） */
    std::uint64_t revision() const { return revision_; }

    // ── 选区 / 光标（模型 UTF-8 字节偏移）──
    std::size_t cursor() const { return cursor_; }
    std::size_t selectionStart() const { return selectionStart_; }
    bool hasSelection() const { return selectionStart_ != cursor_; }
    /** @brief 有序选区区间 [min, max) */
    std::pair<std::size_t, std::size_t> selectionRange() const;

    /** @brief 设置光标并折叠选区（偏移夹紧到长度/码点边界） */
    void setCursor(std::size_t pos);
    /** @brief 仅移动活动端（保留锚点，拖选扩展用；夹紧到长度/码点边界） */
    void setFocus(std::size_t pos);
    /** @brief 同时设置锚点与活动端（夹紧到长度/码点边界） */
    void setSelection(std::size_t anchor, std::size_t focus);
    void selectAll();
    /** @brief 折叠选区到当前光标（锚点 = 光标） */
    void collapseSelection();
    /** @brief 钳制光标/锚点到当前文本长度与码点边界（不折叠） */
    void clampSelection();

    // ── 权威文本写入（不走撤销；调用方管理历史）──
    /** @brief 替换全文：光标夹紧到新文本并折叠选区，revision++ */
    void setText(std::string value);
    /** @brief 挂只读共享源（不拷贝）；后续任何编辑命令自动脱离共享（写时复制） */
    void setSharedText(std::shared_ptr<const std::string> shared);
    /** @brief 替换全文并设置选区（IME 提交语义；选区夹紧到码点边界） */
    void replaceAll(std::string value, std::size_t selStart, std::size_t selEnd);

    // ── 编辑命令（只改文本与选区；delta 供会话记录撤销）──
    /** @brief 光标处插入（maxLength>0 按剩余码点额度截断，不拆 UTF-8）；折叠选区 */
    bool insertAtCursor(std::string_view utf8, int maxLength, EditDelta &delta);
    /** @brief 删除光标前一个码点（不跨选区；折叠选区） */
    bool deleteBeforeCursor(EditDelta &delta);
    /** @brief 删除光标后一个码点（不跨选区；折叠选区） */
    bool deleteAfterCursor(EditDelta &delta);
    /** @brief 删除 [offset, offset+length) 并把光标/选区折叠到 offset（剪切用） */
    bool eraseRange(std::size_t offset, std::size_t length, EditDelta &delta);
    /** @brief 一次替换 [offset, offset+removeLen) 为 insert（选区替换/富文本编辑原子差分段） */
    bool replaceRange(std::size_t offset, std::size_t removeLen, std::string_view insert, EditDelta &delta);
    /** @brief 应用一次替换（会话 undo/redo 用）：replace(offset, removeLen, insert) + 设光标折叠 */
    void applyReplace(std::size_t offset, std::size_t removeLen, std::string_view insert, std::size_t cursorAfter);

    // ── 光标移动（不涉及文本变更）──
    void moveLeft(bool extend);
    void moveRight(bool extend);
    /** @brief 行首/行尾（layout 为空回退 0 / size，对应单行/未布局语义） */
    void moveLineStart(const EditLayoutRef *layout, bool extend);
    void moveLineEnd(const EditLayoutRef *layout, bool extend);
    /** @brief 上下移动一行（delta<0 上 / >0 下）；行边界按 layout；无 layout 时退化端点 */
    void moveVertical(const EditLayoutRef *layout, int delta, bool extend);

private:
    /** @brief 可写文本缓冲：若挂共享源则先拷贝脱离（写时复制） */
    std::string &mutableText();

    std::string text_;
    std::shared_ptr<const std::string> shared_;    ///< 只读共享源（空 = 使用 text_）
    std::size_t cursor_ = 0;           ///< 活动端（光标）字节偏移
    std::size_t selectionStart_ = 0;   ///< 锚点字节偏移（== cursor_ 时无选区）
    std::uint64_t revision_ = 0;       ///< 文本修订号
};

// ── 文档 sidecar 契约（element 定义；ext/texteditor 的 RichSidecar 实现）─────────
/**
 * @brief sidecar 单次变更的撤销/重做单元（不透明多态对象）
 *
 * 由 EditSidecar::onTextEdited 返回；Session 把它与文本变更记录进同一个
 * UndoStep，undo/redo 时回调用它恢复 sidecar 状态，保证文本与 marks/blocks
 * 原子一致。无 sidecar 时不分配。
 */
export class SidecarUndo {
public:
    virtual ~SidecarUndo() = default;
    virtual void undo() = 0;
    virtual void redo() = 0;
};

/**
 * @brief 文档 sidecar 接口 — 随文本编辑同步 marks/blocks 等文档状态
 *
 * 约束：只能通过本接口回应核心编辑命令（不得绕过会话直接改文本）；
 * 编辑器与扩展实现该接口并挂到 TextEditSession（单可选、非拥有指针）。
 * 不感知富文本字段：接口只交换 EditDelta 与变更后文本，sidecar 内部
 * 自行维护领域数据；领域类型不进入 core/element 公共词汇。
 */
export class EditSidecar {
public:
    virtual ~EditSidecar() = default;

    /**
     * @brief 文本编辑已应用到 core 之后同步 sidecar
     * @param delta    本次文本变更（offset/removed/inserted）
     * @param textAfter 变更后的完整文本（sidecar 需要时可用于重建偏移/边界）
     * @return 撤销/重做单元（可为 nullptr）；由会话保存进同一 UndoStep
     */
    virtual std::unique_ptr<SidecarUndo> onTextEdited(const EditDelta &delta, std::string_view textAfter) = 0;

    /** @brief 外部权威重置文本（不走撤销、历史已清）时重新同步 sidecar */
    virtual void onTextReset(std::string_view text) { (void)text; }
};

// ── 编辑会话（内核 + 变更记录撤销 + 可选单 sidecar）──────────────────────────
/**
 * @brief 编辑会话 — 组合 TextEditCore 与撤销/重做历史
 *
 * 撤销改为变更记录（EditDelta）+ 连续输入 run 合并（500ms 窗口内合并为
 * 一个撤销单元），替代整串快照。敏感命令（插入/删除/替换）同时记录
 * cursorBefore/cursorAfter，undo/redo 恢复文本与光标并折叠选区。
 * 可选挂唯一一个 EditSidecar（非拥有，生命周期由组件管理）：文本变更与
 * sidecar 撤销单元进入同一 UndoStep 原子恢复；无 sidecar 时零额外堆分配
 * （仅一个空指针）。核心 TextEditCore 本身不感知 sidecar。
 */
export class TextEditSession {
public:
    TextEditSession() = default;

    TextEditCore &core() { return core_; }
    const TextEditCore &core() const { return core_; }

    const std::string &text() const { return core_.text(); }
    std::size_t cursor() const { return core_.cursor(); }
    std::size_t selectionStart() const { return core_.selectionStart(); }

    /** @brief 挂接/解除可选文档 sidecar（非拥有；应在开始编辑前设置） */
    void setSidecar(EditSidecar *sidecar) { sidecar_ = sidecar; }
    EditSidecar *sidecar() const { return sidecar_; }

    // ── 编辑命令（自动记录撤销；coalesceTyping 合并连续输入）──
    bool insertAtCursor(std::string_view utf8, int maxLength, bool coalesceTyping = false);
    bool deleteBeforeCursor(bool coalesceTyping = false);
    bool deleteAfterCursor(bool coalesceTyping = false);
    bool eraseRange(std::size_t offset, std::size_t length, bool coalesceTyping = false);
    /** @brief 一次替换 [offset, offset+removeLen) 为 insert（选区替换原子撤销单元） */
    bool replaceRange(std::size_t offset, std::size_t removeLen, std::string_view insert, bool coalesceTyping = false);
    /**
     * @brief 全文替换 + 设选区（IME 终态提交语义）
     * @param recordUndo false = 仅替换文本/选区，不记录撤销（如 IME 组合中间态文本未变）
     */
    bool replaceAll(std::string value, std::size_t selStart, std::size_t selEnd, bool coalesceTyping = false,
                    bool recordUndo = true);

    /**
     * @brief 记录一次不改变文本的 sidecar 变更（如富文本样式切换）
     *
     * 与文本编辑共用同一撤销栈；undo/redo 只回放 sidecar token（光标恢复
     * 到记录时位置）。token 为空时 no-op。
     */
    void recordSidecarChange(std::unique_ptr<SidecarUndo> sidecarUndo);

    // ── 外部权威写入（setValue 语义：光标置文末、清空历史）──
    void reset(std::string value);

    // ── 撤销 / 重做 ──
    bool undo();
    bool redo();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void clearHistory();

private:
    struct UndoStep {
        EditDelta delta;
        std::unique_ptr<SidecarUndo> sidecar;    ///< 无 sidecar 时为空（不分配）
        bool typing = false;                     ///< 是否连续输入单元（仅用于标记）
    };

    void record(const EditDelta &delta, bool coalesceTyping, std::unique_ptr<SidecarUndo> sidecarUndo);
    void mergeIntoTop(const EditDelta &delta, std::unique_ptr<SidecarUndo> sidecarUndo);

    TextEditCore core_;
    EditSidecar *sidecar_ = nullptr;
    std::vector<UndoStep> undo_;
    std::vector<UndoStep> redo_;
    long long lastTypeMs_ = 0;
    static constexpr std::size_t kMaxUndoSteps = 100;
};
