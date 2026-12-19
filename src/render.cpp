#include "app.hpp"
#include "espmodel.hpp"
#include "selfupdate.hpp"
#include "theme.hpp"
#include "widgets.hpp"

#include <imgui.h>
#include <windows.h>

#include <cmath>
#include <ctime>
#include <fstream>
#include <cstdio>

namespace app {

namespace {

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

ImU32 teamColor(int team)
{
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

const char* keyName(int vk)
{
    static char buffer[24];
    switch (vk) {
    case VK_LBUTTON: return "MOUSE1";
    case VK_RBUTTON: return "MOUSE2";
    case VK_MBUTTON: return "MOUSE3";
    case VK_XBUTTON1: return "MOUSE4";
    case VK_XBUTTON2: return "MOUSE5";
    case VK_INSERT: return "INSERT";
    case VK_DELETE: return "DELETE";
    case VK_HOME: return "HOME";
    case VK_END: return "END";
    case VK_PRIOR: return "PGUP";
    case VK_NEXT: return "PGDN";
    case VK_SPACE: return "SPACE";
    case VK_LSHIFT: return "LSHIFT";
    case VK_RSHIFT: return "RSHIFT";
    case VK_LCONTROL: return "LCTRL";
    case VK_RCONTROL: return "RCTRL";
    case VK_TAB: return "TAB";
    case VK_CAPITAL: return "CAPS";
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        std::snprintf(buffer, sizeof(buffer), "F%d", vk - VK_F1 + 1);
        return buffer;
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        buffer[0] = static_cast<char>(vk);
        buffer[1] = '\0';
        return buffer;
    }
    std::snprintf(buffer, sizeof(buffer), "VK 0x%02X", vk);
    return buffer;
}

void pollKeyCapture()
{
    KeyCapture& state = capture();
    for (int vk = 1; vk < kVkCount; ++vk) {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (state.slot >= 0 && down && !state.previous[vk]) {
            if (vk != VK_ESCAPE) {
                if (state.slot == 0) gSet.menuKey = vk;
                else if (state.slot == 1) gSet.aimKey = vk;
                else if (state.slot == 2) gSet.triggerKey = vk;
                else if (state.slot == 3) gSet.panicKey = vk;
                else if (state.slot == 4) gSet.espToggleKey = vk;
                else if (state.slot == 5) gSet.aimBotToggleKey = vk;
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
    ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.f, 1.f), "%s", keyName(binding.load()));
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
    return nf::visiblePlayer(p.self, p.dying, p.bot, p.dbno, p.team, myTeam,
        gSet.teamCheck.load(), gSet.showBots.load(), gSet.showDbno.load(),
        p.distance, gSet.maxDistance.load(), p.visible, gSet.visibleOnly.load());
}

} // namespace

void drawHud(const State& state)
{
    if (!gSet.hud.load() || gPanic.load()) return;

    size_t alive = 0;
    for (const auto& p : state.players)
        if (!p.self && !p.dying) ++alive;

    char text[224]{};
    std::snprintf(text, sizeof(text), "nightfall  world %s  players %zu  camera %s  %.0f fps",
        state.world ? "ok" : "none", alive, state.camera.valid ? "ok" : "none",
        ImGui::GetIO().Framerate);

    const bool inMatch = state.world != 0 && state.listOk && !state.players.empty();
    const ImU32 color = !state.world ? IM_COL32(255, 190, 80, 235)
                                     : (inMatch ? IM_COL32(120, 230, 150, 235) : IM_COL32(255, 120, 110, 235));
    const char* hint = "";
    if (!state.world) hint = "no world - launch Fortnite, then run --update-offsets after a patch";
    else if (!state.listOk) hint = "player list unreadable - run --update-offsets";
    else if (state.players.empty()) hint = "in lobby? waiting for a match";
    else if (!state.camera.valid) hint = "camera unresolved";

    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const ImVec2 at(18.f, 14.f);
    ImFont* font = theme::mediumFont;
    const ImVec2 size = font ? font->CalcTextSizeA(21.f, 100000.f, 0.f, text)
                             : ImGui::CalcTextSize(text);
    draw->AddRectFilled(ImVec2(at.x - 8.f, at.y - 5.f),
        ImVec2(at.x + size.x + 8.f, at.y + size.y + 5.f), IM_COL32(0, 0, 0, 140), 4.f);
    if (font) draw->AddText(font, 21.f, at, color, text);
    else draw->AddText(at, color, text);
    if (*hint) {
        const ImVec2 hintAt(at.x, at.y + size.y + 2.f);
        if (font) draw->AddText(font, 21.f, hintAt, color, hint);
        else draw->AddText(hintAt, color, hint);
    }

    // 1.5: hotkey hint strip at the bottom left, built from the live binds.
    // keyName() reuses a static buffer, so copy each name before concatenating.
    const std::string kMenu = keyName(gSet.menuKey.load());
    const std::string kPanic = keyName(gSet.panicKey.load());
    const std::string kEsp = keyName(gSet.espToggleKey.load());
    const std::string kAimbot = keyName(gSet.aimBotToggleKey.load());
    const std::string kAim = keyName(gSet.aimKey.load());
    const std::string keys = "menu " + kMenu + "   panic " + kPanic + "   esp " + kEsp
        + "   aim " + kAimbot + "   aim key " + kAim;
    const ImVec2 keyPos(18.f, ImGui::GetIO().DisplaySize.y - 30.f);
    draw->AddRectFilled(ImVec2(keyPos.x - 8.f, keyPos.y - 4.f),
        ImVec2(keyPos.x + ImGui::CalcTextSize(keys.c_str()).x + 8.f, keyPos.y + 20.f),
        IM_COL32(0, 0, 0, 130), 4.f);
    draw->AddText(keyPos, IM_COL32(225, 228, 235, 210), keys.c_str());
}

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

    if (gSet.aimbot.load() && gSet.fovCircle.load()) {
        draw->AddCircle(ImVec2(cx, cy), gSet.aimFov.load(), IM_COL32(255, 200, 60, 55), 64, 1.4f);
        draw->AddCircleFilled(ImVec2(cx, cy), 2.f, IM_COL32(255, 200, 60, 180));
    }

    // Skeleton joints in BoneSlot order: head, neck, spine, pelvis, arms, legs.
    static const int kLinks[][2] = {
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

    for (const auto& p : st.players) {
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
        const ImU32 color = locked ? IM_COL32(255, 205, 70, 255) : teamColor(p.team);

        // 1.4: ESP parity pack. Box style (full / corner / filled) and badges
        // (BOT, KNOCKED) so the overlay carries the same information as the
        // popular external references.
        const int style = gSet.boxStyle.load(); // 0 full, 1 corners, 2 filled
        const ImU32 fill = locked ? IM_COL32(255, 205, 70, 26) : ((color & 0x00FFFFFFu) | (30u << 24));
        if (gSet.box.load()) {
            if (style == 2) draw->AddRectFilled(ImVec2(left, top), ImVec2(left + boxWidth, bottom), fill, 0.f);
            if (style == 0 || style == 2) {
                draw->AddRect(ImVec2(left, top), ImVec2(left + boxWidth, bottom), color, 0.f, 0,
                    locked ? 2.4f : 1.6f);
            } else {
                // Corners: four L-shaped brackets.
                const float arm = std::max(4.f, std::min(boxWidth, boxHeight) * 0.28f);
                const float thick = locked ? 2.2f : 1.5f;
                draw->AddLine(ImVec2(left, top), ImVec2(left + arm, top), color, thick);
                draw->AddLine(ImVec2(left, top), ImVec2(left, top + arm), color, thick);
                draw->AddLine(ImVec2(left + boxWidth - arm, top), ImVec2(left + boxWidth, top), color, thick);
                draw->AddLine(ImVec2(left + boxWidth, top), ImVec2(left + boxWidth, top + arm), color, thick);
                draw->AddLine(ImVec2(left, bottom), ImVec2(left + arm, bottom), color, thick);
                draw->AddLine(ImVec2(left, bottom - arm), ImVec2(left, bottom), color, thick);
                draw->AddLine(ImVec2(left + boxWidth - arm, bottom), ImVec2(left + boxWidth, bottom), color, thick);
                draw->AddLine(ImVec2(left + boxWidth, bottom - arm), ImVec2(left + boxWidth, bottom), color, thick);
            }
            const float tick = boxWidth * 0.28f;
            const ImU32 edge = IM_COL32(0, 0, 0, 120);
            draw->AddLine(ImVec2(left, top), ImVec2(left + tick, top), edge, 1.f);
            draw->AddLine(ImVec2(left + boxWidth - tick, bottom), ImVec2(left + boxWidth, bottom), edge, 1.f);
        }

        if (gSet.badges.load() && (p.bot || p.dbno)) {
            const char* badge = p.dbno ? "KNOCKED" : "BOT";
            const ImVec2 size = ImGui::CalcTextSize(badge);
            const ImVec2 at(left + boxWidth * 0.5f - size.x * 0.5f, top - size.y - (gSet.names.load() ? 18.f : 2.f));
            const ImU32 badgeColor = p.dbno ? IM_COL32(255, 150, 70, 240) : IM_COL32(160, 170, 185, 220);
            draw->AddText(ImVec2(at.x + 1.f, at.y + 1.f), IM_COL32(0, 0, 0, 190), badge);
            draw->AddText(at, badgeColor, badge);
        }

        if (gSet.skeleton.load()) {
            ImVec2 points[nf::kBoneSlots];
            bool ok[nf::kBoneSlots]{};
            for (int slot = 0; slot < nf::kBoneSlots; ++slot) {
                if (!p.hasBone[slot]) continue;
                ok[slot] = nf::worldToScreen(st.camera, p.bones[slot], width, height,
                    points[slot].x, points[slot].y);
            }
            for (const auto& link : kLinks) {
                if (ok[link[0]] && ok[link[1]])
                    draw->AddLine(points[link[0]], points[link[1]], color, 1.3f);
            }
        }

        if (gSet.snaplines.load())
            draw->AddLine(ImVec2(cx, display.y), ImVec2(rx, bottom), color, 1.2f);

        if (gSet.names.load()) {
            const ImVec2 textSize = ImGui::CalcTextSize(p.name.c_str());
            draw->AddText(ImVec2(rx - textSize.x * 0.5f, top - textSize.y - 2.f),
                IM_COL32(0, 0, 0, 180), p.name.c_str());
            draw->AddText(ImVec2(rx - textSize.x * 0.5f, top - textSize.y - 3.f), color, p.name.c_str());
        }

        if (gSet.distance.load()) {
            char text[48]{};
            std::snprintf(text, sizeof(text), "%.0f m", p.distance);
            const ImVec2 textSize = ImGui::CalcTextSize(text);
            draw->AddText(ImVec2(rx - textSize.x * 0.5f, bottom + 2.f), color, text);
        }

        if (gSet.headDot.load()) {
            draw->AddCircleFilled(ImVec2(hx, hy), 2.5f, color);
            draw->AddCircle(ImVec2(hx, hy), 4.f, IM_COL32(0, 0, 0, 150), 12, 1.0f);
        }

        if (locked) {
            draw->AddCircle(ImVec2(hx, hy), 5.f, IM_COL32(255, 205, 70, 220), 12, 1.6f);
        }
    }
}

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

    const float rad = static_cast<float>(st.camera.angles.y) * 3.14159265f / 180.f;
    const nf::Vec3 forward{ std::sin(rad), std::cos(rad), 0.0 };
    const nf::Vec3 right{ std::cos(rad), -std::sin(rad), 0.0 };

    const float size = gSet.radarSize.load();
    const float range = gSet.radarRange.load() <= 0.f ? 100.f : gSet.radarRange.load();
    const float radius = size * 0.5f;
    const int myTeam = findLocalTeam(st);

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 center(24.f + radius, display.y - 24.f - radius);

    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddCircleFilled(center, radius, IM_COL32(8, 10, 12, 150), 64);
    draw->AddCircle(center, radius, IM_COL32(235, 235, 235, 70), 64, 1.5f);
    draw->AddCircle(center, radius * 0.5f, IM_COL32(235, 235, 235, 35), 64, 1.f);

    if (gSet.radarCone.load() && st.camera.valid) {
        const float aspect = display.y > 1.f ? display.x / display.y : 1.6f;
        const float halfY = st.camera.fov * 0.5f * 3.14159265f / 180.f;
        float halfAngle = std::atan(std::tan(halfY) * aspect);
        if (halfAngle > 1.5f) halfAngle = 1.5f;
        if (halfAngle < 0.1f) halfAngle = 0.1f;
        const ImVec2 leftEdge(center.x - std::sin(halfAngle) * radius, center.y - std::cos(halfAngle) * radius);
        const ImVec2 rightEdge(center.x + std::sin(halfAngle) * radius, center.y - std::cos(halfAngle) * radius);
        draw->AddTriangleFilled(center, leftEdge, rightEdge, IM_COL32(120, 190, 255, 26));
        draw->AddLine(center, leftEdge, IM_COL32(120, 190, 255, 90), 1.f);
        draw->AddLine(center, rightEdge, IM_COL32(120, 190, 255, 90), 1.f);
    }

    for (const auto& p : st.players) {
        if (!visiblePlayer(p, myTeam) || !p.hasRoot) continue;
        const nf::Vec3 delta = p.root - origin;
        const float lx = static_cast<float>(delta.x * right.x + delta.y * right.y);
        const float lz = static_cast<float>(delta.x * forward.x + delta.y * forward.y);
        const float metresX = lx / 100.f;
        const float metresZ = lz / 100.f;
        // 1.4: circular clamp (radarBlip) instead of the old square cull; blips
        // beyond range sit on the rim.
        const nf::RadarBlip blip = nf::radarBlip(metresX, metresZ, range);

        const bool locked = gAimTarget.load() != 0 && p.pawn == gAimTarget.load();
        const ImVec2 at(center.x + blip.x * radius, center.y - blip.y * radius);
        if (blip.onEdge) {
            draw->AddCircleFilled(at, locked ? 4.f : 3.f, teamColor(p.team));
            draw->AddCircle(at, locked ? 6.f : 5.f, IM_COL32(255, 255, 255, 90), 12, 1.f);
        } else {
            draw->AddCircleFilled(at, locked ? 5.f : 3.5f,
                locked ? IM_COL32(255, 205, 70, 255) : teamColor(p.team));
        }
    }

    draw->AddTriangleFilled(ImVec2(center.x, center.y - 7.f),
        ImVec2(center.x - 5.f, center.y + 5.f), ImVec2(center.x + 5.f, center.y + 5.f),
        IM_COL32(255, 255, 255, 220));
}

void drawMenu(const nf::Game& game, const std::string& configPath, bool menuOpen, bool& quit)
{
    if (!menuOpen) return;
    pollKeyCapture();

    static std::string status;
    ImGui::SetNextWindowSize(ImVec2(540, 630), ImGuiCond_FirstUseEver);
    ImGui::Begin("nightfall", nullptr, ImGuiWindowFlags_NoCollapse);

    static int page = 0;
    const char* pages[] = { "Visuals", "Aimbot", "Radar", "Config", "Info" };
    for (int i = 0; i < 5; ++i) {
        if (i) ImGui::SameLine(0.f, 4.f);
        widgets::tab("menu", pages[i], &page, i);
    }
    widgets::tabUnderline("menu", page);
    ImGui::Dummy(ImVec2(0.f, 6.f));

    ImGui::BeginChild("page", ImVec2(0.f, 455.f));
    {
        if (page == 0) {
            bool esp = gSet.esp.load();
            if (ImGui::Checkbox("ESP", &esp)) gSet.esp = esp;
            bool box = gSet.box.load();
            if (ImGui::Checkbox("Boxes", &box)) gSet.box = box;
            bool skel = gSet.skeleton.load();
            if (ImGui::Checkbox("Skeleton", &skel)) gSet.skeleton = skel;
            bool names = gSet.names.load();
            if (ImGui::Checkbox("Names", &names)) gSet.names = names;
            bool dist = gSet.distance.load();
            if (ImGui::Checkbox("Distance", &dist)) gSet.distance = dist;
            bool snap = gSet.snaplines.load();
            if (ImGui::Checkbox("Snaplines", &snap)) gSet.snaplines = snap;
            bool headDot = gSet.headDot.load();
            if (ImGui::Checkbox("Head dot", &headDot)) gSet.headDot = headDot;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Small dot on each visible player's head");
            // 1.4: box style (full / corners / filled) and BOT / KNOCKED badges.
            static const char* kBoxStyles[] = { "Full", "Corners", "Filled" };
            int boxStyle = gSet.boxStyle.load();
            if (boxStyle < 0 || boxStyle > 2) boxStyle = 0;
            ImGui::TextUnformatted("Box style");
            ImGui::SameLine(170.f);
            if (ImGui::BeginCombo("##boxstyle", kBoxStyles[boxStyle])) {
                for (int i = 0; i < 3; ++i)
                    if (ImGui::Selectable(kBoxStyles[i], boxStyle == i)) gSet.boxStyle = i;
                ImGui::EndCombo();
            }
            bool badges = gSet.badges.load();
            if (ImGui::Checkbox("Badges (BOT / KNOCKED)", &badges)) gSet.badges = badges;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Small label above the box for bots and knocked players");
            bool visibleOnly = gSet.visibleOnly.load();
            if (ImGui::Checkbox("Visible only (heuristic)", &visibleOnly)) gSet.visibleOnly = visibleOnly;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Skip players whose mesh was not rendered recently (needs player.MeshLastSubmit / MeshLastRender in offsets.json)");
            bool team = gSet.teamCheck.load();
            if (ImGui::Checkbox("Team filter", &team)) gSet.teamCheck = team;
            bool bots = gSet.showBots.load();
            if (ImGui::Checkbox("Show bots", &bots)) gSet.showBots = bots;
            bool dbno = gSet.showDbno.load();
            if (ImGui::Checkbox("Show knocked", &dbno)) gSet.showDbno = dbno;

            float maxDistance = gSet.maxDistance.load();
            if (ImGui::SliderFloat("Max distance", &maxDistance, 0.f, 1000.f, "%.0f m"))
                gSet.maxDistance = maxDistance;
            ImGui::TextDisabled("0 means no limit");
        }

        if (page == 1) {
            static const char* kPresets[] = { "Legit", "Legit+", "Semi-rage", "Rage" };
            const int activePreset = detectPreset();
            ImGui::TextDisabled("Presets");
            auto presetButton = [&](const char* label, int value, float width) {
                const bool active = activePreset == value;
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.56f, 0.91f, 0.45f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.56f, 0.91f, 0.65f));
                }
                const bool clicked = ImGui::Button(label, ImVec2(width, 0.f));
                if (active) ImGui::PopStyleColor(2);
                return clicked;
            };
            if (presetButton(kPresets[0], 0, 82.f)) { applyPreset(0); status = "preset: legit (saved)"; }
            ImGui::SameLine();
            if (presetButton(kPresets[1], 1, 88.f)) { applyPreset(1); status = "preset: legit+ (saved)"; }
            ImGui::SameLine();
            if (presetButton(kPresets[2], 2, 92.f)) { applyPreset(2); status = "preset: semi-rage (saved)"; }
            ImGui::SameLine();
            if (presetButton(kPresets[3], 3, 72.f)) { applyPreset(3); status = "preset: rage (saved)"; }
            ImGui::SameLine();
            if (activePreset >= 0)
                ImGui::TextColored(ImVec4(0.68f, 0.56f, 0.91f, 1.f), "active: %s", kPresets[activePreset]);
            else
                ImGui::TextDisabled("custom");
            ImGui::Separator();

