
#include "kwik/element/animation/animator.h"

#include "kwik/element/animation/easing.h"
#include "kwik/core/types.h"
#include "kwik/core/log.h"
#include "kwik/element/view.h"

#include "kwik/std_umbrella.h"

// ═══════════════════════════════════════════════════════════════════════════
// lerpProp — 类型感知的属性插值
// ═══════════════════════════════════════════════════════════════════════════

TypedProp lerpProp(const TypedProp &from, const TypedProp &to, float t) {
    // 到达终点 → 直接返回目标值
    if (t >= 1.0f) return to;

    // ── double + double → 线性插值 ──
    if (std::holds_alternative<double>(from) && std::holds_alternative<double>(to)) {
        double f = std::get<double>(from);
        double tVal = std::get<double>(to);
        return f + (tVal - f) * static_cast<double>(t);
    }

    // ── Color + Color → 逐通道 RGBA lerp ──
    if (std::holds_alternative<Color>(from) && std::holds_alternative<Color>(to)) {
        auto fc = std::get<Color>(from);
        auto tc = std::get<Color>(to);
        auto lerpByte = [](std::uint8_t a, std::uint8_t b, float t) -> std::uint8_t {
            return static_cast<std::uint8_t>(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * t);
        };
        return Color{
            lerpByte(fc.r, tc.r, t),
            lerpByte(fc.g, tc.g, t),
            lerpByte(fc.b, tc.b, t),
            lerpByte(fc.a, tc.a, t),
        };
    }

    // ── EdgeInsets + EdgeInsets → 逐分量线性 ──
    if (std::holds_alternative<EdgeInsets>(from) && std::holds_alternative<EdgeInsets>(to)) {
        auto fe = std::get<EdgeInsets>(from);
        auto te = std::get<EdgeInsets>(to);
        auto lerpF = [](float a, float b, float t) -> float { return a + (b - a) * t; };
        EdgeInsets out{
            lerpF(fe.left, te.left, t),
            lerpF(fe.top, te.top, t),
            lerpF(fe.right, te.right, t),
            lerpF(fe.bottom, te.bottom, t),
        };
        // 百分比边距字段同步插值（含百分比边距的 padding/margin 动画不跳变）
        out.leftPct = lerpF(fe.leftPct, te.leftPct, t);
        out.topPct = lerpF(fe.topPct, te.topPct, t);
        out.rightPct = lerpF(fe.rightPct, te.rightPct, t);
        out.bottomPct = lerpF(fe.bottomPct, te.bottomPct, t);
        return out;
    }

    // ── Transform + Transform → 逐分量线性 ──
    if (std::holds_alternative<Transform>(from) && std::holds_alternative<Transform>(to)) {
        auto ft = std::get<Transform>(from);
        auto tt = std::get<Transform>(to);
        auto lerpF = [](float a, float b, float t) -> float { return a + (b - a) * t; };
        return Transform{
            lerpF(ft.translateX, tt.translateX, t),
            lerpF(ft.translateY, tt.translateY, t),
        };
    }

    // ── 类型不匹配或不可插值 → 前半程保持 from，后半程跳变 to ──
    return t < 0.5f ? from : to;
}

// ═══════════════════════════════════════════════════════════════════════════
// ActiveAnimation 方法实现
// ═══════════════════════════════════════════════════════════════════════════
namespace {

/// 单调时钟当前秒数（与 AnimationEngine / 主循环 realtimeSec 同源）
double steadyNowSec() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// 应用插值结果到目标 View（通过 anim.target_ 直接写入）
void applyToTarget(const ActiveAnimation& anim, const TypedProp& val) {
    auto* target = static_cast<View*>(anim.target_);
    if (target) target->applyAnimationFrame(anim.prop, val);
}

} // anonymous namespace


