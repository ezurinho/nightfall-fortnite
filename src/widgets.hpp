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

// Smoothly approaches target (0..1) and returns the current value. Reduced
// motion snaps straight to the target.
inline float animate(ImGuiID id, float target, float speed = 14.f)
{
    float& value = anims()[id];
    value = nf::animApproach(value, target, ImGui::GetIO().DeltaTime, speed, theme::reduceMotion);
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

inline void text(ImDrawList* draw, ImFont* font, float size, ImVec2 pos, ImU32 color, const char* value)
{
    if (font) draw->AddText(font, size, pos, color, value);
    else draw->AddText(pos, color, value);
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
    const ImVec4 bg(color.x, color.y, color.z, 0.13f * alpha);
    const ImVec4 border(color.x, color.y, color.z, 0.32f * alpha);
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(bg), height * 0.5f);
    draw->AddRect(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(border), height * 0.5f, 0, 1.f);
    float tx = pos.x + 10.f;
    if (dot) {
        draw->AddCircleFilled(ImVec2(tx + 3.f, pos.y + height * 0.5f), 3.f, ImGui::GetColorU32(color, alpha), 12);
        tx += gap;
    }
    text(draw, theme::smallFont, 14.f, ImVec2(tx, pos.y + (height - 14.f * 1.35f) * 0.5f - 1.f),
        lerpColor(theme::textColor, color, 0.22f), label);
    return width;
}

