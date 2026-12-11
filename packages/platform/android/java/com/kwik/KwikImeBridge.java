package com.kwik;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Insets;
import android.graphics.Rect;
import android.os.Build;
import android.text.InputFilter;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.window.OnBackInvokedDispatcher;
import android.widget.EditText;
import android.widget.FrameLayout;

/**
 * Android 系统 IME 桥（KwikActivity 窗口内侧放的透明编辑视图）。
 *
 * 职责边界：
 *   - Java：持有透明 EditText，接收 InputConnection/组合/候选/上屏，
 *     TextWatcher/选区/EditorAction 只回送最终文本与选区；
 *   - native：PlatformWindowAndroid JNI 桥，把回调排队到框架线程，
 *     统一派发 EventTarget::applyImeText / getSafeArea insets。
 *
 * 本类随 APK 的 classes.dex 打包（hasCode=true）；缺少它时 native 侧
 * fail-soft（系统 IME 不可用，布局/渲染正常）。
 */
public final class KwikImeBridge extends EditText {
    private static KwikImeBridge instance;
    private static Activity insetsActivity;
    private static boolean insetsInstalled;
    private static int lastKeyboard = -1;
    private static boolean suppress;
    private static String lastText = "";
    private static int lastStart = -1;
    private static int lastEnd = -1;

    private static native void nativeImeText(String text, int start, int end, boolean changed);
    private static native void nativeInsets(float top, float right, float bottom, float left, float keyboard);
    private static native void nativeEnter();
    private static native void nativeImeVisible(boolean visible);
    private static native void nativeBack();

    private KwikImeBridge(Context context) {
        super(context);
        setBackgroundColor(0x00000000);
        setTextColor(0x00000000);
        setHighlightColor(0x00000000);
        setCursorVisible(false);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setAlpha(0.01f);
        setOnEditorActionListener((view, actionId, event) -> {
            if (!suppress && actionId != EditorInfo.IME_ACTION_NONE
                    && actionId != EditorInfo.IME_ACTION_UNSPECIFIED) {
                nativeEnter();
                return true;
            }
            return false;
        });
    }

    /** @brief 安装 insets 监听（首帧安全区；无焦点也可先调用） */
    public static void install(final Activity activity) {
        if (activity == null) return;
        activity.runOnUiThread(() -> installInline(activity));
    }

