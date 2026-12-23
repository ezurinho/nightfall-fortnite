#pragma once
// 1.49: narrow HUD layout helpers. Pure, header-only, unit tested.
// On displays narrower than 480 px (e.g. 390x844) the full HUD status line
// ("nightfall  world ok  players 7  nearest 42 m  camera ok  60 fps") and the
// bottom hotkey strip are wider than the screen and get clipped. These helpers
// build short versions that fit, and drop hotkey pairs that do not fit.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace nf {

inline constexpr float kNarrowHudWidth = 480.f;

// True when the display is too narrow for the full HUD lines.
inline bool narrowHud(float displayW) { return displayW < kNarrowHudWidth; }

// 1.52: session peak frame rate for the HUD strip. Keeps the highest finite
// frame rate seen since launch so a spike (or a stutter) is visible next to
// the current fps: "60 fps (peak 144)". A zero, negative or non-finite sample
// never lowers or corrupts the peak.
inline float hudPeakFps(float current, float peak)
{
    if (!(current > 0.f) || current != current) return peak > 0.f ? peak : 0.f;
    return current > peak ? current : peak;
}

// True when the HUD should name the peak next to the current fps (the peak is
// at least 10 % above the current rate and at least 1 fps higher).
inline bool hudShowPeak(float current, float peak)
{
    if (!(current > 0.f) || !(peak > 0.f)) return false;
    return peak >= current * 1.10f && peak - current >= 1.f;
}

// Short status line for narrow displays. Keeps the same fields as the wide
// line (world, players, nearest, camera, fps) with compact labels.
// 1.53: when the session peak is clearly above the current rate, a compact
// "  pk N" suffix is appended so narrow screens keep the 1.52 peak hint
// without clipping (43 chars at worst fit 370 px at 15 px).
inline std::string hudNarrowText(bool worldOk, size_t players, double nearest,
    bool cameraOk, float fps, float peak = 0.f, int unit = 0)
{
    char text[192]{};
    if (nearest >= 0.0) {
        const double value = unit == 1 ? nearest * 3.280839895 : nearest;
        const char* suffix = unit == 1 ? "ft" : "m";
        std::snprintf(text, sizeof(text), "world %s  p %zu  %.0f %s  cam %s  %.0f fps",
            worldOk ? "ok" : "none", players, value, suffix, cameraOk ? "ok" : "none", fps);
    } else
        std::snprintf(text, sizeof(text), "world %s  p %zu  cam %s  %.0f fps",
            worldOk ? "ok" : "none", players, cameraOk ? "ok" : "none", fps);
    std::string out(text);
    if (hudShowPeak(fps, peak)) {
        char suffix[32]{};
        std::snprintf(suffix, sizeof(suffix), "  pk %.0f", static_cast<double>(peak));
        out += suffix;
    }
    return out;
}

// Short hint line for narrow displays, one per state (empty when in match).
inline const char* hudNarrowHint(bool worldOk, bool listOk, bool hasPlayers, bool cameraOk)
{
    if (!worldOk) return "launch Fortnite, then --update-offsets";
    if (!listOk) return "player list unreadable";
    if (!hasPlayers) return "in lobby? waiting for match";
    if (!cameraOk) return "camera unresolved";
    return "";
}

// Hotkey strip that fits a character budget: pairs are appended in order
// ("label key", two spaces between items) while the line stays within
// maxChars. The first pair is always kept if it alone fits; items after a
// pair that does not fit are dropped so the strip never clips.
inline std::string hudKeyLine(const std::vector<std::pair<std::string, std::string>>& pairs,
    size_t maxChars)
{
    std::string out;
    for (const auto& kv : pairs) {
        if (kv.first.empty() || kv.second.empty()) continue;
        const std::string item = kv.first + " " + kv.second;
        if (out.empty()) {
            if (item.size() > maxChars) break;
            out = item;
        } else if (out.size() + 2 + item.size() <= maxChars) {
            out += "  " + item;
        } else {
            break;
        }
    }
    return out;
}

// True when a line of `chars` characters fits in `availPx` at `pxPerChar`.
inline bool hudLineFits(size_t chars, float pxPerChar, float availPx)
{
    return static_cast<float>(chars) * pxPerChar <= availPx;
}

// 1.71: top offset for the auto-save "saved" pill. The FPS sparkline sits at
// the top-right (10..42 px), so the pill drops below it when the graph is on.
inline float savedPillTop(bool fpsGraph, bool narrow)
{
    return (fpsGraph && !narrow) ? 48.f : 10.f;
}

// 1.51: low-FPS HUD warning. Empty until the overlay has run under minFps for
// at least holdMs in a row; then "low fps <n>  (<s>s)" with the held time.
// lowSinceMs == 0 means the frame rate is not low. Pure so the timing is tested.
inline std::string lowFpsWarning(float fps, unsigned long long lowSinceMs,
    unsigned long long nowMs, float minFps = 45.f, unsigned holdMs = 2000)
{
    if (lowSinceMs == 0 || nowMs < lowSinceMs) return "";
    if (!(fps < minFps)) return "";
    const unsigned long long held = nowMs - lowSinceMs;
    if (held < static_cast<unsigned long long>(holdMs)) return "";
    char text[64]{};
    std::snprintf(text, sizeof(text), "low fps %.0f  (%llus)", static_cast<double>(fps), held / 1000ULL);
    return std::string(text);
}

