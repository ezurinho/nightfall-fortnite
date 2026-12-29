#pragma once

// 1.4: pure ESP / radar helpers extracted so they are covered by tests.cpp
// without a game or overlay. Header-only, no Windows headers.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "hudlayout.hpp"
#include "session_clock.hpp"

namespace nf {

// 1.86: distance units: 0 metres, 1 feet.
inline int distanceUnitCount() { return 2; }
inline const char* distanceUnitName(int unit) { return unit == 1 ? "Feet" : "Metres"; }
inline bool distanceUnitValid(int unit) { return unit >= 0 && unit <= distanceUnitCount() - 1; }
inline const char* distanceUnitSuffix(int unit) { return unit == 1 ? "ft" : "m"; }
inline double distanceUnitValue(double metres, int unit)
{
    if (!std::isfinite(metres)) return 0.0;
    if (!(metres >= 0.0)) metres = 0.0;
    return unit == 1 ? metres * 3.280839895 : metres;
}
inline std::string distanceLabel(double metres, int unit, bool compact = false)
{
    const int value = static_cast<int>(std::lround(distanceUnitValue(metres, unit)));
    if (compact) return std::to_string(value) + distanceUnitSuffix(unit);
    return std::to_string(value) + " " + distanceUnitSuffix(unit);
}

// 1.4: radar blip. The old radar culled on a square (|x| > range || |z| > range)
// and then placed the dot outside the circle. This clamps to the circle radius
// and tells the caller when the blip sits on the rim (target beyond range).
struct RadarBlip {
    float x = 0.f;      // -1..1 relative to radius
    float y = 0.f;      // -1..1 relative to radius
    bool onEdge = false;
};

inline RadarBlip radarBlip(float lateralM, float forwardM, float range)
{
    RadarBlip out;
    if (!std::isfinite(lateralM) || !std::isfinite(forwardM) || !std::isfinite(range) || range <= 0.f)
        return out;
    float x = lateralM / range;
    float y = forwardM / range;
    const float len = std::sqrt(x * x + y * y);
    if (len > 1.f) {
        x /= len;
        y /= len;
        out.onEdge = true;
    }
    out.x = x;
    out.y = y;
    return out;
}

// 1.89: square radar blip. Each axis is clamped to -1..1 instead of the
// circular rim, so the corners of the square fill up.
inline RadarBlip radarBlipSquare(float lateralM, float forwardM, float range)
{
    RadarBlip out;
    if (!std::isfinite(lateralM) || !std::isfinite(forwardM) || !std::isfinite(range) || range <= 0.f)
        return out;
    float x = lateralM / range;
    float y = forwardM / range;
    if (x > 1.f) { x = 1.f; out.onEdge = true; }
    else if (x < -1.f) { x = -1.f; out.onEdge = true; }
    if (y > 1.f) { y = 1.f; out.onEdge = true; }
    else if (y < -1.f) { y = -1.f; out.onEdge = true; }
    out.x = x;
    out.y = y;
    return out;
}

// 1.4: feet-based box for a head and a feet point in screen space. The pelvis
// is not the feet: legs extend below it, so the box runs from just above the
// head to a bit below the feet point when feet are provided, or below the
// pelvis otherwise. Keeps the old behaviour usable when only the pelvis is read.
struct ScreenBox {
    float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
    float width() const { return right - left; }
    float height() const { return bottom - top; }
};

inline ScreenBox computeBox(float headX, float headY, float rootX, float rootY,
    bool hasFeet, float feetX, float feetY)
{
    (void)headX;
    ScreenBox box;
    float body = rootY - headY;
    if (body < 2.f) body = 2.f;
    box.top = headY - body * 0.08f;
    box.bottom = hasFeet ? feetY : rootY + body * 0.55f;
    if (hasFeet && box.bottom < box.top + 4.f) box.bottom = rootY + body * 0.55f;
    float boxHeight = box.bottom - box.top;
    if (boxHeight < 4.f) {
        // Degenerate projection (head and root on the same pixel): keep a
        // small readable box instead of a zero-width rectangle.
        box.bottom = box.top + 4.f;
        boxHeight = 4.f;
    }
    const float boxWidth = boxHeight * 0.45f;
    box.left = rootX - boxWidth * 0.5f;
    box.right = box.left + boxWidth;
    if (hasFeet && std::fabs(feetX - rootX) > boxWidth * 0.35f) {
        // Feet can be pushed sideways by a crouch or a lean; widen a little,
        // capped so a wild value cannot produce an enormous box.
        const float extra = std::min(std::fabs(feetX - rootX) * 0.4f, boxWidth * 0.5f);
        box.left -= extra;
        box.right += extra;
    }
    return box;
}

// 1.5: render-time visibility heuristic (public 44.x external method). A mesh
// updates LastRenderOnScreen when it was rendered recently; lastRender + 0.06
// >= lastSubmit means the actor was submitted and rendered on screen. Purely a
// heuristic, not a raycast; the offsets are optional and off when 0.
inline bool renderVisible(float lastSubmit, float lastRender, float window = 0.06f)
{
    if (!std::isfinite(lastSubmit) || !std::isfinite(lastRender)) return true;
    if (lastSubmit <= 0.f && lastRender <= 0.f) return true;
    return lastRender + window >= lastSubmit;
}

// 1.7: public 44.x visibility check (VisCheck.h): UWorld.Seconds - mesh
// LastRenderTime > 0.06 means the mesh was not rendered recently. Missing or
// zero fields mean "no data" and keep the player visible.
inline bool renderVisibleAt(double worldSeconds, float lastRenderTime, float window = 0.06f)
{
    if (!std::isfinite(worldSeconds) || !std::isfinite(lastRenderTime)) return true;
    if (worldSeconds <= 0.0 || lastRenderTime <= 0.f) return true;
    return (worldSeconds - static_cast<double>(lastRenderTime)) <= static_cast<double>(window);
}

// 1.7: chooses between two candidate LastRenderTime offsets (public dumps
// disagree between 0x328 and 0x32C on 44.10). A candidate is usable when it is
// a finite positive value not in the future and not absurdly old relative to
// the world clock. When both look usable the larger (most recent render) wins.
inline float pickRenderTime(double worldSeconds, float primary, float alt)
{
    const auto usable = [worldSeconds](float v) {
        if (!std::isfinite(v) || v <= 0.f) return false;
        if (!std::isfinite(worldSeconds) || worldSeconds <= 0.0) return true;
        const double diff = worldSeconds - static_cast<double>(v);
        return diff > -1.0 && diff < 3600.0;
    };
    const bool okPrimary = usable(primary);
    const bool okAlt = usable(alt);
    if (okPrimary && okAlt) return primary > alt ? primary : alt;
    if (okPrimary) return primary;
    if (okAlt) return alt;
    return 0.f;
}

// 1.5: counts duplicate key bindings among a list of virtual keys, so the
// Config tab can warn when two actions share the same key.
inline int keyConflictCount(const int* keys, int count)
{
    if (!keys || count <= 1) return 0;
    int conflicts = 0;
    for (int i = 0; i < count; ++i) {
        if (keys[i] <= 0) continue;
        for (int j = i + 1; j < count; ++j) {
            if (keys[j] == keys[i]) { ++conflicts; break; }
        }
    }
    return conflicts;
}

// 1.4: whether a player should be drawn, given the filter settings.
inline bool visiblePlayer(bool self, bool dying, bool bot, bool dbno, int team, int myTeam,
    bool teamCheck, bool showBots, bool showDbno, double distance, float maxDistance,
    bool visible = true, bool visibleOnly = false)
{
    if (self || dying) return false;
    if (visibleOnly && !visible) return false;
    if (!showBots && bot) return false;
    if (!showDbno && dbno) return false;
    if (teamCheck && myTeam >= 0 && team == myTeam) return false;
    if (maxDistance > 0.f && distance > maxDistance) return false;
    return true;
}

// 1.8: smart radar view (public 44.x external method: a drawn blip is "in the
// camera view" when |normalized screen x| < 0.9 and screen y < 0.9; the height
// term is screen.y - 0.01 * screen.x < 1.37, used by the map marker). Kept as
// a pure helper so tests can cover the boundary without a game.
struct SmartRadarView {
    bool inView = false;
    bool inMap = false;
};

inline SmartRadarView smartRadarView(float screenX, float screenY)
{
    SmartRadarView out;
    if (!std::isfinite(screenX) || !std::isfinite(screenY)) return out;
    out.inView = std::fabs(screenX) < 0.9f && screenY < 0.9f;
    out.inMap = (screenY - 0.01f * screenX) < 1.37f;
    return out;
}

// 1.8: smart radar blip. A player outside the circular range gets their blip
// clamped to the rim (radarBlip) and a marker colour class: 0 = target near,
// 1 = target beyond range (rim), 2 = not in camera view (hidden marker), so
// the radar can tell "off screen" from "far away".
inline int smartRadarClass(bool inView, bool onEdge, double distance, float maxDistance)
{
    if (!inView) return 2;
    if (onEdge || (maxDistance > 0.f && distance > static_cast<double>(maxDistance))) return 1;
    return 0;
}

// 1.8: returns a yaw angle in degrees (0..360) for a radar point relative to
// the origin, clockwise from forward, used for the compass tick on the rim.
inline float radarBearing(float lateralM, float forwardM)
{
    if (!std::isfinite(lateralM) || !std::isfinite(forwardM)) return 0.f;
    float deg = std::atan2(lateralM, forwardM) * 180.f / 3.14159265f;
    if (deg < 0.f) deg += 360.f;
    return deg;
}

// 1.8: page transition alpha for the micro-fade (0..1). Starts at 0 when the
// page changed and approaches 1 with a 14/s exponential, clamped so a slow
// frame never skips the animation.
inline float pageFadeAlpha(float current, float dt, bool changed)
{
    if (!std::isfinite(current)) current = 0.f;
    if (changed) return 0.f;
    if (!std::isfinite(dt) || dt <= 0.f) return current;
    const float step = dt > 0.25f ? 0.25f : dt;
    const float next = current + (1.f - current) * (1.f - std::exp(-14.f * step));
    return next > 0.999f ? 1.f : (next < 0.f ? 0.f : next);
}

// 1.8: ESP fade-in weight: a player that just appeared fades in so the
// overlay never pops hard. Same exponential as pageFadeAlpha, 18/s.
inline float espFadeAlpha(float current, float dt, bool appeared)
{
    if (appeared) return 0.f;
    return pageFadeAlpha(current, dt, false);
}

// 1.9: FOV arrow helper (classic external-cheat feature). For a player outside
// the screen the arrow sits on a circle around the crosshair, pointing at the
// player's bearing. Takes camera-relative delta (forward/right in metres) and
// the screen centre; returns the arrow anchor and angle in radians.
struct FovArrow {
    bool visible = false;   // true when the target is outside the circle
    float x = 0.f, y = 0.f; // anchor on the circle
    float angle = 0.f;      // atan2(dy, dx) radians
};

inline FovArrow fovArrow(float lateralM, float forwardM, float centerX, float centerY, float radius)
{
    FovArrow out;
    if (!std::isfinite(lateralM) || !std::isfinite(forwardM) || radius <= 0.f) return out;
    if (lateralM == 0.f && forwardM == 0.f) return out;
    // Screen y grows downward: forward maps to -y.
    const float dx = lateralM;
    const float dy = -forwardM;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-6f) return out;
    out.visible = true;
    out.x = centerX + (dx / len) * radius;
    out.y = centerY + (dy / len) * radius;
    out.angle = std::atan2(dy, dx);
    return out;
}

// 1.81: off-screen arrow radius. 0 means use the aim FOV, with the old 140 px
// fallback when the FOV is too small.
inline float fovArrowRadiusFor(float settingRadius, float aimFov)
{
    if (std::isfinite(settingRadius) && settingRadius > 0.f) return settingRadius;
    if (std::isfinite(aimFov) && aimFov > 40.f) return aimFov;
    return 140.f;
}

// 1.84: off-screen arrow styles: 0 triangle, 1 chevron, 2 outline.
inline int fovArrowStyleCount() { return 3; }
inline const char* fovArrowStyleName(int style)
{
    switch (style) {
    case 1: return "Chevron";
    case 2: return "Outline";
    default: return "Triangle";
    }
}
inline bool fovArrowStyleValid(int style) { return style >= 0 && style < fovArrowStyleCount(); }

// 1.81: target line from the crosshair to the locked target head.
struct TargetLine {
    bool visible = false;
    float x0 = 0.f, y0 = 0.f;
    float x1 = 0.f, y1 = 0.f;
};

inline TargetLine targetLineTo(float cx, float cy, float tx, float ty, bool enabled, bool valid)
{
    TargetLine out;
    if (!enabled || !valid) return out;
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(tx) || !std::isfinite(ty)) return out;
    out.visible = true;
    out.x0 = cx; out.y0 = cy;
    out.x1 = tx; out.y1 = ty;
    return out;
}

// 1.9: nearest enemy distance for the HUD chip. Returns -1 when none.
inline double nearestDistance(const double* distances, int count)
{
    if (!distances || count <= 0) return -1.0;
    double best = -1.0;
    for (int i = 0; i < count; ++i) {
        const double d = distances[i];
        if (!(d >= 0.0)) continue;
        if (best < 0.0 || d < best) best = d;
    }
    return best;
}



// 1.11: distance + name filters (pure, shared by ESP and aim filtering).
inline bool passesDistanceFilter(double distance, float minDistance)
{
    return minDistance <= 0.f || distance >= static_cast<double>(minDistance);
}

inline bool passesNameFilter(const std::string& name, const char* filter)
{
    if (!filter || filter[0] == '\0') return true;
    std::string hay = name, needle = filter;
    for (char& c : hay) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    for (char& c : needle) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return hay.find(needle) != std::string::npos;
}

