// ============================================================================
// 模块实现: kwik.event
// 统一事件系统 —— PointerTracker + GestureRecognizer + KeyboardHandler
//               + FocusManager + EventDispatcher + EventRouter
// ============================================================================


#include "kwik/event/event.h"

#include "kwik/core/types.h"
#include "kwik/core/keys.h"

#include "kwik/std_umbrella.h"

namespace {
std::uint64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}    // namespace

// ============================================================================
// 工具函数
// ============================================================================
int dispatchEventTypeToCode(DispatchEvent::Type t) {
    switch (t) {
    case DispatchEvent::Type::Tap: return 0;
    case DispatchEvent::Type::LongPress: return 1;
    case DispatchEvent::Type::HoverEnter: return 2;
    case DispatchEvent::Type::HoverLeave: return 3;
    case DispatchEvent::Type::HoverMove: return 4;
    case DispatchEvent::Type::PanBegin: return 5;
    case DispatchEvent::Type::PanMove: return 6;
    case DispatchEvent::Type::PanEnd: return 7;
    case DispatchEvent::Type::PointerDown: return 8;    // 原 PressBegin
    case DispatchEvent::Type::PointerUp: return 9;      // 原 PressEnd
    case DispatchEvent::Type::Scroll: return 10;        // 原 Wheel
    case DispatchEvent::Type::DoubleTap: return 11;
    case DispatchEvent::Type::PointerMove: return 12;    // 原始指针移动（onPointerMove）
    case DispatchEvent::Type::KeyAction: return 20;
    case DispatchEvent::Type::KeyUp: return 31;          // 键盘抬起（onKeyUp）
    case DispatchEvent::Type::CharInput: return 21;
    case DispatchEvent::Type::PointerCancel: return 22;
    case DispatchEvent::Type::FocusGained: return 23;
    case DispatchEvent::Type::FocusLost: return 24;
    case DispatchEvent::Type::WindowClose: return 25;
    case DispatchEvent::Type::WindowResize: return 26;
    case DispatchEvent::Type::WindowPaint: return 27;
    case DispatchEvent::Type::ContextMenu: return 28;    // 右键上下文菜单（与 ViewEventHandlers 槽位同源）
    case DispatchEvent::Type::WindowStateChanged: return 29;    // 窗口状态翻转（最大化/还原/最小化）
    case DispatchEvent::Type::WindowBack: return 30;            // 系统返回（Android 侧滑/BACK 合成；根声明消费）
    case DispatchEvent::Type::PinchBegin: return 13;
    case DispatchEvent::Type::PinchMove: return 14;
    case DispatchEvent::Type::PinchEnd: return 15;
    case DispatchEvent::Type::RotateBegin: return 16;
    case DispatchEvent::Type::RotateMove: return 17;
    case DispatchEvent::Type::RotateEnd: return 18;
    default: return -1;
    }
}

float localX(const EventTarget *target, float globalX) {
    return globalX;    // 基类实现: 直接返回 (View 需重写)
}

float localY(const EventTarget *target, float globalY) {
    return globalY;
}

// ============================================================================
// PointerTracker
// ============================================================================
void PointerTracker::update(const RawEvent &raw) {
    std::int32_t id = raw.pointerId;

    switch (raw.action) {
    case RawEvent::Action::Down: {
        PointerState &st = pointers_[id];
        st.downX = raw.x;
        st.downY = raw.y;
        st.downTime = raw.timestamp;
        st.lastX = raw.x;
        st.lastY = raw.y;
        st.pressure = raw.pressure;
        st.active = true;
        st.button = raw.button;
        st.pressTarget = nullptr;    // 由外部调用者设置
        break;
    }
    case RawEvent::Action::Move: {
        auto it = pointers_.find(id);
        if (it != pointers_.end()) {
            it->second.lastX = raw.x;
            it->second.lastY = raw.y;
            it->second.pressure = raw.pressure;
        }
        break;
    }
    case RawEvent::Action::Up:
    case RawEvent::Action::Cancel: {
        auto it = pointers_.find(id);
        if (it != pointers_.end()) {
            // Cancel 时标记为非活跃, Up 时直接移除
            if (raw.action == RawEvent::Action::Cancel) {
                it->second.active = false;
            } else {
                pointers_.erase(it);
            }
        }
        break;
    }
    default: break;
    }
}

const PointerTracker::PointerState *PointerTracker::get(std::int32_t pointerId) const {
    auto it = pointers_.find(pointerId);
    return it != pointers_.end() ? &it->second : nullptr;
}

void PointerTracker::reset() {
    pointers_.clear();
}

// ============================================================================
// GestureRecognizer
// ============================================================================
namespace {

/// 角度单位换算与 [-180,180] 归一（跨 ±180° 边界不跳变）
constexpr float kDegPerRad = 180.0f / 3.14159265358979323846f;

float wrapAngleDeg(float deg) {
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    return deg;
}

float angleDegOf(const Point &a, const Point &b) {
    return std::atan2(b.y - a.y, b.x - a.x) * kDegPerRad;
}

}    // namespace

Point GestureRecognizer::gesturePoint(const PointerTracker &tracker, std::int32_t id, const RawEvent &raw) const {
    // 本次原始事件对应的指针取 raw 坐标（Move/Up/Cancel 时 tracker 尚未 update）；
    // 另一指取 tracker 中已记录的最新位置
    if (raw.pointerId == id) return {raw.x, raw.y};
    const auto *ps = tracker.get(id);
    return ps ? Point{ps->lastX, ps->lastY} : Point{0.0f, 0.0f};
}

void GestureRecognizer::beginTwoFinger(EventTarget *root, PointerTracker &tracker, const RawEvent &raw,
                                       std::vector<DispatchEvent> &out) {
    if (!root || twoFinger_.active) return;
    std::vector<std::pair<std::int32_t, const PointerTracker::PointerState *>> actives;
    for (const auto &[id, ps] : tracker.pointers()) {
        if (ps.active) actives.emplace_back(id, &ps);
    }
    if (actives.size() < 2) return;
    // 主指 = 最早按下（downTime 最小，并列取小 pointerId）；副指 = 其余中最先按下者
    std::sort(actives.begin(), actives.end(), [](const auto &a, const auto &b) {
        if (a.second->downTime != b.second->downTime) return a.second->downTime < b.second->downTime;
        return a.first < b.first;
    });
    const std::int32_t aId = actives[0].first;
    const std::int32_t bId = actives[1].first;

    // 多指交互期间抑制 Tap/Pan（双指点击不误报单击/拖动）；新按下指针清旧标记
    for (const auto &entry : actives) multiTouchIds_.insert(entry.first);

    // 第二指加入时收尾在途单指 Pan（切入双指手势，拖动生命周期先闭合）
    for (const auto &[pid, panning] : panStarted_) {
        if (!panning) continue;
        const auto *ps = tracker.get(pid);
        if (!ps) continue;
        DispatchEvent panEnd;
        panEnd.type = DispatchEvent::Type::PanEnd;
        panEnd.pointerId = pid;
        panEnd.timestamp = raw.timestamp;
        panEnd.globalX = ps->lastX;
        panEnd.globalY = ps->lastY;
        panEnd.panDx = ps->lastX - ps->downX;
        panEnd.panDy = ps->lastY - ps->downY;
        panEnd.presetTarget = ps->pressTarget;
        out.push_back(panEnd);
    }
    panStarted_.clear();

    if (auto *psA = tracker.get(aId)) {
        if (!psA->pressTarget) {
            const_cast<PointerTracker::PointerState *>(psA)->pressTarget = root->hitTest(Point{psA->downX, psA->downY});
        }
    }
    const Point pa = gesturePoint(tracker, aId, raw);
    const Point pb = gesturePoint(tracker, bId, raw);

    twoFinger_ = TwoFingerState{};
    twoFinger_.active = true;
    twoFinger_.primaryId = aId;
    twoFinger_.secondaryId = bId;
    twoFinger_.target = tracker.get(aId) ? tracker.get(aId)->pressTarget : nullptr;
    twoFinger_.startCx = (pa.x + pb.x) * 0.5f;
    twoFinger_.startCy = (pa.y + pb.y) * 0.5f;
    twoFinger_.startDist = std::hypot(pb.x - pa.x, pb.y - pa.y);
    twoFinger_.lastAngle = angleDegOf(pa, pb);
}

