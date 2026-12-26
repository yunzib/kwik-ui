/**
 * @file text_cache.cppm
 * @brief 字形缓存 + 图集管理（按窗口文本域）
 *
 * 仅管理 FreeType 栅格化 + 图集打包（Skyline）。
 * 排版结果由元素自己持有（shared_ptr），不由缓存管理，
 * 因此移除了原有的排版 ring buffer（LayoutEntry / TextLayoutKey）。
 *
 * 每个窗口文本域持有独立实例：字形缓存键含量化 DPI 键、图集页/LRU、
 * 待上传队列均归属于本域；窗口/后端销毁只清理自身域，不跨窗口清页。
 */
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
export module kwik.render.text.cache;

import std;
import kwik.core.types;
import kwik.render.text.types;
import kwik.render.text.font.manager;

#include "kwik/compat.h"    // kwik::erase_if（须在 import std 之后）

export class TextCache {
public:
    explicit TextCache(FontManager &fontManager);
    ~TextCache();
    TextCache(const TextCache &) = delete;
    TextCache &operator=(const TextCache &) = delete;

    // ═══════════════════════════════════════════════════════════════
    // 字形就绪 + UV 回填
    // ═══════════════════════════════════════════════════════════════
    /**
     * @brief 确保 result 中所有字形已栅格化并打包到图集，同时回填 UV/width/height
     *
     * 遍历 glyphs，跳过 isNewline 字形，子像素偏移从 x 小数部分提取，
     * 打包完成后直接写入 g.uvLeft/uvTop/uvRight/uvBottom/width/height。
     */
    void ensureGlyphs(TextLayoutResult &result);

    // ═══════════════════════════════════════════════════════════════════════════
    // 图集上传（本域队列；仅所属窗口 GlyphRenderer 消费/重入队/回执）
    // ═══════════════════════════════════════════════════════════════════════════

    /** @brief 消费本域待上传队列（所属窗口后端每帧调用；与 UI 线程 packGlyph 并发，内部互斥） */
    auto consumeUploads() -> std::vector<UploadJob>;

    /** @brief 上传失败的批次重入队（渲染线程 staging 分配/提交失败时调用，
     *         像素已在 consumeUploads 被取走且缓存已标 packed——不重入队
     *         该批字形永久缺失；队头插入下一帧重试；超出队列预算的尾部
     *         任务丢弃并把对应缓存键回投失效队列，由 UI 端下帧重打包） */
    void requeueUploads(std::vector<UploadJob> &jobs);

    /** @brief 图集尺寸（512² = 256KiB/页 R8，16 页 = 4MiB） */
    static constexpr std::uint32_t kAtlasSize = 512;

    /** @brief 最大图集页数 */
    static constexpr std::uint32_t kMaxPages = 16;

    /** @brief 单域待上传像素队列预算（整图集容量 4MiB + 单字形上限 256KiB + 余量；
     *         正常打包不会触顶，仅约束反复失败重入队时的队列峰值） */
    static constexpr std::uint64_t kMaxPendingUploadBytes = 5ull * 1024 * 1024;

    /** @brief 单域待上传任务数上限（防大量极小空字形任务撑大向量） */
    static constexpr std::size_t kMaxPendingUploadJobs = 4096;

    /** @brief 单域 unfittable 条目上限（LRU 淘汰最久未用条目；超限大字形不可无限驻留） */
    static constexpr std::size_t kMaxUnfittableEntries = 64;

    /**
     * @brief 设置当前域 DPI 缩放比例，字形将在 rasterize 时按此比例缩放
     * @param dpi DPI 比例 (96 DPI = 1.0, 192 DPI = 2.0)
     *
     * 仅切换本域 DPI 键（GlyphKey/TextLayoutResult 按量化 DPI 键区分条目），
     * 不再递增全部页代际/剔除 unfittable：旧 DPI 条目留在域内由页 LRU 淘汰，
     * 不同窗口互不清页。
     */
    void setDpiScale(float dpi);

    float dpiScale() const { return dpiScale_; }
    std::uint32_t dpiKey() const { return dpiKey_; }
    std::size_t unfittableCount() const { return unfittableCount_; }

    /** @brief 本域队列中待上传像素字节数（线程安全，测试/观测用） */
    std::uint64_t pendingUploadBytes() const;
    /** @brief 本域队列中待上传任务数（线程安全，测试/观测用） */
    std::size_t pendingUploadJobs() const;

private:
    FontManager &fontManager_;

    // ═══════════════════════════════════════════════════════════════════════════
    // 字形缓存
    // ═══════════════════════════════════════════════════════════════════════════