// 1.11: loot rarity (0 grey .. 5 mythic) -> RGB color. Unknown tiers fall back to grey.
inline void rarityColor(int rarity, int& r, int& g, int& b)
{
    static const int kColors[6][3] = {
        { 160, 165, 175 }, // common
        { 90, 200, 110 },  // uncommon
        { 80, 150, 255 },  // rare
        { 180, 100, 255 }, // epic
        { 255, 190, 60 },  // legendary
        { 255, 110, 90 },  // mythic
    };
    const int i = rarity < 0 ? 0 : (rarity > 5 ? 5 : rarity);
    r = kColors[i][0];
    g = kColors[i][1];
    b = kColors[i][2];
}

// 1.11: short label for the loot item name (strips the BlueprintGeneratedClass prefix).
inline std::string lootShortName(const std::string& raw, size_t maxLen = 22)
{
    std::string out = raw;
    if (out.rfind("BP_", 0) == 0) out.erase(0, 3);
    if (out.size() > maxLen) out = out.substr(0, maxLen);
    return out;
}

// 1.11: team color: same team (or unknown) = cyan, enemies = red-ish, else neutral.
inline void teamColorRgb(int team, int myTeam, bool enabled, int& r, int& g, int& b)
{
    if (!enabled || myTeam < 0 || team < 0) { r = 235; g = 235; b = 240; return; }
    if (team == myTeam) { r = 90; g = 200; b = 235; return; }
    r = 245; g = 95; b = 95;
}

// 1.11: spectator count badge text.
inline std::string spectatorBadge(int count)
{
    if (count <= 0) return {};
    return "SPECTATORS " + std::to_string(count);
}

// 1.45: flash chip text with the live watcher count ("eyes" at one, "eyes xN"
// when more). Pure.
inline std::string spectatorChipText(int count)
{
    if (count <= 1) return "eyes";
    return "eyes x" + std::to_string(count);
}

// 1.16: ESP name label. Names are resolved on the read worker (zero decrypt on
// the render thread); when a name is blank (decryption unavailable), zeroDecrypt
// draws a neutral placeholder instead of nothing: "player #<index>", or "player"
// when the index is unknown (< 0). Without zeroDecrypt a blank name stays blank.
inline std::string namePlaceholder(const std::string& name, int index, bool zeroDecrypt)
{
    if (!name.empty()) return name;
    if (!zeroDecrypt) return name;
    if (index < 0) return "player";
    return "player #" + std::to_string(index);
}

// 1.15: locked target badge for the HUD. Empty when nothing is locked.
inline std::string targetBadge(const std::string& name, double distance, bool locked, int unit = 0)
{
    if (!locked) return "";
    std::string n = name.empty() ? std::string("target") : name;
    if (n.size() > 18) n = n.substr(0, 15) + "...";
    return "locked  " + n + "  " + distanceLabel(distance, unit);
}

// 1.16: null bullet fallback. When the locked aim target disappears, keep a
// soft fallback (last locked state) for up to 0.5 s instead of dropping aim
// immediately. Weight is the soft-steer factor used by gameplay; no memory
// reads are added, the caller only holds its existing target state.
struct NullFallbackDecision {
    bool useFallback = false;
    float weight = 0.f;
};

inline NullFallbackDecision nullFallback(bool targetLocked, bool fallbackAllowed, float lastLockAgeSeconds)
{
    if (!targetLocked && fallbackAllowed && std::isfinite(lastLockAgeSeconds)
        && lastLockAgeSeconds >= 0.f && lastLockAgeSeconds < 0.5f)
        return { true, 0.35f };
    return { false, 0.f };
}

// 1.18: color themes (named palettes; 0 = Aurora default purple kit, 1 = Midnight,
// 2 = Neon, 3 = Glass). Pure helpers so the ids and hex strings are unit tested.
inline int parseThemeId(const std::string& text)
{
    if (text == "midnight" || text == "1") return 1;
    if (text == "neon" || text == "2") return 2;
    if (text == "glass" || text == "3") return 3;
    if (text == "ember" || text == "4") return 4;
    return 0;
}
inline const char* themeName(int id)
{
    switch (id) {
    case 1: return "Midnight";
    case 2: return "Neon";
    case 3: return "Glass";
    case 4: return "Ember";
    default: return "Aurora";
    }
}
struct ThemePalette {
    float windowBg[3];
    float surface[3];
    float accent[3];
    float accentBright[3];
    float text[3];
};
inline ThemePalette themePalette(int id)
{
    switch (id) {
    case 1: return { { 0.035f, 0.043f, 0.078f }, { 0.063f, 0.078f, 0.133f }, { 0.29f, 0.42f, 0.87f }, { 0.55f, 0.67f, 0.98f }, { 0.88f, 0.90f, 0.96f } };
    case 2: return { { 0.043f, 0.024f, 0.063f }, { 0.086f, 0.051f, 0.114f }, { 1.00f, 0.27f, 0.72f }, { 1.00f, 0.55f, 0.85f }, { 0.96f, 0.92f, 0.98f } };
    case 3: return { { 0.078f, 0.086f, 0.106f }, { 0.133f, 0.145f, 0.176f }, { 0.45f, 0.85f, 0.90f }, { 0.70f, 0.94f, 0.96f }, { 0.92f, 0.95f, 0.98f } };
    case 4: return { { 0.078f, 0.055f, 0.047f }, { 0.125f, 0.086f, 0.071f }, { 1.00f, 0.56f, 0.36f }, { 1.00f, 0.75f, 0.60f }, { 0.96f, 0.93f, 0.90f } };
    default: return { { 0.071f, 0.071f, 0.078f }, { 0.110f, 0.114f, 0.133f }, { 0.679f, 0.561f, 0.914f }, { 0.792f, 0.710f, 0.980f }, { 0.871f, 0.871f, 0.886f } };
    }
}

// 1.14: HSV-ish hue wheel -> RGB 0..255 for the RGB accent cycle. phase wraps
// every 1.0 (0 = red, 0.33 = green, 0.66 = blue). Pure, covered by tests.
inline void hueRgb(float phase, int& r, int& g, int& b, float saturation = 0.70f, float value = 0.96f)
{
    float h = phase - std::floor(phase);
    if (h < 0.f) h += 1.f;
    if (saturation < 0.f) saturation = 0.f;
    if (saturation > 1.f) saturation = 1.f;
    if (value < 0.f) value = 0.f;
    if (value > 1.f) value = 1.f;
    const float c = value * saturation;
    const float hp = h * 6.f;
    const float x = c * (1.f - std::fabs(std::fmod(hp, 2.f) - 1.f));
    const float m = value - c;
    float rf = 0.f, gf = 0.f, bf = 0.f;
    switch (static_cast<int>(hp) % 6) {
    case 0: rf = c; gf = x; break;
    case 1: rf = x; gf = c; break;
    case 2: gf = c; bf = x; break;
    case 3: gf = x; bf = c; break;
    case 4: rf = x; bf = c; break;
    default: rf = c; bf = x; break;
    }
    r = static_cast<int>((rf + m) * 255.f + 0.5f);
    g = static_cast<int>((gf + m) * 255.f + 0.5f);
    b = static_cast<int>((bf + m) * 255.f + 0.5f);
}

// 1.17: radar blip radius by distance. A target on top of the player draws the
// largest dot (5 px), one at/beyond range the smallest (2 px), rounded to whole
// pixels. Invalid range (<= 0 / NaN / inf) or distance falls back to base.
inline int radarBlipSize(double distance, double range, int base = 3)
{
    if (!std::isfinite(distance) || !std::isfinite(range) || range <= 0.0) return base;
    double f = distance / range;
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    const int size = static_cast<int>(5.0 - 3.0 * f + 0.5);
    return size < 2 ? 2 : (size > 5 ? 5 : size);
}

// 1.85: radar blip style: 0 dots, 1 arrows, 2 both.
inline int radarBlipStyleCount() { return 3; }
inline const char* radarBlipStyleName(int style)
{
    switch (style) {
    case 1: return "Arrows";
    case 2: return "Both";
    default: return "Dots";
    }
}
inline bool radarBlipStyleValid(int style) { return style >= 0 && style <= radarBlipStyleCount() - 1; }

// 1.82: radar blip size scale from a percent setting (50-200%), pure.
inline float radarBlipScale(int pct)
{
    const int clamped = pct < 50 ? 50 : (pct > 200 ? 200 : pct);
    return static_cast<float>(clamped) / 100.f;
}

// 1.82: radar backdrop alpha scaled by opacity percent (30-100%), pure.
inline int radarBackdropAlpha(int baseAlpha, int opacityPct)
{
    if (baseAlpha < 0) baseAlpha = 0;
    if (baseAlpha > 255) baseAlpha = 255;
    const int clamped = opacityPct < 30 ? 30 : (opacityPct > 100 ? 100 : opacityPct);
    const int out = static_cast<int>(std::lround(static_cast<double>(baseAlpha) * clamped / 100.0));
    if (out < 0) return 0;
    if (out > 255) return 255;
    return out;
}

// 1.17: pulse phase for the nearest enemy blip ring. t in seconds; true during
// the first 35% of each period (default 1200 ms). Bad input (NaN / period <= 0)
// is inactive so the ring never flickers on garbage.
inline bool radarPulseActive(float t, int periodMs = 1200)
{
    if (!std::isfinite(t) || periodMs <= 0) return false;
    const double period = static_cast<double>(periodMs);
    double phase = std::fmod(static_cast<double>(t) * 1000.0, period);
    if (phase < 0.0) phase += period;
    return phase < period * 0.35;
}

// 1.20: first-run setup wizard step navigation (pure, covered by tests).
// Moves the current step by delta and clamps to [0, count - 1]; count <= 0 -> 0.
inline int wizardNextStep(int step, int delta, int count)
{
    if (count <= 0) return 0;
    int next = step + delta;
    if (next < 0) next = 0;
    if (next > count - 1) next = count - 1;
    return next;
}

// 1.20: title shown above each wizard step (0..2). Out-of-range returns empty.
inline std::string wizardStepTitle(int step)
{
    switch (step) {
    case 0: return "Pick a playstyle";
    case 1: return "Choose what to see";
    case 2: return "Offsets & safety";
    default: return "";
    }
}

// 1.20: menu keyboard shortcuts. Ctrl+1..5 selects a page (1-based digit -> 0-based
// page index) when that page exists in the current menu (currentCount pages); any
// other digit or a missing page returns -1 ("no switch").
inline int pageForShortcut(int digit, int currentCount)
{
    if (digit < 1 || digit > 5) return -1;
    if (currentCount <= 0 || digit > currentCount) return -1;
    return digit - 1;
}

// 1.20: footer status message fade (0..1) by age in seconds: fully opaque up to
// 2.0 s, then a linear fade to 0 at 3.0 s. Past 3 s the message is gone and the
// footer falls back to its default text. NaN / negative ages read as 1.
inline float statusFadeAlpha(double ageSeconds)
{
    if (!(ageSeconds >= 0.0)) return 1.f;
    if (ageSeconds <= 2.0) return 1.f;
    if (ageSeconds >= 3.0) return 0.f;
    return static_cast<float>((3.0 - ageSeconds) / 1.0);
}

// 1.20: sidebar page button hover tooltip: page name + a one-line description
// that matches the page subtitle. Out-of-range pages fall back to Info.
inline const char* pageTooltip(int page)
{
    switch (page) {
    case 0: return "Visuals - ESP drawing, filters and player visibility";
    case 1: return "Aimbot - aim, trigger and humanization controls";
    case 2: return "Radar - 2D radar blips, view cone and range";
    case 3: return "Config - key binds, offsets freshness and settings";
    default: return "Info - runtime state and build information";
    }
}

// 1.21: reset-to-defaults, key bind presets and menu scale step. Pure helpers.
inline int menuScaleStep(int current, int delta, int minScale = 80, int maxScale = 140)
{
    int next = current + delta;
    if (next < minScale) next = minScale;
    if (next > maxScale) next = maxScale;
    return next;
}

// 1.24: FPS cap -> minimum frame interval for the overlay loop. The cap is
// persisted already clamped, but the helper still clamps so a hand-edited
// offsets.json cannot push the loop into a busy spin or a multi-second stall.
inline float frameIntervalMs(int fpsCap)
{
    if (fpsCap < 30) fpsCap = 30;
    if (fpsCap > 240) fpsCap = 240;
    return 1000.f / static_cast<float>(fpsCap);
}

// 1.24: render scale percent clamp (50..150). Out-of-range values clamp so a
// hand-edited config never yields a zero-sized render target.
inline int clampRenderScale(int percent)
{
    if (percent < 50) return 50;
    if (percent > 150) return 150;
    return percent;
}

// 1.24: panic disable handler (pure so the logic is testable without a window
// proc). Only a key edge fires: holding the key must not re-flash every frame.
struct PanicDisableResult {
    bool aimbot = false;
    bool triggerbot = false;
    bool esp = false;
    bool flash = false;
};

inline PanicDisableResult panicDisableApply(bool keyEdge, bool aimbot, bool triggerbot, bool esp)
{
    PanicDisableResult r{ aimbot, triggerbot, esp, false };
    if (!keyEdge) return r;
    r.aimbot = false;
    r.triggerbot = false;
    r.esp = false;
    r.flash = true;
    return r;
}

// 1.24: panic flash envelope: fully opaque for 0.8 s, linear to 0 at 1.5 s.
inline float panicFlashAlpha(double ageSeconds)
{
    if (!(ageSeconds >= 0.0)) return 0.f;
    if (ageSeconds <= 0.8) return 1.f;
    if (ageSeconds >= 1.5) return 0.f;
    return static_cast<float>((1.5 - ageSeconds) / 0.7);
}
struct KeyBindPreset {
    const char* name;
    int menuKey, aimKey, triggerKey, panicKey, espToggleKey, aimBotToggleKey;
};
inline bool keyBindPreset(int index, KeyBindPreset& out)
{
    static const KeyBindPreset presets[2] = {
        { "Insert set", 0x2D, 0x02, 0x05, 0x23, 0x2E, 0x24 },
        { "F-keys set", 0x77, 0x73, 0x78, 0x7A, 0x76, 0x75 },
    };
    if (index < 0 || index > 1) return false;
    out = presets[index];
    return true;
}
inline int keyBindPresetCount() { return 2; }

// ===== 1.25: crosshair customization =====

