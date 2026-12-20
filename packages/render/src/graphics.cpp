module;
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
#define _GLIBCXX_INCLUDE_NEXT_C_HEADERS 1
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）
#define _MM_MALLOC_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#define _CPUID_H_INCLUDED

#include <stdint.h>
#include <cassert>
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

module kwik.render.graphics;

import std;
import kwik.core.types;
import kwik.render.command;
import kwik.render.backend;
import kwik.render.command_buffer;
import kwik.render.text.types;
import kwik.render.text.pipeline;
import kwik.core.path;

// ════════════════════════════════════════════
// 构造 / 析构
// ════════════════════════════════════════════

Graphics::~Graphics() = default;

Graphics::Graphics(Graphics &&other) noexcept :
    // 成员声明序：sinkStack_ -> stateStack_ -> currentState_ -> recording_ ->
    // dirtyRectAccum_ -> baseScale_；新增成员必须同步搬移（移动赋值同口径）
    sinkStack_(std::move(other.sinkStack_)), stateStack_(std::move(other.stateStack_)),
    currentState_(other.currentState_), recording_(other.recording_),
    dirtyRectAccum_(other.dirtyRectAccum_), baseScale_(other.baseScale_) {
    other.sinkStack_.clear();
    other.stateStack_.clear();
    other.recording_ = false;
    other.dirtyRectAccum_ = nullptr;
    other.baseScale_ = 1.0f;
}

Graphics &Graphics::operator=(Graphics &&other) noexcept {
    if (this != &other) {
        sinkStack_ = std::move(other.sinkStack_);
        stateStack_ = std::move(other.stateStack_);
        currentState_ = other.currentState_;
        recording_ = other.recording_;
        dirtyRectAccum_ = other.dirtyRectAccum_;
        baseScale_ = other.baseScale_;
        other.sinkStack_.clear();
        other.stateStack_.clear();
        other.recording_ = false;
        other.dirtyRectAccum_ = nullptr;
        other.baseScale_ = 1.0f;
    }
    return *this;
}

// ════════════════════════════════════════════
// 帧管理（显式配对：beginFrame/endFrame）
// ════════════════════════════════════════════

void Graphics::beginFrame(bool /*structural*/) {
    recording_ = true;
    currentState_ = State{};
    stateStack_.clear();
    sinkStack_.clear();     // 防异常路径残留：帧首强制回空栈
}

void Graphics::endFrame() {
    // 平衡校验：帧会话结束时两个栈必须已空——漏配对（save 未 restore /
    // pushSink 未 popSink）在此当场暴露，不依赖调用纪律
    assert(stateStack_.empty() && "endFrame：stateStack_ 非空（save/restore 漏配对）");
    assert(sinkStack_.empty() && "endFrame：sinkStack_ 非空（pushSink/popSink 漏配对）");
    recording_ = false;
}

// ════════════════════════════════════════════
// 显示清单 sink（清单挂载阶段）
// View 编码自身清单期间 pushSink，命令落清单；栈空 = 无落笔目标
// （drawAll 之外不应有落笔，丢弃为防御行为）。分发逻辑仅此一处。
// ════════════════════════════════════════════

DisplayList *Graphics::sink() {
    return sinkStack_.empty() ? nullptr : sinkStack_.back();
}

void Graphics::pushSink(DisplayList *list) {
    if (!list) return;
    sinkStack_.push_back(list);
}

void Graphics::popSink() {
    if (!sinkStack_.empty()) sinkStack_.pop_back();
}

void Graphics::attachList(const std::shared_ptr<const DisplayList> &child) {
    if (!child) return;
    // 子级 bounds 已在其 encodeList 内换算到屏幕逻辑域（见彼处注释），
    // 挂接直接并集——此处若再经矩阵换算会对已换算值二次变换（滚动容器
    // 内产生平移错位 = 滚动边缘/切页残留），故保持零变换
    if (auto *s = sink()) s->appendSubtree(child);
}

void Graphics::setRenderScale(float s) {
    baseScale_ = s;
    scale(s, s);    // 与原 renderFrame 的 canvas.scale(S, S) 等价，仅多记录基准
}

