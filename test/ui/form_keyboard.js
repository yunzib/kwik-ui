// ============================================================================
// form_keyboard.js — 纯键盘表单（57+94 最小切片演示）
//
// 验证点：
//   · Tab / Shift+Tab 在 Input/Checkbox/RadioButton/Switch/Slider/Tabs/Button
//     之间循环走焦，焦点位置有统一高亮环（#4285F4）
//   · Enter / Space：按钮点击、勾选/开关翻转、单选选中
//   · Slider ←→ 调值、Tabs ←→ 切页（聚焦后方向键才可达）
//   · 全程可不用鼠标完成一次"登录"
// ============================================================================
import {
    Root, View, Text, Flex, Input, Button, Checkbox, RadioButton, Switch, Slider, Tabs,
    State, focus, setTimeout,
} from 'kwikui';

// 表单草稿（普通变量：输入不触发重建；提交时读）
const form = { username: "", password: "", remember: false, autoLogin: true, volume: 40, theme: 0, tab: 0 };
const status = new State({ msg: "Tab 走焦 · Shift+Tab 反向 · Enter/Space 激活 · ←→ 调值/切页" });

const Row = (label, control) => Flex(
    { direction: "row", width: 640, alignItems: "center", margin: [0, 0, 0, 14] },
    [
        Text({ text: label, width: 110, fontSize: 14, color: "#333333" }),
        control,
    ]
);

export default () => {
    // 首次构建后把焦点落到第一个输入框（键盘流起点；也便于冒烟截图验证焦点环）
    if (!globalThis.__formFocusSeeded) {
        globalThis.__formFocusSeeded = true;
        setTimeout(() => focus("username"), 60);
    }
    return Root(
        Flex({ direction: "column", width: 760, height: 640, background: "#f5f5f5", padding: 40 }, [
            Text({ text: "键盘表单（无需鼠标）", fontSize: 20, fontWeight: "bold", color: "#191919" }),
            Text({ text: status.msg, fontSize: 13, color: "#666666", margin: [6, 0, 0, 20] }),

            Row("用户名", Input({
                id: "username", width: 320, height: 34, value: form.username, placeholder: "用户名",
                onChange: (v) => { form.username = String(v || ""); },
            })),
            Row("密码", Input({
                id: "password", width: 320, height: 34, type: "password", placeholder: "密码",
                onChange: (v) => { form.password = String(v || ""); },
            })),
            Row("记住我", Checkbox({
                id: "remember", text: "记住登录状态", checked: form.remember,
                onChange: (e) => { form.remember = e.checked; status.msg = "记住我 = " + e.checked; },
            })),
            Row("自动登录", Switch({
                id: "auto", checked: form.autoLogin,
                onChange: (e) => { form.autoLogin = e.checked; },
            })),
            Row("音量", Slider({
                id: "volume", width: 320, height: 30, value: form.volume, min: 0, max: 100, step: 5,
                onChange: (e) => { form.volume = e.value; status.msg = "音量 = " + e.value; },
            })),
            Row("主题", Flex({ direction: "row", gap: 16 }, [
                RadioButton({
                    id: "theme-light", text: "浅色", group: "theme", checked: form.theme === 0,
                    onChange: () => { form.theme = 0; status.msg = "主题 = 浅色"; },
                }),
                RadioButton({
                    id: "theme-dark", text: "深色", group: "theme", checked: form.theme === 1,
                    onChange: () => { form.theme = 1; status.msg = "主题 = 深色"; },
                }),
            ])),
            Row("页签", Tabs({
                id: "tabs", width: 320, height: 40, items: ["基本", "高级", "关于"], selectedIndex: form.tab,
                onChange: (e) => { form.tab = e.index; status.msg = "页签 = " + e.value; },
            })),

            Flex({ direction: "row", gap: 12, margin: [16, 0, 0, 0] }, [
                Button({
                    id: "login", text: "登录", width: 120, height: 40,
                    onClick: () => {
                        status.msg = "登录：user=" + form.username + " / remember=" + form.remember +
                            " / auto=" + form.autoLogin + " / theme=" + form.theme;
                    },
                }),
                Button({
                    id: "cancel", text: "取消", width: 120, height: 40, background: "#9e9e9e",
                    onClick: () => { status.msg = "已取消"; },
                }),
            ]),
        ])
    );
};
