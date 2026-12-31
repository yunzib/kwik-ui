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

module kwik.render.text.font.manager;

import std;
import kwik.core.types;
import kwik.render.text.types;
import kwik.render.text.face;

#include "kwik/compat.h"    // kwik::fs（GCC7 experimental ↔ std::filesystem，含弱规范化封装）

namespace {

/** @brief 平台系统默认字体多候选（按优先级；覆盖发行版/语言版路径差异） */
std::vector<std::string> systemDefaultFontCandidates() {
#if defined(_WIN32)
    return {"C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/msyh.ttf", "C:/Windows/Fonts/simhei.ttf",
            "C:/Windows/Fonts/simsun.ttc"};
#elif defined(__APPLE__)
    return {"/System/Library/Fonts/PingFang.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
            "/System/Library/Fonts/STHeiti Medium.ttc", "/Library/Fonts/Arial Unicode.ttf"};
#elif defined(__ANDROID__)
    // Android 系统字体目录（应用可读）：CJK 无衬线覆盖中英文——Noto 家族
    // 为全设备标配，厂商 ROM 同路径保留兼容文件
    return {"/system/fonts/NotoSansCJK-Regular.ttc", "/system/fonts/NotoSansCJK.ttc",
            "/system/fonts/DroidSansFallbackFull.ttf"};
#elif defined(__OHOS__)
    // 鸿蒙系统字体（HarmonyOS Sans SC：中英文全覆盖，应用可读）
    return {"/system/fonts/HarmonyOS_Sans_SC.ttf", "/system/fonts/HarmonyOS_Sans_SC_Regular.ttf"};
#else
    // Linux：Debian/Ubuntu（opentype）、Fedora（google-noto-cjk）、Arch、旧版
    // truetype 目录、文泉驿/Droid 兜底；全部缺失时再由调用方回退自带 NotoSansSC
    return {"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/opentype/noto/NotoSansCJKsc-Regular.otf",
            "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
            "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
            "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
            "NotoSansCJK"};
#endif
}

/** @brief 系统 emoji 回退字体多候选（主字体缺 emoji 字形时逐级尝试） */
std::vector<std::string> systemEmojiFontCandidates() {
#if defined(_WIN32)
    return {"C:/Windows/Fonts/seguiemj.ttf", "C:/Windows/Fonts/seguiemj.ttc"};
#elif defined(__APPLE__)
    return {"/System/Library/Fonts/Apple Color Emoji.ttc",
            "/System/Library/Fonts/Supplemental/Apple Color Emoji.ttc"};
#elif defined(__ANDROID__) || defined(__OHOS__)
    return {"/system/fonts/NotoColorEmoji.ttf", "/system/fonts/NotoColorEmoji-Bold.ttf",
            "NotoColorEmoji"};
#else
    // 显式路径优先；family 名由 resolveFontPath 递归扫描平台字体目录兜底
    return {"/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
            "/usr/share/fonts/noto/NotoColorEmoji.ttf",
            "/usr/share/fonts/google-noto-emoji/NotoColorEmoji.ttf",
            "/usr/share/fonts/truetype/noto-emoji/NotoColorEmoji.ttf",
            "/usr/share/fonts/noto-emoji/NotoColorEmoji.ttf",
            "/usr/share/fonts/NotoColorEmoji.ttf",
            "NotoColorEmoji"};
#endif
}

/** @brief 平台系统字体目录（按样式选字体/字族名映射的检索根） */
std::vector<std::string> platformFontDirs() {
    std::vector<std::string> dirs;
#if defined(_WIN32)
    dirs.push_back("C:/Windows/Fonts");
    if (const char *local = std::getenv("LOCALAPPDATA")) {
        dirs.push_back(std::string(local) + "/Microsoft/Windows/Fonts");
    }
#elif defined(__APPLE__)
    dirs.push_back("/System/Library/Fonts");
    dirs.push_back("/System/Library/Fonts/Supplemental");
    dirs.push_back("/Library/Fonts");
    if (const char *home = std::getenv("HOME")) dirs.push_back(std::string(home) + "/Library/Fonts");
#elif defined(__ANDROID__) || defined(__OHOS__)
    dirs.push_back("/system/fonts");
#else
    dirs.push_back("/usr/share/fonts");
    dirs.push_back("/usr/local/share/fonts");
    if (const char *home = std::getenv("HOME")) {
        dirs.push_back(std::string(home) + "/.fonts");
        dirs.push_back(std::string(home) + "/.local/share/fonts");
    }
#endif
    return dirs;
}

/** @brief 字族/字体名归一化：ASCII 小写并剔除空白与常见分隔符，保留 UTF-8 字节 */
std::string normalizeFontName(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 128) {
            if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

/** @brief 去掉字族名末尾的完整样式词（如 NotoSansSCRegular/微软雅黑Bold） */
std::string stripFamilyStyleSuffix(std::string norm) {
    static const char *kSuffixes[] = {
        "extralight", "semibold", "extrabold", "bolditalic", "semilight", "regular",
        "variable",   "oblique",  "normal",    "italic",     "medium",    "light",
        "black",      "heavy",    "bold",      "thin",       "vf",
    };
    // 长后缀优先（避免 "lightitalic" 先被 "light" 截断不彻底）
    static const char *kCombined[] = {"lightitalic", "semibolditalic", "extrabolditalic", "regularitalic"};
    for (const char *suf : kCombined) {
        std::string s(suf);
        if (norm.size() > s.size() && norm.compare(norm.size() - s.size(), s.size(), s) == 0) {
            norm.resize(norm.size() - s.size());
            return norm;
        }
    }
    for (const char *suf : kSuffixes) {
        std::string s(suf);
        if (norm.size() > s.size() && norm.compare(norm.size() - s.size(), s.size(), s) == 0) {
            norm.resize(norm.size() - s.size());
            return norm;
        }
    }
    return norm;
}

/** @brief 常见平台字族别名 → 字体文件名根（系统文件名与字族名不同音时） */
std::string aliasRootFor(const std::string &norm) {
    // 中文别名用 UTF-8 十六进制书写，避免源/执行字符集差异
    if (norm == "microsoftyahei" || norm == "microsoftyaheiui" || norm == "msyh" || norm == "msyhui" ||
        norm == "\xE5\xBE\xAE\xE8\xBD\xAF\xE9\x9B\x85\xE9\xBB\x91")    // 微软雅黑
        return "msyh";
    if (norm == "simhei" || norm == "heiti" || norm == "\xE9\xBB\x91\xE4\xBD\x93")    // 黑体
        return "simhei";
    if (norm == "simsun" || norm == "songti" || norm == "\xE5\xAE\x8B\xE4\xBD\x93")    // 宋体
        return "simsun";
    if (norm == "dengxian" || norm == "\xE7\xAD\x89\xE7\xBA\xBF") return "deng";    // 等线
    if (norm == "timesnewroman" || norm == "times") return "times";
    if (norm == "couriernew" || norm == "courier") return "cour";
    return norm;
}

/** @brief 文件名词干后缀 → 字重/斜体（支持 -Regular / -Bold / ArialBD 等命名） */
bool parseStyleSuffix(const std::string &suffix, int &weight, bool &italic) {
    if (suffix.empty() || suffix == "r" || suffix == "regular" || suffix == "normal" || suffix == "roman" ||
        suffix == "vf" || suffix == "var" || suffix == "variable") {
        weight = 400;
        italic = false;
        return true;
    }
    if (suffix == "b" || suffix == "bd" || suffix == "bold") {
        weight = 700;
        italic = false;
        return true;
    }
    if (suffix == "i" || suffix == "it" || suffix == "italic") {
        weight = 400;
        italic = true;
        return true;
    }
    if (suffix == "bi" || suffix == "bditalic" || suffix == "bolditalic" || suffix == "z") {
        weight = 700;
        italic = true;
        return true;
    }
    if (suffix == "l" || suffix == "light") {
        weight = 300;
        italic = false;
        return true;
    }
    if (suffix == "li" || suffix == "lightitalic") {
        weight = 300;
        italic = true;
        return true;
    }
    if (suffix == "sl" || suffix == "semilight") {
        weight = 350;
        italic = false;
        return true;
    }
    if (suffix == "sb" || suffix == "semibold") {
        weight = 600;
        italic = false;
        return true;
    }
    if (suffix == "sbi" || suffix == "semibolditalic") {
        weight = 600;
        italic = true;
        return true;
    }
    if (suffix == "el" || suffix == "extralight") {
        weight = 200;
        italic = false;
        return true;
    }
    if (suffix == "t" || suffix == "th" || suffix == "thin") {
        weight = 100;
        italic = false;
        return true;
    }
    if (suffix == "m" || suffix == "md" || suffix == "medium") {
        weight = 500;
        italic = false;
        return true;
    }
    if (suffix == "k" || suffix == "bk" || suffix == "black" || suffix == "heavy") {
        weight = 900;
        italic = false;
        return true;
    }
    if (suffix == "eb" || suffix == "extrabold" || suffix == "ultrabold") {
        weight = 800;
        italic = false;
        return true;
    }
    if (suffix == "regularitalic" || suffix == "normalitalic" || suffix == "italicregular") {
        weight = 400;
        italic = true;
        return true;
    }
    return false;
}

/** @brief 目录字体文件清单缓存（首次扫描后复用，避免每帧磁盘遍历） */
std::vector<std::string> &listDirFontFiles(const std::string &dir,
                                           std::unordered_map<std::string, std::vector<std::string>> &cache) {
    auto it = cache.find(dir);
    if (it != cache.end()) return it->second;
    std::vector<std::string> files;
    std::error_code ec;
    kwik::fs::recursive_directory_iterator iter(
        dir, kwik::fs::directory_options::skip_permission_denied, ec);
    kwik::fs::recursive_directory_iterator end;
    while (!ec && iter != end) {
        std::error_code fec;
        // GCC7 experimental TS 的 directory_entry 无 is_regular_file 成员，用自由函数
        if (kwik::fs::is_regular_file(iter->path(), fec) && !fec) {
            std::string ext = iter->path().extension().string();
            for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".ttf" || ext == ".otf" || ext == ".ttc") files.push_back(iter->path().string());
        }
        iter.increment(ec);
    }
    auto [ins, ok] = cache.emplace(dir, std::move(files));
    return ins->second;
}

struct StyleCandidate {
    std::string path;
    int faceIndex = 0;
    int weight = 400;
    bool italic = false;
};

/** @brief 收集目录中某字族（含同名根别名）的全部字重/斜体文件候选 */
std::vector<StyleCandidate> collectStyleCandidates(
    const std::vector<std::string> &roots, const std::vector<std::string> &dirs, int faceIndexHint,
    std::unordered_map<std::string, std::vector<std::string>> &dirCache) {
    std::vector<StyleCandidate> out;
    std::unordered_set<std::string> seen;
    for (const auto &dir : dirs) {
        auto &files = listDirFontFiles(dir, dirCache);
        for (const auto &file : files) {
            std::string lowerPath = file;
            for (char &c : lowerPath) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!seen.insert(lowerPath).second) continue;
            std::string stemNorm = normalizeFontName(kwik::fs::path(file).stem().string());
            for (const auto &root : roots) {
                if (root.empty() || stemNorm.size() < root.size() || stemNorm.compare(0, root.size(), root) != 0)
                    continue;
                int weight = 400;
                bool italic = false;
                if (!parseStyleSuffix(stemNorm.substr(root.size()), weight, italic)) continue;
                out.push_back(StyleCandidate{file, faceIndexHint, weight, italic});
                break;
            }
        }
    }
    return out;
}

