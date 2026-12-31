#include "agent.hpp"
#include "app.hpp"
#include "espmodel.hpp"
#include "humanize.hpp" // 1.28: hit marker window + fov pulse
#include "selfupdate.hpp"
#include "update_schedule.hpp"
#include "session_clock.hpp" // 1.31: session clock in the footer
#include "hudlayout.hpp" // 1.49: narrow HUD layout, 1.51: low-FPS warning
#include "menulayout.hpp" // 1.51: sidebar preset block layout
#include "theme.hpp"
#include "undostack.hpp"
#include "widgets.hpp"

#include <imgui.h>
#include <windows.h>

#include <cmath>
#include <ctime>
#include <fstream>
#include <cstdio>
#include <cstring>

namespace app {

namespace {
// 1.31: overlay start time for the footer session clock.
const ULONGLONG gSessionStartMs = GetTickCount64();

constexpr int kVkCount = 256;

struct KeyCapture {
    int slot = -1; // 0 menu, 1 aim, 2 trigger, 3 panic
    bool previous[kVkCount]{};
};

KeyCapture& capture()
{
    static KeyCapture state;
    return state;
}

State copyState()
{
    std::lock_guard<std::mutex> lock(gSnapshot.mtx);
    return gSnapshot.state;
}

bool snapshotReady()
{
    std::lock_guard<std::mutex> lock(gSnapshot.mtx);
    return gSnapshot.ready;
}

// 1.76: one filter object for the loot ESP and the radar loot blips.
nf::LootFilter lootFilterFromSettings(const State* st = nullptr)
{
    nf::LootFilter f;
    f.minRarity = gSet.lootMinRarity.load();
    f.maxDistance = gSet.lootMaxDistance.load();
    f.weapons = gSet.lootWeapons.load();
    f.ammo = gSet.lootAmmo.load();
    f.heals = gSet.lootHeals.load();
    f.materials = gSet.lootMaterials.load();
    f.other = gSet.lootOther.load();
    f.throwables = gSet.lootThrowables.load(); // 1.80
    f.consumables = gSet.lootConsumables.load();
    f.traps = gSet.lootTraps.load();
    f.rifles = gSet.lootRifles.load();
    f.shotguns = gSet.lootShotguns.load();
    f.smgs = gSet.lootSmgs.load();
    f.pistols = gSet.lootPistols.load();
    f.snipers = gSet.lootSnipers.load();
    f.otherGuns = gSet.lootOtherGuns.load();
    f.ammoLight = gSet.lootAmmoLight.load();
    f.ammoMedium = gSet.lootAmmoMedium.load();
    f.ammoHeavy = gSet.lootAmmoHeavy.load();
    f.ammoShells = gSet.lootAmmoShells.load();
    f.ammoRockets = gSet.lootAmmoRockets.load();
    f.ammoOther = gSet.lootAmmoOther.load();
    f.smartHeals = gSet.smartHeals.load(); // 1.80: smart heals use local vitals
    f.smartHealthThreshold = static_cast<float>(gSet.smartHealthThreshold.load());
    f.smartShieldThreshold = static_cast<float>(gSet.smartShieldThreshold.load());
    if (st) {
        for (const auto& p : st->players) {
            if (!p.self) continue;
            bool any = false;
            float hp = 100.f, sp = 100.f;
            if (p.hasHealth) {
                any = true;
                hp = std::isfinite(p.health) ? p.health : 0.f;
                if (p.maxHealth > 0.f) hp = hp / p.maxHealth * 100.f;
                hp = std::max(0.f, std::min(100.f, hp));
            }
            if (p.hasShield) {
                any = true;
                sp = std::isfinite(p.shield) ? p.shield : 0.f;
                if (p.maxShield > 0.f) sp = sp / p.maxShield * 100.f;
                sp = std::max(0.f, std::min(100.f, sp));
            }
            if (any) {
                f.haveVitals = true;
                f.selfHealth = hp;
                f.selfShield = sp;
            }
            break;
        }
    }
    return f;
}

nf::ContainerFilter containerFilterFromSettings()
{
    nf::ContainerFilter f;
    f.chests = gSet.containerChests.load();
    f.ammo = gSet.containerAmmo.load();
    f.llamas = gSet.containerLlamas.load();
    f.supply = gSet.containerSupply.load();
    f.vehicles = gSet.containerVehicles.load();
    f.vending = gSet.containerVending.load();
    f.campfires = gSet.containerCampfires.load();
    f.barrels = gSet.containerBarrels.load();
    f.ziplines = gSet.containerZiplines.load();
    f.maxDistance = gSet.containerRange.load();
    return f;
}

std::atomic<int> localTeamCache{ -1 }; // 1.11: cached myTeam for teamColor()

ImU32 teamColor(int team)
{
    // 1.11: with teamColors on, same team = cyan and enemies = red (the classic
    // external read). Off restores the per-team palette.
    if (gSet.teamColors.load()) {
        int r = 0, g = 0, b = 0;
        nf::teamColorRgb(team, localTeamCache.load(), true, r, g, b);
        return IM_COL32(r, g, b, 235);
    }
    switch (team & 7) {
    case 0: return IM_COL32(255, 92, 92, 235);
    case 1: return IM_COL32(92, 170, 255, 235);
    case 2: return IM_COL32(120, 230, 150, 235);
    case 3: return IM_COL32(255, 200, 80, 235);
    case 4: return IM_COL32(220, 130, 255, 235);
    case 5: return IM_COL32(90, 230, 230, 235);
    default: return IM_COL32(235, 235, 235, 235);
    }
}

std::string keyName(int vk)
{
    return nf::keyDisplayName(vk);
}

// 1.69: scale the alpha channel of a packed color (0..1 factor).
ImU32 scaleColorAlpha(ImU32 color, float scale)
{
    if (!(scale > 0.f) || scale >= 1.f) return color;
    const unsigned a = (color >> 24) & 0xFFu;
    const unsigned na = static_cast<unsigned>(static_cast<float>(a) * scale);
    return (color & 0x00FFFFFFu) | (na << 24);
}

void pollKeyCapture()
{
    KeyCapture& state = capture();
    for (int vk = 1; vk < kVkCount; ++vk) {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (state.slot >= 0 && down && !state.previous[vk]) {
            if (vk != VK_ESCAPE) {
                // 1.29: when the new key is already bound elsewhere, the other
                // slot loses it (new binding wins) instead of a silent conflict.
                if (gSet.autoUnbind.load()) {
                    int binds[] = { gSet.menuKey.load(), gSet.aimKey.load(), gSet.triggerKey.load(),
                        gSet.panicKey.load(), gSet.espToggleKey.load(), gSet.aimBotToggleKey.load(),
                        gSet.panicDisableKey.load(), gSet.crosshairCycleKey.load(),
                        gSet.presetCycleKey.load(), gSet.radarCycleKey.load(), gSet.aimKey2.load() };
                    if (nf::resolveBindConflict(binds, 11, state.slot, vk)) {
                        gSet.menuKey = binds[0]; gSet.aimKey = binds[1]; gSet.triggerKey = binds[2];
                        gSet.panicKey = binds[3]; gSet.espToggleKey = binds[4];
                        gSet.aimBotToggleKey = binds[5]; gSet.panicDisableKey = binds[6];
                        gSet.crosshairCycleKey = binds[7]; gSet.presetCycleKey = binds[8];
                        gSet.radarCycleKey = binds[9]; gSet.aimKey2 = binds[10];
                    }
                }
                if (state.slot == 0) gSet.menuKey = vk;
                else if (state.slot == 1) gSet.aimKey = vk;
                else if (state.slot == 2) gSet.triggerKey = vk;
                else if (state.slot == 3) gSet.panicKey = vk;
                else if (state.slot == 4) gSet.espToggleKey = vk;
                else if (state.slot == 5) gSet.aimBotToggleKey = vk;
                else if (state.slot == 6) gSet.panicDisableKey = vk;
                else if (state.slot == 7) gSet.crosshairCycleKey = vk; // 1.26
                else if (state.slot == 8) gSet.presetCycleKey = vk; // 1.30
                else if (state.slot == 9) gSet.radarCycleKey = vk; // 1.33
                else if (state.slot == 10) gSet.aimKey2 = vk; // 1.79
            }
            state.slot = -1;
        }
        state.previous[vk] = down;
    }
}

void rebindRow(const char* label, int slot, std::atomic<int>& binding)
{
    KeyCapture& state = capture();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(170.f);
    ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.f, 1.f), "%s", keyName(binding.load()).c_str());
    ImGui::SameLine(300.f);
    char id[64]{};
    std::snprintf(id, sizeof(id), "rebind##%d", slot);
    if (state.slot == slot) {
        if (ImGui::Button("press a key...", ImVec2(140.f, 0.f))) state.slot = -1;
    } else if (ImGui::Button("set key", ImVec2(140.f, 0.f))) {
        state.slot = slot;
    }
}

int findLocalTeam(const State& st)
{
    for (const auto& p : st.players)
        if (p.self) return p.team;
    return -1;
}

bool visiblePlayer(const nf::Player& p, int myTeam)
{
    if (!nf::passesDistanceFilter(p.distance, gSet.minDistance.load())) return false;
    if (!nf::passesNameFilter(p.name, nameFilterPtr())) return false;
    return nf::visiblePlayer(p.self, p.dying, p.bot, p.dbno, p.team, myTeam,
        gSet.teamCheck.load(), gSet.showBots.load(), gSet.showDbno.load(),
        p.distance, gSet.maxDistance.load(), p.visible, gSet.visibleOnly.load());
}

// 1.79: current aim FOV for the held weapon. Uses the per-weapon profile when
// profiles are on, so the FOV circle and FOV arrows match the aimbot.
float currentAimFov(const State& st)
{
    const nf::Player* self = nullptr;
    for (const auto& p : st.players)
        if (p.self) { self = &p; break; }
    const int idx = self && self->hasWeapon ? nf::aimProfileIndex(self->weapon) : 5;
    const auto& prof = gSet.aimProfiles[idx < 0 || idx > 5 ? 5 : idx];
    const nf::AimTuning t = nf::resolveAimTuning(gSet.aimWeaponProfiles.load(), idx,
        gSet.aimFov.load(), gSet.aimSmooth.load(), gSet.aimHitbox.load(), gSet.aimPrediction.load(),
        prof.fov.load(), prof.smooth.load(), prof.hitbox.load());
    return t.fov;
}

// 1.79: battle mode is active when aim is locked or an enemy is close.
bool battleModeOn(const State& st)
{
    if (!gSet.battleMode.load()) return false;
    const int myTeam = findLocalTeam(st);
    double nearest = -1.0;
    for (const auto& p : st.players) {
        if (p.self || p.dying) continue;
        if (gSet.teamCheck.load() && myTeam >= 0 && p.team == myTeam) continue;
        if (nearest < 0.0 || p.distance < nearest) nearest = p.distance;
    }
    return nf::battleModeActive(true, gAimTarget.load() != 0, nearest, gSet.battleModeRange.load());
}

// 1.80: true when the local player is aiming down sights.
bool selfTargeting(const State& st)
{
    for (const auto& p : st.players)
        if (p.self) return p.targeting;
    return false;
}

// 1.7: key bind row for the Config page: label on the left, animated pill on
// the right that turns into "press a key..." while the capture slot is armed.
void keybindRow(const char* key, const char* label, int slot, std::atomic<int>& binding)
{
    if (!widgets::matchesFilter(label, "key bind")) return;
    ImGui::PushID(key);
    const float width = widgets::rowWidth();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const bool capturing = capture().slot == slot;
    widgets::text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, pos.y + 5.f), theme::textColor, label);
    // 1.67: a small warning dot marks a key that is bound to more than one slot.
    {
        const int v = binding.load();
        if (v != 0) {
            const int all[] = { gSet.menuKey.load(), gSet.aimKey.load(), gSet.triggerKey.load(),
                gSet.panicKey.load(), gSet.espToggleKey.load(), gSet.aimBotToggleKey.load(),
                gSet.panicDisableKey.load(), gSet.crosshairCycleKey.load(),
                gSet.presetCycleKey.load(), gSet.radarCycleKey.load(), gSet.aimKey2.load() };
            int uses = 0;
            for (int k : all) if (k == v) ++uses;
            if (uses > 1) {
                const float lw = widgets::textSize(theme::regularFont, 17.f, label).x;
                const float dx = pos.x + 10.f + lw + 12.f;
                draw->AddCircleFilled(ImVec2(dx, pos.y + 16.f), 3.5f, theme::col(theme::warning), 12);
                widgets::text(draw, theme::tinyFont, 12.f, ImVec2(dx + 8.f, pos.y + 9.f), theme::warning, "shared");
            }
        }
    }
    const std::string value = capturing ? "press a key..." : keyName(binding.load());
    ImGui::SetCursorScreenPos(ImVec2(pos.x + width - 174.f, pos.y + 3.f));
    if (widgets::pillButton("##bind", value.c_str(), false, capturing, 164.f, 28.f))
        capture().slot = capturing ? -1 : slot;
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 36.f));
    ImGui::Dummy(ImVec2(std::max(1.f, width), 0.f));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 36.f));
    ImGui::PopID();
}

// 1.7: key/value row for the Info page cards.
void infoRow(const char* label, const std::string& value)
{
    if (!widgets::matchesFilter(label)) return;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = widgets::rowWidth();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    widgets::text(draw, theme::regularFont, 17.f, ImVec2(pos.x + 10.f, pos.y), theme::mutedText, label);
    const float labelW = widgets::textSize(theme::regularFont, 17.f, label).x;
    const float maxValueW = std::max(40.f, width - labelW - 34.f);
    std::string shown = value;
    ImVec2 vs = widgets::textSize(theme::regularFont, 17.f, shown.c_str());
    if (vs.x > maxValueW) {
        while (shown.size() > 3) {
            size_t cut = shown.size() - 1;
            while (cut > 0 && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) --cut;
            shown.erase(cut);
            const std::string probe = shown + "...";
            vs = widgets::textSize(theme::regularFont, 17.f, probe.c_str());
            if (vs.x <= maxValueW) break;
        }
        shown += "...";
        vs = widgets::textSize(theme::regularFont, 17.f, shown.c_str());
    }
    widgets::text(draw, theme::regularFont, 17.f, ImVec2(pos.x + width - vs.x - 10.f, pos.y), theme::textColor,
        shown.c_str());
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(std::max(1.f, width), 24.f));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 27.f));
}

// 1.7: small caption line inside a card (own draw call so it gets the card padding).
void noteLine(const char* textValue, const ImVec4& color = theme::mutedText)
{
    if (!widgets::matchesFilter(textValue)) return;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = widgets::rowWidth();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    widgets::text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + 2.f), color, textValue);
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(std::max(1.f, width), 22.f));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 22.f));
}

// 1.67: small label above a control row.
void labelText(const char* label, const ImVec4& color)
{
    if (!widgets::matchesFilter(label)) return;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = widgets::rowWidth();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    widgets::text(draw, theme::smallFont, 14.f, ImVec2(pos.x + 10.f, pos.y + 2.f), color, label);
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(std::max(1.f, width), 20.f));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 20.f));
}

// 1.67: one row of status chips inside a card.
void chipRow(const std::vector<std::pair<std::string, ImVec4>>& chips)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = widgets::rowWidth();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    float x = pos.x + 10.f;
    for (const auto& c : chips) {
        const float w = widgets::drawChip(draw, ImVec2(x, pos.y + 2.f), c.first.c_str(), c.second);
        x += w + 8.f;
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(std::max(1.f, width), 28.f));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + 32.f));
}

// 1.25: crosshair colors. Same palette ids as crosshairColor in Settings.
ImU32 crosshairColor(int id)
{
    switch (id) {
    case 1: return IM_COL32(92, 170, 255, 235);
    case 2: return IM_COL32(120, 230, 150, 235);
    case 3: return IM_COL32(255, 200, 80, 235);
    default: return IM_COL32(255, 92, 92, 235);
    }
}

// 1.25: mini preview of the selected crosshair, drawn with the same primitives
// drawCrosshairOverlay uses so the preview is the overlay.
void crosshairPreview(ImDrawList* draw, const ImVec2& center, int style, float size,
    float thickness, float gap, int colorId, bool dotOn = false, bool outlineOn = false)
{
    const ImU32 col = crosshairColor(colorId);
    const ImU32 outline = IM_COL32(0, 0, 0, 170);
    const float ow = nf::crosshairOutlineWidth(thickness);
    if (style == 0) {
        if (outlineOn) draw->AddCircleFilled(center, std::max(1.5f, thickness) + 1.5f, outline, 16);
        draw->AddCircleFilled(center, std::max(1.5f, thickness), col, 16);
        return;
    }
    if (style == 3) {
        if (outlineOn) draw->AddCircle(center, gap + size, outline, 24, ow);
        draw->AddCircle(center, gap + size, col, 24, thickness);
        if (nf::crosshairDotVisible(style, dotOn)) {
            if (outlineOn) draw->AddCircleFilled(center, std::max(1.5f, thickness) + 1.5f, outline, 16);
            draw->AddCircleFilled(center, std::max(1.5f, thickness), col, 16);
        }
        return;
    }
    nf::CrossArm arms[4];
    const int n = nf::crosshairArms(style, size, gap, arms);
    if (outlineOn) {
        for (int i = 0; i < n; ++i)
            draw->AddLine(ImVec2(center.x + arms[i].x1, center.y + arms[i].y1),
                ImVec2(center.x + arms[i].x2, center.y + arms[i].y2), outline, ow);
    }
    for (int i = 0; i < n; ++i)
        draw->AddLine(ImVec2(center.x + arms[i].x1, center.y + arms[i].y1),
            ImVec2(center.x + arms[i].x2, center.y + arms[i].y2), col, thickness);
    if (nf::crosshairDotVisible(style, dotOn)) {
        if (outlineOn) draw->AddCircleFilled(center, std::max(1.5f, thickness) + 1.5f, outline, 16);
        draw->AddCircleFilled(center, std::max(1.5f, thickness), col, 16);
    }
}

// 1.25: the real overlay crosshair, centred on the screen.
void drawCrosshairOverlayImpl()
{
    if (!nf::crosshairVisible(app::gMenuOpen.load(), gSet.crosshairHideMenu.load(),
        gSet.crosshairOn.load(), gPanic.load()))
        return; // 1.42
    const int style = gSet.crosshairStyle.load();
    const ImVec2 center(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f);
    // 1.40: the gap breathes open up to 4 px for 300 ms after each click.
    const float gap = nf::crosshairGapBounce(gSet.crosshairGap.load(),
        static_cast<long long>(GetTickCount64()), gLastClickMs.load());
    crosshairPreview(ImGui::GetBackgroundDrawList(), center, style,
        gSet.crosshairSize.load(), gSet.crosshairThickness.load(),
        gap, gSet.crosshairColor.load(), gSet.crosshairDot.load(), gSet.crosshairOutline.load());
}

// 1.25: dismissible HUD stats strip at the top-centre. Same text builder as
// the HUD chip line so the two never disagree. 1.67: rounded pill with a
// status dot, bright text and a compact narrow-display variant.
void drawHudStripImpl(const State& state)
{
    if (!gSet.hudStrip.load() || gPanic.load() || gSet.zenHud.load()) return;
    size_t alive = 0;
    for (const auto& p : state.players)
        if (!p.self && !p.dying) ++alive;
    double nearest = -1.0;
    {
        const int myTeam = findLocalTeam(state);
        double dists[256]{};
        int n = 0;
        for (const auto& p : state.players) {
            if (n >= 256) break;
            if (p.self || p.dying) continue;
            if (gSet.teamCheck.load() && myTeam >= 0 && p.team == myTeam) continue;
            if (!gSet.showBots.load() && p.bot) continue;
            if (!gSet.showDbno.load() && p.dbno) continue;
            dists[n++] = p.distance;
        }
        nearest = nf::nearestDistance(dists, n);
    }
    // 1.54: the strip keeps the session peak too, shown only when it is clear.
    static float sStripPeak = 0.f;
    const float stripFps = ImGui::GetIO().Framerate;
    sStripPeak = nf::hudPeakFps(stripFps, sStripPeak);
    // 1.55: average and 1% low over the last 120 frames, named only on a dip.
    static nf::FpsWindow sStripFpsWin;
    sStripFpsWin.add(stripFps);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const bool narrow = nf::narrowHud(display.x);
    std::string text;
    if (narrow) {
        text = nf::hudNarrowText(state.world != 0, alive, nearest, state.camera.valid, stripFps, sStripPeak,
            gSet.distanceUnit.load());
    } else {
        text = nf::hudStripText(state.world != 0, alive, nearest,
            state.camera.valid, stripFps, app::versionString(), sStripPeak, gSet.distanceUnit.load());
        text += nf::fpsLowText(sStripFpsWin.count, sStripFpsWin.avg(), sStripFpsWin.low1());
        // 1.58: the average frame time, named whenever the average itself is.
        text += nf::frameMsText(sStripFpsWin.avg());
        // 1.62: the floor flag, once the rolling window is real.
        text += nf::hudLowFpsText(sStripFpsWin.count, sStripFpsWin.avg());
        // 1.56: how long this overlay has been up, named after the first minute.
        static const ULONGLONG sStripStartMs = GetTickCount64();
        text += nf::hudUptimeText(static_cast<unsigned long long>(GetTickCount64() - sStripStartMs));
        // 1.65: session peak hits/min, named after two minutes of play.
        text += nf::hudPeakHitsText(static_cast<unsigned long long>(GetTickCount64() - sStripStartMs),
                                    gHitHits.load());
        // 1.57: local time closes the strip - the one watermark every player reads.
        {
            SYSTEMTIME local{};
            GetLocalTime(&local);
            text += nf::hudClockText(static_cast<int>(local.wHour), static_cast<int>(local.wMinute));
        }
        // 1.59: session hit total, first fire on.
        text += nf::hitsText(gHitHits.load());
        // 1.60: the best chain of the session, named once a chain of 2+ lands.
        text += nf::bestStreakText(gHitStreakBest.load());
    }
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    ImFont* font = narrow ? theme::tinyFont : theme::smallFont;
    const float fontPx = narrow ? 12.f : 14.f;
    const ImVec2 ts = font ? font->CalcTextSizeA(fontPx, 100000.f, 0.f, text.c_str())
                           : ImGui::CalcTextSize(text.c_str());
    const float padX = narrow ? 10.f : 14.f;
    const float h = narrow ? 24.f : 28.f;
    const float dotW = 14.f;
    const float x0 = (display.x - ts.x) * 0.5f - padX - dotW;
    const float y0 = narrow ? 8.f : 10.f;
    const float x1 = x0 + ts.x + padX * 2.f + dotW;
    const float y1 = y0 + h;
    const bool inMatch = state.world != 0 && state.listOk && !state.players.empty();
    const ImVec4 dotCol = !state.world ? theme::warning : (inMatch ? theme::success : theme::danger);
    draw->AddRectFilled(ImVec2(x0 + 1.f, y0 + 2.f), ImVec2(x1 + 1.f, y1 + 2.f), IM_COL32(0, 0, 0, 70), h * 0.5f);
    draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(10, 12, 16, 190), h * 0.5f);
    draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), theme::col(theme::strokeColor, 0.9f), h * 0.5f, 0, 1.f);
    draw->AddCircleFilled(ImVec2(x0 + padX + 3.f, y0 + h * 0.5f), 3.f, theme::col(dotCol), 12);
    widgets::text(draw, font, fontPx, ImVec2(x0 + padX + dotW, y0 + (h - ts.y) * 0.5f),
        theme::textColor, text.c_str());
}
ImVec4 offsetStatusColor()
{
    const std::string shortLabel = app::offsetsStatusShort();
    if (shortLabel == "offsets current") return theme::success;
    if (shortLabel == "offsets stale") return theme::warning;
    if (shortLabel == "offsets refreshed") return theme::info;
    if (shortLabel == "offsets check failed") return theme::danger;
    return theme::mutedText;
}

// 1.7: Ctrl+Z / Ctrl+Y undo stack for settings changes. A snapshot is the
// settings value list; snapshotState and applySnapshotState must stay in sync.
std::string snapshotState()
{
    nlohmann::json j;
    j["menuKey"] = gSet.menuKey.load(); j["aimKey"] = gSet.aimKey.load();
    j["aimKey2"] = gSet.aimKey2.load(); // 1.79
    j["triggerKey"] = gSet.triggerKey.load(); j["panicKey"] = gSet.panicKey.load();
    j["espToggleKey"] = gSet.espToggleKey.load(); j["aimBotToggleKey"] = gSet.aimBotToggleKey.load();
    j["crosshairCycleKey"] = gSet.crosshairCycleKey.load(); // 1.26
    j["esp"] = gSet.esp.load(); j["box"] = gSet.box.load(); j["snaplines"] = gSet.snaplines.load();
    j["names"] = gSet.names.load(); j["distance"] = gSet.distance.load(); j["skeleton"] = gSet.skeleton.load();
    j["teamCheck"] = gSet.teamCheck.load(); j["showBots"] = gSet.showBots.load(); j["showDbno"] = gSet.showDbno.load();
    j["aimbot"] = gSet.aimbot.load(); j["triggerbot"] = gSet.triggerbot.load(); j["badges"] = gSet.badges.load();
    j["visibleOnly"] = gSet.visibleOnly.load(); j["radar"] = gSet.radar.load(); j["radarCone"] = gSet.radarCone.load();
    j["smartRadar"] = gSet.smartRadar.load();
    j["fovCircle"] = gSet.fovCircle.load(); j["fovArrows"] = gSet.fovArrows.load(); j["hud"] = gSet.hud.load();
    j["humanize"] = gSet.humanize.load(); j["aimPrediction"] = gSet.aimPrediction.load();
    j["aimToggle"] = gSet.aimToggle.load(); j["triggerRequireAim"] = gSet.triggerRequireAim.load();
    j["triggerHumanize"] = gSet.triggerHumanize.load(); j["headDot"] = gSet.headDot.load();
    j["aimFov"] = gSet.aimFov.load(); j["aimSmooth"] = gSet.aimSmooth.load();
    j["maxDistance"] = gSet.maxDistance.load(); j["triggerRadius"] = gSet.triggerRadius.load();
    j["snaplineWidth"] = gSet.snaplineWidth.load(); // 1.49
    j["hitChainMs"] = gSet.hitChainMs.load(); // 1.61
    j["radarSize"] = gSet.radarSize.load(); j["radarRange"] = gSet.radarRange.load();
    j["humanizeJitter"] = gSet.humanizeJitter.load(); j["triggerDelay"] = gSet.triggerDelay.load();
    j["boxStyle"] = gSet.boxStyle.load(); j["humanizeCurve"] = gSet.humanizeCurve.load();
    j["aimReactionMs"] = gSet.aimReactionMs.load(); j["aimSwitchDelayMs"] = gSet.aimSwitchDelayMs.load(); j["aimHitbox"] = gSet.aimHitbox.load(); j["aimLeadPct"] = gSet.aimLeadPct.load(); // 1.88 / 1.90
    j["triggerHoldMs"] = gSet.triggerHoldMs.load(); j["autoUpdateOffsets"] = gSet.autoUpdateOffsets.load();
    j["autoUpdate"] = gSet.autoUpdate.load();
    j["spectators"] = gSet.spectators.load(); j["lootEsp"] = gSet.lootEsp.load();
    j["minDistance"] = gSet.minDistance.load(); j["teamColors"] = gSet.teamColors.load();
    j["rgbAccent"] = gSet.rgbAccent.load();
    j["targetHud"] = gSet.targetHud.load();
    j["zeroDecrypt"] = gSet.zeroDecrypt.load();
    j["nullAimFallback"] = gSet.nullAimFallback.load();
    j["themeId"] = gSet.themeId.load();
    j["reduceMotion"] = gSet.reduceMotion.load();
    j["radarPulse"] = gSet.radarPulse.load();
    j["onboardingDone"] = gSet.onboardingDone.load();
    j["panicDisableKey"] = gSet.panicDisableKey.load(); // 1.24
    j["fpsCap"] = gSet.fpsCap.load(); // 1.24
    j["crosshairStyle"] = gSet.crosshairStyle.load(); j["aimSmoothPercent"] = gSet.aimSmoothPercent.load(); // 1.25
    j["soundAlerts"] = gSet.soundAlerts.load(); j["soundVolume"] = gSet.soundVolume.load();
    j["hudStrip"] = gSet.hudStrip.load(); j["selfHud"] = gSet.selfHud.load(); // 1.90
    j["snaplineStyle"] = gSet.snaplineStyle.load(); j["fpsGraph"] = gSet.fpsGraph.load(); // 1.27
    j["hitMarker"] = gSet.hitMarker.load(); j["fovPulse"] = gSet.fovPulse.load(); // 1.28
    j["streamProof"] = gSet.streamProof.load(); j["autoUnbind"] = gSet.autoUnbind.load(); // 1.29
    j["presetCycleKey"] = gSet.presetCycleKey.load(); j["autoSave"] = gSet.autoSave.load(); // 1.30
    j["aimPriority"] = gSet.aimPriority.load(); // 1.31
    j["aimSticky"] = gSet.aimSticky.load(); // 1.66
    j["autoPlay"] = gSet.autoPlay.load(); // 1.66
    j["radarCycleKey"] = gSet.radarCycleKey.load(); // 1.66
    j["sessionClock"] = gSet.sessionClock.load(); // 1.66
    j["maxNameChars"] = gSet.maxNameChars.load(); j["spectatorAlert"] = gSet.spectatorAlert.load(); // 1.34
    j["radarTrails"] = gSet.radarTrails.load(); // 1.35
    j["skeletonWidthPct"] = gSet.skeletonWidthPct.load(); j["skeletonColorMode"] = gSet.skeletonColorMode.load(); // 1.36
    j["boxFillPct"] = gSet.boxFillPct.load(); j["boxRadiusPx"] = gSet.boxRadiusPx.load(); // 1.37/1.38
    j["fovCircleStyle"] = gSet.fovCircleStyle.load(); // 1.38
    j["triggerFireMode"] = gSet.triggerFireMode.load(); j["triggerTapMs"] = gSet.triggerTapMs.load(); // 1.39
    j["zenHud"] = gSet.zenHud.load(); // 1.40
    j["textPill"] = gSet.textPill.load(); // 1.41
    j["crosshairHideMenu"] = gSet.crosshairHideMenu.load(); // 1.42
    j["hitStreak"] = gSet.hitStreak.load(); // 1.43
    j["knockedTintOn"] = gSet.knockedTintOn.load(); // 1.44
    j["radarThreatOn"] = gSet.radarThreatOn.load(); // 1.46
    j["crosshairOn"] = gSet.crosshairOn.load();
    j["crosshairSize"] = gSet.crosshairSize.load();
    j["crosshairThickness"] = gSet.crosshairThickness.load();
    j["crosshairGap"] = gSet.crosshairGap.load();
    j["crosshairColor"] = gSet.crosshairColor.load();
    j["crosshairDot"] = gSet.crosshairDot.load(); j["crosshairOutline"] = gSet.crosshairOutline.load(); // 1.87
    j["hitMarkerStyle"] = gSet.hitMarkerStyle.load(); j["hitMarkerSize"] = gSet.hitMarkerSize.load(); // 1.87
    j["renderScale"] = gSet.renderScale.load(); // 1.24
    j["radarCompass"] = gSet.radarCompass.load(); j["radarNorthUp"] = gSet.radarNorthUp.load(); // 1.69
    j["lootMinRarity"] = gSet.lootMinRarity.load(); j["lootMaxDistance"] = gSet.lootMaxDistance.load();
    j["lootDistance"] = gSet.lootDistance.load(); j["dimHidden"] = gSet.dimHidden.load();
    j["healthBar"] = gSet.healthBar.load(); j["shieldBar"] = gSet.shieldBar.load();
    j["overshieldBar"] = gSet.overshieldBar.load(); // 1.71
    j["showPlatform"] = gSet.showPlatform.load(); j["showKills"] = gSet.showKills.load(); j["showWeapon"] = gSet.showWeapon.load(); // 1.73
    j["aimVisibleOnly"] = gSet.aimVisibleOnly.load(); j["triggerVisibleOnly"] = gSet.triggerVisibleOnly.load();
    j["lootWeapons"] = gSet.lootWeapons.load(); j["lootAmmo"] = gSet.lootAmmo.load(); j["lootHeals"] = gSet.lootHeals.load();
    j["lootMaterials"] = gSet.lootMaterials.load(); j["lootOther"] = gSet.lootOther.load(); j["radarLoot"] = gSet.radarLoot.load();
    j["showAmmo"] = gSet.showAmmo.load(); j["stormEsp"] = gSet.stormEsp.load(); // 1.74
    j["showState"] = gSet.showState.load(); // 1.75
    j["showLevel"] = gSet.showLevel.load(); // 1.76
    j["lootRifles"] = gSet.lootRifles.load(); j["lootShotguns"] = gSet.lootShotguns.load(); // 1.76
    j["lootSmgs"] = gSet.lootSmgs.load(); j["lootPistols"] = gSet.lootPistols.load();
    j["lootSnipers"] = gSet.lootSnipers.load(); j["lootOtherGuns"] = gSet.lootOtherGuns.load();
    j["lootAmmoLight"] = gSet.lootAmmoLight.load(); j["lootAmmoMedium"] = gSet.lootAmmoMedium.load(); // 1.77
    j["lootAmmoHeavy"] = gSet.lootAmmoHeavy.load(); j["lootAmmoShells"] = gSet.lootAmmoShells.load();
    j["lootAmmoRockets"] = gSet.lootAmmoRockets.load(); j["lootAmmoOther"] = gSet.lootAmmoOther.load();
    j["containerEsp"] = gSet.containerEsp.load(); j["containerChests"] = gSet.containerChests.load();
    j["containerAmmo"] = gSet.containerAmmo.load(); j["containerLlamas"] = gSet.containerLlamas.load();
    j["containerSupply"] = gSet.containerSupply.load(); j["containerVehicles"] = gSet.containerVehicles.load();
    j["containerRange"] = gSet.containerRange.load(); j["containerDistance"] = gSet.containerDistance.load();
    j["radarContainers"] = gSet.radarContainers.load();
    j["aimWeaponProfiles"] = gSet.aimWeaponProfiles.load(); j["aimProjectile"] = gSet.aimProjectile.load(); // 1.78
    for (int i = 0; i < 6; ++i) {
        const std::string p = "aimProfile" + std::to_string(i);
        j[p + "Fov"] = gSet.aimProfiles[i].fov.load();
        j[p + "Smooth"] = gSet.aimProfiles[i].smooth.load();
        j[p + "Hitbox"] = gSet.aimProfiles[i].hitbox.load();
    }
    j["containerVending"] = gSet.containerVending.load(); j["containerCampfires"] = gSet.containerCampfires.load();
    j["containerBarrels"] = gSet.containerBarrels.load(); j["containerZiplines"] = gSet.containerZiplines.load();
    j["radarGrid"] = gSet.radarGrid.load(); j["radarCorner"] = gSet.radarCorner.load();
    j["triggerScopedOnly"] = gSet.triggerScopedOnly.load(); j["triggerHeadOnly"] = gSet.triggerHeadOnly.load();
    j["triggerNeverWhileLmb"] = gSet.triggerNeverWhileLmb.load();
    j["aimDeadzone"] = gSet.aimDeadzone.load(); j["deadzoneCircle"] = gSet.deadzoneCircle.load(); // 1.79
    j["aimMaxSpeed"] = gSet.aimMaxSpeed.load(); j["fovFill"] = gSet.fovFill.load();
    j["triggerShotgunOnly"] = gSet.triggerShotgunOnly.load(); j["triggerMaxDistance"] = gSet.triggerMaxDistance.load();
    j["battleMode"] = gSet.battleMode.load(); j["battleModeRange"] = gSet.battleModeRange.load();
    j["compassBar"] = gSet.compassBar.load();
    j["showTeam"] = gSet.showTeam.load(); // 1.80: team ID, loot split, smart heals, ADS hide
    j["lootThrowables"] = gSet.lootThrowables.load();
    j["lootConsumables"] = gSet.lootConsumables.load();
    j["lootTraps"] = gSet.lootTraps.load();
    j["smartHeals"] = gSet.smartHeals.load();
    j["smartHealthThreshold"] = gSet.smartHealthThreshold.load();
    j["smartShieldThreshold"] = gSet.smartShieldThreshold.load();
    j["lootAdsHide"] = gSet.lootAdsHide.load();
    j["showVitalsText"] = gSet.showVitalsText.load(); // 1.81
    j["lootFov"] = gSet.lootFov.load(); j["lootFovRadius"] = gSet.lootFovRadius.load();
    j["lootFovCircle"] = gSet.lootFovCircle.load(); j["lootDotMode"] = gSet.lootDotMode.load();
    j["lootDotSize"] = gSet.lootDotSize.load(); j["targetLine"] = gSet.targetLine.load();
    j["fovArrowRadius"] = gSet.fovArrowRadius.load(); j["fovArrowSize"] = gSet.fovArrowSize.load();
    j["fovArrowDistance"] = gSet.fovArrowDistance.load();
    j["radarDistance"] = gSet.radarDistance.load(); j["radarBlipPct"] = gSet.radarBlipPct.load(); j["radarOpacity"] = gSet.radarOpacity.load(); // 1.82
    j["boxThickness"] = gSet.boxThickness.load();
    j["headShape"] = gSet.headShape.load(); j["headSize"] = gSet.headSize.load(); // 1.83
    j["vitalsSegmented"] = gSet.vitalsSegmented.load(); j["vitalsRight"] = gSet.vitalsRight.load();
    j["snaplineEnd"] = gSet.snaplineEnd.load(); j["snaplineVisibleOnly"] = gSet.snaplineVisibleOnly.load();
    j["radarBearing"] = gSet.radarBearing.load(); j["radarBlipOutline"] = gSet.radarBlipOutline.load();
    j["nearEmphasis"] = gSet.nearEmphasis.load(); j["nearRange"] = gSet.nearRange.load(); j["fovArrowStyle"] = gSet.fovArrowStyle.load(); // 1.84
    j["skeletonStyle"] = gSet.skeletonStyle.load(); j["skeletonRange"] = gSet.skeletonRange.load(); // 1.85
    j["radarBlipStyle"] = gSet.radarBlipStyle.load(); j["radarFade"] = gSet.radarFade.load(); // 1.85
    j["distanceUnit"] = gSet.distanceUnit.load(); j["aimKey2Hitbox"] = gSet.aimKey2Hitbox.load(); j["triggerCooldownMs"] = gSet.triggerCooldownMs.load(); // 1.86
    j["radarConeLength"] = gSet.radarConeLength.load(); j["radarRings"] = gSet.radarRings.load(); j["radarBorderOnly"] = gSet.radarBorderOnly.load(); // 1.86
    j["triggerBurst"] = gSet.triggerBurst.load(); j["triggerNoReload"] = gSet.triggerNoReload.load(); // 1.89
    j["radarShape"] = gSet.radarShape.load(); j["hitMarkerMs"] = gSet.hitMarkerMs.load(); // 1.89
    return j.dump();
}