void GestureRecognizer::updateTwoFinger(const PointerTracker &tracker, const RawEvent &raw, std::uint64_t ts,
                                        std::vector<DispatchEvent> &out) {
    if (!twoFinger_.active) return;
    const Point pa = gesturePoint(tracker, twoFinger_.primaryId, raw);
    const Point pb = gesturePoint(tracker, twoFinger_.secondaryId, raw);
    const float dist = std::hypot(pb.x - pa.x, pb.y - pa.y);
    if (dist < 0.001f) return;    // 双指重合：几何无定义，保持基线等待分离

    // 累计旋转角（逐帧短线差归一化累加，避免 ±180° 跳变）
    const float angle = angleDegOf(pa, pb);
    twoFinger_.rotation += wrapAngleDeg(angle - twoFinger_.lastAngle);
    twoFinger_.lastAngle = angle;

    const float cx = (pa.x + pb.x) * 0.5f;
    const float cy = (pa.y + pb.y) * 0.5f;
    twoFinger_.dx = cx - twoFinger_.startCx;
    twoFinger_.dy = cy - twoFinger_.startCy;
    twoFinger_.scale = twoFinger_.startDist > 0.5f ? dist / twoFinger_.startDist : 1.0f;

    // ── Pinch：双指间距变化超阈值启动（Begin 帧同时跟一条 Move，对齐 Pan 口径）──
    if (!twoFinger_.pinchStarted && twoFinger_.startDist > 0.5f
        && std::abs(dist - twoFinger_.startDist) > kPinchThreshold) {
        twoFinger_.pinchStarted = true;
        DispatchEvent begin;
        begin.type = DispatchEvent::Type::PinchBegin;
        begin.pointerId = twoFinger_.primaryId;
        begin.timestamp = ts;
        begin.globalX = twoFinger_.startCx;    // Begin 位置 = 基线质心，位移/倍率为原点值
        begin.globalY = twoFinger_.startCy;
        begin.pinchScale = 1.0f;
        begin.presetTarget = twoFinger_.target;
        out.push_back(begin);
    }
    // ── Rotate：双指夹角累计变化超阈值启动（顺时针为正）──
    if (!twoFinger_.rotateStarted && std::abs(twoFinger_.rotation) > kRotateThresholdDeg) {
        twoFinger_.rotateStarted = true;
        DispatchEvent begin;
        begin.type = DispatchEvent::Type::RotateBegin;
        begin.pointerId = twoFinger_.primaryId;
        begin.timestamp = ts;
        begin.globalX = twoFinger_.startCx;
        begin.globalY = twoFinger_.startCy;
        begin.rotation = 0.0f;
        begin.presetTarget = twoFinger_.target;
        out.push_back(begin);
    }
    // 两个手势可同时进行（缩放+旋转复合手势各自出事件）
    if (twoFinger_.pinchStarted) {
        DispatchEvent move;
        move.type = DispatchEvent::Type::PinchMove;
        move.pointerId = twoFinger_.primaryId;
        move.timestamp = ts;
        move.globalX = cx;
        move.globalY = cy;
        move.panDx = twoFinger_.dx;
        move.panDy = twoFinger_.dy;
        move.pinchScale = twoFinger_.scale;
        move.presetTarget = twoFinger_.target;
        out.push_back(move);
    }
    if (twoFinger_.rotateStarted) {
        DispatchEvent move;
        move.type = DispatchEvent::Type::RotateMove;
        move.pointerId = twoFinger_.primaryId;
        move.timestamp = ts;
        move.globalX = cx;
        move.globalY = cy;
        move.panDx = twoFinger_.dx;
        move.panDy = twoFinger_.dy;
        move.rotation = twoFinger_.rotation;
        move.presetTarget = twoFinger_.target;
        out.push_back(move);
    }
}

void GestureRecognizer::finishTwoFinger(const PointerTracker &tracker, const RawEvent &raw, std::uint64_t ts,
                                        std::vector<DispatchEvent> &out) {
    if (!twoFinger_.active) return;
    const Point pa = gesturePoint(tracker, twoFinger_.primaryId, raw);
    const Point pb = gesturePoint(tracker, twoFinger_.secondaryId, raw);
    const float dist = std::hypot(pb.x - pa.x, pb.y - pa.y);
    if (dist >= 0.001f) {
        const float angle = angleDegOf(pa, pb);
        twoFinger_.rotation += wrapAngleDeg(angle - twoFinger_.lastAngle);
        twoFinger_.lastAngle = angle;
    }
    const float cx = (pa.x + pb.x) * 0.5f;
    const float cy = (pa.y + pb.y) * 0.5f;
    twoFinger_.dx = cx - twoFinger_.startCx;
    twoFinger_.dy = cy - twoFinger_.startCy;
    if (twoFinger_.startDist > 0.5f && dist >= 0.001f) twoFinger_.scale = dist / twoFinger_.startDist;

    if (twoFinger_.pinchStarted) {
        DispatchEvent end;
        end.type = DispatchEvent::Type::PinchEnd;
        end.pointerId = twoFinger_.primaryId;
        end.timestamp = ts;
        end.globalX = cx;
        end.globalY = cy;
        end.panDx = twoFinger_.dx;
        end.panDy = twoFinger_.dy;
        end.pinchScale = twoFinger_.scale;
        end.presetTarget = twoFinger_.target;
        out.push_back(end);
    }
    if (twoFinger_.rotateStarted) {
        DispatchEvent end;
        end.type = DispatchEvent::Type::RotateEnd;
        end.pointerId = twoFinger_.primaryId;
        end.timestamp = ts;
        end.globalX = cx;
        end.globalY = cy;
        end.panDx = twoFinger_.dx;
        end.panDy = twoFinger_.dy;
        end.rotation = twoFinger_.rotation;
        end.presetTarget = twoFinger_.target;
        out.push_back(end);
    }
    clearTwoFinger();
}