void Graphics::appendCmd(DrawCommand cmd) {
    if (auto *s = sink()) s->append(std::move(cmd));
}

std::size_t Graphics::appendVerts(const AAVertex *v, std::size_t n) {
    if (auto *s = sink()) return s->appendVertices(v, n);
    return 0;
}

std::size_t Graphics::appendMeshVerts(const Vertex3D *v, std::size_t n) {
    if (auto *s = sink()) return s->appendMeshVertices(v, n);
    return 0;
}

// ════════════════════════════════════════════
// 状态管理 — save / restore
// ════════════════════════════════════════════

void Graphics::save() {
    // 状态栈维护是纯 CPU 行为，与 recording_（是否追加绘制命令）无关
    stateStack_.push_back(currentState_);
    currentState_.pushes = 0;
}

void Graphics::restore() {
    if (recording_) {
        // 清算本域未配对的 clip → 生成 PopClip 命令
        // （前缀减：后缀版在 pushes==0 时会把计数打到 -1，后续 clip 对漏弹一次 PopClip）
        while (currentState_.pushes > 0) {
            appendCmd(PopClipCmd{});
            --currentState_.pushes;
        }
    }
    if (!stateStack_.empty()) {
        currentState_ = stateStack_.back();
        stateStack_.pop_back();
    }
}

// ════════════════════════════════════════════
// 变换（矩阵合成）
// ════════════════════════════════════════════

void Graphics::translate(float dx, float dy) {
    // M = M * T(dx,dy)
    currentState_.m.m02 += currentState_.m.m00 * dx + currentState_.m.m01 * dy;
    currentState_.m.m12 += currentState_.m.m10 * dx + currentState_.m.m11 * dy;
}

void Graphics::scale(float sx, float sy) {
    // M = M * S(sx, sy)：平移分量 m02/m12 保持不变
    currentState_.m.m00 *= sx;
    currentState_.m.m01 *= sy;
    currentState_.m.m10 *= sx;
    currentState_.m.m11 *= sy;
}

void Graphics::rotate(float angleDeg) {
    // M = M * R(angle)（绕当前原点；绕中心由 View 组合 translate(cx,cy)..translate(-cx,-cy)）
    float a = angleDeg * (std::acos(-1.0f) / 180.0f);
    float c = std::cos(a), s = std::sin(a);
    float n00 = currentState_.m.m00 * c - currentState_.m.m01 * s;
    float n01 = currentState_.m.m00 * s + currentState_.m.m01 * c;
    float n10 = currentState_.m.m10 * c - currentState_.m.m11 * s;
    float n11 = currentState_.m.m10 * s + currentState_.m.m11 * c;
    currentState_.m.m00 = n00;
    currentState_.m.m01 = n01;
    currentState_.m.m10 = n10;
    currentState_.m.m11 = n11;
}

void Graphics::setOpacity(float opacity) {
    currentState_.opacity = std::clamp(opacity, 0.0f, 1.0f);
}

// ════════════════════════════════════════════
// 裁剪（状态命令）
// ════════════════════════════════════════════
void Graphics::clipRoundedRect(const Rect &rect, float radius) {
    if (!recording_) return;
    // rect(逻辑) + 矩阵(给 stencil 掩码) + transformRect(rect)(物理 AABB, 给 scissor)
    appendCmd(PushClipCmd{rect, radius, currentState_.m, transformRect(rect)});
    currentState_.pushes++;
}

void Graphics::resetClip() {
    if (!recording_ || currentState_.pushes <= 0) return;
    appendCmd(PopClipCmd{});
    currentState_.pushes--;
}

// ════════════════════════════════════════════
// 内容录制域（View::draw 的 begin/end）
// ════════════════════════════════════════════

// ════════════════════════════════════════════
// 清屏
// ════════════════════════════════════════════

void Graphics::clear(const Color &color) {
    if (!recording_) return;
    appendCmd(ClearCmd{color});
}