// Small keycap chip for the HUD hotkey strip and the sidebar shortcut hint.
// Returns the width consumed (including the 8 px horizontal padding).
inline float keycap(ImDrawList* draw, ImVec2 pos, const char* label, float height = 20.f,
    float alpha = 1.f)
{
    const ImVec2 ts = textSize(theme::tinyFont, 12.f, label);
    const float width = ts.x + 14.f;
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height),
        theme::col(theme::controlBackground, 0.95f * alpha), 5.f);
    draw->AddRect(pos, ImVec2(pos.x + width, pos.y + height),
        theme::col(theme::strokeColor, alpha), 5.f, 0, 1.f);
    text(draw, theme::tinyFont, 12.f,
        ImVec2(pos.x + 7.f, pos.y + (height - ts.y) * 0.5f), ImVec4(theme::textColor.x, theme::textColor.y, theme::textColor.z, alpha), label);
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
    case 4: // info circle
        draw->AddCircle(center, 8.f * s, c, 20, 1.6f * s);
        draw->AddCircleFilled(ImVec2(center.x, center.y - 4.f * s), 1.2f * s, c, 8);
        draw->AddLine(ImVec2(center.x, center.y - 1.f * s), ImVec2(center.x, center.y + 5.f * s), c, 1.6f * s);
        break;
    case 5: // search (magnifier)
        draw->AddCircle(ImVec2(center.x - 1.5f * s, center.y - 1.5f * s), 5.5f * s, c, 18, 1.6f * s);
        draw->AddLine(ImVec2(center.x + 2.5f * s, center.y + 2.5f * s), ImVec2(center.x + 7.f * s, center.y + 7.f * s), c, 1.8f * s);
        break;
    case 6: // check
        draw->AddLine(ImVec2(center.x - 5.f * s, center.y), ImVec2(center.x - 1.5f * s, center.y + 3.5f * s), c, 1.8f * s);
        draw->AddLine(ImVec2(center.x - 1.5f * s, center.y + 3.5f * s), ImVec2(center.x + 5.5f * s, center.y - 4.f * s), c, 1.8f * s);
        break;
    case 7: // shield (read-only)
        draw->PathLineTo(ImVec2(center.x, center.y - 8.f * s));
        draw->PathLineTo(ImVec2(center.x + 6.5f * s, center.y - 5.f * s));
        draw->PathLineTo(ImVec2(center.x + 6.f * s, center.y + 2.f * s));
        draw->PathLineTo(ImVec2(center.x, center.y + 8.f * s));
        draw->PathLineTo(ImVec2(center.x - 6.f * s, center.y + 2.f * s));
        draw->PathLineTo(ImVec2(center.x - 6.5f * s, center.y - 5.f * s));
        draw->PathStroke(c, ImDrawFlags_Closed, 1.5f * s);
        break;
    case 8: // bolt (auto / speed)
        draw->PathLineTo(ImVec2(center.x + 1.5f * s, center.y - 8.f * s));
        draw->PathLineTo(ImVec2(center.x - 4.5f * s, center.y + 1.f * s));
        draw->PathLineTo(ImVec2(center.x, center.y + 1.f * s));
        draw->PathLineTo(ImVec2(center.x - 1.5f * s, center.y + 8.f * s));
        draw->PathLineTo(ImVec2(center.x + 4.5f * s, center.y - 1.f * s));
        draw->PathLineTo(ImVec2(center.x, center.y - 1.f * s));
        draw->PathStroke(c, ImDrawFlags_Closed, 1.4f * s);
        break;
    case 9: // keyboard
        draw->AddRect(ImVec2(center.x - 8.f * s, center.y - 5.f * s), ImVec2(center.x + 8.f * s, center.y + 5.f * s), c, 2.f * s, 0, 1.4f * s);
        for (int i = 0; i < 3; ++i)
            draw->AddCircleFilled(ImVec2(center.x + (i - 1) * 4.f * s, center.y - 1.5f * s), 1.f * s, c, 6);
        draw->AddLine(ImVec2(center.x - 4.f * s, center.y + 2.5f * s), ImVec2(center.x + 4.f * s, center.y + 2.5f * s), c, 1.2f * s);
        break;
    case 10: // close (x)
        draw->AddLine(ImVec2(center.x - 4.f * s, center.y - 4.f * s), ImVec2(center.x + 4.f * s, center.y + 4.f * s), c, 1.6f * s);
        draw->AddLine(ImVec2(center.x + 4.f * s, center.y - 4.f * s), ImVec2(center.x - 4.f * s, center.y + 4.f * s), c, 1.6f * s);
        break;
    case 11: // palette (theme)
        draw->AddCircle(center, 7.5f * s, c, 20, 1.5f * s);
        draw->AddCircleFilled(ImVec2(center.x - 3.f * s, center.y - 2.f * s), 1.5f * s, c, 8);
        draw->AddCircleFilled(ImVec2(center.x + 2.5f * s, center.y - 3.f * s), 1.5f * s, c, 8);
        draw->AddCircleFilled(ImVec2(center.x + 3.f * s, center.y + 2.5f * s), 1.5f * s, c, 8);
        break;
    case 12: // copy
        draw->AddRect(ImVec2(center.x - 6.f * s, center.y - 6.f * s), ImVec2(center.x + 3.f * s, center.y + 3.f * s), c, 2.f * s, 0, 1.4f * s);
        draw->AddRect(ImVec2(center.x - 3.f * s, center.y - 3.f * s), ImVec2(center.x + 6.f * s, center.y + 6.f * s), c, 2.f * s, 0, 1.4f * s);
        break;
    case 13: // paste
        draw->AddRect(ImVec2(center.x - 6.f * s, center.y - 5.f * s), ImVec2(center.x + 6.f * s, center.y + 7.f * s), c, 2.f * s, 0, 1.4f * s);
        draw->AddRectFilled(ImVec2(center.x - 3.f * s, center.y - 8.f * s), ImVec2(center.x + 3.f * s, center.y - 4.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x - 3.f * s, center.y + 1.f * s), ImVec2(center.x + 3.f * s, center.y + 1.f * s), c, 1.2f * s);
        draw->AddLine(ImVec2(center.x - 3.f * s, center.y + 4.f * s), ImVec2(center.x + 1.f * s, center.y + 4.f * s), c, 1.2f * s);
        break;
    case 14: // save (floppy)
        draw->AddRect(ImVec2(center.x - 7.f * s, center.y - 7.f * s), ImVec2(center.x + 7.f * s, center.y + 7.f * s), c, 2.f * s, 0, 1.4f * s);
        draw->AddRect(ImVec2(center.x - 3.f * s, center.y - 7.f * s), ImVec2(center.x + 3.f * s, center.y - 3.f * s), c, 1.f * s, 0, 1.2f * s);
        draw->AddRect(ImVec2(center.x - 4.f * s, center.y + 1.f * s), ImVec2(center.x + 4.f * s, center.y + 7.f * s), c, 1.f * s, 0, 1.2f * s);
        break;
    case 15: // load (arrow up from tray)
        draw->AddLine(ImVec2(center.x, center.y + 5.f * s), ImVec2(center.x, center.y - 5.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x - 4.f * s, center.y - 1.f * s), ImVec2(center.x, center.y - 5.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x + 4.f * s, center.y - 1.f * s), ImVec2(center.x, center.y - 5.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x - 6.f * s, center.y + 7.f * s), ImVec2(center.x + 6.f * s, center.y + 7.f * s), c, 1.4f * s);
        break;
    case 16: // power (quit)
        draw->PathArcTo(center, 6.5f * s, 0.8f, 5.48f, 16);
        draw->PathStroke(c, 0, 1.5f * s);
        draw->AddLine(ImVec2(center.x, center.y - 8.f * s), ImVec2(center.x, center.y - 1.f * s), c, 1.6f * s);
        break;
    case 17: // refresh
        draw->PathArcTo(center, 6.5f * s, 0.4f, 5.2f, 16);
        draw->PathStroke(c, 0, 1.5f * s);
        draw->AddLine(ImVec2(center.x + 4.f * s, center.y - 6.f * s), ImVec2(center.x + 6.5f * s, center.y - 2.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x + 6.5f * s, center.y - 2.f * s), ImVec2(center.x + 2.5f * s, center.y - 1.f * s), c, 1.5f * s);
        break;
    case 18: // download (update)
        draw->AddLine(ImVec2(center.x, center.y - 6.f * s), ImVec2(center.x, center.y + 4.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x - 4.f * s, center.y), ImVec2(center.x, center.y + 4.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x + 4.f * s, center.y), ImVec2(center.x, center.y + 4.f * s), c, 1.5f * s);
        draw->AddLine(ImVec2(center.x - 6.f * s, center.y + 7.f * s), ImVec2(center.x + 6.f * s, center.y + 7.f * s), c, 1.4f * s);
        break;
    default: // info circle
        draw->AddCircle(center, 8.f * s, c, 20, 1.6f * s);
        draw->AddCircleFilled(ImVec2(center.x, center.y - 4.f * s), 1.2f * s, c, 8);
        draw->AddLine(ImVec2(center.x, center.y - 1.f * s), ImVec2(center.x, center.y + 5.f * s), c, 1.6f * s);
        break;
    }
}