            bool aim = gSet.aimbot.load();
            if (ImGui::Checkbox("Aimbot", &aim)) { gSet.aimbot = aim; if (!aim) gAimTarget = 0; }
            bool aimToggle = gSet.aimToggle.load();
            if (ImGui::Checkbox("Aim toggle (latch)", &aimToggle)) gSet.aimToggle = aimToggle;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Press the aim key once to latch aim on, again to release");
            bool trig = gSet.triggerbot.load();
            if (ImGui::Checkbox("Triggerbot", &trig)) gSet.triggerbot = trig;
            bool trigAim = gSet.triggerRequireAim.load();
            if (ImGui::Checkbox("Trigger only while aiming", &trigAim)) gSet.triggerRequireAim = trigAim;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fire only while aim is active (key held or latched)");
            bool circle = gSet.fovCircle.load();
            if (ImGui::Checkbox("FOV circle", &circle)) gSet.fovCircle = circle;

            float fov = gSet.aimFov.load();
            if (ImGui::SliderFloat("FOV px", &fov, 10.f, 600.f, "%.0f")) gSet.aimFov = fov;
            float smooth = gSet.aimSmooth.load();
            if (ImGui::SliderFloat("Smoothing", &smooth, 1.f, 30.f, "%.1f")) gSet.aimSmooth = smooth;
            float radius = gSet.triggerRadius.load();
            if (ImGui::SliderFloat("Trigger radius", &radius, 1.f, 40.f, "%.1f"))
                gSet.triggerRadius = radius;
            int delay = gSet.triggerDelay.load();
            if (ImGui::SliderInt("Trigger delay", &delay, 0, 1000, "%d ms"))
                gSet.triggerDelay = delay;