// Styles: 0 dot, 1 cross, 2 T-shape, 3 circle.
inline int crosshairStyleCount() { return 4; }
inline const char* crosshairStyleName(int style)
{
    switch (style) {
    case 0: return "Dot";
    case 1: return "Cross";
    case 2: return "T-shape";
    case 3: return "Circle";
    default: return "Dot";
    }
}

// Segments for a crosshair draw call: shape-clamped, validated for the widget
// loop so a bad config value never throws off the draw primitives.
inline int crosshairSegments(int style, int segments)
{
    if (!std::isfinite(static_cast<double>(segments))) return 16;
    int seg = segments;
    if (seg < 8) seg = 8;
    if (seg > 64) seg = 64;
    if (style == 3) return seg; // circle needs the full segment budget
    return 0;                    // straight-line styles draw primitives, no arc
}

// One crosshair arm. The dot style draws a filled circle instead, so it has no
// arms; the T-shape skips the bottom arm (y grows down).
struct CrossArm { float x1, y1, x2, y2; };
inline int crosshairArms(int style, float size, float gap, CrossArm out[4])
{
    if (!std::isfinite(size) || !std::isfinite(gap) || size <= 0.f) return 0;
    float s = size;
    if (s > 100.f) s = 100.f;
    float g = gap;
    if (g < 0.f) g = 0.f;
    if (g > 50.f) g = 50.f;
    if (style == 0) return 0; // dot: drawn as a filled circle, no arms
    int n = 0;
    // top, right, bottom, left (y grows down)
    const float dirs[4][2] = { { 0.f, -1.f }, { 1.f, 0.f }, { 0.f, 1.f }, { -1.f, 0.f } };
    for (int i = 0; i < 4; ++i) {
        if (style == 2 && i == 2) continue; // T-shape: no bottom arm
        out[n].x1 = dirs[i][0] * g;
        out[n].y1 = dirs[i][1] * g;
        out[n].x2 = dirs[i][0] * (g + s);
        out[n].y2 = dirs[i][1] * (g + s);
        ++n;
    }
    return n;
}

// 1.87: crosshair dot and outline. The dot style is already a filled dot, so
// the extra centre dot only shows on the cross, T-shape and circle styles.
inline bool crosshairDotVisible(int style, bool dotOn)
{
    return dotOn && style != 0;
}

// 1.87: outline width behind the crosshair so it stays readable on bright
// backgrounds. Always two pixels wider than the line, clamped to 1..10.
inline float crosshairOutlineWidth(float thickness)
{
    if (!std::isfinite(thickness)) return 4.f;
    float w = thickness + 2.f;
    if (w < 1.f) w = 1.f;
    if (w > 10.f) w = 10.f;
    return w;
}

// 1.87: hit marker styles: 0 X, 1 cross, 2 circle, 3 diamond.
inline int hitMarkerStyleCount() { return 4; }
inline const char* hitMarkerStyleName(int style)
{
    switch (style) {
    case 0: return "X";
    case 1: return "Cross";
    case 2: return "Circle";
    case 3: return "Diamond";
    default: return "X";
    }
}

// 1.87: hit marker size clamp (4..16 px, default 7).
inline float hitMarkerRadius(float size)
{
    if (!std::isfinite(size)) return 7.f;
    if (size < 4.f) return 4.f;
    if (size > 16.f) return 16.f;
    return size;
}

// 1.89: hit marker visibility window in ms, clamped to 80..500 (default 180).
inline int hitMarkerWindowClamp(int ms)
{
    if (ms < 80) return 80;
    if (ms > 500) return 500;
    return ms;
}

struct HitMarkerSeg { float x1, y1, x2, y2; };

// 1.87: hit marker line segments around the centre. The circle style draws an
// arc instead, so it has no segments. The gap keeps the centre clear.
inline int hitMarkerSegments(int style, float r, float gap, HitMarkerSeg out[4])
{
    if (!std::isfinite(r) || !std::isfinite(gap)) return 0;
    float rr = r;
    if (rr < 1.f) rr = 1.f;
    if (rr > 24.f) rr = 24.f;
    float g = gap;
    if (g < 0.f) g = 0.f;
    if (g > 16.f) g = 16.f;
    if (style == 2) return 0; // circle: drawn as an arc
    int n = 0;
    if (style == 1) {
        const float dirs[4][2] = { { 0.f, -1.f }, { 1.f, 0.f }, { 0.f, 1.f }, { -1.f, 0.f } };
        for (int i = 0; i < 4; ++i) {
            out[n].x1 = dirs[i][0] * g;
            out[n].y1 = dirs[i][1] * g;
            out[n].x2 = dirs[i][0] * (g + rr);
            out[n].y2 = dirs[i][1] * (g + rr);
            ++n;
        }
        return n;
    }
    if (style == 3) {
        const float cx[4] = { 0.f, 1.f, 0.f, -1.f };
        const float cy[4] = { -1.f, 0.f, 1.f, 0.f };
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            out[n].x1 = cx[i] * (g + rr);
            out[n].y1 = cy[i] * (g + rr);
            out[n].x2 = cx[j] * (g + rr);
            out[n].y2 = cy[j] * (g + rr);
            ++n;
        }
        return n;
    }
    const float sx[4] = { -1.f, 1.f, 1.f, -1.f };
    const float sy[4] = { -1.f, 1.f, -1.f, 1.f };
    for (int i = 0; i < 4; ++i) {
        out[n].x1 = sx[i] * g;
        out[n].y1 = sy[i] * g;
        out[n].x2 = sx[i] * (g + rr);
        out[n].y2 = sy[i] * (g + rr);
        ++n;
    }
    return n;
}

// 1.40: zen HUD gate — when zen mode is on the HUD keeps only the crosshair
// and the hit marker; strips, sparkline, radar, chips and spectators drop.
inline bool hudSectionVisible(bool zenMode, bool section)
{
    return !zenMode || section; // section=true marks zen-kept elements
}

// 1.40: crosshair gap bounce while firing: base gap + up to 4 px, decaying
// linearly over the 300 ms window since the last click. Pure.
inline float crosshairGapBounce(float baseGapPx, long long nowMs, long long lastClickMs)
{
    long long since = lastClickMs <= 0 ? 1000 : (nowMs - lastClickMs);
    if (since < 0) since = 0;
    const long long window = 300;
    const float bounce = since >= window ? 0.f : 4.f * (1.f - static_cast<float>(since) / window);
    return baseGapPx + bounce;
}

// 1.48: auto-save "saved" pill alpha - steady 1 s then 0.5 s fade. Pure.
inline float savedFlashAlpha(long long nowMs, long long atMs)
{
    const long long age = atMs <= 0 ? 100000 : nowMs - atMs;
    if (age < 0 || age >= 1500) return 0.f;
    if (age <= 1000) return 1.f;
    return 1.f - static_cast<float>(age - 1000) / 500.f;
}

// 1.61: hit chain window clamp - 300..2000 ms, sliders can drift. Pure.
inline int hitChainMsClamp(int ms)
{
    if (ms < 300) return 300;
    if (ms > 2000) return 2000;
    return ms;
}

// 1.49: snapline width clamp - 1..4 px, sliders can drift. Pure.
inline int snaplineWidthClamp(int widthPx)
{
    if (widthPx < 1) return 1;
    if (widthPx > 4) return 4;
    return widthPx;
}

// 1.47: lock age suffix for the target chip - seconds under a minute, then
// m:ss. Pure.
inline std::string lockAgeSuffix(long long lockStartMs, long long nowMs)
{
    if (lockStartMs <= 0 || nowMs < lockStartMs) return {};
    const long long s = (nowMs - lockStartMs) / 1000;
    if (s < 60) return " " + std::to_string(s) + "s";
    return " " + std::to_string(s / 60) + ":" + (s % 60 < 10 ? "0" : "") + std::to_string(s % 60);
}

// 1.46: radar threat border - the ring shifts red as the nearest visible
// enemy closes inside radar range. Packed ABGR like IM_COL32. Pure.
inline unsigned radarThreatColor(bool enabled, bool enemyVisible,
    float nearestDist, float range)
{
    // packed ABGR (a<<24|b<<16|g<<8|r), same layout as IM_COL32
    const unsigned gray = 70u << 24 | 235u << 16 | 235u << 8 | 235u;
    if (!enabled || !enemyVisible || nearestDist < 0.f) return gray;
    if (range <= 0.f) return 180u << 24 | 70u << 16 | 70u << 8 | 255u;
    const float closeness = nearestDist >= range ? 0.f : 1.f - nearestDist / range;
    const unsigned a = static_cast<unsigned>(70.f + closeness * 110.f);
    return a << 24 | 70u << 16 | 70u << 8 | 255u;
}

// 1.44: knocked (DBNO) box tint - blends the box color 60% toward knock
// orange so downs get a distinct read at a glance. Pure channel math.
inline void knockedTint(unsigned& r, unsigned& g, unsigned& b, bool knocked,
    bool enabled)
{
    if (!enabled || !knocked) return;
    r = static_cast<unsigned>(0.4 * r + 0.6 * 255.0);
    g = static_cast<unsigned>(0.4 * g + 0.6 * 150.0);
    b = static_cast<unsigned>(0.4 * b + 0.6 * 70.0);
}

// 1.90: color version of knockedTint so ESP boxes, radar blips and FOV arrows
// share the same knocked orange tint. Alpha is preserved.
inline unsigned applyKnockedTint(unsigned color, bool knocked, bool enabled)
{
    unsigned r = color & 0xFFu;
    unsigned g = (color >> 8) & 0xFFu;
    unsigned b = (color >> 16) & 0xFFu;
    knockedTint(r, g, b, knocked, enabled);
    return (color & 0xFF000000u) | (b << 16) | (g << 8) | r;
}

// 1.42: crosshair visibility gate — hides while the menu is open when the
// hide-while-menu option is on (keeps the overlay clean for settings shots).
inline bool crosshairVisible(bool menuOpen, bool hideWhenMenu, bool crosshairOn, bool panic)
{
    if (!crosshairOn || panic) return false;
    return !(menuOpen && hideWhenMenu);
}

// 1.41: keep centered ESP text on screen: returns the left x for text of
// textW pixels centred on centerX, clamped inside [margin, screenW - margin].
inline float clampCenteredTextX(float centerX, float textW, float screenW, float margin)
{
    if (screenW <= 2.f * margin + 1.f) return margin;
    if (textW >= screenW - 2.f * margin) return margin;
    float left = centerX - textW * 0.5f;
    const float lo = margin, hi = screenW - textW - margin;
    if (left < lo) left = lo;
    if (left > hi) left = hi;
    return left;
}

// 1.41: background pill bounds (left, top, right, bottom) for text at
// (x, y) with size w x h and pad px of breathing room.
inline void textPillBounds(float x, float y, float w, float h, float pad,
    float out[4])
{
    out[0] = x - pad; out[1] = y - pad;
    out[2] = x + w + pad; out[3] = y + h + pad;
}

// 1.39: trigger fire modes. 0 = hold (classic: fire while the key is down and
// a candidate is under the crosshair), 1 = tap (one shot per crosshair entry;
// re-arming needs the target to leave and come back).
inline bool triggerShouldFire(int fireMode, bool targetPresent, bool alreadyFiredForTarget)
{
    if (!targetPresent) return false;
    return fireMode == 1 ? !alreadyFiredForTarget : true;
}

// 1.89: trigger burst shots per crosshair entry in tap mode (1-5, default 1).
inline int triggerBurstClamp(int shots)
{
    if (shots < 1) return 1;
    if (shots > 5) return 5;
    return shots;
}

// 1.89: true when the burst for this crosshair entry is done. The trigger
// waits for the crosshair to leave the target or the trigger key to release.
inline bool triggerBurstComplete(int shotsFired, int burst)
{
    return shotsFired >= triggerBurstClamp(burst);
}

// 1.89: reload safety. True when the trigger must not fire because the held
// weapon is reloading and the "never while reloading" toggle is on.
inline bool triggerReloadBlocked(bool noReload, bool reloading)
{
    return noReload && reloading;
}

// 1.38: box corner radius in px, clamped so a tiny box never rounds itself
// into a blob: max is 40% of the shorter side.
inline float boxCornerRadius(float radiusPx, float w, float h)
{
    const float r = radiusPx < 0.f ? 0.f : radiusPx;
    const float cap = 0.4f * (w < h ? w : h);
    return r > cap ? cap : r;
}

// 1.38: dashed FOV circle geometry: arc segment count scales with radius
// (12 at the 40 px floor up to 96 at large radii) so dashes stay readable.
inline int fovDashSegments(float radiusPx)
{
    const float r = radiusPx < 0.f ? 0.f : radiusPx;
    int n = static_cast<int>(r / 6.f);
    if (n < 12) n = 12;
    if (n > 96) n = 96;
    return n;
}

// 1.86: FOV circle styles: 0 solid, 1 dashed, 2 gradient, 3 RGB rotating.
inline int fovCircleStyleCount() { return 4; }
inline const char* fovCircleStyleName(int style)
{
    switch (style) {
    case 1: return "Dashed";
    case 2: return "Gradient";
    case 3: return "RGB rotating";
    default: return "Solid";
    }
}
inline bool fovCircleStyleValid(int style) { return style >= 0 && style <= fovCircleStyleCount() - 1; }

// 1.37: box fill alpha from the fill percent: 0 = no fill, 100 = the classic
// solid look. Clamped, mapped into the 15-120 alpha band used by the painter.
inline int boxFillAlpha(int fillPct)
{
    const int clamped = fillPct < 0 ? 0 : (fillPct > 100 ? 100 : fillPct);
    if (clamped == 0) return 0;
    return 15 + (105 * clamped) / 100;
}

// 1.82: box line thickness clamp (1-4 px); bad input falls back to 1.8.
inline float boxThicknessClamp(float px)
{
    if (!std::isfinite(px)) return 1.8f;
    if (px < 1.f) return 1.f;
    if (px > 4.f) return 4.f;
    return px;
}