// Small rotating arc for loading states. Reduced motion keeps a still arc.
inline void drawSpinner(ImDrawList* draw, ImVec2 center, float radius, float thickness,
    const ImVec4& color, float speed = 4.2f)
{
    const float t = theme::reduceMotion ? 0.f : static_cast<float>(ImGui::GetTime()) * speed;
    draw->AddCircle(center, radius, ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, 0.18f)), 20, thickness);
    draw->PathArcTo(center, radius, t, t + 4.4f, 16);
    draw->PathStroke(ImGui::GetColorU32(color), 0, thickness);
}

// ---- card -------------------------------------------------------------------

// Rounded card background drawn behind its content with the draw list channel
// splitter, so any stack of widgets can be wrapped without knowing its height.
class Card {
public:
    Card(const char* id, const char* title = nullptr, const char* subtitle = nullptr, int icon = -1)
    {
        (void)id;
        draw_ = ImGui::GetWindowDrawList();
        splitter_.Split(draw_, 2);
        splitter_.SetCurrentChannel(draw_, 1);
        start_ = ImGui::GetCursorScreenPos();
        width_ = ImGui::GetContentRegionAvail().x;
        y_ = start_.y;
        padX_ = theme::compact ? 14.f : 20.f;
        if (title) {
            float tx = start_.x + padX_;
            if (icon >= 0) {
                const float tileS = 32.f;
                const ImVec2 tile(tx, start_.y + 14.f);
                draw_->AddCircleFilled(ImVec2(tile.x + tileS * 0.5f, tile.y + tileS * 0.5f), 24.f,
                    theme::col(theme::accent(), 0.06f), 24);
                draw_->AddRectFilled(tile, ImVec2(tile.x + tileS, tile.y + tileS),
                    theme::col(theme::accentDim()), 9.f);
                draw_->AddRect(tile, ImVec2(tile.x + tileS, tile.y + tileS),
                    theme::col(theme::accentLine(), 0.55f), 9.f, 0, 1.f);
                drawIcon(draw_, ImVec2(tile.x + tileS * 0.5f, tile.y + tileS * 0.5f), icon,
                    theme::accentBright(), 0.9f);
                tx += tileS + 12.f;
            }
            const float titleH = 24.f;
            text(draw_, theme::cardTitleFont, 18.f, ImVec2(tx, start_.y + 13.f), theme::textColor, title);
            float used = 14.f + titleH + 2.f;
            if (subtitle) {
                text(draw_, theme::smallFont, 14.f, ImVec2(tx, start_.y + 13.f + titleH), theme::mutedText, subtitle);
                used += 19.f;
            } else {
                used += 6.f;
            }
            const float dividerY = start_.y + used + 8.f;
            draw_->AddRectFilledMultiColor(ImVec2(start_.x + padX_, dividerY),
                ImVec2(start_.x + width_ - padX_, dividerY + 1.f),
                theme::col(theme::accent(), 0.35f), theme::col(theme::strokeColor, 0.8f),
                theme::col(theme::strokeColor, 0.8f), theme::col(theme::accent(), 0.35f));
            y_ = dividerY + 10.f;
            // 1.22: flow layout - move the ImGui cursor below the header so stacked
            // cards inside the menu window do not overlap each other.
            ImGui::SetCursorScreenPos(ImVec2(start_.x + padX_, y_));
        } else {
            y_ = start_.y + 10.f;
        }
        ImGui::SetCursorScreenPos(ImVec2(start_.x + padX_, y_));
        innerWidth_ = width_ - padX_ * 2.f;
    }