            ImGui::Separator();
            ImGui::TextDisabled("Humanization");
            bool humanize = gSet.humanize.load();
            if (ImGui::Checkbox("Humanize aim", &humanize)) gSet.humanize = humanize;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Eased mouse curve + jitter + reaction delay");
            float jitter = gSet.humanizeJitter.load();
            if (ImGui::SliderFloat("Jitter px", &jitter, 0.f, 3.f, "%.2f")) gSet.humanizeJitter = jitter;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Max random offset added to each aim step");
            static const char* kCurves[] = { "Linear", "Ease-out", "Ease-in-out" };
            int curve = gSet.humanizeCurve.load();
            if (curve < 0 || curve > 2) curve = 1;
            if (ImGui::BeginCombo("Curve", kCurves[curve])) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(kCurves[i], curve == i)) gSet.humanizeCurve = i;
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Ease-out: fast start, slow settle");
            int reaction = gSet.aimReactionMs.load();
            if (ImGui::SliderInt("Reaction ms", &reaction, 0, 600, "%d ms")) gSet.aimReactionMs = reaction;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delay before aim starts on a new target");
            static const char* kHitboxes[] = { "Head", "Neck", "Chest" };
            int hitbox = gSet.aimHitbox.load();
            if (hitbox < 0 || hitbox > 2) hitbox = 0;
            if (ImGui::BeginCombo("Hitbox", kHitboxes[hitbox])) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(kHitboxes[i], hitbox == i)) gSet.aimHitbox = i;
                }
                ImGui::EndCombo();
            }
            bool prediction = gSet.aimPrediction.load();
            if (ImGui::Checkbox("Prediction", &prediction)) gSet.aimPrediction = prediction;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lead targets that are moving");
            float sticky = gSet.aimSticky.load();
            if (ImGui::SliderFloat("Sticky px", &sticky, 0.f, 400.f, "%.0f")) gSet.aimSticky = sticky;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bonus distance to stay on the current target");
            bool trigHuman = gSet.triggerHumanize.load();
            if (ImGui::Checkbox("Humanize trigger", &trigHuman)) gSet.triggerHumanize = trigHuman;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Randomized click delay and hold time");
            int hold = gSet.triggerHoldMs.load();
            if (ImGui::SliderInt("Hold ms", &hold, 15, 300, "%d ms")) gSet.triggerHoldMs = hold;

            ImGui::Separator();
            ImGui::Text("Aim key: %s", keyName(gSet.aimKey.load()));
            ImGui::Text("Trigger key: %s", keyName(gSet.triggerKey.load()));
            ImGui::TextDisabled("Bind them in the Config tab. Aim moves the mouse (SendInput).");
        }

        if (page == 2) {
            bool radar = gSet.radar.load();
            if (ImGui::Checkbox("Radar", &radar)) gSet.radar = radar;
            bool cone = gSet.radarCone.load();
            if (ImGui::Checkbox("View cone", &cone)) gSet.radarCone = cone;
            float size = gSet.radarSize.load();
            if (ImGui::SliderFloat("Size", &size, 80.f, 360.f, "%.0f")) gSet.radarSize = size;
            float range = gSet.radarRange.load();
            if (ImGui::SliderFloat("Range m", &range, 20.f, 400.f, "%.0f")) gSet.radarRange = range;
            ImGui::TextDisabled("Rotates with your own yaw, needs only world positions");
        }

        if (page == 3) {
            rebindRow("Menu key", 0, gSet.menuKey);
            rebindRow("Aim key", 1, gSet.aimKey);
            rebindRow("Trigger key", 2, gSet.triggerKey);
            rebindRow("Panic key", 3, gSet.panicKey);
            rebindRow("ESP toggle key", 4, gSet.espToggleKey);
            rebindRow("Aimbot toggle key", 5, gSet.aimBotToggleKey);
            {
                // 1.5: warn when two actions share the same key (keyConflictCount).
                const int bound[] = { gSet.menuKey.load(), gSet.aimKey.load(), gSet.triggerKey.load(),
                    gSet.panicKey.load(), gSet.espToggleKey.load(), gSet.aimBotToggleKey.load() };
                const int conflicts = nf::keyConflictCount(bound, 6);
                if (conflicts > 0)
                    ImGui::TextColored(ImVec4(1.f, 0.72f, 0.32f, 1.f), "key conflict: %d shared binding(s)", conflicts);
            }
            ImGui::TextDisabled("Panic hides the overlay and stops aim. Press it again to restore.");
            ImGui::TextDisabled("ESP and Aimbot toggle keys flip those switches without the menu.");
            {
                // 1.6: cache the offsets.json mtime and build string. The old
                // code opened and parsed the file on every frame while the
                // Config tab was visible; now it refreshes at most once a second
                // (or immediately when the file mtime changed).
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
                ImGui::TextDisabled("%s", app::offsetsAgeText(mtime, now, cachedBuild).c_str());
            }
            ImGui::Separator();
            if (ImGui::Button("Reset keys", ImVec2(110.f, 0.f))) {
                gSet.menuKey = VK_INSERT;
                gSet.aimKey = VK_RBUTTON;
                gSet.triggerKey = VK_XBUTTON2;
                gSet.panicKey = VK_END;
                gSet.espToggleKey = VK_INSERT;
                gSet.aimBotToggleKey = VK_DELETE;
                status = "keys reset to defaults";
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("INSERT menu/ESP, MOUSE2 aim, MOUSE5 trigger, END panic, DELETE aimbot");
            ImGui::SameLine();
            if (ImGui::Button("Save settings", ImVec2(150.f, 0.f)))
                status = app::saveSettings(configPath) ? "settings saved" : "save failed";
            ImGui::SameLine();
            ImGui::TextDisabled("%s", configPath.c_str());
            ImGui::Separator();
            if (ImGui::Button("Update offsets", ImVec2(150.f, 0.f)))
                status = app::updateOffsets(configPath) ? "offsets updated - restart in a match" : "offset update failed";
        }

        if (page == 4) {
            ImGui::Text("world 0x%llX", static_cast<unsigned long long>(game.world()));
            ImGui::Text("local pawn 0x%llX", static_cast<unsigned long long>(game.localPawn()));
            ImGui::Text("controller 0x%llX", static_cast<unsigned long long>(game.controller()));
            ImGui::Text("game state 0x%llX", static_cast<unsigned long long>(game.gameState()));
            {
                std::lock_guard<std::mutex> lock(gSnapshot.mtx);
                ImGui::Text("players %zu", gSnapshot.state.players.size());
                ImGui::Text("camera %s", gSnapshot.state.camera.valid ? "ok" : "none");
            }
            ImGui::Text("aim target 0x%llX", static_cast<unsigned long long>(gAimTarget.load()));
            ImGui::Text("panic: %s", gPanic.load() ? "on" : "off");
            ImGui::Text("fps %.0f", ImGui::GetIO().Framerate);
            ImGui::Text("nightfall %s", app::versionString());
            ImGui::Text("config %s", configPath.c_str());
            ImGui::Separator();
            if (ImGui::Button("Quit", ImVec2(120.f, 0.f))) quit = true;
        }
    }
    ImGui::EndChild();

    if (!status.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("%s", status.c_str());
    }
    ImGui::End();
}

} // namespace app
