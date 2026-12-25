// ============================================================================
// scroll_events.js — onScroll / onReachEnd / refreshItems 桌面自检（冒烟可跑）
//
// 左右两栏：ScrollView（固定内容 2000px）与 LazyList（40 行 × 50px）。
// 120ms 后按脚本驱动 setProp("scrollY") 并断言回调次数/载荷/触底重武装，
// 失败走 console.error（冒烟按 error 计数判 FAIL），成功打印 all checks passed。
// ============================================================================
import { View, Flex, Text, Root, ScrollView, LazyList, setProp, refreshItems, setTimeout } from 'kwikui';

const fails = [];
const check = (cond, msg) => {
    if (!cond) {
        fails.push(msg);
        console.error("[scroll_events] FAIL: " + msg);
    }
};

let svScrolls = 0, svEnds = 0, svLast = null;
let llScrolls = 0, llEnds = 0, llLast = null;

const rows = [];
for (let i = 0; i < 40; i++) rows.push({ id: i, label: "行 " + i });

// 左侧 ScrollView 内容：40 行 × 50 = 2000（与自检断言 contentHeight=2000 对齐），
// 补齐行文字使滚动位移可见（原内容仅一块无字色块）。
const svRows = [];
for (let i = 0; i < 40; i++) {
    svRows.push(View({ width: 392, height: 50, background: "#e8f0ff" }, [
        Text({ position: "absolute", text: "ScrollView 行 " + i, x: 12, y: 16, fontSize: 14, color: "#1f2937" }),
    ]));
}

let started = false;
const runSelfTest = () => {
    if (started) return;
    started = true;
    setTimeout(() => {
        // ── ScrollView：内容 2000，视口 540 → 可滚 1460 ──
        setProp("sv", "scrollY", 300);
        check(svScrolls === 1, "ScrollView onScroll 首次通报");
        check(svLast !== null && Math.abs(svLast.y - 300) < 0.5, "ScrollView y=300");
        check(svLast !== null && svLast.contentHeight === 2000, "ScrollView contentHeight=2000");
        check(svLast !== null && svLast.viewportHeight === 540, "ScrollView viewportHeight=540");
        check(svEnds === 0, "未到末尾不报 onReachEnd");

        setProp("sv", "scrollY", 300);    // 同位置去重
        check(svScrolls === 1, "同位置不重复通报");

        setProp("sv", "scrollY", 99999);  // clamp 到末尾 → 触底一次
        check(svEnds === 1, "ScrollView 触底一次");
        check(svLast !== null &&
              Math.abs(svLast.y - (svLast.contentHeight - svLast.viewportHeight)) < 0.5,
              "ScrollView 触底偏移 clamp 到可滚末端");

        setProp("sv", "scrollY", 0);      // 离阈重新武装
        setProp("sv", "scrollY", 99999);
        check(svEnds === 2, "ScrollView 离阈后再次触底");

        // ── LazyList：40 行 × 50 + 分割线 → 触底一次 ──
        setProp("ll", "scrollY", 99999);
        check(llEnds === 1, "LazyList 触底一次");
        check(llLast !== null && Math.abs(llLast.y - (llLast.contentHeight - llLast.viewportHeight)) < 0.5,
              "LazyList 触底偏移 clamp 到可滚末端");

        // 原地增长 + 显式刷新：内容变长 → 重新武装，再滚到底再报一次
        for (let i = 40; i < 50; i++) rows.push({ id: i, label: "行 " + i });
        refreshItems("ll");
        setProp("ll", "scrollY", 99999);
        check(llEnds === 2, "refreshItems 后再次触底");
        check(llLast !== null && Math.abs(llLast.y - (llLast.contentHeight - llLast.viewportHeight)) < 0.5,
              "LazyList 增长后新末端 clamp");

        if (fails.length === 0) console.log("[scroll_events] all checks passed");
    }, 120);
};

export default () => {
    runSelfTest();
    return Root(
        View({ id: "root", width: 900, height: 620, background: "#f5f5f5", padding: 16 }, [
            Text({ position: "absolute", id: "hud", text: "onScroll / onReachEnd / refreshItems self-test",
                   x: 16, y: 12, fontSize: 15, fontWeight: "bold" }),
            ScrollView({
                position: "absolute",
                id: "sv", x: 16, y: 44, width: 400, height: 540, background: "#ffffff",
                direction: "vertical",
                onScroll: (e) => { svScrolls++; svLast = e; },
                onReachEnd: (e) => { svEnds++; },
            }, [Flex({ direction: "column", gap: 0, padding: 0, alignItems: "stretch" }, svRows)]),
            LazyList({
                position: "absolute",
                id: "ll", x: 440, y: 44, width: 400, height: 540, background: "#ffffff",
                itemHeight: 50, dividerHeight: 1, dividerColor: "#eeeeee",
                items: rows,
                itemBuilder: (item, index) => View({ height: 50 }, [
                    Text({ position: "absolute", text: item.label, x: 12, y: 16, fontSize: 14 }),
                ]),
                onScroll: (e) => { llScrolls++; llLast = e; },
                onReachEnd: (e) => { llEnds++; },
            }),
        ])
    );
};
