#pragma once

#include "fonts_poppins.h"

#include <imgui.h>

// Ported from the LianFlow ImGui kit: purple accent, deep neutral surfaces,
// 20 px window rounding and 2 px frames, plus Poppins 17/21 embedded as raw
// TTF bytes in fonts_poppins.cpp. The kit's own custom widgets and example
// folder are not used.
namespace theme {

inline ImVec4 rgba(int r, int g, int b, float a)
{
    return ImVec4(static_cast<float>(r) / 255.f, static_cast<float>(g) / 255.f,
        static_cast<float>(b) / 255.f, a);
}

// Kit palette.
inline const ImVec4 mainColor = rgba(173, 143, 233, 1.f);
inline const ImVec4 secondColor = rgba(100, 92, 122, 1.f);
inline const ImVec4 backgroundColor = rgba(20, 20, 20, 0.5f);
inline const ImVec4 windowBackground = rgba(22, 22, 22, 0.71f);
inline const ImVec4 childBackground = rgba(60, 60, 60, 0.25f);
inline const ImVec4 pageBackground = rgba(16, 17, 18, 1.f);
inline const ImVec4 textColor = rgba(222, 222, 226, 1.f);
inline const ImVec4 mutedText = rgba(150, 162, 205, 0.65f);

inline ImFont* mediumFont = nullptr;

inline void applyStyle()
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.FramePadding = ImVec2(18, 10);
    s.ItemSpacing = ImVec2(4, 10);
    s.FrameRounding = 2.f;
    s.WindowRounding = 20.f;
    s.WindowBorderSize = 0.f;
    s.PopupBorderSize = 0.f;
    s.WindowPadding = ImVec2(20, 20);
    s.ChildBorderSize = 1.f;
    s.PopupRounding = 5.f;
    s.GrabRounding = 2.f;
    s.TabRounding = 2.f;
    s.ScrollbarRounding = 2.f;
    s.ScrollbarSize = 1.f;
    s.SeparatorTextPadding = ImVec2(10, 10);
    s.SeparatorTextBorderSize = 1.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = textColor;
    c[ImGuiCol_TextDisabled] = mutedText;
    c[ImGuiCol_WindowBg] = windowBackground;
    c[ImGuiCol_ChildBg] = childBackground;
    c[ImGuiCol_PopupBg] = rgba(16, 17, 18, 0.96f);
    c[ImGuiCol_Border] = rgba(0, 0, 0, 0);
    c[ImGuiCol_BorderShadow] = rgba(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = childBackground;
    c[ImGuiCol_FrameBgHovered] = rgba(173, 143, 233, 0.25f);
    c[ImGuiCol_FrameBgActive] = rgba(173, 143, 233, 0.35f);
    c[ImGuiCol_TitleBg] = pageBackground;
    c[ImGuiCol_TitleBgActive] = pageBackground;
    c[ImGuiCol_TitleBgCollapsed] = pageBackground;
    c[ImGuiCol_MenuBarBg] = backgroundColor;
    c[ImGuiCol_ScrollbarBg] = rgba(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = secondColor;
    c[ImGuiCol_ScrollbarGrabHovered] = mainColor;
    c[ImGuiCol_ScrollbarGrabActive] = mainColor;
    c[ImGuiCol_CheckMark] = mainColor;
    c[ImGuiCol_SliderGrab] = mainColor;
    c[ImGuiCol_SliderGrabActive] = rgba(200, 175, 250, 1.f);
    c[ImGuiCol_Button] = childBackground;
    c[ImGuiCol_ButtonHovered] = rgba(173, 143, 233, 0.35f);
    c[ImGuiCol_ButtonActive] = rgba(173, 143, 233, 0.5f);
    c[ImGuiCol_Header] = rgba(173, 143, 233, 0.25f);
    c[ImGuiCol_HeaderHovered] = rgba(173, 143, 233, 0.35f);
    c[ImGuiCol_HeaderActive] = rgba(173, 143, 233, 0.45f);
    c[ImGuiCol_Separator] = rgba(255, 255, 255, 0.2f);
    c[ImGuiCol_SeparatorHovered] = mainColor;
    c[ImGuiCol_SeparatorActive] = mainColor;
    c[ImGuiCol_ResizeGrip] = rgba(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered] = mainColor;
    c[ImGuiCol_ResizeGripActive] = mainColor;
    c[ImGuiCol_Tab] = childBackground;
    c[ImGuiCol_TabHovered] = rgba(173, 143, 233, 0.35f);
    c[ImGuiCol_TabActive] = rgba(173, 143, 233, 0.25f);
    c[ImGuiCol_TabUnfocused] = childBackground;
    c[ImGuiCol_TabUnfocusedActive] = rgba(173, 143, 233, 0.15f);
    c[ImGuiCol_PlotLines] = mainColor;
    c[ImGuiCol_PlotHistogram] = mainColor;
    c[ImGuiCol_TextSelectedBg] = rgba(173, 143, 233, 0.35f);
    c[ImGuiCol_NavHighlight] = mainColor;
    c[ImGuiCol_ModalWindowDimBg] = rgba(0, 0, 0, 0.45f);
}

// Poppins 17 becomes the default font; Poppins 21 is kept for the HUD line and
// any heading that wants weight. Both live in fonts_poppins.cpp and outlive the
// atlas, which only borrows them.
inline void loadFonts()
{
    ImGuiIO& io = ImGui::GetIO();

    ImFontConfig cfg{};
    cfg.FontDataOwnedByAtlas = false;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    // ImGui's "compressed" path is stb's own format, not zlib, so the TTF bytes
    // go in raw and the atlas borrows them.
    ImFont* regular = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsRegular),
        static_cast<int>(kPoppinsRegularSize), 17.f, &cfg, io.Fonts->GetGlyphRangesDefault());
    mediumFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsMedium),
        static_cast<int>(kPoppinsMediumSize), 21.f, &cfg, io.Fonts->GetGlyphRangesDefault());

    if (regular) io.FontDefault = regular;
}

} // namespace theme