/** @brief 同字重候选优先级：TTF/TTC 优先于 OTF（对齐既有扩展探测序 .ttf→.otf→.ttc） */
int styleCandidatePriority(const std::string &path) {
    std::string ext = kwik::fs::path(path).extension().string();
    for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".ttf") return 0;
    if (ext == ".ttc") return 1;
    if (ext == ".otf") return 2;
    return 3;
}

/** @brief 按字重/斜体选最接近候选（无匹配斜体候选时返回 false 走伪斜体兜底） */
bool chooseStyleCandidate(const std::vector<StyleCandidate> &candidates, int targetWeight, bool wantItalic,
                          StyleCandidate &out) {
    const StyleCandidate *best = nullptr;
    int bestDist = std::numeric_limits<int>::max();
    int bestPriority = std::numeric_limits<int>::max();
    for (const auto &c : candidates) {
        if (c.italic != wantItalic) continue;
        int dist = std::abs(c.weight - targetWeight);
        int prio = styleCandidatePriority(c.path);
        if (!best || dist < bestDist || (dist == bestDist && prio < bestPriority)) {
            best = &c;
            bestDist = dist;
            bestPriority = prio;
        }
    }
    if (!best) return false;
    out = *best;
    return true;
}

std::vector<std::string> buildFamilyRoots(const std::string &familyNorm, const std::string &extraStem = {}) {
    std::vector<std::string> roots;
    auto addRoot = [&](const std::string &root) {
        if (root.empty()) return;
        if (std::find(roots.begin(), roots.end(), root) == roots.end()) roots.push_back(root);
    };
    if (!familyNorm.empty()) {
        std::string base = stripFamilyStyleSuffix(familyNorm);
        addRoot(aliasRootFor(familyNorm));
        addRoot(aliasRootFor(base));
        addRoot(base);
    }
    if (!extraStem.empty()) {
        std::string stem = stripFamilyStyleSuffix(extraStem);
        addRoot(aliasRootFor(stem));
        addRoot(stem);
    }
    return roots;
}

