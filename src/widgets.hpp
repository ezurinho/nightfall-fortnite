#pragma once

#include "theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// Animated ImGui widget kit (1.7). Same idea as the LianFlow custom::Tab:
// animated accent, hover lerps and a sliding indicator, but built on public
// ImGui API only (no imgui_internal.h, no custom_widgets.cpp). Every control
// shares the theme palette, a 14 px caption font, 17 px body font and 21 px
// heading font, and hides itself when the menu search filter does not match.
namespace widgets {

inline ImVec4 lerpColor(const ImVec4& a, const ImVec4& b, float t)
{
    const float k = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return ImVec4(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k,
        a.z + (b.z - a.z) * k, a.w + (b.w - a.w) * k);
}

// Frame-rate independent approach: 1.0 means "snap this frame".
inline float frameStep(float speed)
{
    const float dt = ImGui::GetIO().DeltaTime;
    const float step = dt > 0.f ? dt * speed : 1.f;
    return step > 1.f ? 1.f : step;
}

inline std::map<ImGuiID, float>& anims()
{
    static std::map<ImGuiID, float> state;
    return state;
}

// Smoothly approaches target (0..1) and returns the current value.
inline float animate(ImGuiID id, float target, float speed = 14.f)
{
    float& value = anims()[id];
    value += (target - value) * frameStep(speed);
    if (value < 0.0005f && target <= 0.f) value = 0.f;
    return value;
}

// ---- search filter ----------------------------------------------------------

inline std::string& filterStorage()
{
    static std::string filter;
    return filter;
}

inline unsigned int& matchCounter()
{
    static unsigned int count = 0;
    return count;
}

inline void setFilter(const char* text)
{
    filterStorage() = text ? text : "";
    matchCounter() = 0;
}

inline unsigned int matchCount()
{
    return matchCounter();
}

inline bool filterActive()
{
    return !filterStorage().empty();
}

inline bool containsIgnoreCase(const std::string& haystack, const std::string& needle)
{
    if (needle.empty()) return true;
    auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    std::string h, n;
    h.reserve(haystack.size());
    n.reserve(needle.size());
    for (unsigned char c : haystack) h.push_back(lower(c));
    for (unsigned char c : needle) n.push_back(lower(c));
    return h.find(n) != std::string::npos;
}

inline bool matchesFilter(const char* label, const char* desc = nullptr)
{
    if (!filterActive()) return true;
    if (label && containsIgnoreCase(label, filterStorage())) return true;
    if (desc && containsIgnoreCase(desc, filterStorage())) return true;
    return false;
}

inline bool matchesFilter(const char* label, const char* desc, const char* extra)
{
    if (!filterActive()) return true;
    return matchesFilter(label, desc) || (extra && containsIgnoreCase(extra, filterStorage()));
}

// ---- drawing helpers --------------------------------------------------------

inline void text(ImDrawList* draw, ImFont* font, float size, ImVec2 pos, const ImVec4& color, const char* value)
{
    if (font) draw->AddText(font, size, pos, ImGui::GetColorU32(color), value);
    else draw->AddText(pos, ImGui::GetColorU32(color), value);
}

inline ImVec2 textSize(ImFont* font, float size, const char* value)
{
    if (font) return font->CalcTextSizeA(size, 100000.f, 0.f, value);
    return ImGui::CalcTextSize(value);
}

// Rounded status chip with a coloured dot. Returns the total width consumed.
inline float drawChip(ImDrawList* draw, ImVec2 pos, const char* label, const ImVec4& color,
    bool dot = true, float height = 24.f, float alpha = 1.f)
{
    const float textW = textSize(theme::smallFont, 14.f, label).x;
    const float gap = dot ? 12.f : 0.f;
    const float width = 20.f + gap + textW;
    const ImVec4 bg(color.x, color.y, color.z, 0.14f * alpha);
    const ImVec4 border(color.x, color.y, color.z, 0.34f * alpha);
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(bg), height * 0.5f);
    draw->AddRect(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(border), height * 0.5f, 0, 1.f);
    float tx = pos.x + 10.f;
    if (dot) {
        draw->AddCircleFilled(ImVec2(tx + 3.f, pos.y + height * 0.5f), 3.f, ImGui::GetColorU32(color, alpha), 12);
        tx += gap;
    }
    text(draw, theme::smallFont, 14.f, ImVec2(tx, pos.y + (height - 14.f * 1.35f) * 0.5f - 1.f),
        lerpColor(theme::textColor, color, 0.45f), label);
    return width;
}