void Graphics::clearRectArea(const Rect &rect) {
    if (!recording_) return;
    // 清除区域须用物理坐标（transformRect AABB）+ 单位矩阵
    appendCmd(FillRectCmd{transformRect(rect), Color::transparent(), BlendMode::SrcCopy, Transform2D{}});
}

// ════════════════════════════════════════════
// 绘制（逻辑坐标 + 矩阵）
// ════════════════════════════════════════════

void Graphics::drawRect(const Rect &rect, const Color &color) {
    if (!recording_) return;
    appendCmd(FillRectCmd{rect, applyOpacity(color), BlendMode::SrcOver, currentState_.m});
}

void Graphics::drawRoundedRect(const Rect &rect, float radius, const Color &color) {
    if (!recording_) return;
    appendCmd(FillRoundedRectCmd{rect, radius, applyOpacity(color), Gradient{}, currentState_.m});
}

void Graphics::drawRoundedRectGradient(const Rect &rect, float radius, const Gradient &gradient) {
    if (!recording_) return;
    // 把渐变方向/角度换算为相对 rect 左上的具体坐标（本地逻辑坐标）：
    Gradient g = gradient;
    if (g.type == GradientType::Linear) {
        // CSS 角度语义：0°=向上, 90°=向右, 180°=向下；色带从 color0(起点) → color1(终点)
        constexpr float kPi = 3.14159265358979f;
        const float rad = g.angleDeg * (kPi / 180.0f);
        const float dx = std::sin(rad), dy = -std::cos(rad);
        // L 取 max(w,h)，保证渐变线两端落在矩形对角线之外，任意角度均完全覆盖
        const float L = std::max(rect.width, rect.height);
        g.x0 = rect.width * 0.5f - dx * L;    // 起点（相对 rect 左上）
        g.y0 = rect.height * 0.5f - dy * L;
        g.x1 = rect.width * 0.5f + dx * L;    // 终点
        g.y1 = rect.height * 0.5f + dy * L;
    } else if (g.type == GradientType::Radial) {
        // 中心辐射，半径 = 对角线一半（cover）
        g.x0 = rect.width * 0.5f;
        g.y0 = rect.height * 0.5f;
        g.x1 = std::hypot(rect.width, rect.height) * 0.5f;
        g.y1 = 0.0f;
    }
    // 两色都烘焙当前 opacity（cmd.color 字段承载 color0，shader 里 fillColor=color0）
    g.color1 = applyOpacity(g.color1);
    appendCmd(FillRoundedRectCmd{rect, radius, applyOpacity(g.color0), g, currentState_.m});
}

void Graphics::drawSegment(float ax, float ay, float bx, float by, float halfW, const Color &color) {
    if (!recording_) return;
    appendCmd(DrawSegmentCmd{ax, ay, bx, by, halfW, applyOpacity(color), currentState_.m});
}

void Graphics::drawRoundedRectStroke(const Rect &rect, float radius, const Color &color, float strokeWidth) {
    if (!recording_) return;
    appendCmd(StrokeRoundedRectCmd{rect, radius, applyOpacity(color), strokeWidth, currentState_.m});
}

void Graphics::drawShadow(const Rect &rect, float radius, const Shadow &shadow) {
    if (!recording_) return;
    appendCmd(DrawShadowCmd{rect, radius, shadow, currentState_.m});
}

// ════════════════════════════════════════════
// 文字
// ════════════════════════════════════════════

void Graphics::drawTextCached(const std::vector<ShapedGlyph> &glyphs, const Color &color) {
    if (glyphs.empty() || !recording_) return;
    for (auto &g : glyphs) {
        DrawGlyphCmd cmd{g.fontId,
                         g.glyphIndex,
                         g.x,
                         g.y,
                         g.width,
                         g.height,    // 逻辑坐标，不再烘焙
                         g.uvLeft,
                         g.uvTop,
                         g.uvRight,
                         g.uvBottom,
                         applyOpacity(color),
                         static_cast<float>(g.pageIndex),
                         currentState_.m};    // 矩阵
        appendCmd(cmd);
    }
}

// ════════════════════════════════════════════
// 图像
// ════════════════════════════════════════════

