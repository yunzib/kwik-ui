// 微信模拟示例（Android 小屏）——四 tab（微信/通讯录/发现/我）+ 会话页 +
// 输入发送 + 系统返回（侧滑/BACK → WindowBack → 根 onBack 返回上一级）。
// 尺寸口径：逻辑像素 dp（物理 ÷ density），宽度按 getWindowSize 自适应。
// 图标：内联 SVG（随 JS 字节码进包，零外部资产）。
import { Root, View, Text, Flex, ScrollView, LazyList, Input, Button, Image, State, getWindowSize, getSafeArea, setProp, refreshItems } from 'kwikui';

// ── 微信配色 ──
const C = {
    pageBg: "#EDEDED", card: "#FFFFFF", nav: "#EDEDED",
    line: "#D9D9D9", rowLine: "#E5E5E5",
    text: "#191919", sub: "#8A8A8A", sub2: "#B2B2B2",
    green: "#07C160", bubbleMe: "#95EC69", red: "#FA5151",
    bar: "#F7F7F7", tabIdle: "#7A7E83",
};

// 窗口宽（dp）——列表行 / 气泡内容宽以此为准
const winW = Math.max(320, getWindowSize().width);
// 安全区（dp）：状态栏/刘海/手势条由平台下发，桌面为 0；键盘遮挡由
// 框架布局视口自动扣除，这里只用安全区做顶部/底部让位
const safe = getSafeArea() || { top: 0, right: 0, bottom: 0, left: 0 };
const safeTop = Math.max(0, Number(safe.top) || 0);
const safeBottom = Math.max(0, Number(safe.bottom) || 0);

// ── 会话数据（demo 内存态；发送后 tick 触发整树重建）──
const chats = [
    { id: "file", name: "文件传输助手", color: "#4A90E2", time: "14:30", unread: 0,
      preview: "你有一份文件待查收", msgs: [
          { me: false, text: "你好，我是文件传输助手" },
          { me: true, text: "把手机上的文件传到这里，电脑端即可下载" },
      ] },
    { id: "dev", name: "Kwik 开发群", color: "#07C160", time: "13:12", unread: 12,
      preview: "王五：新版 UI 已发版，大家回归一下", msgs: [
          { me: false, text: "新版 UI 已发版，大家回归一下" },
          { me: false, text: "侧滑返回和小屏适配都接好了" },
          { me: true, text: "收到，我这边验证" },
      ] },
    { id: "zhang", name: "张三", color: "#FF9800", time: "12:05", unread: 0,
      preview: "晚上一起吃饭？", msgs: [
          { me: true, text: "在吗？" },
          { me: false, text: "在的，怎么了" },
          { me: false, text: "晚上一起吃饭？" },
      ] },
    { id: "li", name: "李四", color: "#9C27B0", time: "10:48", unread: 0,
      preview: "文档已更新", msgs: [
          { me: false, text: "Android 开发指南文档已更新" },
          { me: true, text: "好的，我看看" },
      ] },
    { id: "wang", name: "王五", color: "#607D8B", time: "昨天", unread: 3,
      preview: "[图片]", msgs: [
          { me: false, text: "发你一张截图" },
          { me: false, text: "[图片]" },
      ] },
    { id: "wx", name: "微信团队", color: "#07C160", time: "昨天", unread: 0,
      preview: "欢迎使用微信", msgs: [
          { me: false, text: "欢迎使用微信" },
          { me: false, text: "这里是模拟演示，非真实应用" },
      ] },
];
const contacts = chats.map((c) => ({ id: c.id, name: c.name, color: c.color }));

// ── 导航状态：tab 四选一；chatId 非空 = 会话页；sub 非空 = 发现占位页 ──
const nav = new State({ tab: "chats", chatId: "", sub: "", tick: 0 });
let draft = "";    // 输入框草稿（普通变量：打字不触发重建）