inline void drawIcon(ImDrawList* draw, ImVec2 center, int icon, const ImVec4& color, float scale = 1.f)
{
    const ImU32 c = ImGui::GetColorU32(color);
    const float s = scale;
    switch (icon) {
    case 0: // eye (visuals)
        draw->PathArcTo(ImVec2(center.x, center.y + 2.f * s), 7.f * s, 3.45f, 5.97f, 12);
        draw->PathStroke(c, 0, 1.6f * s);
        draw->PathArcTo(ImVec2(center.x, center.y - 2.f * s), 7.f * s, 0.85f, 3.37f, 12);
        draw->PathStroke(c, 0, 1.6f * s);
        draw->AddCircleFilled(center, 2.4f * s, c, 12);
        break;
    case 1: // crosshair (aimbot)
        draw->AddCircle(center, 6.5f * s, c, 20, 1.6f * s);
        draw->AddCircleFilled(center, 1.6f * s, c, 8);
        draw->AddLine(ImVec2(center.x - 10.f * s, center.y), ImVec2(center.x - 4.f * s, center.y), c, 1.6f * s);
        draw->AddLine(ImVec2(center.x + 4.f * s, center.y), ImVec2(center.x + 10.f * s, center.y), c, 1.6f * s);
        draw->AddLine(ImVec2(center.x, center.y - 10.f * s), ImVec2(center.x, center.y - 4.f * s), c, 1.6f * s);
        draw->AddLine(ImVec2(center.x, center.y + 4.f * s), ImVec2(center.x, center.y + 10.f * s), c, 1.6f * s);
        break;
    case 2: // radar
        draw->AddCircle(center, 8.f * s, c, 20, 1.6f * s);
        draw->AddCircle(center, 4.f * s, c, 16, 1.2f * s);
        draw->AddCircleFilled(ImVec2(center.x + 3.f, center.y - 3.f), 1.6f * s, c, 8);
        draw->AddLine(center, ImVec2(center.x, center.y - 8.f * s), c, 1.2f * s);
        break;
    case 3: // sliders (config)
        for (int i = 0; i < 3; ++i) {
            const float y = center.y + (i - 1) * 5.f * s;
            draw->AddLine(ImVec2(center.x - 8.f * s, y), ImVec2(center.x + 8.f * s, y), c, 1.4f * s);
            const float kx = center.x + (i == 1 ? 3.f : -3.f) * s;
            draw->AddCircleFilled(ImVec2(kx, y), 2.2f * s, c, 8);
        }
        break;
    default: // info circle
        draw->AddCircle(center, 8.f * s, c, 20, 1.6f * s);
        draw->AddCircleFilled(ImVec2(center.x, center.y - 4.f * s), 1.2f * s, c, 8);
        draw->AddLine(ImVec2(center.x, center.y - 1.f * s), ImVec2(center.x, center.y + 5.f * s), c, 1.6f * s);
        break;
    }
}

// ---- card -------------------------------------------------------------------

// Rounded card background drawn behind its content with the draw list channel
// splitter, so any stack of widgets can be wrapped without knowing its height.
class Card {
public:
    Card(const char* id, const char* title = nullptr, const char* subtitle = nullptr)
    {
        (void)id;
        draw_ = ImGui::GetWindowDrawList();
        splitter_.Split(draw_, 2);
        splitter_.SetCurrentChannel(draw_, 1);
        start_ = ImGui::GetCursorScreenPos();
        width_ = ImGui::GetContentRegionAvail().x;
        y_ = start_.y;
        if (title) {
            const float tx = start_.x + 18.f;
            const float titleH = 22.f;
            text(draw_, theme::mediumFont, 19.f, ImVec2(tx, start_.y + 14.f), theme::textColor, title);
            float used = 14.f + titleH + 6.f;
            if (subtitle) {
                text(draw_, theme::smallFont, 14.f, ImVec2(tx, start_.y + 14.f + titleH), theme::mutedText, subtitle);
                used += 18.f;
            } else {
                used += 4.f;
            }
            y_ = start_.y + used;
            // 1.22: flow layout - move the ImGui cursor below the header so stacked
            // cards inside the 680 px menu window do not overlap each other.
            ImGui::SetCursorScreenPos(ImVec2(start_.x + 18.f, y_));
        } else {
            y_ = start_.y + 8.f;
        }
        ImGui::SetCursorScreenPos(ImVec2(start_.x + 18.f, y_));
        innerWidth_ = width_ - 36.f;
    }