int clampWeightNumeric(int weight) { return std::clamp(weight, 100, 900); }

/** @brief 字体文件路径规范化为绝对/统一分隔形式，保证同文件经字族扫描与直接路径命中同一缓存键 */
std::string canonicalFontPath(const std::string &path) {
    std::error_code ec;
    kwik::fs::path canon = kwik::weaklyCanonical(kwik::fs::path(path), ec);
    if (!ec && !canon.empty()) return canon.string();
    return kwik::lexicallyNormal(kwik::fs::path(path)).string();
}

}    // namespace

FontManager::FontManager() {
    FT_Error err = FT_Init_FreeType(&ftLib_);
    if (err) {
        ftLib_ = nullptr;
        return;
    }
}

FontManager::~FontManager() {
    faces_.clear();
    if (ftLib_) {
        FT_Done_FreeType(ftLib_);
        ftLib_ = nullptr;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// 字体注册与查询
// ═══════════════════════════════════════════════════════════════════════════
FontId FontManager::activeFont() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return activeFont_;
}

void FontManager::setActiveFont(FontId fid) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    activeFont_ = fid;
}

FontId FontManager::createOrGetFaceLocked(const std::string &resolvedIn, int faceIndex, int numericWeight) {
    if (resolvedIn.empty() || ftLib_ == nullptr) return kInvalidFontId;
    const std::string resolved = canonicalFontPath(resolvedIn);
    const int want = clampWeightNumeric(numericWeight);
    const std::string pathKey = resolved + "#" + std::to_string(faceIndex);
    auto varIt = pathVariable_.find(pathKey);
    const bool knownVar = varIt != pathVariable_.end();
    const bool variableHint = knownVar && varIt->second;
    const std::string weightedKey = pathKey + "#w" + std::to_string(want);
    const std::string preKey = variableHint ? weightedKey : pathKey;
    if (auto existing = pathToId_.find(preKey); existing != pathToId_.end()) return existing->second;

    // 构造字面：VF 按 weight 写入 wght 轴；静态文件忽略 weight（由同族变体路径区分）
    auto face = std::make_unique<FreeTypeTextFace>(ftLib_, resolved, faceIndex, want);
    if (!face->harfbuzzFont()) return kInvalidFontId;

    const bool variable = face->hasWeightAxis();
    const std::string finalKey = variable ? weightedKey : pathKey;
    if (!knownVar) pathVariable_.emplace(pathKey, variable);
    if (auto existing = pathToId_.find(finalKey); existing != pathToId_.end()) return existing->second;

    FaceRecord rec;
    rec.path = resolved;
    rec.faceIndex = faceIndex;
    rec.numericWeight = variable ? face->requestedWeight() : 400;
    rec.variableWeight = variable;
    rec.italicFace = face->isItalicFace();
    rec.familyNorm = normalizeFontName(std::string(face->familyName()));

    FontId id = nextId_++;
    faces_.push_back(std::move(face));
    faceRecords_.push_back(std::move(rec));
    pathToId_[finalKey] = id;
    if (activeFont_ == kInvalidFontId) activeFont_ = id;
    return id;
}