void Graphics::drawImage(std::uint32_t textureId, const Rect &rect, float opacity, float cornerRadius) {
    if (!recording_) return;
    appendCmd(DrawImageCmd{textureId, rect, opacity, cornerRadius, currentState_.m});
}

void Graphics::drawImageUv(std::uint32_t textureId, const Rect &rect, float u0, float v0, float u1, float v1,
                           float opacity, float cornerRadius) {
    if (!recording_) return;
    DrawImageCmd cmd{textureId, rect, opacity, cornerRadius, currentState_.m};
    cmd.uvU0 = u0;
    cmd.uvV0 = v0;
    cmd.uvU1 = u1;
    cmd.uvV1 = v1;
    appendCmd(std::move(cmd));
}

// ════════════════════════════════════════════
// 路径（三角剖分 → FillTriangles / StrokeTriangles）
// ════════════════════════════════════════════

std::vector<AAVertex> Graphics::trianglesToVerts(const std::vector<Triangle> &triangles) const {
    if (triangles.empty()) return {};
    const auto &m = currentState_.m;
    const float sc = std::sqrt(m.m00 * m.m00 + m.m10 * m.m10);
    std::vector<AAVertex> verts(triangles.size() * 3);
    std::uint32_t i = 0;
    for (const auto &t : triangles) {
        float e1x = t.p1.x - t.p0.x, e1y = t.p1.y - t.p0.y;
        float e2x = t.p2.x - t.p0.x, e2y = t.p2.y - t.p0.y;
        float twiceArea = std::abs(e1x * e2y - e1y * e2x);
        float h0 = 0, h1 = 0, h2 = 0;
        float l0 = std::hypot(t.p2.x - t.p1.x, t.p2.y - t.p1.y);
        float l1 = std::hypot(t.p0.x - t.p2.x, t.p0.y - t.p2.y);
        float l2 = std::hypot(t.p1.x - t.p0.x, t.p1.y - t.p0.y);
        if (l0 > 1e-6f) h0 = sc * twiceArea / l0;
        if (l1 > 1e-6f) h1 = sc * twiceArea / l1;
        if (l2 > 1e-6f) h2 = sc * twiceArea / l2;
        float mask = static_cast<float>(t.edgeMask);
        verts[i++] = {{t.p0.x, t.p0.y}, mask, h0, h1, h2};
        verts[i++] = {{t.p1.x, t.p1.y}, mask, h0, h1, h2};
        verts[i++] = {{t.p2.x, t.p2.y}, mask, h0, h1, h2};
    }
    return verts;
}

void Graphics::fillPath(const Path &path, const Color &color) {
    if (!recording_) return;
    // 矩阵缩放因子：AA 的 dist=λ·h 需物理像素，h 乘缩放（旋转保距不影响）
    const auto &m = currentState_.m;
    float sc = std::sqrt(m.m00 * m.m00 + m.m10 * m.m10);
    // AA 外扩 1 物理像素（逻辑 = 1/sc）：栅格化只覆盖像素中心在形内的片元，
    // 不外扩时 AA 过渡带被裁成仅形内半带（放大后边缘锯齿的根因）；
    // shader 端 dist -= flag*1.0 减回
    auto triangles = triangulateFill(path, sc > 1e-4f ? 1.0f / sc : 1.0f);
    if (triangles.empty()) return;
    auto verts = trianglesToVerts(triangles);
    std::size_t off = appendVerts(verts.data(), verts.size());
    appendCmd(
        FillTrianglesCmd{off, (std::uint32_t)verts.size(), applyOpacity(color), BlendMode::SrcOver, currentState_.m});
}

std::vector<AAVertex> Graphics::strokeVerts(const Path &path, float lineWidth) {
    auto triangles = triangulateStroke(path, lineWidth);
    return trianglesToVerts(triangles);
}