void applySnapshotState(const std::string& state)
{
    nlohmann::json j;
    try { j = nlohmann::json::parse(state); } catch (const std::exception&) { return; }
    const auto flag = [&](const char* key, std::atomic<bool>& target) {
        if (j.contains(key) && j[key].is_boolean()) target = j[key].get<bool>();
    };
    const auto num = [&](const char* key, std::atomic<int>& target) {
        if (j.contains(key) && j[key].is_number()) target = j[key].get<int>();
    };
    const auto flt = [&](const char* key, std::atomic<float>& target) {
        if (j.contains(key) && j[key].is_number()) target = j[key].get<float>();
    };
    num("menuKey", gSet.menuKey); num("aimKey", gSet.aimKey); num("aimKey2", gSet.aimKey2); // 1.79
    num("triggerKey", gSet.triggerKey);
    num("panicKey", gSet.panicKey); num("espToggleKey", gSet.espToggleKey); num("aimBotToggleKey", gSet.aimBotToggleKey);
    num("crosshairCycleKey", gSet.crosshairCycleKey); // 1.26
    flag("esp", gSet.esp); flag("box", gSet.box); flag("snaplines", gSet.snaplines); flag("names", gSet.names);
    flag("distance", gSet.distance); flag("skeleton", gSet.skeleton); flag("teamCheck", gSet.teamCheck);
    flag("showBots", gSet.showBots); flag("showDbno", gSet.showDbno); flag("aimbot", gSet.aimbot);
    flag("triggerbot", gSet.triggerbot); flag("badges", gSet.badges); flag("visibleOnly", gSet.visibleOnly);
    flag("radar", gSet.radar); flag("radarCone", gSet.radarCone); flag("smartRadar", gSet.smartRadar); flag("fovCircle", gSet.fovCircle);
    flag("fovArrows", gSet.fovArrows);
    flag("hud", gSet.hud); flag("humanize", gSet.humanize); flag("aimPrediction", gSet.aimPrediction);
    flag("aimToggle", gSet.aimToggle); flag("triggerRequireAim", gSet.triggerRequireAim);
    flag("triggerHumanize", gSet.triggerHumanize); flag("headDot", gSet.headDot);
    flag("autoUpdateOffsets", gSet.autoUpdateOffsets);
    flag("autoUpdate", gSet.autoUpdate);
    flag("spectators", gSet.spectators); flag("lootEsp", gSet.lootEsp); flag("teamColors", gSet.teamColors);
    flag("rgbAccent", gSet.rgbAccent);
    flag("targetHud", gSet.targetHud);
    flag("zeroDecrypt", gSet.zeroDecrypt);
    flag("nullAimFallback", gSet.nullAimFallback);
    num("themeId", gSet.themeId);
    flag("reduceMotion", gSet.reduceMotion);
    flag("radarPulse", gSet.radarPulse);
    flag("soundAlerts", gSet.soundAlerts); flag("hudStrip", gSet.hudStrip); flag("selfHud", gSet.selfHud); // 1.25 / 1.90
    flag("crosshairOn", gSet.crosshairOn); // 1.25
    num("snaplineStyle", gSet.snaplineStyle); flag("fpsGraph", gSet.fpsGraph); // 1.27
    flag("hitMarker", gSet.hitMarker); flag("fovPulse", gSet.fovPulse); // 1.28
    flag("streamProof", gSet.streamProof); flag("autoUnbind", gSet.autoUnbind); // 1.29
    num("presetCycleKey", gSet.presetCycleKey); flag("autoSave", gSet.autoSave); // 1.30
    num("aimPriority", gSet.aimPriority); // 1.31
    flt("aimSticky", gSet.aimSticky); flag("autoPlay", gSet.autoPlay); // 1.66
    num("radarCycleKey", gSet.radarCycleKey); flag("sessionClock", gSet.sessionClock); // 1.66
    num("snaplineWidth", gSet.snaplineWidth); num("hitChainMs", gSet.hitChainMs); // 1.66: were in the snapshot only
    num("maxNameChars", gSet.maxNameChars); flag("spectatorAlert", gSet.spectatorAlert); // 1.34
    flag("radarTrails", gSet.radarTrails); // 1.35
    num("skeletonWidthPct", gSet.skeletonWidthPct); num("skeletonColorMode", gSet.skeletonColorMode); // 1.36
    num("boxFillPct", gSet.boxFillPct); num("boxRadiusPx", gSet.boxRadiusPx); // 1.37/1.38
    num("fovCircleStyle", gSet.fovCircleStyle); // 1.38
    num("triggerFireMode", gSet.triggerFireMode); num("triggerTapMs", gSet.triggerTapMs); // 1.39
    flag("zenHud", gSet.zenHud); // 1.40
    flag("textPill", gSet.textPill); // 1.41
    flag("crosshairHideMenu", gSet.crosshairHideMenu); // 1.42
    flag("hitStreak", gSet.hitStreak); // 1.43
    flag("knockedTintOn", gSet.knockedTintOn); // 1.44
    flag("radarThreatOn", gSet.radarThreatOn); // 1.46
    flag("onboardingDone", gSet.onboardingDone);
    num("panicDisableKey", gSet.panicDisableKey); // 1.24
    num("fpsCap", gSet.fpsCap); // 1.24
    num("crosshairStyle", gSet.crosshairStyle); num("crosshairColor", gSet.crosshairColor); // 1.25
    flag("crosshairDot", gSet.crosshairDot); flag("crosshairOutline", gSet.crosshairOutline); // 1.87
    num("hitMarkerStyle", gSet.hitMarkerStyle); flt("hitMarkerSize", gSet.hitMarkerSize); // 1.87
    num("aimSmoothPercent", gSet.aimSmoothPercent); // 1.25
    num("soundVolume", gSet.soundVolume);
    num("renderScale", gSet.renderScale); // 1.24
    flt("minDistance", gSet.minDistance);
    flt("aimFov", gSet.aimFov); flt("aimSmooth", gSet.aimSmooth); flt("maxDistance", gSet.maxDistance);
    flt("triggerRadius", gSet.triggerRadius); flt("radarSize", gSet.radarSize); flt("radarRange", gSet.radarRange);
    flt("humanizeJitter", gSet.humanizeJitter);
    flt("crosshairSize", gSet.crosshairSize); flt("crosshairThickness", gSet.crosshairThickness);
    flt("crosshairGap", gSet.crosshairGap); // 1.25
    num("triggerDelay", gSet.triggerDelay); num("boxStyle", gSet.boxStyle); num("humanizeCurve", gSet.humanizeCurve);
    num("aimReactionMs", gSet.aimReactionMs); num("aimSwitchDelayMs", gSet.aimSwitchDelayMs); num("aimHitbox", gSet.aimHitbox); num("aimLeadPct", gSet.aimLeadPct); num("triggerHoldMs", gSet.triggerHoldMs); // 1.88 / 1.90
    flag("radarCompass", gSet.radarCompass); flag("radarNorthUp", gSet.radarNorthUp); // 1.69
    num("lootMinRarity", gSet.lootMinRarity); flt("lootMaxDistance", gSet.lootMaxDistance);
    flag("lootDistance", gSet.lootDistance); flag("dimHidden", gSet.dimHidden);
    flag("healthBar", gSet.healthBar); flag("shieldBar", gSet.shieldBar);
    flag("overshieldBar", gSet.overshieldBar); // 1.71
    flag("showPlatform", gSet.showPlatform); flag("showKills", gSet.showKills); flag("showWeapon", gSet.showWeapon); // 1.73
    flag("aimVisibleOnly", gSet.aimVisibleOnly); flag("triggerVisibleOnly", gSet.triggerVisibleOnly);
    flag("lootWeapons", gSet.lootWeapons); flag("lootAmmo", gSet.lootAmmo); flag("lootHeals", gSet.lootHeals);
    flag("lootMaterials", gSet.lootMaterials); flag("lootOther", gSet.lootOther); flag("radarLoot", gSet.radarLoot);
    flag("showAmmo", gSet.showAmmo); flag("stormEsp", gSet.stormEsp); // 1.74
    flag("showState", gSet.showState); // 1.75
    flag("showLevel", gSet.showLevel); // 1.76
    flag("lootRifles", gSet.lootRifles); flag("lootShotguns", gSet.lootShotguns); // 1.76
    flag("lootSmgs", gSet.lootSmgs); flag("lootPistols", gSet.lootPistols);
    flag("lootSnipers", gSet.lootSnipers); flag("lootOtherGuns", gSet.lootOtherGuns);
    flag("lootAmmoLight", gSet.lootAmmoLight); flag("lootAmmoMedium", gSet.lootAmmoMedium); // 1.77
    flag("lootAmmoHeavy", gSet.lootAmmoHeavy); flag("lootAmmoShells", gSet.lootAmmoShells);
    flag("lootAmmoRockets", gSet.lootAmmoRockets); flag("lootAmmoOther", gSet.lootAmmoOther);
    flag("containerEsp", gSet.containerEsp); flag("containerChests", gSet.containerChests);
    flag("containerAmmo", gSet.containerAmmo); flag("containerLlamas", gSet.containerLlamas);
    flag("containerSupply", gSet.containerSupply); flag("containerVehicles", gSet.containerVehicles);
    flt("containerRange", gSet.containerRange); flag("containerDistance", gSet.containerDistance);
    flag("radarContainers", gSet.radarContainers);
    flag("aimWeaponProfiles", gSet.aimWeaponProfiles); flag("aimProjectile", gSet.aimProjectile); // 1.78
    for (int i = 0; i < 6; ++i) {
        const std::string p = "aimProfile" + std::to_string(i);
        flt((p + "Fov").c_str(), gSet.aimProfiles[i].fov);
        flt((p + "Smooth").c_str(), gSet.aimProfiles[i].smooth);
        num((p + "Hitbox").c_str(), gSet.aimProfiles[i].hitbox);
    }
    flag("containerVending", gSet.containerVending); flag("containerCampfires", gSet.containerCampfires);
    flag("containerBarrels", gSet.containerBarrels); flag("containerZiplines", gSet.containerZiplines);
    flag("radarGrid", gSet.radarGrid); num("radarCorner", gSet.radarCorner);
    flag("triggerScopedOnly", gSet.triggerScopedOnly); flag("triggerHeadOnly", gSet.triggerHeadOnly);
    flag("triggerNeverWhileLmb", gSet.triggerNeverWhileLmb);
    flt("aimDeadzone", gSet.aimDeadzone); flag("deadzoneCircle", gSet.deadzoneCircle); // 1.79
    flt("aimMaxSpeed", gSet.aimMaxSpeed); flag("fovFill", gSet.fovFill);
    flag("triggerShotgunOnly", gSet.triggerShotgunOnly); flt("triggerMaxDistance", gSet.triggerMaxDistance);
    flag("battleMode", gSet.battleMode); flt("battleModeRange", gSet.battleModeRange);
    flag("compassBar", gSet.compassBar);
    flag("showTeam", gSet.showTeam); // 1.80
    flag("lootThrowables", gSet.lootThrowables); flag("lootConsumables", gSet.lootConsumables);
    flag("lootTraps", gSet.lootTraps); flag("smartHeals", gSet.smartHeals);
    num("smartHealthThreshold", gSet.smartHealthThreshold); num("smartShieldThreshold", gSet.smartShieldThreshold);
    flag("lootAdsHide", gSet.lootAdsHide);
    flag("showVitalsText", gSet.showVitalsText); // 1.81
    flag("lootFov", gSet.lootFov); flt("lootFovRadius", gSet.lootFovRadius);
    flag("lootFovCircle", gSet.lootFovCircle); flag("lootDotMode", gSet.lootDotMode);
    flt("lootDotSize", gSet.lootDotSize); flag("targetLine", gSet.targetLine);
    flt("fovArrowRadius", gSet.fovArrowRadius); flt("fovArrowSize", gSet.fovArrowSize);
    flag("fovArrowDistance", gSet.fovArrowDistance);
    flag("radarDistance", gSet.radarDistance); num("radarBlipPct", gSet.radarBlipPct); num("radarOpacity", gSet.radarOpacity); // 1.82
    flt("boxThickness", gSet.boxThickness);
    num("headShape", gSet.headShape); flt("headSize", gSet.headSize); // 1.83
    flag("vitalsSegmented", gSet.vitalsSegmented); flag("vitalsRight", gSet.vitalsRight);
    num("snaplineEnd", gSet.snaplineEnd); flag("snaplineVisibleOnly", gSet.snaplineVisibleOnly);
    flag("radarBearing", gSet.radarBearing); flag("radarBlipOutline", gSet.radarBlipOutline);
    flag("nearEmphasis", gSet.nearEmphasis); flt("nearRange", gSet.nearRange); num("fovArrowStyle", gSet.fovArrowStyle); // 1.84
    num("skeletonStyle", gSet.skeletonStyle); flt("skeletonRange", gSet.skeletonRange); // 1.85
    num("radarBlipStyle", gSet.radarBlipStyle); flag("radarFade", gSet.radarFade); // 1.85
    num("distanceUnit", gSet.distanceUnit); num("aimKey2Hitbox", gSet.aimKey2Hitbox); num("triggerCooldownMs", gSet.triggerCooldownMs); // 1.86
    num("radarConeLength", gSet.radarConeLength); flag("radarRings", gSet.radarRings); flag("radarBorderOnly", gSet.radarBorderOnly); // 1.86
    num("triggerBurst", gSet.triggerBurst); flag("triggerNoReload", gSet.triggerNoReload); // 1.89
    num("radarShape", gSet.radarShape); num("hitMarkerMs", gSet.hitMarkerMs); // 1.89
}

// Undo stack (pure logic in undostack.hpp so it is unit tested).
undo::Stack gUndo;

bool undoStep(std::string& current, bool redo)
{
    if (!gUndo.step(current, redo)) return false;
    applySnapshotState(current);
    return true;
}

// 1.90: local player HUD: own health, shield and overshield bars plus the held
// weapon, ammo count and reload state. Finds the self entry in the snapshot and
// skips when it has no data. Narrow screens fold it into one compact line.
void drawSelfHudCard(ImDrawList* draw, const ImVec2& display, bool narrow, const State& state)
{
    if (!gSet.selfHud.load()) return;
    const nf::Player* self = nullptr;
    for (const auto& p : state.players) {
        if (p.self) { self = &p; break; }
    }
    if (!self) return;
    const nf::SelfHudModel m = nf::selfHudModel(
        self->hasHealth, self->health, self->maxHealth,
        self->hasShield, self->shield, self->maxShield,
        self->hasOvershield, self->overshield, self->maxOvershield,
        self->weapon, self->hasWeapon, self->ammo, self->hasAmmo, self->reloading);
    if (!m.active) return;

    if (narrow) {
        std::string line = m.vitals;
        if (!m.weapon.empty()) {
            if (!line.empty()) line += " \u00b7 ";
            line += m.weapon;
        }
        if (line.empty()) return;
        const float radarH = gSet.radar.load() ? gSet.radarSize.load() : 0.f;
        const float keyY = display.y - 26.f - (radarH > 0.f ? radarH + 8.f : 0.f);
        const ImVec2 ts = widgets::textSize(theme::smallFont, 13.f, line.c_str());
        const float x0 = 10.f, h = 26.f;
        const float w = std::min(display.x - 16.f, ts.x + 28.f);
        const float y0 = keyY - h - 6.f;
        draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(10, 12, 16, 190), h * 0.5f);
        draw->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), theme::col(theme::strokeColor, 0.9f), h * 0.5f, 0, 1.f);
        draw->AddCircleFilled(ImVec2(x0 + 12.f, y0 + h * 0.5f), 3.f,
            theme::col(m.lowHealth ? theme::danger : theme::success), 10);
        widgets::text(draw, theme::smallFont, 13.f, ImVec2(x0 + 20.f, y0 + (h - ts.y) * 0.5f),
            theme::textColor, line.c_str());
        return;
    }

    const float w = 300.f, h = 58.f, pad = 14.f;
    const float x0 = (display.x - w) * 0.5f;
    const float y0 = display.y - h - 54.f; // clear of the bottom hotkey strip
    draw->AddRectFilled(ImVec2(x0 + 1.f, y0 + 2.f), ImVec2(x0 + w + 1.f, y0 + h + 2.f), IM_COL32(0, 0, 0, 80), 12.f);
    draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(10, 12, 16, 196), 12.f);
    draw->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), theme::col(theme::strokeColor, 0.95f), 12.f, 0, 1.f);

    const int bars = nf::vitalsBarCount(m.hasHealth, m.hasShield, m.hasOvershield);
    const float textY = bars > 0 ? y0 + 9.f : y0 + (h - 18.f) * 0.5f;
    if (!m.vitals.empty()) {
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(x0 + pad, textY),
            m.lowHealth ? theme::danger : theme::textColor, m.vitals.c_str());
    }
    if (!m.weapon.empty()) {
        const ImVec2 ws = widgets::textSize(theme::smallFont, 14.f, m.weapon.c_str());
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(x0 + w - pad - ws.x, textY),
            m.reloading ? theme::warning : theme::mutedText, m.weapon.c_str());
    }
    if (bars > 0) {
        const float barH = 5.f, gap = 3.f, barW = w - pad * 2.f;
        float by = y0 + h - 10.f - (bars * barH + (bars - 1) * gap);
        const auto bar = [&](float frac, int r, int g, int b) {
            draw->AddRectFilled(ImVec2(x0 + pad, by), ImVec2(x0 + pad + barW, by + barH),
                IM_COL32(255, 255, 255, 22), barH * 0.5f);
            const float fillW = barW * std::max(0.f, std::min(1.f, frac));
            if (fillW >= 0.5f) {
                draw->AddRectFilled(ImVec2(x0 + pad, by), ImVec2(x0 + pad + fillW, by + barH),
                    IM_COL32(r, g, b, 240), barH * 0.5f);
            }
            by += barH + gap;
        };
        if (m.hasHealth) {
            int r = 0, g = 0, b = 0;
            nf::healthBarColor(m.healthFrac, r, g, b);
            bar(m.healthFrac, r, g, b);
        }
        if (m.hasShield) bar(m.shieldFrac, 90, 170, 255);
        if (m.hasOvershield) bar(m.overshieldFrac, 180, 120, 255);
    }
}

} // namespace

// 1.25: public entry points; the implementations live in the anonymous
// namespace because they reuse its static helpers.
void drawCrosshairOverlay() { drawCrosshairOverlayImpl(); }
void drawHudStrip(const State& state) { drawHudStripImpl(state); }

