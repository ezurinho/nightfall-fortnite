#pragma once
// 1.51: pure sidebar layout for the preset block. The shortcut hint line sits
// at the very bottom of the sidebar; the PRESET label and the four preset
// pills are anchored above it so the last pill never overlaps the hint.

namespace nf {

struct PresetBlock {
    float labelY;     // top of the PRESET label
    float firstPillY; // top of the first pill; pills step by pitch
};

// bodyBottom: bottom edge of the sidebar body (top of the footer bar).
// pillH: pill height; pitch: top-to-top step between pills; count: pills.
// hintH: height reserved for the shortcut hint line; gap: space above it.
inline PresetBlock presetBlockLayout(float bodyBottom, float pillH, float pitch, int count,
    float hintH, float gap)
{
    if (count < 1) count = 1;
    const float bottom = bodyBottom - hintH - gap;
    const float first = bottom - pillH - static_cast<float>(count - 1) * pitch;
    return { first - 22.f, first };
}

} // namespace nf