// 1.84: box styles: 0 full, 1 corners, 2 filled, 3 3D, 4 circle, 5 diamond,
// 6 capsule, 7 hexagon.
inline int boxShapeStyleCount() { return 8; }
inline const char* boxShapeStyleName(int style)
{
    switch (style) {
    case 1: return "Corners (2D)";
    case 2: return "Filled (2D)";
    case 3: return "3D box";
    case 4: return "Circle";
    case 5: return "Diamond";
    case 6: return "Capsule";
    case 7: return "Hexagon";
    default: return "Full (2D)";
    }
}
inline bool boxShapeStyleValid(int style) { return style >= 0 && style < boxShapeStyleCount(); }

// 1.84: point count for the extra outline shapes (4-7). Rect styles return 0.
inline int boxOutlinePointCount(int style)
{
    switch (style) {
    case 4: return 28;
    case 5: return 4;
    case 6: return 24;
    case 7: return 6;
    default: return 0;
    }
}

// 1.84: point on an extra box outline, clockwise from the top. Pure so tests
// can check bounds and finite coordinates without a window.
inline bool boxOutlinePoint(int style, float x0, float y0, float x1, float y1, int index,
    float& x, float& y)
{
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1))
        return false;
    if (x1 < x0) { const float t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { const float t = y0; y0 = y1; y1 = t; }
    const int n = boxOutlinePointCount(style);
    if (n == 0 || index < 0 || index >= n) return false;
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float rx = (x1 - x0) * 0.5f, ry = (y1 - y0) * 0.5f;
    if (style == 4) {
        const float a = -1.5707963f + 6.2831853f * static_cast<float>(index) / static_cast<float>(n);
        x = cx + std::cos(a) * rx;
        y = cy + std::sin(a) * ry;
        return true;
    }
    if (style == 5) {
        switch (index) {
        case 0: x = cx; y = y0; return true;
        case 1: x = x1; y = cy; return true;
        case 2: x = cx; y = y1; return true;
        default: x = x0; y = cy; return true;
        }
    }
    if (style == 6) {
        const float r = rx < ry ? rx : ry;
        const int half = n / 2;
        if (index < half) {
            const float a = 3.14159265f + 3.14159265f * static_cast<float>(index) / static_cast<float>(half - 1);
            x = cx + std::cos(a) * r;
            y = (y0 + r) + std::sin(a) * r;
        } else {
            const int k = index - half;
            const float a = 3.14159265f * static_cast<float>(k) / static_cast<float>(half - 1);
            x = cx + std::cos(a) * r;
            y = (y1 - r) + std::sin(a) * r;
        }
        return true;
    }
    if (style == 7) {
        static const float hx[6] = { 0.f, 1.f, 1.f, 0.f, -1.f, -1.f };
        static const float hy[6] = { -1.f, -0.5f, 0.5f, 1.f, 0.5f, -0.5f };
        x = cx + hx[index] * rx;
        y = cy + hy[index] * ry;
        return true;
    }
    return false;
}

// 1.84: nearby emphasis: extra box thickness (0 or 0.6 px) and bone width
// scale (1 or 1.25) for players inside the near range.
inline float nearEmphasisBonus(double distance, bool enabled, float rangeM)
{
    if (!enabled) return 0.f;
    if (!std::isfinite(distance) || !std::isfinite(rangeM)) return 0.f;
    if (rangeM <= 0.f || distance < 0.0 || distance > static_cast<double>(rangeM)) return 0.f;
    return 0.6f;
}
inline float nearEmphasisWidthScale(double distance, bool enabled, float rangeM)
{
    return nearEmphasisBonus(distance, enabled, rangeM) > 0.f ? 1.25f : 1.f;
}

// 1.85: skeleton draw style: 0 lines, 1 joints, 2 both.
inline int skeletonStyleCount() { return 3; }
inline const char* skeletonStyleName(int style)
{
    switch (style) {
    case 1: return "Joints";
    case 2: return "Both";
    default: return "Lines";
    }
}
inline bool skeletonStyleValid(int style) { return style >= 0 && style <= skeletonStyleCount() - 1; }

// 1.85: separate skeleton range. 0 or bad range means no extra limit.
inline bool skeletonRangeAllows(double distance, float rangeM)
{
    if (!std::isfinite(distance) || !(distance >= 0.0)) return false;
    if (!std::isfinite(rangeM) || !(rangeM > 0.f)) return true;
    return distance <= static_cast<double>(rangeM);
}

// 1.36: skeleton line width in px: percent of the 1.3 px base, clamped to
// [50, 300] and to a sane [0.5, 5] window.
inline float skeletonLineWidth(int widthPct)
{
    const int clamped = widthPct < 50 ? 50 : (widthPct > 300 ? 300 : widthPct);
    const float px = 1.3f * static_cast<float>(clamped) / 100.f;
    return px < 0.5f ? 0.5f : (px > 5.f ? 5.f : px);
}

// 1.36: skeleton color mode picker: team color -> accent -> white, wrapping.
inline int skeletonColorNext(int current)
{
    const int next = current + 1;
    return next > 2 ? 0 : next;
}

// 1.35: radar motion trails. A tiny fixed ring of past world positions per
// pawn class: push on every radar frame, walk old-to-new for the fading dots.
// Positions beyond the ring radius fall out naturally by age.
struct RadarTrail {
    static constexpr int kCapacity = 12;
    // Plain floats: espmodel.hpp must not depend on sdk.hpp (Vec3).
    float xs[kCapacity]{}, ys[kCapacity]{}, zs[kCapacity]{};
    unsigned long long stamps[kCapacity]{}; // GetTickCount64 ms, 0 = empty
    int head = 0; // next write index
    int size = 0;

    void push(float x, float y, float z, unsigned long long nowMs)
    {
        xs[head] = x; ys[head] = y; zs[head] = z;
        stamps[head] = nowMs;
        head = (head + 1) % kCapacity;
        if (size < kCapacity) ++size;
    }

    // oldest-to-newest walk: index 0 is the oldest still-held sample.
    float xAt(int i) const
    {
        const int start = (head - size + kCapacity) % kCapacity;
        return xs[(start + i) % kCapacity];
    }

    float yAt(int i) const
    {
        const int start = (head - size + kCapacity) % kCapacity;
        return ys[(start + i) % kCapacity];
    }

    float zAt(int i) const
    {
        const int start = (head - size + kCapacity) % kCapacity;
        return zs[(start + i) % kCapacity];
    }

    unsigned long long stampAt(int i) const
    {
        const int start = (head - size + kCapacity) % kCapacity;
        return stamps[(start + i) % kCapacity];
    }
};

// 1.34: ESP name truncation. 0 = full name; otherwise clip to N characters
// and mark the cut with an ellipsis. Shorter names pass untouched.
inline std::string truncateEspName(const std::string& name, int maxChars)
{
    if (maxChars <= 0) return name;
    if (static_cast<int>(name.size()) <= maxChars) return name;
    if (maxChars <= 3) return name.substr(0, static_cast<size_t>(maxChars));
    return name.substr(0, static_cast<size_t>(maxChars - 3)) + "...";
}

// 1.34: spectator alert — fires on the 0 -> 1+ edge (someone is watching) and
// not on count growth or the 1+ -> 0 settle, so the badge flash marks the
// moment eyes appear, not every frame.
inline bool spectatorAlertShouldFire(int previousCount, int currentCount)
{
    return previousCount <= 0 && currentCount > 0;
}

// 1.33: radar zoom presets for the hotkey: 100 m -> 200 m -> 400 m -> 800 m
// -> back to 100. Picks the next preset strictly above the current value so
// custom slider values land on the first preset bigger than them.
inline float radarRangeNext(float current)
{
    constexpr float kPresets[] = { 100.f, 200.f, 400.f, 800.f };
    for (const float preset : kPresets)
        if (preset > current) return preset;
    return kPresets[0];
}

// 1.31: aim priority modes. 0 = closest to crosshair (default), 1 = closest
// physically (world metres, not pixels), 2 = visible first (unspotted
// candidates get a flat penalty), 3 = low health (lowest health fraction
// first). The base score is the screen distance; the mode re-ranks candidates
// already inside the FOV, never widens it.
enum class AimPriority { Crosshair = 0, Physical = 1, Visible = 2, LowHealth = 3 };

inline int aimPriorityCount() { return 4; }
inline const char* aimPriorityName(int mode)
{
    switch (mode) {
    case 1: return "Physical";
    case 2: return "Visible first";
    case 3: return "Low health";
    default: return "Crosshair";
    }
}
inline bool aimPriorityValid(int mode) { return mode >= 0 && mode <= aimPriorityCount() - 1; }

inline float aimPriorityScore(float screenDist, float worldDist, bool visible, AimPriority mode,
    float healthFrac = 1.f)
{
    float score = screenDist;
    if (mode == AimPriority::Physical) score += static_cast<float>(worldDist) * 2.f;
    if (mode == AimPriority::Visible && !visible) score += 1000.f;
    if (mode == AimPriority::LowHealth) {
        if (!std::isfinite(healthFrac) || !(healthFrac >= 0.f)) healthFrac = 1.f;
        if (healthFrac > 1.f) healthFrac = 1.f;
        score += healthFrac * 1000.f;
    }
    return score;
}

inline AimPriority aimPriorityNext(int current)
{
    const int next = current + 1;
    return static_cast<AimPriority>(next > 3 ? 0 : next);
}

// 1.85: aim hitbox: 0 head, 1 neck, 2 chest, 3 pelvis, 4 closest bone.
inline int aimHitboxCount() { return 5; }
inline const char* aimHitboxName(int hitbox)
{
    switch (hitbox) {
    case 1: return "Neck";
    case 2: return "Chest";
    case 3: return "Pelvis";
    case 4: return "Closest bone";
    default: return "Head";
    }
}
inline bool aimHitboxValid(int hitbox) { return hitbox >= 0 && hitbox <= aimHitboxCount() - 1; }

// 1.86: secondary aim key hitbox: 0 same as main, 1..5 hitbox + 1.
inline int aimKey2HitboxCount() { return 6; }
inline const char* aimKey2HitboxName(int mode)
{
    switch (mode) {
    case 1: return "Head";
    case 2: return "Neck";
    case 3: return "Chest";
    case 4: return "Pelvis";
    case 5: return "Closest bone";
    default: return "Same as main";
    }
}
inline bool aimKey2HitboxValid(int mode) { return mode >= 0 && mode <= aimKey2HitboxCount() - 1; }

// 1.86: trigger cooldown ms clamp (0-1000), pure.
inline int triggerCooldownClamp(int ms)
{
    if (ms <= 0) return 0;
    if (ms >= 1000) return 1000;
    return ms;
}

// 1.79: aim deadzone. True when the target is inside the deadzone radius, so
// the aimbot leaves the mouse alone and does not fight small hand movement.
inline bool aimDeadzoneBlock(float dx, float dy, float deadzone)
{
    if (!(deadzone > 0.f) || !std::isfinite(deadzone)) return false;
    return dx * dx + dy * dy < deadzone * deadzone;
}

// 1.79: clamp one aim step to the max speed in pixels per tick.
inline void clampAimStep(float& dx, float& dy, float maxStep)
{
    if (!(maxStep > 0.f) || !std::isfinite(maxStep)) return;
    if (dx > maxStep) dx = maxStep;
    if (dx < -maxStep) dx = -maxStep;
    if (dy > maxStep) dy = maxStep;
    if (dy < -maxStep) dy = -maxStep;
}

// 1.79: trigger max distance. 0 means use the aim max distance.
inline float effectiveTriggerMaxDistance(float triggerMax, float aimMax)
{
    return triggerMax > 0.f ? triggerMax : aimMax;
}

// 1.79: battle mode hides loot and container extras when aim is locked or an
// enemy is inside the battle range.
inline bool battleModeActive(bool enabled, bool aimLocked, double nearestEnemyM, float rangeM)
{
    if (!enabled) return false;
    if (aimLocked) return true;
    if (!(rangeM > 0.f) || !std::isfinite(rangeM)) return false;
    return nearestEnemyM >= 0.0 && nearestEnemyM <= static_cast<double>(rangeM);
}