    ~Card()
    {
        const float contentBottom = ImGui::GetCursorScreenPos().y;
        if (contentBottom > y_) y_ = contentBottom;
        const ImVec2 min(start_.x, start_.y);
        const ImVec2 max(start_.x + width_, y_ + 6.f);
        splitter_.SetCurrentChannel(draw_, 0);
        draw_->AddRectFilled(min, max, theme::col(theme::cardBackground), 12.f);
        draw_->AddRect(min, max, theme::col(theme::strokeColor), 12.f, 0, 1.f);
        // Thin accent bar at the left edge of every card.
        draw_->AddRectFilled(ImVec2(min.x + 1.f, min.y + 12.f), ImVec2(min.x + 3.f, max.y - 12.f),
            theme::col(theme::accent(), 0.55f), 1.f);
        splitter_.Merge(draw_);
        // 1.22: let the ImGui layout advance past the card (item max position
        // drives the next widget's auto-layout position; SetCursorScreenPos alone
        // is not enough because IsSetPos skips CursorMaxPos).
        const float nextY = max.y + 10.f;
        ImGui::SetCursorScreenPos(ImVec2(start_.x, nextY));
        ImGui::SetItemAllowOverlap();
        ImGui::Dummy(ImVec2(std::max(1.f, width_), 1.f));
        ImGui::SetCursorScreenPos(ImVec2(start_.x, nextY));
    }

private:
    ImDrawList* draw_ = nullptr;
    ImDrawListSplitter splitter_;
    ImVec2 start_{};
    float width_ = 0.f;
    float innerWidth_ = 0.f;
    float y_ = 0.f;
};

// Convenience so rows inside a Card use the card's inner width.
inline float rowWidth()
{
    return ImGui::GetContentRegionAvail().x;
}

// ---- controls ---------------------------------------------------------------

inline bool toggleRow(const char* key, const char* label, bool* value, const char* desc = nullptr)
{
    if (!matchesFilter(label, desc)) return false;
    ImGui::PushID(key);
    const ImGuiID rowId = ImGui::GetID("row");
    const ImGuiID switchId = ImGui::GetID("switch");
    const float width = rowWidth();
    const float height = desc ? 44.f : 32.f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##hit", ImVec2(std::max(1.f, width), height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    const float hover = animate(rowId, hovered ? 1.f : 0.f, 18.f);
    if (hover > 0.01f)
        draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), theme::col(theme::rowHover, hover), 8.f);

    const float labelY = pos.y + (desc ? 4.f : (height - 17.f * 1.35f) * 0.5f - 1.f);
    text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, labelY), theme::textColor, label);
    if (desc)
        text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + 24.f), theme::mutedText, desc);

    const float trackW = 38.f, trackH = 20.f;
    const float tx = pos.x + width - trackW - 8.f;
    const float ty = pos.y + (height - trackH) * 0.5f;
    const float anim = animate(switchId, *value ? 1.f : 0.f, 16.f);
    const ImVec4 trackColor = lerpColor(theme::controlBackground, theme::accent(), anim);
    draw->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH), theme::col(trackColor, 0.95f), 10.f);
    draw->AddRect(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH), theme::col(theme::strokeColor), 10.f);
    const float knobX = tx + 10.f + anim * (trackW - 20.f);
    draw->AddCircleFilled(ImVec2(knobX, ty + trackH * 0.5f), 7.2f, theme::col(lerpColor(theme::mutedText, ImVec4(1.f, 1.f, 1.f, 1.f), anim)), 20);

    ImGui::PopID();
    if (clicked) { *value = !*value; return true; }
    return false;
}

struct SliderState {
    bool active = false;
    float hover = 0.f;
};