void GestureRecognizer::process(EventTarget *root, PointerTracker &tracker, const RawEvent &raw,
                                std::vector<DispatchEvent> &out) {
    std::uint64_t ts = raw.timestamp;
    std::int32_t pid = raw.pointerId;

    if (root == nullptr) return;

    switch (raw.action) {
    // ── 鼠标/触摸移动 ───────────────────────────────
    case RawEvent::Action::Move: {
        auto *ps = tracker.get(pid);
        // PointerMove 原始透传：拖拽中直投按下目标（与 PanMove 同落点），
        // 悬停态交给下方 HoverMove（hitTest 目标）
        {
            DispatchEvent moveEvt;
            moveEvt.type = DispatchEvent::Type::PointerMove;
            moveEvt.pointerId = pid;
            moveEvt.timestamp = ts;
            moveEvt.globalX = raw.x;
            moveEvt.globalY = raw.y;
            moveEvt.button = raw.button;
            if (ps && ps->active) moveEvt.presetTarget = ps->pressTarget;
            out.push_back(moveEvt);
        }
        // HoverMove: 始终生成 (非 Down 状态的 Move)
        if (!ps || !ps->active) {
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
            // GCC7 不支持跳过字段的指定初始化器：低版本逐字段赋值
            DispatchEvent hoverEvt;
            hoverEvt.type = DispatchEvent::Type::HoverMove;
            hoverEvt.pointerId = pid;
            hoverEvt.timestamp = ts;
            hoverEvt.globalX = raw.x;
            hoverEvt.globalY = raw.y;
            out.push_back(hoverEvt);
#else
            out.push_back(DispatchEvent{
                .type = DispatchEvent::Type::HoverMove,
                .pointerId = pid,
                .timestamp = ts,
                .globalX = raw.x,
                .globalY = raw.y,
            });
#endif

            // HoverEnter / HoverLeave: 比对上一帧悬停目标（global 补载荷
            // 双载口径——onHoverEnter/Leave 的 e.gx/e.gy 也能取到真实点位）
            EventTarget *current = root->hitTest(Point{raw.x, raw.y});
            if (current != lastHoverTarget_) {
                if (lastHoverTarget_) {
                    DispatchEvent leaveEvt;
                    leaveEvt.type = DispatchEvent::Type::HoverLeave;
                    leaveEvt.timestamp = ts;
                    leaveEvt.globalX = raw.x;
                    leaveEvt.globalY = raw.y;
                    leaveEvt.presetTarget = lastHoverTarget_;
                    out.push_back(leaveEvt);
                }
                if (current) {
                    DispatchEvent enterEvt;
                    enterEvt.type = DispatchEvent::Type::HoverEnter;
                    enterEvt.timestamp = ts;
                    enterEvt.globalX = raw.x;
                    enterEvt.globalY = raw.y;
                    enterEvt.presetTarget = current;
                    out.push_back(enterEvt);
                }
                lastHoverTarget_ = current;
            }
        }

        // ── 双指手势（Pinch / Rotate）优先于单指 Pan ──
        if (twoFinger_.active) {
            if (pid == twoFinger_.primaryId || pid == twoFinger_.secondaryId) {
                updateTwoFinger(tracker, raw, ts, out);
            }
            break;
        }

        // ── Pan 检测（多指交互参与者不产生 Pan）──
        if (ps && ps->active && multiTouchIds_.count(pid) == 0) {
            if (!ps->pressTarget) {
                const_cast<PointerTracker::PointerState *>(ps)->pressTarget =
                    root->hitTest(Point{ps->downX, ps->downY});
            }
            float dx = raw.x - ps->downX;
            float dy = raw.y - ps->downY;
            bool overThreshold = std::sqrt(dx * dx + dy * dy) > kPanThreshold;
            bool &panning = panStarted_[pid];
            if (overThreshold && !panning) {
                panning = true;
                DispatchEvent panBegin;
                panBegin.type = DispatchEvent::Type::PanBegin;
                panBegin.pointerId = pid;
                panBegin.timestamp = ts;
                panBegin.globalX = ps->downX;
                panBegin.globalY = ps->downY;
                panBegin.presetTarget = ps->pressTarget;
                out.push_back(panBegin);
            }
            if (panning) {
                DispatchEvent panMove;
                panMove.type = DispatchEvent::Type::PanMove;
                panMove.pointerId = pid;
                panMove.timestamp = ts;
                panMove.globalX = raw.x;
                panMove.globalY = raw.y;
                panMove.panDx = dx;    // 相对按下点累计位移（拖动定位主用量）
                panMove.panDy = dy;
                panMove.presetTarget = ps->pressTarget;
                out.push_back(panMove);
            }
        }
        break;
    }
    // ── 鼠标/触摸按下 ───────────────────────────────
    case RawEvent::Action::Down: {
        // 记录按下位置并缓存 hitTest 结果（新触点清多指残留标记）
        multiTouchIds_.erase(pid);
        auto *ps = tracker.get(pid);
        if (ps) { const_cast<PointerTracker::PointerState *>(ps)->pressTarget = root->hitTest(Point{raw.x, raw.y}); }

        // PointerDown 透传
        DispatchEvent pointerEvt;
        pointerEvt.type = DispatchEvent::Type::PointerDown;
        pointerEvt.pointerId = pid;
        pointerEvt.timestamp = ts;
        pointerEvt.globalX = raw.x;
        pointerEvt.globalY = raw.y;
        pointerEvt.button = raw.button;
        if (ps && ps->pressTarget) { pointerEvt.presetTarget = ps->pressTarget; }
        out.push_back(pointerEvt);

        // 第二指按下：建立双指几何基线（或已在双指手势中时标记第三指）
        if (twoFinger_.active) {
            multiTouchIds_.insert(pid);
        } else {
            int activeCount = 0;
            for (const auto &[id, st] : tracker.pointers()) {
                if (st.active) ++activeCount;
            }
            if (activeCount >= 2) beginTwoFinger(root, tracker, raw, out);
        }
        break;
    }
    // ── 鼠标/触摸抬起 ───────────────────────────────
    case RawEvent::Action::Up: {
        // 双指手势收尾必须先于 PointerUp / Tap 判定（手势生命周期先闭合）
        if (twoFinger_.active && (pid == twoFinger_.primaryId || pid == twoFinger_.secondaryId)) {
            finishTwoFinger(tracker, raw, ts, out);
        }
        auto *ps = tracker.get(pid);
        // PanEnd 判定 + pan 标志清理（原无条件 erase 前移——hadPan 供下方产出）
        bool hadPan = panStarted_.erase(pid) > 0;
        if (ps) {
            float dx = raw.x - ps->downX;
            float dy = raw.y - ps->downY;
            float dist = std::sqrt(dx * dx + dy * dy);
            std::uint64_t elapsed = ts - ps->downTime;
            const bool suppressed = multiTouchIds_.count(pid) > 0;

            // Tap 判定: 移动小 + 时间短 + 单指交互（多指参与者不产 Tap；
            // 点击类手势仅无/左键——右/中键不产 Tap）
            if (!suppressed && raw.button <= 1 && elapsed < kTapTimeout && dist < kTapDistance) {
                DispatchEvent tapEvt;
                tapEvt.type = DispatchEvent::Type::Tap;
                tapEvt.pointerId = pid;
                tapEvt.timestamp = ts;
                tapEvt.globalX = raw.x;
                tapEvt.globalY = raw.y;
                tapEvt.button = raw.button;
                tapEvt.presetTarget = ps->pressTarget;
                out.push_back(tapEvt);

                // DoubleTap：同一目标 400ms/6px 内第二击 → Tap 后再补 DoubleTap；
                // 触发即清锚（三连击重新计锚，不连锁）；首击只记锚等第二击
                const bool sameTarget = ps->pressTarget != nullptr && lastTapTarget_ == ps->pressTarget;
                const bool inTime = lastTapTime_ != 0 && ts >= lastTapTime_
                                    && (ts - lastTapTime_) <= kDoubleTapTimeout;
                const bool inDist = std::abs(raw.x - lastTapX_) <= kDoubleTapDistance
                                    && std::abs(raw.y - lastTapY_) <= kDoubleTapDistance;
                if (sameTarget && inTime && inDist) {
                    DispatchEvent dbl = tapEvt;
                    dbl.type = DispatchEvent::Type::DoubleTap;
                    out.push_back(dbl);
                    lastTapTime_ = 0;
                    lastTapTarget_ = nullptr;
                } else {
                    lastTapTime_ = ts;
                    lastTapX_ = raw.x;
                    lastTapY_ = raw.y;
                    lastTapTarget_ = ps->pressTarget;
                }
            } else {
                // 非 Tap 结束（拖动/超时/多指）清 DoubleTap 锚，防陈旧组合
                lastTapTime_ = 0;
                lastTapTarget_ = nullptr;
            }

            // PanEnd: 拖动生命周期收尾（此前仅枚举存在、从未生成——组件
            // 全靠 PointerUp/PointerCancel 兜底复位）。pan 进行中才产出，
            // 先于 PointerUp——手势生命周期先于原始抬起收尾
            if (hadPan) {
                DispatchEvent panEnd;
                panEnd.type = DispatchEvent::Type::PanEnd;
                panEnd.pointerId = pid;
                panEnd.timestamp = ts;
                panEnd.globalX = raw.x;
                panEnd.globalY = raw.y;
                panEnd.panDx = dx;    // 终点累计位移 = 抬起点 − 按下点
                panEnd.panDy = dy;
                panEnd.presetTarget = ps->pressTarget;
                out.push_back(panEnd);
            }

            // PointerUp 透传
            DispatchEvent upEvt;
            upEvt.type = DispatchEvent::Type::PointerUp;
            upEvt.pointerId = pid;
            upEvt.timestamp = ts;
            upEvt.globalX = raw.x;
            upEvt.globalY = raw.y;
            upEvt.button = raw.button;
            upEvt.presetTarget = ps->pressTarget;
            out.push_back(upEvt);
        }
        multiTouchIds_.erase(pid);
        break;
    }
    // ── 捕获被夺 / 合成取消（WM_CAPTURECHANGED 常规路径）──
    case RawEvent::Action::Cancel: {
        // 双指手势中取消：先补手势 End（同 PanEnd 先于 PointerCancel 口径）
        if (twoFinger_.active && (pid == twoFinger_.primaryId || pid == twoFinger_.secondaryId)) {
            finishTwoFinger(tracker, raw, ts, out);
        }
        lastTapTime_ = 0;    // 取消打断双击序列
        lastTapTarget_ = nullptr;
        // 原落 default → panStarted_ 残留：pan 进行中被夺后同 pointerId
        // 再拖直接 PanMove 永无 PanBegin。清 pan/按压状态并透传取消
        bool hadPan = panStarted_.erase(pid) > 0;
        auto *ps = tracker.get(pid);
        if (hadPan || (ps && ps->active)) {
            // PanEnd 先于 PointerCancel：捕获被夺同样收尾拖动生命周期，
            // JS 侧 onPanBegin/onPanMove/onPanEnd 三段完整（组件兜底复位
            // 分支幂等，双收无副作用）
            if (hadPan) {
                DispatchEvent panEnd;
                panEnd.type = DispatchEvent::Type::PanEnd;
                panEnd.pointerId = pid;
                panEnd.timestamp = ts;
                panEnd.globalX = raw.x;
                panEnd.globalY = raw.y;
                if (ps) {
                    panEnd.panDx = raw.x - ps->downX;
                    panEnd.panDy = raw.y - ps->downY;
                    panEnd.presetTarget = ps->pressTarget;
                }
                out.push_back(panEnd);
            }
            DispatchEvent cancelEvt;
            cancelEvt.type = DispatchEvent::Type::PointerCancel;
            cancelEvt.pointerId = pid;
            cancelEvt.timestamp = ts;
            cancelEvt.globalX = raw.x;
            cancelEvt.globalY = raw.y;
            cancelEvt.button = raw.button;
            if (ps && ps->pressTarget) { cancelEvt.presetTarget = ps->pressTarget; }
            out.push_back(cancelEvt);
        }
        multiTouchIds_.erase(pid);
        break;
    }
    // ── 滚轮 ────────────────────────────────────────
    case RawEvent::Action::Scroll: {
        DispatchEvent scrollEvt;
        scrollEvt.type = DispatchEvent::Type::Scroll;
        scrollEvt.pointerId = pid;
        scrollEvt.timestamp = ts;
        scrollEvt.globalX = raw.x;
        scrollEvt.globalY = raw.y;
        scrollEvt.scrollX = raw.scrollX;
        scrollEvt.scrollY = raw.scrollY;
        scrollEvt.deltaMode = raw.deltaMode;    // 单位原样透传（容器/JS 按 deltaMode 归一）
        scrollEvt.scrollInertia = raw.scrollInertia;
        out.push_back(scrollEvt);
        break;
    }
    // ── 右键上下文菜单 ──────────────────────────────
    case RawEvent::Action::ContextMenu: {
        DispatchEvent ctxEvt;
        ctxEvt.type = DispatchEvent::Type::ContextMenu;
        ctxEvt.pointerId = pid;
        ctxEvt.timestamp = ts;
        ctxEvt.globalX = raw.x;
        ctxEvt.globalY = raw.y;
        ctxEvt.button = raw.button;
        out.push_back(ctxEvt);    // 无 presetTarget：分发按坐标新鲜 hitTest
        break;
    }
    default: break;
    }
}