    ~Card()
    {
        const float contentBottom = ImGui::GetCursorScreenPos().y;
        if (contentBottom > y_) y_ = contentBottom;
        const ImVec2 min(start_.x, start_.y);
        const ImVec2 max(start_.x + width_, y_ + 10.f);
        splitter_.SetCurrentChannel(draw_, 0);
        draw_->AddRectFilled(min, max, theme::col(theme::cardBackground), 14.f);
        // Soft top strip: a slightly lighter band gives the card depth without
        // a drop shadow (the overlay is transparent, shadows would smear).
        draw_->AddRectFilled(min, ImVec2(max.x, min.y + 34.f),
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.022f)), 14.f, ImDrawFlags_RoundCornersTop);
        draw_->AddRectFilled(ImVec2(min.x + 14.f, min.y + 1.f), ImVec2(max.x - 14.f, min.y + 2.f),
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.07f)), 1.f);
        draw_->AddRect(min, max, theme::col(theme::strokeColor), 14.f, 0, 1.f);
        // Thin accent bar at the left edge of every card.
        draw_->AddRectFilled(ImVec2(min.x + 1.f, min.y + 16.f), ImVec2(min.x + 3.f, max.y - 16.f),
            theme::col(theme::accent(), 0.55f), 1.f);
        splitter_.Merge(draw_);
        // 1.22: let the ImGui layout advance past the card (item max position
        // drives the next widget's auto-layout position; SetCursorScreenPos alone
        // is not enough because IsSetPos skips CursorMaxPos).
        const float nextY = max.y + 12.f;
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
    float padX_ = 20.f;
    float y_ = 0.f;
};

// Convenience so rows inside a Card use the card's inner width.
inline float rowWidth()
{
    return ImGui::GetContentRegionAvail().x;
}

// 1.72: small uppercase group label with an accent dot and a hairline. Breaks
// long cards into readable groups without adding heavy dividers.
inline void sectionLabel(const char* label)
{
    if (!label || !label[0]) return;
    if (filterActive() && !matchesFilter(label)) return;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = rowWidth();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float y = pos.y + 9.f;
    draw->AddCircleFilled(ImVec2(pos.x + 12.f, y), 2.2f, theme::col(theme::accent(), 0.9f), 10);
    text(draw, theme::labelFont, 12.f, ImVec2(pos.x + 20.f, pos.y + 1.f), theme::mutedText, label);
    const float tw = textSize(theme::labelFont, 12.f, label).x;
    const float lineX = pos.x + 20.f + tw + 10.f;
    if (lineX < pos.x + width - 10.f)
        draw->AddLine(ImVec2(lineX, y), ImVec2(pos.x + width - 10.f, y), theme::col(theme::strokeColor, 0.7f));
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(std::max(1.f, width), 24.f));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 24.f));
}

// 1.72: rounded status banner for loading, success, warning and error states.
// Returns the height consumed. Detail text wraps inside the banner.
inline float statusBanner(const char* title, const char* detail, const ImVec4& tone, int icon,
    bool spinner, float width)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float textW = std::max(40.f, width - 50.f - 14.f);
    ImVec2 detailSize(0.f, 0.f);
    if (detail && detail[0] && theme::smallFont)
        detailSize = theme::smallFont->CalcTextSizeA(14.f, 100000.f, textW, detail);
    const float titleH = 22.f;
    const float detailH = detailSize.y;
    const float h = 14.f + titleH + (detailH > 0.f ? 2.f + detailH : 0.f) + 14.f;
    const ImVec2 max(pos.x + width, pos.y + h);
    draw->AddRectFilled(pos, max, theme::col(ImVec4(tone.x, tone.y, tone.z, 0.10f)), 12.f);
    draw->AddRect(pos, max, theme::col(ImVec4(tone.x, tone.y, tone.z, 0.32f)), 12.f, 0, 1.f);
    const ImVec2 c(pos.x + 26.f, pos.y + 26.f);
    draw->AddCircleFilled(c, 14.f, theme::col(ImVec4(tone.x, tone.y, tone.z, 0.16f)), 24);
    if (spinner) drawSpinner(draw, c, 6.f, 1.8f, tone);
    else drawIcon(draw, c, icon, tone, 0.78f);
    const float tx = pos.x + 50.f;
    text(draw, theme::regularFont, 17.f, ImVec2(tx, pos.y + 12.f), theme::textColor, title);
    if (detail && detail[0])
        draw->AddText(theme::smallFont, 14.f, ImVec2(tx, pos.y + 12.f + titleH + 2.f),
            theme::col(theme::mutedText), detail, nullptr, textW);
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(std::max(1.f, width), h));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h + 8.f));
    return h;
}

// ---- controls ---------------------------------------------------------------