// 1.79: compass bar offset in px for a mark angle. Returns 1e9 when the mark
// is outside the visible span. yaw 0 = north (+X), 90 = east (+Y).
inline float compassBarOffset(float markDeg, float yawDeg, float halfWidth, float spanDeg)
{
    if (!(halfWidth > 0.f) || !(spanDeg > 0.f) || !std::isfinite(markDeg) || !std::isfinite(yawDeg))
        return 1.0e9f;
    float d = std::fmod(markDeg - yawDeg, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    if (std::fabs(d) > spanDeg * 0.5f) return 1.0e9f;
    return d / (spanDeg * 0.5f) * halfWidth;
}

// 1.79: compass heading 0..359 from a yaw angle.
inline int compassHeading(float yawDeg)
{
    if (!std::isfinite(yawDeg)) return 0;
    float d = std::fmod(yawDeg, 360.f);
    if (d < 0.f) d += 360.f;
    int h = static_cast<int>(d + 0.5f) % 360;
    return h < 0 ? h + 360 : h;
}

// 1.78: per-weapon aim tuning. The profile index matches LootWeaponClass
// (0 rifle, 1 shotgun, 2 SMG, 3 pistol, 4 sniper, 5 other).
struct AimTuning {
    float fov = 140.f;
    float smooth = 8.f;
    int hitbox = 0;
    bool prediction = true;
};

inline AimTuning resolveAimTuning(bool useProfiles, int profileIndex, float globalFov,
    float globalSmooth, int globalHitbox, bool globalPrediction, float profileFov,
    float profileSmooth, int profileHitbox)
{
    AimTuning t{ globalFov, globalSmooth, globalHitbox, globalPrediction };
    if (!useProfiles || profileIndex < 0 || profileIndex > 5) return t;
    if (std::isfinite(profileFov) && profileFov >= 10.f && profileFov <= 600.f) t.fov = profileFov;
    if (std::isfinite(profileSmooth) && profileSmooth >= 1.f && profileSmooth <= 30.f) t.smooth = profileSmooth;
    if (aimHitboxValid(profileHitbox)) t.hitbox = profileHitbox; // 1.89: allow pelvis and closest bone
    return t;
}

// 1.78: radar corner placement. 0 bottom-left, 1 bottom-right, 2 top-left,
// 3 top-right. Returns the radar center for a display size and radius.
struct RadarCenter {
    float x = 0.f;
    float y = 0.f;
};

inline RadarCenter radarCenter(float width, float height, float radius, int corner, float margin = 24.f)
{
    const bool right = corner == 1 || corner == 3;
    const bool top = corner == 2 || corner == 3;
    return { right ? width - margin - radius : margin + radius,
        top ? margin + radius : height - margin - radius };
}

// 1.86: radar view cone length percent (25-100), pure.
inline float radarConeLengthScale(int pct)
{
    const int clamped = pct <= 25 ? 25 : (pct >= 100 ? 100 : pct);
    return static_cast<float>(clamped) / 100.f;
}

// 1.78: half length of a radar grid line at fraction f of the radius.
inline float radarGridSpan(float f)
{
    if (f <= -1.f || f >= 1.f) return 0.f;
    return std::sqrt(1.f - f * f);
}

// 1.30: preset cycle for the hotkey: 0 Legit -> 1 Legit+ -> 2 Semi-rage ->
// 3 Rage -> back to 0. Current comes from detectPreset (-1 = custom) and a
// custom config restarts at Legit.
inline int presetCycleNext(int current)
{
    if (current < 0 || current > 2) return 0;
    return current + 1;
}

// 1.29: bind conflict resolver. When slot is being set to a key another slot
// already holds, the other slot loses it (set to 0) — the new binding wins.
// Returns true when something was unbound. Pure so tests pin the swap.
inline bool resolveBindConflict(int* binds, int count, int slot, int vk)
{
    if (!binds || slot < 0 || slot >= count || vk == 0) return false;
    bool freed = false;
    for (int i = 0; i < count; ++i) {
        if (i == slot) continue;
        if (binds[i] == vk) { binds[i] = 0; freed = true; }
    }
    return freed;
}

// 1.27: snapline anchor styles: 0 bottom-centre (classic), 1 bottom-left
// screen corner, 2 top-centre, 3 crosshair (screen centre); dropdown.
inline int snaplineStyleCount() { return 4; }
inline const char* snaplineStyleName(int style)
{
    switch (style) {
    case 1: return "Corner";
    case 2: return "Top";
    case 3: return "Crosshair";
    default: return "Bottom";
    }
}
inline bool snaplineStyleValid(int style) { return style >= 0 && style < snaplineStyleCount(); }

// 1.83: snapline endpoint: 0 feet, 1 middle, 2 head.
inline int snaplineEndCount() { return 3; }
inline const char* snaplineEndName(int mode)
{
    switch (mode) {
    case 1: return "Middle";
    case 2: return "Head";
    default: return "Feet";
    }
}
inline bool snaplineEndValid(int mode) { return mode >= 0 && mode < snaplineEndCount(); }

// 1.83: head marker shapes: 0 dot, 1 circle, 2 cross, 3 box. 1.85: + diamond, triangle, x.
inline int headMarkerStyleCount() { return 7; }
inline const char* headMarkerStyleName(int style)
{
    switch (style) {
    case 1: return "Circle";
    case 2: return "Cross";
    case 3: return "Box";
    case 4: return "Diamond";
    case 5: return "Triangle";
    case 6: return "X";
    default: return "Dot";
    }
}
inline bool headMarkerStyleValid(int style) { return style >= 0 && style <= headMarkerStyleCount() - 1; }

// 1.83: head marker size clamp (2-8 px); bad input falls back to 3.4.
inline float headMarkerSizeClamp(float px)
{
    if (!std::isfinite(px)) return 3.4f;
    if (px < 2.f) return 2.f;
    if (px > 8.f) return 8.f;
    return px;
}

// 1.27: FPS sparkline — a fixed-size rolling window of frame-rate samples with
// a min/max envelope, pure so the HUD only owns the clock. Push returns true
// when the sample was accepted (non-finite and absurd values are dropped).
struct FpsSparkline {
    static constexpr int kCapacity = 64;
    float samples[kCapacity] = {};
    int count = 0;
    int head = 0; // next write slot (ring)

    bool push(float fps)
    {
        if (!std::isfinite(fps) || fps < 0.f || fps > 1000.f) return false;
        samples[head] = fps;
        head = (head + 1) % kCapacity;
        if (count < kCapacity) ++count;
        return true;
    }
    float at(int index) const
    {
        // index 0 = oldest visible sample.
        if (index < 0 || index >= count) return 0.f;
        const int start = (head - count + kCapacity) % kCapacity;
        return samples[(start + index) % kCapacity];
    }
    void minMax(float& lo, float& hi) const
    {
        lo = 0.f; hi = 0.f;
        for (int i = 0; i < count; ++i) {
            const float v = at(i);
            if (i == 0 || v < lo) lo = v;
            if (i == 0 || v > hi) hi = v;
        }
    }
};

// 1.27: one sparkline bar height in px for the HUD graph, clamped to the box.
inline float sparklineBarHeight(float fps, float lo, float hi, float boxHeight)
{
    if (!std::isfinite(fps) || boxHeight <= 0.f) return 1.f;
    const float span = hi - lo;
    if (span < 1.f) return boxHeight; // flat window: full bars
    float t = (fps - lo) / span;
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    const float h = t * boxHeight;
    return h < 1.f ? 1.f : h;
}

// 1.26: ESP distance fade. Full alpha up to 60 % of the max range, then an
// eased ramp down to ~35 % at the max so far boxes stop screaming for
// attention. No max range set -> full alpha. Pure so tests pin the curve.
inline float distanceFadeAlpha(double distance, float maxDistance)
{
    if (!std::isfinite(distance)) return 1.f;
    if (maxDistance <= 0.f) return 1.f;
    if (distance < 0.0) distance = 0.0;
    const double ratio = distance / static_cast<double>(maxDistance);
    if (ratio <= 0.6) return 1.f;
    if (ratio >= 1.0) return 0.35f;
    const double t = (ratio - 0.6) / 0.4; // 0..1 inside the fade band
    const double eased = 1.0 - (1.0 - t) * (1.0 - t); // ease-out
    const float a = static_cast<float>(1.0 - 0.65 * eased);
    return a < 0.35f ? 0.35f : a;
}

// 1.85: radar blip alpha with optional distance fade. Off -> full alpha.
inline float radarBlipAlpha(bool fade, double distance, float range)
{
    if (!fade) return 1.f;
    return distanceFadeAlpha(distance, range);
}

// 1.26: next crosshair style for the cycle hotkey: dot -> cross -> T -> circle.
inline int crosshairStyleNext(int style)
{
    if (style < 0 || style >= crosshairStyleCount()) return 0;
    return (style + 1) % crosshairStyleCount();
}

// ===== 1.25: aim smoothing curve =====

// Extra smoothing factor over the existing smooth value. 0 % keeps the legacy
// behaviour, 100 % doubles the smoothing constant and adds an ease-out settle
// tail so the last pixels approach slower. Clamped, NaN-safe.
inline float aimSmoothFactor(float smoothingPercent)
{
    if (!std::isfinite(smoothingPercent)) return 0.f;
    float f = smoothingPercent;
    if (f < 0.f) f = 0.f;
    if (f > 100.f) f = 100.f;
    return f / 100.f;
}

// Reaction delay in ms for a new target: the configured delay plus the extra
// curve delay (0..150 ms scaled by the smoothing percent). Pure so tests can
// pin the mapping.
inline int aimReactionTotalMs(int configuredMs, float smoothingPercent)
{
    if (!std::isfinite(smoothingPercent)) return configuredMs;
    float f = smoothingPercent;
    if (f < 0.f) f = 0.f;
    if (f > 100.f) f = 100.f;
    const int extra = static_cast<int>(150.f * f / 100.f + 0.5f);
    int total = configuredMs + extra;
    if (total < 0) total = 0;
    if (total > 900) total = 900;
    return total;
}

// 1.90: aim lead strength percent (0-200, default 100) -> multiplier 0..2.
// 0 turns prediction and projectile lead off, 200 doubles it.
inline float aimLeadScale(int pct)
{
    if (pct < 0) return 0.f;
    if (pct > 200) return 2.f;
    return static_cast<float>(pct) / 100.f;
}

// 1.88: target switch delay. Extra pause before aim moves to a different
// target. Clamped to 0..1000 ms; 0 keeps the old behavior.
inline int aimSwitchDelayClamp(int ms)
{
    if (ms < 0) return 0;
    if (ms > 1000) return 1000;
    return ms;
}

// 1.88: total delay for a new lock. A switch from an existing target adds the
// switch delay on top of the reaction delay; the total is capped at 2000 ms.
inline int aimSwitchDelayTotalMs(int reactionMs, float smoothingPercent, int switchDelayMs, bool switched)
{
    int total = aimReactionTotalMs(reactionMs, smoothingPercent);
    if (switched) total += aimSwitchDelayClamp(switchDelayMs);
    if (total > 2000) total = 2000;
    return total;
}

// ===== 1.25: HUD stats strip =====

// One-line strip text. Same wording as the HUD chip line so the strip and the
// HUD never disagree.
// 1.54: optional session peak. Same 10 % and 1 fps gap as the HUD chip, so the
// strip stays silent at a steady frame rate and only names a real spike.
inline std::string hudStripText(bool worldOk, size_t players, double nearest,
    bool cameraOk, float fps, const char* profile, float peak = 0.f, int unit = 0)
{
    char text[256]{};
    if (nearest >= 0.0) {
        const std::string nearText = distanceLabel(nearest, unit);
        std::snprintf(text, sizeof(text), "%s | %s | %zu players | nearest %s | %s | %.0f fps",
            profile ? profile : "nightfall", worldOk ? "world ok" : "no world", players,
            nearText.c_str(), cameraOk ? "camera ok" : "no camera", fps);
    } else
        std::snprintf(text, sizeof(text), "%s | %s | %zu players | %s | %.0f fps",
            profile ? profile : "nightfall", worldOk ? "world ok" : "no world", players,
            cameraOk ? "camera ok" : "no camera", fps);
    std::string out(text);
    if (hudShowPeak(fps, peak)) {
        char suffix[32]{};
        std::snprintf(suffix, sizeof(suffix), " | peak %.0f", static_cast<double>(peak));
        out += suffix;
    }
    return out;
}

// ===== 1.67: UI helpers (pure, tested) =====

// Key label for the menu pills and the HUD hotkey strip. 0 means "not bound"
// so an empty slot reads as Unbound instead of the raw "VK 0x00".
inline std::string keyDisplayName(int vk)
{
    switch (vk) {
    case 0: return "Unbound";
    case 0x01: return "MOUSE1";
    case 0x02: return "MOUSE2";
    case 0x04: return "MOUSE3";
    case 0x05: return "MOUSE4";
    case 0x06: return "MOUSE5";
    case 0x2D: return "INSERT";
    case 0x2E: return "DELETE";
    case 0x24: return "HOME";
    case 0x23: return "END";
    case 0x21: return "PGUP";
    case 0x22: return "PGDN";
    case 0x20: return "SPACE";
    case 0xA0: return "LSHIFT";
    case 0xA1: return "RSHIFT";
    case 0xA2: return "LCTRL";
    case 0xA3: return "RCTRL";
    case 0x09: return "TAB";
    case 0x14: return "CAPS";
    default: break;
    }
    if (vk >= 0x70 && vk <= 0x7B) return "F" + std::to_string(vk - 0x70 + 1);
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        return std::string(1, static_cast<char>(vk));
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "VK 0x%02X", vk & 0xFF);
    return buf;
}

// WCAG 2.2 relative-luminance contrast ratio between two sRGB colors (0..255).
// 1.0 for identical colors, 21.0 for black on white. Used by tests to keep the
// theme text and accent above the 4.5:1 / 3:1 thresholds.
inline float contrastRatio(int r1, int g1, int b1, int r2, int g2, int b2)
{
    const auto channel = [](int c) {
        const float s = static_cast<float>(c < 0 ? 0 : (c > 255 ? 255 : c)) / 255.f;
        return s <= 0.03928f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
    };
    const float l1 = 0.2126f * channel(r1) + 0.7152f * channel(g1) + 0.0722f * channel(b1);
    const float l2 = 0.2126f * channel(r2) + 0.7152f * channel(g2) + 0.0722f * channel(b2);
    const float hi = l1 > l2 ? l1 : l2;
    const float lo = l1 > l2 ? l2 : l1;
    return (hi + 0.05f) / (lo + 0.05f);
}

// Frame-rate independent approach with a reduced-motion snap: when motion is
// reduced the value jumps straight to the target, otherwise it eases with the
// same dt * speed step the widgets used before.
inline float animApproach(float current, float target, float dt, float speed, bool reduceMotion)
{
    if (reduceMotion) return target;
    const float step = dt > 0.f ? dt * speed : 1.f;
    const float k = step > 1.f ? 1.f : step;
    return current + (target - current) * k;
}

// Radar sweep angle in radians (0..2pi) for a rotating scan line. Reduced
// motion pins it at 0 so the radar stays still.
inline float radarSweepAngle(float t, bool reduceMotion, float periodSeconds = 4.f)
{
    if (reduceMotion || !std::isfinite(t) || !(periodSeconds > 0.f)) return 0.f;
    const float phase = std::fmod(t / periodSeconds, 1.f);
    return (phase < 0.f ? phase + 1.f : phase) * 6.2831853f;
}

// Top-left HUD status card: a status dot tone plus label/value segments. The
// renderer draws the segments with muted labels and tone-colored values; the
// plain-text hudNarrowText stays for narrow displays.
struct HudSegment {
    std::string label;
    std::string value;
    int tone = 0; // 0 neutral, 1 ok, 2 warn, 3 bad
};

struct HudStatusModel {
    int tone = 0; // overall status dot
    std::vector<HudSegment> segments;
};