void GestureRecognizer::poll(EventTarget *root, PointerTracker &tracker, std::vector<DispatchEvent> &out) {
    std::uint64_t ts = nowMs();

    for (auto &[pid, ps] : tracker.pointers()) {
        if (!ps.active) continue;

        float dx = ps.lastX - ps.downX;
        float dy = ps.lastY - ps.downY;
        float dist = std::sqrt(dx * dx + dy * dy);

        // 长按: 静止 + 超时（点击类手势仅无/左键按起——右/中键禁触发）
        if (ps.downTime > 0 && ps.button <= 1 && dist < kTapDistance && ts - ps.downTime >= kLongPressDelay) {
            DispatchEvent lpEvt;
            lpEvt.type = DispatchEvent::Type::LongPress;
            lpEvt.pointerId = pid;
            lpEvt.timestamp = ts;
            lpEvt.globalX = ps.downX;
            lpEvt.globalY = ps.downY;
            lpEvt.presetTarget = ps.pressTarget;
            out.push_back(lpEvt);

            // 防止重复触发
            const_cast<PointerTracker::PointerState &>(ps).downTime = 0;
        }
    }
}

std::int64_t GestureRecognizer::nextDelayMs(const PointerTracker &tracker) const {
    const std::uint64_t ts = nowMs();
    std::int64_t best = -1;
    for (const auto &[pid, ps] : tracker.pointers()) {
        (void)pid;
        if (!ps.active || ps.downTime == 0 || ps.button > 1) continue;
        const float dx = ps.lastX - ps.downX;
        const float dy = ps.lastY - ps.downY;
        if (std::sqrt(dx * dx + dy * dy) >= kTapDistance) continue;    // 已拖动，不会触发长按
        const std::uint64_t due = ps.downTime + kLongPressDelay;
        const std::int64_t d = due <= ts ? 0 : static_cast<std::int64_t>(due - ts);
        if (best < 0 || d < best) best = d;
    }
    return best;
}

