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

#include <hb.h>
#include <hb-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H

module kwik.render.text.shaper;

import std;
import kwik.core.types;
import kwik.render.text.types;
import kwik.render.text.font.manager; // FontManager + FreeTypeTextFace

// ═══════════════════════════════════════════════════════════════════════════
// HarfBuzz 线程局部 buffer（避免重复创建）
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 获取线程局部的 HarfBuzz buffer
 * @return hb_buffer_t*（已 reset，可直接 add_utf8）
 *
 * 每个线程首次调用时创建，后续复用并 reset，
 * 避免每次排版时重复分配/释放。
 */
static hb_buffer_t *getHbBuffer() {
    thread_local hb_buffer_t *buf = nullptr;
    if (!buf) {
        buf = hb_buffer_create();
    } else {
        hb_buffer_reset(buf);
    }
    return buf;
}

// ═══════════════════════════════════════════════════════════════════════════
// 构造
// ═══════════════════════════════════════════════════════════════════════════

TextShaper::TextShaper(FontManager &fontManager) : fontManager_(fontManager) {}

// ═══════════════════════════════════════════════════════════════════════════
// 禁则字符集（简表，D3 断行用；shaper 按码点打标，layout 按标回溯）
//   行首禁则：闭标点类（句读/收引号/收括号/中点/省略破折），不可居行首
//   行尾禁则：开括号类（开引号/开括号），不可居行尾
// ═══════════════════════════════════════════════════════════════════════════
static bool isKinsokuNoLineStart(std::uint32_t cp) {
    switch (cp) {
    case 0x3001: case 0x3002:                                                // 、。
    case 0xFF01: case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B: case 0xFF1F:    // ！，．：；？
    case 0xFF09: case 0xFF5D: case 0xFF3D:                                   // ）｝】
    case 0x3011: case 0x3015: case 0x3017:                                   // 】〕〉
    case 0x300B: case 0x300D: case 0x300F:                                   // 》」』
    case 0x00B7: case 0x30FB: case 0x2026: case 0x2014: case 0xFF5E:         // ·・…—～
    case '!': case '?': case ',': case '.': case ';': case ':': case ')': case ']': case '}':
        return true;
    default:
        return false;
    }
}
static bool isKinsokuNoLineEnd(std::uint32_t cp) {
    switch (cp) {
    case 0xFF08: case 0xFF3B: case 0xFF5B:                                   // （［｛
    case 0x3010: case 0x3014: case 0x3008: case 0x300A: case 0x300C: case 0x300E:    // 【〔〈《「『
    case '(': case '[': case '{':
        return true;
    default:
        return false;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// shapeText — 完整排版字形序列
// ═══════════════════════════════════════════════════════════════════════════

auto TextShaper::shapeText(FontId fontId, const char *text, float fontSize, float dpiScale, bool italic)
    -> std::vector<ShapedGlyph> {
    std::vector<ShapedGlyph> result;

    auto *face = fontManager_.getFace(fontId);
    if (!face || !text || !text[0]) { return result; }

    auto *primaryFaceObj = static_cast<FreeTypeTextFace *>(face);
    auto *ftFace = primaryFaceObj->ftFace();
    if (!ftFace) { return result; }
    // 保存主字体 ascender，回落字体字形需对齐主字体基线
    const float pixelSize = std::round(fontSize * dpiScale);

    // ── 设定 HarfBuzz 缩放 + FreeType 像素尺寸 + 排版 ──
    // 共享 face 的 FT_Face / hb_font 状态（像素尺寸、变换、scale）非线程安全：
    // 与渲染线程栅格化共用 face 互斥锁；本段只锁主字面，循环内逐字面短锁，
    // 避免跨字面持锁死锁。HarfBuzz 结果缓冲线程局部，解锁后读取安全。
    auto *buf = getHbBuffer();
    hb_buffer_add_utf8(buf, text, -1, 0, -1);
    hb_buffer_guess_segment_properties(buf);
    float primaryAscender = 0.0f;
    {
        std::lock_guard<std::recursive_mutex> lock(primaryFaceObj->mutex());
        FT_Set_Pixel_Sizes(ftFace, 0, (FT_UInt)pixelSize);
        // 主字体 ascender 必须与 hb_shape 同一像素尺寸下读取（供回落基线校正）
        primaryAscender = static_cast<float>(ftFace->size->metrics.ascender) / 64.0f;
        hb_font_set_scale(face->harfbuzzFont(), static_cast<int>(pixelSize * 64.0f),
                          static_cast<int>(pixelSize * 64.0f));
        hb_shape(face->harfbuzzFont(), buf, nullptr, 0);
    }

    // ── 遍历排版结果 ──
    unsigned int glyphCount = 0;
    auto *glyphInfo = hb_buffer_get_glyph_infos(buf, &glyphCount);
    auto *glyphPos = hb_buffer_get_glyph_positions(buf, &glyphCount);

    float cursorX = 0.0f, cursorY = 0.0f;
    // ── Helper: 从 UTF-8 提取单个 Unicode 码点 ──
    auto decodeUtf8Cp = [](const char *s, int offset) -> std::uint32_t {
        const unsigned char *p = (const unsigned char *)s + offset;
        if ((*p & 0x80) == 0) return *p;
        if ((*p & 0xE0) == 0xC0) return ((*p & 0x1Fu) << 6) | (p[1] & 0x3Fu);
        if ((*p & 0xF0) == 0xE0) return ((*p & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
        return ((*p & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
    };
    // ── Helper: 码点的 UTF-8 字节长（按首字节；调用方保证 offset 落在码点首） ──
    auto decodeUtf8Len = [](const char *s, int offset) -> std::uint8_t {
        unsigned char c = (unsigned char)s[offset];
        if ((c & 0x80) == 0) return 1;
        if ((c & 0xE0) == 0xC0) return 2;
        if ((c & 0xF0) == 0xE0) return 3;
        return 4;
    };

    for (unsigned int i = 0; i < glyphCount; i++) {
        const std::uint32_t gid = glyphInfo[i].codepoint;
        const float xOff = static_cast<float>(glyphPos[i].x_offset) / 64.0f;
        const float yOff = static_cast<float>(glyphPos[i].y_offset) / 64.0f;
        const float xAdv = static_cast<float>(glyphPos[i].x_advance) / 64.0f;

        // ── \n / \r 换行符检测（按源码点判定，不看 gid）────────────
        // 旧实现门槛是 gid==0（假定字体把 LF 映射为 notdef / 丢弃字形）——
        // 实测 NotoSansSC（本仓库唯一内置字体）把 U+000A/U+000D 都映射成
        // 非 notdef 的空字形（gid 1，走行 ~3.6px），旧门槛永不命中，
        // isNewline 全军覆没：单 Text 多行文本塌成一段软断行段落。
        // cluster 始终还原源码点，按它判定对任意 cmap 映射都成立。
        //
        //   \n → 发 isNewline 标记字形（advance 0，渲染管线跳过、不占宽）
        //   \r → 直接吞掉（CRLF 由随后的 \n 断行；孤立 CR 无渲染语义，
        //        旧实现里它是带步进的空字形，白白占横向空间）
        if (glyphInfo[i].cluster < std::numeric_limits<std::uint32_t>::max()) {
            std::uint32_t cp = decodeUtf8Cp(text, (int)glyphInfo[i].cluster);
            if (cp == '\n' || cp == '\r') {
                if (cp == '\n') {
                    ShapedGlyph sg;
                    sg.fontId = fontId;
                    sg.cluster = glyphInfo[i].cluster;
                    sg.numBytes = 1;    // \n 恒 1 字节
                    sg.fontSize = fontSize;    // 空行行高按标准行高算，须携带字号
                    sg.isNewline = true;
                    sg.advanceX = 0;
                    result.push_back(sg);
                }
                continue;
            }
        }

        FontId activeFont = fontId;
        std::uint32_t activeGid = gid;

        // 字体回退: 主字体缺少该字形 → 查询 fallback 字体
        if (gid == 0 && glyphInfo[i].cluster < std::numeric_limits<std::uint32_t>::max()) {
            std::uint32_t cp = decodeUtf8Cp(text, (int)glyphInfo[i].cluster);
            FontId fbFont = fontManager_.resolveForCodepoint(fontId, cp);
            if (fbFont != fontId && fbFont != kInvalidFontId) {
                auto *fbFace = fontManager_.getFace(fbFont);
                if (fbFace) {
                    auto *fbFaceObj = static_cast<FreeTypeTextFace *>(fbFace);
                    auto *fbFt = fbFaceObj->ftFace();
                    if (fbFt) {
                        // cmap 查询同属共享 FT_Face 状态：单独短锁（不跨字面持锁）
                        FT_UInt fbGid = 0;
                        {
                            std::lock_guard<std::recursive_mutex> lock(fbFaceObj->mutex());
                            fbGid = FT_Get_Char_Index(fbFt, cp);
                        }
                        if (fbGid != 0) {
                            activeFont = fbFont;
                            activeGid = fbGid;
                        }
                    }
                }
            }
        }

        if (activeGid == 0) {
            cursorX += xAdv;
            continue;
        }

        face = fontManager_.getFace(activeFont);
        if (!face) {
            cursorX += xAdv;
            continue;
        }
        auto *activeFaceObj = static_cast<FreeTypeTextFace *>(face);
        auto *ftFace = activeFaceObj->ftFace();
        if (!ftFace) {
            cursorX += xAdv;
            continue;
        }

        // 用回退字体时需重新设定像素尺寸；每次读取度量持所属 face 锁，
        // 与渲染线程栅格化互斥（像素尺寸/变换/字形槽均共享）。
        float baselineAdjust = 0.0f;
        float advPhysical = xAdv;
        float inkBearingX = 0.0f;
        float inkW = 0.0f;
        float inkH = 0.0f;
        float inkBearingY = 0.0f;
        {
            std::lock_guard<std::recursive_mutex> lock(activeFaceObj->mutex());
            FT_Set_Pixel_Sizes(ftFace, 0, (FT_UInt)pixelSize);
            if (activeFont != fontId) {
                // 回落字体的基线偏移量 = 主字体 ascender - 回落字体 ascender
                float fbAscender = static_cast<float>(ftFace->size->metrics.ascender) / 64.0f;
                baselineAdjust = primaryAscender - fbAscender;
            }
            FT_Load_Glyph(ftFace, activeGid, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT);
            inkBearingX = static_cast<float>(ftFace->glyph->metrics.horiBearingX) / 64.0f;
            inkW = static_cast<float>(ftFace->glyph->metrics.width) / 64.0f;
            inkH = static_cast<float>(ftFace->glyph->metrics.height) / 64.0f;
            inkBearingY = static_cast<float>(ftFace->glyph->metrics.horiBearingY) / 64.0f;
            // D1：回退字形 advance 用回退字体真实度量——主字体 hb_shape 对缺字
            // 字形给出的是 notdef 步进，emoji/缺字字符宽度会错（过宽/过窄/重叠）
            if (activeFont != fontId) {
                advPhysical = static_cast<float>(ftFace->glyph->metrics.horiAdvance) / 64.0f;
            }
        }

        // float scaleToLogical = fontSize / pixelSize;
        float scaleToLogical = 1.0f / dpiScale;    // 统一到物理 1:1 网格(旧 1.0833 → 1.046)
        // 伪斜体解析校正：栅格化用剪切变换（TextCache），但 FreeType 的
        // metrics 在 transform 后不更新（源码 ftobjs.c：只变换 outline/bitmap/
        // advance 矢量）——这里按同一剪切解析推出 ink 左缘与宽度：
        //   x' = x + s·y → xMin' = xMin + s·yMin（yMin<0 左移）、宽' = 宽 + s·高
        // quad 定位/尺寸与图集剪切位图才一致；advance 不校正（x 分量不变）
        if (italic) {
            constexpr float kShear = 0.2126f;    // tan 12°，与 TextCache::rasterizeGlyph 同值
            float yMin = inkBearingY - inkH;
            inkBearingX += kShear * yMin;
            inkW += kShear * inkH;
        }
        ShapedGlyph sg;
        sg.fontId = activeFont;
        sg.glyphIndex = activeGid;
        sg.fontSize = fontSize;
        sg.x = (cursorX + xOff + inkBearingX) * scaleToLogical;
        sg.y = (cursorY + yOff - inkBearingY + baselineAdjust) * scaleToLogical;
        // 墨迹顶到基线的逻辑距离（烘焙前 y 的相反数）：TextLayout 预烘焙后 y 变
        // "相对行顶"，跨行/跨 run 重锚基线的消费方（TextView 行内共享基线）
        // 用 bearingY 直接反推，不再依赖烘焙前语义
        sg.bearingY = -sg.y;
        sg.advanceX = advPhysical * scaleToLogical;
        sg.width = inkW * scaleToLogical;
        sg.height = inkH * scaleToLogical;
        sg.cluster = glyphInfo[i].cluster;
        // 码点字节长 + 禁则标记（断行回溯/修剪的判定数据，见 text_layout）
        {
            std::uint32_t cp = decodeUtf8Cp(text, (int)glyphInfo[i].cluster);
            sg.numBytes = decodeUtf8Len(text, (int)glyphInfo[i].cluster);
            sg.isSpace = (cp == 0x20 || cp == 0x3000);
            sg.noLineStart = isKinsokuNoLineStart(cp);
            sg.noLineEnd = isKinsokuNoLineEnd(cp);
        }
        result.push_back(sg);
        cursorX += advPhysical;
    }

    return result;
}