inline bool sliderRow(const char* key, const char* label, float* value, float minV, float maxV,
    const char* fmt, const char* desc = nullptr)
{
    if (!matchesFilter(label, desc)) return false;
    ImGui::PushID(key);
    const float width = rowWidth();
    const float headerH = 24.f;
    const float sliderH = 22.f;
    const float extra = desc ? 17.f : 0.f;
    const float height = headerH + 4.f + sliderH + extra + 4.f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    char buffer[48]{};
    std::snprintf(buffer, sizeof(buffer), fmt ? fmt : "%.2f", *value);
    const ImVec2 valueSize = textSize(theme::smallFont, 14.f, buffer);
    text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, pos.y + 1.f), theme::textColor, label);
    // Value pill on the right.
    const float pillW = valueSize.x + 16.f;
    const float pillX = pos.x + width - pillW - 6.f;
    draw->AddRectFilled(ImVec2(pillX, pos.y + 1.f), ImVec2(pillX + pillW, pos.y + 23.f),
        theme::col(theme::accentDim(), 0.9f), 6.f);
    text(draw, theme::smallFont, 14.f, ImVec2(pillX + 8.f, pos.y + 2.f), theme::accentBright(), buffer);

    // Slider hit area.
    const ImVec2 trackMin(pos.x + 10.f, pos.y + headerH + 4.f + (sliderH - 6.f) * 0.5f);
    const ImVec2 trackMax(pos.x + width - 10.f, trackMin.y + 6.f);
    ImGui::SetCursorScreenPos(ImVec2(trackMin.x, pos.y + headerH + 4.f));
    ImGui::InvisibleButton("##slider", ImVec2(std::max(1.f, trackMax.x - trackMin.x), sliderH));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const float hoverAnim = animate(ImGui::GetID("slidehover"), (hovered || held) ? 1.f : 0.f, 18.f);

    float t = maxV > minV ? (*value - minV) / (maxV - minV) : 0.f;
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    bool changed = false;
    if (held) {
        const float mx = ImGui::GetIO().MousePos.x;
        const float nt = (mx - trackMin.x) / (trackMax.x - trackMin.x);
        const float clamped = nt < 0.f ? 0.f : (nt > 1.f ? 1.f : nt);
        const float newValue = minV + clamped * (maxV - minV);
        if (newValue != *value) { *value = newValue; changed = true; }
        t = clamped;
    }

    draw->AddRectFilled(trackMin, trackMax, theme::col(theme::controlBackground), 3.f);
    const float handleX = trackMin.x + t * (trackMax.x - trackMin.x);
    if (handleX > trackMin.x + 1.f)
        draw->AddRectFilled(trackMin, ImVec2(handleX, trackMax.y), theme::col(theme::accent()), 3.f);
    draw->AddCircleFilled(ImVec2(handleX, trackMin.y + 3.f), 6.2f + 1.2f * hoverAnim, theme::col(theme::accentBright()), 20);
    draw->AddCircle(ImVec2(handleX, trackMin.y + 3.f), 8.4f + 1.6f * hoverAnim,
        theme::col(theme::accent(), 0.25f * hoverAnim), 20, 1.4f);

    if (desc)
        text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + headerH + 4.f + sliderH + 1.f),
            theme::mutedText, desc);

    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + height));
    ImGui::PopID();
    return changed;
}

inline bool sliderIntRow(const char* key, const char* label, int* value, int minV, int maxV,
    const char* fmt, const char* desc = nullptr)
{
    float asFloat = static_cast<float>(*value);
    char floatFmt[24]{};
    // "%d ms" style formats become "%.0f ms" through the float slider.
    if (fmt) {
        size_t out = 0;
        for (size_t i = 0; fmt[i] && out + 5 < sizeof(floatFmt); ++i) {
            if (fmt[i] == '%' && fmt[i + 1] == 'd') {
                floatFmt[out++] = '%';
                floatFmt[out++] = '.';
                floatFmt[out++] = '0';
                floatFmt[out++] = 'f';
                ++i; // skip the 'd'
            } else {
                floatFmt[out++] = fmt[i];
            }
        }
        floatFmt[out] = '\0';
    }
    if (sliderRow(key, label, &asFloat, static_cast<float>(minV), static_cast<float>(maxV),
            floatFmt[0] ? floatFmt : "%.0f", desc)) {
        const int rounded = static_cast<int>(asFloat + (asFloat >= 0.f ? 0.5f : -0.5f));
        if (rounded != *value) { *value = rounded; return true; }
    }
    return false;
}