inline HudStatusModel hudStatusModel(bool worldOk, size_t players, double nearest,
    bool cameraOk, float fps, float peak = 0.f, int unit = 0)
{
    HudStatusModel m;
    if (!worldOk) m.tone = 2;
    else if (players == 0 || !cameraOk) m.tone = 2;
    else m.tone = 1;
    m.segments.push_back({ "world", worldOk ? "ok" : "none", worldOk ? 1 : 2 });
    m.segments.push_back({ "players", std::to_string(players), players > 0 ? 1 : 0 });
    if (nearest >= 0.0) {
        m.segments.push_back({ "nearest", distanceLabel(nearest, unit), 0 });
    }
    m.segments.push_back({ "camera", cameraOk ? "ok" : "none", cameraOk ? 1 : 2 });
    char fpsBuf[32]{};
    std::snprintf(fpsBuf, sizeof(fpsBuf), "%.0f", static_cast<double>(fps));
    m.segments.push_back({ "fps", fpsBuf, fps >= 45.f ? 1 : (fps > 0.f ? 2 : 0) });
    if (hudShowPeak(fps, peak)) {
        char pk[32]{};
        std::snprintf(pk, sizeof(pk), "%.0f", static_cast<double>(peak));
        m.segments.push_back({ "peak", pk, 0 });
    }
    return m;
}

// Footer right side: offsets freshness, frame rate, session clock and the
// read-only marker, joined with the same "  ·  " separator as footerRightText.
inline std::string footerMetaText(const std::string& offsetsShort, float fps,
    bool clockOn, uint64_t elapsedSec)
{
    std::string out;
    const auto add = [&out](const std::string& part) {
        if (part.empty()) return;
        if (!out.empty()) out += "  \u00b7  ";
        out += part;
    };
    add(offsetsShort);
    if (std::isfinite(fps) && fps > 0.f) {
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.0f fps", static_cast<double>(fps));
        add(buf);
    }
    if (clockOn) add("session " + sessionClockText(elapsedSec));
    add("read-only");
    return out;
}

// ===== 1.69: radar basis, compass, loot filter and hidden tint =====

// Ground-plane camera basis for a yaw angle, same as worldToScreen:
// yaw 0 looks along +X and +Y is to the right. Returns lateral (right) and
// forward offsets in the same unit as dx / dy.
inline void groundLocal(float dx, float dy, float yawDeg, float& lateral, float& forward)
{
    const float rad = yawDeg * 3.14159265f / 180.f;
    const float c = std::cos(rad), s = std::sin(rad);
    lateral = -dx * s + dy * c;
    forward = dx * c + dy * s;
}

// 1.89: radar layout: 0 circle, 1 square.
inline int radarShapeCount() { return 2; }
inline const char* radarShapeName(int shape)
{
    return shape == 1 ? "Square" : "Circle";
}
inline bool radarShapeValid(int shape) { return shape >= 0 && shape <= radarShapeCount() - 1; }

// 1.90: radar page note text that follows the selected map shape.
inline std::string radarShapeNote(int shape, bool smartRadar)
{
    std::string out = shape == 1 ? "Blips beyond range sit on the rim (square clamp)."
                                 : "Blips beyond range sit on the rim (circular clamp).";
    if (smartRadar) out += " Smart radar dims off-camera blips.";
    return out;
}

// 1.89: rim point for the radar shape at an angle in radians, clockwise from
// up. Returns the offset from the radar center: radius for the circle, the
// square edge for the square layout.
struct RadarPoint { float x = 0.f; float y = 0.f; };
inline RadarPoint radarEdgePoint(float angleRad, float radius, bool square)
{
    if (!std::isfinite(angleRad) || !std::isfinite(radius) || radius <= 0.f) return {};
    const float s = std::sin(angleRad), c = std::cos(angleRad);
    float dist = radius;
    if (square) {
        const float m = std::fabs(s) > std::fabs(c) ? std::fabs(s) : std::fabs(c);
        if (m > 1.0e-6f) dist = radius / m;
    }
    return { s * dist, -c * dist };
}

// Radar blip from a world offset in cm. Camera-up mode puts the camera
// forward on top. North-up mode puts world +X (north) on top and +Y (east)
// on the right. Clamps to the radar circle, or the square with shape 1.
inline RadarBlip radarBlipWorld(float dx, float dy, float yawDeg, float rangeM, bool northUp, int shape = 0)
{
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(yawDeg) || !std::isfinite(rangeM) || rangeM <= 0.f)
        return {};
    float lateral = 0.f, forward = 0.f;
    if (northUp) {
        lateral = dy;
        forward = dx;
    } else {
        groundLocal(dx, dy, yawDeg, lateral, forward);
    }
    if (shape == 1) return radarBlipSquare(lateral * 0.01f, forward * 0.01f, rangeM);
    return radarBlip(lateral * 0.01f, forward * 0.01f, rangeM);
}

// Compass point angle in radians, clockwise from up. point: 0 = N (+X),
// 1 = E (+Y), 2 = S (-X), 3 = W (-Y). In camera-up mode the ring turns with
// the yaw; in north-up mode it stays fixed.
inline float radarCompassAngle(int point, float yawDeg, bool northUp)
{
    float deg = static_cast<float>((point & 3) * 90);
    if (!northUp) deg -= yawDeg;
    deg = std::fmod(deg, 360.f);
    if (deg < 0.f) deg += 360.f;
    return deg * 3.14159265f / 180.f;
}

// Player arrow angle in radians, clockwise from up. Camera-up points up;
// north-up turns with the camera yaw.
inline float radarArrowAngle(float yawDeg, bool northUp)
{
    if (!northUp || !std::isfinite(yawDeg)) return 0.f;
    float deg = std::fmod(yawDeg, 360.f);
    if (deg < 0.f) deg += 360.f;
    return deg * 3.14159265f / 180.f;
}

// Loot filter: rarity at or above minRarity (0 = all, 5 = mythic) and inside
// maxDistance (<= 0 means no limit).
inline bool lootVisible(int rarity, double distance, int minRarity, float maxDistance)
{
    if (minRarity < 0) minRarity = 0;
    if (minRarity > 5) minRarity = 5;
    if (rarity < minRarity) return false;
    if (maxDistance > 0.f && distance > static_cast<double>(maxDistance)) return false;
    return true;
}

// Loot label with an optional distance: "Ranger AR  42 m".
inline std::string lootLabel(const std::string& raw, size_t maxLen, double distance, bool showDistance, int unit = 0)
{
    std::string out = lootShortName(raw, maxLen);
    if (!showDistance || !std::isfinite(distance) || distance < 0.0) return out;
    return out + "  " + distanceLabel(distance, unit);
}

// Alpha for a player the visibility check marks as hidden. Visible players
// and the disabled option keep full alpha. Hidden ones fade to 45%.
inline float visibilityAlpha(bool visible, bool dimHidden, float hiddenAlpha = 0.45f)
{
    if (!dimHidden || visible) return 1.f;
    if (!std::isfinite(hiddenAlpha)) return 0.45f;
    if (hiddenAlpha < 0.15f) hiddenAlpha = 0.15f;
    if (hiddenAlpha > 1.f) hiddenAlpha = 1.f;
    return hiddenAlpha;
}

// ===== 1.71: vitals bars, radar trail alpha, radar range bounds =====

// Normalizes a bar value to 0..1. Bad input (NaN, max <= 0) returns 0.
inline float normalizeBar(float value, float max)
{
    if (!std::isfinite(value) || !std::isfinite(max) || max <= 0.f) return 0.f;
    if (value <= 0.f) return 0.f;
    if (value >= max) return 1.f;
    return value / max;
}

// Filled height in px for a vertical bar of height px at fraction 0..1.
inline float barFillHeight(float height, float fraction)
{
    if (!std::isfinite(height) || height <= 0.f) return 0.f;
    if (!std::isfinite(fraction)) return 0.f;
    if (fraction <= 0.f) return 0.f;
    if (fraction >= 1.f) return height;
    return height * fraction;
}

// Health bar color by fraction: green above 60%, yellow above 30%, red below.
inline void healthBarColor(float fraction, int& r, int& g, int& b)
{
    if (!std::isfinite(fraction)) fraction = 0.f;
    if (fraction > 0.6f) { r = 90; g = 220; b = 120; return; }
    if (fraction > 0.3f) { r = 255; g = 200; b = 70; return; }
    r = 245; g = 90; b = 90;
}

// Number of vertical bars drawn left of the box: health, shield, overshield.
inline int vitalsBarCount(bool health, bool shield, bool overshield)
{
    return (health ? 1 : 0) + (shield ? 1 : 0) + (overshield ? 1 : 0);
}

// 1.83: number of pieces in a segmented vitals bar: four at normal box
// heights, one for tiny boxes or bad input.
inline int vitalsBarSegmentCount(float heightPx)
{
    if (!std::isfinite(heightPx) || heightPx < 24.f) return 1;
    return 4;
}

// Radar trail dot alpha, oldest (20) to newest (90).
inline int radarTrailAlpha(int index, int size)
{
    if (size <= 1) return 90;
    if (index < 0) index = 0;
    if (index > size - 1) index = size - 1;
    return 20 + (70 * index) / (size - 1);
}

// Radar range bounds shared by the slider, load clamp and zoom hotkey.
inline constexpr float kRadarRangeMin = 20.f;
inline constexpr float kRadarRangeMax = 800.f;

// 1.72: responsive menu geometry. The menu scales with the Menu scale setting
// (80..140%) and never grows past the screen minus a small margin. The same
// numbers drive the preview renders, so tests cover the clamp and centering.
struct MenuSize {
    float width = 820.f;
    float height = 700.f;
};

struct MenuRect {
    float x = 0.f;
    float y = 0.f;
    float width = 820.f;
    float height = 700.f;
};

inline MenuSize menuWindowSize(float screenW, float screenH, int scalePct)
{
    if (!(screenW > 0.f) || !std::isfinite(screenW)) screenW = 1920.f;
    if (!(screenH > 0.f) || !std::isfinite(screenH)) screenH = 1080.f;
    if (scalePct < 80) scalePct = 80;
    if (scalePct > 140) scalePct = 140;
    const float k = static_cast<float>(scalePct) / 100.f;
    float w = 820.f * k;
    float h = 700.f * k;
    const float maxW = screenW - 48.f > 640.f ? screenW - 48.f : 640.f;
    const float maxH = screenH - 48.f > 520.f ? screenH - 48.f : 520.f;
    if (w > maxW) w = maxW;
    if (h > maxH) h = maxH;
    return { w, h };
}

inline MenuRect menuWindowRect(float screenW, float screenH, int scalePct)
{
    if (!(screenW > 0.f) || !std::isfinite(screenW)) screenW = 1920.f;
    if (!(screenH > 0.f) || !std::isfinite(screenH)) screenH = 1080.f;
    const MenuSize s = menuWindowSize(screenW, screenH, scalePct);
    float x = (screenW - s.width) * 0.5f;
    float y = (screenH - s.height) * 0.5f;
    if (x < 8.f) x = 8.f;
    if (y < 8.f) y = 8.f;
    return { x, y, s.width, s.height };
}

// Sidebar width and compact flag for narrow windows (80% scale or small screens).
inline float menuSidebarWidth(float windowWidth)
{
    return windowWidth < 760.f ? 164.f : 196.f;
}

inline bool menuCompact(float windowWidth)
{
    return windowWidth < 760.f;
}

inline float menuContentPadding(float windowWidth)
{
    return windowWidth < 760.f ? 16.f : 22.f;
}

// ===== 1.73: player info labels, loot categories, visibility gate =====

inline std::string lowerAscii(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

inline bool containsNoCase(const std::string& haystack, const char* needle)
{
    if (!needle || !*needle) return false;
    return lowerAscii(haystack).find(lowerAscii(needle)) != std::string::npos;
}

// Short platform label for the ESP info line: PC, PS, XB, SW, MOB or MAC.
// Unknown strings return empty so the line stays clean.
inline std::string platformShortName(const std::string& raw)
{
    const std::string s = lowerAscii(raw);
    if (s.empty()) return {};
    if (s.find("windows") != std::string::npos || s == "win" || s == "pc") return "PC";
    if (s.find("wingdk") != std::string::npos || s.find("xbox") != std::string::npos
        || s.find("xsx") != std::string::npos || s.find("xb1") != std::string::npos || s == "xb") return "XB";
    if (s.find("ps5") != std::string::npos || s.find("ps4") != std::string::npos
        || s.find("playstation") != std::string::npos || s == "psn" || s == "ps") return "PS";
    if (s.find("switch") != std::string::npos || s == "nx") return "SW";
    if (s.find("android") != std::string::npos || s.find("ios") != std::string::npos
        || s.find("mobile") != std::string::npos) return "MOB";
    if (s.find("mac") != std::string::npos) return "MAC";
    return {};
}

// Short held-weapon label: strips class prefixes, turns underscores into
// spaces, collapses spaces and clips to maxLen.
inline std::string weaponShortName(const std::string& raw, size_t maxLen = 18)
{
    std::string s = raw;
    static const char* kPrefixes[] = { "Default__", "BP_", "WID_", "Athena_", "Weapon_", "Item_", "Pickup_" };
    bool changed = true;
    while (changed) {
        changed = false;
        for (const char* p : kPrefixes) {
            const size_t n = std::strlen(p);
            if (s.size() >= n && lowerAscii(s.substr(0, n)) == lowerAscii(p)) {
                s.erase(0, n);
                changed = true;
            }
        }
    }
    for (char& c : s)
        if (c == '_') c = ' ';
    std::string out;
    bool prevSpace = true;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            if (!prevSpace) { out.push_back(' '); prevSpace = true; }
        } else {
            out.push_back(c);
            prevSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > maxLen) out.resize(maxLen);
    return out;
}