void drawHud(const State& state)
{
    if (!gSet.hud.load() || gPanic.load()) return;

    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const ImVec2 hudDsp = ImGui::GetIO().DisplaySize;
    const bool narrow = nf::narrowHud(hudDsp.x);
    const auto toneColor = [](int tone) -> ImVec4 {
        switch (tone) {
        case 1: return theme::success;
        case 2: return theme::warning;
        case 3: return theme::danger;
        default: return theme::textColor;
        }
    };

    // 1.48: auto-save confirmation pill (top-right), survives zen mode off only.
    if (!gSet.zenHud.load()) {
        const float savedA = nf::savedFlashAlpha(static_cast<long long>(GetTickCount64()),
            gAutoSaveAtMs.load());
        if (savedA > 0.01f) {
            const char* label = "saved";
            const ImVec2 tsz = widgets::textSize(theme::smallFont, 14.f, label);
            const float w = tsz.x + 40.f, h = 26.f;
            const float x1 = hudDsp.x - 12.f, y0 = nf::savedPillTop(gSet.fpsGraph.load(), narrow), x0 = x1 - w;
            draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + h),
                theme::col(theme::success, 0.14f * savedA), h * 0.5f);
            draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y0 + h),
                theme::col(theme::success, 0.40f * savedA), h * 0.5f, 0, 1.f);
            widgets::drawIcon(draw, ImVec2(x0 + 15.f, y0 + h * 0.5f), 6,
                ImVec4(theme::success.x, theme::success.y, theme::success.z, savedA), 0.72f);
            widgets::text(draw, theme::smallFont, 14.f, ImVec2(x0 + 27.f, y0 + (h - tsz.y) * 0.5f),
                ImVec4(theme::textColor.x, theme::textColor.y, theme::textColor.z, savedA), label);
        }
    }

    // 1.40: zen mode drops the chrome (sparkline, chips, radar); the crosshair
    // overlay and hit marker keep drawing.
    const bool zen = gSet.zenHud.load();
    if (zen) return;

    // 1.27: FPS sparkline — one sample per frame, rendered as bars at the
    // top-right. Pure logic (FpsSparkline) is unit tested; this only feeds it.
    if (gSet.fpsGraph.load() && !narrow) {
        static nf::FpsSparkline spark;
        spark.push(ImGui::GetIO().Framerate);
        const float boxW = 104.f, boxH = 32.f;
        const ImVec2 origin(hudDsp.x - boxW - 12.f, 10.f);
        draw->AddRectFilled(origin, ImVec2(origin.x + boxW, origin.y + boxH),
            IM_COL32(10, 12, 16, 185), 8.f);
        draw->AddRect(origin, ImVec2(origin.x + boxW, origin.y + boxH),
            theme::col(theme::strokeColor, 0.9f), 8.f, 0, 1.f);
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(origin.x + 8.f, origin.y + 3.f),
            theme::mutedText, "fps");
        char cur[16]{};
        std::snprintf(cur, sizeof(cur), "%.0f", ImGui::GetIO().Framerate);
        const ImVec2 cw = widgets::textSize(theme::tinyFont, 12.f, cur);
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(origin.x + boxW - cw.x - 8.f, origin.y + 3.f),
            theme::textColor, cur);
        float lo = 0.f, hi = 0.f;
        spark.minMax(lo, hi);
        const int n = spark.count;
        const float barArea = boxH - 18.f;
        const float barW = (boxW - 16.f) / static_cast<float>(nf::FpsSparkline::kCapacity);
        const ImVec4 barCol = ImGui::GetIO().Framerate < 45.f ? theme::warning : theme::success;
        for (int i = 0; i < n; ++i) {
            const float v = spark.at(i);
            const float h = nf::sparklineBarHeight(v, lo, hi, barArea);
            const float x = origin.x + 8.f + i * barW;
            draw->AddRectFilled(ImVec2(x, origin.y + boxH - 5.f - h),
                ImVec2(x + std::max(1.f, barW - 1.f), origin.y + boxH - 5.f),
                theme::col(barCol, 0.85f), 0.f);
        }
    }

    size_t alive = 0;
    for (const auto& p : state.players)
        if (!p.self && !p.dying) ++alive;

    // 1.9: nearest enemy distance for the HUD chip.
    double nearest = -1.0;
    {
        const int myTeam = findLocalTeam(state);
        double dists[256]{};
        int n = 0;
        for (const auto& p : state.players) {
            if (n >= 256) break;
            if (p.self || p.dying) continue;
            if (gSet.teamCheck.load() && myTeam >= 0 && p.team == myTeam) continue;
            if (!gSet.showBots.load() && p.bot) continue;
            if (!gSet.showDbno.load() && p.dbno) continue;
            dists[n++] = p.distance;
        }
        nearest = nf::nearestDistance(dists, n);
    }
    // 1.52: session peak fps next to the current rate, shown only when the
    // peak is clearly above it (so a spike or a stutter is visible).
    static float sPeakFps = 0.f;
    const float curFps = ImGui::GetIO().Framerate;
    sPeakFps = nf::hudPeakFps(curFps, sPeakFps);

    const bool inMatch = state.world != 0 && state.listOk && !state.players.empty();
    const char* hint = "";
    if (!state.world) hint = "no world - launch Fortnite, then run --update-offsets after a patch";
    else if (!state.listOk) hint = "player list unreadable - run --update-offsets";
    else if (state.players.empty()) hint = "in lobby? waiting for a match";
    else if (!state.camera.valid) hint = "camera unresolved";

    // 1.24: panic-disable feedback: a top-centre banner that flashes for 1.5 s
    // after the panic disable key fires (alpha envelope in nf::panicFlashAlpha).
    const float flashAlpha = nf::panicFlashAlpha(ImGui::GetTime() - app::gPanicFlashAt.load());
    if (flashAlpha > 0.01f) {
        const char* banner = "PANIC - aim / trigger / ESP disabled";
        const ImVec2 bs = widgets::textSize(theme::smallFont, 14.f, banner);
        const float bw = bs.x + 46.f, bh = 30.f;
        const ImVec2 bp((hudDsp.x - bw) * 0.5f, 46.f);
        draw->AddRectFilled(bp, ImVec2(bp.x + bw, bp.y + bh),
            theme::col(theme::danger, 0.20f * flashAlpha), bh * 0.5f);
        draw->AddRect(bp, ImVec2(bp.x + bw, bp.y + bh),
            theme::col(theme::danger, 0.75f * flashAlpha), bh * 0.5f, 0, 1.5f);
        widgets::drawIcon(draw, ImVec2(bp.x + 18.f, bp.y + bh * 0.5f), 8,
            ImVec4(theme::danger.x, theme::danger.y, theme::danger.z, flashAlpha), 0.8f);
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(bp.x + 32.f, bp.y + (bh - bs.y) * 0.5f),
            ImVec4(theme::textColor.x, theme::textColor.y, theme::textColor.z, flashAlpha), banner);
    }

    // 1.67: top-left status card. Wide displays get a segmented card (status
    // dot + brand + label/value pairs); narrow displays keep the compact line.
    float nextY = 14.f;
    if (narrow) {
        const std::string narrowText = nf::hudNarrowText(state.world != 0, alive, nearest,
            state.camera.valid, curFps, sPeakFps, gSet.distanceUnit.load());
        const char* narrowHint = nf::hudNarrowHint(state.world != 0, state.listOk,
            !state.players.empty(), state.camera.valid);
        const ImVec2 ts = widgets::textSize(theme::smallFont, 14.f, narrowText.c_str());
        const float padX = 10.f, h = 28.f;
        const float x0 = 10.f, y0 = 10.f;
        const float x1 = std::min(hudDsp.x - 8.f, x0 + ts.x + padX * 2.f + 14.f);
        const ImVec4 dotCol = !state.world ? theme::warning : (inMatch ? theme::success : theme::danger);
        draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + h), IM_COL32(10, 12, 16, 190), 8.f);
        draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y0 + h), theme::col(theme::strokeColor, 0.9f), 8.f, 0, 1.f);
        draw->AddCircleFilled(ImVec2(x0 + padX + 3.f, y0 + h * 0.5f), 3.f, theme::col(dotCol), 12);
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(x0 + padX + 14.f, y0 + (h - ts.y) * 0.5f),
            theme::textColor, narrowText.c_str());
        nextY = y0 + h + 6.f;
        if (*narrowHint) {
            const ImVec2 hs = widgets::textSize(theme::tinyFont, 12.f, narrowHint);
            draw->AddRectFilled(ImVec2(x0, nextY), ImVec2(std::min(hudDsp.x - 8.f, x0 + hs.x + 16.f), nextY + 22.f),
                theme::col(theme::warning, 0.14f), 6.f);
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(x0 + 8.f, nextY + 3.f),
                theme::warning, narrowHint);
            nextY += 28.f;
        }
    } else {
        const nf::HudStatusModel model = nf::hudStatusModel(state.world != 0, alive, nearest,
            state.camera.valid, curFps, sPeakFps, gSet.distanceUnit.load());
        const ImVec2 brandSize = widgets::textSize(theme::mediumFont, 18.f, "nightfall");
        const float padX = 14.f, h = 36.f;
        const float labelPx = 12.f, valuePx = 14.f;
        float contentW = 16.f + brandSize.x + 14.f;
        for (const auto& seg : model.segments) {
            contentW += widgets::textSize(theme::tinyFont, labelPx, seg.label.c_str()).x + 5.f
                + widgets::textSize(theme::smallFont, valuePx, seg.value.c_str()).x + 14.f;
        }
        const float x0 = 18.f, y0 = 14.f;
        const float x1 = std::min(hudDsp.x - 12.f, x0 + contentW + padX);
        const float y1 = y0 + h;
        draw->AddRectFilled(ImVec2(x0 + 1.f, y0 + 2.f), ImVec2(x1 + 1.f, y1 + 2.f), IM_COL32(0, 0, 0, 80), 10.f);
        draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(10, 12, 16, 196), 10.f);
        draw->AddRectFilled(ImVec2(x0 + 10.f, y0 + 1.f), ImVec2(x1 - 10.f, y0 + 2.f),
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.06f)), 1.f);
        draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), theme::col(theme::strokeColor, 0.95f), 10.f, 0, 1.f);
        const ImVec4 dotCol = toneColor(model.tone);
        const float cy = y0 + h * 0.5f;
        draw->AddCircleFilled(ImVec2(x0 + padX + 4.f, cy), 7.f, theme::col(dotCol, 0.18f), 16);
        draw->AddCircleFilled(ImVec2(x0 + padX + 4.f, cy), 3.6f, theme::col(dotCol), 12);
        float tx = x0 + padX + 16.f;
        widgets::text(draw, theme::mediumFont, 18.f, ImVec2(tx, cy - brandSize.y * 0.5f - 1.f),
            theme::textColor, "nightfall");
        tx += brandSize.x + 14.f;
        draw->AddLine(ImVec2(tx - 7.f, y0 + 9.f), ImVec2(tx - 7.f, y1 - 9.f), theme::col(theme::strokeColor));
        for (const auto& seg : model.segments) {
            const ImVec2 ls = widgets::textSize(theme::tinyFont, labelPx, seg.label.c_str());
            const ImVec2 vs = widgets::textSize(theme::smallFont, valuePx, seg.value.c_str());
            widgets::text(draw, theme::tinyFont, labelPx, ImVec2(tx, cy - ls.y * 0.5f),
                theme::mutedText, seg.label.c_str());
            tx += ls.x + 5.f;
            widgets::text(draw, theme::smallFont, valuePx, ImVec2(tx, cy - vs.y * 0.5f - 1.f),
                toneColor(seg.tone), seg.value.c_str());
            tx += vs.x + 14.f;
        }
        nextY = y1 + 8.f;
        if (*hint) {
            const ImVec2 hs = widgets::textSize(theme::smallFont, 13.f, hint);
            const float hw = hs.x + 34.f;
            draw->AddRectFilled(ImVec2(x0, nextY), ImVec2(std::min(hudDsp.x - 12.f, x0 + hw), nextY + 26.f),
                theme::col(theme::warning, 0.14f), 8.f);
            draw->AddRect(ImVec2(x0, nextY), ImVec2(std::min(hudDsp.x - 12.f, x0 + hw), nextY + 26.f),
                theme::col(theme::warning, 0.35f), 8.f, 0, 1.f);
            draw->AddCircleFilled(ImVec2(x0 + 13.f, nextY + 13.f), 3.f, theme::col(theme::warning), 10);
            widgets::text(draw, theme::smallFont, 13.f, ImVec2(x0 + 22.f, nextY + (26.f - hs.y) * 0.5f),
                theme::warning, hint);
            nextY += 34.f;
        }
    }

    // 1.79: top-centre compass bar with N / E / S / W and 15-degree ticks.
    if (gSet.compassBar.load() && state.camera.valid && !narrow) {
        const float yaw = static_cast<float>(state.camera.angles.y);
        const float w = 360.f, h = 26.f;
        const float x0 = (hudDsp.x - w) * 0.5f;
        const float y0 = gSet.hudStrip.load() ? 46.f : 10.f;
        const float cx = x0 + w * 0.5f;
        draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(10, 12, 16, 185), h * 0.5f);
        draw->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), theme::col(theme::strokeColor, 0.9f), h * 0.5f, 0, 1.f);
        const float half = w * 0.5f - 18.f;
        const float span = 180.f;
        static const char* kCardinals[] = { "N", "E", "S", "W" };
        for (int deg = 0; deg < 360; deg += 15) {
            const float off = nf::compassBarOffset(static_cast<float>(deg), yaw, half, span);
            if (off > 1.0e8f) continue;
            const float x = cx + off;
            const bool cardinal = (deg % 90) == 0;
            const float tickH = cardinal ? 8.f : 4.f;
            draw->AddLine(ImVec2(x, y0 + h - 5.f - tickH), ImVec2(x, y0 + h - 5.f),
                cardinal ? theme::col(theme::accentBright()) : IM_COL32(235, 235, 235, 70), 1.f);
            if (cardinal) {
                const char* label = kCardinals[deg / 90];
                const ImVec2 ts = widgets::textSize(theme::tinyFont, 11.f, label);
                widgets::text(draw, theme::tinyFont, 11.f, ImVec2(x - ts.x * 0.5f, y0 + 3.f),
                    deg == 0 ? theme::accentBright() : theme::mutedText, label);
            }
        }
        draw->AddLine(ImVec2(cx, y0 + 15.f), ImVec2(cx, y0 + h - 2.f), theme::col(theme::accentBright()), 1.4f);
        char heading[16]{};
        std::snprintf(heading, sizeof(heading), "%d", nf::compassHeading(yaw));
        const ImVec2 hs = widgets::textSize(theme::tinyFont, 11.f, heading);
        widgets::text(draw, theme::tinyFont, 11.f, ImVec2(x0 + w + 10.f, y0 + (h - hs.y) * 0.5f),
            theme::mutedText, heading);
    }

    // 1.79: battle mode chip when extras are hidden for a fight.
    if (gSet.battleMode.load() && battleModeOn(state)) {
        const char* label = "BATTLE MODE";
        const ImVec2 ts = widgets::textSize(theme::tinyFont, 12.f, label);
        const float bx = narrow ? 10.f : 18.f;
        const float by = nextY;
        const float bw = ts.x + 28.f, bh = 24.f;
        draw->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), theme::col(theme::warning, 0.16f), bh * 0.5f);
        draw->AddRect(ImVec2(bx, by), ImVec2(bx + bw, by + bh), theme::col(theme::warning, 0.40f), bh * 0.5f, 0, 1.f);
        draw->AddCircleFilled(ImVec2(bx + 12.f, by + bh * 0.5f), 3.f, theme::col(theme::warning), 10);
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(bx + 20.f, by + (bh - ts.y) * 0.5f), theme::warning, label);
        nextY += bh + 6.f;
    }

    // 1.51: low-FPS warning chip (bottom-right, wide displays only). Once the
    // overlay has run under 45 fps for 2 s, an amber chip says for how long so
    // a weak PC gets a reason for the lag instead of silent sluggish aim.
    if (!narrow) {
        static unsigned long long sLowFpsSince = 0;
        const unsigned long long nowMs = static_cast<unsigned long long>(GetTickCount64());
        const float fpsNow = ImGui::GetIO().Framerate;
        if (fpsNow < 45.f && nowMs > 5000ULL) {
            if (sLowFpsSince == 0) sLowFpsSince = nowMs;
        } else {
            sLowFpsSince = 0;
        }
        const std::string warn = nf::lowFpsWarning(fpsNow, sLowFpsSince, nowMs);
        if (!warn.empty()) {
            const ImVec2 ws = widgets::textSize(theme::smallFont, 14.f, warn.c_str());
            const float ww = ws.x + 34.f, wh = 26.f;
            const ImVec2 wp(hudDsp.x - ww - 18.f, hudDsp.y - wh - 44.f);
            draw->AddRectFilled(wp, ImVec2(wp.x + ww, wp.y + wh), theme::col(theme::warning, 0.16f), wh * 0.5f);
            draw->AddRect(wp, ImVec2(wp.x + ww, wp.y + wh), theme::col(theme::warning, 0.40f), wh * 0.5f, 0, 1.f);
            draw->AddCircleFilled(ImVec2(wp.x + 14.f, wp.y + wh * 0.5f), 3.f, theme::col(theme::warning), 10);
            widgets::text(draw, theme::smallFont, 14.f, ImVec2(wp.x + 23.f, wp.y + (wh - ws.y) * 0.5f),
                theme::warning, warn.c_str());
        }
    }

    // 1.11: spectator count badge (top-left, below the status card).
    if (gSet.spectators.load()) {
        int spectatorCount = -1;
        for (const auto& p : state.players) {
            if (p.self) { spectatorCount = p.spectators; break; }
        }
        const std::string badge = nf::spectatorBadge(spectatorCount);
        if (!badge.empty()) {
            const ImVec2 bs = widgets::textSize(theme::smallFont, 14.f, badge.c_str());
            const float bw = bs.x + 40.f, bh = 26.f;
            const ImVec2 at2(narrow ? 10.f : 18.f, nextY);
            draw->AddRectFilled(at2, ImVec2(at2.x + bw, at2.y + bh), theme::col(theme::danger, 0.16f), bh * 0.5f);
            draw->AddRect(at2, ImVec2(at2.x + bw, at2.y + bh), theme::col(theme::danger, 0.45f), bh * 0.5f, 0, 1.f);
            widgets::drawIcon(draw, ImVec2(at2.x + 16.f, at2.y + bh * 0.5f), 0, theme::danger, 0.72f);
            widgets::text(draw, theme::smallFont, 14.f, ImVec2(at2.x + 29.f, at2.y + (bh - bs.y) * 0.5f),
                theme::textColor, badge.c_str());
            nextY += bh + 6.f;
        }
        const std::string names = nf::spectatorListText(state.spectators, 2);
        if (!names.empty()) {
            const std::string line = "watching: " + names;
            const ImVec2 ns = widgets::textSize(theme::smallFont, 13.f, line.c_str());
            const ImVec2 atNames(narrow ? 10.f : 18.f, nextY);
            widgets::text(draw, theme::smallFont, 13.f, ImVec2(atNames.x + 1.f, atNames.y + 1.f),
                IM_COL32(0, 0, 0, 180), line.c_str());
            widgets::text(draw, theme::smallFont, 13.f, atNames, theme::mutedText, line.c_str());
            nextY += ns.y + 4.f;
        }
    }

    // 1.15: locked target chip (aimbot tracking a player): name + distance.
    if (gSet.targetHud.load() && gAimTarget.load() != 0) {
        const uintptr_t lockedPawn = gAimTarget.load();
        // 1.47: keep the lock-start stamp so the chip can age the hold.
        static uintptr_t sLastPawn = 0;
        if (lockedPawn != sLastPawn) {
            sLastPawn = lockedPawn;
            gLockStartMs = lockedPawn ? static_cast<long long>(GetTickCount64()) : 0;
        }
        std::string targetName;
        double targetDistance = 0.0;
        bool locked = false;
        std::string targetInfo;
        for (const auto& p : state.players) {
            if (!p.self && p.pawn == lockedPawn) {
                targetName = p.name;
                targetDistance = p.distance;
                locked = true;
                targetInfo = nf::playerInfoText(p.platform, p.hasPlatform, p.kills, p.hasKills,
                    p.weapon, p.hasWeapon, gSet.showPlatform.load(), gSet.showKills.load(), gSet.showWeapon.load(),
                    p.ammo, p.hasAmmo, p.reloading, gSet.showAmmo.load(),
                    p.level, p.hasLevel, gSet.showLevel.load(),
                    p.team, true, gSet.showTeam.load()); // 1.80: team ID
                const std::string vitals = nf::playerVitalsText(p.hasHealth, p.health,
                    p.hasShield, p.shield, gSet.showVitalsText.load()); // 1.81: health numbers
                if (!vitals.empty()) {
                    if (!targetInfo.empty()) targetInfo += " \u00b7 ";
                    targetInfo += vitals;
                }
                const std::string stateText = nf::playerStateText(p.crouched, p.sliding, p.targeting,
                    p.skydiving, p.parachute, gSet.showState.load(), p.driving, p.inStorm, p.redeploy, p.jetpack,
                    p.talking, p.rebooting); // 1.75 / 1.76 / 1.77 / 1.78
                if (!stateText.empty()) {
                    if (!targetInfo.empty()) targetInfo += " \u00b7 ";
                    targetInfo += stateText;
                }
                break;
            }
        }
        std::string badge = nf::targetBadge(targetName, targetDistance, locked, gSet.distanceUnit.load());
        if (locked) badge += nf::lockAgeSuffix(gLockStartMs.load(), static_cast<long long>(GetTickCount64())); // 1.47
        if (locked && !targetInfo.empty()) badge += "  " + targetInfo; // 1.73
        if (!badge.empty()) {
            const ImVec2 bs = widgets::textSize(theme::smallFont, 14.f, badge.c_str());
            const float bw = bs.x + 40.f, bh = 26.f;
            const ImVec2 at3(narrow ? 10.f : 18.f, nextY);
            const ImVec4 acc = theme::accent();
            draw->AddRectFilled(at3, ImVec2(at3.x + bw, at3.y + bh),
                theme::col(ImVec4(acc.x, acc.y, acc.z, 0.16f)), bh * 0.5f);
            draw->AddRect(at3, ImVec2(at3.x + bw, at3.y + bh),
                theme::col(ImVec4(acc.x, acc.y, acc.z, 0.50f)), bh * 0.5f, 0, 1.f);
            widgets::drawIcon(draw, ImVec2(at3.x + 16.f, at3.y + bh * 0.5f), 1, theme::accentBright(), 0.68f);
            widgets::text(draw, theme::smallFont, 14.f, ImVec2(at3.x + 29.f, at3.y + (bh - bs.y) * 0.5f),
                theme::textColor, badge.c_str());
            nextY += bh + 6.f;
        }
    }

    // 1.74: storm / safe zone chip (top-left, below the target chip).
    if (gSet.stormEsp.load() && state.zone.valid) {
        double lx = 0.0, ly = 0.0;
        bool hasLocal = false;
        for (const auto& p : state.players) {
            if (p.self && p.hasRoot) { lx = p.root.x; ly = p.root.y; hasLocal = true; break; }
        }
        if (!hasLocal && state.camera.valid) { lx = state.camera.location.x; ly = state.camera.location.y; hasLocal = true; }
        const nf::ZoneView zv = nf::zoneView(state.zone, lx, ly, hasLocal);
        const std::string ztext = nf::zoneChipText(zv, gSet.distanceUnit.load());
        if (!ztext.empty()) {
            const ImVec2 zs = widgets::textSize(theme::smallFont, 14.f, ztext.c_str());
            const float zw = zs.x + 40.f, zh = 26.f;
            const ImVec2 at4(narrow ? 10.f : 18.f, nextY);
            const bool nextWarn = zv.hasNext && !zv.nextInside; // 1.75: outside the next circle
            const ImVec4 zc = (!zv.inside || nextWarn) ? theme::warning
                : (zv.shrinking ? theme::accentBright() : theme::info);
            draw->AddRectFilled(at4, ImVec2(at4.x + zw, at4.y + zh), theme::col(ImVec4(zc.x, zc.y, zc.z, 0.16f)), zh * 0.5f);
            draw->AddRect(at4, ImVec2(at4.x + zw, at4.y + zh), theme::col(ImVec4(zc.x, zc.y, zc.z, 0.50f)), zh * 0.5f, 0, 1.f);
            widgets::drawIcon(draw, ImVec2(at4.x + 16.f, at4.y + zh * 0.5f), 2, zc, 0.68f);
            widgets::text(draw, theme::smallFont, 14.f, ImVec2(at4.x + 29.f, at4.y + (zh - zs.y) * 0.5f),
                theme::textColor, ztext.c_str());
            nextY += zh + 6.f;
        }
    }

    // 1.5: hotkey hint strip at the bottom left, built from the live binds.
    const std::string kMenu = keyName(gSet.menuKey.load());
    const std::string kPanic = keyName(gSet.panicKey.load());
    const std::string kEsp = keyName(gSet.espToggleKey.load());
    const std::string kAimbot = keyName(gSet.aimBotToggleKey.load());
    const std::string kAim = keyName(gSet.aimKey.load());
    const std::vector<std::pair<std::string, std::string>> pairs = {
        { "menu", kMenu }, { "panic", kPanic }, { "esp", kEsp },
        { "aim", kAimbot }, { "aim key", kAim }
    };
    if (narrow) {
        const float zeroW = ImGui::CalcTextSize("000000").x / 6.f;
        const size_t maxChars = static_cast<size_t>(std::max(10.f, (hudDsp.x - 28.f) / std::max(1.f, zeroW)));
        const std::string shownKeys = nf::hudKeyLine(pairs, maxChars);
        const float narrowRadar = gSet.radar.load() ? gSet.radarSize.load() : 0.f;
        const ImVec2 keyPos(10.f, hudDsp.y - 26.f - (narrowRadar > 0.f ? narrowRadar + 8.f : 0.f));
        const float keysW = ImGui::CalcTextSize(shownKeys.c_str()).x;
        draw->AddRectFilled(ImVec2(keyPos.x - 8.f, keyPos.y - 4.f),
            ImVec2(std::min(hudDsp.x - 2.f, keyPos.x + keysW + 8.f), keyPos.y + 20.f),
            IM_COL32(0, 0, 0, 130), 4.f);
        if (!shownKeys.empty()) draw->AddText(keyPos, IM_COL32(225, 228, 235, 210), shownKeys.c_str());
    } else {
        const float labelPx = 12.f, keyH = 20.f, gap = 6.f, pairGap = 14.f, padX = 10.f;
        float totalW = padX * 2.f;
        for (size_t i = 0; i < pairs.size(); ++i) {
            totalW += widgets::textSize(theme::tinyFont, labelPx, pairs[i].first.c_str()).x + gap
                + widgets::textSize(theme::tinyFont, 12.f, pairs[i].second.c_str()).x + 14.f;
            if (i + 1 < pairs.size()) totalW += pairGap;
        }
        const float stripH = 30.f;
        // 1.67: keep the strip clear of the radar in the bottom-left corner.
        const float radarW = gSet.radar.load() ? gSet.radarSize.load() : 0.f;
        const ImVec2 origin(radarW > 0.f ? 24.f + radarW + 16.f : 18.f, hudDsp.y - stripH - 14.f);
        draw->AddRectFilled(ImVec2(origin.x + 1.f, origin.y + 2.f),
            ImVec2(origin.x + totalW + 1.f, origin.y + stripH + 2.f), IM_COL32(0, 0, 0, 70), 8.f);
        draw->AddRectFilled(origin, ImVec2(origin.x + totalW, origin.y + stripH),
            IM_COL32(10, 12, 16, 185), 8.f);
        draw->AddRect(origin, ImVec2(origin.x + totalW, origin.y + stripH),
            theme::col(theme::strokeColor, 0.9f), 8.f, 0, 1.f);
        float x = origin.x + padX;
        const float cy = origin.y + stripH * 0.5f;
        for (size_t i = 0; i < pairs.size(); ++i) {
            const ImVec2 ls = widgets::textSize(theme::tinyFont, labelPx, pairs[i].first.c_str());
            widgets::text(draw, theme::tinyFont, labelPx, ImVec2(x, cy - ls.y * 0.5f),
                theme::mutedText, pairs[i].first.c_str());
            x += ls.x + gap;
            x += widgets::keycap(draw, ImVec2(x, cy - keyH * 0.5f), pairs[i].second.c_str(), keyH);
            x += 14.f + (i + 1 < pairs.size() ? pairGap : 0.f);
        }
    }
    drawSelfHudCard(draw, hudDsp, narrow, state); // 1.90: own vitals and ammo
}
namespace {

// Skeleton joints in BoneSlot order: head, neck, spine, pelvis, arms, legs.
constexpr int kSkeletonLinks[][2] = {
    { nf::kBoneHead, nf::kBoneNeck },
    { nf::kBoneNeck, nf::kBoneSpine },
    { nf::kBoneSpine, nf::kBonePelvis },
    { nf::kBoneNeck, nf::kBoneUpperArmL },
    { nf::kBoneUpperArmL, nf::kBoneLowerArmL },
    { nf::kBoneLowerArmL, nf::kBoneHandL },
    { nf::kBoneNeck, nf::kBoneUpperArmR },
    { nf::kBoneUpperArmR, nf::kBoneLowerArmR },
    { nf::kBoneLowerArmR, nf::kBoneHandR },
    { nf::kBonePelvis, nf::kBoneThighL },
    { nf::kBoneThighL, nf::kBoneCalfL },
    { nf::kBoneCalfL, nf::kBoneFootL },
    { nf::kBonePelvis, nf::kBoneThighR },
    { nf::kBoneThighR, nf::kBoneCalfR },
    { nf::kBoneCalfR, nf::kBoneFootR },
};
constexpr int kSkeletonLinkCount = static_cast<int>(sizeof(kSkeletonLinks) / sizeof(kSkeletonLinks[0]));

// 1.67: shared box drawing for the overlay and the menu preview. A dark
// underlay keeps the box readable over bright sky or snow; the locked target
// gets gold corner brackets that breathe unless reduced motion is on.
void drawEspBox(ImDrawList* draw, const ImVec2& min, const ImVec2& max, int style, ImU32 color,
    float fillAlpha, float cornerRadius, float thickness, bool locked, float pulse)
{
    const float w = max.x - min.x, h = max.y - min.y;
    const ImU32 outline = IM_COL32(0, 0, 0, 95);
    if (style == 2) {
        const ImU32 fill = (color & 0x00FFFFFFu) | (static_cast<unsigned>(fillAlpha) << 24);
        draw->AddRectFilled(min, max, fill, 0.f);
    }
    if (style == 0 || style == 2) {
        draw->AddRect(min, max, outline, cornerRadius, 0, thickness + 2.2f);
        draw->AddRect(min, max, color, cornerRadius, 0, thickness);
    } else if (style == 1) {
        const float arm = std::max(4.f, std::min(w, h) * 0.28f);
        const ImVec2 segs[8][2] = {
            { min, ImVec2(min.x + arm, min.y) },
            { min, ImVec2(min.x, min.y + arm) },
            { ImVec2(max.x - arm, min.y), ImVec2(max.x, min.y) },
            { ImVec2(max.x, min.y), ImVec2(max.x, min.y + arm) },
            { ImVec2(min.x, max.y), ImVec2(min.x + arm, max.y) },
            { ImVec2(min.x, max.y - arm), ImVec2(min.x, max.y) },
            { ImVec2(max.x - arm, max.y), max },
            { ImVec2(max.x, max.y - arm), max },
        };
        for (const auto& seg : segs) draw->AddLine(seg[0], seg[1], outline, thickness + 2.2f);
        for (const auto& seg : segs) draw->AddLine(seg[0], seg[1], color, thickness);
    } else if (style >= 4) {
        const int n = nf::boxOutlinePointCount(style);
        if (n >= 3) {
            ImVec2 pts[32];
            for (int i = 0; i != n; ++i) {
                float px = min.x, py = min.y;
                nf::boxOutlinePoint(style, min.x, min.y, max.x, max.y, i, px, py);
                pts[i] = ImVec2(px, py);
            }
            draw->AddPolyline(pts, n, outline, ImDrawFlags_Closed, thickness + 2.2f);
            draw->AddPolyline(pts, n, color, ImDrawFlags_Closed, thickness);
        }
    }
    if (locked) {
        const float arm = std::max(6.f, std::min(w, h) * 0.22f);
        const ImU32 gold = IM_COL32(255, 205, 70, static_cast<int>(200.f + 55.f * pulse));
        const float t = 2.4f;
        if (style >= 4) {
            const int n = nf::boxOutlinePointCount(style);
            if (n >= 3) {
                ImVec2 pts[32];
                for (int i = 0; i != n; ++i) {
                    float px = min.x, py = min.y;
                    nf::boxOutlinePoint(style, min.x, min.y, max.x, max.y, i, px, py);
                    pts[i] = ImVec2(px, py);
                }
                draw->AddPolyline(pts, n, gold, ImDrawFlags_Closed, t);
            }
            return;
        }
        draw->AddLine(min, ImVec2(min.x + arm, min.y), gold, t);
        draw->AddLine(min, ImVec2(min.x, min.y + arm), gold, t);
        draw->AddLine(ImVec2(max.x - arm, min.y), ImVec2(max.x, min.y), gold, t);
        draw->AddLine(ImVec2(max.x, min.y), ImVec2(max.x, min.y + arm), gold, t);
        draw->AddLine(ImVec2(min.x, max.y), ImVec2(min.x + arm, max.y), gold, t);
        draw->AddLine(ImVec2(min.x, max.y - arm), ImVec2(min.x, max.y), gold, t);
        draw->AddLine(ImVec2(max.x - arm, max.y), max, gold, t);
        draw->AddLine(ImVec2(max.x, max.y - arm), max, gold, t);
    }
}

// 1.67: skeleton lines with a dark underlay and small joint dots. 1.85: style
// picks lines, joints or both.
void drawEspSkeleton(ImDrawList* draw, const ImVec2* points, const bool* ok, ImU32 color,
    float width, int style)
{
    const bool lines = style != 1;
    const bool joints = style != 0;
    if (lines) {
        for (int i = 0; i < kSkeletonLinkCount; ++i) {
            if (ok[kSkeletonLinks[i][0]] && ok[kSkeletonLinks[i][1]])
                draw->AddLine(points[kSkeletonLinks[i][0]], points[kSkeletonLinks[i][1]],
                    IM_COL32(0, 0, 0, 100), width + 2.0f);
        }
        for (int i = 0; i < kSkeletonLinkCount; ++i) {
            if (ok[kSkeletonLinks[i][0]] && ok[kSkeletonLinks[i][1]])
                draw->AddLine(points[kSkeletonLinks[i][0]], points[kSkeletonLinks[i][1]], color, width);
        }
    }
    if (joints) {
        static const int kJoints[] = { nf::kBoneHead, nf::kBoneNeck, nf::kBoneSpine, nf::kBonePelvis,
            nf::kBoneHandL, nf::kBoneHandR, nf::kBoneFootL, nf::kBoneFootR };
        for (int slot : kJoints) {
            if (!ok[slot]) continue;
            draw->AddCircleFilled(points[slot], 2.6f, IM_COL32(0, 0, 0, 140), 10);
            draw->AddCircleFilled(points[slot], 1.7f, color, 10);
        }
    }
}

// 1.83: head marker shapes drawn at the projected head point. 1.85: + diamond,
// triangle and X.
void drawHeadMarker(ImDrawList* draw, const ImVec2& at, int style, float outerR, ImU32 color)
{
    const float r = nf::headMarkerSizeClamp(outerR);
    const ImU32 dark = IM_COL32(0, 0, 0, 160);
    const float outW = 2.6f + (r - 3.4f) * 0.3f;
    const float inW = 1.5f + (r - 3.4f) * 0.2f;
    if (style == 1) {
        draw->AddCircle(at, r, dark, 20, outW);
        draw->AddCircle(at, r, color, 20, inW);
    } else if (style == 2) {
        const float arm = r * 1.5f;
        draw->AddLine(ImVec2(at.x - arm, at.y), ImVec2(at.x + arm, at.y), dark, outW);
        draw->AddLine(ImVec2(at.x, at.y - arm), ImVec2(at.x, at.y + arm), dark, outW);
        draw->AddLine(ImVec2(at.x - arm, at.y), ImVec2(at.x + arm, at.y), color, inW);
        draw->AddLine(ImVec2(at.x, at.y - arm), ImVec2(at.x, at.y + arm), color, inW);
    } else if (style == 3) {
        const float half = r * 0.9f;
        const ImVec2 a(at.x - half, at.y - half), b(at.x + half, at.y + half);
        draw->AddRect(a, b, dark, 1.f, 0, outW);
        draw->AddRect(a, b, color, 1.f, 0, inW);
    } else if (style == 4) {
        const ImVec2 pts[4] = { ImVec2(at.x, at.y - r * 1.2f), ImVec2(at.x + r, at.y),
            ImVec2(at.x, at.y + r * 1.2f), ImVec2(at.x - r, at.y) };
        draw->AddPolyline(pts, 4, dark, ImDrawFlags_Closed, outW);
        draw->AddPolyline(pts, 4, color, ImDrawFlags_Closed, inW);
    } else if (style == 5) {
        const ImVec2 pts[3] = { ImVec2(at.x, at.y - r * 1.15f), ImVec2(at.x + r * 1.05f, at.y + r * 0.85f),
            ImVec2(at.x - r * 1.05f, at.y + r * 0.85f) };
        draw->AddPolyline(pts, 3, dark, ImDrawFlags_Closed, outW);
        draw->AddPolyline(pts, 3, color, ImDrawFlags_Closed, inW);
    } else if (style == 6) {
        const float d = r * 0.95f;
        draw->AddLine(ImVec2(at.x - d, at.y - d), ImVec2(at.x + d, at.y + d), dark, outW);
        draw->AddLine(ImVec2(at.x - d, at.y + d), ImVec2(at.x + d, at.y - d), dark, outW);
        draw->AddLine(ImVec2(at.x - d, at.y - d), ImVec2(at.x + d, at.y + d), color, inW);
        draw->AddLine(ImVec2(at.x - d, at.y + d), ImVec2(at.x + d, at.y - d), color, inW);
    } else {
        draw->AddCircleFilled(at, r, dark, 14);
        draw->AddCircleFilled(at, r * 0.65f, color, 14);
    }
}

// 1.71: vertical health / shield / overshield bars beside the box. Health is
// closest to the box, then shield, then overshield. Missing offsets or a
// disabled toggle skip that bar. 1.83: optional right side and four segments.
void drawVitalsBars(ImDrawList* draw, float left, float right, float top, float bottom,
    const nf::Player& p, float alpha)
{
    if (!(bottom - top >= 10.f)) return;
    const bool showHealth = gSet.healthBar.load() && p.hasHealth;
    const bool showShield = gSet.shieldBar.load() && p.hasShield;
    const bool showOver = gSet.overshieldBar.load() && p.hasOvershield;
    if (nf::vitalsBarCount(showHealth, showShield, showOver) == 0) return;
    const bool rightSide = gSet.vitalsRight.load();
    const bool segmented = gSet.vitalsSegmented.load();
    const float barW = 4.f, gap = 2.f, pad = 5.f;
    const float h = bottom - top;
    const int segments = segmented ? nf::vitalsBarSegmentCount(h) : 1;
    float x = rightSide ? right + pad : left - pad - barW;
    const auto bar = [&](float fraction, int r, int g, int b) {
        draw->AddRectFilled(ImVec2(x - 1.f, top - 1.f), ImVec2(x + barW + 1.f, bottom + 1.f),
            IM_COL32(0, 0, 0, 150), 1.f);
        const float fill = nf::barFillHeight(h, fraction);
        if (fill >= 0.01f) {
            const ImU32 col = scaleColorAlpha(IM_COL32(r, g, b, 240), alpha);
            if (segments == 1) {
                draw->AddRectFilled(ImVec2(x, bottom - fill), ImVec2(x + barW, bottom), col, 1.f);
            } else {
                const float segGap = h >= 40.f ? 2.f : 1.f;
                const float segH = (h - segGap * static_cast<float>(segments - 1)) / static_cast<float>(segments);
                for (int s = 0; s != segments; ++s) {
                    const float segBottom = bottom - static_cast<float>(s) * (segH + segGap);
                    const float segTop = segBottom - segH;
                    const float cut = std::max(segTop, bottom - fill);
                    if (!(cut >= segBottom))
                        draw->AddRectFilled(ImVec2(x, cut), ImVec2(x + barW, segBottom), col, 0.5f);
                }
            }
        }
        if (rightSide) x += barW + gap;
        else x -= barW + gap;
    };
    if (showHealth) {
        const float f = nf::normalizeBar(p.health, p.maxHealth);
        int r = 0, g = 0, b = 0;
        nf::healthBarColor(f, r, g, b);
        bar(f, r, g, b);
    }
    if (showShield) bar(nf::normalizeBar(p.shield, p.maxShield), 90, 170, 255);
    if (showOver) bar(nf::normalizeBar(p.overshield, p.maxOvershield), 180, 120, 255);
}

} // namespace

void drawEsp()
{
    if (!gSet.esp.load() || gPanic.load() || !snapshotReady()) return;

    const State st = copyState();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const int width = static_cast<int>(display.x);
    const int height = static_cast<int>(display.y);
    if (width < 2 || height < 2 || !st.camera.valid) return;

    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const float cx = display.x * 0.5f;
    const float cy = display.y * 0.5f;
    const uintptr_t target = gAimTarget.load();
    const int myTeam = findLocalTeam(st);
    localTeamCache = myTeam;
    const bool reduceMotion = gSet.reduceMotion.load();

    if (gSet.aimbot.load() && gSet.fovCircle.load()) {
        // 1.28: the ring breathes while a target is locked (fovPulse toggle).
        const float pulse = (gSet.fovPulse.load() && !reduceMotion)
            ? nf::fovPulseScale(ImGui::GetTime(), target != 0) : 1.f;
        const float radius = currentAimFov(st) * pulse; // 1.79: match the weapon profile
        if (gSet.fovFill.load()) // 1.79: faint fill inside the FOV circle
            draw->AddCircleFilled(ImVec2(cx, cy), radius, IM_COL32(255, 200, 60, 16), 64);
        const int fovStyle = gSet.fovCircleStyle.load();
        if (fovStyle == 1) {
            // 1.38: dashed ring — every other arc segment drawn.
            const int segs = nf::fovDashSegments(radius);
            const float dash = 6.2831853f / static_cast<float>(segs);
            for (int s = 0; s < segs; s += 2) {
                const float a0 = static_cast<float>(s) * dash - 1.5707963f; // start at 12 o'clock
                const float a1 = a0 + dash;
                draw->PathArcTo(ImVec2(cx, cy), radius, a0, a1, 6);
                draw->PathStroke(IM_COL32(0, 0, 0, 70), 0, 3.2f);
                draw->PathArcTo(ImVec2(cx, cy), radius, a0, a1, 6);
                draw->PathStroke(IM_COL32(255, 200, 60, 70), 0, 1.4f);
            }
        } else if (fovStyle == 2 || fovStyle == 3) {
            // 1.86: gradient ring or RGB rotating ring.
            const int segs = 64;
            const float time = reduceMotion ? 0.f : static_cast<float>(ImGui::GetTime());
            draw->AddCircle(ImVec2(cx, cy), radius, IM_COL32(0, 0, 0, 70), 64, 3.2f);
            for (int s = 0; s != segs; ++s) {
                const float a0 = static_cast<float>(s) * 6.2831853f / static_cast<float>(segs);
                const float a1 = static_cast<float>(s + 1) * 6.2831853f / static_cast<float>(segs);
                float hue = static_cast<float>(s) / static_cast<float>(segs);
                if (fovStyle == 3) hue = std::fmod(hue + time * 0.15f, 1.f);
                const ImU32 col = static_cast<ImU32>(ImColor::HSV(hue, 0.75f, 1.f, 0.55f));
                draw->AddLine(ImVec2(cx + std::cos(a0) * radius, cy + std::sin(a0) * radius),
                    ImVec2(cx + std::cos(a1) * radius, cy + std::sin(a1) * radius), col, 1.6f);
            }
        } else {
            draw->AddCircle(ImVec2(cx, cy), radius, IM_COL32(0, 0, 0, 70), 64, 3.2f);
            draw->AddCircle(ImVec2(cx, cy), radius, IM_COL32(255, 200, 60, 70), 64, 1.4f);
        }
        if (gSet.deadzoneCircle.load() && gSet.aimDeadzone.load() > 0.f) { // 1.79
            const float dz = gSet.aimDeadzone.load();
            draw->AddCircle(ImVec2(cx, cy), dz, IM_COL32(0, 0, 0, 80), 32, 2.4f);
            draw->AddCircle(ImVec2(cx, cy), dz, IM_COL32(235, 235, 235, 90), 32, 1.f);
        }
        draw->AddCircleFilled(ImVec2(cx, cy), 3.4f, IM_COL32(0, 0, 0, 110));
        draw->AddCircleFilled(ImVec2(cx, cy), 2.f, IM_COL32(255, 200, 60, 200));
    }
    // 1.81: target line from the crosshair to the locked target head.
    if (gSet.targetLine.load() && target != 0 && st.camera.valid) {
        for (const auto& p : st.players) {
            if (p.self || p.pawn != target || !p.hasHead) continue;
            float tx = 0.f, ty = 0.f;
            const bool onScreen = nf::worldToScreen(st.camera, p.head, width, height, tx, ty)
                && tx > 0.f && ty > 0.f && static_cast<float>(width) > tx && static_cast<float>(height) > ty;
            const nf::TargetLine line = nf::targetLineTo(cx, cy, tx, ty, true, onScreen);
            if (line.visible) {
                draw->AddLine(ImVec2(line.x0, line.y0), ImVec2(line.x1, line.y1), IM_COL32(0, 0, 0, 110), 3.2f);
                draw->AddLine(ImVec2(line.x0, line.y0), ImVec2(line.x1, line.y1), IM_COL32(255, 200, 60, 180), 1.6f);
                draw->AddCircleFilled(ImVec2(line.x1, line.y1), 3.f, IM_COL32(0, 0, 0, 140), 12);
                draw->AddCircleFilled(ImVec2(line.x1, line.y1), 2.f, IM_COL32(255, 200, 60, 220), 12);
            }
            break;
        }
    }

    // 1.28: hit marker — a small X at the crosshair for ~180 ms after each
    // trigger fire. gameplay.cpp stamps GetTickCount64 ms in gHitMarkerAtMs;
    // the ms-based window needs no clock bridge between the two threads.
    if (gSet.hitMarker.load()
        && nf::hitMarkerVisible(static_cast<unsigned long long>(GetTickCount64()),
            gHitMarkerAtMs.load(), static_cast<unsigned>(nf::hitMarkerWindowClamp(gSet.hitMarkerMs.load())))) { // 1.89: duration
        ImDrawList* hdraw = ImGui::GetBackgroundDrawList();
        const float r = nf::hitMarkerRadius(gSet.hitMarkerSize.load()); // 1.87
        const float gap = 2.5f;
        const int hmStyle = gSet.hitMarkerStyle.load(); // 1.87
        // 1.43: the marker tints toward gold as the streak grows.
        const int streak = gHitStreak.load();
        const ImU32 hc = static_cast<ImU32>(nf::hitStreakColor(streak)); // 1.43
        if (hmStyle == 2) {
            hdraw->AddCircle(ImVec2(cx, cy), gap + r, IM_COL32(0, 0, 0, 120), 24, 4.2f);
            hdraw->AddCircle(ImVec2(cx, cy), gap + r, hc, 24, 2.f);
        } else {
            nf::HitMarkerSeg segs[4];
            const int segCount = nf::hitMarkerSegments(hmStyle, r, gap, segs);
            for (int i = 0; i < segCount; ++i)
                hdraw->AddLine(ImVec2(cx + segs[i].x1, cy + segs[i].y1), ImVec2(cx + segs[i].x2, cy + segs[i].y2), IM_COL32(0, 0, 0, 120), 4.2f);
            for (int i = 0; i < segCount; ++i)
                hdraw->AddLine(ImVec2(cx + segs[i].x1, cy + segs[i].y1), ImVec2(cx + segs[i].x2, cy + segs[i].y2), hc, 2.f);
        }
        if (gSet.hitStreak.load() && streak >= 2) { // 1.43: chain count
            char sbuf[16]{};
            std::snprintf(sbuf, sizeof(sbuf), "x%d", streak);
            const ImVec2 tsz = widgets::textSize(theme::smallFont, 14.f, sbuf);
            widgets::text(hdraw, theme::smallFont, 14.f,
                ImVec2(cx - tsz.x * 0.5f + 1.f, cy + gap + r + 4.f), IM_COL32(0, 0, 0, 170), sbuf);
            widgets::text(hdraw, theme::smallFont, 14.f,
                ImVec2(cx - tsz.x * 0.5f, cy + gap + r + 3.f), hc, sbuf);
        }
    }
    // 1.9: FOV arrows: for each player not on screen, a small triangle on the
    // FOV circle pointing at their bearing (classic external-cheat indicator).
    if (gSet.fovArrows.load() && gSet.aimbot.load() && st.camera.valid) {
        // 1.69: same yaw basis as worldToScreen (yaw 0 = +X, +Y = right).
        const float yawDeg = static_cast<float>(st.camera.angles.y);
        const float aimFovNow = currentAimFov(st); // 1.79: match the weapon profile
        const float ringRadius = nf::fovArrowRadiusFor(gSet.fovArrowRadius.load(), aimFovNow); // 1.81
        const float arrowSize = std::max(2.f, gSet.fovArrowSize.load());
        for (const auto& p : st.players) {
            if (!visiblePlayer(p, myTeam) || !p.hasHead || !p.hasRoot) continue;
            float hx2 = 0.f, hy2 = 0.f;
            const bool onScreen = nf::worldToScreen(st.camera, p.head, width, height, hx2, hy2)
                && hx2 > 0.f && hy2 > 0.f && hx2 < width && hy2 < height;
            if (onScreen) continue;
            const nf::Vec3 delta = p.head - st.camera.location;
            float lateral = 0.f, fwd = 0.f;
            nf::groundLocal(static_cast<float>(delta.x), static_cast<float>(delta.y), yawDeg, lateral, fwd);
            const nf::FovArrow arrow = nf::fovArrow(lateral / 100.f, fwd / 100.f, cx, cy, ringRadius);
            if (!arrow.visible) continue;
            const float a = arrow.angle;
            const float tipX = arrow.x + std::cos(a) * arrowSize;
            const float tipY = arrow.y + std::sin(a) * arrowSize;
            const float bx = arrow.x - std::cos(a) * (arrowSize * 3.f / 7.f);
            const float by = arrow.y - std::sin(a) * (arrowSize * 3.f / 7.f);
            const float px = -std::sin(a) * (arrowSize * 4.f / 7.f), py = std::cos(a) * (arrowSize * 4.f / 7.f);
            const ImU32 col = scaleColorAlpha(
                nf::applyKnockedTint(teamColor(p.team), p.dbno, gSet.knockedTintOn.load()), // 1.90: knocked arrows lean orange
                nf::visibilityAlpha(p.visible, gSet.dimHidden.load()));
            const ImVec2 tip(tipX, tipY), wingL(bx + px, by + py), wingR(bx - px, by - py);
            const int arrowStyle = gSet.fovArrowStyle.load(); // 1.84
            if (arrowStyle == 1) {
                draw->AddLine(tip, wingL, IM_COL32(0, 0, 0, 150), 4.4f);
                draw->AddLine(tip, wingR, IM_COL32(0, 0, 0, 150), 4.4f);
                draw->AddLine(tip, wingL, col, 2.0f);
                draw->AddLine(tip, wingR, col, 2.0f);
            } else if (arrowStyle == 2) {
                const ImVec2 tri[3] = { tip, wingL, wingR };
                draw->AddPolyline(tri, 3, IM_COL32(0, 0, 0, 190), ImDrawFlags_Closed, 3.4f);
                draw->AddPolyline(tri, 3, col, ImDrawFlags_Closed, 1.8f);
            } else {
                const ImVec2 tri[3] = { tip, wingL, wingR };
                draw->AddPolyline(tri, 3, IM_COL32(0, 0, 0, 150), ImDrawFlags_Closed, 3.0f);
                draw->AddTriangleFilled(tip, wingL, wingR, col);
            }
            if (gSet.fovArrowDistance.load()) { // 1.81: distance next to each off-screen arrow
                const std::string dl = nf::distanceLabel(p.distance, gSet.distanceUnit.load(), true); // 1.86
                const ImVec2 ds = widgets::textSize(theme::tinyFont, 12.f, dl.c_str());
                const ImVec2 dp(arrow.x + std::cos(a) * (arrowSize + 5.f) - ds.x * 0.5f,
                    arrow.y + std::sin(a) * (arrowSize + 5.f) - ds.y * 0.5f);
                widgets::text(draw, theme::tinyFont, 12.f, ImVec2(dp.x + 1.f, dp.y + 1.f), IM_COL32(0, 0, 0, 190), dl.c_str());
                widgets::text(draw, theme::tinyFont, 12.f, dp, col, dl.c_str());
            }
        }
    }

    const bool zeroDecrypt = gSet.zeroDecrypt.load();
    for (size_t pi = 0; pi < st.players.size(); ++pi) {
        const auto& p = st.players[pi];
        if (!visiblePlayer(p, myTeam) || !p.hasHead || !p.hasRoot) continue;

        float hx = 0.f, hy = 0.f, rx = 0.f, ry = 0.f;
        if (!nf::worldToScreen(st.camera, p.head, width, height, hx, hy)) continue;
        if (!nf::worldToScreen(st.camera, p.root, width, height, rx, ry)) continue;

        // 1.4: use the feet point when the foot bones are readable so the box
        // covers legs too; the pelvis is only the fallback (computeBox).
        bool hasFeet = false;
        float fx = 0.f, fy = 0.f;
        for (int slot : { nf::kBoneFootL, nf::kBoneFootR }) {
            if (!p.hasBone[slot]) continue;
            float sx2 = 0.f, sy2 = 0.f;
            if (nf::worldToScreen(st.camera, p.bones[slot], width, height, sx2, sy2)) {
                fx = sx2;
                fy = hasFeet ? std::max(fy, sy2) : sy2;
                hasFeet = true;
            }
        }
        const nf::ScreenBox box = nf::computeBox(hx, hy, rx, ry, hasFeet, fx, fy);
        const float top = box.top;
        const float bottom = box.bottom;
        const float boxHeight = box.height();
        if (boxHeight < 6.f || boxHeight > height * 1.5f) continue;
        const float boxWidth = box.width();
        const float left = box.left;

        const bool locked = target != 0 && p.pawn == target;
        // 1.26: distance fade — the locked target keeps full alpha so the aim
        // never loses its highlight; everything else eases down near max range.
        const float distFade = locked ? 1.f : nf::distanceFadeAlpha(p.distance, gSet.maxDistance.load());
        // 1.69: dim players the visibility check marks as hidden. Locked stays full.
        const float visA = locked ? 1.f : nf::visibilityAlpha(p.visible, gSet.dimHidden.load());
        ImU32 color = locked ? IM_COL32(255, 205, 70, 255) : teamColor(p.team);
        // 1.44: knocked players read orange.
        if (!locked && p.dbno) color = nf::applyKnockedTint(color, true, gSet.knockedTintOn.load()); // 1.90: shared knocked tint
        color = scaleColorAlpha(color, distFade * visA);

        // 1.4: ESP parity pack. Box style (full / corner / filled / 3D) and
        // badges (BOT, KNOCKED) so the overlay carries the same information as
        // the popular external references.
        const int style = gSet.boxStyle.load(); // 0 full, 1 corners, 2 filled, 3 3D (1.24)
        const float pulse = reduceMotion ? 0.5f : (0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.f));
        const float boxLine = nf::boxThicknessClamp(gSet.boxThickness.load()); // 1.82
        const float nearBonus = nf::nearEmphasisBonus(p.distance, gSet.nearEmphasis.load(), gSet.nearRange.load()); // 1.84
        if (gSet.box.load() && style == 3) {
            // 1.24: 3D box — project the eight world corners and draw the 12
            // edges. Same corner bit order as nf::box3DCorners: 1 = +x, 2 = +y,
            // 4 = top.
            const nf::Box3D b3 = nf::box3DCorners(p.root, p.head, 35.0);
            ImVec2 sc[8];
            int projOk = 0;
            for (int i = 0; i < 8; ++i)
                if (nf::worldToScreen(st.camera, b3.c[i], width, height, sc[i].x, sc[i].y)) projOk |= 1 << i;
            if (projOk == 0xFF) { // one unreadable corner would tear the cage
                static const int kEdges[12][2] = { {0,1},{2,3},{4,5},{6,7}, {0,2},{1,3},{4,6},{5,7}, {0,4},{1,5},{2,6},{3,7} };
                const float thick = boxLine + nearBonus + (locked ? 0.6f : 0.f);
                for (const auto& e : kEdges)
                    draw->AddLine(sc[e[0]], sc[e[1]], IM_COL32(0, 0, 0, 95), thick + 2.2f);
                for (const auto& e : kEdges)
                    draw->AddLine(sc[e[0]], sc[e[1]], color, thick);
            }
        }
        if (gSet.box.load() && style != 3) {
            // 1.37: fill opacity from the percent slider (0 pct = outline only).
            const int fillA = nf::boxFillAlpha(gSet.boxFillPct.load());
            const float cornerR = nf::boxCornerRadius(static_cast<float>(gSet.boxRadiusPx.load()),
                boxWidth, bottom - top); // 1.38
            drawEspBox(draw, ImVec2(left, top), ImVec2(left + boxWidth, bottom), style, color,
                static_cast<float>(fillA), cornerR, boxLine + nearBonus + (locked ? 0.6f : 0.f), locked, pulse);
        }
        // 1.71: health, shield and overshield bars left of the box.
        drawVitalsBars(draw, left, left + boxWidth, top, bottom, p, distFade * visA);

        if (gSet.badges.load() && (p.bot || p.dbno)) {
            const char* badge = p.dbno ? "KNOCKED" : "BOT";
            const ImVec2 size = widgets::textSize(theme::tinyFont, 12.f, badge);
            const ImVec2 at(left + boxWidth * 0.5f - size.x * 0.5f, top - size.y - (gSet.names.load() ? 20.f : 2.f));
            const ImU32 badgeColor = scaleColorAlpha(p.dbno ? IM_COL32(255, 160, 80, 240) : IM_COL32(176, 184, 200, 230), visA);
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(at.x + 1.f, at.y + 1.f), IM_COL32(0, 0, 0, 190), badge);
            widgets::text(draw, theme::tinyFont, 12.f, at, badgeColor, badge);
        }

        if (gSet.skeleton.load() && nf::skeletonRangeAllows(p.distance, gSet.skeletonRange.load())) {
            ImVec2 points[nf::kBoneSlots];
            bool ok[nf::kBoneSlots]{};
            for (int slot = 0; slot < nf::kBoneSlots; ++slot) {
                if (!p.hasBone[slot]) continue;
                ok[slot] = nf::worldToScreen(st.camera, p.bones[slot], width, height,
                    points[slot].x, points[slot].y);
            }
            // 1.36: width percent + color mode (team / accent / white).
            ImU32 skelColor = color;
            if (gSet.skeletonColorMode.load() == 1) skelColor = scaleColorAlpha(IM_COL32(255, 200, 60, 235), visA);
            else if (gSet.skeletonColorMode.load() == 2) skelColor = scaleColorAlpha(IM_COL32(240, 240, 240, 235), visA);
            const float skelW = nf::skeletonLineWidth(gSet.skeletonWidthPct.load())
                * nf::nearEmphasisWidthScale(p.distance, gSet.nearEmphasis.load(), gSet.nearRange.load()); // 1.84
            drawEspSkeleton(draw, points, ok, skelColor, skelW, gSet.skeletonStyle.load());
        }

        if (gSet.snaplines.load() && !(gSet.snaplineVisibleOnly.load() && !p.visible)) {
            // 1.27: anchor styles — 0 bottom-centre, 1 bottom-left corner, 2 top-centre, 3 crosshair.
            ImVec2 from(cx, display.y);
            const int slStyle = gSet.snaplineStyle.load();
            if (slStyle == 1) from = ImVec2(0.f, display.y);
            else if (slStyle == 2) from = ImVec2(display.x * 0.5f, 0.f);
            else if (slStyle == 3) from = ImVec2(display.x * 0.5f, display.y * 0.5f);
            // 1.83: endpoint on the feet, box middle or head.
            ImVec2 to(rx, bottom);
            const int slEnd = gSet.snaplineEnd.load();
            if (slEnd == 1) to = ImVec2(rx, (top + bottom) * 0.5f);
            else if (slEnd == 2) to = ImVec2(hx, hy);
            const float slW = static_cast<float>(nf::snaplineWidthClamp(gSet.snaplineWidth.load())); // 1.49
            draw->AddLine(from, to, IM_COL32(0, 0, 0, 90), slW + 2.0f);
            draw->AddLine(from, to, color, slW);
        }

        if (gSet.names.load()) {
            // 1.16: names are resolved by the read worker; render never decrypts.
            const std::string label = nf::namePlaceholder(p.name, static_cast<int>(pi), zeroDecrypt);
            if (!label.empty()) {
                const ImVec2 textSize = widgets::textSize(theme::smallFont, 14.f, label.c_str());
                // 1.41: clamp inside the screen, optional soft pill behind.
                const float nx = nf::clampCenteredTextX(rx, textSize.x, display.x, 6.f);
                const float ny = top - textSize.y - 3.f;
                if (gSet.textPill.load()) {
                    float pr[4];
                    nf::textPillBounds(nx, ny, textSize.x, textSize.y, 3.f, pr);
                    draw->AddRectFilled(ImVec2(pr[0], pr[1]), ImVec2(pr[2], pr[3]),
                        IM_COL32(0, 0, 0, 140), 4.f);
                }
                widgets::text(draw, theme::smallFont, 14.f, ImVec2(nx, ny + 1.f), IM_COL32(0, 0, 0, 190), label.c_str());
                widgets::text(draw, theme::smallFont, 14.f, ImVec2(nx, ny), color, label.c_str());
            }
        }

        if (gSet.showPlatform.load() || gSet.showKills.load() || gSet.showWeapon.load()
            || gSet.showAmmo.load() || gSet.showState.load() || gSet.showLevel.load()
            || gSet.showTeam.load() || gSet.showVitalsText.load()) { // 1.80: team ID / 1.81: health numbers
            // 1.73: compact info line above the name: platform, kills, weapon.
            std::string info = nf::playerInfoText(p.platform, p.hasPlatform, p.kills, p.hasKills,
                p.weapon, p.hasWeapon, gSet.showPlatform.load(), gSet.showKills.load(), gSet.showWeapon.load(),
                p.ammo, p.hasAmmo, p.reloading, gSet.showAmmo.load(),
                p.level, p.hasLevel, gSet.showLevel.load(),
                p.team, true, gSet.showTeam.load()); // 1.80: team ID
            const std::string vitals = nf::playerVitalsText(p.hasHealth, p.health,
                p.hasShield, p.shield, gSet.showVitalsText.load()); // 1.81: health numbers
            if (!vitals.empty()) {
                if (!info.empty()) info += " \u00b7 ";
                info += vitals;
            }
            const std::string state = nf::playerStateText(p.crouched, p.sliding, p.targeting,
                p.skydiving, p.parachute, gSet.showState.load(), p.driving, p.inStorm, p.redeploy, p.jetpack,
                p.talking, p.rebooting); // 1.75 / 1.76 / 1.77 / 1.78
            if (!state.empty()) {
                if (!info.empty()) info += " \u00b7 ";
                info += state;
            }
            if (!info.empty()) {
                const ImVec2 isz = widgets::textSize(theme::tinyFont, 12.f, info.c_str());
                const float ix = nf::clampCenteredTextX(rx, isz.x, display.x, 6.f);
                float iy = top - isz.y - 3.f;
                if (gSet.names.load()) iy -= 19.f;
                if (gSet.badges.load() && (p.bot || p.dbno)) iy -= 15.f;
                if (gSet.textPill.load()) {
                    float pr[4];
                    nf::textPillBounds(ix, iy, isz.x, isz.y, 2.f, pr);
                    draw->AddRectFilled(ImVec2(pr[0], pr[1]), ImVec2(pr[2], pr[3]), IM_COL32(0, 0, 0, 120), 3.f);
                }
                widgets::text(draw, theme::tinyFont, 12.f, ImVec2(ix, iy + 1.f), IM_COL32(0, 0, 0, 190), info.c_str());
                widgets::text(draw, theme::tinyFont, 12.f, ImVec2(ix, iy), color, info.c_str());
            }
        }

        if (gSet.distance.load()) {
            const std::string text = nf::distanceLabel(p.distance, gSet.distanceUnit.load()); // 1.86
            const ImVec2 textSize = widgets::textSize(theme::tinyFont, 12.f, text.c_str());
            const float dx = nf::clampCenteredTextX(rx, textSize.x, display.x, 6.f); // 1.41
            if (gSet.textPill.load()) {
                float pr[4];
                nf::textPillBounds(dx, bottom + 3.f, textSize.x, textSize.y, 2.f, pr);
                draw->AddRectFilled(ImVec2(pr[0], pr[1]), ImVec2(pr[2], pr[3]), IM_COL32(0, 0, 0, 120), 3.f);
            }
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(dx, bottom + 4.f), IM_COL32(0, 0, 0, 190), text.c_str());
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(dx, bottom + 3.f), color, text.c_str());
        }

        if (gSet.headDot.load()) {
            drawHeadMarker(draw, ImVec2(hx, hy), gSet.headShape.load(), gSet.headSize.load(), color); // 1.83
        }

        if (locked) {
            const float ringR = 5.f + 1.2f * pulse;
            draw->AddCircle(ImVec2(hx, hy), ringR + 1.4f, IM_COL32(0, 0, 0, 130), 14, 2.6f);
            draw->AddCircle(ImVec2(hx, hy), ringR, IM_COL32(255, 205, 70, 235), 14, 1.6f);
        }
    }
}