inline bool comboRow(const char* key, const char* label, int* current, const char* const* items,
    int count, const char* desc = nullptr)
{
    if (!matchesFilter(label, desc)) return false;
    ImGui::PushID(key);
    const float width = rowWidth();
    const float height = desc ? 44.f : 34.f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float btnW = 170.f;
    const float bx = pos.x + width - btnW - 4.f;
    const float by = pos.y + (desc ? 4.f : 3.f);
    const float bh = 28.f;

    text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, pos.y + (desc ? 6.f : 4.f)), theme::textColor, label);
    if (desc)
        text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + 26.f), theme::mutedText, desc);

    ImGui::SetCursorScreenPos(ImVec2(bx, by));
    ImGui::InvisibleButton("##combo", ImVec2(btnW, bh));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    const float hover = animate(ImGui::GetID("comboanim"), hovered ? 1.f : 0.f, 18.f);
    draw->AddRectFilled(ImVec2(bx, by), ImVec2(bx + btnW, by + bh),
        theme::col(lerpColor(theme::controlBackground, theme::controlHover, hover)), 8.f);
    draw->AddRect(ImVec2(bx, by), ImVec2(bx + btnW, by + bh),
        theme::col(lerpColor(theme::strokeColor, theme::accentLine(), hover)), 8.f);
    const int sel = (current && *current >= 0 && *current < count) ? *current : 0;
    text(draw, theme::smallFont, 14.f, ImVec2(bx + 10.f, by + 5.f), theme::textColor,
        count > 0 ? items[sel] : "");
    // Chevron.
    const ImU32 chev = theme::col(theme::mutedText);
    const ImVec2 c(bx + btnW - 16.f, by + bh * 0.5f - 1.f);
    draw->AddLine(ImVec2(c.x - 3.5f, c.y - 1.5f), ImVec2(c.x, c.y + 2.f), chev, 1.6f);
    draw->AddLine(ImVec2(c.x, c.y + 2.f), ImVec2(c.x + 3.5f, c.y - 1.5f), chev, 1.6f);

    bool changed = false;
    if (clicked) ImGui::OpenPopup("##popup");
    ImGui::SetNextWindowSize(ImVec2(btnW, 0.f));
    if (ImGui::BeginPopup("##popup")) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.f, 6.f));
        for (int i = 0; i < count; ++i) {
            if (ImGui::Selectable(items[i], sel == i)) {
                if (current) *current = i;
                changed = true;
            }
        }
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + height));
    ImGui::PopID();
    return changed;
}

inline bool pillButton(const char* key, const char* label, bool active, bool capturing = false,
    float width = 170.f, float height = 28.f)
{
    ImGui::PushID(key);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##pill", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float hover = animate(ImGui::GetID("pillhover"), hovered ? 1.f : 0.f, 18.f);
    const ImVec4 bg = capturing ? theme::accentDim()
        : (active ? theme::accentDim() : lerpColor(theme::controlBackground, theme::controlHover, hover));
    const ImVec4 border = (active || capturing) ? theme::accentLine() : lerpColor(theme::strokeColor, theme::accentLine(), hover);
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), theme::col(bg), 8.f);
    draw->AddRect(pos, ImVec2(pos.x + width, pos.y + height), theme::col(border), 8.f);
    const ImVec2 ts = textSize(theme::smallFont, 14.f, label);
    text(draw, theme::smallFont, 14.f,
        ImVec2(pos.x + (width - ts.x) * 0.5f, pos.y + (height - ts.y) * 0.5f),
        capturing ? theme::accentBright() : theme::textColor, label);
    ImGui::PopID();
    return clicked;
}

inline bool actionButton(const char* label, bool primary = false, float width = 0.f, float height = 32.f)
{
    const ImVec2 labelSize = textSize(theme::regularFont, 17.f, label);
    if (width <= 0.f) width = labelSize.x + 30.f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float hover = animate(ImGui::GetID(label), hovered ? 1.f : 0.f, 18.f);
    const ImVec4 base = primary ? theme::accent() : theme::controlBackground;
    const ImVec4 hot = primary ? theme::accentBright() : theme::controlHover;
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height),
        theme::col(lerpColor(base, hot, hover)), 8.f);
    draw->AddRect(pos, ImVec2(pos.x + width, pos.y + height),
        theme::col(primary ? theme::accentLine() : theme::strokeColor), 8.f);
    text(draw, theme::regularFont, 17.f,
        ImVec2(pos.x + (width - labelSize.x) * 0.5f, pos.y + (height - labelSize.y) * 0.5f - 1.f),
        primary ? ImVec4(0.08f, 0.06f, 0.12f, 1.f) : theme::textColor, label);
    return clicked;
}

