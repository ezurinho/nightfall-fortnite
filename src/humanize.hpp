#pragma once

// Pure, header-only humanization helpers for the aim and trigger paths.
// No Windows headers: tests compile this on its own.

#include <cmath>
#include <cstdint>

namespace nf {

// xorshift64* generator. Small, fast, deterministic for a given seed.
struct HumanRng {
    uint64_t state;

    explicit HumanRng(uint64_t seed = 0x9E3779B97F4A7C15ull)
        : state(seed ? seed : 0x9E3779B97F4A7C15ull) {}

    uint32_t next()
    {
        uint64_t x = state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        state = x;
        return static_cast<uint32_t>((x * 0x2545F4914F6CDD1Dull) >> 32);
    }

    double uniform()
    {
        return static_cast<double>(next()) / 4294967296.0;
    }

    double range(double lo, double hi)
    {
        if (!std::isfinite(lo) || !std::isfinite(hi)) return 0.0;
        if (hi < lo) return range(hi, lo);
        return lo + uniform() * (hi - lo);
    }
};

// curve: 0 linear (1/smooth), 1 ease-out (slow near the target, faster far away),
//        2 ease-in-out. smooth is clamped to >= 1. distancePx is the current error.
inline float aimCurveFactor(float distancePx, float smooth, int curve)
{
    if (!std::isfinite(smooth) || smooth < 1.f) smooth = 1.f;
    float d = std::fabs(distancePx);
    if (!std::isfinite(d)) d = 0.f;
    const float linear = 1.f / smooth;

    if (curve == 1) {
        float t = d / 200.f;
        if (t < 0.f) t = 0.f;
        if (t > 1.f) t = 1.f;
        return linear * (0.55f + 0.9f * t);
    }
    if (curve == 2) {
        float t = d / 200.f;
        if (t < 0.f) t = 0.f;
        if (t > 1.f) t = 1.f;
        const float ease = t * t * (3.f - 2.f * t);
        return linear * (0.4f + 1.2f * ease);
    }
    return linear;
}

// Computes the next relative mouse step towards (dxPx, dyPx): scaled by the curve,
// then adds random jitter in [-jitterPx, jitterPx] on each axis when jitterPx > 0.
inline void humanAimStep(float dxPx, float dyPx, float smooth, int curve, float jitterPx,
    HumanRng& rng, float& outX, float& outY)
{
    if (!std::isfinite(dxPx)) dxPx = 0.f;
    if (!std::isfinite(dyPx)) dyPx = 0.f;
    if (!std::isfinite(smooth) || smooth < 1.f) smooth = 1.f;
    if (!std::isfinite(jitterPx) || jitterPx < 0.f) jitterPx = 0.f;

    const float distance = std::sqrt(dxPx * dxPx + dyPx * dyPx);
    const float factor = aimCurveFactor(distance, smooth, curve);
    float x = dxPx * factor;
    float y = dyPx * factor;

    if (jitterPx > 0.f) {
        x += static_cast<float>(rng.range(-static_cast<double>(jitterPx), static_cast<double>(jitterPx)));
        y += static_cast<float>(rng.range(-static_cast<double>(jitterPx), static_cast<double>(jitterPx)));
    }
    outX = std::isfinite(x) ? x : 0.f;
    outY = std::isfinite(y) ? y : 0.f;
}

// 1.4: fractional-pixel accumulator. Move the mouse by whole pixels and keep
// the leftover fraction, so slow smoothing does not lose the remainder to
// integer rounding (research item 4: "aim pixels lost to integer rounding").
struct PixelAccumulator {
    float x = 0.f;
    float y = 0.f;

    void add(float dx, float dy)
    {
        if (std::isfinite(dx)) x += dx;
        if (std::isfinite(dy)) y += dy;
    }

    // Returns the integer pixels to send now and keeps the remainder.
    void take(int& outX, int& outY)
    {
        outX = static_cast<int>(std::trunc(x));
        outY = static_cast<int>(std::trunc(y));
        x -= static_cast<float>(outX);
        y -= static_cast<float>(outY);
    }