FontId FontManager::loadFont(const std::string &path, int faceIndex, int weight) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const int want = clampWeightNumeric(weight);
    // 名字→id 记忆化：loadFont 被每个文本元素每帧调用，未命中缓存时
    // resolveFontPath 的探测性文件开关/目录扫描是纯磁盘 IO 开销；命中即免探测。
    // 失败不缓存（保留重试，如字体文件后到的场景）
    const std::string nameKey =
        path + "#" + std::to_string(faceIndex) + "#" + std::to_string(want);
    if (auto nit = nameToId_.find(nameKey); nit != nameToId_.end()) return nit->second;

    std::string resolved = resolveFontPath(path);
    if (resolved.empty()) return kInvalidFontId;

    FontId id = createOrGetFaceLocked(resolved, faceIndex, want);
    if (id != kInvalidFontId) nameToId_[nameKey] = id;
    return id;
}

void FontManager::addFontDir(const std::string &dir) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!dir.empty()) fontDirs_.push_back(dir);
}

FontId FontManager::loadSystemDefaultFont() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    // 主字体 = 平台系统默认多候选依次尝试（见文件头）；全部缺失时返回无效 id：
    // 嵌入式 drm/fbdev 等无系统字体环境由调用方回退仓库自带字体
    for (const auto &candidate : systemDefaultFontCandidates()) {
        FontId id = loadFont(candidate);
        if (id != kInvalidFontId) return id;
    }
    return kInvalidFontId;
}