inline bool searchBox(const char* key, char* buffer, size_t size, float width)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.f, 7.f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::controlBackground);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::controlHover);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme::controlBackground);
    ImGui::PushStyleColor(ImGuiCol_Border, theme::strokeColor);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
    ImGui::SetNextItemWidth(width);
    const bool changed = ImGui::InputTextWithHint(key, "Search settings", buffer, size);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
    return changed;
}

// ---- compatibility: animated tab row (1.6 style) ----------------------------

struct TabAnim {
    float select = 0.f;
    float hover = 0.f;
};

struct TabBarState {
    std::vector<ImVec2> spans; // x0, x1 per tab, in draw order
    float bottom = 0.f;
    float left = 0.f;
    float right = 0.f;
    bool primed = false;
};

inline std::map<ImGuiID, TabBarState>& bars()
{
    static std::map<ImGuiID, TabBarState> state;
    return state;
}

inline std::map<ImGuiID, TabAnim>& tabAnims()
{
    static std::map<ImGuiID, TabAnim> state;
    return state;
}

inline bool tab(const char* bar, const char* label, int* current, int index)
{
    const ImGuiID barId = ImGui::GetID(bar);
    const ImGuiID tabId = ImGui::GetID(label);

    const ImVec2 tsize = ImGui::CalcTextSize(label);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size(tsize.x + 26.f, tsize.y + 12.f);

    ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool pressed = ImGui::IsItemClicked();
    if (pressed) *current = index;

    TabAnim& anim = tabAnims()[tabId];
    const bool selected = *current == index;
    const float step = frameStep(14.f);
    anim.select += ((selected ? 1.f : 0.f) - anim.select) * step;
    anim.hover += ((hovered ? 1.f : 0.f) - anim.hover) * step;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec4 base = lerpColor(theme::mutedText, theme::textColor, anim.hover);
    const ImVec4 color = lerpColor(base, theme::mainColor, anim.select);

    const float radius = 2.2f * anim.select;
    if (radius > 0.05f)
        draw->AddCircleFilled(ImVec2(pos.x + 5.f, pos.y + size.y * 0.5f), radius,
            ImGui::GetColorU32(theme::mainColor));
    draw->AddText(ImVec2(pos.x + 13.f + 7.f * anim.select, pos.y + (size.y - tsize.y) * 0.5f),
        ImGui::GetColorU32(color), label);

    TabBarState& barState = bars()[barId];
    if (index == 0) {
        barState.spans.clear();
        barState.primed = false;
    }
    if (static_cast<int>(barState.spans.size()) <= index) barState.spans.resize(index + 1);
    barState.spans[static_cast<size_t>(index)] = ImVec2(pos.x, pos.x + size.x);
    barState.bottom = pos.y + size.y;

    return pressed;
}

inline void tabUnderline(const char* bar, int current)
{
    auto it = bars().find(ImGui::GetID(bar));
    if (it == bars().end()) return;

    TabBarState& state = it->second;
    if (current < 0 || current >= static_cast<int>(state.spans.size())) return;

    const ImVec2 span = state.spans[static_cast<size_t>(current)];
    if (!state.primed) {
        state.left = span.x;
        state.right = span.y;
        state.primed = true;
    } else {
        const float step = frameStep(12.f);
        state.left += (span.x - state.left) * step;
        state.right += (span.y - state.right) * step;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float y = state.bottom + 1.f;
    const ImVec2 first = state.spans.front();
    const ImVec2 last = state.spans.back();
    draw->AddRectFilled(ImVec2(first.x, y), ImVec2(last.y, y + 2.f),
        ImGui::GetColorU32(ImVec4(1.f, 1.f, 1.f, 0.06f)), 1.f);
    draw->AddRectFilled(ImVec2(state.left + 4.f, y), ImVec2(state.right - 4.f, y + 2.f),
        ImGui::GetColorU32(theme::mainColor), 1.f);
}

} // namespace widgets
