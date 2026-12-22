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
inline ImVec4 accentBase = rgba(167, 139, 250, 1.f);
inline ImVec4 accentBrightBase = rgba(205, 188, 255, 1.f);
inline ImVec4 mainColor = rgba(167, 139, 250, 1.f);
inline ImVec4 textColor = rgba(240, 241, 247, 1.f);
inline ImVec4 backgroundColor = rgba(20, 20, 20, 0.5f);
inline ImVec4 windowBackground = rgba(10, 11, 15, 0.985f);
inline ImVec4 sidebarBackground = rgba(13, 14, 19, 0.99f);
inline ImVec4 headerBackground = rgba(15, 16, 22, 0.97f);
inline ImVec4 cardBackground = rgba(255, 255, 255, 0.042f);
inline ImVec4 cardHover = rgba(255, 255, 255, 0.075f);
inline ImVec4 rowHover = rgba(255, 255, 255, 0.055f);
inline ImVec4 strokeColor = rgba(255, 255, 255, 0.09f);
inline ImVec4 controlBackground = rgba(255, 255, 255, 0.065f);
inline ImVec4 mutedText = rgba(160, 166, 188, 1.f);
// 1.67: reduced motion: animations snap instead of easing and the radar sweep
// sits still. The widgets read this global, set once per frame from the setting.
inline bool reduceMotion = false;
// 1.72: set once per frame when the menu window is narrow. Widgets and cards
// use it to tighten padding so the same layout works at 80% scale.
inline bool compact = false;

inline void syncAccentStyle();

