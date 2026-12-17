#include "app.hpp"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <fstream>

namespace app {

std::atomic<bool> gStop{ false };
std::atomic<int> gScreenWidth{ 0 };
std::atomic<int> gScreenHeight{ 0 };
std::atomic<bool> gMenuOpen{ false };
std::atomic<uintptr_t> gAimTarget{ 0 };

Settings gSet;
Snapshot gSnapshot;

// ---- util ------------------------------------------------------------------

std::string toNarrow(const std::wstring& wide)
{
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
        static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
        out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string& text)
{
    if (text.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
        out.data(), needed);
    return out;
}

std::string exeDir()
{
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring wide(path);
    const size_t slash = wide.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return ".";
    return toNarrow(wide.substr(0, slash + 1));
}

bool keyDown(int vk)
{
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

namespace {

bool jsonBool(const nlohmann::json& j, const char* key, bool fallback)
{
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : fallback;
}

float jsonFloat(const nlohmann::json& j, const char* key, float fallback)
{
    return j.contains(key) && j[key].is_number() ? j[key].get<float>() : fallback;
}

int jsonInt(const nlohmann::json& j, const char* key, int fallback)
{
    return j.contains(key) && j[key].is_number() ? j[key].get<int>() : fallback;
}

} // namespace

// ---- settings --------------------------------------------------------------

void loadSettings(const nlohmann::json& j)
{
    if (!j.contains("settings")) return;
    const auto& s = j["settings"];
    gSet.menuKey = jsonInt(s, "menu_key", gSet.menuKey.load());
    gSet.aimKey = jsonInt(s, "aim_key", gSet.aimKey.load());
    gSet.triggerKey = jsonInt(s, "trigger_key", gSet.triggerKey.load());
    gSet.esp = jsonBool(s, "esp_enabled", gSet.esp.load());
    gSet.box = jsonBool(s, "box", gSet.box.load());
    gSet.snaplines = jsonBool(s, "snaplines", gSet.snaplines.load());
    gSet.names = jsonBool(s, "names", gSet.names.load());
    gSet.distance = jsonBool(s, "distance", gSet.distance.load());
    gSet.skeleton = jsonBool(s, "skeleton", gSet.skeleton.load());
    gSet.teamCheck = jsonBool(s, "team_check", gSet.teamCheck.load());
    gSet.showBots = jsonBool(s, "show_bots", gSet.showBots.load());
    gSet.showDbno = jsonBool(s, "show_dbno", gSet.showDbno.load());
    gSet.aimbot = jsonBool(s, "aimbot", gSet.aimbot.load());
    gSet.triggerbot = jsonBool(s, "triggerbot", gSet.triggerbot.load());
    gSet.aimFov = jsonFloat(s, "aim_fov", gSet.aimFov.load());
    gSet.aimSmooth = jsonFloat(s, "aim_smooth", gSet.aimSmooth.load());
    gSet.maxDistance = jsonFloat(s, "max_distance", gSet.maxDistance.load());
    gSet.triggerRadius = jsonFloat(s, "trigger_radius", gSet.triggerRadius.load());
    gSet.triggerDelay = jsonInt(s, "trigger_delay_ms", gSet.triggerDelay.load());
    gSet.radar = jsonBool(s, "radar", gSet.radar.load());
    gSet.radarCone = jsonBool(s, "radar_cone", gSet.radarCone.load());
    gSet.radarSize = jsonFloat(s, "radar_size", gSet.radarSize.load());
    gSet.radarRange = jsonFloat(s, "radar_range", gSet.radarRange.load());
    gSet.fovCircle = jsonBool(s, "fov_circle", gSet.fovCircle.load());
    gSet.hud = jsonBool(s, "hud", gSet.hud.load());
}

bool saveSettings(const std::string& path)
{
    std::ifstream in(path);
    if (!in) return false;
    nlohmann::json j;
    try {
        in >> j;
    } catch (const std::exception&) {
        return false;
    }
    in.close();

    j["settings"] = {
        { "menu_key", gSet.menuKey.load() },
        { "aim_key", gSet.aimKey.load() },
        { "trigger_key", gSet.triggerKey.load() },
        { "esp_enabled", gSet.esp.load() },
        { "box", gSet.box.load() },
        { "snaplines", gSet.snaplines.load() },
        { "names", gSet.names.load() },
        { "distance", gSet.distance.load() },
        { "skeleton", gSet.skeleton.load() },
        { "team_check", gSet.teamCheck.load() },
        { "show_bots", gSet.showBots.load() },
        { "show_dbno", gSet.showDbno.load() },
        { "aimbot", gSet.aimbot.load() },
        { "triggerbot", gSet.triggerbot.load() },
        { "aim_fov", gSet.aimFov.load() },
        { "aim_smooth", gSet.aimSmooth.load() },
        { "max_distance", gSet.maxDistance.load() },
        { "trigger_radius", gSet.triggerRadius.load() },
        { "trigger_delay_ms", gSet.triggerDelay.load() },
        { "radar", gSet.radar.load() },
        { "radar_cone", gSet.radarCone.load() },
        { "radar_size", gSet.radarSize.load() },
        { "radar_range", gSet.radarRange.load() },
        { "fov_circle", gSet.fovCircle.load() },
        { "hud", gSet.hud.load() }
    };

    std::ofstream out(path);
    if (!out) return false;
    out << j.dump(2);
    return true;
}

// ---- presets ---------------------------------------------------------------

void applyPreset(int preset)
{
    gSet.esp = true;
    gSet.box = true;
    gSet.teamCheck = preset != 2;

    switch (preset) {
    case 0: // legit
        gSet.aimbot = true;
        gSet.aimFov = 90.f;
        gSet.aimSmooth = 14.f;
        gSet.fovCircle = false;
        gSet.triggerbot = false;
        gSet.triggerDelay = 200;
        gSet.triggerRadius = 2.5f;
        gSet.skeleton = false;
        gSet.names = false;
        gSet.snaplines = false;
        gSet.maxDistance = 250.f;
        gSet.radar = true;
        gSet.radarRange = 60.f;
        gSet.radarCone = true;
        break;
    case 1: // semi-rage
        gSet.aimbot = true;
        gSet.aimFov = 200.f;
        gSet.aimSmooth = 6.f;
        gSet.fovCircle = true;
        gSet.triggerbot = true;
        gSet.triggerDelay = 80;
        gSet.triggerRadius = 4.f;
        gSet.skeleton = true;
        gSet.names = true;
        gSet.snaplines = false;
        gSet.maxDistance = 400.f;
        gSet.radar = true;
        gSet.radarRange = 120.f;
        gSet.radarCone = true;
        break;
    default: // rage
        gSet.aimbot = true;
        gSet.aimFov = 420.f;
        gSet.aimSmooth = 1.5f;
        gSet.fovCircle = true;
        gSet.triggerbot = true;
        gSet.triggerDelay = 0;
        gSet.triggerRadius = 8.f;
        gSet.skeleton = true;
        gSet.names = true;
        gSet.snaplines = true;
        gSet.maxDistance = 1000.f;
        gSet.radar = true;
        gSet.radarRange = 200.f;
        gSet.radarCone = true;
        break;
    }
    saveSettings(exeDir() + "offsets.json");
}

int detectPreset()
{
    const auto closeTo = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
    if (!gSet.esp.load() || !gSet.box.load() || !gSet.aimbot.load()) return -1;

    const float fov = gSet.aimFov.load();
    const float smooth = gSet.aimSmooth.load();
    const float radius = gSet.triggerRadius.load();
    const int delay = gSet.triggerDelay.load();
    const bool trigger = gSet.triggerbot.load();
    const bool skeleton = gSet.skeleton.load();
    const bool names = gSet.names.load();
    const bool snaplines = gSet.snaplines.load();
    const float distance = gSet.maxDistance.load();
    const float radarRange = gSet.radarRange.load();

    if (!trigger && closeTo(fov, 90.f) && closeTo(smooth, 14.f) && delay == 200 && closeTo(radius, 2.5f)
        && !skeleton && !names && !snaplines && closeTo(distance, 250.f) && closeTo(radarRange, 60.f)
        && gSet.teamCheck.load()) return 0;
    if (trigger && closeTo(fov, 200.f) && closeTo(smooth, 6.f) && delay == 80 && closeTo(radius, 4.f)
        && skeleton && names && !snaplines && closeTo(distance, 400.f) && closeTo(radarRange, 120.f)
        && gSet.teamCheck.load() && gSet.fovCircle.load()) return 1;
    if (trigger && closeTo(fov, 420.f) && closeTo(smooth, 1.5f) && delay == 0 && closeTo(radius, 8.f)
        && skeleton && names && snaplines && closeTo(distance, 1000.f) && closeTo(radarRange, 200.f)
        && !gSet.teamCheck.load() && gSet.fovCircle.load()) return 2;
    return -1;
}

} // namespace app
