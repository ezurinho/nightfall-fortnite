#pragma once

#include "espmodel.hpp"
#include "fonts_poppins.h"

#include <imgui.h>

// Based on the LianFlow ImGui kit palette (purple accent, deep neutral
// surfaces) and refined for nightfall 1.7: cooler surfaces, a readable
// typography scale (Poppins 14/17/21 embedded as raw TTF bytes in
// fonts_poppins.cpp), 12 px cards, a 6 px scrollbar and a single accent colour
// shared by every control. No imgui_internal.h, public ImGui API only.
namespace theme {

inline ImVec4 rgba(int r, int g, int b, float a)
{
    return ImVec4(static_cast<float>(r) / 255.f, static_cast<float>(g) / 255.f,
        static_cast<float>(b) / 255.f, a);
}

// Kit palette (kept for compatibility with the 1.6 names).
inline const ImVec4 secondColor = rgba(100, 92, 122, 1.f);
inline const ImVec4 childBackground = rgba(255, 255, 255, 0.035f);
inline const ImVec4 pageBackground = rgba(11, 12, 14, 1.f);

// 1.7 semantic palette.
// 1.18: theme registry (Aurora default, Midnight, Neon, Glass) sourced from the
// free Patitotective/ImThemes feed structure. paletteIndex: 0 Aurora, 1 Midnight,
// 2 Neon, 3 Glass. applyTheme() swaps the active accent/text/base colors; accent()
// and friends below read the active accent so RGB cycle still layers on top.
inline int activeTheme = 0;
inline ImVec4 accentBase = rgba(173, 143, 233, 1.f);
inline ImVec4 accentBrightBase = rgba(202, 181, 250, 1.f);
inline ImVec4 mainColor = rgba(173, 143, 233, 1.f);
inline ImVec4 textColor = rgba(236, 237, 243, 1.f);
inline ImVec4 backgroundColor = rgba(20, 20, 20, 0.5f);
inline ImVec4 windowBackground = rgba(15, 16, 19, 0.96f);
inline ImVec4 sidebarBackground = rgba(19, 20, 24, 0.98f);
inline ImVec4 headerBackground = rgba(20, 21, 26, 0.90f);
inline ImVec4 cardBackground = rgba(255, 255, 255, 0.035f);
inline ImVec4 cardHover = rgba(255, 255, 255, 0.06f);
inline ImVec4 rowHover = rgba(255, 255, 255, 0.045f);
inline ImVec4 strokeColor = rgba(255, 255, 255, 0.075f);
inline ImVec4 controlBackground = rgba(255, 255, 255, 0.06f);
inline ImVec4 mutedText = rgba(150, 154, 172, 1.f);

inline void syncAccentStyle();

inline void applyTheme(int id)
{
    activeTheme = id;
    if (id == 1) { // Midnight: deep blue, cool accent
        accentBase = rgba(74, 107, 222, 1.f);
        accentBrightBase = rgba(140, 171, 250, 1.f);
        mainColor = accentBase;
        textColor = rgba(224, 230, 245, 1.f);
        windowBackground = rgba(9, 11, 20, 0.97f);
        sidebarBackground = rgba(12, 15, 26, 0.98f);
        headerBackground = rgba(13, 16, 28, 0.92f);
    } else if (id == 2) { // Neon: magenta/pink neon
        accentBase = rgba(255, 69, 184, 1.f);
        accentBrightBase = rgba(255, 140, 217, 1.f);
        mainColor = accentBase;
        textColor = rgba(245, 235, 250, 1.f);
        windowBackground = rgba(11, 6, 16, 0.97f);
        sidebarBackground = rgba(14, 8, 22, 0.98f);
        headerBackground = rgba(18, 9, 28, 0.92f);
    } else if (id == 3) { // Glass: cool cyan glass
        accentBase = rgba(115, 217, 230, 1.f);
        accentBrightBase = rgba(179, 240, 245, 1.f);
        mainColor = accentBase;
        textColor = rgba(235, 242, 250, 1.f);
        windowBackground = rgba(20, 22, 27, 0.94f);
        sidebarBackground = rgba(24, 27, 33, 0.97f);
        headerBackground = rgba(26, 29, 36, 0.92f);
        cardBackground = rgba(255, 255, 255, 0.05f);
        controlBackground = rgba(255, 255, 255, 0.08f);
    } else { // Aurora: classic purple kit
        accentBase = rgba(173, 143, 233, 1.f);
        accentBrightBase = rgba(202, 181, 250, 1.f);
        mainColor = accentBase;
        textColor = rgba(236, 237, 243, 1.f);
        windowBackground = rgba(15, 16, 19, 0.96f);
        sidebarBackground = rgba(19, 20, 24, 0.98f);
        headerBackground = rgba(20, 21, 26, 0.90f);
        cardBackground = rgba(255, 255, 255, 0.035f);
        controlBackground = rgba(255, 255, 255, 0.06f);
    }
    syncAccentStyle();
}
// 1.14: RGB accent cycle. When rgbCycle is on, accent()/accentBright()/accentDim()/
// accentLine() return a hue that advances with ImGui::GetTime() (period ~8.3 s at
// 0.12 cycles/s) instead of the fixed purple.
inline bool rgbCycle = false;
inline float rgbSpeed = 0.12f;

inline ImVec4 accent()
{
    if (!rgbCycle) return accentBase;
    int r = 0, g = 0, b = 0;
    nf::hueRgb(static_cast<float>(ImGui::GetTime()) * rgbSpeed, r, g, b);
    return ImVec4(r / 255.f, g / 255.f, b / 255.f, 1.f);
}
inline ImVec4 accentBright()
{
    if (!rgbCycle) return accentBrightBase;
    int r = 0, g = 0, b = 0;
    nf::hueRgb(static_cast<float>(ImGui::GetTime()) * rgbSpeed + 0.04f, r, g, b, 0.45f, 1.f);
    return ImVec4(r / 255.f, g / 255.f, b / 255.f, 1.f);
}
inline ImVec4 accentDim()
{
    if (!rgbCycle) { ImVec4 a = accentBase; a.w = 0.16f; return a; }
    ImVec4 a = accent();
    a.w = 0.16f;
    return a;
}
inline ImVec4 accentLine()
{
    if (!rgbCycle) { ImVec4 a = accentBase; a.w = 0.55f; return a; }
    ImVec4 a = accent();
    a.w = 0.55f;
    return a;
}
inline const ImVec4 controlHover = rgba(255, 255, 255, 0.10f);
inline const ImVec4 success = rgba(110, 222, 162, 1.f);
inline const ImVec4 warning = rgba(255, 198, 96, 1.f);
inline const ImVec4 danger = rgba(255, 112, 112, 1.f);
inline const ImVec4 info = rgba(122, 186, 255, 1.f);

inline ImFont* smallFont = nullptr;
inline ImFont* regularFont = nullptr;
inline ImFont* mediumFont = nullptr;

inline ImU32 col(const ImVec4& c, float alphaMul = 1.f)
{
    return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alphaMul));
}

