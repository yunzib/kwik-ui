// 鸿蒙薄壳页面：XComponent(surface) 挂载原生渲染，其余全部逻辑在
// native（libentry.so）与 JS 字节码里。页面做四件事：
//   1. 把屏幕密度（dpi）传给框架（vp = 物理 px ÷ dpi/160）
//   2. 把安全区与键盘高度（vp）经 entry.setInsets 下传，键盘遮挡由原生
//      布局收缩视口处理——页面不缩、surface 不重建
//   3. 系统返回（按键/侧滑手势）→ entry.back()，由 JS 树逐级消费
//   4. 根级返回未消费 → terminateSelf 退出应用（对应 Android finish）
import { common } from '@kit.AbilityKit';
import { display, KeyboardAvoidMode, window } from '@kit.ArkUI';
import entry from 'libentry.so';

@Entry
@Component
struct Index {
  private uiContext: UIContext = this.getUIContext();
  private mainWindow: window.Window | null = null;
  private densityDPI: number = 160;
  private keyboardPx: number = 0;

  aboutToAppear(): void {
    // 键盘避让交给原生 insets 通道（布局视口收缩）：ArkUI 不再缩页面，
    // XComponent surface 恒定全屏，避免键盘动画触发交换链重建
    try {
      this.uiContext.setKeyboardAvoidMode(KeyboardAvoidMode.NONE);
    } catch (err) {
      console.error('[kwik] setKeyboardAvoidMode failed: ' + JSON.stringify(err));
    }
    try {
      const d = display.getDefaultDisplaySync();
      this.densityDPI = d.densityDPI > 0 ? d.densityDPI : 160;
      entry.setDensity(d.densityDPI);
    } catch (err) {
      console.error('[kwik] setDensity failed: ' + JSON.stringify(err));
    }
    this.setupInsets();
    entry.setBackUnconsumedCallback(() => {
      const ctx = this.uiContext.getHostContext() as common.UIAbilityContext;
      ctx.terminateSelf();
    });
  }

  // 安全区（状态栏/刘海/挖孔/手势条）+ 键盘高度：变化即换算 vp 下传
  private setupInsets(): void {
    const ctx = this.uiContext.getHostContext();
    if (!ctx) return;
    window.getLastWindow(ctx).then((win: window.Window) => {
      this.mainWindow = win;
      this.pushInsets();
      try {
        win.on('keyboardHeightChange', (height: number) => {
          this.keyboardPx = height;
          this.pushInsets();
        });
        win.on('avoidAreaChange', () => {
          this.pushInsets();
        });
      } catch (err) {
        console.error('[kwik] window insets listener failed: ' + JSON.stringify(err));
      }
    }).catch((err: Error) => {
      console.error('[kwik] getLastWindow failed: ' + JSON.stringify(err));
    });
  }

  private pxToVp(px: number): number {
    return this.densityDPI > 0 ? px * 160.0 / this.densityDPI : px;
  }

  private pushInsets(): void {
    const win = this.mainWindow;
    if (!win) return;
    let top = 0, right = 0, bottom = 0, left = 0;
    try {
      // 系统栏（状态栏/三键导航）、导航条、刘海挖孔三路取并集
      const areas = [
        win.getWindowAvoidArea(window.AvoidAreaType.TYPE_SYSTEM),
        win.getWindowAvoidArea(window.AvoidAreaType.TYPE_NAVIGATION_INDICATOR),
        win.getWindowAvoidArea(window.AvoidAreaType.TYPE_CUTOUT)
      ];
      for (const a of areas) {
        if (!a.visible) continue;
        top = Math.max(top, a.topRect.height);
        bottom = Math.max(bottom, a.bottomRect.height);
        left = Math.max(left, a.leftRect.width);
        right = Math.max(right, a.rightRect.width);
      }
    } catch (err) {
      console.error('[kwik] getWindowAvoidArea failed: ' + JSON.stringify(err));
    }
    entry.setInsets(this.pxToVp(top), this.pxToVp(right), this.pxToVp(bottom), this.pxToVp(left),
                    this.pxToVp(this.keyboardPx));
  }

  onBackPress(): boolean {
    // true = 系统返回键交框架处理（框架内未消费时会回调上面的退出函数）
    return entry.back();
  }

  build() {
    Stack() {
      XComponent({ id: 'kwik', type: XComponentType.SURFACE, libraryname: 'entry' })
        .width('100%')
        .height('100%')
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#000000')
  }
}