// One compact ESP info line: "PC · 5 kills · Ranger AR 24". Missing or
// disabled parts are skipped. Uses the Latin-1 middle dot the font has.
inline std::string playerInfoText(const std::string& platform, bool hasPlatform, int kills, bool hasKills,
    const std::string& weapon, bool hasWeapon, bool showPlatform, bool showKills, bool showWeapon,
    int ammo = 0, bool hasAmmo = false, bool reloading = false, bool showAmmo = false,
    int level = 0, bool hasLevel = false, bool showLevel = false,
    int team = 0, bool hasTeam = false, bool showTeam = false)
{
    std::string out;
    const auto add = [&](const std::string& part) {
        if (part.empty()) return;
        if (!out.empty()) out += " \u00b7 ";
        out += part;
    };
    if (showLevel && hasLevel && level > 0) add("Lv " + std::to_string(level));
    if (showPlatform && hasPlatform) add(platformShortName(platform));
    if (showKills && hasKills && kills >= 0)
        add(std::to_string(kills) + (kills == 1 ? " kill" : " kills"));
    if (showTeam && hasTeam && team >= 0) add("Team " + std::to_string(team)); // 1.80: team ID
    if (showWeapon && hasWeapon) {
        std::string w = weaponShortName(weapon, 18);
        if (showAmmo && hasAmmo) {
            if (reloading) w += " (reload)";
            else w += " " + std::to_string(ammo);
        }
        add(w);
    } else if (showAmmo && hasAmmo) {
        add(reloading ? std::string("reloading") : (std::to_string(ammo) + " ammo"));
    }
    return out;
}

// 1.75: compact player state flags for the info line and nearby list.
// 1.76: adds driving and storm flags. 1.77: adds redeploy and jetpack flags.
// 1.78: adds talking and reboot flags.
inline std::string playerStateText(bool crouched, bool sliding, bool targeting, bool skydiving, bool parachute,
    bool show = true, bool driving = false, bool inStorm = false, bool redeploy = false, bool jetpack = false,
    bool talking = false, bool rebooting = false)
{
    if (!show) return {};
    std::string out;
    const auto add = [&](const char* part) {
        if (!out.empty()) out += " \u00b7 ";
        out += part;
    };
    if (crouched) add("crouch");
    if (sliding) add("slide");
    if (targeting) add("ADS");
    if (skydiving) add("skydive");
    if (parachute) add("glide");
    if (driving) add("driving");
    if (inStorm) add("storm");
    if (redeploy) add("redeploy");
    if (jetpack) add("jetpack");
    if (talking) add("talking");
    if (rebooting) add("reboot");
    return out;
}

// 1.81: health numbers for the info line: "75 HP · 50 SH". Missing or
// disabled parts are skipped. Bad values clamp to 0..999.
inline std::string playerVitalsText(bool hasHealth, float health,
    bool hasShield, float shield, bool enabled = true)
{
    if (!enabled) return {};
    const auto stat = [](float value) {
        if (!std::isfinite(value)) return 0;
        const long v = std::lround(value);
        return static_cast<int>(std::max(0L, std::min(999L, v)));
    };
    std::string out;
    if (hasHealth) out = std::to_string(stat(health)) + " HP";
    if (hasShield) {
        if (!out.empty()) out += " \u00b7 ";
        out += std::to_string(stat(shield)) + " SH";
    }
    return out;
}

// 1.90: local player HUD text. "100 HP \u00b7 50 SH \u00b7 25 OS" with missing
// parts skipped and values clamped to 0..999, same style as playerVitalsText.
inline std::string selfVitalsText(bool hasHealth, float health,
    bool hasShield, float shield, bool hasOvershield, float overshield)
{
    const auto stat = [](float value) {
        if (!std::isfinite(value)) return 0;
        const long v = std::lround(value);
        return static_cast<int>(std::max(0L, std::min(999L, v)));
    };
    std::string out;
    if (hasHealth) out = std::to_string(stat(health)) + " HP";
    if (hasShield) {
        if (!out.empty()) out += " \u00b7 ";
        out += std::to_string(stat(shield)) + " SH";
    }
    if (hasOvershield) {
        if (!out.empty()) out += " \u00b7 ";
        out += std::to_string(stat(overshield)) + " OS";
    }
    return out;
}

// 1.90: local player weapon line: "Ranger AR 24", "Ranger AR (reload)",
// "24 ammo" or "reloading". Empty when no weapon or ammo is known.
inline std::string selfWeaponText(const std::string& weapon, bool hasWeapon,
    int ammo, bool hasAmmo, bool reloading)
{
    std::string w = hasWeapon ? weaponShortName(weapon, 18) : std::string();
    if (hasAmmo && reloading) return w.empty() ? "reloading" : w + " (reload)";
    if (hasAmmo) {
        const int a = ammo < 0 ? 0 : (ammo > 99999 ? 99999 : ammo);
        return w.empty() ? std::to_string(a) + " ammo" : w + " " + std::to_string(a);
    }
    return w;
}

// 1.90: self HUD model: bar fractions and text for the local player card.
struct SelfHudModel {
    bool active = false;
    bool hasHealth = false, hasShield = false, hasOvershield = false;
    float healthFrac = 0.f, shieldFrac = 0.f, overshieldFrac = 0.f;
    bool lowHealth = false;
    bool reloading = false;
    std::string vitals;
    std::string weapon;
};

inline SelfHudModel selfHudModel(bool hasHealth, float health, float maxHealth,
    bool hasShield, float shield, float maxShield,
    bool hasOvershield, float overshield, float maxOvershield,
    const std::string& weapon, bool hasWeapon, int ammo, bool hasAmmo, bool reloading)
{
    SelfHudModel m;
    if (hasHealth) {
        m.hasHealth = true;
        m.healthFrac = normalizeBar(health, maxHealth);
        m.lowHealth = m.healthFrac <= 0.3f;
    }
    if (hasShield) {
        m.hasShield = true;
        m.shieldFrac = normalizeBar(shield, maxShield);
    }
    if (hasOvershield) {
        m.hasOvershield = true;
        m.overshieldFrac = normalizeBar(overshield, maxOvershield);
    }
    m.vitals = selfVitalsText(hasHealth, health, hasShield, shield, hasOvershield, overshield);
    m.weapon = selfWeaponText(weapon, hasWeapon, ammo, hasAmmo, reloading);
    m.reloading = hasAmmo && reloading;
    m.active = !m.vitals.empty() || !m.weapon.empty();
    return m;
}

// 1.75: clip a UTF-8 string to maxLen bytes without splitting a code point.
inline std::string clipText(const std::string& raw, size_t maxLen)
{
    if (raw.size() <= maxLen) return raw;
    if (maxLen <= 3) return raw.substr(0, maxLen);
    size_t cut = maxLen - 3;
    while (cut > 0 && (static_cast<unsigned char>(raw[cut]) & 0xC0) == 0x80) --cut;
    return raw.substr(0, cut) + "...";
}

// 1.80: loot buckets split Throwables, Consumables and Traps/Utility.
enum class LootCategory { Weapon = 0, Ammo = 1, Heal = 2, Material = 3, Throwable = 4, Consumable = 5, Trap = 6, Other = 7 };

// 1.80: smart heals. Health items check the health threshold, shield items
// check the shield threshold and both-items show when either stat is low.
enum class HealKind { None = 0, Health, Shield, Both };

inline HealKind healItemKind(const std::string& raw)
{
    const std::string s = lowerAscii(raw);
    if (s.empty()) return HealKind::None;
    if (containsNoCase(s, "chug jug") || containsNoCase(s, "chug splash") || containsNoCase(s, "slurp"))
        return HealKind::Both;
    if (containsNoCase(s, "shield") || containsNoCase(s, "potion")) return HealKind::Shield;
    if (containsNoCase(s, "med") || containsNoCase(s, "bandage") || containsNoCase(s, "health")
        || containsNoCase(s, "heal") || containsNoCase(s, "apple")) return HealKind::Health;
    return HealKind::Both;
}

inline bool smartHealVisible(const std::string& raw, float health, float shield,
    float healthBelow, float shieldBelow)
{
    if (!std::isfinite(health) || !std::isfinite(shield)
        || !std::isfinite(healthBelow) || !std::isfinite(shieldBelow)) return true;
    switch (healItemKind(raw)) {
    case HealKind::Health: return health < healthBelow;
    case HealKind::Shield: return shield < shieldBelow;
    case HealKind::Both: return health < healthBelow || shield < shieldBelow;
    default: return true;
    }
}

// 1.80: hide loot and container extras while aiming down sights.
inline bool adsHideActive(bool enabled, bool targeting)
{
    return enabled && targeting;
}

// 1.81: loot FOV keeps items inside a circle around the screen centre.
inline bool lootInFov(float sx, float sy, float cx, float cy, float radius, bool enabled)
{
    if (!enabled || radius <= 0.f) return true;
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(cx)
        || !std::isfinite(cy) || !std::isfinite(radius)) return true;
    const float dx = sx - cx;
    const float dy = sy - cy;
    return dx * dx + dy * dy <= radius * radius;
}

// Classifies a loot label by common item words. The order matters: ammo,
// traps and heals win over the weapon words, so "Ammo: Shells", "Launch Pad"
// and "Shield Potion" do not fall into the weapon bucket.
inline LootCategory lootCategory(const std::string& raw)
{
    const std::string s = lowerAscii(raw);
    if (s.empty()) return LootCategory::Other;
    if (containsNoCase(s, "ammo") || containsNoCase(s, "shells") || containsNoCase(s, "bullets")
        || containsNoCase(s, "rockets")) return LootCategory::Ammo;
    if (containsNoCase(s, "trap") || containsNoCase(s, "launch pad") || containsNoCase(s, "bounce pad")
        || containsNoCase(s, "jump pad") || containsNoCase(s, "directional pad") || containsNoCase(s, "turret")
        || containsNoCase(s, "spike") || containsNoCase(s, "shield bubble") || containsNoCase(s, "bubble")
        || containsNoCase(s, "port-a") || containsNoCase(s, "rift-to-go")) return LootCategory::Trap;
    if (containsNoCase(s, "shield") || containsNoCase(s, "med kit") || containsNoCase(s, "medkit")
        || containsNoCase(s, "bandage") || containsNoCase(s, "chug") || containsNoCase(s, "slurp")
        || containsNoCase(s, "heal") || containsNoCase(s, "health") || containsNoCase(s, "potion")
        || containsNoCase(s, "splash") || containsNoCase(s, "juice") || containsNoCase(s, "apple")
        || containsNoCase(s, "med")) return LootCategory::Heal;
    if (containsNoCase(s, "fish") || containsNoCase(s, "banana") || containsNoCase(s, "meat")
        || containsNoCase(s, "mushroom") || containsNoCase(s, "corn") || containsNoCase(s, "cabbage")
        || containsNoCase(s, "pepper")) return LootCategory::Consumable;
    if (containsNoCase(s, "wood") || containsNoCase(s, "stone") || containsNoCase(s, "metal")
        || containsNoCase(s, "brick") || containsNoCase(s, "material") || containsNoCase(s, "resource"))
        return LootCategory::Material;
    if (containsNoCase(s, "rifle") || containsNoCase(s, "shotgun") || containsNoCase(s, "smg")
        || containsNoCase(s, "pistol") || containsNoCase(s, "sniper") || containsNoCase(s, "revolver")
        || containsNoCase(s, "bow") || containsNoCase(s, "pickaxe") || containsNoCase(s, "harvest")
        || containsNoCase(s, "sword") || containsNoCase(s, "blade") || containsNoCase(s, "launcher")
        || containsNoCase(s, "rpg") || containsNoCase(s, "weapon")
        || containsNoCase(s, "gun") || containsNoCase(s, "dmr") || containsNoCase(s, "cannon")
        || containsNoCase(s, "grappler") || containsNoCase(s, "scar") || containsNoCase(s, "pump")
        || containsNoCase(s, "tac") || containsNoCase(s, "burst") || containsNoCase(s, "heavy")
        || containsNoCase(s, "drum") || containsNoCase(s, "lever") || containsNoCase(s, "charge")
        || containsNoCase(s, "hunting") || containsNoCase(s, "thermal") || containsNoCase(s, "scoped")
        || containsNoCase(s, "suppressed") || containsNoCase(s, "infantry") || containsNoCase(s, "sidearm")
        || containsNoCase(s, "hand cannon") || containsNoCase(s, "machine")) return LootCategory::Weapon;
    if (containsNoCase(s, "grenade") || containsNoCase(s, "clinger") || containsNoCase(s, "stink")
        || containsNoCase(s, "shockwave") || containsNoCase(s, "boogie") || containsNoCase(s, "impulse")
        || containsNoCase(s, "snowball") || containsNoCase(s, "throwable")) return LootCategory::Throwable;
    return LootCategory::Other;
}

inline bool lootCategoryVisible(LootCategory cat, bool weapons, bool ammo, bool heals, bool materials, bool other,
    bool throwables = true, bool consumables = true, bool traps = true)
{
    switch (cat) {
    case LootCategory::Weapon: return weapons;
    case LootCategory::Ammo: return ammo;
    case LootCategory::Heal: return heals;
    case LootCategory::Material: return materials;
    case LootCategory::Throwable: return throwables;
    case LootCategory::Consumable: return consumables;
    case LootCategory::Trap: return traps;
    default: return other;
    }
}

// 1.76: weapon type for the loot weapon filters. Order matters: shotguns win
// over "tac", snipers win over "rifle", pistols win over "cannon" and SMGs
// win over "gun". Tools and explosives stay in Other.
enum class LootWeaponClass { Rifle = 0, Shotgun = 1, Smg = 2, Pistol = 3, Sniper = 4, Other = 5 };