function chatById(id) {
    return chats.find((c) => c.id === id);
}
function openChat(id) {
    draft = "";
    nav.chatId = id;
    nav.sub = "";
}
function openSub(title) {
    nav.sub = title;
}
// 系统返回 / 导航栏返回共用：会话 → 列表，占位页 → 发现；列表层不消费
function goBack() {
    if (nav.chatId) { nav.chatId = ""; return true; }
    if (nav.sub) { nav.sub = ""; return true; }
    return false;
}
function send(chat) {
    const text = draft.trim();
    if (!text) return;
    chat.msgs.push({ me: true, text: text });
    chat.preview = text;
    chat.time = "刚刚";
    draft = "";
    setProp("chat-input", "value", "");    // 未受控即时清空（value 字面量已不变，reconcile 不回放）
    nav.tick = nav.tick + 1;    // 写 State 触发重建（消息已入数组）
}

// ── 图标（内联 SVG，COLOR 占位替换；viewBox 24×24）──
const svgOf = (body, color) =>
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">' + body.replaceAll("COLOR", color) + '</svg>';
const Icon = (body, color, size) => Image({ svg: svgOf(body, color), width: size, height: size });

const I = {
    chat: '<path d="M12 3C6.8 3 2.8 6.3 2.8 10.4c0 2.3 1.2 4.4 3.2 5.8l-.9 4 4.3-2.4c.8.2 1.7.3 2.6.3 5.2 0 9.2-3.3 9.2-7.4S17.2 3 12 3z" fill="COLOR"/>',
    book: '<rect x="4" y="3" width="16" height="18" rx="3" fill="none" stroke="COLOR" stroke-width="2"/><circle cx="12" cy="10" r="2.5" fill="COLOR"/><path d="M7.5 17c.6-2.2 2.3-3.3 4.5-3.3s3.9 1.1 4.5 3.3" stroke="COLOR" stroke-width="2" fill="none"/>',
    compass: '<circle cx="12" cy="12" r="9" fill="none" stroke="COLOR" stroke-width="2"/><path d="M15.8 8.2l-2.2 5.4-5.4 2.2 2.2-5.4z" fill="COLOR"/>',
    person: '<circle cx="12" cy="8" r="4" fill="COLOR"/><path d="M4.5 21c0-4.1 3.4-6.5 7.5-6.5s7.5 2.4 7.5 6.5z" fill="COLOR"/>',
    back: '<path d="M15 4L7.5 12 15 20" stroke="COLOR" stroke-width="2.2" fill="none" stroke-linecap="round" stroke-linejoin="round"/>',
    plus: '<path d="M12 5v14M5 12h14" stroke="COLOR" stroke-width="2" stroke-linecap="round"/>',
    more: '<circle cx="5" cy="12" r="1.7" fill="COLOR"/><circle cx="12" cy="12" r="1.7" fill="COLOR"/><circle cx="19" cy="12" r="1.7" fill="COLOR"/>',
    search: '<circle cx="10.5" cy="10.5" r="6.5" stroke="COLOR" stroke-width="2" fill="none"/><path d="M15.5 15.5L21 21" stroke="COLOR" stroke-width="2" stroke-linecap="round"/>',
    chevron: '<path d="M9 5l7 7-7 7" stroke="COLOR" stroke-width="2" fill="none" stroke-linecap="round" stroke-linejoin="round"/>',
    moments: '<circle cx="12" cy="12" r="9" fill="COLOR"/><path d="M7 14.5l3-3.2 2.4 2.3 3-3.5 2.6 2.6" stroke="#FFFFFF" stroke-width="1.8" fill="none" stroke-linecap="round" stroke-linejoin="round"/>',
    video: '<rect x="3" y="5" width="18" height="14" rx="4" fill="COLOR"/><path d="M10 9.2l5.4 2.8L10 14.8z" fill="#FFFFFF"/>',
    scan: '<path d="M4 9V6a2 2 0 0 1 2-2h3M15 4h3a2 2 0 0 1 2 2v3M20 15v3a2 2 0 0 1-2 2h-3M9 20H6a2 2 0 0 1-2-2v-3M4 12h16" stroke="COLOR" stroke-width="2" fill="none" stroke-linecap="round"/>',
    eye: '<path d="M2.5 12S6 6.5 12 6.5 21.5 12 21.5 12 18 17.5 12 17.5 2.5 12 2.5 12z" stroke="COLOR" stroke-width="2" fill="none"/><circle cx="12" cy="12" r="3" fill="COLOR"/>',
    wallet: '<rect x="3" y="5" width="18" height="14" rx="3" fill="COLOR"/><path d="M15 12h4" stroke="#FFFFFF" stroke-width="2" stroke-linecap="round"/>',
    star: '<path d="M12 3.5l2.6 5.3 5.9.9-4.3 4.1 1 5.8-5.2-2.7-5.2 2.7 1-5.8L3.5 9.7l5.9-.9z" fill="COLOR"/>',
    card: '<rect x="3" y="5" width="18" height="14" rx="3" fill="none" stroke="COLOR" stroke-width="2"/><path d="M3 10h18" stroke="COLOR" stroke-width="2"/>',
    smile: '<circle cx="12" cy="12" r="9" fill="none" stroke="COLOR" stroke-width="2"/><circle cx="9" cy="10" r="1.3" fill="COLOR"/><circle cx="15" cy="10" r="1.3" fill="COLOR"/><path d="M8 14.5c1 1.6 2.4 2.4 4 2.4s3-.8 4-2.4" stroke="COLOR" stroke-width="2" fill="none" stroke-linecap="round"/>',
    gear: '<circle cx="12" cy="12" r="3.2" fill="none" stroke="COLOR" stroke-width="2"/><path d="M12 2.8v3M12 18.2v3M2.8 12h3M18.2 12h3M5.4 5.4l2.1 2.1M16.5 16.5l2.1 2.1M18.6 5.4l-2.1 2.1M7.5 16.5l-2.1 2.1" stroke="COLOR" stroke-width="2" stroke-linecap="round"/>',
};