inline bool toggleRow(const char* key, const char* label, bool* value, const char* desc = nullptr)
{
    if (!matchesFilter(label, desc)) return false;
    ImGui::PushID(key);
    const ImGuiID rowId = ImGui::GetID("row");
    const ImGuiID switchId = ImGui::GetID("switch");
    const ImGuiID hoverId = ImGui::GetID("toghover");
    const float width = rowWidth();
    const float height = desc ? 44.f : 32.f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##hit", ImVec2(std::max(1.f, width), height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    const float hover = animate(rowId, hovered ? 1.f : 0.f, 18.f);
    const float hoverGlow = animate(hoverId, hovered ? 1.f : 0.f, 18.f);
    if (hover > 0.01f) {
        draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), theme::col(theme::rowHover, hover), 9.f);
        draw->AddRectFilled(ImVec2(pos.x, pos.y + 9.f), ImVec2(pos.x + 2.f, pos.y + height - 9.f),
            theme::col(theme::accent(), 0.8f * hover), 1.f);
    }

    const float labelY = pos.y + (desc ? 5.f : (height - 17.f * 1.35f) * 0.5f - 1.f);
    text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, labelY), theme::textColor, label);
    if (desc)
        text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + 25.f), theme::mutedText, desc);

    const float trackW = 42.f, trackH = 24.f;
    const float tx = pos.x + width - trackW - 8.f;
    const float ty = pos.y + (height - trackH) * 0.5f;
    const float anim = animate(switchId, *value ? 1.f : 0.f, 16.f);
    if (anim > 0.02f)
        draw->AddRectFilled(ImVec2(tx - 2.f, ty - 2.f), ImVec2(tx + trackW + 2.f, ty + trackH + 2.f),
            theme::col(theme::accent(), 0.14f * anim), 14.f);
    const ImVec4 trackColor = lerpColor(theme::controlBackground, theme::accent(), anim);
    draw->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH), theme::col(trackColor, 0.95f), 12.f);
    draw->AddRectFilled(ImVec2(tx + 3.f, ty + 1.f), ImVec2(tx + trackW - 3.f, ty + 2.f),
        IM_COL32(0, 0, 0, 38), 1.f);
    draw->AddRect(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH),
        theme::col(lerpColor(theme::strokeColor, theme::accentBright(), std::max(anim * 0.55f, hoverGlow * 0.35f))),
        12.f, 0, 1.f);
    const float knobX = tx + 12.f + anim * (trackW - 24.f);
    const float knobY = ty + trackH * 0.5f;
    draw->AddCircleFilled(ImVec2(knobX, knobY + 0.8f), 8.2f, IM_COL32(0, 0, 0, 70), 20);
    draw->AddCircleFilled(ImVec2(knobX, knobY), 8.2f,
        theme::col(lerpColor(theme::mutedText, ImVec4(1.f, 1.f, 1.f, 1.f), anim)), 20);
    if (anim > 0.05f)
        draw->AddCircleFilled(ImVec2(knobX - 2.2f, knobY - 2.4f), 2.2f,
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.30f * anim)), 10);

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

    // Slider hit area (created first so the value pill can react to hover).
    const ImVec2 trackMin(pos.x + 10.f, pos.y + headerH + 4.f + (sliderH - 6.f) * 0.5f);
    const ImVec2 trackMax(pos.x + width - 10.f, trackMin.y + 6.f);
    ImGui::SetCursorScreenPos(ImVec2(trackMin.x, pos.y + headerH + 4.f));
    ImGui::InvisibleButton("##slider", ImVec2(std::max(1.f, trackMax.x - trackMin.x), sliderH));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const float hoverAnim = animate(ImGui::GetID("slidehover"), (hovered || held) ? 1.f : 0.f, 18.f);

    // Value pill on the right.
    const float pillW = valueSize.x + 18.f;
    const float pillX = pos.x + width - pillW - 6.f;
    draw->AddRectFilled(ImVec2(pillX, pos.y + 1.f), ImVec2(pillX + pillW, pos.y + 25.f),
        theme::col(theme::accentDim(), 0.9f), 7.f);
    draw->AddRect(ImVec2(pillX, pos.y + 1.f), ImVec2(pillX + pillW, pos.y + 25.f),
        theme::col(theme::accentLine(), 0.35f + 0.35f * hoverAnim), 7.f, 0, 1.f);
    text(draw, theme::smallFont, 14.f, ImVec2(pillX + 9.f, pos.y + 3.f), theme::accentBright(), buffer);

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
    draw->AddRect(trackMin, trackMax, theme::col(theme::strokeColor, 0.55f), 3.f, 0, 1.f);
    for (int i = 1; i < 4; ++i) {
        const float gx = trackMin.x + (trackMax.x - trackMin.x) * (static_cast<float>(i) / 4.f);
        draw->AddLine(ImVec2(gx, trackMin.y + 1.f), ImVec2(gx, trackMax.y - 1.f),
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.10f)), 1.f);
    }
    const float handleX = trackMin.x + t * (trackMax.x - trackMin.x);
    if (handleX > trackMin.x + 1.f) {
        draw->AddRectFilled(trackMin, ImVec2(handleX, trackMax.y), theme::col(theme::accent()), 3.f);
        draw->AddRectFilled(ImVec2(trackMin.x + 1.f, trackMin.y + 1.f), ImVec2(handleX - 1.f, trackMin.y + 2.f),
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.18f)), 1.f);
    }
    const float cy = trackMin.y + 3.f;
    draw->AddCircleFilled(ImVec2(handleX, cy + 0.8f), 6.8f + 1.2f * hoverAnim, IM_COL32(0, 0, 0, 70), 20);
    draw->AddCircleFilled(ImVec2(handleX, cy), 6.6f + 1.2f * hoverAnim,
        theme::col(theme::accentBright()), 20);
    draw->AddCircle(ImVec2(handleX, cy), 8.8f + 1.8f * hoverAnim,
        theme::col(theme::accent(), 0.28f * hoverAnim), 20, 1.4f);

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
    const float height = desc ? 46.f : 36.f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float btnW = 176.f;
    const float bx = pos.x + width - btnW - 4.f;
    const float by = pos.y + (desc ? 5.f : 2.f);
    const float bh = 32.f;

    text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, pos.y + (desc ? 6.f : 5.f)), theme::textColor, label);
    if (desc)
        text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + 26.f), theme::mutedText, desc);

    ImGui::SetCursorScreenPos(ImVec2(bx, by));
    ImGui::InvisibleButton("##combo", ImVec2(btnW, bh));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    const float hover = animate(ImGui::GetID("comboanim"), hovered ? 1.f : 0.f, 18.f);
    draw->AddRectFilled(ImVec2(bx, by), ImVec2(bx + btnW, by + bh),
        theme::col(lerpColor(theme::controlBackground, theme::controlHover, hover)), 10.f);
    draw->AddRectFilled(ImVec2(bx + 8.f, by + 1.f), ImVec2(bx + btnW - 8.f, by + 2.f),
        theme::col(ImVec4(1.f, 1.f, 1.f, 0.05f + 0.04f * hover)), 1.f);
    draw->AddRect(ImVec2(bx, by), ImVec2(bx + btnW, by + bh),
        theme::col(lerpColor(theme::strokeColor, theme::accentLine(), hover)), 10.f, 0, 1.f);
    const int sel = (current && *current >= 0 && *current < count) ? *current : 0;
    text(draw, theme::smallFont, 14.f, ImVec2(bx + 13.f, by + 7.f), theme::textColor,
        count > 0 ? items[sel] : "");
    // Chevron inside a small round button.
    const ImVec2 cc(bx + btnW - 18.f, by + bh * 0.5f);
    draw->AddCircleFilled(cc, 9.f, theme::col(lerpColor(theme::controlBackground, theme::accentDim(), hover), 0.9f), 18);
    const ImU32 chev = theme::col(lerpColor(theme::mutedText, theme::textColor, hover));
    draw->AddLine(ImVec2(cc.x - 3.2f, cc.y - 1.4f), ImVec2(cc.x, cc.y + 1.8f), chev, 1.6f);
    draw->AddLine(ImVec2(cc.x, cc.y + 1.8f), ImVec2(cc.x + 3.2f, cc.y - 1.4f), chev, 1.6f);

    bool changed = false;
    if (clicked) ImGui::OpenPopup("##popup");
    ImGui::SetNextWindowSize(ImVec2(btnW, 0.f));
    if (ImGui::BeginPopup("##popup")) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.f, 6.f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 2.f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.075f, 0.080f, 0.100f, 0.99f));
        ImGui::PushStyleColor(ImGuiCol_Border, theme::strokeColor);
        ImGui::PushStyleColor(ImGuiCol_Header, theme::accentDim());
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::rowHover);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, theme::accentDim());
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            const bool selected = sel == i;
            if (ImGui::Selectable("##item", selected, 0, ImVec2(btnW - 12.f, 30.f))) {
                if (current) *current = i;
                changed = true;
            }
            ImDrawList* pdraw = ImGui::GetWindowDrawList();
            const ImVec2 rmin = ImGui::GetItemRectMin();
            const ImVec2 rmax = ImGui::GetItemRectMax();
            const float midY = (rmin.y + rmax.y) * 0.5f;
            if (selected) {
                pdraw->AddCircleFilled(ImVec2(rmin.x + 11.f, midY), 2.6f, theme::col(theme::accentBright()), 10);
                drawIcon(pdraw, ImVec2(rmax.x - 14.f, midY), 6, theme::accentBright(), 0.62f);
            }
            text(pdraw, theme::smallFont, 14.f,
                ImVec2(rmin.x + 21.f, midY - 14.f * 1.35f * 0.5f - 1.f),
                selected ? theme::textColor : theme::mutedText, items[i]);
            ImGui::PopID();
        }
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(3);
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
    const float dotGap = (active || capturing) ? 12.f : 0.f;
    if (active || capturing) {
        const float dotX = pos.x + (width - ts.x - dotGap) * 0.5f + 3.f;
        draw->AddCircleFilled(ImVec2(dotX, pos.y + height * 0.5f), 2.6f,
            theme::col(capturing ? theme::accentBright() : theme::accent()), 10);
    }
    text(draw, theme::smallFont, 14.f,
        ImVec2(pos.x + (width - ts.x + dotGap) * 0.5f, pos.y + (height - ts.y) * 0.5f),
        capturing ? theme::accentBright() : (active ? theme::textColor : theme::textColor), label);
    ImGui::PopID();
    return clicked;
}