// 1.77: container color by kind.
ImU32 containerColor(nf::ContainerKind kind, int rarity)
{
    switch (kind) {
    case nf::ContainerKind::Chest: {
        int r = 0, g = 0, b = 0;
        nf::rarityColor(rarity > 0 ? rarity : 4, r, g, b);
        return IM_COL32(r, g, b, 235);
    }
    case nf::ContainerKind::AmmoBox: return IM_COL32(120, 220, 255, 235);
    case nf::ContainerKind::Llama: return IM_COL32(255, 205, 70, 235);
    case nf::ContainerKind::SupplyDrop: return IM_COL32(255, 120, 90, 235);
    case nf::ContainerKind::Vehicle: return IM_COL32(120, 180, 255, 235);
    case nf::ContainerKind::Vending: return IM_COL32(255, 190, 90, 235);
    case nf::ContainerKind::Campfire: return IM_COL32(255, 150, 70, 235);
    case nf::ContainerKind::NitroBarrel: return IM_COL32(255, 95, 130, 235);
    case nf::ContainerKind::Zipline: return IM_COL32(120, 235, 220, 235);
    default: return IM_COL32(210, 210, 210, 235);
    }
}

// 1.77: chests, ammo boxes, llamas, supply drops and vehicles.
void drawContainers(ImDrawList* draw, const State& st, int width, int height)
{
    if (!gSet.containerEsp.load() || st.containers.empty() || !st.camera.valid) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const nf::ContainerFilter filter = containerFilterFromSettings();
    const bool showDist = gSet.containerDistance.load();
    for (const auto& item : st.containers) {
        if (!filter.passes(item.kind, item.distance)) continue;
        if (!nf::passesDistanceFilter(item.distance, gSet.minDistance.load())) continue;
        float sx = 0.f, sy = 0.f;
        if (!nf::worldToScreen(st.camera, item.location, width, height, sx, sy)) continue;
        if (!nf::lootInFov(sx, sy, display.x * 0.5f, display.y * 0.5f,
                gSet.lootFovRadius.load(), gSet.lootFov.load())) continue; // 1.81: loot FOV
        if (sx < -40.f || sy < -40.f || sx > display.x + 40.f || sy > display.y + 40.f) continue;
        const ImU32 col = containerColor(item.kind, item.rarity);
        std::string label = item.label.empty() ? "Container" : item.label;
        if (item.occupied) label += " (occupied)";
        if (showDist) label += " " + nf::distanceLabel(item.distance, gSet.distanceUnit.load(), true); // 1.86
        const ImVec2 ts = widgets::textSize(theme::tinyFont, 12.f, label.c_str());
        const float d = 4.0f;
        const ImVec2 pts[4] = { ImVec2(sx, sy - d), ImVec2(sx + d, sy), ImVec2(sx, sy + d), ImVec2(sx - d, sy) };
        draw->AddConvexPolyFilled(pts, 4, IM_COL32(0, 0, 0, 150));
        const float d2 = d - 1.2f;
        const ImVec2 pts2[4] = { ImVec2(sx, sy - d2), ImVec2(sx + d2, sy), ImVec2(sx, sy + d2), ImVec2(sx - d2, sy) };
        draw->AddConvexPolyFilled(pts2, 4, col);
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(sx + 9.f, sy - ts.y * 0.5f + 1.f), IM_COL32(0, 0, 0, 190), label.c_str());
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(sx + 8.f, sy - ts.y * 0.5f), col, label.c_str());
    }
}

// 1.11: world loot ESP: draw non-player loot actors (names + rarity color) when
// the loot toggle is on and the world walk produced items. 1.77: containers too.
void drawLoot()
{
    if (!gSet.esp.load() || gPanic.load() || !snapshotReady()) return;
    if (!gSet.lootEsp.load() && !gSet.containerEsp.load()) return;
    const State st = copyState();
    if (!st.camera.valid) return;
    if (battleModeOn(st)) return; // 1.79: hide loot and containers during fights
    if (nf::adsHideActive(gSet.lootAdsHide.load(), selfTargeting(st))) return; // 1.80
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const int width = static_cast<int>(display.x);
    const int height = static_cast<int>(display.y);
    if (width < 2 || height < 2) return;
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const float centerX = display.x * 0.5f;
    const float centerY = display.y * 0.5f;
    const bool lootFovOn = gSet.lootFov.load();
    const float lootFovRadius = gSet.lootFovRadius.load();
    if (gSet.lootEsp.load() && lootFovOn && gSet.lootFovCircle.load() && lootFovRadius > 0.f) {
        draw->AddCircle(ImVec2(centerX, centerY), lootFovRadius, IM_COL32(0, 0, 0, 80), 64, 3.0f);
        draw->AddCircle(ImVec2(centerX, centerY), lootFovRadius, IM_COL32(120, 220, 255, 80), 64, 1.4f);
    }
    if (gSet.lootEsp.load() && !st.loot.empty()) {
        const bool showLootDist = gSet.lootDistance.load();
        const nf::LootFilter lootFilter = lootFilterFromSettings(&st);
        for (const auto& item : st.loot) {
            // 1.69 / 1.73 / 1.76 / 1.77: rarity, range, category, weapon and ammo filters.
            if (!lootFilter.passes(item.name, item.rarity, item.distance)) continue;
            if (!nf::passesDistanceFilter(item.distance, gSet.minDistance.load())) continue;
            float sx = 0.f, sy = 0.f;
            if (!nf::worldToScreen(st.camera, item.location, width, height, sx, sy)) continue;
            if (!nf::lootInFov(sx, sy, centerX, centerY, lootFovRadius, lootFovOn)) continue; // 1.81: loot FOV
            if (sx < -40.f || sy < -40.f || sx > display.x + 40.f || sy > display.y + 40.f) continue;
            int r = 0, g = 0, b = 0;
            nf::rarityColor(item.rarity, r, g, b);
            const ImU32 col = IM_COL32(r, g, b, 230);
            const float dotR = std::max(1.5f, gSet.lootDotSize.load()); // 1.81: dot size
            draw->AddCircleFilled(ImVec2(sx, sy), dotR, col);
            draw->AddCircle(ImVec2(sx, sy), dotR + 2.f, IM_COL32(0, 0, 0, 130), 12, 1.f);
            if (gSet.lootDotMode.load()) continue; // 1.81: dot mode hides labels
            const std::string label = nf::lootLabel(item.name, 22, item.distance, showLootDist, gSet.distanceUnit.load()); // 1.86
            const ImVec2 ts = widgets::textSize(theme::tinyFont, 12.f, label.c_str());
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(sx + 9.f, sy - ts.y * 0.5f + 1.f), IM_COL32(0, 0, 0, 190), label.c_str());
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(sx + 8.f, sy - ts.y * 0.5f), col, label.c_str());
        }
    }
    drawContainers(draw, st, width, height);
}

namespace {

// 1.67: radar renderer shared by the overlay and the Radar page preview.
// Rings, crosshair ticks, a rotating sweep wedge, blip outlines and a range
// label make the map readable at a glance; reduced motion pins the sweep.
void drawRadarAt(ImDrawList* draw, const ImVec2& center, float radius, float range,
    const State& st, bool preview)
{
    const nf::Vec3 origin = [&]() {
        for (const auto& p : st.players)
            if (p.self && p.hasRoot) return p.root;
        return st.camera.location;
    }();
    const float yawDeg = static_cast<float>(st.camera.angles.y);
    const bool northUp = gSet.radarNorthUp.load();
    const int myTeam = findLocalTeam(st);
    localTeamCache = myTeam;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const bool reduceMotion = gSet.reduceMotion.load();
    const int backdropOpacity = gSet.radarOpacity.load();
    const float blipScale = nf::radarBlipScale(gSet.radarBlipPct.load());
    int blipStyle = gSet.radarBlipStyle.load();
    if (!nf::radarBlipStyleValid(blipStyle)) blipStyle = 0;
    const bool borderOnly = gSet.radarBorderOnly.load(); // 1.86
    const int shape = gSet.radarShape.load() == 1 ? 1 : 0; // 1.89: 0 circle, 1 square
    const bool square = shape == 1;
    const ImVec2 rMin(center.x - radius, center.y - radius);
    const ImVec2 rMax(center.x + radius, center.y + radius);

    // Backdrop: dark disc or rounded square with a soft inner gradient.
    if (!borderOnly) {
        if (square) {
            draw->AddRectFilled(ImVec2(rMin.x - 2.f, rMin.y - 2.f), ImVec2(rMax.x + 2.f, rMax.y + 2.f),
                IM_COL32(0, 0, 0, nf::radarBackdropAlpha(70, backdropOpacity)), 14.f);
            draw->AddRectFilled(rMin, rMax, IM_COL32(8, 10, 14, nf::radarBackdropAlpha(178, backdropOpacity)), 12.f);
            const float inner = radius * 0.72f;
            draw->AddRectFilled(ImVec2(center.x - inner, center.y - inner), ImVec2(center.x + inner, center.y + inner),
                IM_COL32(20, 24, 32, nf::radarBackdropAlpha(90, backdropOpacity)), 10.f);
        } else {
            draw->AddCircleFilled(center, radius + 2.f, IM_COL32(0, 0, 0, nf::radarBackdropAlpha(70, backdropOpacity)), 64);
            draw->AddCircleFilled(center, radius, IM_COL32(8, 10, 14, nf::radarBackdropAlpha(178, backdropOpacity)), 64);
            draw->AddCircleFilled(center, radius * 0.72f, IM_COL32(20, 24, 32, nf::radarBackdropAlpha(90, backdropOpacity)), 48);
        }
    }

    // 1.46: threat ring — nearest visible enemy in range reddens the border.
    bool enemyInRange = false;
    double threatDist = -1.0;
    for (const auto& p : st.players) {
        if (!visiblePlayer(p, myTeam) || !p.hasRoot) continue;
        if (p.distance >= 0 && (threatDist < 0 || p.distance < threatDist)) {
            threatDist = p.distance;
            enemyInRange = true;
        }
    }
    const ImU32 ringCol = static_cast<ImU32>(nf::radarThreatColor(
        gSet.radarThreatOn.load(), enemyInRange,
        static_cast<float>(threatDist), range));
    if (square) draw->AddRect(rMin, rMax, ringCol, 12.f, 0, 1.6f);
    else draw->AddCircle(center, radius, ringCol, 64, 1.6f);
    if (gSet.radarRings.load()) { // 1.86: optional inner range rings
        if (square) { // 1.89
            for (int i = 0; i < 3; ++i) {
                const float f = i == 0 ? 0.75f : (i == 1 ? 0.5f : 0.25f);
                const float s = radius * f;
                const int alpha = i == 0 ? 26 : (i == 1 ? 34 : 20);
                draw->AddRect(ImVec2(center.x - s, center.y - s), ImVec2(center.x + s, center.y + s),
                    IM_COL32(235, 235, 235, alpha), 6.f, 0, 1.f);
            }
        } else {
            draw->AddCircle(center, radius * 0.75f, IM_COL32(235, 235, 235, 26), 64, 1.f);
            draw->AddCircle(center, radius * 0.5f, IM_COL32(235, 235, 235, 34), 64, 1.f);
            draw->AddCircle(center, radius * 0.25f, IM_COL32(235, 235, 235, 20), 48, 1.f);
        }
    }
    // 1.78: optional grid lines clipped to the radar shape.
    if (gSet.radarGrid.load() && radius >= 30.f) {
        for (int i = -3; i <= 3; ++i) {
            if (i == 0) continue;
            const float f = static_cast<float>(i) * 0.25f;
            const float half = square ? radius : nf::radarGridSpan(f) * radius; // 1.89
            const float x = center.x + f * radius;
            const float y = center.y + f * radius;
            draw->AddLine(ImVec2(x, center.y - half), ImVec2(x, center.y + half), IM_COL32(235, 235, 235, 20), 1.f);
            draw->AddLine(ImVec2(center.x - half, y), ImVec2(center.x + half, y), IM_COL32(235, 235, 235, 20), 1.f);
        }
    }
    // Crosshair ticks at the four cardinal points.
    for (int i = 0; i < 4; ++i) {
        const float a = static_cast<float>(i) * 1.5707963f;
        const nf::RadarPoint p0 = nf::radarEdgePoint(a, radius - 5.f, square); // 1.89
        const nf::RadarPoint p1 = nf::radarEdgePoint(a, radius, square);
        draw->AddLine(ImVec2(center.x + p0.x, center.y + p0.y),
            ImVec2(center.x + p1.x, center.y + p1.y),
            IM_COL32(235, 235, 235, 80), 1.2f);
    }

    // 1.69: compass ring. N is world +X (north), E is +Y (east). In camera-up
    // mode the ring turns with the yaw; in north-up mode it stays fixed.
    if (gSet.radarCompass.load() && radius >= 36.f) {
        const float baseDeg = northUp ? 0.f : -yawDeg;
        for (int i = 0; i < 8; ++i) {
            const float a = (static_cast<float>(i) * 45.f + baseDeg) * 3.14159265f / 180.f;
            const float inner = (i % 2 == 0) ? radius - 6.f : radius - 4.f;
            const nf::RadarPoint p0 = nf::radarEdgePoint(a, inner, square); // 1.89
            const nf::RadarPoint p1 = nf::radarEdgePoint(a, radius, square);
            draw->AddLine(ImVec2(center.x + p0.x, center.y + p0.y),
                ImVec2(center.x + p1.x, center.y + p1.y),
                IM_COL32(235, 235, 235, (i % 2 == 0) ? 95 : 45), 1.f);
        }
        static const char* kCardinals[] = { "N", "E", "S", "W" };
        for (int i = 0; i < 4; ++i) {
            const float a = nf::radarCompassAngle(i, yawDeg, northUp);
            const ImVec2 ts = widgets::textSize(theme::tinyFont, 11.f, kCardinals[i]);
            const nf::RadarPoint off = nf::radarEdgePoint(a, radius - 15.f, square); // 1.89
            const ImVec2 lp(center.x + off.x - ts.x * 0.5f,
                center.y + off.y - ts.y * 0.5f);
            widgets::text(draw, theme::tinyFont, 11.f, ImVec2(lp.x + 1.f, lp.y + 1.f), IM_COL32(0, 0, 0, 180), kCardinals[i]);
            widgets::text(draw, theme::tinyFont, 11.f, lp, i == 0 ? theme::accentBright() : theme::mutedText, kCardinals[i]);
        }
    }

    // Sweep wedge: a 50-degree trail behind the rotating scan line.
    if (!reduceMotion) {
        const float sweep = nf::radarSweepAngle(static_cast<float>(ImGui::GetTime()), false);
        if (square) { // 1.89: scan line across the square with a faint trail
            const nf::RadarPoint tip = nf::radarEdgePoint(sweep, radius, true);
            const nf::RadarPoint trail = nf::radarEdgePoint(sweep - 0.5f, radius, true);
            draw->AddLine(center, ImVec2(center.x + trail.x, center.y + trail.y), IM_COL32(120, 190, 255, 22), 2.4f);
            draw->AddLine(center, ImVec2(center.x + tip.x, center.y + tip.y), IM_COL32(140, 205, 255, 95), 1.2f);
        } else {
            const int segs = 10;
            const float span = 0.9f;
            for (int i = 0; i < segs; ++i) {
                const float a0 = sweep - span * (static_cast<float>(i + 1) / static_cast<float>(segs));
                const float a1 = sweep - span * (static_cast<float>(i) / static_cast<float>(segs));
                const int alpha = 4 + (22 * (segs - i)) / segs;
                const ImVec2 p0(center.x + std::sin(a0) * radius, center.y - std::cos(a0) * radius);
                const ImVec2 p1(center.x + std::sin(a1) * radius, center.y - std::cos(a1) * radius);
                draw->AddTriangleFilled(center, p0, p1, IM_COL32(120, 190, 255, alpha));
            }
            const ImVec2 tip(center.x + std::sin(sweep) * radius, center.y - std::cos(sweep) * radius);
            draw->AddLine(center, tip, IM_COL32(140, 205, 255, 90), 1.2f);
        }
    }

    if (gSet.radarCone.load() && st.camera.valid) {
        const float aspect = display.y > 1.f ? display.x / display.y : 1.6f;
        const float halfY = st.camera.fov * 0.5f * 3.14159265f / 180.f;
        float halfAngle = std::atan(std::tan(halfY) * aspect);
        if (halfAngle > 1.5f) halfAngle = 1.5f;
        if (halfAngle < 0.1f) halfAngle = 0.1f;
        // 1.69: in north-up mode the cone turns with the camera yaw.
        const float centerA = northUp ? yawDeg * 3.14159265f / 180.f : 0.f;
        const float aL = centerA - halfAngle;
        const float aR = centerA + halfAngle;
        const float coneLen = radius * nf::radarConeLengthScale(gSet.radarConeLength.load()); // 1.86
        const ImVec2 leftEdge(center.x + std::sin(aL) * coneLen, center.y - std::cos(aL) * coneLen);
        const ImVec2 rightEdge(center.x + std::sin(aR) * coneLen, center.y - std::cos(aR) * coneLen);
        draw->AddTriangleFilled(center, leftEdge, rightEdge, IM_COL32(120, 190, 255, 30));
        draw->AddLine(center, leftEdge, IM_COL32(120, 190, 255, 100), 1.f);
        draw->AddLine(center, rightEdge, IM_COL32(120, 190, 255, 100), 1.f);
    }

    // 1.17: nearest drawn enemy gets the pulse ring; pre-pass so the ring does
    // not depend on draw order. Visual only, no extra memory reads.
    size_t nearestIdx = st.players.size();
    double nearestDist = -1.0;
    for (size_t i = 0; i < st.players.size(); ++i) {
        const auto& p = st.players[i];
        if (!visiblePlayer(p, myTeam) || !p.hasRoot) continue;
        if (nearestDist < 0.0 || p.distance < nearestDist) {
            nearestDist = p.distance;
            nearestIdx = i;
        }
    }
    // 1.35: motion trails — one ring per tracked enemy, fed every radar frame.
    // Render-thread only (radar is drawn from the render loop), no locks.
    // 1.71: keep the overlay and the Radar page preview in separate maps so
    // the preview no longer clears the overlay trails every frame.
    static std::unordered_map<uintptr_t, nf::RadarTrail> gTrailsOverlay;
    static std::unordered_map<uintptr_t, nf::RadarTrail> gTrailsPreview;
    auto& gTrails = preview ? gTrailsPreview : gTrailsOverlay;
    if (gSet.radarTrails.load()) {
        const unsigned long long nowMs = GetTickCount64();
        for (size_t i = 0; i < st.players.size(); ++i) {
            const auto& p = st.players[i];
            if (!visiblePlayer(p, myTeam) || !p.hasRoot) continue;
            gTrails[p.pawn].push(static_cast<float>(p.root.x), static_cast<float>(p.root.y),
                static_cast<float>(p.root.z), nowMs);
        }
        // drop trails for pawns that left the snapshot; bounded, rare churn
        if (gTrails.size() > 64) gTrails.clear();
        for (auto it = gTrails.begin(); it != gTrails.end();) {
            bool present = false;
            for (const auto& p : st.players) if (p.pawn == it->first) { present = true; break; }
            if (!present) it = gTrails.erase(it); else ++it;
        }
    } else {
        gTrails.clear();
    }

    // 1.74: storm circles — current safe zone and next circle, clipped to the disc.
    if (gSet.stormEsp.load() && st.zone.valid) {
        const nf::ZoneView zv = nf::zoneView(st.zone, origin.x, origin.y, true);
        const auto drawZoneCircle = [&](double cx, double cy, float radiusM, ImU32 col, float thick, bool dashed) {
            const nf::ZoneRadarCircle c = nf::zoneRadarCircle(
                static_cast<float>(cx - origin.x), static_cast<float>(cy - origin.y), radiusM, yawDeg, range, northUp);
            if (!c.visible) return;
            const float px = center.x + c.x * radius;
            const float py = center.y - c.y * radius;
            const float pr = c.r * radius;
            const int segs = 72;
            const float clip = radius - 1.5f;
            for (int i = 0; i < segs; ++i) {
                if (dashed && (i % 2) != 0) continue;
                const float a0 = static_cast<float>(i) * 6.2831853f / static_cast<float>(segs);
                const float a1 = static_cast<float>(i + 1) * 6.2831853f / static_cast<float>(segs);
                const ImVec2 p0(px + std::cos(a0) * pr, py + std::sin(a0) * pr);
                const ImVec2 p1(px + std::cos(a1) * pr, py + std::sin(a1) * pr);
                bool out0 = false, out1 = false;
                if (square) { // 1.89: clip zone circles to the square rim
                    out0 = std::fabs(p0.x - center.x) > clip || std::fabs(p0.y - center.y) > clip;
                    out1 = std::fabs(p1.x - center.x) > clip || std::fabs(p1.y - center.y) > clip;
                } else {
                    const float d0 = std::sqrt((p0.x - center.x) * (p0.x - center.x) + (p0.y - center.y) * (p0.y - center.y));
                    const float d1 = std::sqrt((p1.x - center.x) * (p1.x - center.x) + (p1.y - center.y) * (p1.y - center.y));
                    out0 = d0 > clip;
                    out1 = d1 > clip;
                }
                if (out0 || out1) continue;
                draw->AddLine(p0, p1, col, thick);
            }
        };
        drawZoneCircle(st.zone.centerX, st.zone.centerY, zv.radiusM, IM_COL32(120, 200, 255, 190), 1.6f, false);
        if (zv.hasNext) {
            drawZoneCircle(st.zone.nextCenterX, st.zone.nextCenterY, zv.nextRadiusM, IM_COL32(110, 255, 180, 180), 1.3f, true);
            const nf::RadarBlip nb = nf::radarBlipWorld(
                static_cast<float>(st.zone.nextCenterX - origin.x), static_cast<float>(st.zone.nextCenterY - origin.y),
                yawDeg, range, northUp, shape); // 1.89: follow the radar shape
            const ImVec2 np(center.x + nb.x * radius, center.y - nb.y * radius);
            // 1.76: arrow from the player to the next circle when outside it.
            const nf::ZoneNextArrow arrow = nf::zoneNextArrow(zv,
                static_cast<float>(st.zone.nextCenterX - origin.x), static_cast<float>(st.zone.nextCenterY - origin.y),
                yawDeg, range, northUp, shape); // 1.89
            if (arrow.active) {
                const ImVec2 tip(center.x + arrow.x * radius, center.y - arrow.y * radius);
                const float dx = tip.x - center.x, dy = tip.y - center.y;
                const float len = std::sqrt(dx * dx + dy * dy);
                draw->AddLine(center, tip, IM_COL32(110, 255, 180, 150), 1.4f);
                if (len > 4.f) {
                    const float ux = dx / len, uy = dy / len;
                    const float ah = 7.f;
                    const float c = 0.5f, s = 0.866f;
                    const ImVec2 a1(tip.x - ux * ah * c - uy * ah * s, tip.y - uy * ah * c + ux * ah * s);
                    const ImVec2 a2(tip.x - ux * ah * c + uy * ah * s, tip.y - uy * ah * c - ux * ah * s);
                    draw->AddLine(tip, a1, IM_COL32(110, 255, 180, 230), 1.6f);
                    draw->AddLine(tip, a2, IM_COL32(110, 255, 180, 230), 1.6f);
                }
            }
            draw->AddCircleFilled(np, 2.4f, IM_COL32(0, 0, 0, 150), 10);
            draw->AddCircleFilled(np, 1.6f, IM_COL32(110, 255, 180, 230), 10);
        }
    }

    const bool battle = !preview && battleModeOn(st); // 1.79: hide extras during fights
    const bool adsHide = !preview && nf::adsHideActive(gSet.lootAdsHide.load(), selfTargeting(st)); // 1.80
    // 1.73: loot blips — small rarity-colored diamonds for nearby loot.
    if (!battle && !adsHide && gSet.radarLoot.load() && !st.loot.empty()) {
        const nf::LootFilter lootFilter = lootFilterFromSettings(&st);
        for (const auto& item : st.loot) {
            if (!lootFilter.passes(item.name, item.rarity, item.distance)) continue;
            if (!nf::passesDistanceFilter(item.distance, gSet.minDistance.load())) continue;
            const nf::Vec3 delta = item.location - origin;
            const nf::RadarBlip blip = nf::radarBlipWorld(
                static_cast<float>(delta.x), static_cast<float>(delta.y), yawDeg, range, northUp, shape); // 1.89
            if (blip.onEdge) continue;
            const ImVec2 at(center.x + blip.x * radius, center.y - blip.y * radius);
            int r = 0, g = 0, b = 0;
            nf::rarityColor(item.rarity, r, g, b);
            const float d = 2.6f;
            const ImVec2 pts[4] = { ImVec2(at.x, at.y - d), ImVec2(at.x + d, at.y),
                ImVec2(at.x, at.y + d), ImVec2(at.x - d, at.y) };
            draw->AddConvexPolyFilled(pts, 4, IM_COL32(0, 0, 0, 160));
            const float d2 = d - 0.9f;
            const ImVec2 pts2[4] = { ImVec2(at.x, at.y - d2), ImVec2(at.x + d2, at.y),
                ImVec2(at.x, at.y + d2), ImVec2(at.x - d2, at.y) };
            draw->AddConvexPolyFilled(pts2, 4, IM_COL32(r, g, b, 235));
        }
    }

    // 1.77: container blips — small squares for chests, ammo boxes, supply drops and vehicles.
    if (!battle && !adsHide && gSet.radarContainers.load() && !st.containers.empty()) {
        const nf::ContainerFilter filter = containerFilterFromSettings();
        for (const auto& item : st.containers) {
            if (!filter.passes(item.kind, item.distance)) continue;
            if (!nf::passesDistanceFilter(item.distance, gSet.minDistance.load())) continue;
            const nf::Vec3 delta = item.location - origin;
            const nf::RadarBlip blip = nf::radarBlipWorld(
                static_cast<float>(delta.x), static_cast<float>(delta.y), yawDeg, range, northUp, shape); // 1.89
            if (blip.onEdge) continue;
            const ImVec2 at(center.x + blip.x * radius, center.y - blip.y * radius);
            const ImU32 col = containerColor(item.kind, item.rarity);
            const float d = 2.8f;
            draw->AddRectFilled(ImVec2(at.x - d, at.y - d), ImVec2(at.x + d, at.y + d), IM_COL32(0, 0, 0, 160), 1.f);
            const float d2 = d - 1.0f;
            draw->AddRectFilled(ImVec2(at.x - d2, at.y - d2), ImVec2(at.x + d2, at.y + d2), col, 1.f);
        }
    }

    // 1.83: optional bearing lines from radar center to each player blip.
    if (gSet.radarBearing.load()) {
        for (const auto& p : st.players) {
            if (!visiblePlayer(p, myTeam) || !p.hasRoot) continue;
            const nf::Vec3 delta = p.root - origin;
            const nf::RadarBlip blip = nf::radarBlipWorld(
                static_cast<float>(delta.x), static_cast<float>(delta.y), yawDeg, range, northUp, shape); // 1.89
            const bool locked = gAimTarget.load() != 0 && p.pawn == gAimTarget.load();
            const ImVec2 at(center.x + blip.x * radius, center.y - blip.y * radius);
            const ImU32 lineCol = locked ? IM_COL32(255, 205, 70, 120)
                : ((nf::applyKnockedTint(teamColor(p.team), p.dbno, gSet.knockedTintOn.load()) & 0x00FFFFFFu) | 0x55000000u); // 1.90: knocked tint
            draw->AddLine(center, at, IM_COL32(0, 0, 0, 55), 2.0f);
            draw->AddLine(center, at, lineCol, 1.0f);
        }
    }

    const bool pulseOn = gSet.radarPulse.load();
    const float pulseT = static_cast<float>(ImGui::GetTime());
    const bool pulseActive = pulseOn && nf::radarPulseActive(pulseT);
    std::vector<ImVec4> labelRects; // 1.82: keep distance labels from stacking on top of each other

    for (size_t pi = 0; pi < st.players.size(); ++pi) {
        const auto& p = st.players[pi];
        if (!visiblePlayer(p, myTeam) || !p.hasRoot) continue;
        const nf::Vec3 delta = p.root - origin;
        // 1.69: same camera basis as worldToScreen, or fixed north-up.
        const nf::RadarBlip blip = nf::radarBlipWorld(
            static_cast<float>(delta.x), static_cast<float>(delta.y), yawDeg, range, northUp, shape); // 1.89

        const bool locked = gAimTarget.load() != 0 && p.pawn == gAimTarget.load();
        const ImVec2 at(center.x + blip.x * radius, center.y - blip.y * radius);

        // 1.35: fading trail dots old -> new (alpha 20 -> 90), skipping the
        // newest sample: the blip itself marks the current position.
        if (gSet.radarTrails.load()) {
            const auto it = gTrails.find(p.pawn);
            if (it != gTrails.end()) {
                const nf::RadarTrail& trail = it->second;
                for (int ti = 0; ti < trail.size - 1; ++ti) {
                    const nf::Vec3 tp{ trail.xAt(ti), trail.yAt(ti), trail.zAt(ti) };
                    const nf::Vec3 tDelta = tp - origin;
                    const nf::RadarBlip tb = nf::radarBlipWorld(
                        static_cast<float>(tDelta.x), static_cast<float>(tDelta.y), yawDeg, range, northUp, shape); // 1.89
                    const int alpha = nf::radarTrailAlpha(ti, trail.size);
                    draw->AddCircleFilled(ImVec2(center.x + tb.x * radius, center.y - tb.y * radius),
                        1.6f, IM_COL32(235, 235, 235, alpha), 8);
                }
            }
        }
        // 1.17: distance-scaled blip radius (5 px close -> 2 px at range).
        const float blipR = static_cast<float>(nf::radarBlipSize(p.distance, range, 3)) * blipScale;
        const float fade = locked ? 1.f : nf::radarBlipAlpha(gSet.radarFade.load(), p.distance, range); // 1.85
        // 1.82: optional distance label next to the blip.
        const auto drawDistLabel = [&]() {
            if (!gSet.radarDistance.load() || radius < 40.f) return;
            const std::string ds = nf::distanceLabel(p.distance, gSet.distanceUnit.load(), true); // 1.86
            const float fs = 10.5f;
            const ImVec2 ts = widgets::textSize(theme::tinyFont, fs, ds.c_str());
            const float outR = blipR + 2.5f;
            const ImVec2 cand[10] = {
                ImVec2(at.x + outR, at.y - ts.y * 0.5f),
                ImVec2(at.x - outR - ts.x, at.y - ts.y * 0.5f),
                ImVec2(at.x + outR, at.y - ts.y - 1.f),
                ImVec2(at.x - outR - ts.x, at.y - ts.y - 1.f),
                ImVec2(at.x + outR, at.y + 1.f),
                ImVec2(at.x - outR - ts.x, at.y + 1.f),
                ImVec2(at.x + 3.f, at.y - blipR - ts.y - 2.f),
                ImVec2(at.x - ts.x - 3.f, at.y - blipR - ts.y - 2.f),
                ImVec2(at.x + 3.f, at.y + blipR + 2.f),
                ImVec2(at.x - ts.x - 3.f, at.y + blipR + 2.f),
            };
            for (const ImVec2& c : cand) {
                const ImVec4 r(c.x - 1.f, c.y - 1.f, c.x + ts.x + 1.f, c.y + ts.y + 1.f);
                if (!(r.x >= center.x - radius + 1.f && r.z <= center.x + radius - 1.f
                        && r.y >= center.y - radius + 1.f && r.w <= center.y + radius - 1.f))
                    continue;
                bool clash = false;
                for (const ImVec4& q : labelRects)
                    if (!(r.x >= q.z || r.z <= q.x || r.y >= q.w || r.w <= q.y)) { clash = true; break; }
                if (clash) continue;
                labelRects.push_back(r);
                widgets::text(draw, theme::tinyFont, fs, ImVec2(c.x + 1.f, c.y + 1.f), IM_COL32(0, 0, 0, 220), ds.c_str());
                widgets::text(draw, theme::tinyFont, fs, c, IM_COL32(240, 240, 240, 235), ds.c_str());
                return;
            }
        };
        // 1.8: smart radar classifies a blip as on-screen, far (rim) or
        // off-camera (dim marker), matching the public external method.
        bool inViewNow = true;
        if (gSet.smartRadar.load() && st.camera.valid) {
            float sx = 0.f, sy = 0.f;
            if (nf::worldToScreen(st.camera, p.root, static_cast<int>(display.x), static_cast<int>(display.y), sx, sy)) {
                const float nx = (sx - display.x * 0.5f) / (display.x * 0.5f);
                const float ny = (sy - display.y * 0.5f) / (display.y * 0.5f);
                inViewNow = nf::smartRadarView(nx, ny).inView;
            } else {
                inViewNow = false;
            }
        }
        const int cls = nf::smartRadarClass(inViewNow, blip.onEdge, p.distance, gSet.maxDistance.load());
        if (cls == 2) {
            // Off camera: small dim marker so it does not read as close.
            draw->AddCircleFilled(at, (locked ? 3.4f : 2.6f) * blipScale, IM_COL32(0, 0, 0, 120), 10);
            draw->AddCircleFilled(at, (locked ? 2.6f : 1.9f) * blipScale,
                scaleColorAlpha(nf::applyKnockedTint(teamColor(p.team), p.dbno, gSet.knockedTintOn.load()) & 0x80FFFFFFu, fade), 10); // 1.90: knocked tint
            if (gSet.radarBlipOutline.load()) // 1.83
                draw->AddCircle(at, (locked ? 3.4f : 2.6f) * blipScale + 0.9f,
                    scaleColorAlpha(IM_COL32(255, 255, 255, 125), fade), 12, 1.f);
            drawDistLabel();
            continue;
        }
        if (pi == nearestIdx && (pulseActive || (pulseOn && reduceMotion))) {
            // 1.17: subtle pulsing ring around the nearest enemy blip.
            draw->AddCircle(at, blipR + 4.f * blipScale, IM_COL32(255, 205, 70, reduceMotion ? 90 : 140), 18, 1.5f);
        }
        if (locked) {
            // Locked target: a gold diamond with a dark outline reads differently
            // from the round team blips.
            const float d = blipR + 2.2f * blipScale;
            const ImVec2 pts[4] = { ImVec2(at.x, at.y - d), ImVec2(at.x + d, at.y),
                ImVec2(at.x, at.y + d), ImVec2(at.x - d, at.y) };
            draw->AddConvexPolyFilled(pts, 4, IM_COL32(0, 0, 0, 150));
            const float d2 = d - 1.4f * blipScale;
            const ImVec2 pts2[4] = { ImVec2(at.x, at.y - d2), ImVec2(at.x + d2, at.y),
                ImVec2(at.x, at.y + d2), ImVec2(at.x - d2, at.y) };
            draw->AddConvexPolyFilled(pts2, 4, IM_COL32(255, 205, 70, 255));
            drawDistLabel();
            continue;
        }
        const ImU32 blipCol = scaleColorAlpha(
            nf::applyKnockedTint(teamColor(p.team), p.dbno, gSet.knockedTintOn.load()), fade); // 1.90: knocked tint
        const auto drawBlipArrow = [&](float r) {
            float dx = at.x - center.x, dy = at.y - center.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            const float ux = len > 0.5f ? dx / len : 0.f;
            const float uy = len > 0.5f ? dy / len : -1.f;
            const float px = -uy, py = ux;
            const float tipLen = r + 6.0f;
            const float baseLen = r + 0.5f;
            const ImVec2 tip(at.x + ux * tipLen, at.y + uy * tipLen);
            const ImVec2 base(at.x + ux * baseLen, at.y + uy * baseLen);
            const float halfW = r * 0.85f + 1.5f;
            const ImVec2 left(base.x + px * halfW, base.y + py * halfW);
            const ImVec2 right(base.x - px * halfW, base.y - py * halfW);
            const float mx = (tip.x + left.x + right.x) / 3.f;
            const float my = (tip.y + left.y + right.y) / 3.f;
            const auto grow = [&](const ImVec2& p, float e) {
                const float vx = p.x - mx, vy = p.y - my;
                const float vl = std::sqrt(vx * vx + vy * vy);
                if (vl <= 0.001f) return p;
                return ImVec2(p.x + vx / vl * e, p.y + vy / vl * e);
            };
            draw->AddTriangleFilled(grow(tip, 1.6f), grow(left, 1.6f), grow(right, 1.6f), IM_COL32(0, 0, 0, 150));
            draw->AddTriangleFilled(tip, left, right, blipCol);
        };
        const bool drawDot = blipStyle == 0 || blipStyle == 2;
        const bool drawArrow = blipStyle == 1 || blipStyle == 2;
        if (blip.onEdge) {
            if (drawDot) {
                draw->AddCircleFilled(at, blipR + 1.4f, IM_COL32(0, 0, 0, 130), 12);
                draw->AddCircleFilled(at, blipR, blipCol, 12);
                if (gSet.radarBlipOutline.load()) // 1.83
                    draw->AddCircle(at, blipR + 2.f, scaleColorAlpha(IM_COL32(255, 255, 255, 200), fade), 12, 1.4f);
                else
                    draw->AddCircle(at, blipR + 2.f, scaleColorAlpha(IM_COL32(255, 255, 255, 110), fade), 12, 1.f);
            }
            if (drawArrow) drawBlipArrow(blipR);
        } else {
            if (drawDot) {
                draw->AddCircleFilled(at, blipR + 1.4f, IM_COL32(0, 0, 0, 130), 12);
                draw->AddCircleFilled(at, blipR, blipCol, 12);
                if (gSet.radarBlipOutline.load()) // 1.83
                    draw->AddCircle(at, blipR + 1.7f, scaleColorAlpha(IM_COL32(255, 255, 255, 180), fade), 14, 1.1f);
            }
            if (drawArrow) drawBlipArrow(blipR);
        }
        drawDistLabel();
    }

    // Player marker: white triangle with a dark outline. In north-up mode it
    // turns with the camera yaw.
    const float arrowA = nf::radarArrowAngle(yawDeg, northUp);
    const float arrowC = std::cos(arrowA), arrowS = std::sin(arrowA);
    const auto rotPt = [&](float x, float y) {
        return ImVec2(center.x + x * arrowC - y * arrowS, center.y + x * arrowS + y * arrowC);
    };
    const ImVec2 tri[3] = { rotPt(0.f, -8.f), rotPt(-5.5f, 5.f), rotPt(5.5f, 5.f) };
    const ImVec2 triBack[3] = { rotPt(0.f, -9.5f), rotPt(-7.f, 6.5f), rotPt(7.f, 6.5f) };
    draw->AddTriangleFilled(triBack[0], triBack[1], triBack[2], IM_COL32(0, 0, 0, 150));
    draw->AddTriangleFilled(tri[0], tri[1], tri[2], IM_COL32(255, 255, 255, 235));

    // Range label below the disc.
    if (!preview || radius >= 60.f) {
        const std::string label = nf::distanceLabel(range, gSet.distanceUnit.load()); // 1.86
        const ImVec2 ts = widgets::textSize(theme::tinyFont, 12.f, label.c_str());
        const ImVec2 lp(center.x - ts.x * 0.5f, center.y + radius + 3.f);
        draw->AddRectFilled(ImVec2(lp.x - 6.f, lp.y - 1.f), ImVec2(lp.x + ts.x + 6.f, lp.y + ts.y + 1.f),
            IM_COL32(8, 10, 14, 170), 6.f);
        widgets::text(draw, theme::tinyFont, 12.f, lp, theme::mutedText, label.c_str());
    }
}

} // namespace

