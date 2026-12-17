#pragma once

#include "theme.hpp"

#include <imgui.h>

#include <map>
#include <vector>

// Animated tab row ported from the LianFlow kit's custom::Tab: the label slides
// right, a dot grows beside it and the colour lerps towards the accent. The kit
// version wrote into its own globals (wanted_idx/page_is_changing); this one takes
// the page index and adds a sliding underline. Public ImGui API only, so no
// imgui_internal.h and no custom_widgets.cpp.
namespace widgets {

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

inline std::map<ImGuiID, TabAnim>& anims()
{
    static std::map<ImGuiID, TabAnim> state;
    return state;
}

inline ImVec4 lerpColor(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

// Frame-rate independent approach: 1.0 means "snap this frame".
inline float frameStep(float speed)
{
    const float dt = ImGui::GetIO().DeltaTime;
    const float step = dt > 0.f ? dt * speed : 1.f;
    return step > 1.f ? 1.f : step;
}

inline bool tab(const char* bar, const char* label, int* current, int index)
{
    const ImGuiID barId = ImGui::GetID(bar);
    const ImGuiID tabId = ImGui::GetID(label);

    const ImVec2 text = ImGui::CalcTextSize(label);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size(text.x + 26.f, text.y + 12.f);

    ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool pressed = ImGui::IsItemClicked();
    if (pressed) *current = index;

    TabAnim& anim = anims()[tabId];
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
    draw->AddText(ImVec2(pos.x + 13.f + 7.f * anim.select, pos.y + (size.y - text.y) * 0.5f),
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

// Draw after the last tab of the row: a faint track with the accent underline
// sliding under the selected one.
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