inline void applyStyle()
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.FramePadding = ImVec2(12, 7);
    s.ItemSpacing = ImVec2(8, 6);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.FrameRounding = 8.f;
    s.WindowRounding = 16.f;
    s.WindowBorderSize = 1.f;
    s.WindowPadding = ImVec2(0, 0);
    s.PopupRounding = 10.f;
    s.PopupBorderSize = 1.f;
    s.ChildRounding = 12.f;
    s.ChildBorderSize = 1.f;
    s.GrabRounding = 6.f;
    s.TabRounding = 8.f;
    s.ScrollbarRounding = 6.f;
    s.ScrollbarSize = 6.f;
    s.SeparatorTextPadding = ImVec2(0, 8);
    s.SeparatorTextBorderSize = 1.f;
    s.DisabledAlpha = 0.55f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = textColor;
    c[ImGuiCol_TextDisabled] = rgba(150, 154, 172, 0.62f);
    c[ImGuiCol_WindowBg] = windowBackground;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = rgba(22, 23, 28, 0.98f);
    c[ImGuiCol_Border] = strokeColor;
    c[ImGuiCol_BorderShadow] = rgba(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = controlBackground;
    c[ImGuiCol_FrameBgHovered] = controlHover;
    c[ImGuiCol_FrameBgActive] = accentDim();
    c[ImGuiCol_TitleBg] = pageBackground;
    c[ImGuiCol_TitleBgActive] = pageBackground;
    c[ImGuiCol_TitleBgCollapsed] = pageBackground;
    c[ImGuiCol_MenuBarBg] = backgroundColor;
    c[ImGuiCol_ScrollbarBg] = rgba(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = rgba(255, 255, 255, 0.14f);
    c[ImGuiCol_ScrollbarGrabHovered] = rgba(255, 255, 255, 0.24f);
    c[ImGuiCol_ScrollbarGrabActive] = mainColor;
    c[ImGuiCol_CheckMark] = mainColor;
    c[ImGuiCol_SliderGrab] = mainColor;
    c[ImGuiCol_SliderGrabActive] = accentBright();
    c[ImGuiCol_Button] = controlBackground;
    c[ImGuiCol_ButtonHovered] = controlHover;
    c[ImGuiCol_ButtonActive] = accentDim();
    c[ImGuiCol_Header] = rgba(173, 143, 233, 0.18f);
    c[ImGuiCol_HeaderHovered] = rgba(173, 143, 233, 0.28f);
    c[ImGuiCol_HeaderActive] = rgba(173, 143, 233, 0.38f);
    c[ImGuiCol_Separator] = strokeColor;
    c[ImGuiCol_SeparatorHovered] = accentLine();
    c[ImGuiCol_SeparatorActive] = mainColor;
    c[ImGuiCol_ResizeGrip] = rgba(255, 255, 255, 0.06f);
    c[ImGuiCol_ResizeGripHovered] = accentLine();
    c[ImGuiCol_ResizeGripActive] = mainColor;
    c[ImGuiCol_Tab] = controlBackground;
    c[ImGuiCol_TabHovered] = accentDim();
    c[ImGuiCol_TabActive] = accentDim();
    c[ImGuiCol_TabUnfocused] = controlBackground;
    c[ImGuiCol_TabUnfocusedActive] = accentDim();
    c[ImGuiCol_PlotLines] = mainColor;
    c[ImGuiCol_PlotHistogram] = mainColor;
    c[ImGuiCol_TextSelectedBg] = rgba(173, 143, 233, 0.32f);
    c[ImGuiCol_NavHighlight] = mainColor;
    c[ImGuiCol_ModalWindowDimBg] = rgba(0, 0, 0, 0.5f);
}

// Poppins 17 is the body font, Poppins 14 the caption font and Poppins 21 the
// heading font. All three borrow the same embedded TTF bytes.
inline void loadFonts()
{
    ImGuiIO& io = ImGui::GetIO();

    ImFontConfig cfg{};
    cfg.FontDataOwnedByAtlas = false;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    const ImWchar* ranges = io.Fonts->GetGlyphRangesDefault();
    smallFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsRegular),
        static_cast<int>(kPoppinsRegularSize), 14.f, &cfg, ranges);
    regularFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsRegular),
        static_cast<int>(kPoppinsRegularSize), 17.f, &cfg, ranges);
    mediumFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsMedium),
        static_cast<int>(kPoppinsMediumSize), 21.f, &cfg, ranges);

    if (regularFont) io.FontDefault = regularFont;
}