inline LootWeaponClass lootWeaponClass(const std::string& raw)
{
    const std::string s = lowerAscii(raw);
    if (s.empty()) return LootWeaponClass::Other;
    if (containsNoCase(s, "pickaxe") || containsNoCase(s, "harvest") || containsNoCase(s, "sword")
        || containsNoCase(s, "blade") || containsNoCase(s, "bow") || containsNoCase(s, "grappler")
        || containsNoCase(s, "launcher") || containsNoCase(s, "rpg") || containsNoCase(s, "grenade")
        || containsNoCase(s, "rocket")) return LootWeaponClass::Other;
    if (containsNoCase(s, "shotgun") || containsNoCase(s, "pump") || containsNoCase(s, "double barrel")
        || containsNoCase(s, "thunderbolt")) return LootWeaponClass::Shotgun;
    if (containsNoCase(s, "sniper") || containsNoCase(s, "hunting rifle") || containsNoCase(s, "bolt-action")
        || containsNoCase(s, "dmr") || containsNoCase(s, "marksman") || containsNoCase(s, "rail gun"))
        return LootWeaponClass::Sniper;
    if (containsNoCase(s, "pistol") || containsNoCase(s, "revolver") || containsNoCase(s, "hand cannon")
        || containsNoCase(s, "sidearm") || containsNoCase(s, "flint")) return LootWeaponClass::Pistol;
    if (containsNoCase(s, "smg") || containsNoCase(s, "submachine") || containsNoCase(s, "drum gun")
        || containsNoCase(s, "machine gun") || containsNoCase(s, "stinger") || containsNoCase(s, "rapid fire"))
        return LootWeaponClass::Smg;
    if (containsNoCase(s, "rifle") || containsNoCase(s, "scar") || containsNoCase(s, "burst")
        || containsNoCase(s, "assault") || containsNoCase(s, "ranger") || containsNoCase(s, "infantry")
        || containsNoCase(s, "hammer") || containsNoCase(s, "striker") || containsNoCase(s, "red-eye")
        || containsNoCase(s, "mk-") || containsNoCase(s, "ar")) return LootWeaponClass::Rifle;
    return LootWeaponClass::Other;
}

// 1.78: profile index for the per-weapon aim tuning.
inline int aimProfileIndex(const std::string& weapon)
{
    return static_cast<int>(lootWeaponClass(weapon));
}

// 1.79: shotgun-only trigger. Uses the same weapon classes as the aim profiles.
inline bool triggerWeaponAllowed(bool shotgunOnly, const std::string& weapon)
{
    if (!shotgunOnly) return true;
    return aimProfileIndex(weapon) == 1;
}

inline bool lootWeaponClassVisible(LootWeaponClass cls, bool rifles, bool shotguns, bool smgs,
    bool pistols, bool snipers, bool other)
{
    switch (cls) {
    case LootWeaponClass::Rifle: return rifles;
    case LootWeaponClass::Shotgun: return shotguns;
    case LootWeaponClass::Smg: return smgs;
    case LootWeaponClass::Pistol: return pistols;
    case LootWeaponClass::Sniper: return snipers;
    default: return other;
    }
}

// 1.77: ammo type for the loot ammo filters.
enum class LootAmmoClass { Light = 0, Medium, Heavy, Shells, Rockets, Other };

inline LootAmmoClass lootAmmoClass(const std::string& raw)
{
    const std::string s = lowerAscii(raw);
    if (s.empty()) return LootAmmoClass::Other;
    if (containsNoCase(s, "shell") || containsNoCase(s, "shotgun ammo")) return LootAmmoClass::Shells;
    if (containsNoCase(s, "rocket") || containsNoCase(s, "explosive") || containsNoCase(s, "grenade")
        || containsNoCase(s, "missile")) return LootAmmoClass::Rockets;
    if (containsNoCase(s, "heavy")) return LootAmmoClass::Heavy;
    if (containsNoCase(s, "medium")) return LootAmmoClass::Medium;
    if (containsNoCase(s, "light")) return LootAmmoClass::Light;
    return LootAmmoClass::Other;
}

inline bool lootAmmoClassVisible(LootAmmoClass cls, bool light, bool medium, bool heavy,
    bool shells, bool rockets, bool other)
{
    switch (cls) {
    case LootAmmoClass::Light: return light;
    case LootAmmoClass::Medium: return medium;
    case LootAmmoClass::Heavy: return heavy;
    case LootAmmoClass::Shells: return shells;
    case LootAmmoClass::Rockets: return rockets;
    default: return other;
    }
}

// 1.76: all loot filters in one place so the ESP and the radar apply the same
// rules (rarity, range, category and weapon type). 1.77: ammo types.
// 1.80: throwables, consumables, traps, smart heals and hide on ADS.
struct LootFilter {
    int minRarity = 0;
    float maxDistance = 250.f;
    bool weapons = true, ammo = true, heals = true, materials = true, other = true;
    bool throwables = true, consumables = true, traps = true;
    bool rifles = true, shotguns = true, smgs = true, pistols = true, snipers = true, otherGuns = true;
    bool ammoLight = true, ammoMedium = true, ammoHeavy = true, ammoShells = true, ammoRockets = true, ammoOther = true;
    bool smartHeals = false;
    float smartHealthThreshold = 75.f;
    float smartShieldThreshold = 75.f;
    float selfHealth = 100.f;
    float selfShield = 100.f;
    bool haveVitals = false;

    bool passes(const std::string& name, int rarity, double distance) const
    {
        if (!lootVisible(rarity, distance, minRarity, maxDistance)) return false;
        const LootCategory cat = lootCategory(name);
        if (!lootCategoryVisible(cat, weapons, ammo, heals, materials, other, throwables, consumables, traps))
            return false;
        if (cat == LootCategory::Weapon
            && !lootWeaponClassVisible(lootWeaponClass(name), rifles, shotguns, smgs, pistols, snipers, otherGuns))
            return false;
        if (cat == LootCategory::Ammo
            && !lootAmmoClassVisible(lootAmmoClass(name), ammoLight, ammoMedium, ammoHeavy,
                ammoShells, ammoRockets, ammoOther))
            return false;
        if (cat == LootCategory::Heal && smartHeals && haveVitals
            && !smartHealVisible(name, selfHealth, selfShield, smartHealthThreshold, smartShieldThreshold))
            return false;
        return true;
    }
};

// 1.77: world containers and spectator list entries. 1.78: vending machines,
// campfires, nitro barrels and ascender ziplines.
enum class ContainerKind { Chest = 0, AmmoBox, Llama, SupplyDrop, Vehicle, Vending, Campfire, NitroBarrel, Zipline, Generic };

struct Spectator {
    std::string name;
    std::string platform;
    bool hasPlatform = false;
};

// 1.77: container ESP filters (kind and range). 1.78: new world kinds.
struct ContainerFilter {
    bool chests = true, ammo = true, llamas = true, supply = true, vehicles = true;
    bool vending = true, campfires = true, barrels = true, ziplines = true;
    float maxDistance = 200.f;

    bool passes(ContainerKind kind, double distance) const
    {
        if (!std::isfinite(distance) || distance < 0.0) return false;
        if (maxDistance > 0.f && distance > maxDistance) return false;
        switch (kind) {
        case ContainerKind::Chest: return chests;
        case ContainerKind::AmmoBox: return ammo;
        case ContainerKind::Llama: return llamas;
        case ContainerKind::SupplyDrop: return supply;
        case ContainerKind::Vehicle: return vehicles;
        case ContainerKind::Vending: return vending;
        case ContainerKind::Campfire: return campfires;
        case ContainerKind::NitroBarrel: return barrels;
        case ContainerKind::Zipline: return ziplines;
        default: return chests || ammo || llamas || supply || vehicles || vending || campfires || barrels || ziplines;
        }
    }
};

// 1.77: spectator list text for the HUD and Info page.
inline std::string spectatorListText(const std::vector<Spectator>& list, size_t maxNames = 3)
{
    if (list.empty()) return {};
    if (maxNames == 0) maxNames = 1;
    std::string out;
    size_t shown = 0;
    for (const auto& s : list) {
        if (shown >= maxNames) break;
        std::string part = s.name.empty() ? "player" : s.name;
        if (s.hasPlatform && !s.platform.empty()) part += " (" + platformShortName(s.platform) + ")";
        if (!out.empty()) out += ", ";
        out += part;
        ++shown;
    }
    if (list.size() > shown) out += " +" + std::to_string(list.size() - shown);
    return clipText(out, 64);
}

// Visibility gate for aim and trigger: the global visible-only filter and the
// per-feature filter both hide players the render check marks as hidden.
inline bool passesVisibilityGate(bool visible, bool visibleOnly, bool featureVisibleOnly)
{
    return visible || (!visibleOnly && !featureVisibleOnly);
}

// 1.74: safe zone / storm circle data read from AFortSafeZoneIndicator.
struct SafeZone {
    bool valid = false;
    float radiusCm = 0.f;       // current safe zone radius (shrinking)
    float nextRadiusCm = 0.f;   // target radius of the current phase
    float nextNextRadiusCm = 0.f; // radius of the next circle
    double centerX = 0.0, centerY = 0.0;         // current safe zone center
    double nextCenterX = 0.0, nextCenterY = 0.0; // next circle center
    int currentPhase = 0;
    int phaseCount = 0;
    float startShrinkTime = 0.f;
    float finishShrinkTime = 0.f;
    float worldTime = 0.f;
    bool paused = false;
    float timeRemainingPaused = 0.f;
    bool hasNext = false;
};

struct ZoneView {
    bool valid = false;
    int phase = 0;
    int phaseCount = 0;
    float radiusM = 0.f;
    float nextRadiusM = 0.f;
    float distanceM = 0.f;
    float nextDistanceM = 0.f;
    bool inside = false;
    bool nextInside = false;
    bool hasNext = false;
    bool shrinking = false;
    bool paused = false;
    float timeLeft = 0.f;
};

inline ZoneView zoneView(const SafeZone& z, double localX, double localY, bool hasLocal)
{
    ZoneView v;
    v.valid = z.valid;
    if (!z.valid) return v;
    v.phaseCount = z.phaseCount > 0 ? z.phaseCount : 0;
    v.phase = z.currentPhase + 1;
    if (v.phase < 1) v.phase = 1;
    if (v.phaseCount > 0 && v.phase > v.phaseCount) v.phase = v.phaseCount;
    v.radiusM = z.radiusCm > 0.f ? z.radiusCm * 0.01f : 0.f;
    v.nextRadiusM = z.nextNextRadiusCm > 0.f ? z.nextNextRadiusCm * 0.01f : 0.f;
    v.hasNext = z.hasNext && v.nextRadiusM > 0.f;
    if (hasLocal) {
        const double dx = localX - z.centerX;
        const double dy = localY - z.centerY;
        v.distanceM = static_cast<float>(std::sqrt(dx * dx + dy * dy) * 0.01);
        v.inside = v.distanceM <= v.radiusM;
        if (v.hasNext) {
            const double nx = localX - z.nextCenterX;
            const double ny = localY - z.nextCenterY;
            v.nextDistanceM = static_cast<float>(std::sqrt(nx * nx + ny * ny) * 0.01);
            v.nextInside = v.nextDistanceM <= v.nextRadiusM;
        }
    }
    v.paused = z.paused;
    if (z.worldTime > 0.f) {
        if (z.paused) {
            v.timeLeft = z.timeRemainingPaused > 0.f ? z.timeRemainingPaused : 0.f;
        } else if (z.worldTime < z.startShrinkTime) {
            v.timeLeft = z.startShrinkTime - z.worldTime;
        } else if (z.worldTime < z.finishShrinkTime) {
            v.shrinking = true;
            v.timeLeft = z.finishShrinkTime - z.worldTime;
        }
    }
    if (v.timeLeft < 0.f) v.timeLeft = 0.f;
    return v;
}

inline std::string zoneTimerText(float seconds)
{
    if (!(seconds > 0.f)) return "0:00";
    int total = static_cast<int>(seconds);
    if (total > 5999) total = 5999;
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

inline std::string zoneChipText(const ZoneView& v, int unit = 0)
{
    if (!v.valid) return {};
    std::string out = "ZONE ";
    if (v.phaseCount > 0) out += std::to_string(v.phase) + "/" + std::to_string(v.phaseCount);
    else out += std::to_string(v.phase);
    if (v.paused) out += " \u00b7 paused " + zoneTimerText(v.timeLeft);
    else if (v.shrinking) out += " \u00b7 shrink " + zoneTimerText(v.timeLeft);
    else if (v.timeLeft > 0.f) out += " \u00b7 next " + zoneTimerText(v.timeLeft);
    out += " \u00b7 " + distanceLabel(v.distanceM, unit);
    out += v.inside ? " \u00b7 inside" : " \u00b7 outside";
    if (v.hasNext && !v.nextInside && v.nextDistanceM > 0.f)
        out += " \u00b7 next " + distanceLabel(v.nextDistanceM, unit);
    return out;
}

struct ZoneRadarCircle {
    float x = 0.f;
    float y = 0.f;
    float r = 0.f;
    bool visible = false;
};

// Maps a zone circle to radar space. x/y are -1..1 around the radar center and
// r is the radius as a fraction of the radar radius. No rim clamp here so the
// caller can clip the circle to the radar disc.
inline ZoneRadarCircle zoneRadarCircle(float dx, float dy, float radiusM, float yawDeg, float rangeM, bool northUp)
{
    ZoneRadarCircle out;
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(radiusM) || !std::isfinite(yawDeg)
        || !std::isfinite(rangeM) || rangeM <= 0.f || radiusM <= 0.f) return out;
    float lateral = 0.f, forward = 0.f;
    if (northUp) {
        lateral = dy;
        forward = dx;
    } else {
        groundLocal(dx, dy, yawDeg, lateral, forward);
    }
    out.x = lateral * 0.01f / rangeM;
    out.y = forward * 0.01f / rangeM;
    out.r = radiusM / rangeM;
    out.visible = true;
    return out;
}

// 1.76: radar arrow toward the next safe zone center. Active only when the
// player is outside the next circle; the tip clamps to the radar rim when the
// next center is beyond range.
struct ZoneNextArrow {
    float x = 0.f;
    float y = 0.f;
    bool onEdge = false;
    bool active = false;
};

inline ZoneNextArrow zoneNextArrow(const ZoneView& zv, float dx, float dy, float yawDeg, float rangeM, bool northUp, int shape = 0)
{
    ZoneNextArrow out;
    if (!zv.valid || !zv.hasNext || zv.nextInside) return out;
    const RadarBlip b = radarBlipWorld(dx, dy, yawDeg, rangeM, northUp, shape);
    out.x = b.x;
    out.y = b.y;
    out.onEdge = b.onEdge;
    out.active = true;
    return out;
}

} // namespace nf