void Graphics::drawPolyline(const std::vector<Vec2> &points, float lineWidth, const Color &color) {
    if (!recording_ || points.size() < 2 || !(lineWidth > 0.0f)) return;
    Path path;
    path.moveTo(points[0].x, points[0].y);
    for (std::size_t i = 1; i < points.size(); ++i) path.lineTo(points[i].x, points[i].y);
    auto verts = strokeVerts(path, lineWidth);
    if (verts.empty()) return;
    std::size_t off = appendVerts(verts.data(), verts.size());
    appendCmd(
        FillTrianglesCmd{off, (std::uint32_t)verts.size(), applyOpacity(color), BlendMode::SrcOver, currentState_.m});
}

void Graphics::fillTriangleList(const std::vector<Triangle> &triangles, const Color &color) {
    if (!recording_ || triangles.empty()) return;
    auto verts = trianglesToVerts(triangles);
    if (verts.empty()) return;
    std::size_t off = appendVerts(verts.data(), verts.size());
    appendCmd(
        FillTrianglesCmd{off, (std::uint32_t)verts.size(), applyOpacity(color), BlendMode::SrcOver, currentState_.m});
}

void Graphics::strokePath(const Path &path, const Color &color, float lineWidth) {
    if (!recording_) return;
    float halfW = lineWidth * 0.5f;
    if (halfW <= 0.0f) return;
    // 逐段 SDF 胶囊（与 chart 折线 / drawSegment 同管线）：fragment 级像素精确
    // AA、关节圆头自然补角——替代旧「逐段矩形条带 + CPU 三角化 AA」管线的
    // 弧线/斜线锯齿与粗线拐角楔形缺口（内部 join 从未实现）。
    // 注：drawSegment 内部已 applyOpacity，这里传原始色。
    // 已知语义：端帽/关节为圆头（同 chart）；半透明描边在关节圆头重叠处
    // 会有轻微加深（不透明色无此现象）。
    for (auto &contour : path.contours()) {
        auto &pts = contour.points;
        std::size_t n = pts.size();
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const Vec2 &a = pts[i];
            const Vec2 &b = pts[i + 1];
            float dx = b.x - a.x, dy = b.y - a.y;
            if (dx * dx + dy * dy < 1e-12f) continue;    // 零长段（整圆首尾重复点）
            drawSegment(a.x, a.y, b.x, b.y, halfW, color);
        }
        // 闭合轮廓补首尾段（closePath 只打标志不追加重复点）
        if (contour.closed && n >= 2) {
            const Vec2 &a = pts.back();
            const Vec2 &b = pts.front();
            float dx = b.x - a.x, dy = b.y - a.y;
            if (dx * dx + dy * dy >= 1e-12f) drawSegment(a.x, a.y, b.x, b.y, halfW, color);
        }
    }
}

void Graphics::strokeArc(float cx, float cy, float r, float a0, float a1, float width, const Color &color0,
                         const Color &color1) {
    if (!recording_) return;
    if (r <= 0.0f || width <= 0.0f) return;

    // 单条连续高密度弧：Path::arc 密度 ≈1.5 采样/弧度（r≈80 时弦长 ~0.7px，视觉平滑）
    Path path;
    path.arc(cx, cy, r, a0, a1, false);
    auto verts = strokeVerts(path, width);
    if (verts.empty()) return;

    // 圆心/角度以本地逻辑坐标传给 shader，随矩阵一起作用于顶点 → 渐变与纯色变换一致
    // 两端颜色均烘焙透明度，渐变中间 alpha 由 shader 插值（lerp 语义）
    std::size_t off = appendVerts(verts.data(), verts.size());
    appendCmd(StrokeArcCmd{off, (std::uint32_t)verts.size(), applyOpacity(color0), cx, cy, a0, a1, applyOpacity(color1),
                             currentState_.m});
}

void Graphics::fillRing(float cx, float cy, float midR, float halfW, float a0, float a1, const Color &color0,
                        const Color &color1, bool roundCap) {
    if (!recording_) return;
    if (midR <= 0.0f || halfW <= 0.0f) return;

    // quad 外扩：覆盖 fragment SDF 的 AA 过渡带（约 2 物理像素，随矩阵缩放折算到本地坐标）
    const auto &m = currentState_.m;
    float sc = std::sqrt(m.m00 * m.m00 + m.m10 * m.m10);
    float pad = (sc > 1e-6f) ? 2.0f / sc : 2.0f;

    appendCmd(FillRingCmd{cx, cy, midR, halfW, a0, a1, roundCap, pad, applyOpacity(color0), applyOpacity(color1),
                            currentState_.m});
}

