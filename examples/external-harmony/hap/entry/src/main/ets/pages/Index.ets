// 鸿蒙薄壳页面：XComponent(surface) 挂载原生渲染，其余全部逻辑在
// native（libentry.so）与 JS 字节码里。页面只做三件事：
//   1. 把屏幕密度（dpi）传给框架（vp = 物理 px ÷ dpi/160）
//   2. 系统返回（按键/侧滑手势）→ entry.back()，由 JS 树逐级消费
//   3. 根级返回未消费 → terminateSelf 退出应用（对应 Android finish）
import { common } from '@kit.AbilityKit';
import { display } from '@kit.ArkUI';
import entry from 'libentry.so';

@Entry
@Component
struct Index {
  private uiContext: UIContext = this.getUIContext();

  aboutToAppear(): void {
    try {
      const d = display.getDefaultDisplaySync();
      entry.setDensity(d.densityDPI);
    } catch (err) {
      console.error('[kwik] setDensity failed: ' + JSON.stringify(err));
    }
    entry.setBackUnconsumedCallback(() => {
      const ctx = this.uiContext.getHostContext() as common.UIAbilityContext;
      ctx.terminateSelf();
    });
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