// ============================================================================
// KeyboardHandler
// ============================================================================
void KeyboardHandler::process(const RawEvent &raw, std::vector<DispatchEvent> &out) {
    std::uint64_t ts = raw.timestamp;

    switch (raw.action) {
    case RawEvent::Action::KeyDown: {
        DispatchEvent keyEvt;
        keyEvt.type = DispatchEvent::Type::KeyAction;
        keyEvt.keyCode = raw.keyCode;
        keyEvt.modifiers = raw.modifiers;
        keyEvt.timestamp = ts;
        out.push_back(keyEvt);
        break;
    }
    case RawEvent::Action::KeyUp: {
        DispatchEvent keyEvt;
        keyEvt.type = DispatchEvent::Type::KeyUp;
        keyEvt.keyCode = raw.keyCode;
        keyEvt.modifiers = raw.modifiers;
        keyEvt.timestamp = ts;
        out.push_back(keyEvt);
        break;
    }
    case RawEvent::Action::TextInput: {
        // 代理对重组: 增补平面字符由平台拆成高/低代理两条事件送入，相邻
        // (高,低) 合并为完整码点一次下发，避免组件层把半代理编码成非法 UTF-8
        std::uint32_t cp = raw.charCode;
        if (pendingHighSurrogate_ != 0) {
            std::uint32_t high = pendingHighSurrogate_;
            pendingHighSurrogate_ = 0;
            if (cp >= 0xDC00 && cp <= 0xDFFF) {
                DispatchEvent charEvt;
                charEvt.type = DispatchEvent::Type::CharInput;
                charEvt.charCode = 0x10000 + ((high - 0xD800) << 10) + (cp - 0xDC00);
                charEvt.timestamp = ts;
                out.push_back(charEvt);
                break;
            }
            // 悬空高代理后跟非低代理: 原样冲刷（保数据），当前码点走常规路径
            DispatchEvent flushEvt;
            flushEvt.type = DispatchEvent::Type::CharInput;
            flushEvt.charCode = high;
            flushEvt.timestamp = ts;
            out.push_back(flushEvt);
        }
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            pendingHighSurrogate_ = cp;    // 低代理未到，寄存等待
            break;
        }
        if (cp >= 0xDC00 && cp <= 0xDFFF) {
            break;    // 无前置高代理的孤立低代理 = 残缺输入，丢弃避免产出非法 UTF-8
        }
        DispatchEvent charEvt;
        charEvt.type = DispatchEvent::Type::CharInput;
        charEvt.charCode = cp;
        charEvt.timestamp = ts;
        out.push_back(charEvt);
        break;
    }
    default: break;
    }
}

// ============================================================================
// FocusManager
// ============================================================================
void FocusManager::process(std::vector<DispatchEvent> &events) {
    // 焦点事件先收集、循环后追加：遍历途中 push_back 会触发 vector 扩容，
    // 使 range-for 在进循环时捕获的 begin/end 迭代器悬空（首次点击 Input
    // 的常规路径 size==capacity 必扩容即触发 UB）
    std::vector<DispatchEvent> pending;
    for (auto &evt : events) {
        if (evt.type != DispatchEvent::Type::PointerDown && evt.type != DispatchEvent::Type::Tap) { continue; }

        EventTarget *target = nullptr;
        if (evt.presetTarget) {
            target = evt.presetTarget;
        } else if (root_) {
            target = root_->hitTest(Point{evt.globalX, evt.globalY});
        }
        // 命中浮层（键盘是浮层）时不处理焦点切换，Input 焦点保留
        if (target && target->isLayerNode()) continue;

        // 检查是否需要聚焦的目标
        EventTarget *focusTarget = target;
        // 如果目标本身不接受焦点, 沿 parent 找第一个接受的
        while (focusTarget && !focusTarget->acceptsFocus()) { focusTarget = focusTarget->parent(); }

        if (focusTarget != focused_) {
            // 旧焦点失焦
            if (focused_) {
                DispatchEvent blurEvt;
                blurEvt.type = DispatchEvent::Type::FocusLost;
                blurEvt.presetTarget = focused_;
                pending.push_back(blurEvt);
            }
            // 新焦点聚焦
            if (focusTarget) {
                focused_ = focusTarget;
                DispatchEvent focusEvt;
                focusEvt.type = DispatchEvent::Type::FocusGained;
                focusEvt.presetTarget = focusTarget;
                focusEvt.focusVisible = false;    // 指针点击聚焦不显焦点环（focus-visible）
                pending.push_back(focusEvt);
            } else {
                focused_ = nullptr;
            }

            // ── 焦点变化钩子（OSK 失焦自动关闭）──
            if (focusHook_) focusHook_(focusTarget);
        }
    }
    // 统一追加队尾：仍由 process 之后的分发器派发（与原 range-for 进循环
    // 时捕获 end、追加项不进本轮遍历的语义一致）
    for (auto &e : pending) { events.push_back(std::move(e)); }
}

void FocusManager::focus(EventTarget *target) {
    if (target == focused_) return;
    focused_ = target;
}

void FocusManager::blur() {
    if (!focused_) return;
    focused_ = nullptr;
}

// 程序化聚焦/失焦/Tab 遍历 ── 状态源与事件面统一收口于此：组件内部
// focus() 只置自身布尔（不触 onFocus 槽、不恢复键盘路由），三条路径
// （JS 导出、Tab 键、失活关浮层）都必须经 applyFocus/applyBlur。
FocusManager *FocusManager::lastConstructed_ = nullptr;

void FocusManager::applyFocus(EventTarget *target) {
    if (!target || !TargetLiveness::instance().isAlive(target)) return;
    if (!target->isEnabled()) return;    // disabled 目标不可程序化聚焦
    if (target == focused_) return;

    if (focused_) {
        DispatchEvent lost;
        lost.type = DispatchEvent::Type::FocusLost;
        lost.presetTarget = focused_;
        focused_->onEvent(lost);    // 基类引用直派（组件覆写声明在 protected 不碍）
    }
    focused_ = target;

    DispatchEvent gained;
    gained.type = DispatchEvent::Type::FocusGained;
    gained.presetTarget = target;
    target->onEvent(gained);

    // 焦点变化钩子（OSK 失焦自动收）与 process() 同链触发
    if (focusHook_) focusHook_(target);
}