void Graphics::drawMesh(const std::vector<Vertex3D> &vertices, const float mvp[16], const Color &color,
                        const float lightDir[3], const Rect &viewport, std::uint32_t textureId) {
    if (!recording_) return;
    if (vertices.empty()) return;
    std::size_t off = appendMeshVerts(vertices.data(), vertices.size());
    DrawMeshCmd cmd{off, static_cast<std::uint32_t>(vertices.size())};
    memcpy(cmd.mvp, mvp, sizeof(cmd.mvp));
    cmd.color = applyOpacity(color);
    cmd.lightDir[0] = lightDir[0];
    cmd.lightDir[1] = lightDir[1];
    cmd.lightDir[2] = lightDir[2];
    cmd.viewport = transformRect(viewport);    // mesh 走对象空间 MVP + 视口，阶段 2 不做 2D rotate
    cmd.textureId = textureId;                 // 材质贴图（0 = 纯色路径）
    appendCmd(cmd);
}

// ════════════════════════════════════════════
// 工具
// ════════════════════════════════════════════

Rect Graphics::transformRectAABB(const Rect &rect) const {
    // 变换矩形 4 角，取 AABB（浮点原始值，不取整）
    const auto &m = currentState_.m;
    float x0 = m.m00 * rect.x + m.m01 * rect.y + m.m02;
    float y0 = m.m10 * rect.x + m.m11 * rect.y + m.m12;
    float x1 = m.m00 * (rect.x + rect.width) + m.m01 * rect.y + m.m02;
    float y1 = m.m10 * (rect.x + rect.width) + m.m11 * rect.y + m.m12;
    float x2 = m.m00 * rect.x + m.m01 * (rect.y + rect.height) + m.m02;
    float y2 = m.m10 * rect.x + m.m11 * (rect.y + rect.height) + m.m12;
    float x3 = m.m00 * (rect.x + rect.width) + m.m01 * (rect.y + rect.height) + m.m02;
    float y3 = m.m10 * (rect.x + rect.width) + m.m11 * (rect.y + rect.height) + m.m12;
    float minx = std::min({x0, x1, x2, x3}), maxx = std::max({x0, x1, x2, x3});
    float miny = std::min({y0, y1, y2, y3}), maxy = std::max({y0, y1, y2, y3});
    return {minx, miny, maxx - minx, maxy - miny};
}

Rect Graphics::transformRect(const Rect &rect) const {
    // 原语义不变（clip/clearRectArea 等继续用）：四舍五入对齐整数像素
    Rect a = transformRectAABB(rect);
    return {std::round(a.x), std::round(a.y), std::round(a.width), std::round(a.height)};
}

Color Graphics::applyOpacity(const Color &color) const {
    Color result = color;
    result.a = static_cast<std::uint8_t>(color.a * currentState_.opacity);
    return result;
}

void Graphics::beginBackdropBlur(const Rect &frame, float radius, float cornerRadius, float refraction,
                                 float specular) {
    if (!recording_) return;
    // 外扩边距 = ceil(3σ)：blur 核支持域（防边缘截断），同时作为折射采样的余量上限
    float m = std::ceil(radius * 3.0f);
    Rect expanded{frame.x - m, frame.y - m, frame.width + 2.0f * m, frame.height + 2.0f * m};
    const Transform2D &t = currentState_.m;
    float s = std::sqrt(std::abs(t.m00 * t.m11 - t.m01 * t.m10));    // |det|^0.5（等比缩放）
    appendCmd(BackdropBlurCmd{
        .rect = frame,
        .captureBox = transformRect(expanded),
        .radius = radius,
        .cornerRadius = cornerRadius,
        .refraction = std::min(refraction, m),
        .specular = std::clamp(specular, 0.0f, 1.0f),
        .scale = s,
        .t = t,
    });
}