    void reset()
    {
        x = 0.f;
        y = 0.f;
    }
};

// 1.4: idle/panic backoff for the worker loop. Panic or a game that is not
// attached sleeps the longest, an idle/unfocused game a middle interval and an
// active feature a short tick (research item 1).
inline int workerIntervalMs(bool panic, bool hidden, bool foreground, bool anyFeature)
{
    if (panic || hidden) return 200;
    if (!foreground || !anyFeature) return 40;
    return 6;
}

// 1.4: humanized spacing for the worker loop. Adds jitter inside the interval
// so the read cadence is not a perfect clock (research item 1: "jitter +-1-2 ms
// so the cadence is not a perfect clock"). Deterministic for a given rng.
inline int jitteredIntervalMs(int baseMs, HumanRng& rng)
{
    if (baseMs <= 1) return baseMs;
    const int spread = baseMs >= 20 ? 2 : 1;
    const int delta = static_cast<int>(rng.range(-static_cast<double>(spread), static_cast<double>(spread) + 1.0));
    const int out = baseMs + delta;
    return out < 1 ? 1 : out;
}

// 1.25: beep cadence for sound alerts. True when a beep may start now: the
// last beep is at least minGapMs old. Pure so the worker only owns the clock.
inline bool soundBeepAllowed(ULONGLONG nowTick, ULONGLONG lastBeepTick, unsigned minGapMs = 250)
{
    if (lastBeepTick == 0) return true;
    return nowTick >= lastBeepTick && (nowTick - lastBeepTick) >= minGapMs;
}

// 1.28: hit-marker visibility window. True during the windowMs after the
// marker started; both stamps are GetTickCount64 ms so the worker thread can
// set the start and the render thread can test it without a clock bridge.
// A stamp of 0 means "never fired".
inline bool hitMarkerVisible(unsigned long long nowTickMs, unsigned long long startedMs,
    unsigned windowMs = 180)
{
    if (startedMs == 0) return false;
    return nowTickMs >= startedMs && (nowTickMs - startedMs) < static_cast<unsigned long long>(windowMs);
}

// 1.43: hit-marker streak — consecutive trigger fires chained within
// chainMs bump the counter; a longer gap resets to 1. A zero last stamp is
// the first fire ever. Pure.
inline int hitStreakNext(int current, unsigned long long nowMs,
    unsigned long long lastMs, unsigned chainMs = 1000)
{
    if (lastMs == 0) return 1;
    if (nowMs < lastMs) return current + 1; // clock behind: keep chaining
    return (nowMs - lastMs) <= chainMs ? current + 1 : 1;
}

// 1.43: streak tint — ramps the marker toward gold as the streak grows,
// capped at 5. Pure.
inline unsigned hitStreakColor(int streak)
{
    // packed ABGR, same layout as IM_COL32(r,g,b,a) on little-endian
    if (streak <= 1) return 230u << 24 | 255u << 16 | 255u << 8 | 255u;
    const int capped = streak > 5 ? 5 : streak;
    const float tf = static_cast<float>(capped - 1) / 4.f;
    const unsigned g = static_cast<unsigned>(255 - static_cast<int>(tf * 90.f));
    const unsigned bl = static_cast<unsigned>(255 - static_cast<int>(tf * 255.f));
    return 230u << 24 | bl << 16 | g << 8 | 255u;
}

// 1.59: session hit total for the HUD strip, " | hits 27". Zero stays silent
// (an empty overlay adds nothing).
inline std::string hitsText(unsigned hits)
{
    if (hits == 0u) return "";
    char text[24]{};
    std::snprintf(text, sizeof(text), " | hits %u", hits);
    return std::string(text);
}

// 1.60: best chain of the session, " | best x12". A chain under 2 never
// names itself — a single hit is not a streak.
inline std::string bestStreakText(int best)
{
    if (best < 2) return "";
    char text[24]{};
    std::snprintf(text, sizeof(text), " | best x%d", best);
    return std::string(text);
}

// 1.28: FOV circle pulse scale when a target is locked: the ring breathes
// between 1.0x and 1.0x + kPulse using a sine of the clock. Unlocked -> 1.0.
inline float fovPulseScale(double nowSeconds, bool locked, float pulsePercent = 6.f)
{
    if (!locked) return 1.f;
    if (!std::isfinite(nowSeconds)) return 1.f;
    if (!std::isfinite(pulsePercent)) pulsePercent = 0.f;
    if (pulsePercent < 0.f) pulsePercent = 0.f;
    if (pulsePercent > 25.f) pulsePercent = 25.f;
    const double s = std::sin(nowSeconds * 6.283185307179586 / 1.2); // ~0.83 s cycle
    return 1.f + static_cast<float>(s) * pulsePercent / 100.f;
}

// 1.25: wave-out volume for a 0..100 percent setting mapped to 0..0xFFFF.
inline unsigned soundVolumeLevel(int percent)
{
    if (!std::isfinite(static_cast<double>(percent))) return 0u;
    int p = percent;
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return static_cast<unsigned>(p) * 0xFFFFu / 100u;
}

// baseMs <= 0 -> 0. Otherwise uniform in [base*0.65, base*1.35], rounded, min 0.
inline int humanReactionMs(int baseMs, HumanRng& rng)
{
    if (baseMs <= 0) return 0;
    const int value = static_cast<int>(std::lround(rng.range(baseMs * 0.65, baseMs * 1.35)));
    return value < 0 ? 0 : value;
}

// baseMs <= 0 -> 0. Otherwise uniform in [base*0.6, base*1.4], rounded, min 0.
inline int humanClickDelay(int baseMs, HumanRng& rng)
{
    if (baseMs <= 0) return 0;
    const int value = static_cast<int>(std::lround(rng.range(baseMs * 0.6, baseMs * 1.4)));
    return value < 0 ? 0 : value;
}

// baseMs <= 0 -> 40. Otherwise uniform in [base*0.8, base*1.3], rounded, min 15.
inline int humanHoldMs(int baseMs, HumanRng& rng)
{
    if (baseMs <= 0) return 40;
    const int value = static_cast<int>(std::lround(rng.range(baseMs * 0.8, baseMs * 1.3)));
    return value < 15 ? 15 : value;
}

} // namespace nf