void FocusManager::applyBlur() {
    if (!focused_) return;
    EventTarget *prev = focused_;
    focused_ = nullptr;

    DispatchEvent lost;
    lost.type = DispatchEvent::Type::FocusLost;
    lost.presetTarget = prev;
    prev->onEvent(lost);

    if (focusHook_) focusHook_(nullptr);
}

void FocusManager::pushFocus() {
    // 压入 current 快照（focused() 已做 L4 活性检查；无焦点压入空帧占位，
    // 保证"每次打开弹层压一帧、关闭弹一帧"的作用域严格配对）
    focusStack_.push_back(focused());
}

bool FocusManager::popFocus() {
    if (focusStack_.empty()) return false;
    EventTarget *saved = focusStack_.back();
    focusStack_.pop_back();
    // 归还目标存活且启用才恢复；目标已销毁（LazyList 行回收/树重建）或
    // disabled 时清空当前焦点，不把悬空/不可交互指针回填状态源
    if (saved && TargetLiveness::instance().isAlive(saved) && saved->isEnabled()) {
        applyFocus(saved);
        return true;
    }
    applyBlur();
    return false;
}

void FocusManager::cycleFocus(EventTarget *root, bool backward) {
    std::vector<EventTarget *> order;
    if (root) root->collectFocusables(order);    // 焦序契约在 EventTarget（View 覆写顺 z 序递归子级）
    if (order.empty()) return;

    EventTarget *cur = focused();
    if (!cur) {
        // 无焦点 → 前移从首起、后移从末起（与 DOM 遍历同构）
        applyFocus(backward ? order.back() : order.front());
        return;
    }
    auto it = std::find(order.begin(), order.end(), cur);
    if (it == order.end()) {
        // 焦点不在本子树可聚焦序内（浮层内等）→ 同"无焦点"口径
        applyFocus(backward ? order.back() : order.front());
        return;
    }
    const std::size_t idx = static_cast<std::size_t>(it - order.begin());
    const std::size_t next = backward ? (idx == 0 ? order.size() - 1 : idx - 1)
                                 : (idx + 1) % order.size();
    applyFocus(order[next]);
}

// ============================================================================
// EventDispatcher
// ============================================================================
bool EventDispatcher::dispatch(EventTarget *root, const DispatchEvent &event) {
    if (!root) return false;

    // ── 阶段①: 预设目标 (HoverEnter / HoverLeave) ──
    if (event.presetTarget) {
        // （TEMP DBG 已撤）
        if (fireOnTarget(event.presetTarget, event)) {
            // Tap 被最深目标消费 → 祖先链状态同步通知（非冒泡：祖先不再
            // 触发自身 Tap 处理；RadioGroup 等容器经此同步派生状态）
            if (event.type == DispatchEvent::Type::Tap) {
                for (EventTarget *v = event.presetTarget->parent(); v; v = v->parent()) {
                    v->onDescendantTapConsumed(event.presetTarget);
                }
            }
            return true;
        }
        // 点击/拖动/原始指针/键盘: 最深目标未消费 → 沿祖先链冒泡。
        // pan 冒泡是 JS 容器级 onPan 的前提——按下落在深层子级时祖先仍可
        // 接拖；KeyAction/KeyUp 冒泡让根收到聚焦控件未消费的全局快捷键
        //（CharInput 不冒泡，文本输入不触发全局钩子）；原始指针与 HoverMove
        // 冒泡支撑容器级 onPointer*/onHoverMove 观察面；组件消费即止。
        if (event.type == DispatchEvent::Type::Tap || event.type == DispatchEvent::Type::LongPress
            || event.type == DispatchEvent::Type::DoubleTap || event.type == DispatchEvent::Type::PanBegin
            || event.type == DispatchEvent::Type::PanMove || event.type == DispatchEvent::Type::PanEnd
            || event.type == DispatchEvent::Type::PinchBegin || event.type == DispatchEvent::Type::PinchMove
            || event.type == DispatchEvent::Type::PinchEnd || event.type == DispatchEvent::Type::RotateBegin
            || event.type == DispatchEvent::Type::RotateMove || event.type == DispatchEvent::Type::RotateEnd
            || event.type == DispatchEvent::Type::KeyAction || event.type == DispatchEvent::Type::KeyUp
            || event.type == DispatchEvent::Type::PointerDown || event.type == DispatchEvent::Type::PointerMove
            || event.type == DispatchEvent::Type::PointerUp || event.type == DispatchEvent::Type::PointerCancel
            || event.type == DispatchEvent::Type::HoverMove) {
            for (EventTarget *v = event.presetTarget->parent(); v; v = v->parent()) {
                if (fireOnTarget(v, event)) { return true; }
            }
        }
        // HoverLeave: 未消费 → 沿尾链逐级送 opt-in 容器（非冒泡语义：只送
        // 声明 catchesDescendantHoverLeave 者，链上不声明者直接退场不拦截）。
        // Expansion 头行悬停带等以 Move 状态转换合成 enter/leave 的容器，
        // 靠本口收"指针不经其子树逸出（折叠态出带/切窗）"的残态
        if (event.type == DispatchEvent::Type::HoverLeave) {
            for (EventTarget *v = event.presetTarget->parent(); v; v = v->parent()) {
                if (v->catchesDescendantHoverLeave() && fireOnTarget(v, event)) { return true; }
            }
        }
        return false;
    }

    // ── 阶段②: 滚轮事件 ──
    // hitTest + fireOnTarget + 滚动链：目标自身可滚则先消费；未完整消费
    // （到边界）沿祖先链继续——修复嵌套滚动内层到界外层死区
    if (event.type == DispatchEvent::Type::Scroll) {
        EventTarget *target = root->hitTest(Point{event.globalX, event.globalY});
        if (!target) return false;

        // 目标 onEvent 已消费（下拉菜单/时间滚轮等自持滚动的浮层）→ 不再
        // 走祖先滚动链：否则浮层滚轮同时滚动页面，浮层与锚点脱离
        //（View::onEvent 普通节点无 onWheel 恒 false，组件链路零变化）
        if (fireOnTarget(target, event)) return true;
        // onWheel 观察/消费槽冒泡：子级未消费（含无槽位）沿祖先链上探，
        // 任一祖先返回 true 即消费并阻断后续滚动（可用于自定义滚轮交互）
        for (EventTarget *v = target->parent(); v; v = v->parent()) {
            if (fireOnTarget(v, event)) return true;
        }

        // disabled 滚动容器不响应滚轮（且与 fireOnTarget 的 enabled 口径一致）：
        // 跳过禁用节点，继续沿祖先链寻找仍可滚的容器
        for (EventTarget *v = target; v; v = v->parent()) {
            if (!v->isEnabled()) continue;
            if (!v->scrollable()) continue;
            if (v->applyScroll(event.scrollX, event.scrollY, event.deltaMode)) break;    // 完整消费 → 停链
        }
        return true;
    }

    // ── 阶段③: 常规事件 (Tap/LongPress/Pointer/Key/Focus/Window) ──
    // hitTest → 目标阶段 → parent 冒泡
    EventTarget *target = root->hitTest(Point{event.globalX, event.globalY});
    if (!target) return false;

    // 目标阶段
    if (fireOnTarget(target, event)) return true;
    // 冒泡阶段
    for (EventTarget *v = target->parent(); v; v = v->parent()) {
        if (fireOnTarget(v, event)) return true;
    }
    return false;
}

