package com.kwik;

import android.app.NativeActivity;
import android.content.Context;
import android.os.Build;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewTreeObserver;
import android.view.Window;

/**
 * NativeActivity 子类：窗口 surface 交还框架绘制，另挂全屏 SurfaceView
 * 作为 native 渲染目标（与 QtActivity + QtSurface 同构）。
 *
 * 背景：NativeActivity.onCreate 调 Window.takeSurface(this)，此后窗口
 * 内容完全由 native 绘制，框架不再画 decor。窗口 surface 被系统回收的
 * 瞬间窗口无内容可呈现——任务切换/重启过渡动画期间会漏出桌面，表现为
 * 闪一下。这里在 onCreate 内（此时窗口尚未 attach）把 surface 置回
 * null，窗口恢复由框架绘制主题背景（KwikTheme windowBackground），
 * surface 缺失期间兜底的是应用同色底而不是桌面。
 *
 * 渲染：全屏 SurfaceView 的 Surface 经 JNI 交给 native
 * （ANativeWindow_fromSurface）建 VkSurface；输入法/输入队列/生命周期
 * 仍走 NativeActivity，native 侧无需换壳。
 *
 * 首帧：surface 重建后先挡两帧窗口绘制（GateSurfaceView），让系统开窗
 * 转场等到 Vulkan 首帧入队再开始——否则快速重开时会先闪一段空窗。
 *
 * 时序：ViewRootImpl.setView 在 onResume 之后的 handleResumeActivity 里
 * 读取 takeSurface 结果，因此 onCreate 内取回一定早于窗口 attach；
 * native 线程里 runOnUiThread 投递则晚于 attach（同一条消息排队），
 * 所以必须在 Java 壳里做。
 */
public final class KwikActivity extends NativeActivity {
    private static native void nativeSurfaceChanged(Surface surface);
    private static native void nativeSurfaceDestroyed();

    private GateSurfaceView surfaceView;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Window window = getWindow();
        // 必须紧跟在 super.onCreate 之后：NativeActivity 已 takeSurface，
        // 而窗口 attach 还没发生
        window.takeSurface(null);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            // 内容铺满整窗：框架只在内容区内画背景，默认 fit 会在系统栏处
            // 给 SurfaceView 让位，native 视口比改前（takeSurface 整窗）小
            window.setDecorFitsSystemWindows(false);
        }
        // MIUI/HyperOS 上仅靠 setDecorFitsSystemWindows 仍会 inset，补旧版
        // layout 标志（ViewRootImpl 见到即把 contentInsets 归零）
        View decor = window.getDecorView();
        decor.setSystemUiVisibility(decor.getSystemUiVisibility()
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        // surface 放在窗口之上：默认 z 序在窗口之下时，窗口会在 SurfaceView
        // 区域打洞；surface 已创建但 Vulkan 还没出首帧的那几帧，洞里漏出
        // 桌面（转场中重建 surface 时就是一闪）。置顶后窗口保持不透明，
        // 首帧前露出的是 windowBackground（与应用底色同色）
        surfaceView = new GateSurfaceView(this);
        surfaceView.setZOrderOnTop(true);
        surfaceView.getHolder().addCallback(surfaceCallback);
        setContentView(surfaceView);
    }

    private final SurfaceHolder.Callback surfaceCallback = new SurfaceHolder.Callback() {
        @Override
        public void surfaceCreated(SurfaceHolder holder) {
            // 每次新建 surface 都挡两帧首绘：系统按 Activity/窗口重绘同步转场，
            // 重绘晚两帧，Vulkan 首帧就能赶在转场第一帧之前入队（窗口未重建、
            // 只重建 SurfaceView 的快开场景走这条）
            surfaceView.holdFirstFrames(2);
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            Surface surface = holder.getSurface();
            if (surface == null || !surface.isValid()) return;
            nativeSurfaceChanged(surface);
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            nativeSurfaceDestroyed();
        }
    };

    /**
     * 首帧门槛 SurfaceView
     *
     * 窗口（重新）attach 后先跳过两次绘制再出首绘：系统按 Activity 首绘
     * 同步开窗转场（BLASTSyncEngine 等 finishDrawing 才走 onTransitionReady），
     * 首绘推迟两帧后，转场第一帧就能带上 Vulkan 首帧，不会先播"只有窗口
     * 背景"的空窗再弹内容（快速重开时看到的"关掉又弹出"）。
     *
     * 监听在 super.onAttachedToWindow() 之后注册：SurfaceView 自己的 preDraw
     * 监听（创建/更新 surface）先跑，门槛后跑，才能看到本帧新建的 surface。
     */
    private static final class GateSurfaceView extends SurfaceView {
        private int gateFrames;
        private ViewTreeObserver gatedObserver;

        GateSurfaceView(Context context) { super(context); }

        /// 挡下接下来 frames 次绘制（surface 重建后等 native 首帧入队）
        void holdFirstFrames(int frames) { gateFrames = Math.max(gateFrames, frames); }

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            // 每次 attach 都挂到新的 ViewTreeObserver（stop/start 会重建窗口）；
            // 同一 observer 不重复挂，防门槛被叠加消耗
            ViewTreeObserver observer = getViewTreeObserver();
            if (observer != gatedObserver) {
                gatedObserver = observer;
                observer.addOnPreDrawListener(() -> {
                    if (gateFrames > 0) {
                        gateFrames--;
                        return false;    // 跳过本帧：Activity 暂不 reportDraw，转场等待
                    }
                    return true;
                });
            }
            gateFrames = Math.max(gateFrames, 2);
        }
    }
}
