#pragma once

// 1.4: pure ESP / radar helpers extracted so they are covered by tests.cpp
// without a game or overlay. Header-only, no Windows headers.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nf {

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

} // namespace nf