bool EventDispatcher::fireOnTarget(EventTarget *target, const DispatchEvent &event) {
    if (!target || !target->isEnabled()) return false;    // disabled 子树不接收事件
    return target->onEvent(event);
}

// ============================================================================
// EventRouter
// ============================================================================
void EventRouter::feedRawEvent(const RawEvent &raw) {
    if (!rootTarget_) return;

    // ① 时间戳
    std::uint64_t ts = nowMs();

    // ② DPI 缩放 (仅 Pointer 事件)
    RawEvent scaled = raw;
    scaled.timestamp = ts;
    if (raw.device == RawEvent::Device::Mouse || raw.device == RawEvent::Device::Touch
        || raw.device == RawEvent::Device::Pen) {
        scaled.x = (raw.x - offsetX_) / scale_;
        scaled.y = (raw.y - offsetY_) / scale_;
        scaled.scrollX = raw.scrollX;
        scaled.scrollY = raw.scrollY;
    }

    // ③ 事件收集
    std::vector<DispatchEvent> events;

    switch (scaled.device) {
    case RawEvent::Device::Mouse:
    case RawEvent::Device::Touch:
    case RawEvent::Device::Pen: {
        // Down 必须先建 PointerState 条目，GestureRecognizer 才能缓存 pressTarget；
        // 否则首次按下的 PointerDown/Tap 无 presetTarget，在目标按下后被关闭时
        // （如 maskClosable 弹框）会穿透命中底层元素。
        if (scaled.action == RawEvent::Action::Down) {
            pointerTracker_.update(scaled);
            gestureRecognizer_.process(rootTarget_, pointerTracker_, scaled, events);
        } else {
            // Move/Up/Cancel：先识别手势（需在条目被 update 移除/更新前读取），再更新状态
            gestureRecognizer_.process(rootTarget_, pointerTracker_, scaled, events);
            pointerTracker_.update(scaled);
        }
        // 鼠标移动/按下：悬停链取最近 cursor 声明下发平台（形状未变不重复）
        if (scaled.device == RawEvent::Device::Mouse
            && (scaled.action == RawEvent::Action::Move || scaled.action == RawEvent::Action::Down)) {
            updateCursor();
        }
        break;
    }
    case RawEvent::Device::Keyboard: {
        // 键入→首帧延迟打点源：KeyDown/TextInput 一进来就记到达时刻
        // （在焦点判定/分发丢弃之前——无焦点的丢键不会有后续渲染帧，
        // 残留戳由渲染提交方的时效窗口一并丢弃）
        if (scaled.action == RawEvent::Action::KeyDown
            || scaled.action == RawEvent::Action::TextInput) {
            auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
            inputStampNs_.store(ns, std::memory_order_relaxed);
        }
        keyboardHandler_.process(scaled, events);
        // （TEMP DBG 已撤）
        // 键盘投递：无焦点时 KeyAction/KeyUp 投根（全局快捷键/抬起观察），
        // CharInput 仍丢弃（文本输入无落点不喂根）；ESC 显式查询优先于
        // 聚焦控件——自顶层浮层（LayerStack 图层）下探 acceptsEscape 消费者
        for (auto it = events.begin(); it != events.end();) {
            bool isKey = (it->type == DispatchEvent::Type::KeyAction || it->type == DispatchEvent::Type::KeyUp
                          || it->type == DispatchEvent::Type::CharInput);
            if (!isKey) { ++it; continue; }
            bool isEsc = (it->type == DispatchEvent::Type::KeyAction && it->keyCode == keyValue(Key::Escape));
            if (isEsc) {
                if (EventTarget *esc = rootTarget_->findEscapeConsumer()) {
                    it->presetTarget = esc;    // 浮层优先：即使焦点在别处也派发至消费者
                    ++it;
                    continue;
                }
            }
            // Tab 遍历：于聚焦控件预设之前拦截——Tab 不应落进输入框，而是
            // 在表单焦序上循环前/后移（Shift+Tab 后移）；遍历事件随即消磁。
            // 瞬态弹层（Dropdown 菜单 / DateTimePicker 面板）Tab 先走 ESC 同路
            // 关闭并归还焦点，再按当前作用域焦序前/后移；模态 LayerView 由
            // LayerStack::collectFocusables 收窄为层内焦序（焦点陷阱）
            if (it->type == DispatchEvent::Type::KeyAction && it->keyCode == keyValue(Key::Tab) && rootTarget_) {
                if (EventTarget *dismiss = rootTarget_->findTabDismissConsumer()) {
                    DispatchEvent closeEvt;
                    closeEvt.type = DispatchEvent::Type::KeyAction;
                    closeEvt.keyCode = keyValue(Key::Escape);
                    closeEvt.presetTarget = dismiss;
                    closeEvt.timestamp = ts;
                    dispatcher_.dispatch(rootTarget_, closeEvt);
                } else if (EventTarget *focused = focusManager_.focused(); focused && focused->consumesTabKey()) {
                    // 显式声明编辑态 Tab 消费的聚焦控件（CodeEditor/TextEditor）
                    // 先拿 KeyAction(Tab)；未消费再走焦序循环
                    DispatchEvent tabEvt = *it;
                    tabEvt.presetTarget = focused;
                    tabEvt.timestamp = ts;
                    if (focused->onEvent(tabEvt)) {
                        it = events.erase(it);
                        continue;
                    }
                }
                focusManager_.cycleFocus(rootTarget_, (it->modifiers & 0b10) != 0);    // bit1=Shift
                it = events.erase(it);
                continue;
            }
            if (EventTarget *focused = focusManager_.focused()) {
                it->presetTarget = focused;
                ++it;
                continue;
            }
            // 无焦点 KeyAction/KeyUp → 根（LayerStack 转发 base 树根槽位）；
            // CharInput 无焦点仍丢弃（无编辑器落点）
            if ((it->type == DispatchEvent::Type::KeyAction || it->type == DispatchEvent::Type::KeyUp)
                && rootTarget_) {
                it->presetTarget = rootTarget_;
                ++it;
                continue;
            }
            it = events.erase(it);    // 无焦点且非 ESC（或 ESC 无消费者）→ 丢弃
        }
        break;
    }
    case RawEvent::Device::Window: {
        // 窗口生命周期事件直接包装；失活感知不包装入队（见下）
        DispatchEvent winEvt;
        winEvt.timestamp = ts;
        bool emitWin = false;
        switch (scaled.action) {
        case RawEvent::Action::WindowClose:
            winEvt.type = DispatchEvent::Type::WindowClose;
            emitWin = true;
            break;
        case RawEvent::Action::WindowResize:
            winEvt.type = DispatchEvent::Type::WindowResize;
            winEvt.resizeWidth = scaled.width;
            winEvt.resizeHeight = scaled.height;
            emitWin = true;
            break;
        case RawEvent::Action::WindowPaint:
            winEvt.type = DispatchEvent::Type::WindowPaint;
            emitWin = true;
            break;
        case RawEvent::Action::WindowStateChanged:
            winEvt.type = DispatchEvent::Type::WindowStateChanged;
            winEvt.windowState = scaled.windowState;
            winEvt.presetTarget = rootTarget_;    // 根直投（同 feedWindowResize 口径）
            emitWin = true;
            break;
        case RawEvent::Action::WindowFocusOut: {
            // X9 失活感知：点其他应用/被系统面板夺前台时，悬留弹层（已注册
            // acceptsEscape 的 Dropdown 态/DateTimePicker 日历等）随失活关闭
            // ——复用 ESC 显式查询既有管线自顶层下探消费者，命中才合成
            // KeyAction{ESC}（浮层经 ESC 消费关自身），无消费者零扰动
            if (!rootTarget_) break;
            if (EventTarget *esc = rootTarget_->findEscapeConsumer()) {
                DispatchEvent escKey;
                escKey.type = DispatchEvent::Type::KeyAction;
                escKey.keyCode = keyValue(Key::Escape);
                escKey.presetTarget = esc;
                escKey.timestamp = ts;
                events.push_back(escKey);
            }
            break;
        }
        case RawEvent::Action::WindowFocusIn:
            break;    // 预留：恢复前台焦点态无需变更
        case RawEvent::Action::WindowBack:
            // 系统返回（Android 侧滑/BACK 合成）——根直投（同 StateChanged
            // 口径），JS 根声明 onBack 消费；无消费者 → 壳端走系统默认行为
            winEvt.type = DispatchEvent::Type::WindowBack;
            winEvt.presetTarget = rootTarget_;
            emitWin = true;
            break;
        default: return;    // 未知窗口事件, 跳过
        }
        if (emitWin) events.push_back(winEvt);
        break;
    }
    }

    // ④ 焦点管理
    focusManager_.process(events);

    // ⑤ 分发
    bool sawBack = false;
    bool backConsumed = false;
    for (auto &evt : events) {
        if (evt.propagationStopped) continue;
        // L4：presetTarget 已销毁（LazyList 出窗行等）→ 事件整体丢弃，
        // 不再派发到悬空指针
        if (evt.presetTarget && !TargetLiveness::instance().isAlive(evt.presetTarget)) continue;
        bool consumed = dispatcher_.dispatch(rootTarget_, evt);
        if (evt.type == DispatchEvent::Type::WindowBack) {
            sawBack = true;
            backConsumed = consumed;
        }
    }
    // 系统返回未被树消费 → 平台默认行为（Android 关 Activity 回桌面）
    if (sawBack && !backConsumed && backUnconsumed_) backUnconsumed_();
}