bool ActiveAnimation::tick(double now) {
    if (state != Running) return false;

    double elapsed = now - startTime - pauseOffset;
    if (elapsed < delay) return false;    // 仍在等待期

    double local = (elapsed - delay) / duration;    // [0, +∞)

    // ——— 确定当前段的 from/to 和使用的缓动 ———
    TypedProp segFrom, segTo;
    EasingConfig currentEasing = easing;

    if (isReversing) {
        // Alternate 反向 → 使用反向缓动
        if (reverseEasing.type != EasingConfig::Ease) { currentEasing = reverseEasing; }
    }

    if (keyframes.size() <= 2) {
        // 单段模式：from = keyframes[0], to = keyframes[1]
        if (isReversing) {
            segFrom = keyframes[1].value;
            segTo = keyframes[0].value;
        } else {
            segFrom = keyframes[0].value;
            segTo = keyframes[1].value;
        }
    } else {
        // 多段关键帧模式：找到 local 所在的段
        currentSegment = 0;
        for (int i = 0; i < static_cast<int>(keyframes.size()) - 1; ++i) {
            float segT0 = keyframes[i].t;
            float segT1 = keyframes[i + 1].t;
            // 处理 local 可能超过 1.0 的情况
            float clampedLocal = std::min(static_cast<float>(local), 1.0f);
            if (clampedLocal >= segT0 && clampedLocal <= segT1) {
                currentSegment = i;
                // 重新计算段内进度
                float segDur = segT1 - segT0;
                local = (segDur > 1e-6f) ? static_cast<double>((clampedLocal - segT0) / segDur) : 0.0;
                break;
            }
        }
        segFrom = keyframes[currentSegment].value;
        segTo = keyframes[currentSegment + 1].value;
    }

    // ——— 循环 / 完成检测 ———
    if (local >= 1.0) {
        Log::debug("[tick] local>=1.0 currentLoop={} loopCount={}", currentLoop, loopCount);
        // 先写入终值确保精确到位
       applyToTarget(*this, segTo);

        currentLoop++;

        // 判断是否循环结束
        if (loopCount > 0 && currentLoop >= loopCount) {
            state = Finished;
            if (onComplete) { onComplete(AnimationResult{/*completed*/ true}); }
            return true;
        }

        // ——— Altrenate 模式：切换方向 ———
        if (direction == AnimDirection::Alternate) { isReversing = !isReversing; }

        // ——— 重置时间进入下一轮循环（delay 仅首轮等待，循环轮不再重复延迟）——
        startTime = now - delay;
        pauseOffset = 0.0;
        return true;
    }

    // ——— 正常帧：插值并写入 ———
    float easedT = applyEasing(static_cast<float>(local), currentEasing);
    TypedProp val = lerpProp(segFrom, segTo, easedT);
    applyToTarget(*this, val);
    return true;
}

void ActiveAnimation::pause() {
    if (state == Pending || state == Running) {
        // 记录暂停时刻：elapsed 以 pauseStartTime 冻结，resume 时把实际
        // 暂停时长折算进 pauseOffset，保持暂停前的进度继续播放
        pauseStartTime = steadyNowSec();
        state = Paused;
    }
}

void ActiveAnimation::resume() {
    if (state != Paused) return;
    const double now = steadyNowSec();
    const double pausedFor = now - pauseStartTime;
    if (pausedFor > 0.0) pauseOffset += pausedFor;
    // 延迟期暂停：恢复后仍是 Pending（由 update Phase 1 到期切 Running）
    const double elapsed = now - startTime - pauseOffset;
    state = (elapsed >= delay) ? Running : Pending;
}

void ActiveAnimation::seek(float progress) {
    if (state == Finished) return;
    progress = std::clamp(progress, 0.0f, 1.0f);

    // 计算目标 progress 对应的值
    TypedProp targetValue;
    if (keyframes.size() <= 2) {
        // 单段模式
        if (isReversing) {
            targetValue = lerpProp(keyframes[1].value, keyframes[0].value, progress);
        } else {
            targetValue = lerpProp(keyframes[0].value, keyframes[1].value, progress);
        }
    } else {
        // 多段关键帧模式：找到 progress 所在的段
        for (int i = 0; i < static_cast<int>(keyframes.size()) - 1; ++i) {
            if (progress >= keyframes[i].t && progress <= keyframes[i + 1].t) {
                float segLen = keyframes[i + 1].t - keyframes[i].t;
                float segProgress = (segLen > 1e-6f) ? (progress - keyframes[i].t) / segLen : 0.0f;
                targetValue = lerpProp(keyframes[i].value, keyframes[i + 1].value, segProgress);
                break;
            }
        }
    }

    // 通过 target_ 直接写入
    if (target_) static_cast<View*>(target_)->applyAnimationFrame(prop, targetValue);

    // 重设时间轴锚点，使 anchor 时刻 elapsed = delay + duration * progress，
    // 后续 tick 从该位置继续（暂停态以冻结时刻 pauseStartTime 为锚点）
    const double anchor = (state == Paused) ? pauseStartTime : steadyNowSec();
    const double span = duration > 0.0 ? duration * static_cast<double>(progress) : 0.0;
    pauseOffset = 0.0;
    startTime = anchor - delay - span;
}

void ActiveAnimation::setDirection(AnimDirection dir) {
    direction = dir;
    isReversing = (dir == AnimDirection::Reverse);
}

float ActiveAnimation::progress() const {
    if (state == Finished) return 1.0f;
    // Paused 用暂停时刻冻结进度；Pending/Running 按当前时刻计算
    const double now = (state == Paused) ? pauseStartTime : steadyNowSec();
    const double elapsed = now - startTime - pauseOffset;
    if (elapsed < delay) return 0.0f;
    if (duration <= 0.0) return 1.0f;
    const double local = (elapsed - delay) / duration;
    return static_cast<float>(std::clamp(local, 0.0, 1.0));
}