std::string FontManager::resolveFontPath(const std::string &name) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (name.empty()) return {};
    // ① 直接路径 / 显式文件名（保留旧行为优先）
    {
        std::ifstream test(name, std::ios::binary);
        if (test.good()) return name;
    }
    static const char *exts[] = {"", ".ttf", ".otf", ".ttc"};
    for (auto &dir : fontDirs_) {
        for (auto *ext : exts) {
            std::string full = dir + "/" + name + ext;
            std::ifstream f(full, std::ios::binary);
            if (f.good()) return full;
        }
    }
    // ② 字族名 → 平台字体目录/配置字体目录选面（Arial / 微软雅黑 / Noto Sans SC 等）
    if (name.find('/') == std::string::npos && name.find('\\') == std::string::npos) {
        std::string familyNorm = normalizeFontName(name);
        if (!familyNorm.empty()) {
            std::vector<std::string> dirs = fontDirs_;
            for (const auto &d : platformFontDirs()) dirs.push_back(d);
            auto roots = buildFamilyRoots(familyNorm);
            auto candidates = collectStyleCandidates(roots, dirs, 0, dirFontFiles_);
            StyleCandidate best;
            if (chooseStyleCandidate(candidates, 400, false, best)) return best.path;
        }
    }
    // ③ 兜底系统默认字体（未知字族历史行为）：多候选取首个存在的文件
    for (const auto &sysDefault : systemDefaultFontCandidates()) {
        std::ifstream f(sysDefault, std::ios::binary);
        if (f.good()) return sysDefault;
    }
    return {};
}

FontId FontManager::findFont(const std::string &familyName) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (familyName.empty()) return activeFont_;
    std::string want = normalizeFontName(familyName);
    for (std::size_t i = 0; i < faceRecords_.size(); i++) {
        const std::string &recNorm = faceRecords_[i].familyNorm;
        if (recNorm == want || stripFamilyStyleSuffix(recNorm) == want) return (FontId)(i + 1);
    }
    return activeFont_;
}

TextFace *FontManager::getFace(FontId fid) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (fid == kInvalidFontId || fid > faces_.size()) return nullptr;
    return faces_[fid - 1].get();
}