    /** @brief 缓存键: 字体 + 字形 + 字号 + 子像素偏移 + 斜体 + 量化 DPI 键 */
    struct GlyphKey {
        FontId fontId;
        std::uint32_t glyph;
        float fontSize;
        std::uint32_t subpixelOffset = 0;
        bool italic = false;
        std::uint32_t dpiKey = kDefaultTextDpiKey;    ///< 量化 DPI 键（同域多 DPI 条目共存）
        bool operator==(const GlyphKey &o) const {
            return fontId == o.fontId && glyph == o.glyph && fontSize == o.fontSize
                   && subpixelOffset == o.subpixelOffset && italic == o.italic && dpiKey == o.dpiKey;
        }
    };
    struct GlyphKeyHash {
        std::size_t operator()(const GlyphKey &k) const {
            return std::hash<std::uint32_t>{}(k.fontId) ^ (std::hash<std::uint32_t>{}(k.glyph) << 1)
                   ^ (std::hash<float>{}(k.fontSize) << 2) ^ (std::hash<std::uint32_t>{}(k.subpixelOffset) << 3)
                   ^ (std::hash<std::uint32_t>{}(k.italic ? 1u : 0u) << 4)
                   ^ (std::hash<std::uint32_t>{}(k.dpiKey) << 5);
        }
    };

    /** @brief 缓存条目: 字形度量 + 图集坐标 + 所属页版本 + LRU 时钟 */
    struct CachedGlyph {
        GlyphInfo info;
        std::uint32_t pageIndex = 0;
        std::uint32_t atlasX = 0;
        std::uint32_t atlasY = 0;
        std::uint32_t packedW = 0;
        std::uint32_t packedH = 0;
        bool packed = false;
        bool unfittable = false;    // 尺寸超单页（>kAtlasSize）永远装不下：跳过重打包尝试
                                    // 与整页淘汰风暴（A5），pixelData 已释放、仅保留度量
        std::uint32_t pageGeneration = 0;    // 打包时所属页的版本（页被淘汰时该页版本递增）
        std::uint64_t lastUsedFrame = 0;     // 条目最近使用帧（unfittable 超限时 LRU 淘汰）
    };
    std::unordered_map<GlyphKey, CachedGlyph, GlyphKeyHash> glyphCache_;
    std::size_t unfittableCount_ = 0;

    /** @brief 栅格化字形（FreeType LCD 子像素；italic = 伪斜体剪切变换） */
    void rasterizeGlyph(FontId font, std::uint32_t glyphIndex, float fontSize, CachedGlyph &entry,
                        std::uint32_t subpixelOffset = 0, bool italic = false);

    /** @brief Skyline 打包 + 加入上传队列；返回 false 表示本轮未打包（unfittable/预算满/无页）
     *  key 用于写入 UploadJob（失败重入队超限丢弃时回投失效键） */
    bool packGlyph(CachedGlyph &entry, const GlyphKey *key = nullptr);

    /** @brief unfittable 条目超限时按 lastUsedFrame 淘汰最旧条目（保护本次写入条目） */
    void pruneUnfittable(const GlyphKey &protectKey, std::size_t maxAllowed);

    /** @brief 页被 LRU 淘汰前清掉本域队列中该页的待上传任务（像素预算同步回收） */
    void purgePendingUploadsForPage(std::uint32_t pageIndex);

    // ═══════════════════════════════════════════════════════════════════════════
    // 图集页管理
    // ═══════════════════════════════════════════════════════════════════════════

    struct AtlasPage {
        std::uint32_t width = kAtlasSize;
        std::uint32_t height = kAtlasSize;
        std::vector<int> skyline;
        std::uint64_t lastFrameUsed = 0;
        std::uint32_t generation = 0;    // 页版本：仅本页被淘汰/需失效时递增（其余页条目不受牵连）
    };

    std::vector<AtlasPage> pages_;
    std::uint32_t pageCount_ = 0;
    // 帧时钟: UI 线程录制期读（tryPack 记 lastFrameUsed），渲染线程
    // consumeUploads 写 — atomic 防跨线程撕裂
    std::atomic<std::uint64_t> frameCounter_{0};
    // 上传队列: UI 线程 packGlyph 生产 / 本域渲染线程 consumeUploads 消费，
    // 互斥保护；待上传像素/任务计数仅计队列内任务，同锁保护
    mutable std::mutex uploadsMutex_;
    std::vector<UploadJob> uploads_;
    std::uint64_t pendingUploadBytes_ = 0;
    std::size_t pendingUploadJobs_ = 0;
    // 重入队超预算被丢弃任务对应的缓存键：渲染线程回投，UI 线程
    // ensureGlyphs 帧首消费并把这些条目标回未打包（下帧重栅格化重打包）
    std::vector<GlyphKey> invalidatedKeys_;
    /** @brief 当前域 DPI 缩放比例，默认 1.0 */
    float dpiScale_ = 1.0f;
    /** @brief 当前域量化 DPI 键（与 GlyphKey/TextLayoutResult 比对） */
    std::uint32_t dpiKey_ = kDefaultTextDpiKey;

    /** @brief 尝试在指定页上打包 w×h 矩形 */
    auto tryPack(AtlasPage &page, std::uint32_t w, std::uint32_t h) -> std::optional<PackResult>;
};
