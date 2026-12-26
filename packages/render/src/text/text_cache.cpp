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
module kwik.render.text.cache;
import kwik.render.text.font.manager;
import kwik.render.text.face;
import std;

// kwik::erase_if 随接口单元（text_cache.cppm）的文本 include 已挂进本模块，
// 此处不得重复 include

TextCache::TextCache(FontManager &fontManager) : fontManager_(fontManager) {}
TextCache::~TextCache() = default;

// ═══════════════════════════════════════════════════════════════════════════
// ensureGlyphs — 字形就绪 + UV 回填
// ═══════════════════════════════════════════════════════════════════════════
void TextCache::ensureGlyphs(TextLayoutResult &result) {
    const float atlasSize = static_cast<float>(kAtlasSize);
    const float invDpi = dpiScale_ > 0.0f ? (1.0f / dpiScale_) : 1.0f;
    auto currentFrame = [this]() { return frameCounter_.load(std::memory_order_relaxed); };

    // 帧首消费渲染线程回投的失效键（重入队超预算被丢弃的任务）：
    // 清 packed 标记使下方向量走陈旧重栅格化/重打包路径
    {
        std::vector<GlyphKey> stale;
        {
            std::lock_guard<std::mutex> lock(uploadsMutex_);
            stale.swap(invalidatedKeys_);
        }
        for (const auto &k : stale) {
            auto it = glyphCache_.find(k);
            if (it == glyphCache_.end()) continue;
            if (it->second.unfittable) continue;
            it->second.packed = false;
            it->second.pageGeneration = 0;
            it->second.info.pixelData.clear();
        }
    }

    for (auto &g : result.glyphs) {
        if (g.isNewline) continue;

        // GlyphKey 含量化 DPI 键：DPI 变化产生新条目，不销毁旧 DPI 条目/页
        GlyphKey key{g.fontId, g.glyphIndex, std::round(g.fontSize), 0, g.italic, dpiKey_};
        auto it = glyphCache_.find(key);
        if (it == glyphCache_.end()) {
            CachedGlyph entry;
            rasterizeGlyph(g.fontId, g.glyphIndex, g.fontSize, entry, 0, g.italic);
            entry.lastUsedFrame = currentFrame();
            const bool packed = packGlyph(entry, &key);
            if (!packed && !entry.unfittable) {
                // 上传预算/图集暂不可打包：不插入缓存也不保留像素（下帧重试），
                // 避免渲染线程停滞时缓存/像素无限增长
                g.width = 0.0f;
                g.height = 0.0f;
                continue;
            }
            if (entry.unfittable) {
                // 插入前为 unfittable 新条目腾位（上限约束）
                const std::size_t limit = kMaxUnfittableEntries > 0 ? kMaxUnfittableEntries - 1 : 0;
                pruneUnfittable(key, limit);
                ++unfittableCount_;
            }
            it = glyphCache_.insert({key, std::move(entry)}).first;
        } else {
            auto &entry = it->second;
            entry.lastUsedFrame = currentFrame();
            // 装不下图集的超大字形：不重栅格化不重打包（整页淘汰风暴源），
            // 宽高置 0 → 零面积不采样（替代原未打包时的越界垃圾 UV）
            if (entry.unfittable) {
                g.width = 0.0f;
                g.height = 0.0f;
                continue;
            }
            // 陈旧判定按所属页版本：仅该页被淘汰（版本递增）时重打包——
            // 其他页的条目不受牵连（原全局代际一页淘汰即全缓存重打包抖动）
            const bool stale = !entry.packed || entry.pageIndex >= pages_.size() ||
                               entry.pageGeneration != pages_[entry.pageIndex].generation;
            if (stale) {
                if (entry.info.pixelData.empty()) {
                    rasterizeGlyph(g.fontId, g.glyphIndex, g.fontSize, entry, 0, g.italic);
                }
                const bool wasUnfittable = entry.unfittable;
                if (!packGlyph(entry, &key)) {
                    if (entry.unfittable && !wasUnfittable) {
                        ++unfittableCount_;
                        pruneUnfittable(key, kMaxUnfittableEntries);
                    }
                    g.width = 0.0f;
                    g.height = 0.0f;
                    continue;
                }
            } else {
                // hit 路径同样更新 LRU 时钟：仅打包路径更新时，持续使用的
                // 活跃热页会被误判最旧整页淘汰（淘汰即缺字重打包抖动放大）
                pages_[entry.pageIndex].lastFrameUsed = currentFrame();
            }
        }

        auto &entry = it->second;
        // miss 路径新插入的 unfittable 条目：与上方 hit 路径守卫同语义——
        // 首帧即零面积，否则此处回填出 uvRight>1 / 数百 px 宽的越界采样矩形
        if (entry.unfittable) {
            g.width = 0.0f;
            g.height = 0.0f;
            continue;
        }
        if (!entry.packed) {
            g.width = 0.0f;
            g.height = 0.0f;
            continue;
        }
        g.pageIndex = static_cast<std::uint32_t>(entry.pageIndex);
        float atlasSize_f = static_cast<float>(atlasSize);
        // 消除 half-texel，UV 直接映射（与 EUI 一致）
        g.uvLeft = static_cast<float>(entry.atlasX + 1) / atlasSize_f;
        g.uvTop = static_cast<float>(entry.atlasY + 1) / atlasSize_f;
        g.uvRight = static_cast<float>(entry.atlasX + entry.packedW - 1) / atlasSize_f;
        g.uvBottom = static_cast<float>(entry.atlasY + entry.packedH - 1) / atlasSize_f;
        g.width = entry.packedW >= 2 ? static_cast<float>(entry.packedW - 2) * invDpi : 0.0f;
        g.height = entry.packedH >= 2 ? static_cast<float>(entry.packedH - 2) * invDpi : 0.0f;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// 栅格化 — FreeType LCD 子像素位图 → R8 灰度
// ═══════════════════════════════════════════════════════════════════════════
void TextCache::rasterizeGlyph(FontId font, std::uint32_t glyphIndex, float fontSize, CachedGlyph &entry,
                               std::uint32_t /*subpixelOffset*/, bool italic) {
    auto *face = fontManager_.getFace(font);
    if (!face) return;
    auto *faceObj = static_cast<FreeTypeTextFace *>(face);
    auto *ftFace = faceObj->ftFace();
    if (!ftFace) return;

    // 共享 FT_Face 并发互斥：UI 线程塑形/度量与渲染线程栅格化都会调用
    // FT_Set_Pixel_Sizes / FT_Set_Transform / FT_Load_Glyph / FT_Render_Glyph
    std::lock_guard<std::recursive_mutex> faceLock(faceObj->mutex());

    // NEAREST + 1∶1 栅格化
    // FT_Set/Load 查错：失败后 ftFace->glyph 残留上一个字形的陈旧位图
    // （FreeType 不清空 glyph slot），继续走打包会把旧字形当新字形渲染成
    // 错字——按空占位收场（与 0×0 合法空位图同款 3×3 透明）
    auto blankEntry = [&entry]() {
        entry.packedW = 3;
        entry.packedH = 3;
        entry.info.pixelData.assign(9, 0);
    };
    const float dpi = dpiScale_ > 0.0f ? dpiScale_ : 1.0f;
    if (FT_Set_Pixel_Sizes(ftFace, 0, (FT_UInt)std::round(fontSize * dpi)) != 0) {
        blankEntry();
        return;
    }
    // 伪斜体：tan(12°)≈0.2126 剪切矩阵（x 随基线下方距离负偏，字形右倾）。
    // 变换仅作用于本次 Load，用完必须复位——否则后续正体字形继承剪切
    if (italic) {
        FT_Matrix shear;
        shear.xx = 0x10000;                                   // 16.16 定点 1.0
        shear.xy = static_cast<FT_Fixed>(0.2126 * 65536.0);
        shear.yx = 0;
        shear.yy = 0x10000;
        FT_Set_Transform(ftFace, &shear, nullptr);
    } else {
        FT_Set_Transform(ftFace, nullptr, nullptr);
    }
    if (FT_Load_Glyph(ftFace, glyphIndex, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) != 0) {
        FT_Set_Transform(ftFace, nullptr, nullptr);
        blankEntry();
        return;
    }
    FT_Set_Transform(ftFace, nullptr, nullptr);    // 剪切只管本次 outline→bitmap
    if (FT_Render_Glyph(ftFace->glyph, FT_RENDER_MODE_NORMAL) != 0) {
        blankEntry();
        return;
    }

    FT_Bitmap *bmp = &ftFace->glyph->bitmap;

    entry.info.advanceX = ftFace->glyph->advance.x / 64.0f;
    entry.info.width = static_cast<float>(ftFace->glyph->metrics.width) / 64.0f;
    entry.info.height = static_cast<float>(ftFace->glyph->metrics.height) / 64.0f;

    std::uint32_t pixelW = bmp->width;
    std::uint32_t rawH = bmp->rows;

    if (pixelW == 0 || rawH == 0) {    // 合法空位图（空格等）——同款空占位
        blankEntry();
        return;
    }

    entry.packedW = pixelW + 2;
    entry.packedH = rawH + 2;
    entry.info.pixelData.assign((std::size_t)(pixelW + 2) * (rawH + 2), 0);

    std::uint32_t stride = pixelW + 2;
    for (unsigned int r = 0; r < rawH; r++) {
        const std::uint8_t *src = bmp->buffer + (std::size_t)r * bmp->pitch;
        std::uint8_t *dst = entry.info.pixelData.data() + (std::size_t)(r + 1) * stride + 1;
        for (unsigned int x = 0; x < pixelW; x++) { dst[x] = src[x]; }
    }

    // 填充左右 padding 为最近的 content 列值
    auto getPixel = [&](unsigned int r, unsigned int c) -> std::uint8_t & {
        return entry.info.pixelData[(std::size_t)r * stride + c];
    };
    for (unsigned int r = 1; r <= rawH; r++) {
        getPixel(r, 0) = getPixel(r, 1);
        getPixel(r, pixelW + 1) = getPixel(r, pixelW);
    }
    // 填充上下 padding 为最近的 content 行值
    for (unsigned int c = 0; c < pixelW + 2; c++) {
        getPixel(0, c) = getPixel(1, c);
        getPixel(rawH + 1, c) = getPixel(rawH, c);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// Skyline 矩形 packing (原 GlyphRenderCache::tryPack)
// ═══════════════════════════════════════════════════════════════════════════

auto TextCache::tryPack(AtlasPage &page, std::uint32_t w, std::uint32_t h) -> std::optional<PackResult> {
    int bestX = -1;
    int bestTop = std::numeric_limits<std::int32_t>::max();
    int width = static_cast<int>(w);
    int height = static_cast<int>(h);
    int pageW = static_cast<int>(page.width);

    for (int x = 0; x <= pageW - width; x++) {
        int maxTop = 0;
        for (int j = x; j < x + width; j++) {
            if (page.skyline[j] > maxTop) maxTop = page.skyline[j];
        }
        if (maxTop + height <= static_cast<int>(page.height)) {
            if (maxTop < bestTop) {
                bestTop = maxTop;
                bestX = x;
            }
        }
    }

    if (bestX == -1) return std::nullopt;

    int newTop = bestTop + height;
    for (int j = bestX; j < bestX + width; j++) { page.skyline[j] = newTop; }

    page.lastFrameUsed = frameCounter_.load(std::memory_order_relaxed);
    return PackResult{.x = static_cast<std::uint32_t>(bestX), .y = static_cast<std::uint32_t>(bestTop)};
}

// ═══════════════════════════════════════════════════════════════════════════
// unfittable 上限回收 — LRU 淘汰最久未用条目
// ═══════════════════════════════════════════════════════════════════════════
void TextCache::pruneUnfittable(const GlyphKey &protectKey, std::size_t maxAllowed) {
    while (unfittableCount_ > maxAllowed) {
        auto victim = glyphCache_.end();
        std::uint64_t oldest = std::numeric_limits<std::uint64_t>::max();
        for (auto it = glyphCache_.begin(); it != glyphCache_.end(); ++it) {
            if (!it->second.unfittable) continue;
            if (it->first == protectKey) continue;
            if (victim == glyphCache_.end() || it->second.lastUsedFrame < oldest) {
                oldest = it->second.lastUsedFrame;
                victim = it;
            }
        }
        if (victim == glyphCache_.end()) break;    // 只剩受保护条目：不强删
        glyphCache_.erase(victim);
        if (unfittableCount_ > 0) --unfittableCount_;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// 页淘汰前清掉本域队列中该页待上传任务（像素预算同步回收）
// ═══════════════════════════════════════════════════════════════════════════
void TextCache::purgePendingUploadsForPage(std::uint32_t pageIndex) {
    std::lock_guard<std::mutex> lock(uploadsMutex_);
    std::uint64_t removedBytes = 0;
    std::size_t removedJobs = 0;
    auto newEnd = std::remove_if(uploads_.begin(), uploads_.end(), [&](const UploadJob &job) {
        if (job.pageIndex != pageIndex) return false;
        removedBytes += job.pixels.size();
        ++removedJobs;
        return true;
    });
    uploads_.erase(newEnd, uploads_.end());
    pendingUploadBytes_ = pendingUploadBytes_ > removedBytes ? pendingUploadBytes_ - removedBytes : 0;
    pendingUploadJobs_ = pendingUploadJobs_ > removedJobs ? pendingUploadJobs_ - removedJobs : 0;
}

// ═══════════════════════════════════════════════════════════════════════════
// 字形打包 + 上传队列 (原 GlyphRenderCache::getOrPack)
// ═══════════════════════════════════════════════════════════════════════════
bool TextCache::packGlyph(CachedGlyph &entry, const GlyphKey *key) {
    if (entry.info.pixelData.empty()) return false;

    // 超过单页尺寸的字形永远装不进任何图集页（tryPack 的 x <= pageW-width
    // 恒无解）——原实现每帧新建页直至打满 16 页、之后每帧 LRU 整页淘汰
    // （该页全部字形下一帧重栅格化重上传，风暴循环），且失败条目像素
    // 永驻缓存。短路径：标记 unfittable + 释放像素（度量保留），命中帧
    // 由 ensureGlyphs 直接跳过
    if (entry.packedW > kAtlasSize || entry.packedH > kAtlasSize) {
        entry.unfittable = true;
        entry.packed = false;
        entry.info.pixelData.clear();
        entry.info.pixelData.shrink_to_fit();
        return false;
    }

    const std::uint32_t padW = entry.packedW;
    const std::uint32_t padH = entry.packedH;
    const std::uint64_t needBytes = static_cast<std::uint64_t>(padW) * padH;

    // 待上传像素队列设界：满载时不改动图集页/天际线，条目保留未打包态
    // （miss 路径由 ensureGlyphs 丢弃本地条目，hit 路径下帧重试）。
    // 先在同一把锁内预占预算，避免与渲染线程 requeue/consume 竞态越界；
    // 后续任何失败路径均回滚预占。
    bool reserved = false;
    {
        std::lock_guard<std::mutex> lock(uploadsMutex_);
        if (pendingUploadBytes_ + needBytes > kMaxPendingUploadBytes ||
            pendingUploadJobs_ + 1 > kMaxPendingUploadJobs) {
            return false;
        }
        pendingUploadBytes_ += needBytes;
        pendingUploadJobs_ += 1;
        reserved = true;
    }
    auto rollbackReservation = [&]() {
        if (!reserved) return;
        std::lock_guard<std::mutex> lock(uploadsMutex_);
        pendingUploadBytes_ = pendingUploadBytes_ > needBytes ? pendingUploadBytes_ - needBytes : 0;
        pendingUploadJobs_ = pendingUploadJobs_ > 1 ? pendingUploadJobs_ - 1 : 0;
        reserved = false;
    };

    std::uint32_t foundPage = std::numeric_limits<std::uint32_t>::max();
    std::optional<PackResult> pr;
    for (std::uint32_t pi = 0; pi < pageCount_; pi++) {
        pr = tryPack(pages_[pi], padW, padH);
        if (pr.has_value()) {
            foundPage = pi;
            break;
        }
    }

    if (!pr.has_value()) {
        if (pageCount_ < kMaxPages) {
            AtlasPage newPage;
            newPage.skyline.assign(kAtlasSize, 0);
            newPage.lastFrameUsed = frameCounter_.load(std::memory_order_relaxed);
            pages_.push_back(std::move(newPage));
            pageCount_++;
            pr = tryPack(pages_[pageCount_ - 1], padW, padH);
            foundPage = pageCount_ - 1;
        } else {
            // LRU 整页淘汰：选最久未用页 → 只作废本页（版本递增 + 清本页
            // 缓存条目），其余页条目版本依旧有效，不触发全缓存重打包
            std::uint32_t lruPage = 0;
            std::uint64_t oldest = std::numeric_limits<std::uint64_t>::max();
            for (std::uint32_t pi = 0; pi < pageCount_; pi++) {
                if (pages_[pi].lastFrameUsed < oldest) {
                    oldest = pages_[pi].lastFrameUsed;
                    lruPage = pi;
                }
            }
            pages_[lruPage].generation++;
            std::uint32_t lruPageIdx = lruPage;
            // 防 UAF（TODO 158 P0）：entry 可能正是本页在表中的条目（陈旧
            // 代际命中路径持引用调用 packGlyph），淘汰时排除当前条目——
            // 否则 erase_if 删掉 entry 所在节点后下方回写即悬空写
            kwik::erase_if(glyphCache_, [lruPageIdx, &entry](const auto &pair) {
                return &pair.second != &entry && pair.second.packed && pair.second.pageIndex == lruPageIdx;
            });
            // 本页旧待上传任务一并清掉（区域即将被新字形覆写，像素预算回收）
            purgePendingUploadsForPage(lruPageIdx);
            pages_[lruPage].skyline.assign(kAtlasSize, 0);
            pages_[lruPage].lastFrameUsed = frameCounter_.load(std::memory_order_relaxed);
            pr = tryPack(pages_[lruPage], padW, padH);
            foundPage = lruPage;
        }
    }

    if (!pr.has_value()) {
        rollbackReservation();
        return false;
    }

    // 写入缓存
    entry.packedW = padW;
    entry.packedH = padH;
    entry.atlasX = pr->x;
    entry.atlasY = pr->y;
    entry.pageIndex = foundPage;
    entry.packed = true;
    entry.unfittable = false;
    entry.pageGeneration = pages_[foundPage].generation;
    entry.lastUsedFrame = frameCounter_.load(std::memory_order_relaxed);

    // 加入上传队列（互斥: 本函数在 UI 线程执行, consumeUploads 在渲染线程并发消费）
    UploadJob job;
    job.dstX = pr->x;
    job.dstY = pr->y;
    job.w = padW;
    job.h = padH;
    job.pageIndex = foundPage;
    // 携带缓存键：失败重入队超预算丢弃时回投失效队列，UI 端可按键重打包
    if (key) {
        job.fontId = key->fontId;
        job.glyphIndex = key->glyph;
        job.keyFontSize = key->fontSize;
        job.dpiKey = key->dpiKey;
        job.italic = key->italic;
    }
    job.pixels = std::move(entry.info.pixelData);
    {
        std::lock_guard<std::mutex> lock(uploadsMutex_);
        uploads_.push_back(std::move(job));
        reserved = false;    // 预占已转为正式队列任务计数
    }
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
// 消费上传队列
// ═══════════════════════════════════════════════════════════════════════════

auto TextCache::consumeUploads() -> std::vector<UploadJob> {
    // 帧时钟 relaxed 递增即可（仅作 LRU 时钟，无同步语义）
    frameCounter_.fetch_add(1, std::memory_order_relaxed);
    // swap 而非 move 返回: 避免把 uploads_ 置于 moved-from 态后仍被生产端并发 push
    std::vector<UploadJob> out;
    {
        std::lock_guard<std::mutex> lock(uploadsMutex_);
        out.swap(uploads_);
        // 消费即释放被取走批次占用的队列预算（按实际取走量扣减，保留 UI
        // 线程 packGlyph 的预占计数；失败 requeue 时重新按预算收编）
        std::uint64_t outBytes = 0;
        for (const auto &job : out) outBytes += job.pixels.size();
        pendingUploadBytes_ = pendingUploadBytes_ > outBytes ? pendingUploadBytes_ - outBytes : 0;
        pendingUploadJobs_ = pendingUploadJobs_ > out.size() ? pendingUploadJobs_ - out.size() : 0;
    }
    return out;
}

void TextCache::requeueUploads(std::vector<UploadJob> &jobs) {
    if (jobs.empty()) return;
    std::lock_guard<std::mutex> lock(uploadsMutex_);
    // 队头重入队（旧批次优先重试）；按队列预算收编，超限的尾部任务丢弃并
    // 回投失效键，避免渲染线程反复失败时队列/像素无界增长
    std::size_t accept = 0;
    std::uint64_t addBytes = 0;
    for (; accept < jobs.size(); ++accept) {
        const UploadJob &job = jobs[accept];
        const std::uint64_t jobBytes = job.pixels.size();
        if (pendingUploadBytes_ + addBytes + jobBytes > kMaxPendingUploadBytes ||
            pendingUploadJobs_ + accept + 1 > kMaxPendingUploadJobs) {
            break;
        }
        addBytes += jobBytes;
    }
    if (accept > 0) {
        uploads_.insert(uploads_.begin(), std::make_move_iterator(jobs.begin()),
                        std::make_move_iterator(jobs.begin() + static_cast<std::ptrdiff_t>(accept)));
        pendingUploadBytes_ += addBytes;
        pendingUploadJobs_ += accept;
    }
    for (std::size_t i = accept; i < jobs.size(); ++i) {
        const UploadJob &job = jobs[i];
        if (job.fontId == kInvalidFontId) continue;
        invalidatedKeys_.push_back(GlyphKey{job.fontId, job.glyphIndex, job.keyFontSize, 0, job.italic, job.dpiKey});
    }
    jobs.clear();
}

// ═══════════════════════════════════════════════════════════════════════════
// DPI 键切换（不再全页代际失效/跨窗口清页）
// ═══════════════════════════════════════════════════════════════════════════
void TextCache::setDpiScale(float dpi) {
    if (!(dpi > 0.0f) || !std::isfinite(dpi)) dpi = 1.0f;
    const std::uint32_t newKey = quantizeTextDpiKey(dpi);
    if (dpiScale_ == dpi && dpiKey_ == newKey) return;
    dpiScale_ = dpi;
    dpiKey_ = newKey;
    // 旧 DPI 条目按 GlyphKey.dpiKey 隔离保留：不再 generation++ / erase_if
    // unfittable（unfittable 走 kMaxUnfittableEntries 上限 LRU 淘汰），
    // 域内图集页满时由 packGlyph 的页 LRU 自然回收。
}

std::uint64_t TextCache::pendingUploadBytes() const {
    std::lock_guard<std::mutex> lock(uploadsMutex_);
    return pendingUploadBytes_;
}

std::size_t TextCache::pendingUploadJobs() const {
    std::lock_guard<std::mutex> lock(uploadsMutex_);
    return pendingUploadJobs_;
}