// ── 公共件 ──
const StatusSpace = () => View({ height: safeTop });    // 状态栏让位（沉浸覆盖区）

// 微信导航栏：状态栏 + 栏 48 + 分割线 1。back = 左返回箭头；
// action = 右侧按钮（JSX 元素或 undefined）
const NavBar = (title, opts) => {
    const o = opts || {};
    return View({ height: safeTop + 49, width: winW, background: C.nav }, [
        StatusSpace(),
        Flex({ direction: "row", height: 48, alignItems: "center" }, [
            Flex({ width: 88, height: 48, alignItems: "center", justifyContent: "center" }, [
                o.back
                    ? Flex({ width: 44, height: 44, alignItems: "center", justifyContent: "center",
                             onClick: goBack }, [Icon(I.back, C.text, 22)])
                    : View({ width: 0 }),
            ]),
            Text({ text: title, flexGrow: 1, fontSize: 17, color: C.text, textAlign: "center" }),
            Flex({ width: 88, height: 48, alignItems: "center", justifyContent: "end", padding: [0, 12, 0, 0] }, [
                o.action || View({ width: 0 }),
            ]),
        ]),
        View({ height: 1, background: C.line }),
    ]);
};

// 图标按钮（44×44 热区）
const IconBtn = (body, color, size, onClick) =>
    Flex({ width: 44, height: 44, alignItems: "center", justifyContent: "center", onClick: onClick },
         [Icon(body, color, size)]);

// 头像块（彩色圆角 + 首字；微信头像的演示替身）
const Avatar = (name, color, size, radius) => Flex({
    width: size, height: size, borderRadius: radius, background: color,
    alignItems: "center", justifyContent: "center",
}, [Text({ text: String(name).slice(0, 1), fontSize: Math.round(size * 0.42), color: "#FFFFFF", fontWeight: "medium" })]);

// ── 微信 tab：搜索条 + 会话列表 ──
const SearchStrip = () => View({ width: winW, background: C.nav, padding: [8, 12, 8, 12] }, [
    Flex({ width: winW - 24, height: 36, borderRadius: 8, background: C.card,
           alignItems: "center", justifyContent: "center" }, [
        Icon(I.search, C.sub2, 16),
        Text({ text: "搜索", fontSize: 14, color: C.sub2, margin: [0, 0, 0, 6] }),
    ]),
]);