void EventRouter::feedWindowResize(int width, int height) {
    if (!rootTarget_) return;
    DispatchEvent evt;
    evt.timestamp = nowMs();
    evt.type = DispatchEvent::Type::WindowResize;
    evt.resizeWidth = width;
    evt.resizeHeight = height;
    evt.presetTarget = rootTarget_;    // 根直投（阶段①）：不 hitTest、不冒泡
    dispatcher_.dispatch(rootTarget_, evt);
}

// ============================================================================
// updateCursor — 悬停命中链解析指针形状（鼠标移动/按下后）
//
// 从最深 hover 目标沿 parent 链上溯，取第一个非 Default 的 cursorShape
// （子级覆盖祖先）；形状变化才回调平台，静止移动零重复下发。
// ============================================================================
void EventRouter::updateCursor() {
    if (!cursorHook_) return;
    // 拖拽中不更新 hoverTarget_，LazyList 等虚拟化容器出窗销毁旧行后，
    // 缓存的 hover 目标会悬空：先剪除死指针，上溯父链时再逐级活性校验
    //（否则 cursorShape() 虚调用访问已析构对象 → 鼠标拖动时崩溃）。
    gestureRecognizer_.pruneDeadHoverTarget();
    CursorShape shape = CursorShape::Default;
    for (EventTarget *t = gestureRecognizer_.hoverTarget(); t; t = t->parent()) {
        if (!TargetLiveness::instance().isAlive(t)) break;
        CursorShape c = t->cursorShape();
        if (c != CursorShape::Default) {
            shape = c;
            break;
        }
    }
    if (shape == lastCursor_) return;
    lastCursor_ = shape;
    cursorHook_(shape);
}

void EventRouter::poll() {
    if (!rootTarget_) return;

    std::vector<DispatchEvent> events;
    gestureRecognizer_.poll(rootTarget_, pointerTracker_, events);

    for (auto &evt : events) {
        // L4：同 feedRawEvent——悬空 presetTarget 事件丢弃
        if (evt.presetTarget && !TargetLiveness::instance().isAlive(evt.presetTarget)) continue;
        dispatcher_.dispatch(rootTarget_, evt);
    }
}

std::int64_t EventRouter::nextDelayMs() const {
    if (!rootTarget_) return -1;
    return gestureRecognizer_.nextDelayMs(pointerTracker_);
}

void EventRouter::reset() {
    pointerTracker_.reset();
    gestureRecognizer_.reset();
    keyboardHandler_.reset();    // 清代理对重组寄存器（树重建后不残留悬空半代理）
    focusManager_.reset();
    focusManager_.clearFocusStack();    // 整树 reset 清空弹层归还栈（resetForTreeRebuild 保留）
}

// ============================================================================
// resetForTreeRebuild — 树重建软复位（保留进行中的指针手势）
//
// 与 reset() 的区别仅在于 PointerTracker 与 pan 标志不清：
//   · 拖拽 Slider 等控件时每次回写 State 都会触发 rebuildTree，整表清空
//     会让按下状态在第一帧后蒸发 → 后续 Move 的 ps 为 null，既不识别 Pan
//     也不产生 HoverEnter/Leave，控件"拖一下就停在原地"，而单击（每次
//     重新 Down 建条目）始终正常。
//   · 指针条目里的 pressTarget 指向 reconcile 复用的节点（同址原位更新），
//     跨重建仍有效；未复用的节点由分发期 TargetLiveness 闸门丢弃其事件，
//     不会打到已析构对象。
// 清空的只有：悬空 hover 缓存、键盘半代理寄存器、焦点（调用方 restoreFocus）。
// ============================================================================
void EventRouter::resetForTreeRebuild(EventTarget *root) {
    if (root) {
        rootTarget_ = root;
        focusManager_.setRootTarget(root);
    }
    gestureRecognizer_.pruneDeadHoverTarget();
    keyboardHandler_.reset();
    focusManager_.reset();
}

// ============================================================================
// consumeInputStampNs — 取走最近键入时间戳（查询即清）
// ============================================================================
std::int64_t EventRouter::consumeInputStampNs() {
    return inputStampNs_.exchange(0, std::memory_order_relaxed);
}
// （全局键盘注入器 / 全局焦点钩子已退役：前者改 Keyboard 直取本树
//   EventRouter（kSvcEventRouter 槽），后者改 FocusManager 实例成员）