void drawRadar()
{
    if (!gSet.radar.load() || gPanic.load() || !snapshotReady()) return;

    const State st = copyState();
    nf::Vec3 origin{};
    bool haveOrigin = false;
    for (const auto& p : st.players) {
        if (p.self && p.hasRoot) { origin = p.root; haveOrigin = true; break; }
    }
    if (!haveOrigin && st.camera.valid) { origin = st.camera.location; haveOrigin = true; }
    if (!haveOrigin) return;

    const float size = gSet.radarSize.load();
    const float range = gSet.radarRange.load() <= 0.f ? 100.f : gSet.radarRange.load();
    const float radius = size * 0.5f;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const nf::RadarCenter rc = nf::radarCenter(display.x, display.y, radius, gSet.radarCorner.load());
    const ImVec2 center(rc.x, rc.y);
    drawRadarAt(ImGui::GetBackgroundDrawList(), center, radius, range, st, false);
}

namespace {

// 1.67: synthetic player for the Visuals page live preview. Uses the current
// box style, fill, radius, skeleton, name, distance and head dot settings.
void drawEspPreviewPanel(ImDrawList* draw, const ImVec2& pos, float width)
{
    const float height = 156.f;
    const ImVec2 max(pos.x + width, pos.y + height);
    draw->AddRectFilledMultiColor(pos, max, IM_COL32(24, 28, 38, 235), IM_COL32(20, 24, 34, 235),
        IM_COL32(10, 12, 17, 240), IM_COL32(10, 12, 17, 240));
    draw->AddRect(pos, max, theme::col(theme::strokeColor), 10.f, 0, 1.f);
    for (float gx = pos.x + 24.f; gx < max.x; gx += 24.f)
        draw->AddLine(ImVec2(gx, pos.y + 1.f), ImVec2(gx, max.y - 1.f), IM_COL32(255, 255, 255, 7), 1.f);
    for (float gy = pos.y + 24.f; gy < max.y; gy += 24.f)
        draw->AddLine(ImVec2(pos.x + 1.f, gy), ImVec2(max.x - 1.f, gy), IM_COL32(255, 255, 255, 7), 1.f);
    widgets::text(draw, theme::tinyFont, 12.f, ImVec2(pos.x + 12.f, pos.y + 8.f), theme::mutedText, "LIVE PREVIEW");
    const char* caption = "box \u00b7 skeleton \u00b7 name \u00b7 distance \u00b7 vitals";
    const ImVec2 cw = widgets::textSize(theme::tinyFont, 12.f, caption);
    widgets::text(draw, theme::tinyFont, 12.f, ImVec2(max.x - cw.x - 12.f, pos.y + 8.f), theme::mutedText, caption);

    localTeamCache = 0;
    const float cx = pos.x + width * 0.5f;
    const float top = pos.y + 30.f, bottom = pos.y + 132.f;
    const float boxH = bottom - top, boxW = boxH * 0.45f;
    const ImVec2 bmin(cx - boxW * 0.5f, top), bmax(cx + boxW * 0.5f, bottom);
    const ImU32 color = teamColor(1);
    const int style = gSet.boxStyle.load();
    if (gSet.box.load()) {
        const float boxLine = nf::boxThicknessClamp(gSet.boxThickness.load()); // 1.82
        if (style == 3) {
            const float dx = boxW * 0.22f, dy = -boxH * 0.18f;
            const ImVec2 back(bmin.x + dx, bmin.y + dy), backR(bmax.x + dx, bmax.y + dy);
            const ImU32 edge = IM_COL32(0, 0, 0, 95);
            const float innerLine = std::max(0.6f, boxLine - 0.6f);
            draw->AddRect(bmin, bmax, edge, 0.f, 0, boxLine + 1.6f);
            draw->AddRect(back, backR, edge, 0.f, 0, boxLine + 1.2f);
            draw->AddLine(bmin, back, edge, boxLine + 1.2f);
            draw->AddLine(ImVec2(bmax.x, bmin.y), ImVec2(backR.x, back.y), edge, boxLine + 1.2f);
            draw->AddLine(ImVec2(bmin.x, bmax.y), ImVec2(back.x, backR.y), edge, boxLine + 1.2f);
            draw->AddLine(bmax, backR, edge, boxLine + 1.2f);
            draw->AddRect(bmin, bmax, color, 0.f, 0, boxLine);
            draw->AddRect(back, backR, (color & 0x00FFFFFFu) | (150u << 24), 0.f, 0, innerLine);
            draw->AddLine(bmin, back, color, innerLine);
            draw->AddLine(ImVec2(bmax.x, bmin.y), ImVec2(backR.x, back.y), color, innerLine);
            draw->AddLine(ImVec2(bmin.x, bmax.y), ImVec2(back.x, backR.y), color, innerLine);
            draw->AddLine(bmax, backR, color, innerLine);
        } else {
            const float cornerR = nf::boxCornerRadius(static_cast<float>(gSet.boxRadiusPx.load()), boxW, boxH);
            drawEspBox(draw, bmin, bmax, style, color,
                static_cast<float>(nf::boxFillAlpha(gSet.boxFillPct.load())), cornerR, boxLine, false, 0.5f);
        }
    }
    {
        // 1.71: sample vitals bars in the preview (75% health, 50% shield, 50% overshield).
        nf::Player sample;
        sample.hasHealth = true; sample.health = 75.f; sample.maxHealth = 100.f;
        sample.hasShield = true; sample.shield = 50.f; sample.maxShield = 100.f;
        sample.hasOvershield = true; sample.overshield = 25.f; sample.maxOvershield = 50.f;
        drawVitalsBars(draw, bmin.x, bmax.x, top, bottom, sample, 1.f);
    }
    if (gSet.skeleton.load() && nf::skeletonRangeAllows(42.0, gSet.skeletonRange.load())) {
        ImVec2 pts[nf::kBoneSlots];
        bool ok[nf::kBoneSlots]{};
        const float hx = cx, hy = top + boxH * 0.08f;
        const float neckY = top + boxH * 0.22f, spineY = top + boxH * 0.40f, pelvisY = top + boxH * 0.52f;
        const float shoulder = boxW * 0.34f, hand = boxW * 0.42f;
        const float kneeY = top + boxH * 0.76f, footY = bottom;
        auto set = [&](int slot, float x, float y) { pts[slot] = ImVec2(x, y); ok[slot] = true; };
        set(nf::kBoneHead, hx, hy);
        set(nf::kBoneNeck, hx, neckY);
        set(nf::kBoneSpine, hx, spineY);
        set(nf::kBonePelvis, hx, pelvisY);
        set(nf::kBoneUpperArmL, hx - shoulder, neckY + 4.f);
        set(nf::kBoneLowerArmL, hx - hand, spineY + 4.f);
        set(nf::kBoneHandL, hx - hand - 2.f, pelvisY);
        set(nf::kBoneUpperArmR, hx + shoulder, neckY + 4.f);
        set(nf::kBoneLowerArmR, hx + hand, spineY + 4.f);
        set(nf::kBoneHandR, hx + hand + 2.f, pelvisY);
        set(nf::kBoneThighL, hx - boxW * 0.16f, pelvisY + 4.f);
        set(nf::kBoneCalfL, hx - boxW * 0.16f, kneeY);
        set(nf::kBoneFootL, hx - boxW * 0.16f, footY);
        set(nf::kBoneThighR, hx + boxW * 0.16f, pelvisY + 4.f);
        set(nf::kBoneCalfR, hx + boxW * 0.16f, kneeY);
        set(nf::kBoneFootR, hx + boxW * 0.16f, footY);
        ImU32 skelColor = color;
        if (gSet.skeletonColorMode.load() == 1) skelColor = IM_COL32(255, 200, 60, 235);
        else if (gSet.skeletonColorMode.load() == 2) skelColor = IM_COL32(240, 240, 240, 235);
        drawEspSkeleton(draw, pts, ok, skelColor, nf::skeletonLineWidth(gSet.skeletonWidthPct.load()), gSet.skeletonStyle.load());
    }
    if (gSet.names.load()) {
        const char* name = "Ttv_SweatyBuilder";
        const ImVec2 ts = widgets::textSize(theme::smallFont, 14.f, name);
        const float nx = cx - ts.x * 0.5f, ny = top - ts.y - 3.f;
        if (gSet.textPill.load()) {
            float pr[4];
            nf::textPillBounds(nx, ny, ts.x, ts.y, 3.f, pr);
            draw->AddRectFilled(ImVec2(pr[0], pr[1]), ImVec2(pr[2], pr[3]), IM_COL32(0, 0, 0, 140), 4.f);
        }
        const ImVec4 textCol = ImGui::ColorConvertU32ToFloat4(color);
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(nx, ny + 1.f), ImVec4(0.f, 0.f, 0.f, 0.75f), name);
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(nx, ny), textCol, name);
    }
    {
        // 1.73: sample info line (platform, kills, held weapon) in the preview.
        std::string info = nf::playerInfoText("Windows", true, 5, true, "Assault_Rifle", true,
            gSet.showPlatform.load(), gSet.showKills.load(), gSet.showWeapon.load(),
            24, true, false, gSet.showAmmo.load(), 42, true, gSet.showLevel.load(),
            1, true, gSet.showTeam.load()); // 1.80: team ID
        const std::string vitals = nf::playerVitalsText(true, 75.f, true, 50.f,
            gSet.showVitalsText.load()); // 1.81: health numbers
        if (!vitals.empty()) {
            if (!info.empty()) info += " \u00b7 ";
            info += vitals;
        }
        const std::string state = nf::playerStateText(true, false, true, false, false,
            gSet.showState.load(), false, false, false, false, false, false); // 1.75 / 1.77 / 1.78
        if (!state.empty()) {
            if (!info.empty()) info += " \u00b7 ";
            info += state;
        }
        if (!info.empty()) {
            const ImVec2 isz = widgets::textSize(theme::tinyFont, 12.f, info.c_str());
            const float ix = cx - isz.x * 0.5f;
            const float iy = top - isz.y - (gSet.names.load() ? 22.f : 3.f);
            if (gSet.textPill.load()) {
                float pr[4];
                nf::textPillBounds(ix, iy, isz.x, isz.y, 2.f, pr);
                draw->AddRectFilled(ImVec2(pr[0], pr[1]), ImVec2(pr[2], pr[3]), IM_COL32(0, 0, 0, 120), 3.f);
            }
            const ImVec4 infoCol = ImGui::ColorConvertU32ToFloat4(color);
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(ix, iy + 1.f), ImVec4(0.f, 0.f, 0.f, 0.75f), info.c_str());
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(ix, iy), infoCol, info.c_str());
        }
    }
    if (gSet.distance.load()) {
        const std::string dist = nf::distanceLabel(42.0, gSet.distanceUnit.load()); // 1.86
        const ImVec2 ts = widgets::textSize(theme::tinyFont, 12.f, dist.c_str());
        const float dx = cx - ts.x * 0.5f, dy = bottom + 3.f;
        if (gSet.textPill.load()) {
            float pr[4];
            nf::textPillBounds(dx, dy, ts.x, ts.y, 2.f, pr);
            draw->AddRectFilled(ImVec2(pr[0], pr[1]), ImVec2(pr[2], pr[3]), IM_COL32(0, 0, 0, 120), 3.f);
        }
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(dx, dy + 1.f), ImVec4(0.f, 0.f, 0.f, 0.75f), dist.c_str());
        widgets::text(draw, theme::tinyFont, 12.f, ImVec2(dx, dy), ImGui::ColorConvertU32ToFloat4(color), dist.c_str());
    }
    if (gSet.headDot.load()) {
        const float hx = cx, hy = top + boxH * 0.08f;
        drawHeadMarker(draw, ImVec2(hx, hy), gSet.headShape.load(), gSet.headSize.load(), color); // 1.83
    }
}

// 1.67: radar preview state: live players when a match is running, otherwise
// a fixed ring of blips so the Radar page still shows what the settings do.
State previewRadarState()
{
    State st = copyState();
    if (st.players.size() >= 2 && st.camera.valid) return st;
    State fake;
    fake.world = 1;
    fake.listOk = true;
    fake.camera.valid = true;
    fake.camera.location = { 0.0, 0.0, 0.0 };
    fake.camera.angles = { 0.0, 0.0, 0.0 };
    fake.camera.fov = 90.f;
    // 1.74: sample storm circles so the radar preview shows them.
    fake.zone.valid = true;
    fake.zone.radiusCm = 2500.f;
    fake.zone.nextRadiusCm = 1200.f;
    fake.zone.nextNextRadiusCm = 1200.f;
    fake.zone.centerX = 1200.0;
    fake.zone.centerY = 800.0;
    fake.zone.nextCenterX = 1800.0;
    fake.zone.nextCenterY = 1400.0;
    fake.zone.currentPhase = 2;
    fake.zone.phaseCount = 12;
    fake.zone.startShrinkTime = 100.f;
    fake.zone.finishShrinkTime = 160.f;
    fake.zone.worldTime = 120.f;
    fake.zone.hasNext = true;
    nf::Player self;
    self.self = true;
    self.pawn = 1;
    self.team = 0;
    self.hasRoot = true;
    self.root = { 0.0, 0.0, 0.0 };
    fake.players.push_back(self);
    const double bearings[] = { 18.0, 72.0, -38.0, 138.0, -112.0 };
    const double dists[] = { 32.0, 68.0, 96.0, 132.0, 176.0 };
    for (int i = 0; i < 5; ++i) {
        nf::Player p;
        p.pawn = 100 + static_cast<uintptr_t>(i);
        p.team = 1;
        p.hasRoot = true;
        p.distance = dists[i];
        // 1.69: bearing from +X (north), same as the camera yaw basis.
        const double a = bearings[i] * 3.14159265 / 180.0;
        p.root = { dists[i] * 100.0 * std::cos(a), dists[i] * 100.0 * std::sin(a), 0.0 };
        p.name = "player";
        fake.players.push_back(p);
    }
    // 1.73: sample loot so the radar preview shows loot blips when enabled.
    const double lootBearings[] = { 40.0, -70.0, 160.0, -150.0 };
    const double lootDists[] = { 22.0, 48.0, 74.0, 110.0 };
    const char* lootNames[] = { "Ranger Assault Rifle", "Ammo: Shells", "Shield Potion", "Wood" };
    for (int i = 0; i < 4; ++i) {
        nf::LootItem item;
        item.actor = 500 + static_cast<uintptr_t>(i);
        item.name = lootNames[i];
        item.rarity = i;
        item.distance = lootDists[i];
        const double a = lootBearings[i] * 3.14159265 / 180.0;
        item.location = { lootDists[i] * 100.0 * std::cos(a), lootDists[i] * 100.0 * std::sin(a), 0.0 };
        fake.loot.push_back(item);
    }
    return fake;
}


// 1.67: five clickable theme swatches (name + three color dots). Returns the
// picked theme id, or -1.
int themeSwatchRow(int current)
{
    const int count = 5;
    const float gap = 8.f;
    const float sw = (widgets::rowWidth() - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
    const float sh = 54.f;
    int picked = -1;
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine(0.f, gap);
        ImGui::PushID(400 + i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##theme", ImVec2(sw, sh));
        const bool hov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) picked = i;
        ImDrawList* d = ImGui::GetWindowDrawList();
        const nf::ThemePalette pal = nf::themePalette(i);
        const bool active = current == i;
        const float hovA = widgets::animate(ImGui::GetID("thov"), hov ? 1.f : 0.f, 18.f);
        const float lift = hovA * 1.5f;
        const ImVec2 p0(p.x, p.y - lift), p1(p.x + sw, p.y + sh - lift);
        const auto rgb = [](const float c[3], int a = 255) {
            return IM_COL32(static_cast<int>(c[0] * 255.f), static_cast<int>(c[1] * 255.f),
                static_cast<int>(c[2] * 255.f), a);
        };
        // Mini window preview: palette background, sidebar strip, accent pill and text lines.
        d->AddRectFilled(p0, p1, rgb(pal.windowBg), 10.f);
        const float sideW = sw * 0.24f;
        d->AddRectFilled(p0, ImVec2(p0.x + sideW, p1.y), rgb(pal.surface), 10.f, ImDrawFlags_RoundCornersLeft);
        d->AddRectFilled(ImVec2(p0.x + 4.f, p0.y + 8.f), ImVec2(p0.x + sideW - 4.f, p0.y + 11.f), rgb(pal.accent), 1.5f);
        d->AddRectFilled(ImVec2(p0.x + sideW + 6.f, p0.y + 9.f), ImVec2(p1.x - 8.f, p0.y + 12.f), rgb(pal.text, 95), 1.5f);
        d->AddRectFilled(ImVec2(p0.x + sideW + 6.f, p0.y + 16.f), ImVec2(p1.x - 18.f, p0.y + 18.f), rgb(pal.text, 65), 1.f);
        const ImVec4 nameCol = active ? theme::textColor : ImVec4(pal.text[0], pal.text[1], pal.text[2], 0.72f);
        widgets::text(d, theme::tinyFont, 12.f, ImVec2(p0.x + sideW + 6.f, p1.y - 19.f), nameCol, nf::themeName(i));
        if (active) {
            d->AddRect(p0, p1, theme::col(theme::accent(), 0.95f), 10.f, 0, 1.6f);
            const ImVec2 c(p1.x - 12.f, p0.y + 12.f);
            d->AddCircleFilled(c, 7.f, theme::col(theme::accent()), 16);
            widgets::drawIcon(d, c, 6, theme::onAccent, 0.52f);
        } else {
            d->AddRect(p0, p1, theme::col(widgets::lerpColor(theme::strokeColor, theme::accentLine(), hovA * 0.8f)),
                10.f, 0, 1.f);
        }
        ImGui::PopID();
    }
    return picked;
}

} // namespace

// 1.91: repo agent line for the Info page. Cached so the render loop does not
// read agent-memory.json every frame; force refreshes after a cycle.
std::string agentPanelLineCached(bool force = false)
{
    static std::string cached;
    static double at = -100.0;
    if (force || cached.empty() || ImGui::GetTime() - at > 5.0) {
        cached = agent::panelLine();
        at = ImGui::GetTime();
    }
    return cached;
}