const ChatRow = (chat) => Flex({
    direction: "row", height: 72, alignItems: "center", background: C.card, padding: [0, 16, 0, 16],
    onClick: () => openChat(chat.id),
}, [
    Avatar(chat.name, chat.color, 48, 10),
    Flex({ direction: "column", flexGrow: 1, margin: [0, 0, 0, 12] }, [
        Flex({ direction: "row", height: 24, alignItems: "center" }, [
            Text({ text: chat.name, fontSize: 17, color: C.text, flexGrow: 1 }),
            Text({ text: chat.time, fontSize: 12, color: C.sub2 }),
        ]),
        Flex({ direction: "row", height: 22, alignItems: "center" }, [
            Text({ text: chat.preview, fontSize: 14, color: C.sub, flexGrow: 1 }),
            chat.unread > 0
                ? Flex({ width: 18, height: 18, borderRadius: 9, background: C.red,
                         alignItems: "center", justifyContent: "center" },
                       [Text({ text: String(chat.unread), fontSize: 11, color: "#FFFFFF" })])
                : View({ width: 0 }),
        ]),
    ]),
]);

const ChatListPage = () => {
    const parts = [SearchStrip()];
    chats.forEach((c, i) => {
        parts.push(ChatRow(c));
        if (i < chats.length - 1) parts.push(View({ height: 1, background: C.rowLine, margin: [0, 0, 0, 76] }));
    });
    return ScrollView({ direction: "vertical", flexGrow: 1, background: C.card, showScrollbar: false }, [
        Flex({ direction: "column", width: winW }, parts),
    ]);
};

// ── 通讯录 tab ──
const ContactRow = (p) => Flex({
    direction: "row", height: 56, alignItems: "center", background: C.card, padding: [0, 16, 0, 16],
    onClick: () => openChat(p.id),
}, [
    Avatar(p.name, p.color, 40, 8),
    Text({ text: p.name, fontSize: 16, color: C.text, flexGrow: 1, margin: [0, 0, 0, 12] }),
    Icon(I.chevron, "#C8C8C8", 16),
]);

const ContactsPage = () => {
    const parts = [Flex({ width: winW, height: 30, background: C.pageBg, alignItems: "center",
                          padding: [0, 16, 0, 16] },
                        [Text({ text: "联系人", fontSize: 13, color: C.sub })])];
    contacts.forEach((p, i) => {
        parts.push(ContactRow(p));
        if (i < contacts.length - 1) parts.push(View({ height: 1, background: C.rowLine, margin: [0, 0, 0, 68] }));
    });
    return ScrollView({ direction: "vertical", flexGrow: 1, background: C.card, showScrollbar: false }, [
        Flex({ direction: "column", width: winW }, parts),
    ]);
};

// ── 发现 / 我：通用行 ──
const Cell = (iconBody, color, label, onClick) => Flex({
    direction: "row", height: 56, alignItems: "center", background: C.card, padding: [0, 16, 0, 16],
    onClick: onClick,
}, [
    Icon(iconBody, color, 24),
    Text({ text: label, fontSize: 16, color: C.text, flexGrow: 1, margin: [0, 0, 0, 12] }),
    Icon(I.chevron, "#C8C8C8", 16),
]);

const CellGroup = (cells) => {
    const parts = [];
    cells.forEach((c, i) => {
        parts.push(c);
        if (i < cells.length - 1) parts.push(View({ height: 1, background: C.rowLine, margin: [0, 0, 0, 56] }));
    });
    return Flex({ direction: "column", background: C.card }, parts);
};

const DiscoverPage = () => ScrollView({ direction: "vertical", flexGrow: 1, background: C.pageBg, showScrollbar: false }, [
    Flex({ direction: "column", width: winW }, [
        View({ height: 8 }),
        CellGroup([
            Cell(I.moments, "#4A90E2", "朋友圈", () => openSub("朋友圈")),
            Cell(I.video, "#F5A623", "视频号", () => openSub("视频号")),
        ]),
        View({ height: 8 }),
        CellGroup([
            Cell(I.scan, "#07C160", "扫一扫", () => openSub("扫一扫")),
            Cell(I.eye, "#9C27B0", "看一看", () => openSub("看一看")),
            Cell(I.search, "#00A6A6", "搜一搜", () => openSub("搜一搜")),
        ]),
    ]),
]);