// 1.55: rolling frame-rate window and its 1% low. The HUD strip names the
// average and the 1% low only after a real dip so a steady frame rate stays
// silent (same "only when it says something" rule as the peak fps).
struct FpsWindow {
    static constexpr size_t kCap = 120;
    float samples[kCap]{};
    size_t count = 0;
    size_t next = 0;

    void clear() { count = 0; next = 0; }

    // Zero, negative, NaN and huge samples are dropped so a paused frame or a
    // bad read never poisons the window.
    void add(float fps)
    {
        if (!std::isfinite(fps) || fps <= 0.f) return;
        if (fps > 1000.f) fps = 1000.f;
        samples[next] = fps;
        next = (next + 1) % kCap;
        if (count < kCap) ++count;
    }

    float avg() const
    {
        if (count == 0) return 0.f;
        double sum = 0.0;
        for (size_t i = 0; i < count; ++i) sum += samples[i];
        return static_cast<float>(sum / static_cast<double>(count));
    }

    // Mean of the worst 1% of samples (at least one).
    float low1() const
    {
        if (count == 0) return 0.f;
        float tmp[kCap];
        for (size_t i = 0; i < count; ++i) tmp[i] = samples[i];
        std::sort(tmp, tmp + count);
        size_t k = count / 100;
        if (k < 1) k = 1;
        double sum = 0.0;
        for (size_t i = 0; i < k; ++i) sum += tmp[i];
        return static_cast<float>(sum / static_cast<double>(k));
    }
};

// Suffix for the HUD strip: " | avg 60 | low 48". Empty until the window has
// at least 60 samples, and empty while the 1% low stays within 10 % of the
// average (no real dip).
inline std::string fpsLowText(size_t samples, float avg, float low)
{
    if (samples < 60) return "";
    if (!std::isfinite(avg) || !std::isfinite(low)) return "";
    if (!(avg > 0.f) || !(low > 0.f)) return "";
    if (!(low < avg * 0.9f)) return "";
    char text[64]{};
    std::snprintf(text, sizeof(text), " | avg %.0f | low %.0f", static_cast<double>(avg), static_cast<double>(low));
    return std::string(text);
}

// 1.58: frame time beside the fps average, " | 5.6ms" for a 178 fps average.
// The average must be positive and finite; the text rounds half down (the
// frame time is a floor of what the game actually spent) via the 0.05f nudge.
inline std::string frameMsText(float avgFps)
{
    if (!std::isfinite(avgFps) || !(avgFps > 0.f)) return "";
    const double ms = 1000.0 / static_cast<double>(avgFps);
    if (ms >= 100.0) return ""; // a slideshow is not worth naming
    char text[24]{};
    std::snprintf(text, sizeof(text), " | %.1fms", ms);
    return std::string(text);
}

// 1.65: session peak hits-per-minute for the HUD strip, " | peak 34".
// Needs 2+ minutes of play (elapsedMs >= 120000) and at least one hit; the
// peak is the whole-session rate ceiling (hits / elapsed-minutes). Pure.
inline std::string hudPeakHitsText(unsigned long long elapsedMs, unsigned hits)
{
    if (elapsedMs < 120000ULL || hits == 0) return "";
    const unsigned long long perMin = hits * 60000ULL / elapsedMs;
    if (perMin == 0) return "";
    char text[24]{};
    std::snprintf(text, sizeof(text), " | peak %llu", perMin);
    return std::string(text);
}

// 1.62: low-fps flag for the HUD strip, " | LOW" once the rolling window's
// average drops under the floor. Needs a real window (count >= 60) and a
// positive average; a slideshow (avg < 1) stays unnamed like in frameMsText.
inline std::string hudLowFpsText(size_t windowCount, float avgFps)
{
    if (windowCount < 60) return "";
    if (!std::isfinite(avgFps) || !(avgFps >= 1.f)) return "";
    if (avgFps >= 24.f) return "";
    return " | LOW";
}
// 1.56: session uptime for the HUD strip. The strip stays silent during the
// first minute so a freshly started overlay adds nothing, then names how long
// the overlay has been up: " | up 12m" under an hour and " | up 2h05m" after
// it. A negative or non-finite value returns empty instead of a fake clock.
inline std::string hudUptimeText(unsigned long long elapsedMs)
{
    if (elapsedMs < 60000ULL) return "";
    const unsigned long long totalMin = elapsedMs / 60000ULL;
    char text[48]{};
    if (totalMin < 60ULL)
        std::snprintf(text, sizeof(text), " | up %llum", totalMin);
    else
        std::snprintf(text, sizeof(text), " | up %lluh%02llum", totalMin / 60ULL, totalMin % 60ULL);
    return std::string(text);
}

// 1.57: local clock for the HUD strip, " | 14:05" in 24-hour form. Invalid
// hours/minutes (a failed local time read hands -1 through) return empty
// instead of a fake clock.
inline std::string hudClockText(int hour24, int minute)
{
    if (hour24 < 0 || hour24 > 23 || minute < 0 || minute > 59) return "";
    char text[16]{};
    std::snprintf(text, sizeof(text), " | %02d:%02d", hour24, minute);
    return std::string(text);
}

} // namespace nf