// 1.14: keep the ImGui style entries that use the accent in sync with the cycle.
// Cheap (writes ~20 ImVec4s) and only meaningful when rgbCycle is on.
inline void syncAccentStyle()
{
    ImVec4* c = ImGui::GetStyle().Colors;
    const ImVec4 a = accent();
    const ImVec4 b = accentBright();
    const ImVec4 d = accentDim();
    const ImVec4 l = accentLine();
    c[ImGuiCol_FrameBgActive] = d;
    c[ImGuiCol_SliderGrabActive] = b;
    c[ImGuiCol_ButtonActive] = d;
    c[ImGuiCol_SeparatorHovered] = l;
    c[ImGuiCol_ResizeGripHovered] = l;
    c[ImGuiCol_TabHovered] = d;
    c[ImGuiCol_TabActive] = d;
    c[ImGuiCol_TabUnfocusedActive] = d;
    c[ImGuiCol_CheckMark] = a;
    c[ImGuiCol_SliderGrab] = a;
    c[ImGuiCol_SeparatorActive] = a;
    c[ImGuiCol_ResizeGripActive] = a;
    c[ImGuiCol_PlotLines] = a;
    c[ImGuiCol_PlotHistogram] = a;
    c[ImGuiCol_NavHighlight] = a;
    c[ImGuiCol_ScrollbarGrabActive] = a;
    c[ImGuiCol_Header] = ImVec4(a.x, a.y, a.z, 0.18f);
    c[ImGuiCol_HeaderHovered] = ImVec4(a.x, a.y, a.z, 0.28f);
    c[ImGuiCol_HeaderActive] = ImVec4(a.x, a.y, a.z, 0.38f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(a.x, a.y, a.z, 0.32f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(a.x, a.y, a.z, 0.22f);
    c[ImGuiCol_Button] = ImVec4(a.x, a.y, a.z, 0.82f);
    c[ImGuiCol_ButtonHovered] = ImVec4(b.x, b.y, b.z, 0.92f);
}

} // namespace theme