const MePage = () => ScrollView({ direction: "vertical", flexGrow: 1, background: C.pageBg, showScrollbar: false }, [
    Flex({ direction: "column", width: winW }, [
        StatusSpace(),
        Flex({ direction: "row", width: winW, alignItems: "center", background: C.card, padding: [24, 20, 24, 20] }, [
            Avatar("Kwik", C.green, 64, 12),
            Flex({ direction: "column", flexGrow: 1, margin: [0, 0, 0, 16] }, [
                Text({ text: "Kwik", fontSize: 21, color: C.text, fontWeight: "bold" }),
                Text({ text: "微信号：kwik_demo", fontSize: 14, color: C.sub, margin: [6, 0, 0, 0] }),
            ]),
            Icon(I.chevron, "#C8C8C8", 18),
        ]),
        View({ height: 8 }),
        CellGroup([
            Cell(I.wallet, "#07C160", "服务", null),
            Cell(I.star, "#F5A623", "收藏", null),
            Cell(I.moments, "#4A90E2", "朋友圈", () => openSub("朋友圈")),
            Cell(I.card, "#FF6F61", "卡包", null),
            Cell(I.smile, "#FFB300", "表情", null),
            Cell(I.search, "#00A6A6", "滚动加载演示", () => openSub("滚动加载演示")),
        ]),
        View({ height: 8 }),
        CellGroup([Cell(I.gear, "#7A7E83", "设置", null)]),
    ]),
]);

// ── 底部 tab bar（4 tab，选中绿）──
const TABS = [
    { key: "chats", label: "微信", icon: I.chat },
    { key: "contacts", label: "通讯录", icon: I.book },
    { key: "discover", label: "发现", icon: I.compass },
    { key: "me", label: "我", icon: I.person },
];
const TabBtn = (t) => {
    const active = nav.tab === t.key && !nav.chatId && !nav.sub;
    const color = active ? C.green : C.tabIdle;
    return Flex({
        direction: "column", flexGrow: 1, height: 56, alignItems: "center", justifyContent: "center",
        onClick: () => { nav.tab = t.key; nav.chatId = ""; nav.sub = ""; },
    }, [
        Icon(t.icon, color, 26),
        Text({ text: t.label, fontSize: 11, color: color, margin: [2, 0, 0, 0] }),
    ]);
};
const TabBar = () => View({ width: winW, background: C.bar }, [
    View({ height: 1, background: C.line }),
    Flex({ direction: "row", height: 56 }, TABS.map((t) => TabBtn(t))),
    View({ height: safeBottom }),    // 底部手势区让位（安全区下发）
]);

const TAB_TITLE = { chats: "微信", contacts: "通讯录", discover: "发现" };

const MainTabs = () => Flex({ direction: "column", heightPct: 1.0, background: C.pageBg }, [
    nav.tab === "me"
        ? MePage()
        : Flex({ direction: "column", flexGrow: 1 }, [
            NavBar(TAB_TITLE[nav.tab], {
                action: nav.tab === "chats"
                    ? IconBtn(I.plus, C.text, 24, () => openSub("发起群聊"))
                    : undefined,
            }),
            nav.tab === "chats" ? ChatListPage()
                : nav.tab === "contacts" ? ContactsPage()
                : DiscoverPage(),
        ]),
    TabBar(),
]);

// ── 会话页：消息气泡 + 输入栏 ──
const Bubble = (m, chat) => {
    // 行宽撑满内容区：justifyContent "end" 需有剩余空间才生效（自己消息右对齐）
    const props = { direction: "row", width: winW - 24, alignItems: "center", gap: 8, margin: [10, 0, 10, 0] };
    if (m.me) props.justifyContent = "end";
    const wide = String(m.text).length > 16;
    const textW = m.me ? Math.max(140, winW - 24 - 24 - 16) : Math.max(120, winW - 24 - 36 - 8 - 24 - 16);
    // 自己消息不放占位 View：零尺寸 View 在无界高度容器里会撑出异常行高，
    // 靠 justifyContent "end" 右对齐即可
    const children = [];
    if (!m.me) children.push(Avatar(chat.name, chat.color, 36, 8));
    children.push(View({ background: m.me ? C.bubbleMe : C.card, borderRadius: 8, padding: [10, 12, 10, 12] }, [
        Text({
            text: m.text, fontSize: 15, color: C.text, wordWrap: true,
            ...(wide ? { width: textW } : {}),
        }),
    ]));
    return Flex(props, children);
};