void drawMenu(const nf::Game& game, const std::string& configPath, bool menuOpen, bool& quit)
{
    static float openT = 0.f;
    static char filterBuf[64]{};
    if (!menuOpen) {
        filterBuf[0] = '\0'; // 1.81: drop old search text when the menu closes
        widgets::setFilter("");
        theme::compact = false;
        openT = 0.f;
        return;
    }
    // 1.14: RGB accent cycle. The accent helpers read ImGui::GetTime(); when the
    // option is off they return the fixed purple kit accent.
    theme::applyTheme(gSet.themeId.load());
    theme::rgbCycle = gSet.rgbAccent.load();
    theme::reduceMotion = gSet.reduceMotion.load();
    theme::syncAccentStyle();
    pollKeyCapture();

    static bool undoInit = false;
    if (!undoInit) { gUndo.reset(snapshotState()); undoInit = true; }

    static std::string status;
    static double statusAt = -100.0;
    static int page = 0;
    static float lastDt = 1.f / 60.f;
    {
        const float dt = ImGui::GetIO().DeltaTime;
        lastDt = (dt > 0.f && dt < 0.1f) ? dt : 1.f / 60.f;
    }
    openT = nf::animApproach(openT, 1.f, lastDt, 14.f, gSet.reduceMotion.load());
    const auto setStatus = [&](const std::string& text) {
        status = text;
        statusAt = ImGui::GetTime();
    };
    const int forced = gMenuPageOverride.load();
    if (forced >= 0 && forced < 5) page = forced;
    // 1.22: preview/dev override gets consumed after one frame so normal navigation
    // (and a forced page switch next frame) always takes effect.
    if (forced >= 0) gMenuPageOverride = -1;
    static int lastPage = -1;
    static int wizardStep = 0;
    static bool wizardWasActive = false;
    static float pillY = -1.f;
    static float lastItemH = 0.f;
    static float lastItemTop = 0.f;
    static float pageAlpha = 1.f;
    static int lastScale = -1;
    const bool pageChanged = page != lastPage;
    pageAlpha = nf::pageFadeAlpha(pageAlpha, lastDt, pageChanged);

    // 1.72: the Menu scale setting now drives the real window size, clamped to
    // the screen. The window starts centered and re-centers when the scale changes.
    const ImVec2 dsp = ImGui::GetIO().DisplaySize;
    const int scalePct = gMenuScale.load();
    const nf::MenuRect mrect = nf::menuWindowRect(dsp.x, dsp.y, scalePct);
    const bool scaleChanged = scalePct != lastScale;
    lastScale = scalePct;
    ImGui::SetNextWindowSize(ImVec2(mrect.width, mrect.height), ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(mrect.x, mrect.y), scaleChanged ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.30f + 0.70f * openT));
    ImGui::Begin("##nightfall", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize
        | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse);
    const ImVec2 winPos = ImGui::GetWindowPos();
    const ImVec2 winSize = ImGui::GetWindowSize();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float headerH = 64.f, footerH = 36.f;
    const float sidebarW = nf::menuSidebarWidth(winSize.x);
    const bool compact = nf::menuCompact(winSize.x);
    const float contentPad = nf::menuContentPadding(winSize.x);
    theme::compact = compact;

    // 1.19: animated glass sheen behind the menu content: two soft accent blobs that
    // drift slowly with ImGui::GetTime() so the surface never looks flat. Drawn first
    // so every control sits above it; alpha is low (8-12%) and clipped to the window.
    // 1.67: reduced motion pins the blobs in place.
    {
        const float t = gSet.reduceMotion.load() ? 0.f : static_cast<float>(ImGui::GetTime());
        const float ax = winPos.x + winSize.x * (0.22f + 0.10f * std::sin(t * 0.31f));
        const float ay = winPos.y + winSize.y * (0.18f + 0.08f * std::cos(t * 0.23f));
        const float bx = winPos.x + winSize.x * (0.78f + 0.09f * std::cos(t * 0.27f));
        const float by = winPos.y + winSize.y * (0.72f + 0.07f * std::sin(t * 0.19f));
        draw->AddRectFilled(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y),
            theme::col(theme::windowBackground), 18.f);
        for (int ring = 0; ring < 6; ++ring) {
            const float rr = 150.f - ring * 22.f;
            const float fall = 0.045f * (1.f - ring / 6.f);
            draw->AddCircleFilled(ImVec2(ax, ay), rr, theme::col(theme::accent(), fall), 32);
            draw->AddCircleFilled(ImVec2(bx, by), rr * 0.9f, theme::col(theme::accentBright(), fall * 0.45f), 32);
        }
    }

    // ---- header (also the drag surface) ----
    ImGui::SetCursorScreenPos(winPos);
    ImGui::InvisibleButton("##titlebar", ImVec2(winSize.x, headerH));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        ImGui::SetWindowPos(ImVec2(winPos.x + delta.x, winPos.y + delta.y));
    }
    draw->AddRectFilled(winPos, ImVec2(winPos.x + winSize.x, winPos.y + headerH),
        theme::col(theme::headerBackground), 17.f, ImDrawFlags_RoundCornersTop);
    draw->AddLine(ImVec2(winPos.x, winPos.y + headerH), ImVec2(winPos.x + winSize.x, winPos.y + headerH),
        theme::col(theme::strokeColor));
    draw->AddRectFilledMultiColor(ImVec2(winPos.x + 1.f, winPos.y + headerH),
        ImVec2(winPos.x + winSize.x - 1.f, winPos.y + headerH + 1.f),
        theme::col(theme::accent(), 0.42f), theme::col(theme::accent(), 0.0f),
        theme::col(theme::accent(), 0.0f), theme::col(theme::accent(), 0.42f));

    const float headerMid = winPos.y + headerH * 0.5f;
    draw->AddCircleFilled(ImVec2(winPos.x + 24.f, headerMid), 14.f, theme::col(theme::accent(), 0.08f), 24);
    draw->AddCircleFilled(ImVec2(winPos.x + 24.f, headerMid), 5.f, theme::col(theme::accent()), 16);
    draw->AddCircle(ImVec2(winPos.x + 24.f, headerMid), 8.5f, theme::col(theme::accent(), 0.35f), 20, 1.6f);
    widgets::text(draw, theme::mediumFont, 21.f, ImVec2(winPos.x + 38.f, winPos.y + 16.f), theme::textColor, "nightfall");
    const float logoW = widgets::textSize(theme::mediumFont, 21.f, "nightfall").x;
    const std::string versionChip = std::string("v") + app::versionString();
    widgets::drawChip(draw, ImVec2(winPos.x + 48.f + logoW, winPos.y + 20.f), versionChip.c_str(),
        theme::accent(), false, 22.f);

    bool worldOk = false, listOk = false;
    size_t playerCount = 0;
    {
        std::lock_guard<std::mutex> lock(gSnapshot.mtx);
        worldOk = gSnapshot.state.world != 0;
        listOk = gSnapshot.state.listOk;
        playerCount = gSnapshot.state.players.size();
    }
    std::string matchLabel;
    ImVec4 matchColor = theme::mutedText;
    if (!worldOk) { matchLabel = "no world"; matchColor = theme::warning; }
    else if (!listOk) { matchLabel = "list unreadable"; matchColor = theme::danger; }
    else if (playerCount == 0) { matchLabel = "waiting for match"; matchColor = theme::mutedText; }
    else { matchLabel = std::to_string(playerCount) + (playerCount == 1 ? " player" : " players"); matchColor = theme::success; }

    // 1.10: Simple / Advanced switch (segmented control, remembered in offsets.json).
    // 1.72: centered in the header and slightly narrower in compact mode.
    const float segW = compact ? 148.f : 164.f;
    float segX = winPos.x + (winSize.x - segW) * 0.5f;
    if (segX < winPos.x + 200.f) segX = winPos.x + 200.f;
    {
        const bool adv = gSet.advancedView.load();
        ImGui::SetCursorScreenPos(ImVec2(segX, winPos.y + 18.f));
        const int seg = widgets::segmented("##viewmode", "Simple", "Advanced", adv ? 1 : 0, segW, 28.f);
        if (seg >= 0) {
            gSet.advancedView = seg == 1;
            if (!gSet.advancedView.load()) {
                filterBuf[0] = '\0';
                widgets::setFilter("");
            }
            setStatus(gSet.advancedView.load() ? "view: advanced" : "view: simple (saved)");
        }
    }

    const std::string offShort = app::offsetsStatusShort();
    const ImVec4 offColor = offsetStatusColor();

    float chipX = winPos.x + winSize.x - 16.f;
    const float chipY = winPos.y + 20.f;
    const float chipLimit = segX + segW + 12.f;
    const auto placeChip = [&](const char* label, const ImVec4& color, bool dot) {
        const float w = 20.f + (dot ? 12.f : 0.f) + widgets::textSize(theme::smallFont, 14.f, label).x;
        if (chipX - w < chipLimit) return;
        chipX -= w;
        widgets::drawChip(draw, ImVec2(chipX, chipY), label, color, dot, 24.f);
        chipX -= 8.f;
    };
    // 1.23: update pill only when a newer release with a nightfall.exe asset is
    // published. It shows the latest tag; the Config page carries the action.
    {
        const app::UpdateCheckView up = app::updateCheckView();
        if (up.available) {
            const std::string pill = "update " + up.latest;
            placeChip(pill.c_str(), theme::accentBright(), true);
        }
    }
    if (gSet.spectators.load()) {
        int spectatorCount = -1;
        {
            std::lock_guard<std::mutex> lock(gSnapshot.mtx);
            for (const auto& p : gSnapshot.state.players) if (p.self) { spectatorCount = p.spectators; break; }
        }
        const std::string sp = nf::spectatorBadge(spectatorCount);
        if (!sp.empty()) placeChip(sp.c_str(), theme::danger, true);
    }
    // 1.34: "eyes" chip flashes for 6 s after a 0 -> 1+ spectator edge.
    if (gSet.spectatorAlert.load() && gSpectatorAlertAtMs != 0
        && static_cast<long long>(GetTickCount64()) - gSpectatorAlertAtMs.load() < 6000) {
        // 1.45: the chip carries the live watcher count.
        const std::string eyes = nf::spectatorChipText(gLastSpectatorCount.load());
        placeChip(eyes.c_str(), theme::danger, true);
    }
    placeChip(matchLabel.c_str(), matchColor, true);
    if (gSet.autoPlay.load()) placeChip("auto", theme::accentBright(), true);

    // ---- sidebar ----
    const float contentY = winPos.y + headerH;
    const float bodyBottom = winPos.y + winSize.y - footerH;
    draw->AddRectFilled(ImVec2(winPos.x, contentY), ImVec2(winPos.x + sidebarW, bodyBottom),
        theme::col(theme::sidebarBackground), 17.f, ImDrawFlags_RoundCornersBottomLeft);
    draw->AddLine(ImVec2(winPos.x + sidebarW, contentY), ImVec2(winPos.x + sidebarW, bodyBottom),
        theme::col(theme::strokeColor));

    const char* pages[] = { "Visuals", "Aimbot", "Radar", "Config", "Info" };
    // 1.20: page titles / subtitles hoisted to function scope so the footer
    // status bar can show the active page name.
    static const char* kPageTitles[] = { "Visuals", "Aimbot", "Radar", "Config", "Info" };
    static const char* kPageSubs[] = {
        "ESP drawing, filters and player visibility",
        "Aim, trigger and humanization controls",
        "2D radar blips, view cone and range",
        "Key binds, offsets freshness and settings",
        "Runtime state and build information"
    };
    const float itemH = compact ? 38.f : 42.f;
    const float itemGap = compact ? 4.f : 6.f;
    const float itemTop0 = contentY + (compact ? 30.f : 34.f);
    widgets::text(draw, theme::labelFont, 12.f, ImVec2(winPos.x + 24.f, contentY + 13.f), theme::mutedText, "MENU");
    draw->AddLine(ImVec2(winPos.x + 66.f, contentY + 20.f), ImVec2(winPos.x + sidebarW - 16.f, contentY + 20.f),
        theme::col(theme::strokeColor, 0.7f));
    const float targetPillY = itemTop0 + page * (itemH + itemGap);
    // page or window geometry changed: snap the pill on the same frame.
    if (page != lastPage || itemH != lastItemH || itemTop0 != lastItemTop) {
        pillY = targetPillY;
        lastPage = page;
        lastItemH = itemH;
        lastItemTop = itemTop0;
    }
    pillY = nf::animApproach(pillY, targetPillY, lastDt, 18.f, gSet.reduceMotion.load());
    if (std::fabs(targetPillY - pillY) < 0.15f) pillY = targetPillY;
    // Sliding selection pill behind the nav items (drawn first).
    draw->AddRectFilled(ImVec2(winPos.x + 12.f, pillY), ImVec2(winPos.x + sidebarW - 12.f, pillY + itemH),
        theme::col(theme::accentDim()), 11.f);
    draw->AddRect(ImVec2(winPos.x + 12.f, pillY), ImVec2(winPos.x + sidebarW - 12.f, pillY + itemH),
        theme::col(theme::accentLine(), 0.45f), 11.f, 0, 1.f);
    draw->AddRectFilled(ImVec2(winPos.x + 13.f, pillY + 10.f), ImVec2(winPos.x + 16.f, pillY + itemH - 10.f),
        theme::col(theme::accent()), 2.f);
    for (int i = 0; i < 5; ++i) {
        ImGui::PushID(i);
        const ImVec2 itemPos(winPos.x + 12.f, itemTop0 + i * (itemH + itemGap));
        const ImVec2 itemSize(sidebarW - 24.f, itemH);
        const ImGuiID actId = ImGui::GetID("act");
        const ImGuiID hovId = ImGui::GetID("hov");
        ImGui::SetCursorScreenPos(itemPos);
        ImGui::InvisibleButton("##nav", itemSize);
        const bool hovered = ImGui::IsItemHovered();
        const bool clicked = ImGui::IsItemClicked();
        if (clicked) {
            page = i;
            filterBuf[0] = '\0';
            widgets::setFilter("");
        }
        const bool active = page == i;
        const float act = widgets::animate(actId, active ? 1.f : 0.f, 14.f);
        const float hov = widgets::animate(hovId, hovered ? 1.f : 0.f, 16.f);
        if (hov > 0.01f && !active)
            draw->AddRectFilled(itemPos, ImVec2(itemPos.x + itemSize.x, itemPos.y + itemSize.y),
                theme::col(theme::rowHover, hov), 11.f);
        const float nudge = 2.f * hov * (1.f - act);
        const float tileS = 28.f;
        const ImVec2 tile(itemPos.x + 10.f + nudge, itemPos.y + (itemSize.y - tileS) * 0.5f);
        draw->AddRectFilled(tile, ImVec2(tile.x + tileS, tile.y + tileS),
            theme::col(active ? theme::accentDim() : widgets::lerpColor(theme::controlBackground, theme::controlHover, hov)), 8.f);
        draw->AddRect(tile, ImVec2(tile.x + tileS, tile.y + tileS),
            theme::col(active ? theme::accentLine() : theme::strokeColor), 8.f, 0, 1.f);
        const ImVec4 iconBase = widgets::lerpColor(theme::mutedText, theme::accentBright(), act);
        widgets::drawIcon(draw, ImVec2(tile.x + tileS * 0.5f, tile.y + tileS * 0.5f), i,
            widgets::lerpColor(iconBase, theme::textColor, hov), 0.82f);
        const ImVec4 labelColor = widgets::lerpColor(
            widgets::lerpColor(theme::mutedText, theme::textColor, hov), ImVec4(1.f, 1.f, 1.f, 1.f), act);
        const float labelY = itemPos.y + (itemSize.y - 17.f * 1.35f) * 0.5f - 1.f;
        widgets::text(draw, theme::regularFont, 17.f, ImVec2(itemPos.x + 46.f + nudge * 0.6f, labelY), labelColor, pages[i]);
        // 1.20: hover tooltip with the page name + short description.
        if (hovered) ImGui::SetTooltip("%s", nf::pageTooltip(i));
        ImGui::PopID();
    }
    {
        static const char* kPresetNames[] = { "Legit", "Legit+", "Semi-rage", "Rage" };
        const int activePreset = detectPreset();
        const float sx = winPos.x + 14.f;
        const float pillW = sidebarW - 28.f;
        const float pillH = compact ? 28.f : 30.f, pitch = compact ? 32.f : 36.f;
        const float hintH = compact ? 32.f : 36.f, gap = compact ? 8.f : 10.f;
        // 1.51: the preset block is anchored above the shortcut hint lines so
        // the last pill no longer overlaps them (pure presetBlockLayout).
        const nf::PresetBlock pb = nf::presetBlockLayout(bodyBottom, pillH, pitch, 4, hintH, gap);
        draw->AddLine(ImVec2(sx + 10.f, pb.labelY - 10.f), ImVec2(sx + pillW - 10.f, pb.labelY - 10.f),
            theme::col(theme::strokeColor, 0.7f));
        widgets::text(draw, theme::labelFont, 12.f, ImVec2(sx + 10.f, pb.labelY + 1.f), theme::mutedText, "PRESETS");
        if (activePreset >= 0 && activePreset < 4) {
            const ImVec2 aw = widgets::textSize(theme::tinyFont, 12.f, kPresetNames[activePreset]);
            widgets::text(draw, theme::tinyFont, 12.f,
                ImVec2(sx + pillW - aw.x - 10.f, pb.labelY + 2.f), theme::accentBright(), kPresetNames[activePreset]);
        }
        for (int i = 0; i < 4; ++i) {
            ImGui::PushID(100 + i);
            const ImVec2 ppos(sx, pb.firstPillY + i * pitch);
            ImGui::SetCursorScreenPos(ppos);
            ImGui::InvisibleButton("##preset", ImVec2(pillW, pillH));
            const bool hovered = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) {
                applyPreset(i);
                setStatus(std::string("preset: ") + kPresetNames[i] + " (saved)");
            }
            const bool active = activePreset == i;
            const float hov = widgets::animate(ImGui::GetID("phov"), hovered ? 1.f : 0.f, 18.f);
            const ImVec2 pmin = ppos, pmax(ppos.x + pillW, ppos.y + pillH);
            draw->AddRectFilled(pmin, pmax,
                theme::col(active ? theme::accentDim() : widgets::lerpColor(theme::controlBackground, theme::controlHover, hov)), 9.f);
            draw->AddRect(pmin, pmax,
                theme::col(active ? theme::accentLine() : widgets::lerpColor(theme::strokeColor, theme::accentLine(), hov * 0.7f)), 9.f, 0, 1.f);
            if (active) {
                draw->AddRectFilled(ImVec2(pmin.x + 1.f, pmin.y + 8.f), ImVec2(pmin.x + 4.f, pmax.y - 8.f),
                    theme::col(theme::accent()), 2.f);
                widgets::drawIcon(draw, ImVec2(pmax.x - 16.f, ppos.y + pillH * 0.5f), 6, theme::accentBright(), 0.62f);
            }
            draw->AddCircleFilled(ImVec2(pmin.x + 14.f, ppos.y + pillH * 0.5f), 2.6f,
                theme::col(active ? theme::accentBright() : theme::mutedText, active ? 1.f : 0.55f), 10);
            const ImVec4 textCol = active ? theme::textColor
                : widgets::lerpColor(theme::mutedText, theme::textColor, hov);
            widgets::text(draw, theme::smallFont, 14.f,
                ImVec2(ppos.x + 24.f, ppos.y + (pillH - 14.f * 1.35f) * 0.5f - 1.f), textCol, kPresetNames[i]);
            ImGui::PopID();
        }
        // 1.20: shortcut hints at the bottom of the sidebar, two crisp lines.
        {
            const float hintAlpha = widgets::filterActive() ? 0.5f : 1.f;
            const ImVec4 hintCol(theme::mutedText.x, theme::mutedText.y, theme::mutedText.z, hintAlpha);
            const float hintY = bodyBottom - (compact ? 30.f : 34.f);
            draw->AddLine(ImVec2(sx + 10.f, hintY - 8.f), ImVec2(sx + pillW - 10.f, hintY - 8.f),
                theme::col(theme::strokeColor, 0.6f));
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(sx + 4.f, hintY), hintCol,
                "Ctrl+Z undo \u00b7 Ctrl+Y redo");
            widgets::text(draw, theme::tinyFont, 12.f, ImVec2(sx + 4.f, hintY + (compact ? 15.f : 16.f)), hintCol,
                "Ctrl+1-5 pages \u00b7 Ctrl+Tab next");
        }
    }

    // ---- content ----
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(contentPad, compact ? 12.f : 16.f));
    // 1.8: page switch micro-fade (content fades in over ~120 ms).
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.55f + 0.45f * pageAlpha));
    ImGui::SetCursorScreenPos(ImVec2(winPos.x + sidebarW, contentY));
    bool moreBelow = false;
    ImGui::BeginChild("##content", ImVec2(winSize.x - sidebarW, bodyBottom - contentY), false, ImGuiWindowFlags_None);
    {
        const bool advView = gSet.advancedView.load();
        ImDrawList* cdraw = ImGui::GetWindowDrawList();
        const ImVec2 headPos = ImGui::GetCursorScreenPos();
        const float contentW = ImGui::GetContentRegionAvail().x;
        // 1.67: page header with an icon tile and a hairline divider so the
        // page title reads as the top of the hierarchy. 1.72: larger title,
        // live status chip in Simple view and a compact header for narrow windows.
        const float tileS = 34.f;
        const ImVec2 tilePos(headPos.x, headPos.y + 2.f);
        cdraw->AddCircleFilled(ImVec2(tilePos.x + tileS * 0.5f, tilePos.y + tileS * 0.5f), 26.f,
            theme::col(theme::accent(), 0.06f), 24);
        cdraw->AddRectFilled(tilePos, ImVec2(tilePos.x + tileS, tilePos.y + tileS),
            theme::col(theme::accentDim()), 10.f);
        cdraw->AddRect(tilePos, ImVec2(tilePos.x + tileS, tilePos.y + tileS),
            theme::col(theme::accentLine(), 0.55f), 10.f, 0, 1.f);
        widgets::drawIcon(cdraw, ImVec2(tilePos.x + tileS * 0.5f, tilePos.y + tileS * 0.5f), page,
            theme::accentBright(), 0.95f);
        widgets::text(cdraw, theme::titleFont, 24.f, ImVec2(headPos.x + 46.f, headPos.y - 3.f), theme::textColor, kPageTitles[page]);
        if (!compact)
            widgets::text(cdraw, theme::smallFont, 14.f, ImVec2(headPos.x + 46.f, headPos.y + 28.f), theme::mutedText, kPageSubs[page]);
        if (!advView) {
            const char* statusLabel = nullptr;
            ImVec4 statusColor = theme::mutedText;
            if (page == 0) { const bool on = gSet.esp.load(); statusLabel = on ? "ESP on" : "ESP off"; statusColor = on ? theme::success : theme::mutedText; }
            else if (page == 1) { const bool on = gSet.aimbot.load(); statusLabel = on ? "Aimbot on" : "Aimbot off"; statusColor = on ? theme::success : theme::mutedText; }
            else if (page == 2) { const bool on = gSet.radar.load(); statusLabel = on ? "Radar on" : "Radar off"; statusColor = on ? theme::success : theme::mutedText; }
            else if (page == 3) { const bool on = gSet.autoSave.load(); statusLabel = on ? "Auto-save on" : "Auto-save off"; statusColor = on ? theme::success : theme::mutedText; }
            else { statusLabel = versionChip.c_str(); statusColor = theme::accentBright(); }
            if (statusLabel) {
                const float cw = 20.f + 12.f + widgets::textSize(theme::smallFont, 14.f, statusLabel).x;
                widgets::drawChip(cdraw, ImVec2(headPos.x + contentW - cw, headPos.y + 4.f), statusLabel, statusColor, true, 24.f);
            }
        }
        const float dividerY = headPos.y + (compact ? 44.f : 56.f);
        cdraw->AddRectFilledMultiColor(ImVec2(headPos.x, dividerY), ImVec2(headPos.x + contentW, dividerY + 1.f),
            theme::col(theme::accent(), 0.30f), theme::col(theme::strokeColor, 0.8f),
            theme::col(theme::strokeColor, 0.8f), theme::col(theme::accent(), 0.30f));
        // Ctrl+F focuses the search box, Esc clears it (1.7). Advanced view only.
        if (advView) {
            const float searchW = compact ? 160.f : 208.f;
            ImGui::SetCursorScreenPos(ImVec2(headPos.x + contentW - searchW, headPos.y + 2.f));
            const bool focusSearch = keyDown(VK_CONTROL) && (GetAsyncKeyState('F') & 1) != 0;
            if (focusSearch) ImGui::SetKeyboardFocusHere();
            const bool edited = widgets::searchBox("##search", filterBuf, sizeof(filterBuf), searchW);
            if (ImGui::IsItemFocused() && keyDown(VK_ESCAPE)) {
                filterBuf[0] = '\0';
                widgets::setFilter("");
                ImGui::SetKeyboardFocusHere(-1);
            }
            if (edited) widgets::setFilter(filterBuf);
            const unsigned int hits = widgets::matchCount();
            if (widgets::filterActive() && hits > 0) {
                char caption[48]{};
                std::snprintf(caption, sizeof(caption), hits == 1 ? "%u match" : "%u matches", hits);
                const float cw = widgets::textSize(theme::smallFont, 14.f, caption).x;
                widgets::text(cdraw, theme::smallFont, 14.f,
                    ImVec2(headPos.x + contentW - cw, headPos.y + 36.f), theme::mutedText, caption);
            }
        }
        const float contentTop = dividerY + 12.f + (1.f - pageAlpha) * 6.f;
        ImGui::SetCursorScreenPos(ImVec2(headPos.x, contentTop));

        const bool adv = gSet.advancedView.load();
        // 1.10: Simple view hides the advanced-only rows. Advanced shows all.
        const auto advOnly = [adv]() { return adv; };
        const auto toggle = [](const char* key, const char* label, std::atomic<bool>& target, const char* desc = nullptr) {
            bool value = target.load();
            if (widgets::toggleRow(key, label, &value, desc)) target = value;
        };

        if (page == 0) {
            {
                widgets::Card card("esp", "ESP", "What the overlay draws on each visible player", 0);
                widgets::sectionLabel("DRAWING");
                toggle("esp", "ESP overlay", gSet.esp, "Master switch for boxes, skeleton, names and markers");
                toggle("box", "Boxes", gSet.box, "Foot-based box around the player");
                // 1.24: 2D corners / 2D full / filled / 3D box. 1.67: the live
                // preview below uses the current settings so the style is visible
                // before it hits the overlay.
                static const char* kBoxStyles[] = { "Full (2D)", "Corners (2D)", "Filled (2D)", "3D box", "Circle", "Diamond", "Capsule", "Hexagon" };
                int style = gSet.boxStyle.load();
                if (!nf::boxShapeStyleValid(style)) style = 0;
                if (widgets::comboRow("boxstyle", "Box style", &style, kBoxStyles, nf::boxShapeStyleCount())) gSet.boxStyle = style;
                {
                    const ImVec2 pvPos = ImGui::GetCursorScreenPos();
                    ImDrawList* pdraw = ImGui::GetWindowDrawList();
                    const float pvW = widgets::rowWidth();
                    drawEspPreviewPanel(pdraw, pvPos, pvW);
                    ImGui::SetCursorScreenPos(ImVec2(pvPos.x, pvPos.y + 164.f));
                    ImGui::Dummy(ImVec2(std::max(1.f, pvW), 2.f));
                }
                widgets::sectionLabel("MARKERS");
                toggle("skeleton", "Skeleton", gSet.skeleton, "Bone lines for the 16 tracked bones");
                toggle("names", "Names", gSet.names, "Decrypted player names above the head");
                toggle("distance", "Distance", gSet.distance, "Distance below the box");
                toggle("healthbar", "Health bar", gSet.healthBar,
                    "Vertical health bar beside the box (needs player.Health offsets)"); // 1.71
                if (advOnly()) {
                    toggle("namepill", "Name pills", gSet.textPill, "Soft dark pill behind player names"); // 1.41
                    int nameMax = gSet.maxNameChars.load();
                    if (widgets::sliderIntRow("namemax", "Name limit", &nameMax, 0, 32, "%d ch",
                            "Clip long names (0 = full name)"))
                        gSet.maxNameChars = nameMax; // 1.34
                    toggle("headdot", "Head marker", gSet.headDot, "Marker on each visible player's head");
                    if (gSet.headDot.load()) {
                        static const char* kHeadShapes[] = { "Dot", "Circle", "Cross", "Box", "Diamond", "Triangle", "X" };
                        int headShape = gSet.headShape.load();
                        if (!nf::headMarkerStyleValid(headShape)) headShape = 0;
                        if (widgets::comboRow("headshape", "Head marker shape", &headShape, kHeadShapes,
                                nf::headMarkerStyleCount(), "Shape drawn on the head"))
                            gSet.headShape = headShape; // 1.83
                        float headSize = gSet.headSize.load();
                        if (widgets::sliderRow("headsize", "Head marker size", &headSize, 2.f, 8.f, "%.1f px",
                                "Head marker size in pixels"))
                            gSet.headSize = headSize; // 1.83
                    }
                    toggle("badges", "Badges (BOT / KNOCKED)", gSet.badges, "Small label above the box for bots and knocked players");
                    toggle("shieldbar", "Shield bar", gSet.shieldBar,
                        "Blue shield bar next to the health bar (needs player.Shield offsets)"); // 1.71
                    toggle("overbar", "Overshield bar", gSet.overshieldBar,
                        "Purple overshield bar next to the shield bar"); // 1.71
                    toggle("vitseg", "Segmented bars", gSet.vitalsSegmented,
                        "Split health, shield and overshield bars into four parts"); // 1.83
                    toggle("vitright", "Bars on right", gSet.vitalsRight,
                        "Put the vitals bars on the right side of the box"); // 1.83
                    widgets::sectionLabel("PLAYER INFO"); // 1.73
                    toggle("showplat", "Platform", gSet.showPlatform, "Show PC / PS / XB / SW on the info line");
                    toggle("showkills", "Kills", gSet.showKills, "Show the player's kill count on the info line");
                    toggle("showweapon", "Held weapon", gSet.showWeapon, "Show the weapon the player is holding (needs weapon offsets)");
                    toggle("showammo", "Ammo / reload", gSet.showAmmo, "Show current ammo or reload state next to the weapon"); // 1.74
                    toggle("showstate", "State flags", gSet.showState, "Show crouch, slide, ADS, skydive, glide, driving and storm on the info line"); // 1.75 / 1.76
                    toggle("showlevel", "Level", gSet.showLevel, "Show the player's season level on the info line"); // 1.76
                    toggle("showteam", "Team ID", gSet.showTeam, "Show the player's team number on the info line"); // 1.80
                    toggle("showvitals", "Health numbers", gSet.showVitalsText,
                        "Show health and shield numbers on the info line"); // 1.81
                }
                widgets::sectionLabel("LINES");
                toggle("snaplines", "Snaplines", gSet.snaplines, "Line to each visible player");
                if (advOnly()) {
                    int snapW = gSet.snaplineWidth.load();
                    if (widgets::sliderIntRow("snapw", "Snapline width", &snapW, 1, 4, "%d px",
                            "Line thickness for snaplines"))
                        gSet.snaplineWidth = snapW; // 1.49
                    static const char* kSnapStyles[] = { "Bottom", "Corner", "Top", "Crosshair" };
                    int snapStyle = gSet.snaplineStyle.load();
                    if (!nf::snaplineStyleValid(snapStyle)) snapStyle = 0;
                    if (widgets::comboRow("snapstyle", "Snapline anchor", &snapStyle, kSnapStyles, nf::snaplineStyleCount(),
                            "Where the lines start"))
                        gSet.snaplineStyle = snapStyle; // 1.82: crosshair anchor
                    static const char* kSnapEnds[] = { "Feet", "Middle", "Head" };
                    int snapEnd = gSet.snaplineEnd.load();
                    if (!nf::snaplineEndValid(snapEnd)) snapEnd = 0;
                    if (widgets::comboRow("snapend", "Snapline end", &snapEnd, kSnapEnds, nf::snaplineEndCount(),
                            "Where the snaplines stop on the player"))
                        gSet.snaplineEnd = snapEnd; // 1.83
                    toggle("snapvis", "Snaplines visible only", gSet.snaplineVisibleOnly,
                        "Hide snaplines for players the visibility check marks as hidden"); // 1.83
                    widgets::sectionLabel("STYLE");
                    toggle("hitstreak", "Hit streak", gSet.hitStreak, "Chained trigger fires tint the marker gold and show the count"); // 1.43
                    { // 1.61: how long hits keep chaining into the streak
                        int chainMs = gSet.hitChainMs.load();
                        if (widgets::sliderIntRow("chainms", "Hit chain window", &chainMs, 300, 2000,
                                "%d ms", "Gap between hits that still counts as a chain"))
                            gSet.hitChainMs = chainMs;
                    }
                    toggle("knocktint", "Knocked tint", gSet.knockedTintOn, "Boxes and radar blips of knocked players lean orange"); // 1.44 / 1.90
                    toggle("xhairmenu", "Hide crosshair in menu", gSet.crosshairHideMenu, "Crosshair vanishes while the settings menu is open"); // 1.42
                    toggle("teamcolors", "Team colors", gSet.teamColors, "Same team cyan, enemies red instead of a per-team palette");
                    int fillPct = gSet.boxFillPct.load();
                    if (widgets::sliderIntRow("boxfill", "Box fill", &fillPct, 0, 100, "%d %%",
                            "Box fill opacity (0 = outline only)"))
                        gSet.boxFillPct = fillPct; // 1.37
                    int radiusPx = gSet.boxRadiusPx.load();
                    if (widgets::sliderIntRow("boxradius", "Corner radius", &radiusPx, 0, 16, "%d px",
                            "Rounded box corners (0 = square)"))
                        gSet.boxRadiusPx = radiusPx; // 1.38
                    float boxLine = gSet.boxThickness.load();
                    if (widgets::sliderRow("boxthick", "Box thickness", &boxLine, 1.f, 4.f, "%.1f px",
                            "Box line width"))
                        gSet.boxThickness = boxLine; // 1.82
                    toggle("nearemp", "Near emphasis", gSet.nearEmphasis,
                        "Draw players inside the near range with thicker boxes and bones"); // 1.84
                    if (gSet.nearEmphasis.load()) {
                        float nearRange = gSet.nearRange.load();
                        if (widgets::sliderRow("nearrange", "Near range", &nearRange, 20.f, 150.f, "%.0f m",
                                "Distance for near emphasis"))
                            gSet.nearRange = nearRange; // 1.84
                    }
                    int skelPct = gSet.skeletonWidthPct.load();
                    if (widgets::sliderIntRow("skelw", "Skeleton width", &skelPct, 50, 300, "%d %%",
                            "Bone line thickness (100 = the classic 1.3 px)"))
                        gSet.skeletonWidthPct = skelPct; // 1.36
                    static const char* kSkelColors[] = { "Team color", "Accent", "White" };
                    int skelMode = gSet.skeletonColorMode.load();
                    if (skelMode < 0 || skelMode > 2) skelMode = 0;
                    if (widgets::comboRow("skelcolor", "Skeleton color", &skelMode, kSkelColors, 3,
                            "Bone line palette"))
                        gSet.skeletonColorMode = skelMode; // 1.36
                    static const char* kSkelStyles[] = { "Lines", "Joints", "Both" };
                    int skelStyle = gSet.skeletonStyle.load();
                    if (!nf::skeletonStyleValid(skelStyle)) skelStyle = 2;
                    if (widgets::comboRow("skelstyle", "Skeleton style", &skelStyle, kSkelStyles,
                            nf::skeletonStyleCount(), "Draw bone lines, joint dots or both"))
                        gSet.skeletonStyle = skelStyle; // 1.85
                    float skelRange = gSet.skeletonRange.load();
                    if (widgets::sliderRow("skelrange", "Skeleton range", &skelRange, 0.f, 500.f, "%.0f m",
                            "0 = use max distance"))
                        gSet.skeletonRange = skelRange; // 1.85
                }
                widgets::sectionLabel("EXTRAS");
                toggle("loot", "Loot ESP", gSet.lootEsp, "Names and rarity colors for world loot actors");
                if (gSet.lootEsp.load() && advOnly()) {
                    // 1.69: loot rarity and range filters.
                    static const char* kLootRarity[] = { "All", "Uncommon+", "Rare+", "Epic+", "Legendary+", "Mythic" };
                    int lootRarity = gSet.lootMinRarity.load();
                    if (lootRarity < 0 || lootRarity > 5) lootRarity = 0;
                    if (widgets::comboRow("lootrarity", "Loot min rarity", &lootRarity, kLootRarity, 6,
                            "Hide loot below this rarity"))
                        gSet.lootMinRarity = lootRarity;
                    float lootRange = gSet.lootMaxDistance.load();
                    if (widgets::sliderRow("lootrange", "Loot distance", &lootRange, 20.f, 500.f, "%.0f m",
                            "Hide loot farther than this"))
                        gSet.lootMaxDistance = lootRange;
                    toggle("lootdist", "Loot distance label", gSet.lootDistance, "Show distance next to each loot item");
                    widgets::sectionLabel("LOOT DISPLAY"); // 1.81
                    toggle("lootfov", "Loot FOV", gSet.lootFov,
                        "Only show loot inside a circle around the crosshair");
                    if (gSet.lootFov.load()) {
                        float lootFovR = gSet.lootFovRadius.load();
                        if (widgets::sliderRow("lootfovr", "Loot FOV radius", &lootFovR, 60.f, 900.f, "%.0f px"))
                            gSet.lootFovRadius = lootFovR;
                        toggle("lootfovc", "Loot FOV circle", gSet.lootFovCircle,
                            "Draw the loot FOV circle on screen");
                    }
                    toggle("lootdot", "Loot dot mode", gSet.lootDotMode,
                        "Show loot as dots only without text");
                    if (gSet.lootDotMode.load()) {
                        float dotSize = gSet.lootDotSize.load();
                        if (widgets::sliderRow("lootdots", "Loot dot size", &dotSize, 2.f, 8.f, "%.0f px"))
                            gSet.lootDotSize = dotSize;
                    }
                    widgets::sectionLabel("LOOT CATEGORIES"); // 1.73
                    toggle("lootwep", "Weapons", gSet.lootWeapons, "Show weapon pickups");
                    toggle("lootammo", "Ammo", gSet.lootAmmo, "Show ammo pickups");
                    toggle("lootheal", "Heals", gSet.lootHeals, "Show healing items");
                    toggle("lootthrow", "Throwables", gSet.lootThrowables, "Show grenades and other throwables"); // 1.80
                    toggle("lootconsume", "Consumables", gSet.lootConsumables, "Show fish, bananas and other snacks");
                    toggle("loottrap", "Traps / utility", gSet.lootTraps, "Show launch pads, traps and utility items");
                    toggle("lootmat", "Materials", gSet.lootMaterials, "Show wood, stone and metal");
                    toggle("lootother", "Other", gSet.lootOther, "Show everything else");
                    widgets::sectionLabel("SMART HEALS"); // 1.80
                    toggle("smartheals", "Smart heals", gSet.smartHeals,
                        "Show heals only when your health or shield is low");
                    if (gSet.smartHeals.load()) {
                        int smartHp = gSet.smartHealthThreshold.load();
                        if (widgets::sliderIntRow("smarthealth", "Health below", &smartHp, 0, 100, "%d %%",
                                "Show health heals when health is below this"))
                            gSet.smartHealthThreshold = smartHp;
                        int smartSh = gSet.smartShieldThreshold.load();
                        if (widgets::sliderIntRow("smartshield", "Shield below", &smartSh, 0, 100, "%d %%",
                                "Show shield heals when shield is below this"))
                            gSet.smartShieldThreshold = smartSh;
                    }
                    if (gSet.lootWeapons.load()) {
                        widgets::sectionLabel("WEAPON TYPES"); // 1.76
                        toggle("lootrifle", "Rifles", gSet.lootRifles, "Show assault rifles, burst rifles and SCARs");
                        toggle("lootshotgun", "Shotguns", gSet.lootShotguns, "Show pump, tactical and other shotguns");
                        toggle("lootsmg", "SMGs", gSet.lootSmgs, "Show SMGs and drum guns");
                        toggle("lootpistol", "Pistols", gSet.lootPistols, "Show pistols, revolvers and hand cannons");
                        toggle("lootsniper", "Snipers", gSet.lootSnipers, "Show snipers, DMRs and hunting rifles");
                        toggle("lootgunother", "Other guns", gSet.lootOtherGuns, "Show launchers, bows and other weapons");
                    }
                    if (gSet.lootAmmo.load()) {
                        widgets::sectionLabel("AMMO TYPES"); // 1.77
                        toggle("lootammolight", "Light ammo", gSet.lootAmmoLight, "Show light ammo pickups");
                        toggle("lootammomed", "Medium ammo", gSet.lootAmmoMedium, "Show medium ammo pickups");
                        toggle("lootammoheavy", "Heavy ammo", gSet.lootAmmoHeavy, "Show heavy ammo pickups");
                        toggle("lootammoshells", "Shells", gSet.lootAmmoShells, "Show shotgun shell pickups");
                        toggle("lootammorockets", "Rockets", gSet.lootAmmoRockets, "Show rocket and explosive ammo pickups");
                        toggle("lootammoother", "Other ammo", gSet.lootAmmoOther, "Show any other ammo pickups");
                    }
                }
                if (advOnly())
                    toggle("lootadshide", "Hide loot on ADS", gSet.lootAdsHide,
                        "Hide loot and containers while you aim down sights"); // 1.80
                toggle("containeresp", "Container ESP", gSet.containerEsp,
                    "Chests, ammo boxes, llamas, supply drops, vehicles and more"); // 1.77
                if (gSet.containerEsp.load() && advOnly()) {
                    widgets::sectionLabel("CONTAINERS"); // 1.77
                    toggle("containerchest", "Chests", gSet.containerChests, "Show unsearched chests");
                    toggle("containerammo", "Ammo boxes", gSet.containerAmmo, "Show unsearched ammo boxes");
                    toggle("containerllama", "Llamas", gSet.containerLlamas, "Show supply llamas");
                    toggle("containersupply", "Supply drops", gSet.containerSupply, "Show supply drops");
                    toggle("containervehicle", "Vehicles", gSet.containerVehicles, "Show cars, boats, planes and other vehicles");
                    toggle("containervending", "Vending machines", gSet.containerVending, "Show vending machines"); // 1.78
                    toggle("containercampfire", "Campfires", gSet.containerCampfires, "Show campfires"); // 1.78
                    toggle("containerbarrel", "Nitro barrels", gSet.containerBarrels, "Show nitro barrels"); // 1.78
                    toggle("containerzipline", "Ziplines", gSet.containerZiplines, "Show ascender ziplines"); // 1.78
                    float containerRange = gSet.containerRange.load();
                    if (widgets::sliderRow("containerrange", "Container distance", &containerRange, 20.f, 500.f, "%.0f m",
                            "Hide containers farther than this"))
                        gSet.containerRange = containerRange;
                    toggle("containerdist", "Container distance label", gSet.containerDistance,
                        "Show distance next to each container");
                }
                if (advOnly())
                    toggle("specalert", "Spectator alert", gSet.spectatorAlert, "Flash an eyes chip when someone starts watching"); // 1.34
            }
            {
                widgets::Card card("filters", "Visibility & filters", "Who is drawn and at what range", 5);
                widgets::sectionLabel("WHO TO DRAW");
                toggle("team", "Team filter", gSet.teamCheck, "Hide players on your own team");
                if (advOnly()) {
                    toggle("dimhidden", "Dim hidden players", gSet.dimHidden,
                        "Draw players the visibility check marks as hidden at 45% alpha"); // 1.69
                    toggle("visibleOnly", "Visible only (heuristic)", gSet.visibleOnly,
                        "Skip players whose mesh was not rendered recently (Seconds vs LastRenderTime)");
                    toggle("bots", "Show bots", gSet.showBots);
                    toggle("dbno", "Show knocked", gSet.showDbno);
                }
                widgets::sectionLabel("RANGE");
                float maxDistance = gSet.maxDistance.load();
                if (widgets::sliderRow("maxdist", "Max distance", &maxDistance, 0.f, 1000.f, "%.0f m", "0 means no limit"))
                    gSet.maxDistance = maxDistance;
                static const char* kDistanceUnits[] = { "Metres", "Feet" };
                int distUnit = gSet.distanceUnit.load();
                if (!nf::distanceUnitValid(distUnit)) distUnit = 0;
                if (widgets::comboRow("distunit", "Distance units", &distUnit, kDistanceUnits,
                        nf::distanceUnitCount(), "Unit for distance labels (ranges stay in metres)"))
                    gSet.distanceUnit = distUnit; // 1.86
                if (advOnly()) {
                    float minDistance = gSet.minDistance.load();
                    if (widgets::sliderRow("mindist", "Min distance", &minDistance, 0.f, 300.f, "%.0f m",
                            "Skip players closer than this (0 = no limit)"))
                        gSet.minDistance = minDistance;
                    static char nameBuf[32]{};
                    // 1.71: keep the box in sync after a profile load or reset.
                    const char* currentFilter = nameFilterPtr();
                    if (std::strcmp(nameBuf, currentFilter) != 0)
                        std::snprintf(nameBuf, sizeof(nameBuf), "%s", currentFilter);
                    const ImVec2 rowPos = ImGui::GetCursorScreenPos();
                    ImDrawList* rdraw = ImGui::GetWindowDrawList();
                    widgets::text(rdraw, theme::regularFont, 17.f, ImVec2(rowPos.x + 10.f, rowPos.y + 5.f),
                        theme::textColor, "Name filter");
                    ImGui::SetCursorScreenPos(ImVec2(rowPos.x + widgets::rowWidth() - 170.f, rowPos.y + 2.f));
                    if (widgets::searchBox("##namefilter", nameBuf, sizeof(nameBuf), 164.f))
                        app::setNameFilter(nameBuf);
                    ImGui::SetCursorScreenPos(ImVec2(rowPos.x, rowPos.y + 32.f));
                    noteLine("Only players whose name contains this text are drawn and aimed at.");
                }
            }
        }

        if (page == 0) {
            // 1.25: crosshair customization with a live mini preview.
            widgets::Card card("crosshair", "Crosshair", "Drawn at the screen centre", 1);
            widgets::sectionLabel("SHAPE");
            toggle("crosshairon", "Show crosshair", gSet.crosshairOn, "Overlay crosshair on/off");
            static const char* kXhStyles[] = { "Dot", "Cross", "T-shape", "Circle" };
            int xhStyle = gSet.crosshairStyle.load();
            if (xhStyle < 0 || xhStyle > 3) xhStyle = 0;
            if (widgets::comboRow("xhstyle", "Style", &xhStyle, kXhStyles, 4)) gSet.crosshairStyle = xhStyle;
            static const char* kXhColors[] = { "Red", "Cyan", "Green", "Yellow" };
            int xhColor = gSet.crosshairColor.load();
            if (xhColor < 0 || xhColor > 3) xhColor = 0;
            if (widgets::comboRow("xhcolor", "Color", &xhColor, kXhColors, 4)) gSet.crosshairColor = xhColor;
            toggle("xhdot", "Centre dot", gSet.crosshairDot, "Small dot in the middle on top of the cross, T-shape and circle"); // 1.87
            toggle("xhoutline", "Outline", gSet.crosshairOutline, "Dark outline behind the crosshair so it stays readable on bright scenes"); // 1.87
            widgets::sectionLabel("SIZE");
            {
                float sz = gSet.crosshairSize.load();
                if (widgets::sliderRow("xhsize", "Size", &sz, 2.f, 60.f, "%.0f px")) gSet.crosshairSize = sz;
                if (advOnly()) {
                    float th = gSet.crosshairThickness.load();
                    if (widgets::sliderRow("xhthick", "Thickness", &th, 1.f, 8.f, "%.1f px")) gSet.crosshairThickness = th;
                    float gp = gSet.crosshairGap.load();
                    if (widgets::sliderRow("xhgap", "Gap", &gp, 0.f, 30.f, "%.0f px")) gSet.crosshairGap = gp;
                }
            }
            widgets::sectionLabel("HIT MARKER"); // 1.87
            {
                static const char* kHmStyles[] = { "X", "Cross", "Circle", "Diamond" };
                int hmStyle = gSet.hitMarkerStyle.load();
                if (hmStyle < 0 || hmStyle > 3) hmStyle = 0;
                if (widgets::comboRow("hmstyle", "Marker style", &hmStyle, kHmStyles, 4)) gSet.hitMarkerStyle = hmStyle;
                float hmSize = gSet.hitMarkerSize.load();
                if (widgets::sliderRow("hmsize", "Marker size", &hmSize, 4.f, 16.f, "%.0f px")) gSet.hitMarkerSize = hmSize;
                int hmMs = gSet.hitMarkerMs.load();
                if (widgets::sliderIntRow("hmms", "Marker duration", &hmMs, 80, 500, "%d ms",
                        "How long the hit marker stays on screen")) // 1.89
                    gSet.hitMarkerMs = hmMs;
            }
            {
                const ImVec2 pvPos = ImGui::GetCursorScreenPos();
                ImDrawList* pdraw = ImGui::GetWindowDrawList();
                const float pvW = widgets::rowWidth();
                const float pvH = 96.f;
                const ImVec2 pvMax(pvPos.x + pvW, pvPos.y + pvH);
                pdraw->AddRectFilledMultiColor(pvPos, pvMax, IM_COL32(24, 28, 38, 235), IM_COL32(20, 24, 34, 235),
                    IM_COL32(10, 12, 17, 240), IM_COL32(10, 12, 17, 240));
                pdraw->AddRect(pvPos, pvMax, theme::col(theme::strokeColor), 10.f, 0, 1.f);
                for (float gx = pvPos.x + 24.f; gx < pvMax.x; gx += 24.f)
                    pdraw->AddLine(ImVec2(gx, pvPos.y + 1.f), ImVec2(gx, pvMax.y - 1.f), IM_COL32(255, 255, 255, 7), 1.f);
                for (float gy = pvPos.y + 24.f; gy < pvMax.y; gy += 24.f)
                    pdraw->AddLine(ImVec2(pvPos.x + 1.f, gy), ImVec2(pvMax.x - 1.f, gy), IM_COL32(255, 255, 255, 7), 1.f);
                widgets::text(pdraw, theme::tinyFont, 12.f, ImVec2(pvPos.x + 12.f, pvPos.y + 8.f),
                    theme::mutedText, "LIVE PREVIEW");
                crosshairPreview(pdraw, ImVec2(pvPos.x + pvW * 0.5f, pvPos.y + pvH * 0.5f + 4.f),
                    xhStyle, gSet.crosshairSize.load(), gSet.crosshairThickness.load(),
                    gSet.crosshairGap.load(), xhColor, gSet.crosshairDot.load(), gSet.crosshairOutline.load());
                ImGui::SetCursorScreenPos(ImVec2(pvPos.x, pvPos.y + pvH + 6.f));
                ImGui::Dummy(ImVec2(std::max(1.f, pvW), 2.f));
            }
        }

        if (page == 1) {
            if (advOnly()) {
                widgets::Card card("live", "Match", "Live snapshot from the read-only worker", 8);
                char worldHex[32]{}, pawnHex[32]{}, fps[24]{};
                uintptr_t snapWorld = 0, snapPawn = 0;
                { std::lock_guard<std::mutex> lock(gSnapshot.mtx); snapWorld = gSnapshot.state.world; snapPawn = gSnapshot.state.localPawn; }
                std::snprintf(worldHex, sizeof(worldHex), "0x%llX", static_cast<unsigned long long>(snapWorld));
                std::snprintf(pawnHex, sizeof(pawnHex), "0x%llX", static_cast<unsigned long long>(snapPawn));
                std::snprintf(fps, sizeof(fps), "%.0f fps", ImGui::GetIO().Framerate);
                infoRow("World", worldHex);
                infoRow("Local pawn", pawnHex);
                infoRow("Players", std::to_string(playerCount));
                infoRow("Aim target", gAimTarget.load() ? "locked" : "none");
                infoRow("Frame rate", fps);
            }
            {
                widgets::Card card("aimbot", "Aimbot", "Humanized mouse movement with relative SendInput", 1);
                widgets::sectionLabel("AIM");
                bool aim = gSet.aimbot.load();
                if (widgets::toggleRow("aimbot", "Aimbot", &aim, "Master switch for aim assistance")) {
                    gSet.aimbot = aim;
                    if (!aim) gAimTarget = 0;
                }
                if (advOnly()) {
                    toggle("aimtoggle", "Aim toggle (latch)", gSet.aimToggle,
                        "Press the aim key once to latch aim on, again to release");
                    toggle("aimvis", "Visible only (aim)", gSet.aimVisibleOnly,
                        "Aim only at players the visibility check marks as visible"); // 1.73
                }
                toggle("fovcircle", "FOV circle", gSet.fovCircle,
                    advOnly() ? "Aim radius + off-screen FOV arrows" : "Aim radius circle around the crosshair");
                if (advOnly()) {
                    toggle("fovarrows", "FOV arrows", gSet.fovArrows,
                        "Arrows around the crosshair pointing at off-screen players");
                    toggle("targetline", "Target line", gSet.targetLine,
                        "Line from the crosshair to the locked target"); // 1.81
                    if (gSet.fovArrows.load()) {
                        float arrowR = gSet.fovArrowRadius.load();
                        if (widgets::sliderRow("fovarrowr", "Arrow radius", &arrowR, 0.f, 600.f, "%.0f px",
                                "0 = use aim FOV")) // 1.81
                            gSet.fovArrowRadius = arrowR;
                        float arrowS = gSet.fovArrowSize.load();
                        if (widgets::sliderRow("fovarrowsz", "Arrow size", &arrowS, 4.f, 16.f, "%.0f px"))
                            gSet.fovArrowSize = arrowS;
                        static const char* kArrowStyles[] = { "Triangle", "Chevron", "Outline" };
                        int arrowStyle = gSet.fovArrowStyle.load();
                        if (!nf::fovArrowStyleValid(arrowStyle)) arrowStyle = 0;
                        if (widgets::comboRow("fovarrowstyle", "Arrow style", &arrowStyle, kArrowStyles,
                                nf::fovArrowStyleCount(), "Shape of each off-screen arrow"))
                            gSet.fovArrowStyle = arrowStyle; // 1.84
                        toggle("fovarrowd", "Arrow distance", gSet.fovArrowDistance,
                            "Show distance next to each off-screen arrow");
                    }
                }
                float fov = gSet.aimFov.load();
                if (widgets::sliderRow("fov", "FOV px", &fov, 10.f, 600.f, "%.0f px")) gSet.aimFov = fov;
                float smooth = gSet.aimSmooth.load();
                if (widgets::sliderRow("smooth", "Smoothing", &smooth, 1.f, 30.f, "%.1f")) gSet.aimSmooth = smooth;
                if (advOnly()) {
                    float deadzone = gSet.aimDeadzone.load();
                    if (widgets::sliderRow("deadzone", "Deadzone px", &deadzone, 0.f, 30.f, "%.0f px",
                            "Leave the mouse alone inside this radius around the crosshair")) // 1.79
                        gSet.aimDeadzone = deadzone;
                    float maxSpeed = gSet.aimMaxSpeed.load();
                    if (widgets::sliderRow("maxspeed", "Max speed", &maxSpeed, 5.f, 200.f, "%.0f px",
                            "Max aim movement per tick")) // 1.79
                        gSet.aimMaxSpeed = maxSpeed;
                }
                // 1.25: extra smoothing percent with a settle tail on top of smoothing.
                static const char* kHitboxes[] = { "Head", "Neck", "Chest", "Pelvis", "Closest bone" };
                int hitbox = gSet.aimHitbox.load();
                if (!nf::aimHitboxValid(hitbox)) hitbox = 0;
                if (widgets::comboRow("hitbox", "Hitbox", &hitbox, kHitboxes, nf::aimHitboxCount()))
                    gSet.aimHitbox = hitbox;
                if (advOnly()) {
                    static const char* kKey2Hitboxes[] = { "Same as main", "Head", "Neck", "Chest", "Pelvis", "Closest bone" };
                    int key2Hitbox = gSet.aimKey2Hitbox.load();
                    if (!nf::aimKey2HitboxValid(key2Hitbox)) key2Hitbox = 0;
                    if (widgets::comboRow("key2hitbox", "Key 2 hitbox", &key2Hitbox, kKey2Hitboxes,
                            nf::aimKey2HitboxCount(), "Hitbox used while the second aim key is held"))
                        gSet.aimKey2Hitbox = key2Hitbox; // 1.86
                }
                if (advOnly()) {
                    toggle("weaponprof", "Weapon profiles", gSet.aimWeaponProfiles,
                        "Use separate FOV, smoothing and hitbox for each weapon type"); // 1.78
                    if (gSet.aimWeaponProfiles.load()) {
                        static const char* kWeaponClasses[] = { "Rifle", "Shotgun", "SMG", "Pistol", "Sniper", "Other" };
                        static int profileSel = 0;
                        if (profileSel < 0 || profileSel > 5) profileSel = 0;
                        widgets::comboRow("profclass", "Weapon class", &profileSel, kWeaponClasses, 6,
                            "Profile to edit");
                        auto& prof = gSet.aimProfiles[profileSel];
                        float pfov = prof.fov.load();
                        if (widgets::sliderRow("proffov", "Profile FOV", &pfov, 10.f, 600.f, "%.0f px"))
                            prof.fov = pfov;
                        float psmooth = prof.smooth.load();
                        if (widgets::sliderRow("profsmooth", "Profile smoothing", &psmooth, 1.f, 30.f, "%.1f"))
                            prof.smooth = psmooth;
                        int phit = prof.hitbox.load();
                        if (!nf::aimHitboxValid(phit)) phit = 0;
                        if (widgets::comboRow("profhit", "Profile hitbox", &phit, kHitboxes, nf::aimHitboxCount()))
                            prof.hitbox = phit;
                    }
                    int smoothPct = gSet.aimSmoothPercent.load();
                    if (widgets::sliderIntRow("smoothpct", "Smoothing curve", &smoothPct, 0, 100, "%d %%",
                            "Extra eased settle near the target (0 = legacy behaviour)"))
                        gSet.aimSmoothPercent = smoothPct;
                    static const char* kPriorities[] = { "Crosshair", "Physical", "Visible first", "Low health" };
                    int prio = gSet.aimPriority.load();
                    if (!nf::aimPriorityValid(prio)) prio = 0;
                    if (widgets::comboRow("priority", "Priority", &prio, kPriorities, nf::aimPriorityCount(),
                            "How in-FOV targets are ranked"))
                        gSet.aimPriority = prio; // 1.31
                    widgets::sectionLabel("TRIGGER");
                    static const char* kFireModes[] = { "Hold", "Tap (burst)" }; // 1.90: matches the burst slider
                    int fireMode = gSet.triggerFireMode.load();
                    if (fireMode < 0 || fireMode > 1) fireMode = 0;
                    if (widgets::comboRow("firemode", "Trigger fire mode", &fireMode, kFireModes, 2,
                            "Tap fires a burst per crosshair entry")) // 1.90
                        gSet.triggerFireMode = fireMode; // 1.39
                    if (fireMode == 1) {
                        int tapMs = gSet.triggerTapMs.load();
                        if (widgets::sliderIntRow("tapms", "Tap cadence", &tapMs, 50, 2000, "%d ms",
                                "Minimum time between shots in tap mode"))
                            gSet.triggerTapMs = tapMs; // 1.39
                        int burst = gSet.triggerBurst.load();
                        if (widgets::sliderIntRow("trigburst", "Burst shots", &burst, 1, 5, "%d",
                                "Shots per crosshair entry in tap mode")) // 1.89
                            gSet.triggerBurst = burst;
                    }
                    widgets::sectionLabel("VISUAL");
                    static const char* kFovStyles[] = { "Solid", "Dashed", "Gradient", "RGB rotating" };
                    int fovStyle = gSet.fovCircleStyle.load();
                    if (!nf::fovCircleStyleValid(fovStyle)) fovStyle = 0;
                    if (widgets::comboRow("fovstyle", "FOV circle style", &fovStyle, kFovStyles,
                            nf::fovCircleStyleCount(), "Ring style"))
                        gSet.fovCircleStyle = fovStyle; // 1.38 / 1.86
                    toggle("fovfill", "Filled FOV", gSet.fovFill, "Faint fill inside the FOV circle"); // 1.79
                    toggle("deadzonecircle", "Deadzone circle", gSet.deadzoneCircle,
                        "Draw the deadzone ring around the crosshair"); // 1.79
                    toggle("zenhud", "Zen HUD", gSet.zenHud, "Crosshair and hit marker only - all HUD chrome hidden"); // 1.40
                }
                if (advOnly()) {
                    widgets::sectionLabel("TARGET");
                    toggle("targethud", "Target HUD", gSet.targetHud, "Locked target name and distance chip in the top-left HUD");
                    toggle("prediction", "Prediction", gSet.aimPrediction, "Lead targets that are moving");
                    toggle("projectile", "Projectile lead", gSet.aimProjectile,
                        "Use weapon projectile speed and gravity for bullet drop (experimental)"); // 1.78
                    int leadPct = gSet.aimLeadPct.load();
                    if (widgets::sliderIntRow("leadpct", "Lead strength", &leadPct, 0, 200, "%d %%",
                            "Scale prediction and projectile lead (100 = default, 0 = off)")) // 1.90
                        gSet.aimLeadPct = leadPct;
                    float sticky = gSet.aimSticky.load();
                    if (widgets::sliderRow("sticky", "Sticky px", &sticky, 0.f, 400.f, "%.0f px",
                            "Bonus distance to stay on the current target"))
                        gSet.aimSticky = sticky;
                }
            }
            if (advOnly()) {
                widgets::Card card("humanize", "Humanization", "Natural aim curve, jitter and reaction delay", 3);
                widgets::sectionLabel("AIM FEEL");
                toggle("humanize", "Humanize aim", gSet.humanize, "Eased mouse curve + jitter + reaction delay");
                float jitter = gSet.humanizeJitter.load();
                if (widgets::sliderRow("jitter", "Jitter px", &jitter, 0.f, 3.f, "%.2f px",
                        "Max random offset added to each aim step"))
                    gSet.humanizeJitter = jitter;
                static const char* kCurves[] = { "Linear", "Ease-out", "Ease-in-out" };
                int curve = gSet.humanizeCurve.load();
                if (curve < 0 || curve > 2) curve = 1;
                if (widgets::comboRow("curve", "Curve", &curve, kCurves, 3, "Ease-out: fast start, slow settle"))
                    gSet.humanizeCurve = curve;
                int reaction = gSet.aimReactionMs.load();
                if (widgets::sliderIntRow("reaction", "Reaction ms", &reaction, 0, 600, "%d ms",
                        "Delay before aim starts on a new target"))
                    gSet.aimReactionMs = reaction;
                int switchDelay = gSet.aimSwitchDelayMs.load();
                if (widgets::sliderIntRow("switchdelay", "Switch delay", &switchDelay, 0, 1000, "%d ms",
                        "Extra pause before aim moves to a different target")) // 1.88
                    gSet.aimSwitchDelayMs = switchDelay;
            }
            {
                widgets::Card card("trigger", "Triggerbot", "Fires while a target is inside the trigger radius", 8);
                widgets::sectionLabel("BEHAVIOR");
                toggle("triggerbot", "Triggerbot", gSet.triggerbot, "Hold the trigger key while a target is in range");
                if (advOnly()) {
                    toggle("trigAim", "Trigger only while aiming", gSet.triggerRequireAim,
                        "Fire only while aim is active (key held or latched)");
                    toggle("trigHuman", "Humanize trigger", gSet.triggerHumanize,
                        "Randomized click delay and hold time");
                    toggle("trigvis", "Visible only (trigger)", gSet.triggerVisibleOnly,
                        "Fire only at players the visibility check marks as visible"); // 1.73
                    toggle("trigscope", "Scoped only", gSet.triggerScopedOnly,
                        "Fire only while you are aiming down sights"); // 1.78
                    toggle("trighead", "Head only", gSet.triggerHeadOnly,
                        "Only test the head bone, not the full body"); // 1.78
                    toggle("triglmb", "Never while holding LMB", gSet.triggerNeverWhileLmb,
                        "Do not fire while you hold the left mouse button yourself"); // 1.78
                    toggle("trigshotgun", "Shotgun only", gSet.triggerShotgunOnly,
                        "Fire only while holding a shotgun"); // 1.79
                    toggle("trigreload", "Never while reloading", gSet.triggerNoReload,
                        "Do not fire while your weapon is reloading"); // 1.89
                    widgets::sectionLabel("TIMING");
                } else {
                    widgets::sectionLabel("RANGE");
                }
                float radius = gSet.triggerRadius.load();
                if (widgets::sliderRow("tradius", "Trigger radius", &radius, 1.f, 40.f, "%.1f px"))
                    gSet.triggerRadius = radius;
                if (advOnly()) {
                    float trigMax = gSet.triggerMaxDistance.load();
                    if (widgets::sliderRow("trigmaxdist", "Trigger distance", &trigMax, 0.f, 500.f, "%.0f m",
                            "0 = same as aim max distance")) // 1.79
                        gSet.triggerMaxDistance = trigMax;
                    int delay = gSet.triggerDelay.load();
                    if (widgets::sliderIntRow("tdelay", "Trigger delay", &delay, 0, 1000, "%d ms"))
                        gSet.triggerDelay = delay;
                    int cooldown = gSet.triggerCooldownMs.load();
                    if (widgets::sliderIntRow("tcooldown", "Cooldown ms", &cooldown, 0, 1000, "%d ms",
                            "Minimum time between trigger shots"))
                        gSet.triggerCooldownMs = cooldown; // 1.86
                    int hold = gSet.triggerHoldMs.load();
                    if (widgets::sliderIntRow("thold", "Hold ms", &hold, 15, 300, "%d ms"))
                        gSet.triggerHoldMs = hold;
                    const std::string kAimName = keyName(gSet.aimKey.load());
                    const std::string kAim2Name = keyName(gSet.aimKey2.load());
                    const std::string kTrigName = keyName(gSet.triggerKey.load());
                    noteLine(("Aim key: " + kAimName + " / " + kAim2Name + "  \u00b7  Trigger key: " + kTrigName + "  \u00b7  bind them in Config").c_str());
                }
            }
        }

        if (page == 2) {
            {
                widgets::Card card("radar", "Radar", "Top-down blips; camera-up or north-up", 2);
                widgets::sectionLabel("DISPLAY");
                toggle("radar", "Radar", gSet.radar, "Show the radar map in the chosen corner"); // 1.90
                toggle("radarcompass", "Compass ring", gSet.radarCompass,
                    "N / E / S / W around the radar; N is world +X"); // 1.69
                toggle("radarnorth", "North up", gSet.radarNorthUp,
                    "Keep the map fixed north-up; the player arrow turns with the camera"); // 1.69
                toggle("stormesp", "Storm circle", gSet.stormEsp,
                    "Safe zone and next circle on the radar, plus a zone chip in the HUD"); // 1.74
                toggle("radardist", "Distance labels", gSet.radarDistance,
                    "Show distance next to each player blip on the radar"); // 1.82
                if (advOnly()) {
                    toggle("cone", "View cone", gSet.radarCone, "Shade the area your camera is looking at");
                    if (gSet.radarCone.load()) {
                        int coneLen = gSet.radarConeLength.load();
                        if (widgets::sliderIntRow("conelen", "View cone length", &coneLen, 25, 100, "%d %%",
                                "How far the view cone reaches"))
                            gSet.radarConeLength = coneLen; // 1.86
                    }
                    toggle("smart", "Smart radar", gSet.smartRadar,
                        "Dim blips for players outside the camera view so far/off-screen reads differently");
                    toggle("radarpulse", "Nearest enemy pulse", gSet.radarPulse,
                        "Pulsing ring around the nearest enemy blip (visual only)");
                    toggle("radarloot", "Loot blips", gSet.radarLoot,
                        "Small rarity-colored dots for nearby loot"); // 1.73
                    toggle("radarcont", "Container blips", gSet.radarContainers,
                        "Small squares for chests, ammo boxes, supply drops and vehicles"); // 1.77
                }
                if (advOnly()) {
                    widgets::sectionLabel("STYLE");
                    toggle("radthreat", "Threat ring", gSet.radarThreatOn, "Radar border reddens as the nearest enemy closes"); // 1.46
                    toggle("radartrails", "Radar trails", gSet.radarTrails, "Fading motion trail behind each radar blip"); // 1.35
                    toggle("radargrid", "Grid", gSet.radarGrid, "Faint grid lines inside the radar"); // 1.78
                    toggle("radarrings", "Range rings", gSet.radarRings, "Inner range rings inside the radar"); // 1.86
                    toggle("radarborder", "Border only", gSet.radarBorderOnly,
                        "Draw the radar ring without the dark backdrop"); // 1.86
                    toggle("radarbearing", "Bearing lines", gSet.radarBearing,
                        "Thin lines from the radar center to each player blip"); // 1.83
                    toggle("radaroutline", "Blip outlines", gSet.radarBlipOutline,
                        "Bright outline around each player blip"); // 1.83
                    static const char* kRadarBlipStyles[] = { "Dots", "Arrows", "Both" };
                    int blipStyle = gSet.radarBlipStyle.load();
                    if (!nf::radarBlipStyleValid(blipStyle)) blipStyle = 0;
                    if (widgets::comboRow("radarblipstyle", "Blip style", &blipStyle, kRadarBlipStyles,
                            nf::radarBlipStyleCount(), "Draw player blips as dots, arrows or both"))
                        gSet.radarBlipStyle = blipStyle; // 1.85
                    toggle("radarfade", "Fade with distance", gSet.radarFade,
                        "Fade radar blips as they get farther away"); // 1.85
                    static const char* kRadarCorners[] = { "Bottom left", "Bottom right", "Top left", "Top right" };
                    int corner = gSet.radarCorner.load();
                    if (corner < 0 || corner > 3) corner = 0;
                    if (widgets::comboRow("radarcorner", "Position", &corner, kRadarCorners, 4,
                            "Screen corner for the radar"))
                        gSet.radarCorner = corner; // 1.78
                }
                widgets::sectionLabel("SIZE & RANGE");
                float size = gSet.radarSize.load();
                if (widgets::sliderRow("rsize", "Size", &size, 80.f, 360.f, "%.0f px")) gSet.radarSize = size;
                float range = gSet.radarRange.load();
                if (widgets::sliderRow("rrange", "Range", &range, nf::kRadarRangeMin, nf::kRadarRangeMax, "%.0f m"))
                    gSet.radarRange = range;
                static const char* kRadarShapes[] = { "Circle", "Square" };
                int radarShape = gSet.radarShape.load();
                if (!nf::radarShapeValid(radarShape)) radarShape = 0;
                if (widgets::comboRow("radarshape", "Radar shape", &radarShape, kRadarShapes,
                        nf::radarShapeCount(), "Circle map or square map"))
                    gSet.radarShape = radarShape; // 1.89
                if (advOnly()) {
                    int blipPct = gSet.radarBlipPct.load();
                    if (widgets::sliderIntRow("rblip", "Blip size", &blipPct, 50, 200, "%d %%",
                            "Scale radar player blips"))
                        gSet.radarBlipPct = blipPct; // 1.82
                    int opacity = gSet.radarOpacity.load();
                    if (widgets::sliderIntRow("ropacity", "Background", &opacity, 30, 100, "%d %%",
                            "Radar background opacity"))
                        gSet.radarOpacity = opacity; // 1.82
                }
                noteLine(nf::radarShapeNote(radarShape, advOnly()).c_str()); // 1.90: note follows the shape
            }
            {
                widgets::Card card("radarpreview", "Preview", "Live radar look with the current settings", 2);
                const ImVec2 pvPos = ImGui::GetCursorScreenPos();
                ImDrawList* pdraw = ImGui::GetWindowDrawList();
                const float pvW = widgets::rowWidth();
                const float pvH = 214.f;
                const ImVec2 pvMax(pvPos.x + pvW, pvPos.y + pvH);
                pdraw->AddRectFilledMultiColor(pvPos, pvMax, IM_COL32(24, 28, 38, 235), IM_COL32(20, 24, 34, 235),
                    IM_COL32(10, 12, 17, 240), IM_COL32(10, 12, 17, 240));
                pdraw->AddRect(pvPos, pvMax, theme::col(theme::strokeColor), 12.f, 0, 1.f);
                widgets::drawChip(pdraw, ImVec2(pvPos.x + 12.f, pvPos.y + 10.f), "LIVE", theme::accentBright(), true, 22.f);
                const float radius = 88.f;
                const ImVec2 center(pvPos.x + pvW * 0.5f, pvPos.y + pvH * 0.5f + 2.f);
                const float range = gSet.radarRange.load() <= 0.f ? 100.f : gSet.radarRange.load();
                const State radarState = previewRadarState();
                drawRadarAt(pdraw, center, radius, range, radarState, true);
                const std::string rangeText = nf::distanceLabel(range, gSet.distanceUnit.load()); // 1.86
                char info[64]{};
                std::snprintf(info, sizeof(info), "%.0f px \u00b7 %s", static_cast<double>(gSet.radarSize.load()),
                    rangeText.c_str());
                const ImVec2 iw = widgets::textSize(theme::tinyFont, 12.f, info);
                widgets::text(pdraw, theme::tinyFont, 12.f, ImVec2(pvMax.x - iw.x - 12.f, pvPos.y + 14.f),
                    theme::mutedText, info);
                ImGui::SetCursorScreenPos(ImVec2(pvPos.x, pvPos.y + pvH + 6.f));
                ImGui::Dummy(ImVec2(std::max(1.f, pvW), 2.f));
            }
        }

        if (page == 3) {
            if (advView) {
                widgets::Card card("keys", "Key binds", "Click a pill, then press the new key (Esc cancels)", 9);
                widgets::sectionLabel("MENU & PANIC");
                keybindRow("menu", "Menu key", 0, gSet.menuKey);
                keybindRow("panic", "Panic key", 3, gSet.panicKey);
                keybindRow("panicdis", "Panic disable key", 6, gSet.panicDisableKey); // 1.24
                widgets::sectionLabel("COMBAT");
                keybindRow("aim", "Aim key", 1, gSet.aimKey);
                keybindRow("aim2", "Aim key 2", 10, gSet.aimKey2); // 1.79
                keybindRow("trigger", "Trigger key", 2, gSet.triggerKey);
                keybindRow("aimkey", "Aimbot toggle key", 5, gSet.aimBotToggleKey);
                widgets::sectionLabel("TOGGLES");
                keybindRow("espkey", "ESP toggle key", 4, gSet.espToggleKey);
                keybindRow("xhcycle", "Crosshair cycle key", 7, gSet.crosshairCycleKey); // 1.26
                keybindRow("presetcycle", "Preset cycle key", 8, gSet.presetCycleKey); // 1.30
                keybindRow("radarcycle", "Radar zoom cycle key", 9, gSet.radarCycleKey); // 1.33
                const int bound[] = { gSet.menuKey.load(), gSet.aimKey.load(), gSet.triggerKey.load(),
                    gSet.panicKey.load(), gSet.espToggleKey.load(), gSet.aimBotToggleKey.load(),
                    gSet.panicDisableKey.load(), gSet.crosshairCycleKey.load(),
                    gSet.presetCycleKey.load(), gSet.radarCycleKey.load(), gSet.aimKey2.load() };
                const int conflicts = nf::keyConflictCount(bound, 11);
                if (conflicts > 0)
                    noteLine(("key conflict: " + std::to_string(conflicts) + " shared binding(s)").c_str(), theme::warning);
                noteLine("Panic hides the overlay and stops aim. Panic disable (F12) turns aimbot, triggerbot and ESP off.");
            }
            if (advView) {
                widgets::Card card("offsets", "Offsets", "Public dump merged from itsunderscores/Fortnite-Offsets", 7);
                WIN32_FILE_ATTRIBUTE_DATA info{};
                const std::string offsetsPath = configPath.empty() ? std::string("offsets.json") : configPath;
                const std::wstring widePath = widen(offsetsPath);
                long long mtime = 0;
                if (GetFileAttributesExW(widePath.c_str(), GetFileExInfoStandard, &info)) {
                    const ULARGE_INTEGER stamp{ { info.ftLastWriteTime.dwLowDateTime, info.ftLastWriteTime.dwHighDateTime } };
                    mtime = static_cast<long long>((stamp.QuadPart - 116444736000000000ULL) / 10000000ULL);
                }
                static long long cachedMtime = -1;
                static std::string cachedBuild;
                static double lastCheck = -10.0;
                const double nowTime = ImGui::GetTime();
                if (mtime != cachedMtime || nowTime - lastCheck > 1.0) {
                    cachedMtime = mtime;
                    lastCheck = nowTime;
                    cachedBuild = "fortnite";
                    std::ifstream offsetsFile(offsetsPath);
                    if (offsetsFile) {
                        std::string line;
                        while (std::getline(offsetsFile, line)) {
                            const size_t key = line.find("\"build\"");
                            if (key == std::string::npos) continue;
                            const size_t first = line.find('"', key + 7);
                            const size_t second = first == std::string::npos ? std::string::npos : line.find('"', first + 1);
                            if (first != std::string::npos && second != std::string::npos)
                                cachedBuild = line.substr(first + 1, second - first - 1);
                            break;
                        }
                    }
                }
                const long long now = static_cast<long long>(std::time(nullptr));
                chipRow({ { app::offsetsStatusShort(), offsetStatusColor() }, { cachedBuild, theme::mutedText } });
                noteLine(app::offsetsAgeText(mtime, now, cachedBuild).c_str(), theme::textColor);
                noteLine(app::offsetsStatusText().c_str(), offsetStatusColor());
                widgets::sectionLabel("UPDATES");
                toggle("autoupd", "Auto-update offsets", gSet.autoUpdateOffsets,
                    "Check the public dump at launch and after a patch; pull it only when the build changed");
                toggle("autoupdapp", "Auto-update nightfall", gSet.autoUpdate,
                    "Check GitHub at launch and every 10 min, download, verify and restart on a new release");
                if (widgets::actionButton("Update offsets now", false, 190.f, 32.f, 8))
                    setStatus(app::updateOffsets(configPath) ? "offsets updated - restart to apply" : "offset update failed");
            }
            if (!advView) {
                widgets::Card card("settings", "Settings", "Stored in offsets.json next to the exe", 11);
                widgets::sectionLabel("APPEARANCE");
                {
                    int themeIdx = gSet.themeId.load();
                    if (themeIdx < 0 || themeIdx > 4) themeIdx = 0;
                    labelText("Theme", theme::mutedText);
                    const int picked = themeSwatchRow(themeIdx);
                    if (picked >= 0 && picked != themeIdx) {
                        gSet.themeId = picked;
                        setStatus(std::string("theme: ") + nf::themeName(picked));
                    }
                }
                toggle("reducemotion", "Reduce motion", gSet.reduceMotion, "Snap animations and keep the radar sweep still");
                widgets::sectionLabel("BEHAVIOR");
                toggle("autoplay", "Full auto", gSet.autoPlay,
                    "Attach alone (also after the game restarts) and keep aimbot, triggerbot and ESP on");
                // 1.25: sound alerts + HUD strip toggles (Simple view).
                {
                    toggle("sndalerts", "Sound alerts", gSet.soundAlerts, "Short beep when the trigger fires");
                    int vol = gSet.soundVolume.load();
                    if (gSet.soundAlerts.load() && widgets::sliderIntRow("sndvol", "Beep volume", &vol, 0, 100, "%d %%"))
                        gSet.soundVolume = vol;
                    toggle("hudstrip", "HUD stats strip", gSet.hudStrip, "Small top-centre strip: profile, players, nearest, fps");
                    toggle("selfhud", "Self HUD", gSet.selfHud, "Show your own health, shield and ammo near the bottom"); // 1.90
                    toggle("compassbar", "Compass bar", gSet.compassBar, "Top-centre compass strip with N / E / S / W"); // 1.79
                    toggle("hitmarker", "Hit marker", gSet.hitMarker, "Marker at the crosshair when the trigger fires"); // 1.90
                    toggle("autosave", "Auto-save settings", gSet.autoSave, "Write the config every 30 s when something changed");
                }
                widgets::sectionLabel("ACTIONS");
                if (widgets::actionButton("Save settings", true, 150.f, 32.f, 6))
                    setStatus(app::saveSettings(configPath) ? "settings saved" : "save failed");
                ImGui::SameLine();
                if (widgets::actionButton("Reset to defaults", false, 170.f, 32.f)) {
                    app::resetSettingsDefaults();
                    setStatus(app::saveSettings(configPath) ? "defaults restored" : "reset saved failed");
                }
                noteLine("Switch to Advanced (top bar) for key binds, offsets, profiles and runtime info.");
                noteLine(configPath.c_str());
            }
            if (advView) {
                widgets::Card card("settings", "Settings", "Stored in offsets.json next to the exe");
                widgets::sectionLabel("APPEARANCE");
                {
                    int themeIdx = gSet.themeId.load();
                    if (themeIdx < 0 || themeIdx > 4) themeIdx = 0;
                    labelText("Theme", theme::mutedText);
                    const int picked = themeSwatchRow(themeIdx);
                    if (picked >= 0 && picked != themeIdx) {
                        gSet.themeId = picked;
                        setStatus(std::string("theme: ") + nf::themeName(picked));
                    }
                }
                toggle("reducemotionA", "Reduce motion", gSet.reduceMotion, "Snap animations and keep the radar sweep still");
                toggle("rgbaccent", "RGB accent cycle", gSet.rgbAccent, "Cycle the accent hue through the menu in real time");
                {
                    static const char* kScales[] = { "80%", "90%", "100%", "110%", "120%", "130%", "140%" };
                    static const int kScaleVals[] = { 80, 90, 100, 110, 120, 130, 140 };
                    int si = 2;
                    for (int k = 0; k < 7; ++k) if (kScaleVals[k] == app::gMenuScale.load()) si = k;
                    if (widgets::comboRow("menuscale", "Menu scale", &si, kScales, 7,
                            "Resize the menu window (80-140%)"))
                        app::gMenuScale = kScaleVals[si];
                }
                widgets::sectionLabel("SOUND & HUD");
                // 1.25: sound alerts + HUD strip toggles (Advanced view).
                toggle("sndalertsA", "Sound alerts", gSet.soundAlerts, "Short beep when the trigger fires");
                {
                    int vol = gSet.soundVolume.load();
                    if (gSet.soundAlerts.load() && widgets::sliderIntRow("sndvolA", "Beep volume", &vol, 0, 100, "%d %%"))
                        gSet.soundVolume = vol; // 1.71: volume slider in Advanced too
                }
                toggle("hudstripA", "HUD stats strip", gSet.hudStrip, "Small top-centre strip: profile, players, nearest, fps");
                toggle("selfhudA", "Self HUD", gSet.selfHud, "Show your own health, shield and ammo near the bottom"); // 1.90
                toggle("compassbarA", "Compass bar", gSet.compassBar, "Top-centre compass strip with N / E / S / W"); // 1.79
                toggle("fpsgraphA", "FPS sparkline", gSet.fpsGraph, "Tiny frame-rate graph at the top-left");
                toggle("hitmarkerA", "Hit marker", gSet.hitMarker, "Marker at the crosshair when the trigger fires"); // 1.90
                toggle("fovpulseA", "FOV pulse", gSet.fovPulse, "The FOV circle breathes while a target is locked");
                toggle("streamproofA", "Stream-proof overlay", gSet.streamProof, "Hide the overlay from screenshots and captures");
                toggle("sessionclockA", "Session clock", gSet.sessionClock, "Show how long the overlay has been open in the footer");
                widgets::sectionLabel("BEHAVIOR");
                toggle("autoplay", "Full auto", gSet.autoPlay,
                    "Attach alone (also after the game restarts) and keep aimbot, triggerbot and ESP on");
                toggle("zerodecrypt", "Zero-decrypt names", gSet.zeroDecrypt,
                    "Draw a neutral 'player #N' label when a name is unresolved (no decrypt in render)");
                toggle("nullfallback", "Null bullet fallback", gSet.nullAimFallback,
                    "When aim target is lost, keep a soft fallback target (last locked) instead of dropping aim");
                toggle("autosaveA", "Auto-save settings", gSet.autoSave, "Write the config every 30 s when something changed");
                toggle("autounbindA", "Smart rebind", gSet.autoUnbind, "Rebinding a key frees it from the other slot instead of warning");
                toggle("battlemode", "Battle mode", gSet.battleMode,
                    "Hide loot and container extras while an enemy is close"); // 1.79
                if (gSet.battleMode.load()) {
                    float bmRange = gSet.battleModeRange.load();
                    if (widgets::sliderRow("battlerange", "Battle range", &bmRange, 10.f, 200.f, "%.0f m",
                            "Hide extras when an enemy is inside this distance"))
                        gSet.battleModeRange = bmRange; // 1.79
                }
                widgets::sectionLabel("PERFORMANCE");
                // 1.24: overlay performance sliders (Advanced view).
                {
                    int fps = gSet.fpsCap.load();
                    if (widgets::sliderIntRow("fpscap", "FPS cap", &fps, 30, 240, "%d fps",
                            "Overlay frame cap - lower saves GPU/CPU"))
                        gSet.fpsCap = fps;
                    int rscale = gSet.renderScale.load();
                    if (widgets::sliderIntRow("rscale", "Render scale", &rscale, 50, 150, "%d %%",
                            "Overlay render resolution (50-150%)"))
                        gSet.renderScale = rscale;
                }
                widgets::sectionLabel("ACTIONS");
                if (widgets::actionButton("Save settings", true, 150.f, 32.f, 6))
                    setStatus(app::saveSettings(configPath) ? "settings saved" : "save failed");
                ImGui::SameLine();
                if (widgets::actionButton("Reset to defaults", false, 170.f, 32.f)) {
                    app::resetSettingsDefaults();
                    setStatus(app::saveSettings(configPath) ? "defaults restored" : "reset saved failed");
                }
                noteLine(configPath.c_str());
            }
            // 1.24: profile share in Advanced view: clipboard copy/paste of a
            // "NF1:" + base64(gzip) blob and a JSON file next to the exe.
            if (advView) {
                widgets::Card card("profile", "Profile share", "Move or share the whole setup (keys, ESP, aim, everything)", 8);
                const std::string profFile = exeDir() + "nightfall-profile.txt";
                const float bw = (widgets::rowWidth() - 12.f) * 0.5f;
                widgets::sectionLabel("CLIPBOARD");
                if (widgets::actionButton("Copy profile", false, bw, 30.f, 12)) {
                    const std::string blob = exportProfileBlob();
                    setStatus(copyTextToClipboard(blob) ? "profile copied - paste anywhere" : "clipboard open failed");
                }
                ImGui::SameLine();
                if (widgets::actionButton("Paste profile", false, bw, 30.f, 13)) {
                    const std::string clip = clipboardText();
                    std::string err;
                    if (clip.empty()) setStatus("clipboard has no profile");
                    else if (!importProfileBlobText(clip, err)) setStatus(err);
                    else setStatus(saveSettings(configPath) ? "profile imported from clipboard" : "import save failed");
                }
                widgets::sectionLabel("FILE");
                if (widgets::actionButton("Save to file", false, bw, 30.f, 14))
                    setStatus(exportProfileFile(profFile) ? "profile saved to nightfall-profile.txt" : "profile save failed");
                ImGui::SameLine();
                if (widgets::actionButton("Load from file", false, bw, 30.f, 15)) {
                    std::string err;
                    if (importProfileFile(profFile, err))
                        setStatus(saveSettings(configPath) ? "profile loaded from file" : "import save failed");
                    else
                        setStatus(err);
                }
                noteLine("Copy goes to the clipboard as compressed text; the file lands next to nightfall.exe.");
                // 1.64: three quick slots — one click save/load next to the exe.
                widgets::sectionLabel("QUICK SLOTS");
                {
                    const float sw = (widgets::rowWidth() - 24.f) / 3.f;
                    for (int slot = 1; slot <= 3; ++slot) {
                        const std::string slotPath = profileSlotPath(profFile, slot);
                        const std::string label = std::string("Save S") + std::to_string(slot);
                        if (slot > 1) ImGui::SameLine(); // 1.66: three buttons per row
                        if (widgets::actionButton(label.c_str(), false, sw, 28.f, 14))
                            setStatus(exportProfileFile(slotPath)
                                          ? ("profile saved to slot " + std::to_string(slot)).c_str()
                                          : "slot save failed");
                    }
                    for (int slot = 1; slot <= 3; ++slot) {
                        const std::string slotPath = profileSlotPath(profFile, slot);
                        const std::string label = std::string("Load S") + std::to_string(slot);
                        if (slot > 1) ImGui::SameLine(); // 1.66: first Load starts its own row
                        if (widgets::actionButton(label.c_str(), false, sw, 28.f, 15)) {
                            std::string err;
                            if (importProfileFile(slotPath, err)) {
                                setStatus(saveSettings(configPath)
                                              ? ("profile loaded from slot " + std::to_string(slot)).c_str()
                                              : "import save failed");
                            } else {
                                setStatus(("slot " + std::to_string(slot) + ": " + err).c_str());
                            }
                        }
                    }
                    noteLine("Quick slots land next to nightfall.exe as nightfall-slot-1/2/3.txt.");
                }
            }
        }

        if (page == 4 && !advView) {
            const std::string aboutSub = std::string("nightfall ") + app::versionString() + " - read-only external overlay";
            const app::UpdateCheckView upNow = app::updateCheckView();
            widgets::Card card("about", "About", aboutSub.c_str(), 4);
            widgets::sectionLabel("STATUS");
            {
                char fpsBuf[24]{};
                std::snprintf(fpsBuf, sizeof(fpsBuf), "%.0f fps", static_cast<double>(ImGui::GetIO().Framerate));
                const uint64_t elapsed = static_cast<uint64_t>(ImGui::GetTime());
                chipRow({ { app::offsetsStatusShort(), offsetStatusColor() }, { "read-only", theme::info },
                    { fpsBuf, theme::accentBright() }, { "session " + nf::sessionClockText(elapsed), theme::mutedText } });
            }
            widgets::sectionLabel("DETAILS");
            infoRow("Version", app::versionString());
            infoRow("Offsets", app::offsetsStatusText());
            infoRow("Agent", agentPanelLineCached()); // 1.91: last decision, hit rate, blocked
            infoRow("View", "Simple (toggle Advanced in the top bar)");
            {
                std::string watching;
                {
                    std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                    watching = nf::spectatorListText(gSnapshot.state.spectators, 3);
                }
                infoRow("Spectators", watching.empty() ? "none" : watching);
            }
            widgets::sectionLabel("ACTIONS");
            {
                const float bw = (widgets::rowWidth() - 24.f) / 3.f;
                if (widgets::actionButton("Quit nightfall", false, bw, 32.f, 16, true)) quit = true;
                ImGui::SameLine();
                if (widgets::actionButton("Replay setup", false, bw, 32.f, 17)) {
                    gSet.onboardingDone = false;
                    setStatus("setup wizard reopened");
                }
                ImGui::SameLine();
                if (widgets::actionButton("Check for updates", false, bw, 32.f, 18, false, !upNow.checked))
                    setStatus(app::forceUpdateCheck() ? "checking for updates..." : "update check already running");
            }
            const app::UpdateCheckView up = app::updateCheckView();
            if (!up.checked) {
                widgets::statusBanner("Checking for updates", "Looking at the latest GitHub release.",
                    theme::info, 18, true, widgets::rowWidth());
            } else if (up.restarting) {
                widgets::statusBanner("Update installed", ("Restarting to use " + up.latest).c_str(),
                    theme::accentBright(), 18, true, widgets::rowWidth());
                if (!up.message.empty()) noteLine(up.message.c_str());
            } else if (up.available) {
                const std::string title = "nightfall " + up.latest + " is available";
                widgets::statusBanner(title.c_str(),
                    up.changelog.empty() ? "A new release is ready to install." : up.changelog.c_str(),
                    theme::accentBright(), 18, false, widgets::rowWidth());
                if (widgets::actionButton("Update now", true, 150.f, 32.f, 18)) {
                    const std::string msg = app::applyAvailableUpdate();
                    setStatus(msg);
                    if (app::updateRestartRequested()) app::gStop = true;
                }
            } else if (!up.error.empty()) {
                widgets::statusBanner("Update check failed", up.error.c_str(), theme::danger, 4, false, widgets::rowWidth());
                if (widgets::actionButton("Try again", false, 130.f, 32.f, 17))
                    setStatus(app::forceUpdateCheck() ? "checking for updates..." : "update check already running");
            } else {
                const std::string detail = "nightfall " + up.current + " is the latest version.";
                widgets::statusBanner("Up to date", detail.c_str(), theme::success, 6, false, widgets::rowWidth());
                if (!up.message.empty()) noteLine(up.message.c_str());
            }
        }
        if (page == 4 && advView) {
            // 1.91: repo agent card. One line shows the last decision, hit rate
            // and blocked count; Run cycle and Dry run work on the repo root.
            // 1.92: Confidence row shows per-kind confidence from the memory.
            // 1.93: the note mentions the cooldown backoff.
            // 1.94: the note mentions the 7 day fade for old outcomes.
            {
                widgets::Card card("agent", "Repo agent", "Local self-learning checks: observe, decide, act, learn", 6);
                widgets::sectionLabel("STATUS");
                infoRow("Agent", agentPanelLineCached());
                infoRow("Confidence", agent::confidenceLine());
                infoRow("Memory", "agent-memory.json");
                widgets::sectionLabel("ACTIONS");
                {
                    const float bw = (widgets::rowWidth() - 12.f) * 0.5f;
                    if (widgets::actionButton("Run cycle", true, bw, 30.f, 19)) {
                        agent::Options o;
                        o.root = agent::findRoot();
                        if (o.root.empty()) {
                            setStatus("agent: no repo found");
                        } else {
                            const agent::CycleReport rep = agent::run_cycle(o);
                            setStatus(rep.report_line.c_str());
                            agentPanelLineCached(true);
                        }
                    }
                    ImGui::SameLine();
                    if (widgets::actionButton("Dry run", false, bw, 30.f, 20)) {
                        agent::Options o;
                        o.root = agent::findRoot();
                        o.dryRun = true;
                        if (o.root.empty()) {
                            setStatus("agent: no repo found");
                        } else {
                            const agent::CycleReport rep = agent::run_cycle(o);
                            setStatus(rep.report_line.c_str());
                        }
                    }
                }
                noteLine("Rules only, no LLM. Cooldowns start at 6 hours and double after failed retries. Old outcomes fade over 7 days.");
            }
            std::string players;
            std::string containers;
            bool cameraOk = false;
            nf::SafeZone zone;
            double localX = 0.0, localY = 0.0;
            bool hasLocal = false;
            nf::Vec3 cameraLoc{};
            {
                std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                players = std::to_string(gSnapshot.state.players.size());
                containers = std::to_string(gSnapshot.state.containers.size());
                cameraOk = gSnapshot.state.camera.valid;
                cameraLoc = gSnapshot.state.camera.location;
                zone = gSnapshot.state.zone;
                for (const auto& p : gSnapshot.state.players) {
                    if (p.self && p.hasRoot) { localX = p.root.x; localY = p.root.y; hasLocal = true; break; }
                }
            }
            // 1.75: fall back to the camera when the local root is missing.
            if (!hasLocal && cameraOk) { localX = cameraLoc.x; localY = cameraLoc.y; hasLocal = true; }
            char worldHex[32]{}, pawnHex[32]{}, ctrlHex[32]{}, stateHex[32]{}, targetHex[32]{}, fps[24]{};
            uintptr_t snapWorld = 0, snapPawn = 0, snapState = 0;
            { std::lock_guard<std::mutex> lock(gSnapshot.mtx); snapWorld = gSnapshot.state.world; snapPawn = gSnapshot.state.localPawn; snapState = gSnapshot.state.gameState; }
            std::snprintf(worldHex, sizeof(worldHex), "0x%llX", static_cast<unsigned long long>(snapWorld));
            std::snprintf(pawnHex, sizeof(pawnHex), "0x%llX", static_cast<unsigned long long>(snapPawn));
            std::snprintf(ctrlHex, sizeof(ctrlHex), "0x%llX", static_cast<unsigned long long>(game.controller()));
            std::snprintf(stateHex, sizeof(stateHex), "0x%llX", static_cast<unsigned long long>(snapState));
            std::snprintf(targetHex, sizeof(targetHex), "0x%llX", static_cast<unsigned long long>(gAimTarget.load()));
            std::snprintf(fps, sizeof(fps), "%.0f fps", ImGui::GetIO().Framerate);
            {
                // 1.74: nearby player list, sorted by distance.
                std::vector<nf::NearbyRow> rows;
                {
                    std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                    rows = nf::nearbyPlayerRows(gSnapshot.state.players, 8, gSet.distanceUnit.load()); // 1.86
                }
                widgets::Card card("nearby", "Nearby players", "Closest players in the match, sorted by distance", 5);
                widgets::sectionLabel("CLOSEST");
                if (rows.empty()) {
                    noteLine("No players in the snapshot.");
                } else {
                    for (const auto& row : rows)
                        infoRow(row.name.c_str(), row.detail);
                }
            }
            {
                std::vector<nf::Spectator> spectators;
                {
                    std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                    spectators = gSnapshot.state.spectators;
                }
                widgets::Card card("spectators", "Spectators", "Players watching you right now", 3);
                widgets::sectionLabel("WATCHING");
                if (spectators.empty()) {
                    noteLine("No spectators in the snapshot.");
                } else {
                    for (const auto& s : spectators) {
                        const std::string detail = s.hasPlatform ? nf::platformShortName(s.platform) : "unknown platform";
                        infoRow(s.name.c_str(), detail);
                    }
                }
            }
            {
                widgets::Card card("runtime", "Runtime", "Live snapshot from the read-only worker", 8);
                widgets::sectionLabel("POINTERS");
                infoRow("World", worldHex);
                infoRow("Local pawn", pawnHex);
                infoRow("Controller", ctrlHex);
                infoRow("Game state", stateHex);
                widgets::sectionLabel("STATE");
                infoRow("Players", players);
                infoRow("Containers", containers);
                infoRow("Storm", zone.valid ? nf::zoneChipText(nf::zoneView(zone, localX, localY, hasLocal), gSet.distanceUnit.load()) : "n/a"); // 1.86
                infoRow("Camera", cameraOk ? "ok" : "none");
                {
                    int spectatorCount = -1;
                    std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                    for (const auto& p : gSnapshot.state.players) if (p.self) { spectatorCount = p.spectators; break; }
                    infoRow("Spectators", spectatorCount < 0 ? "n/a" : std::to_string(spectatorCount));
                }
                infoRow("Aim target", targetHex);
                infoRow("Panic", gPanic.load() ? "on" : "off");
                infoRow("Frame rate", fps);
            }
            {
                const std::string aboutSub = std::string("nightfall ") + app::versionString() + " - read-only external overlay";
                const app::UpdateCheckView upNow = app::updateCheckView();
                widgets::Card card("about", "About", aboutSub.c_str(), 4);
                widgets::sectionLabel("DETAILS");
                infoRow("Version", app::versionString());
                infoRow("Offsets", app::offsetsStatusText());
                infoRow("Config", configPath);
                widgets::sectionLabel("ACTIONS");
                {
                    const float bw = (widgets::rowWidth() - 24.f) / 3.f;
                    if (widgets::actionButton("Quit nightfall", false, bw, 32.f, 16, true)) quit = true;
                    ImGui::SameLine();
                    if (widgets::actionButton("Replay setup", false, bw, 32.f, 17)) {
                        gSet.onboardingDone = false;
                        setStatus("setup wizard reopened");
                    }
                    ImGui::SameLine();
                    if (widgets::actionButton("Check for updates", false, bw, 32.f, 18, false, !upNow.checked))
                        setStatus(app::forceUpdateCheck() ? "checking for updates..." : "update check already running");
                }
            }
            {
                const app::UpdateCheckView up = app::updateCheckView();
                widgets::Card updates("updates", "Updates", "GitHub release feed (check at launch, every 10 min and on focus)", 6);
                if (!up.checked) {
                    widgets::statusBanner("Checking for updates", "Looking at the latest GitHub release.",
                        theme::info, 18, true, widgets::rowWidth());
                } else if (up.restarting) {
                    widgets::statusBanner("Update installed", ("Restarting to use " + up.latest).c_str(),
                        theme::accentBright(), 18, true, widgets::rowWidth());
                    if (!up.message.empty()) noteLine(up.message.c_str());
                } else if (up.available) {
                    const std::string title = "nightfall " + up.latest + " is available";
                    widgets::statusBanner(title.c_str(),
                        up.changelog.empty() ? "A new release is ready to install." : up.changelog.c_str(),
                        theme::accentBright(), 18, false, widgets::rowWidth());
                    infoRow("Current", up.current);
                    if (widgets::actionButton("Update now", true, 150.f, 32.f, 18)) {
                        const std::string msg = app::applyAvailableUpdate();
                        setStatus(msg);
                        if (app::updateRestartRequested()) app::gStop = true;
                    }
                } else if (!up.error.empty()) {
                    widgets::statusBanner("Update check failed", up.error.c_str(), theme::danger, 4, false, widgets::rowWidth());
                    if (widgets::actionButton("Try again", false, 130.f, 32.f, 17))
                        setStatus(app::forceUpdateCheck() ? "checking for updates..." : "update check already running");
                } else {
                    const std::string detail = "nightfall " + up.current + " is the latest version.";
                    widgets::statusBanner("Up to date", detail.c_str(), theme::success, 6, false, widgets::rowWidth());
                    if (!up.message.empty()) noteLine(up.message.c_str());
                }
            }
        }

        {
            const unsigned int hits = widgets::matchCount();
            if (widgets::filterActive() && hits == 0) {
                const ImVec2 hintPos = ImGui::GetCursorScreenPos();
                const float w = widgets::rowWidth();
                const float h = 136.f;
                ImDrawList* hdraw = ImGui::GetWindowDrawList();
                hdraw->AddRectFilled(hintPos, ImVec2(hintPos.x + w, hintPos.y + h),
                    theme::col(theme::cardBackground), 14.f);
                hdraw->AddRect(hintPos, ImVec2(hintPos.x + w, hintPos.y + h),
                    theme::col(theme::strokeColor), 14.f, 0, 1.f);
                const ImVec2 c(hintPos.x + w * 0.5f, hintPos.y + 34.f);
                hdraw->AddCircleFilled(c, 18.f, theme::col(theme::accentDim()), 24);
                widgets::drawIcon(hdraw, c, 5, theme::accentBright(), 0.9f);
                const std::string title = "No matches";
                const std::string sub = std::string("Nothing matches \"") + filterBuf + "\".";
                const float tw = widgets::textSize(theme::regularFont, 17.f, title.c_str()).x;
                const float sw = widgets::textSize(theme::smallFont, 14.f, sub.c_str()).x;
                widgets::text(hdraw, theme::regularFont, 17.f,
                    ImVec2(hintPos.x + (w - tw) * 0.5f, hintPos.y + 60.f), theme::textColor, title.c_str());
                widgets::text(hdraw, theme::smallFont, 14.f,
                    ImVec2(hintPos.x + (w - sw) * 0.5f, hintPos.y + 82.f), theme::mutedText, sub.c_str());
                ImGui::SetCursorScreenPos(ImVec2(hintPos.x + (w - 140.f) * 0.5f, hintPos.y + 102.f));
                if (widgets::actionButton("Clear search", false, 140.f, 28.f, 10)) {
                    filterBuf[0] = '\0';
                    widgets::setFilter("");
                }
                ImGui::SetCursorScreenPos(ImVec2(hintPos.x, hintPos.y + h + 8.f));
                ImGui::Dummy(ImVec2(1.f, 0.f));
            }
        }
        // 1.67: bottom padding so the last card can scroll clear of the fade,
        // plus a "more below" flag for the scroll hint.
        ImGui::Dummy(ImVec2(1.f, 34.f));
        moreBelow = ImGui::GetScrollY() < ImGui::GetScrollMaxY() - 2.f;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(); // alpha
    ImGui::PopStyleVar();

    // 1.51: soft fade over the bottom of the scroll area so a row cut by the
    // footer edge never reads as a ghost line. 1.67: taller fade + a small
    // chevron pill when there is more content below.
    {
        const ImVec4 bg = theme::windowBackground;
        const ImU32 clear = IM_COL32(0, 0, 0, 0);
        const ImU32 solid = IM_COL32(static_cast<int>(bg.x * 255.f), static_cast<int>(bg.y * 255.f),
            static_cast<int>(bg.z * 255.f), 245);
        const float fadeH = 30.f;
        const ImVec2 f0(winPos.x + sidebarW + 1.f, bodyBottom - fadeH);
        const ImVec2 f1(winPos.x + winSize.x - 1.f, bodyBottom);
        // Child windows render after the parent list in this ImGui fork, so the
        // fade goes on the foreground list (drawn last, only over this rect).
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilledMultiColor(f0, f1, clear, clear, solid, solid);
        if (moreBelow) {
            const float cx = winPos.x + sidebarW + (winSize.x - sidebarW) * 0.5f;
            const ImVec2 c0(cx - 14.f, bodyBottom - 20.f), c1(cx + 14.f, bodyBottom - 6.f);
            fg->AddRectFilled(c0, c1, theme::col(theme::windowBackground, 0.96f), 7.f);
            fg->AddRect(c0, c1, theme::col(theme::strokeColor), 7.f, 0, 1.f);
            fg->AddLine(ImVec2(cx - 4.f, bodyBottom - 15.f), ImVec2(cx, bodyBottom - 11.f),
                theme::col(theme::mutedText), 1.6f);
            fg->AddLine(ImVec2(cx, bodyBottom - 11.f), ImVec2(cx + 4.f, bodyBottom - 15.f),
                theme::col(theme::mutedText), 1.6f);
        }
    }

    // ---- footer ----
    const float footerY = winPos.y + winSize.y - footerH;
    draw->AddRectFilled(ImVec2(winPos.x, footerY), ImVec2(winPos.x + winSize.x, winPos.y + winSize.y),
        theme::col(theme::headerBackground), 17.f, ImDrawFlags_RoundCornersBottom);
    draw->AddLine(ImVec2(winPos.x, footerY), ImVec2(winPos.x + winSize.x, footerY), theme::col(theme::strokeColor));
    const float footerTextY = footerY + (footerH - 14.f * 1.35f) * 0.5f - 1.f;
    // 1.20: status bar. Left = active page + active preset name. Right = the
    // last status message while it is fresh (opaque up to 2 s, linear fade to
    // 0 at 3 s, statusFadeAlpha) and the offsets / fps / session meta after.
    const double statusAge = ImGui::GetTime() - statusAt;
    const float statusAlpha = status.empty() ? 0.f : nf::statusFadeAlpha(statusAge);
    draw->AddCircleFilled(ImVec2(winPos.x + 20.f, footerY + footerH * 0.5f), 3.f, theme::col(theme::accent()), 10);
    const std::string leftText = std::string(kPageTitles[page]) + "  \u00b7  " + app::presetName(detectPreset());
    const float leftTextW = widgets::textSize(theme::smallFont, 14.f, leftText.c_str()).x;
    widgets::text(draw, theme::smallFont, 14.f, ImVec2(winPos.x + 30.f, footerTextY), theme::textColor, leftText.c_str());
    if (statusAlpha > 0.01f) {
        const ImVec4 statusColor = status.find("failed") != std::string::npos ? theme::danger
            : ((status.find("offsets updated") != std::string::npos || status.find("saved") != std::string::npos)
                    ? theme::success : theme::accentBright());
        const float statusW = widgets::textSize(theme::smallFont, 14.f, status.c_str()).x;
        const float rightLimit = winPos.x + winSize.x - 16.f;
        const float leftLimit = winPos.x + 30.f + leftTextW + 16.f;
        // 1.72: toast pill behind the status text so it reads over the footer.
        const float pillW = statusW + 30.f;
        const float pillX = std::max(leftLimit, rightLimit - pillW);
        const float toastY = footerY + (footerH - 24.f) * 0.5f;
        draw->PushClipRect(ImVec2(leftLimit, footerY), ImVec2(rightLimit, footerY + footerH), true);
        draw->AddRectFilled(ImVec2(pillX, toastY), ImVec2(pillX + pillW, toastY + 24.f),
            theme::col(theme::controlBackground, 0.9f * statusAlpha), 12.f);
        draw->AddRect(ImVec2(pillX, toastY), ImVec2(pillX + pillW, toastY + 24.f),
            theme::col(statusColor, 0.28f * statusAlpha), 12.f, 0, 1.f);
        draw->AddCircleFilled(ImVec2(pillX + 12.f, footerY + footerH * 0.5f), 3.f,
            theme::col(ImVec4(statusColor.x, statusColor.y, statusColor.z, statusAlpha)), 10);
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(pillX + 22.f, footerTextY),
            ImVec4(statusColor.x, statusColor.y, statusColor.z, statusAlpha), status.c_str());
        draw->PopClipRect();
    } else {
        // 1.31: session clock (mm:ss, or h:mm:ss from the first hour) in front of the version line.
        const uint64_t sessionSec = static_cast<uint64_t>((GetTickCount64() - gSessionStartMs) / 1000ULL);
        const std::string rightText = nf::footerMetaText(offShort, ImGui::GetIO().Framerate,
            gSet.sessionClock.load(), sessionSec);
        const float rightW = widgets::textSize(theme::smallFont, 14.f, rightText.c_str()).x;
        widgets::text(draw, theme::smallFont, 14.f, ImVec2(winPos.x + winSize.x - rightW - 16.f, footerTextY),
            theme::mutedText, rightText.c_str());
    }

    // 1.72: crisp 1 px window border and a top inner highlight so the panel
    // reads as a real surface over the game.
    draw->AddRect(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y),
        theme::col(theme::strokeColor, 0.95f), 18.f, 0, 1.f);
    draw->AddRectFilled(ImVec2(winPos.x + 18.f, winPos.y + 1.f), ImVec2(winPos.x + winSize.x - 18.f, winPos.y + 2.f),
        theme::col(ImVec4(1.f, 1.f, 1.f, 0.08f)), 1.f);

    // 1.24: panic-disable flash: an accent outline pulses around the menu for
    // 1.5 s after the panic disable key fires (same envelope as the HUD banner).
    {
        const float flashAlpha = nf::panicFlashAlpha(ImGui::GetTime() - gPanicFlashAt.load());
        if (flashAlpha > 0.01f)
            draw->AddRect(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y),
                theme::col(theme::accentBright(), flashAlpha), 18.f, 0, 2.5f);
    }

    // 1.20: keyboard shortcuts. Polled with keyDown() + own edge detection (the
    // vendored ImGui predates IsKeyChordPressed), and only while no text input
    // (search box, name filter) or model widget is active: Ctrl+Z / Ctrl+Y in a
    // text field must stay a text edit, not a settings undo.
    {
        std::string afterFrame = snapshotState();
        static bool prevZ = false, prevY = false, prevTab = false, prevDigits[5]{};
        static bool suppressTab = false, suppressDigits = false;
        const bool ctrl = keyDown(VK_CONTROL) || keyDown(VK_RCONTROL);
        const bool shift = keyDown(VK_SHIFT) || keyDown(VK_LSHIFT) || keyDown(VK_RSHIFT);
        const bool zDown = keyDown('Z'), yDown = keyDown('Y');
        const bool zEdge = zDown && !prevZ, yEdge = yDown && !prevY;
        const bool tabDown = keyDown(VK_TAB);
        const bool tabEdge = tabDown && !prevTab;
        bool digitEdge[5]{};
        bool anyDigitDown = false;
        for (int i = 0; i < 5; ++i) {
            const bool d = keyDown('1' + i);
            digitEdge[i] = d && !prevDigits[i];
            anyDigitDown = anyDigitDown || d;
            prevDigits[i] = d;
        }
        prevZ = zDown; prevY = yDown; prevTab = tabDown;

        const bool typing = ImGui::IsAnyItemActive() || capture().slot >= 0;
        if (typing) {
            // A chord pressed while typing belongs to the text field; the rest
            // of that Tab / digit hold is swallowed so it doesn't fire on release.
            suppressTab = suppressTab || tabDown;
            suppressDigits = suppressDigits || digitEdge[0] || digitEdge[1] || digitEdge[2] || digitEdge[3] || digitEdge[4];
        }
        if (!tabDown) suppressTab = false;
        if (!anyDigitDown) suppressDigits = false;

        bool undoFired = false;
        if (ctrl && !typing) {
            if (zEdge && shift) {
                undoFired = true;
                if (undoStep(afterFrame, true)) setStatus("redo");
            } else if (zEdge) {
                undoFired = true;
                if (undoStep(afterFrame, false)) setStatus("undo");
            } else if (yEdge) {
                undoFired = true;
                if (undoStep(afterFrame, true)) setStatus("redo");
            }
        }
        if (!undoFired) gUndo.commit(afterFrame);

        // Ctrl+1..5 switches page, Ctrl+Tab cycles to the next page.
        if (ctrl && !typing) {
            for (int i = 0; i < 5; ++i) {
                const int target = nf::pageForShortcut(i + 1, 5);
                if (digitEdge[i] && !suppressDigits && target >= 0) {
                    page = target;
                    filterBuf[0] = '\0';
                    widgets::setFilter("");
                }
            }
            if (tabEdge && !suppressTab) {
                page = (page + 1) % 5;
                filterBuf[0] = '\0';
                widgets::setFilter("");
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar(); // open alpha

    // 1.20: first-run quick setup wizard overlay. Drawn in its own window after
    // the menu so it sits on top and captures the mouse, but positioned and
    // sized to the nightfall window bounds with a dim rect over the page and an
    // InvisibleButton covering the whole overlay to block clicks underneath.
    const bool wizardActive = !gSet.onboardingDone.load() && !widgets::filterActive();
    if (!wizardActive) {
        wizardWasActive = false;
    } else {
        if (!wizardWasActive) { wizardStep = 0; wizardWasActive = true; }
        wizardStep = nf::wizardNextStep(wizardStep, 0, 3);
        ImGui::SetNextWindowPos(winPos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(winSize, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
        ImGui::Begin("##wizardOverlay", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
            | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImDrawList* odraw = ImGui::GetWindowDrawList();
        odraw->AddRectFilled(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y),
            IM_COL32(4, 5, 8, 155), 16.f);
        ImGui::SetCursorScreenPos(winPos);
        ImGui::InvisibleButton("##wizardBlock", winSize);

        const float cardW = 500.f, cardH = 436.f;
        const ImVec2 cardPos(winPos.x + (winSize.x - cardW) * 0.5f, winPos.y + (winSize.y - cardH) * 0.5f);
        const ImVec2 cardMax(cardPos.x + cardW, cardPos.y + cardH);
        odraw->AddRectFilled(ImVec2(cardPos.x + 5.f, cardPos.y + 9.f), ImVec2(cardMax.x + 5.f, cardMax.y + 9.f),
            IM_COL32(0, 0, 0, 90), 18.f);
        odraw->AddRectFilled(cardPos, cardMax, theme::col(theme::windowBackground), 18.f);
        odraw->AddRectFilled(cardPos, cardMax, theme::col(theme::cardBackground), 18.f);
        odraw->AddRectFilled(cardPos, ImVec2(cardMax.x, cardPos.y + 48.f),
            theme::col(ImVec4(1.f, 1.f, 1.f, 0.025f)), 18.f, ImDrawFlags_RoundCornersTop);
        odraw->AddRect(cardPos, cardMax, theme::col(theme::accentLine()), 18.f, 0, 1.2f);

        ImGui::SetCursorScreenPos(cardPos);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.f, 20.f));
        ImGui::BeginChild("##wizardCard", ImVec2(cardW, cardH), false,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* wdraw = ImGui::GetWindowDrawList();
        const float leftX = cardPos.x + 24.f;
        const float innerW = cardW - 48.f;
        const float topY = cardPos.y + 20.f;

        widgets::text(wdraw, theme::labelFont, 12.f, ImVec2(leftX, topY + 2.f), theme::accent(), "QUICK SETUP");
        {
            // 1.72: three labelled progress segments instead of plain dots.
            static const char* kStepLabels[] = { "Preset", "Essentials", "Offsets" };
            const float stepW = 56.f, gap = 6.f;
            float dx = cardPos.x + cardW - 24.f - (3.f * stepW + 2.f * gap);
            for (int i = 0; i < 3; ++i) {
                const bool current = i == wizardStep;
                const bool done = i < wizardStep;
                const ImVec4 dc = current ? theme::accentBright() : (done ? theme::accent() : theme::mutedText);
                const float da = current ? 1.f : (done ? 0.8f : 0.28f);
                wdraw->AddRectFilled(ImVec2(dx, topY + 2.f), ImVec2(dx + stepW, topY + 6.f), theme::col(dc, da), 2.f);
                const ImVec2 ls = widgets::textSize(theme::tinyFont, 12.f, kStepLabels[i]);
                widgets::text(wdraw, theme::tinyFont, 12.f, ImVec2(dx + (stepW - ls.x) * 0.5f, topY + 10.f),
                    theme::col(dc, da), kStepLabels[i]);
                dx += stepW + gap;
            }
        }
        const int safeStep = wizardStep < 0 || wizardStep > 2 ? 0 : wizardStep;
        const std::string title = nf::wizardStepTitle(safeStep);
        widgets::text(wdraw, theme::titleFont, 24.f, ImVec2(leftX, topY + 24.f), theme::textColor, title.c_str());
        static const char* kWizardSubs[] = {
            "Start from a preset - tune everything later in Config.",
            "The essentials in one place. Each can be changed on its page.",
            "Offsets and the one safety switch worth knowing about."
        };
        widgets::text(wdraw, theme::smallFont, 14.f, ImVec2(leftX, topY + 56.f), theme::mutedText,
            kWizardSubs[safeStep]);
        wdraw->AddRectFilledMultiColor(ImVec2(leftX, topY + 82.f), ImVec2(leftX + innerW, topY + 83.f),
            theme::col(theme::accent(), 0.35f), theme::col(theme::strokeColor, 0.8f),
            theme::col(theme::strokeColor, 0.8f), theme::col(theme::accent(), 0.35f));

        const float bodyY = topY + 92.f;
        const auto toggleW = [](const char* key, const char* label, std::atomic<bool>& target, const char* desc) {
            bool value = target.load();
            if (widgets::toggleRow(key, label, &value, desc)) target = value;
        };
        auto finishWizard = [&](const char* statusText) {
            gSet.onboardingDone = true;
            app::saveSettings(configPath);
            setStatus(statusText);
        };

        if (safeStep == 0) {
            static const char* kPresets[] = { "Legit", "Legit+", "Semi-rage", "Rage" };
            static const char* kPresetDescs[] = {
                "Subtle aim only. Small FOV, heavy smoothing.",
                "Light ESP, radar and humanized aim.",
                "Full ESP, wide FOV, fast aim and triggerbot.",
                "Max FOV, instant aim, triggerbot on."
            };
            const int active = detectPreset();
            const float bw = (innerW - 10.f) * 0.5f;
            for (int i = 0; i < 4; ++i) {
                const float bx = leftX + (i % 2) * (bw + 10.f);
                const float by = bodyY + (i / 2) * 74.f;
                ImGui::SetCursorScreenPos(ImVec2(bx, by));
                ImGui::PushID(200 + i);
                if (widgets::presetCard("##wizpreset", kPresets[i], kPresetDescs[i], active == i, bw, 64.f)) {
                    applyPreset(i);
                    setStatus(std::string("preset: ") + kPresets[i] + " (saved)");
                }
                ImGui::PopID();
            }
            const int show = active >= 0 && active < 4 ? active : 0;
            widgets::text(wdraw, theme::labelFont, 12.f, ImVec2(leftX, bodyY + 158.f), theme::accent(), "PLAYSTYLE");
            widgets::text(wdraw, theme::regularFont, 17.f, ImVec2(leftX, bodyY + 176.f), theme::textColor,
                kPresets[show]);
            widgets::text(wdraw, theme::smallFont, 14.f, ImVec2(leftX, bodyY + 202.f), theme::mutedText,
                kPresetDescs[show]);
            widgets::text(wdraw, theme::smallFont, 14.f, ImVec2(leftX, bodyY + 228.f), theme::mutedText,
                "Not sure? Pick Legit+ and adjust later. Nothing is locked in.");
        } else if (safeStep == 1) {
            ImGui::PushID("wizard");
            ImGui::SetCursorScreenPos(ImVec2(leftX, bodyY));
            toggleW("esp", "ESP overlay", gSet.esp, "Master switch for boxes, skeleton, names and markers");
            toggleW("box", "Boxes", gSet.box, "Foot-based box around each visible player");
            toggleW("names", "Names", gSet.names, "Player names above the head");
            toggleW("skeleton", "Skeleton", gSet.skeleton, "Bone lines for the tracked bones");
            toggleW("radar", "Radar", gSet.radar, "Top-down blip radar in the bottom-left corner");
            toggleW("teamcheck", "Team filter", gSet.teamCheck, "Hide players on your own team");
            ImGui::PopID();
        } else {
            widgets::drawChip(wdraw, ImVec2(leftX, bodyY), app::offsetsStatusShort().c_str(), offsetStatusColor(), true, 24.f);
            static const char* kOffsetLines[] = {
                "Offsets are synced from the public offsets feed",
                "(itsunderscores/Fortnite-Offsets) and validated before",
                "they are written. Auto-update checks once at launch",
                "and only pulls a new build when Fortnite patched."
            };
            for (int i = 0; i < 4; ++i)
                widgets::text(wdraw, theme::smallFont, 14.f, ImVec2(leftX, bodyY + 36.f + i * 20.f),
                    theme::textColor, kOffsetLines[i]);
            ImGui::PushID("wizard");
            ImGui::SetCursorScreenPos(ImVec2(leftX, bodyY + 126.f));
            toggleW("autoupd", "Auto-update offsets at startup", gSet.autoUpdateOffsets,
                "Check the public dump once at launch and pull it only when the build changed");
            ImGui::PopID();
            const float btnY = bodyY + 184.f;
            ImGui::SetCursorScreenPos(ImVec2(leftX, btnY));
            if (widgets::actionButton("Open Config", false, 148.f, 34.f, 3)) {
                finishWizard("setup complete - config opened");
                page = 3;
                lastPage = -1; // snap the sidebar pill to Config
            }
            ImGui::SetCursorScreenPos(ImVec2(leftX + 158.f, btnY));
            if (widgets::actionButton("Finish", true, 120.f, 34.f, 6))
                finishWizard("setup complete");
        }

        const float footerLineY = cardPos.y + cardH - 58.f;
        wdraw->AddLine(ImVec2(leftX, footerLineY), ImVec2(leftX + innerW, footerLineY),
            theme::col(theme::strokeColor));
        const float navY = footerLineY + 14.f;
        if (safeStep == 0) {
            ImGui::SetCursorScreenPos(ImVec2(leftX, navY));
            if (widgets::actionButton("Skip", false, 96.f, 32.f))
                finishWizard("setup skipped");
        } else if (safeStep > 0) {
            ImGui::SetCursorScreenPos(ImVec2(leftX, navY));
            if (widgets::actionButton("Back", false, 96.f, 32.f))
                wizardStep = nf::wizardNextStep(wizardStep, -1, 3);
        }
        if (safeStep < 2) {
            ImGui::SetCursorScreenPos(ImVec2(leftX + innerW - 104.f, navY));
            if (widgets::actionButton("Next", true, 104.f, 32.f))
                wizardStep = nf::wizardNextStep(wizardStep, 1, 3);
        } else {
            const char* hint = "Esc finishes setup";
            const float hw = widgets::textSize(theme::smallFont, 14.f, hint).x;
            widgets::text(wdraw, theme::smallFont, 14.f, ImVec2(leftX + innerW - hw, navY + 8.f),
                theme::mutedText, hint);
        }

        // Esc also finishes the wizard (and saves the flag).
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            gSet.onboardingDone = true;
            app::saveSettings(configPath);
            setStatus("setup complete");
        }

        ImGui::EndChild();
        ImGui::PopStyleVar(); // child padding
        ImGui::End();
        ImGui::PopStyleVar(); // overlay padding
    }
}

} // namespace app
