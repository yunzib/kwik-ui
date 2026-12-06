
#include "kwik/element/animation/easing.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::starts_with（须在 import std 之后）

EasingConfig parseEasing(const std::string &desc) {
    EasingConfig cfg;
    if (desc == "linear")
        cfg.type = EasingConfig::Linear;
    else if (desc == "ease")
        cfg.type = EasingConfig::Ease;
    else if (desc == "easeIn")
        cfg.type = EasingConfig::EaseIn;
    else if (desc == "easeOut")
        cfg.type = EasingConfig::EaseOut;
    else if (desc == "easeInOut")
        cfg.type = EasingConfig::EaseInOut;
    else if (kwik::starts_with(desc, "spring(")) {
        cfg.type = EasingConfig::Spring;
        // "spring(100,10)" → stiffness=100, damping=10
        // libc++（NDK r27）对浮点 from_chars = delete（libstdc++ 有实现，故
        // mingw 两树未暴露）——按 typedToFloat 先例走 strtof，全量消耗才算
        // 成功（语义对齐原 from_chars+ec 检查）
        auto start = desc.find('(') + 1;
        auto comma = desc.find(',', start);
        auto end = comma == std::string::npos ? std::string::npos : desc.find(')', comma);
        if (comma != std::string::npos && end != std::string::npos) {
            std::string s1 = desc.substr(start, comma - start);
            std::string s2 = desc.substr(comma + 1, end - comma - 1);
            char *e1 = nullptr;
            char *e2 = nullptr;
            cfg.stiffness = std::strtof(s1.c_str(), &e1);
            cfg.damping = std::strtof(s2.c_str(), &e2);
            if (e1 == s1.c_str() || *e1 != '\0' || e2 == s2.c_str() || *e2 != '\0') {
                Log::warn("[easing] 解析 spring 参数失败: {}", desc);
                cfg.type = EasingConfig::Ease;   // 解析失败回退到 ease
                cfg.stiffness = 100.0f;
                cfg.damping = 10.0f;
            }
        } else {
            Log::warn("[easing] 解析 spring 参数失败: {}", desc);
            cfg.type = EasingConfig::Ease;
            cfg.stiffness = 100.0f;
            cfg.damping = 10.0f;
        }
    }
    // 否则保持默认 cfg.type = Ease
    return cfg;
}

static float applyBezier(float t, float p1x, float p1y, float p2x, float p2y) {
    // 使用 Newton-Raphson 求 t 对应的 x 位置上的 y 值
    float u = t;
    for (int i = 0; i < 8; ++i) {
        float mt = 1.0f - u;
        float x = 3.0f * u * mt * mt * p1x + 3.0f * u * u * mt * p2x + u * u * u;
        float dx = 3.0f * mt * mt * p1x + 6.0f * u * mt * (p2x - p1x) + 3.0f * u * u * (1.0f - p2x);
        if (std::abs(dx) < 1e-6f) break;
        u -= (x - t) / dx;
    }
    u = std::clamp(u, 0.0f, 1.0f);
    float mt = 1.0f - u;
    return 3.0f * u * mt * mt * p1y + 3.0f * u * u * mt * p2y + u * u * u;
}

float applyEasing(float t, const EasingConfig &cfg) {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (cfg.type) {
    case EasingConfig::Linear: return t;
    case EasingConfig::Ease: return applyBezier(t, 0.25f, 0.1f, 0.25f, 1.0f);
    case EasingConfig::EaseIn: return applyBezier(t, 0.42f, 0.0f, 1.0f, 1.0f);
    case EasingConfig::EaseOut: return applyBezier(t, 0.0f, 0.0f, 0.58f, 1.0f);
    case EasingConfig::EaseInOut: return applyBezier(t, 0.42f, 0.0f, 0.58f, 1.0f);
    case EasingConfig::CubicBezier: return applyBezier(t, cfg.p1x, cfg.p1y, cfg.p2x, cfg.p2y);
    case EasingConfig::Spring: {
        // 弹簧: 过阻尼二阶系统
        float s = cfg.stiffness;
        float d = cfg.damping;
        float beta = d / (2.0f * std::sqrt(s));
        if (beta < 1.0f) {
            // 欠阻尼: 振荡衰减
            float w = std::sqrt(s * (1.0f - beta * beta));
            float phi = std::atan2(w, beta * std::sqrt(s));
            return 1.0f - std::exp(-beta * std::sqrt(s) * t) * std::sin(w * t + phi) / std::sin(phi);
        }
        // 临界/过阻尼
        float st = std::sqrt(s) * t;
        return 1.0f - std::exp(-d / 2.0f * t) * (1.0f + st);
    }
    }
    return t;
}