const InputBar = (chat) => View({ background: C.bar }, [
    View({ height: 1, background: C.line }),
    Flex({ direction: "row", height: 52, alignItems: "center", padding: [8, 10, 8, 10] }, [
        Input({
            id: "chat-input",
            flexGrow: 1, height: 36, fontSize: 15, background: C.card, borderRadius: 6,
            padding: [8, 10, 8, 10], placeholder: "发送消息…", value: draft,
            onChange: (v) => { draft = String(v || ""); },
            onEnter: (e) => { if (e && typeof e.value === "string") draft = e.value; send(chat); },
        }),
        Button({
            text: "发送", width: 62, height: 36, fontSize: 14, background: C.green,
            color: "#FFFFFF", borderRadius: 6, margin: [0, 0, 0, 8],
            onClick: () => send(chat),
        }),
    ]),
    View({ height: safeBottom }),    // 底部手势区让位（安全区下发）
]);

const ChatPage = (chat) => Flex({ direction: "column", heightPct: 1.0, background: C.pageBg }, [
    NavBar(chat.name, { back: true, action: IconBtn(I.more, C.text, 24, null) }),
    ScrollView({ direction: "vertical", flexGrow: 1, padding: [0, 12, 0, 12], background: C.pageBg, showScrollbar: false }, [
        Flex({ direction: "column", width: winW - 24 }, chat.msgs.map((m) => Bubble(m, chat))),
    ]),
    InputBar(chat),
]);

// ── 发现占位页（演示二级页面返回）──
const SubPage = (title) => Flex({ direction: "column", heightPct: 1.0, background: C.pageBg }, [
    NavBar(title, { back: true }),
    Flex({ direction: "column", width: winW, flexGrow: 1, alignItems: "center", justifyContent: "center" }, [
        Text({ text: title, fontSize: 18, color: C.text }),
        Text({ text: "演示占位页——侧滑或点返回回到上一级", fontSize: 13, color: C.sub, margin: [8, 0, 0, 0] }),
    ]),
]);

// ── 滚动加载演示（LazyList 虚拟化 + onScroll/onReachEnd）──
// 触底追加 20 行（最多 100），数据数组原地 push → refreshItems 显式重开
// 行窗；onScroll 把偏移/可滚范围写到顶部读数（setProp 即时更新，不建树）。
const scrollRows = [];
for (let i = 0; i < 20; i++) scrollRows.push({ id: i, label: "第 " + (i + 1) + " 行" });
let scrollLoading = false;

const loadMoreRows = () => {
    if (scrollLoading || scrollRows.length >= 100) return;
    scrollLoading = true;
    const start = scrollRows.length;
    for (let i = 0; i < 20 && start + i < 100; i++) {
        scrollRows.push({ id: start + i, label: "第 " + (start + i + 1) + " 行" });
    }
    refreshItems("scroll-demo");
    scrollLoading = false;
};

const ScrollDemoPage = () => Flex({ direction: "column", heightPct: 1.0, background: C.pageBg }, [
    NavBar("滚动加载演示", { back: true }),
    Text({ id: "scroll-info", text: "y = 0 / 0　共 20 行", fontSize: 12, color: C.sub, padding: [8, 16, 8, 16] }),
    LazyList({
        id: "scroll-demo", width: winW, flexGrow: 1,
        itemHeight: 48, dividerHeight: 1, dividerColor: "#E5E5E5",
        items: scrollRows,
        itemBuilder: (item) => Flex({
            direction: "row", width: winW, height: 48, alignItems: "center",
            padding: [0, 16, 0, 16], background: C.card,
        }, [
            Text({ text: item.label, fontSize: 15, color: C.text, flexGrow: 1 }),
            Text({ text: "›", fontSize: 18, color: C.sub2 }),
        ]),
        onScroll: (e) => {
            setProp("scroll-info", "text",
                "y = " + Math.round(e.y) + " / " + Math.round(e.contentHeight - e.viewportHeight) +
                "　共 " + scrollRows.length + " 行");
        },
        onReachEnd: () => loadMoreRows(),
    }),
    View({ height: safeBottom }),
]);

// ── 根：分发根 LayerStack 直投 base 树根 → 本层 onBack 槽 ──
export default () => {
    const chat = nav.chatId ? chatById(nav.chatId) : null;
    const page = chat ? ChatPage(chat)
        : nav.sub === "滚动加载演示" ? ScrollDemoPage()
        : nav.sub ? SubPage(nav.sub)
        : MainTabs();
    return Root({ background: C.pageBg, onBack: goBack }, [page]);
};