// ═══════════════════════════════════════════════════════════════════════════
// 字重/字形样式选面（9 档真实字重 + 真实斜体字面优先）
// ═══════════════════════════════════════════════════════════════════════════
FontId FontManager::resolveStyleFont(FontId base, int fontWeight, int fontStyle) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (base == kInvalidFontId || base > faceRecords_.size()) return base;
    const int wi = std::clamp(fontWeight, 0, 8);
    const int si = (fontStyle == 0) ? 0 : 1;    // Italic/Oblique 语义共用斜体字面选择
    const std::uint64_t cacheKey =
        (static_cast<std::uint64_t>(base) << 16) | (static_cast<std::uint64_t>(wi) << 4) |
        static_cast<std::uint64_t>(si);
    if (auto it = styleCache_.find(cacheKey); it != styleCache_.end()) return it->second;

    const FaceRecord baseRec = faceRecords_[base - 1];
    const int targetWeight = (wi + 1) * 100;
    const bool wantItalic = si != 0;
    FontId result = base;

    if (!baseRec.variableWeight && !baseRec.italicFace && !wantItalic && targetWeight == 400) {
        // 默认 Regular/Normal 快速路径：loadFont/resolveFontPath 已按 400 选定基字面，
        // 避免每个文本首次排版都扫描系统字体目录
        result = base;
    } else if (baseRec.variableWeight) {
        // 可变字体：同一文件按目标 CSS 数值字重设 wght 轴，缓存独立 FontId
        if (targetWeight == baseRec.numericWeight && (!wantItalic || baseRec.italicFace)) {
            result = base;
        } else {
            FontId variant = createOrGetFaceLocked(baseRec.path, baseRec.faceIndex, targetWeight);
            if (variant != kInvalidFontId) result = variant;
        }
    } else {
        // 静态字族：在基础文件所在目录 + fontDirs + 平台字体目录找同族变体
        std::vector<std::string> dirs;
        if (!baseRec.path.empty()) {
            std::string parent = kwik::fs::path(baseRec.path).parent_path().string();
            if (!parent.empty()) dirs.push_back(parent);
        }
        for (const auto &d : fontDirs_) dirs.push_back(d);
        for (const auto &d : platformFontDirs()) dirs.push_back(d);
        std::string baseStem = baseRec.path.empty()
                                   ? std::string{}
                                   : normalizeFontName(kwik::fs::path(baseRec.path).stem().string());
        auto roots = buildFamilyRoots(baseRec.familyNorm, baseStem);
        auto candidates = collectStyleCandidates(roots, dirs, baseRec.faceIndex, dirFontFiles_);
        StyleCandidate best;
        if (chooseStyleCandidate(candidates, targetWeight, wantItalic, best)) {
            FontId variant = createOrGetFaceLocked(best.path, best.faceIndex, best.weight);
            if (variant != kInvalidFontId) result = variant;
        }
    }

    styleCache_[cacheKey] = result;
    // 同族样式字面继承基础字体的系统回退链（加粗/轻体缺字仍回落 emoji/系统默认）
    if (result != kInvalidFontId && result != base) {
        auto fb = fallbackChain_.find(base);
        if (fb != fallbackChain_.end() && fallbackChain_.find(result) == fallbackChain_.end()) {
            fallbackChain_[result] = fb->second;
        }
    }
    return result;
}

bool FontManager::isItalicFace(FontId fid) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (fid == kInvalidFontId || fid > faceRecords_.size()) return false;
    return faceRecords_[fid - 1].italicFace;
}

// ═══════════════════════════════════════════════════════════════════════════
// 字体回退
// ═══════════════════════════════════════════════════════════════════════════
void FontManager::setFallback(FontId primary, FontId fallback) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    fallbackChain_[primary] = fallback;
}

FontId FontManager::resolveForCodepoint(FontId primary, std::uint32_t codepoint) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    // 链式回退：主字体无该字形 → 逐级找首个含字形的字体（hop 上限防环）
    FontId cur = primary;
    for (int hop = 0; hop < 8 && cur != kInvalidFontId; ++hop) {
        auto *face = getFace(cur);
        if (face && face->hasGlyph(codepoint)) return cur;
        auto it = fallbackChain_.find(cur);
        if (it == fallbackChain_.end()) break;
        cur = it->second;
    }
    return primary;
}

void FontManager::registerSystemFallbacks(FontId primary) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (primary == kInvalidFontId) return;
    // 系统回退链：emoji → 系统默认。按平台多候选查找，缺失（平台无该字体）
    // 静默跳过，链为空时 shaper 行为同旧（无回退）
    FontId emoji = kInvalidFontId;
    for (const auto &candidate : systemEmojiFontCandidates()) {
        emoji = loadFont(candidate);
        if (emoji != kInvalidFontId) break;
    }
    if (emoji != kInvalidFontId && emoji != primary) setFallback(primary, emoji);

    FontId sysId = loadSystemDefaultFont();
    if (sysId != kInvalidFontId && sysId != primary) {
        if (emoji != kInvalidFontId && emoji != sysId) {
            setFallback(emoji, sysId);          // 主 → emoji → 系统默认
        } else if (emoji == kInvalidFontId) {
            setFallback(primary, sysId);        // 主 → 系统默认
        }
    }
    // 已解析的样式变体同步继承回退链（热路径下字体初始化后先于样式解析通常为空，
    // 此处兜底同步已存在变体）
    auto baseFb = fallbackChain_.find(primary);
    if (baseFb != fallbackChain_.end()) {
        for (const auto &[key, varId] : styleCache_) {
            FontId baseId = static_cast<FontId>(key >> 16);
            if (baseId == primary && varId != kInvalidFontId && varId != primary) {
                fallbackChain_.emplace(varId, baseFb->second);
            }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// 字体度量
// ═══════════════════════════════════════════════════════════════════════════
FontMetrics FontManager::getMetrics(FontId font, float fontSize) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto face = getFace(font);
    return face ? face->getMetrics(fontSize) : FontMetrics{};
}
