#ifndef KWIK_RENDER_TEXT_TEXT_FONT_MANAGER_H
#define KWIK_RENDER_TEXT_TEXT_FONT_MANAGER_H
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）

#include <ft2build.h>
#include FT_FREETYPE_H


#include "kwik/std_umbrella.h"
#include "kwik/core/types.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_face.h"

    /**
     * @brief 字体管理器
     *
     * 职责:
     *   1. 管理多个 TextFace (通过 FontId 索引)
     *   2. 字体回退链 (fallback)
     *   3. 字体路径解析 + 度量
     *
     * 注意: 位图栅格化与缓存已移至 TextCache。
     *       HarfBuzz 排版已移至 TextShaper。
     */
    class FontManager {
    public:
        FontManager();
        ~FontManager();
        FontManager(const FontManager&) = delete;
        FontManager& operator=(const FontManager&) = delete;

        // ═══════════════════════════════════════════════════════════
        // 字体注册与查询
        // ═══════════════════════════════════════════════════════════

        FontId loadFont(const std::string& path, int faceIndex = 0);
        /** @brief 加载平台系统默认字体（Win=微软雅黑 / macOS=苹方 /
         *         Linux=Noto CJK）。混合字体策略（Flutter 式）：主字体优先
         *         系统默认——观感与系统一致且零捆绑驻留
         *  @return FontId；平台无该字体文件时 kInvalidFontId（由调用方
         *          回退自带字体） */
        FontId loadSystemDefaultFont();
        FontId findFont(const std::string& familyName) const;
        TextFace* getFace(FontId fid) const;

        FontId activeFont() const { return activeFont_; }
        void setActiveFont(FontId fid) { activeFont_ = fid; }

        // ═══════════════════════════════════════════════════════════
        // 字体路径解析
        // ═══════════════════════════════════════════════════════════

        void addFontDir(const std::string& dir);
        std::string resolveFontPath(const std::string& name) const;

        // ═══════════════════════════════════════════════════════════
        // 字体回退
        // ═══════════════════════════════════════════════════════════

        void setFallback(FontId primary, FontId fallback);
        FontId resolveForCodepoint(FontId primary, std::uint32_t codepoint) const;
        /** @brief 注册系统级回退链（主字体缺字形如 emoji 时逐级回退）。
         *         候选字体缺失时静默跳过（链为空则行为同无回退） */
        void registerSystemFallbacks(FontId primary);

        // ═══════════════════════════════════════════════════════════
        // 字体度量
        // ═══════════════════════════════════════════════════════════

        FontMetrics getMetrics(FontId font, float fontSize);

    private:
        FT_Library ftLib_ = nullptr;

        std::vector<std::unique_ptr<FreeTypeTextFace>> faces_;
        std::unordered_map<std::string, FontId> nameToId_;      // 名字→id 记忆化（命中免磁盘探测）
        std::unordered_map<std::string, FontId> pathToId_;
        std::unordered_map<FontId, FontId> fallbackChain_;
        FontId nextId_ = 1;
        FontId activeFont_ = kInvalidFontId;
        std::vector<std::string> fontDirs_;
    };

#endif // KWIK_RENDER_TEXT_TEXT_FONT_MANAGER_H
