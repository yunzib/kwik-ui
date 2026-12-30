import { Root, View, Text, RichText } from 'kwikui';

// ─── 基础富文本 content ───
function BasicRichText() {
    return View({ padding: 16 }, [
        Text({ text: "Basic Rich Text (multi-run)", fontSize: 18, fontWeight: "bold", margin: [0, 0, 0, 8] }),
        RichText({
            content: [
                { text: "Hello ", fontSize: 16, fontWeight: "normal" },
                { text: "Bold World", fontSize: 20, fontWeight: "bold", textColor: "#FF0000" },
                { text: "\n" },
                { text: "这是 ", fontSize: 16 },
                { text: "下划线", fontSize: 16, underline: true },
                { text: " 和 ", fontSize: 16 },
                { text: "删除线", fontSize: 16, strikethrough: true },
            ],
            width: 400, height: 120, borderRadius: 6,
            background: "#FFFFFF",
            borderColor: "#E0E0E0", borderWidth: 1,
        }),
    ]);
}

// ─── 只读展示 ───
function ReadOnlyRichText() {
    return View({ padding: 16 }, [
        Text({ text: "Read-only display", fontSize: 18, fontWeight: "bold", margin: [0, 0, 0, 8] }),
        RichText({
            content: [
                { text: "这是一段只读文本", fontSize: 16, textColor: "#666666" },
                { text: "不可编辑", fontSize: 16, fontWeight: "bold", textColor: "#999999" },
            ],
            width: 400, height: 50, borderRadius: 6,
            background: "#F5F5F5",
            borderColor: "#E0E0E0", borderWidth: 1,
        }),
    ]);
}

// ─── 可选中 / 链接 / 混合字号 ───
function SelectHint() {
    return View({ padding: 16 }, [
        Text({ text: "Selectable & link", fontSize: 18, fontWeight: "bold", margin: [0, 0, 0, 8] }),
        RichText({
            content: [
                { text: "这段文字可拖选、双击选词、Ctrl+C 复制；", fontSize: 15 },
                { text: "链接示例", fontSize: 15, link: "https://github.com/metarealm/kwik-ui" },
            ],
            selectable: true, width: 400, height: 50,
            selectionColor: "#BFDBFE",
        }),
    ]);
}

export default () => Root(View({ id: "root", width: 800, height: 600, background: "#FAFAFA", gap: 8 }, [
    BasicRichText(),
    View({ height: 1, background: "#E0E0E0" }),
    ReadOnlyRichText(),
    View({ height: 1, background: "#E0E0E0" }),
    SelectHint(),
]));
