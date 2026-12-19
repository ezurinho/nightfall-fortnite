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

// 1.4: whether a player should be drawn, given the filter settings.
inline bool visiblePlayer(bool self, bool dying, bool bot, bool dbno, int team, int myTeam,
    bool teamCheck, bool showBots, bool showDbno, double distance, float maxDistance)
{
    if (self || dying) return false;
    if (!showBots && bot) return false;
    if (!showDbno && dbno) return false;
    if (teamCheck && myTeam >= 0 && team == myTeam) return false;
    if (maxDistance > 0.f && distance > maxDistance) return false;
    return true;
}

} // namespace nf
