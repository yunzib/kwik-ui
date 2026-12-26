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

#include <ft2build.h>
#include FT_FREETYPE_H

export module kwik.render.text.font.manager;

import std;
import kwik.core.types;
import kwik.render.text.types;
import kwik.render.text.face;

export {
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

        /** @brief 加载字体（路径/文件名/系统字族名均可，后者按平台目录映射）
         *  @param weight CSS 数值字重 100..900（可变字体按此设 wght；静态字族
         *                由 resolveStyleFont 按字重选同族变体文件）
         */
        FontId loadFont(const std::string& path, int faceIndex = 0, int weight = 400);
        /** @brief 加载平台系统默认字体（Win=微软雅黑 / macOS=苹方 /
         *         Linux=Noto CJK）。混合字体策略（Flutter 式）：主字体优先
         *         系统默认——观感与系统一致且零捆绑驻留
         *  @return FontId；平台无该字体文件时 kInvalidFontId（由调用方
         *          回退自带字体） */
        FontId loadSystemDefaultFont();
        FontId findFont(const std::string& familyName) const;
        TextFace* getFace(FontId fid) const;

        // ═══════════════════════════════════════════════════════════
        // 字重/字形样式选面（真实字重渲染）
        // ═══════════════════════════════════════════════════════════

        /** @brief 按字重/字形样式解析同族字面（FontWeight 枚举 0..8 / FontStyle 0..2）
         *
         * 可变字体：按目标 CSS 数值字重设置 wght 轴并缓存独立 FontId；
         * 静态字族：在配置 fontDirs/系统字体目录中按字重/斜体选最接近变体文件；
         * 无匹配变体时回落 base（斜体由渲染管线按伪斜体剪切兜底）。
         */
        FontId resolveStyleFont(FontId base, int fontWeight, int fontStyle = 0);
        /** @brief 该 FontId 是否真实斜体字面（真实斜体不再叠加伪斜体剪切） */
        bool isItalicFace(FontId fid) const;

        /** @brief 当前主字体（线程安全；多窗口共享同一 FontManager） */
        FontId activeFont() const;
        void setActiveFont(FontId fid);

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
        /** @brief 每个 FontId 对应的选面/样式元数据（与 faces_ 同序） */
        struct FaceRecord {
            std::string path;
            int faceIndex = 0;
            int numericWeight = 400;
            bool variableWeight = false;
            bool italicFace = false;
            std::string familyNorm;
        };

        /** @brief 创建或复用 (path, faceIndex, numericWeight) 字面（调用方持锁） */
        FontId createOrGetFaceLocked(const std::string& resolved, int faceIndex, int numericWeight);

        FT_Library ftLib_ = nullptr;

        std::vector<std::unique_ptr<FreeTypeTextFace>> faces_;
        std::vector<FaceRecord> faceRecords_;
        std::unordered_map<std::string, FontId> nameToId_;      // 名字→id 记忆化（命中免磁盘探测）
        std::unordered_map<std::string, FontId> pathToId_;
        std::unordered_map<FontId, FontId> fallbackChain_;
        std::unordered_map<std::string, bool> pathVariable_;    // path#faceIndex → 是否含 wght 轴
        std::unordered_map<std::uint64_t, FontId> styleCache_;  // base+字重+样式 → 样式 FontId
        mutable std::unordered_map<std::string, std::vector<std::string>> dirFontFiles_;    // 目录字体清单缓存
        FontId nextId_ = 1;
        FontId activeFont_ = kInvalidFontId;
        std::vector<std::string> fontDirs_;
        // 容器互斥：各窗口共享同一实例，UI 线程塑形/度量与渲染线程栅格化
        // 会并行经 getFace/loadFont/getMetrics 访问 faces_ 与索引表。
        // 递归锁允许公共方法内部调用彼此（loadSystemDefaultFont→loadFont 等），
        // 锁序固定为 FontManager→TextFace，不反向持锁。
        mutable std::recursive_mutex mutex_;
    };

}