    /**
     * @brief 显示/更新键盘
     * @param text       框架当前最终文本
     * @param selStart   UTF-16 选区锚点
     * @param selEnd     UTF-16 选区活动端
     * @param inputType  Android InputType 位
     * @param imeOptions Android EditorInfo imeOptions 位
     * @param maxLength  最大码点（0=不限）
     */
    public static void show(final Activity activity, final String text, final int selStart, final int selEnd,
                            final int inputType, final int imeOptions, final int maxLength) {
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            try {
                KwikImeBridge edit = ensure(activity);
                if (edit == null) return;
                suppress = true;
                try {
                    boolean multiline = (inputType & InputType.TYPE_TEXT_FLAG_MULTI_LINE) != 0;
                    edit.setSingleLine(!multiline);
                    edit.setInputType(inputType == 0 ? InputType.TYPE_CLASS_TEXT : inputType);
                    edit.setImeOptions(imeOptions);
                    if (maxLength > 0) {
                        edit.setFilters(new InputFilter[]{new InputFilter.LengthFilter(maxLength)});
                    } else if (edit.getFilters().length != 0) {
                        edit.setFilters(new InputFilter[0]);
                    }
                    String current = edit.getText().toString();
                    int s = clamp(selStart, text.length());
                    int e = clamp(selEnd, text.length());
                    if (!current.equals(text)) {
                        edit.setText(text);
                        s = clamp(selStart, text.length());
                        e = clamp(selEnd, text.length());
                    }
                    if (edit.getSelectionStart() != s || edit.getSelectionEnd() != e) {
                        edit.setSelection(s, e);
                    }
                    lastText = text;
                    lastStart = s;
                    lastEnd = e;
                } finally {
                    suppress = false;
                }
                edit.requestFocus();
                InputMethodManager imm =
                        (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm != null) imm.showSoftInput(edit, InputMethodManager.SHOW_IMPLICIT);
            } catch (Throwable ignored) {
                // Activity 已销毁/输入法不可用：native 侧保持 fail-soft
            }
        });
    }

    public static void hide(final Activity activity) {
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            if (instance == null) return;
            InputMethodManager imm =
                    (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.hideSoftInputFromWindow(instance.getWindowToken(), 0);
            instance.clearFocus();
        });
    }

    /**
     * @brief 根返回：任务级回退到后台（与底部上滑同一任务过渡）
     *
     * 用 moveTaskToBack 而不是启动 HOME Intent：任务级回退的过渡主体就是
     * 本任务，用户退场动画期间快速点图标时，启动器可以把退场反向成开场
     * （底部上滑同一路径，不闪）；HOME Intent 走的是 launcher 前台化的
     * 过渡，退场必须走完，点图标只能排在过渡之后，表现为应用关掉再重开。
     * Activity 只 stop 不 finish：surface 销毁 → 运行时挂起，点图标热恢复。
     */
    public static void moveToBack(final Activity activity) {
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            try {
                if (!activity.moveTaskToBack(true)) {
                    // 不在任务栈根（理论上不会）：退化为启动 HOME
                    Intent intent = new Intent(Intent.ACTION_MAIN);
                    intent.addCategory(Intent.CATEGORY_HOME);
                    intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    activity.startActivity(intent);
                }
            } catch (Throwable ignored) {
                // 无 HOME 应用等异常：保持前台，native 侧 fail-soft
            }
        });
    }

    @Override
    protected void onTextChanged(CharSequence text, int start, int before, int count) {
        super.onTextChanged(text, start, before, count);
        if (!suppress) notifyText(true);
    }

    @Override
    protected void onSelectionChanged(int selStart, int selEnd) {
        super.onSelectionChanged(selStart, selEnd);
        if (!suppress) notifyText(false);
    }

    private void notifyText(boolean changed) {
        String text = getText().toString();
        int s = clamp(getSelectionStart(), text.length());
        int e = clamp(getSelectionEnd(), text.length());
        if (!changed && text.equals(lastText) && s == lastStart && e == lastEnd) return;
        lastText = text;
        lastStart = s;
        lastEnd = e;
        nativeImeText(text, s, e, changed);
    }

    private static KwikImeBridge ensure(Activity activity) {
        if (instance == null || instance.getContext() != activity) {
            instance = new KwikImeBridge(activity);
            insetsInstalled = false;
        }
        ViewGroup content = activity.findViewById(android.R.id.content);
        if (content == null) return null;
        if (instance.getParent() != content) {
            if (instance.getParent() instanceof ViewGroup) {
                ((ViewGroup) instance.getParent()).removeView(instance);
            }
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(1, 1);
            lp.gravity = Gravity.BOTTOM | Gravity.START;
            content.addView(instance, lp);
        }
        installInline(activity);
        return instance;
    }

    private static void installInline(final Activity activity) {
        if (insetsInstalled && insetsActivity == activity) return;
        insetsActivity = activity;
        insetsInstalled = true;
        lastKeyboard = -1;
        // Android 13+：返回手势走 OnBackInvokedCallback，不再注入 BACK 键。
        // 回调只通知 native 派发 WindowBack（JS 子页面仍可消费）；根页未
        // 消费时 native 再调 moveToBack —— 系统认定返回已被 app 处理，
        // 不会 finish/重建 Activity（与底部上滑 HOME 同一条生命周期）。
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                activity.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                        OnBackInvokedDispatcher.PRIORITY_DEFAULT, KwikImeBridge::nativeBack);
            } catch (Throwable ignored) {
                // 定制 ROM 不支持：回落到 native BACK 键路径
            }
        }
        final View decor = activity.getWindow().getDecorView();
        decor.setOnApplyWindowInsetsListener((view, insets) -> {
            reportInsets(view, insets);
            return insets;
        });
        decor.getViewTreeObserver().addOnGlobalLayoutListener(() -> reportInsets(decor, decor.getRootWindowInsets()));
        decor.requestApplyInsets();
        reportInsets(decor, decor.getRootWindowInsets());
    }

    private static void reportInsets(View decor, WindowInsets insets) {
        if (decor == null) return;
        int top = 0, right = 0, bottom = 0, left = 0, keyboardPx = 0;
        if (insets != null) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                // API 30+：systemBars/cutout 给安全区，ime 单独给键盘高度。
                // 窗口用 adjustNothing（surface 不随键盘缩放），键盘遮挡量
                // 由框架从布局视口扣除。
                Insets bars = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                Insets ime = insets.getInsets(WindowInsets.Type.ime());
                top = bars.top;
                right = bars.right;
                bottom = bars.bottom;
                left = bars.left;
                keyboardPx = ime.bottom;
            } else {
                top = insets.getSystemWindowInsetTop();
                right = insets.getSystemWindowInsetRight();
                left = insets.getSystemWindowInsetLeft();
                // API 26–29 无 Type.ime()：窗口不随键盘缩放，decor 底边与
                // 可见帧底边之差即 IME 覆盖高度（两者都用屏幕坐标）
                Rect visible = new Rect();
                View root = decor.getRootView();
                root.getWindowVisibleDisplayFrame(visible);
                int[] loc = new int[2];
                root.getLocationOnScreen(loc);
                keyboardPx = Math.max(0, loc[1] + root.getHeight() - visible.bottom);
                bottom = Math.max(0, insets.getSystemWindowInsetBottom() - keyboardPx);
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                    bottom = Math.max(bottom, insets.getStableInsetBottom());
                    android.view.DisplayCutout cutout = insets.getDisplayCutout();
                    if (cutout != null) {
                        top = Math.max(top, cutout.getSafeInsetTop());
                        left = Math.max(left, cutout.getSafeInsetLeft());
                        right = Math.max(right, cutout.getSafeInsetRight());
                    }
                }
            }
        }
        float density = decor.getResources().getDisplayMetrics().density;
        if (density <= 0) density = 1.0f;
        if (keyboardPx != lastKeyboard) {
            lastKeyboard = keyboardPx;
            nativeImeVisible(keyboardPx > 0);
        }
        nativeInsets(top / density, right / density, bottom / density, left / density,
                keyboardPx / density);
    }

    private static int clamp(int value, int max) {
        return Math.max(0, Math.min(value, max));
    }
}