// 1.72: preset choice card for the setup wizard. Title, wrapped one-line
// description, hover lift and an accent check when active.
inline bool presetCard(const char* key, const char* title, const char* desc, bool active,
    float width, float height = 64.f)
{
    ImGui::PushID(key);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##presetcard", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float hover = animate(ImGui::GetID("hov"), hovered ? 1.f : 0.f, 18.f);
    const ImVec2 max(pos.x + width, pos.y + height);
    const ImVec4 bg = active ? theme::accentDim() : lerpColor(theme::controlBackground, theme::controlHover, hover);
    draw->AddRectFilled(pos, max, theme::col(bg), 12.f);
    draw->AddRectFilled(ImVec2(pos.x + 10.f, pos.y + 1.f), ImVec2(max.x - 10.f, pos.y + 2.f),
        theme::col(ImVec4(1.f, 1.f, 1.f, active ? 0.10f : 0.04f + 0.04f * hover)), 1.f);
    draw->AddRect(pos, max,
        theme::col(active ? theme::accentLine() : lerpColor(theme::strokeColor, theme::accentLine(), hover * 0.7f)),
        12.f, 0, active ? 1.4f : 1.f);
    text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 14.f, pos.y + 9.f), theme::textColor, title);
    if (desc && desc[0])
        draw->AddText(theme::tinyFont, 12.f, ImVec2(pos.x + 14.f, pos.y + 33.f),
            theme::col(theme::mutedText), desc, nullptr, std::max(40.f, width - 28.f));
    if (active) {
        const ImVec2 c(max.x - 18.f, pos.y + 18.f);
        draw->AddCircleFilled(c, 9.f, theme::col(theme::accent()), 18);
        drawIcon(draw, c, 6, theme::onAccent, 0.62f);
    }
    ImGui::PopID();
    return clicked;
}