inline void applyTheme(int id)
{
    activeTheme = id;
    if (id == 1) { // Midnight: deep blue, cool accent
        accentBase = rgba(86, 125, 255, 1.f);
        accentBrightBase = rgba(158, 184, 255, 1.f);
        mainColor = accentBase;
        textColor = rgba(232, 237, 250, 1.f);
        windowBackground = rgba(7, 9, 17, 0.985f);
        sidebarBackground = rgba(10, 13, 23, 0.99f);
        headerBackground = rgba(11, 14, 25, 0.97f);
        cardBackground = rgba(255, 255, 255, 0.048f);
        controlBackground = rgba(255, 255, 255, 0.070f);
    } else if (id == 2) { // Neon: magenta/pink neon
        accentBase = rgba(255, 79, 190, 1.f);
        accentBrightBase = rgba(255, 150, 223, 1.f);
        mainColor = accentBase;
        textColor = rgba(248, 240, 252, 1.f);
        windowBackground = rgba(10, 5, 16, 0.985f);
        sidebarBackground = rgba(14, 7, 22, 0.99f);
        headerBackground = rgba(18, 9, 27, 0.97f);
        cardBackground = rgba(255, 255, 255, 0.048f);
        controlBackground = rgba(255, 255, 255, 0.070f);
    } else if (id == 3) { // Glass: cool cyan glass
        accentBase = rgba(115, 217, 230, 1.f);
        accentBrightBase = rgba(185, 242, 246, 1.f);
        mainColor = accentBase;
        textColor = rgba(238, 244, 252, 1.f);
        windowBackground = rgba(16, 19, 25, 0.975f);
        sidebarBackground = rgba(21, 24, 31, 0.985f);
        headerBackground = rgba(23, 26, 34, 0.97f);
        cardBackground = rgba(255, 255, 255, 0.052f);
        controlBackground = rgba(255, 255, 255, 0.080f);
    } else if (id == 4) { // Ember: warm amber on warm charcoal
        accentBase = rgba(255, 143, 92, 1.f);
        accentBrightBase = rgba(255, 191, 151, 1.f);
        mainColor = accentBase;
        textColor = rgba(248, 238, 231, 1.f);
        windowBackground = rgba(16, 11, 9, 0.985f);
        sidebarBackground = rgba(21, 14, 11, 0.99f);
        headerBackground = rgba(24, 16, 12, 0.97f);
        cardBackground = rgba(255, 255, 255, 0.048f);
        controlBackground = rgba(255, 255, 255, 0.072f);
    } else { // Aurora: violet on cool graphite
        accentBase = rgba(167, 139, 250, 1.f);
        accentBrightBase = rgba(205, 188, 255, 1.f);
        mainColor = accentBase;
        textColor = rgba(240, 241, 247, 1.f);
        windowBackground = rgba(10, 11, 15, 0.985f);
        sidebarBackground = rgba(13, 14, 19, 0.99f);
        headerBackground = rgba(15, 16, 22, 0.97f);
        cardBackground = rgba(255, 255, 255, 0.042f);
        controlBackground = rgba(255, 255, 255, 0.065f);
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
inline const ImVec4 controlHover = rgba(255, 255, 255, 0.11f);
inline const ImVec4 success = rgba(110, 231, 168, 1.f);
inline const ImVec4 warning = rgba(255, 198, 96, 1.f);
inline const ImVec4 danger = rgba(255, 122, 122, 1.f);
inline const ImVec4 info = rgba(122, 186, 255, 1.f);
inline const ImVec4 gold = rgba(255, 205, 70, 1.f);
inline const ImVec4 onAccent = rgba(14, 13, 20, 1.f);

inline ImFont* tinyFont = nullptr;
inline ImFont* labelFont = nullptr;
inline ImFont* smallFont = nullptr;
inline ImFont* regularFont = nullptr;
inline ImFont* cardTitleFont = nullptr;
inline ImFont* mediumFont = nullptr;
inline ImFont* titleFont = nullptr;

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
    s.WindowRounding = 18.f;
    s.WindowBorderSize = 1.f;
    s.WindowPadding = ImVec2(0, 0);
    s.PopupRounding = 12.f;
    s.PopupBorderSize = 1.f;
    s.ChildRounding = 14.f;
    s.ChildBorderSize = 1.f;
    s.FrameBorderSize = 1.f;
    s.GrabRounding = 6.f;
    s.GrabMinSize = 10.f;
    s.TabRounding = 8.f;
    s.ScrollbarRounding = 4.f;
    s.ScrollbarSize = 8.f;
    s.SeparatorTextPadding = ImVec2(0, 8);
    s.SeparatorTextBorderSize = 1.f;
    s.DisabledAlpha = 0.55f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = textColor;
    c[ImGuiCol_TextDisabled] = rgba(164, 169, 190, 0.58f);
    c[ImGuiCol_WindowBg] = windowBackground;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = rgba(18, 19, 25, 0.99f);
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
    c[ImGuiCol_ScrollbarGrab] = rgba(255, 255, 255, 0.20f);
    c[ImGuiCol_ScrollbarGrabHovered] = rgba(255, 255, 255, 0.34f);
    c[ImGuiCol_ScrollbarGrabActive] = mainColor;
    c[ImGuiCol_CheckMark] = mainColor;
    c[ImGuiCol_SliderGrab] = mainColor;
    c[ImGuiCol_SliderGrabActive] = accentBright();
    c[ImGuiCol_Button] = controlBackground;
    c[ImGuiCol_ButtonHovered] = controlHover;
    c[ImGuiCol_ButtonActive] = accentDim();
    c[ImGuiCol_Header] = ImVec4(mainColor.x, mainColor.y, mainColor.z, 0.18f);
    c[ImGuiCol_HeaderHovered] = ImVec4(mainColor.x, mainColor.y, mainColor.z, 0.28f);
    c[ImGuiCol_HeaderActive] = ImVec4(mainColor.x, mainColor.y, mainColor.z, 0.38f);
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
    c[ImGuiCol_TextSelectedBg] = ImVec4(mainColor.x, mainColor.y, mainColor.z, 0.32f);
    c[ImGuiCol_NavHighlight] = mainColor;
    c[ImGuiCol_ModalWindowDimBg] = rgba(0, 0, 0, 0.5f);
}

// Poppins 12 is the micro-caption font, 14 the caption font, 17 the body font
// and 21 the heading font. All four borrow the same embedded TTF bytes.
inline void loadFonts()
{
    ImGuiIO& io = ImGui::GetIO();

    ImFontConfig cfg{};
    cfg.FontDataOwnedByAtlas = false;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    const ImWchar* ranges = io.Fonts->GetGlyphRangesDefault();
    tinyFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsRegular),
        static_cast<int>(kPoppinsRegularSize), 12.f, &cfg, ranges);
    labelFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsMedium),
        static_cast<int>(kPoppinsMediumSize), 12.f, &cfg, ranges);
    smallFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsRegular),
        static_cast<int>(kPoppinsRegularSize), 14.f, &cfg, ranges);
    regularFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsRegular),
        static_cast<int>(kPoppinsRegularSize), 17.f, &cfg, ranges);
    cardTitleFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsMedium),
        static_cast<int>(kPoppinsMediumSize), 18.f, &cfg, ranges);
    mediumFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsMedium),
        static_cast<int>(kPoppinsMediumSize), 21.f, &cfg, ranges);
    titleFont = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kPoppinsMedium),
        static_cast<int>(kPoppinsMediumSize), 24.f, &cfg, ranges);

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