inline bool actionButton(const char* label, bool primary = false, float width = 0.f, float height = 32.f,
    int icon = -1, bool danger = false, bool loading = false)
{
    const ImVec2 labelSize = textSize(theme::regularFont, 17.f, label);
    const float extra = (icon >= 0 || loading) ? 22.f : 0.f;
    if (width <= 0.f) width = labelSize.x + 30.f + extra;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemClicked() && !loading;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float hover = animate(ImGui::GetID(label), hovered ? 1.f : 0.f, 18.f);
    const ImVec4 base = danger ? ImVec4(theme::danger.x, theme::danger.y, theme::danger.z, 0.14f)
        : (primary ? theme::accent() : theme::controlBackground);
    const ImVec4 hot = danger ? ImVec4(theme::danger.x, theme::danger.y, theme::danger.z, 0.24f)
        : (primary ? theme::accentBright() : theme::controlHover);
    ImVec4 fill = lerpColor(base, hot, hover);
    if (held) fill = lerpColor(fill, ImVec4(0.f, 0.f, 0.f, 1.f), 0.12f);
    const float press = held ? 1.f : 0.f;
    const ImVec2 p0(pos.x, pos.y + press), p1(pos.x + width, pos.y + height + press);
    if (primary && hover > 0.01f)
        draw->AddRectFilled(ImVec2(p0.x - 2.f, p0.y - 2.f), ImVec2(p1.x + 2.f, p1.y + 2.f),
            theme::col(theme::accent(), 0.10f * hover), 12.f);
    draw->AddRectFilled(p0, p1, theme::col(fill), 10.f);
    draw->AddRectFilled(ImVec2(p0.x + 8.f, p0.y + 1.f), ImVec2(p1.x - 8.f, p0.y + 2.f),
        theme::col(ImVec4(1.f, 1.f, 1.f, primary ? 0.18f : 0.05f)), 1.f);
    const ImVec4 border = danger ? ImVec4(theme::danger.x, theme::danger.y, theme::danger.z, 0.45f + 0.25f * hover)
        : (primary ? theme::accentLine() : lerpColor(theme::strokeColor, theme::accentLine(), hover * 0.7f));
    draw->AddRect(p0, p1, theme::col(border), 10.f, 0, 1.f);
    const ImVec4 textCol = primary ? theme::onAccent : (danger ? theme::danger : theme::textColor);
    const float contentW = labelSize.x + extra;
    const float startX = p0.x + (width - contentW) * 0.5f;
    const float cy = p0.y + height * 0.5f;
    if (loading) drawSpinner(draw, ImVec2(startX + 7.f, cy), 5.5f, 1.8f, textCol);
    else if (icon >= 0) drawIcon(draw, ImVec2(startX + 7.f, cy), icon, textCol, 0.72f);
    text(draw, theme::regularFont, 17.f, ImVec2(startX + extra, cy - labelSize.y * 0.5f - 1.f), textCol, label);
    return clicked;
}

inline bool searchBox(const char* key, char* buffer, size_t size, float width)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(30.f, 7.f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::controlBackground);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::controlHover);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme::controlBackground);
    ImGui::PushStyleColor(ImGuiCol_Border, theme::strokeColor);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::textColor);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, theme::mutedText);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
    ImGui::SetNextItemWidth(width);
    const bool changed = ImGui::InputTextWithHint(key, "Search settings", buffer, size);
    const bool focused = ImGui::IsItemActive();
    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rmax = ImGui::GetItemRectMax();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(6);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (focused) {
        draw->AddRect(ImVec2(rmin.x - 2.f, rmin.y - 2.f), ImVec2(rmax.x + 2.f, rmax.y + 2.f),
            theme::col(theme::accent(), 0.18f), 11.f, 0, 3.f);
        draw->AddRect(rmin, rmax, theme::col(theme::accentLine(), 0.9f), 8.f, 0, 1.f);
    }
    drawIcon(draw, ImVec2(rmin.x + 15.f, (rmin.y + rmax.y) * 0.5f), 5,
        focused ? theme::accentBright() : theme::mutedText, 0.72f);
    bool cleared = false;
    if (buffer && buffer[0]) {
        const ImVec2 c(rmax.x - 15.f, (rmin.y + rmax.y) * 0.5f);
        const bool hov = ImGui::IsMouseHoveringRect(ImVec2(c.x - 9.f, c.y - 9.f), ImVec2(c.x + 9.f, c.y + 9.f));
        if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            buffer[0] = '\0';
            cleared = true;
        }
        draw->AddCircleFilled(c, 8.f, theme::col(hov ? theme::controlHover : theme::controlBackground, 0.9f), 16);
        drawIcon(draw, c, 10, hov ? theme::textColor : theme::mutedText, 0.62f);
    } else if (!focused) {
        const float kw = textSize(theme::tinyFont, 12.f, "Ctrl F").x + 14.f;
        keycap(draw, ImVec2(rmax.x - kw - 8.f, (rmin.y + rmax.y) * 0.5f - 9.f), "Ctrl F", 18.f, 0.8f);
    }
    return changed || cleared;
}

// Two-segment switch (Simple / Advanced) with a sliding thumb. Returns the
// index clicked this frame, or -1.
inline int segmented(const char* key, const char* left, const char* right, int current,
    float width = 156.f, float height = 28.f)
{
    ImGui::PushID(key);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height),
        theme::col(theme::controlBackground), height * 0.5f);
    draw->AddRectFilled(ImVec2(pos.x + 8.f, pos.y + 1.f), ImVec2(pos.x + width - 8.f, pos.y + 2.f),
        IM_COL32(0, 0, 0, 40), 1.f);
    draw->AddRect(pos, ImVec2(pos.x + width, pos.y + height),
        theme::col(theme::strokeColor), height * 0.5f, 0, 1.f);
    const float half = width * 0.5f;
    const float thumbX = animate(ImGui::GetID("thumb"), current == 0 ? 0.f : 1.f, 16.f);
    const ImVec2 tmin(pos.x + 3.f + thumbX * (half - 3.f), pos.y + 3.f);
    const ImVec2 tmax(tmin.x + half - 3.f, pos.y + height - 3.f);
    draw->AddRectFilled(tmin, tmax, theme::col(theme::accentDim(), 1.f), (height - 6.f) * 0.5f);
    draw->AddRectFilled(ImVec2(tmin.x + 8.f, tmin.y + 1.f), ImVec2(tmax.x - 8.f, tmin.y + 2.f),
        theme::col(ImVec4(1.f, 1.f, 1.f, 0.10f)), 1.f);
    draw->AddRect(tmin, tmax, theme::col(theme::accentLine(), 0.8f), (height - 6.f) * 0.5f, 0, 1.f);
    int clicked = -1;
    for (int i = 0; i < 2; ++i) {
        const char* label = i == 0 ? left : right;
        const ImVec2 ipos(pos.x + i * half, pos.y);
        ImGui::SetCursorScreenPos(ipos);
        ImGui::PushID(i);
        ImGui::InvisibleButton("##seg", ImVec2(half, height));
        const bool hov = ImGui::IsItemHovered();
        const float hovA = animate(ImGui::GetID("seghov"), hov ? 1.f : 0.f, 18.f);
        if (ImGui::IsItemClicked()) clicked = i;
        ImGui::PopID();
        const bool active = current == i;
        if (!active && hovA > 0.01f)
            draw->AddRectFilled(ImVec2(ipos.x + 4.f, ipos.y + 4.f), ImVec2(ipos.x + half - 4.f, ipos.y + height - 4.f),
                theme::col(theme::rowHover, hovA * 0.7f), (height - 8.f) * 0.5f);
        const ImVec2 ts = textSize(theme::smallFont, 14.f, label);
        const ImVec4 col = active ? theme::textColor
            : lerpColor(theme::mutedText, theme::textColor, hovA * 0.7f);
        text(draw, theme::smallFont, 14.f,
            ImVec2(ipos.x + (half - ts.x) * 0.5f, ipos.y + (height - ts.y) * 0.5f), col, label);
    }
    ImGui::PopID();
    return clicked;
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
