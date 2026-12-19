#include "app.hpp"
#include "sdk.hpp"
#include "selfupdate.hpp"

#include <windows.h>
#include <urlmon.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace app {

void printUsage()
{
    std::printf(
        "nightfall - Fortnite external (read-only memory, own overlay)\n"
        "\n"
        "  nightfall                 overlay + menu (INSERT opens the menu)\n"
        "  nightfall --verify        print the resolved chain and players, exit\n"
        "  nightfall --dump          same as --verify\n"
        "  nightfall --update-offsets  pull the latest offsets.json and merge it\n"
        "  nightfall --version       print the version and exit\n"
        "  nightfall --update-check  ask GitHub for the latest release and compare versions (read-only)\n"
        "  nightfall --update        download the latest nightfall.exe, verify SHA256 and replace this exe\n"
        "  nightfall --menu          start with the menu open\n"
        "  nightfall --no-console    hide the console window\n"
        "  nightfall --preset NAME   apply a preset (legit, legit+, semi-rage, rage), save, exit\n"
        "  nightfall --capturable    keep the overlay in capture (diagnostics)\n"
        "  nightfall --solid         fill the overlay (diagnostics)\n"
        "\n"
        "Keys: INSERT menu, END panic (hides overlay and stops aim; press again to\n"
        "restore). Presets: Legit, Legit+, Semi-rage, Rage (Aimbot tab).\n"
        "Options: aim toggle (press aim key to latch aim on/off), head dot, trigger\n"
        "only while aiming (Aimbot tab).\n"
        "The overlay window gets a random class name and title each run and is\n"
        "excluded from screen capture.\n"
        "Needs FortniteClient-Win64-Shipping.exe running. No writes to the game process.\n");
}

void printState(const State& state)
{
    std::printf("[state] world 0x%llX  localPawn 0x%llX  gameState 0x%llX\n",
        static_cast<unsigned long long>(state.world),
        static_cast<unsigned long long>(state.localPawn),
        static_cast<unsigned long long>(state.gameState));
    if (state.camera.valid) {
        std::printf("[state] camera loc %.1f %.1f %.1f  angles %.2f %.2f  fov %.1f\n",
            state.camera.location.x, state.camera.location.y, state.camera.location.z,
            state.camera.angles.x, state.camera.angles.y, state.camera.fov);
    } else {
        std::printf("[state] camera invalid\n");
    }
    std::printf("[state] player list %s, %d players\n",
        state.listOk ? "ok" : "unreadable", state.listCount);

    const int width = gScreenWidth.load() > 0 ? gScreenWidth.load() : 1920;
    const int height = gScreenHeight.load() > 0 ? gScreenHeight.load() : 1080;
    for (const auto& p : state.players) {
        float hx = 0.f, hy = 0.f;
        const bool onScreen = p.hasHead && nf::worldToScreen(state.camera, p.head, width, height, hx, hy);
        std::printf("  %-24s team %2d  dist %6.1f m  %s%s%s%s  head %s%s\n",
            p.name.c_str(), p.team, p.distance, p.self ? "SELF " : "", p.bot ? "BOT " : "",
            p.dbno ? "DBNO " : "", p.dying ? "DYING " : "",
            p.hasHead ? "ok" : "none", onScreen ? " (on screen)" : "");
    }
}

namespace {

std::string fieldText(const nlohmann::json& j, const char* section, const char* key)
{
    if (!j.contains(section) || !j[section].is_object()) return {};
    const auto& s = j[section];
    if (!s.contains(key)) return {};
    const auto& v = s[key];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_unsigned()) {
        char buffer[32]{};
        std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(v.get<uint64_t>()));
        return buffer;
    }
    return {};
}

} // namespace

// Downloads the public offset dump and merges every engine/player/aim key into
// the local offsets.json. Bones, settings and meta stay local.
bool updateOffsets(const std::string& configPath)
{
    char tempDir[MAX_PATH]{};
    GetTempPathA(MAX_PATH, tempDir);
    const std::string tempFile = std::string(tempDir) + "nightfall-offsets-download.json";
    DeleteFileA(tempFile.c_str());

    const wchar_t* url = L"https://raw.githubusercontent.com/itsunderscores/Fortnite-Offsets/main/offsets.json";
    std::printf("[offsets] downloading %ls\n", url);
    const HRESULT hr = URLDownloadToFileW(nullptr, url, widen(tempFile).c_str(), 0, nullptr);
    if (FAILED(hr)) {
        std::printf("[offsets] download failed (0x%08lX)\n", static_cast<unsigned long>(hr));
        return false;
    }

    nlohmann::json remote;
    try {
        std::ifstream in(tempFile);
        in >> remote;
    } catch (const std::exception& e) {
        std::printf("[offsets] downloaded file is not valid JSON: %s\n", e.what());
        DeleteFileA(tempFile.c_str());
        return false;
    }
    DeleteFileA(tempFile.c_str());

    std::ifstream localIn(configPath);
    nlohmann::json local;
    try {
        localIn >> local;
    } catch (const std::exception&) {
        std::printf("[offsets] local offsets.json is not readable\n");
        return false;
    }
    localIn.close();

    struct Mapping { const char* localSection; const char* localKey; const char* remoteSection; const char* remoteKey; };
    const Mapping mappings[] = {
        { "core", "gEngine", "core", "gEngine" },
        { "core", "UWORLD", "core", "UWORLD" },
        { "core", "GameViewport", "core", "GameViewport" },
        { "core", "GameInstance", "core", "GameInstance" },
        { "core", "GameState", "core", "GameState" },
        { "core", "PlayerArray", "core", "PlayerArray" },
        { "core", "RootComponent", "core", "RootComponent" },
        { "core", "ComponentToWorld", "core", "ComponentToWorld" },
        { "core", "BoneArray", "core", "BoneArray" },
        { "core", "LocationPointer", "core", "LocationPointer" },
        { "core", "RotationPointer", "core", "RotationPointer" },
        { "core", "FOV", "core", "FOV" },
        { "core", "Seconds", "core", "Seconds" },
        { "core", "PersistentLevel", "core", "PersistentLevel" },
        { "core", "Levels", "core", "Levels" },
        { "core", "Actors", "core", "Actors" },
        { "player", "LocalPlayers", "player", "LocalPlayers" },
        { "player", "PlayerController", "player", "PlayerController" },
        { "player", "LocalPawn", "player", "LocalPawn" },
        { "player", "PlayerState", "player", "PlayerState" },
        { "player", "PawnPrivate", "player", "PawnPrivate" },
        { "player", "Mesh", "player", "Mesh" },
        { "player", "TeamIndex", "player", "TeamIndex" },
        { "player", "PlayerName", "player", "PlayerName" },
        { "player", "bIsDying", "player", "bIsDying" },
        { "player", "bIsDBNO", "player", "bIsDBNO" },
        { "player", "bIsABot", "player", "bIsABot" },
        { "player", "Platform", "player", "Platform" },
        { "aim", "TargetedFortPawn", "aim", "TargetedFortPawn" },
        { "aim", "LocationUnderReticle", "aim", "LocationUnderReticle" },
    };

    int updated = 0;
    std::vector<std::string> missing;
    for (const Mapping& m : mappings) {
        const std::string value = fieldText(remote, m.remoteSection, m.remoteKey);
        if (value.empty()) {
            missing.push_back(std::string(m.remoteSection) + "." + m.remoteKey);
            continue;
        }
        local[m.localSection][m.localKey] = value;
        ++updated;
    }
    if (updated == 0) {
        std::printf("[offsets] remote file had none of the expected keys, nothing written\n");
        return false;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char stamp[32]{};
    std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    local["meta"]["updated"] = stamp;
    local["meta"]["source"] = "itsunderscores/Fortnite-Offsets";
    local["meta"]["note"] = "UWORLD is encrypted in current builds; the world comes from GEngine -> GameViewport -> World.";

    std::ofstream out(configPath);
    if (!out) {
        std::printf("[offsets] cannot write %s\n", configPath.c_str());
        return false;
    }
    out << local.dump(2);
    std::printf("[offsets] updated %d keys in %s\n", updated, configPath.c_str());
    if (!missing.empty()) {
        std::printf("[offsets] keys not in the remote dump (local values kept):");
        for (const std::string& key : missing) std::printf(" %s", key.c_str());
        std::printf("\n");
    }
    return true;
}

bool runUpdateCheck()
{
    const UpdateInfo info = checkForUpdate();
    if (!info.checked) {
        std::printf("[update] check failed: %s\n", info.error.c_str());
        return false;
    }
    std::printf("[update] current %s, latest release %s\n", info.current.c_str(),
        info.latest.empty() ? "?" : info.latest.c_str());
    if (!info.available) {
        std::printf("[update] already up to date\n");
        return true;
    }
    std::printf("[update] %s is available: %s\n", info.latest.c_str(),
        info.exeUrl.empty() ? "(no nightfall.exe asset)" : info.exeUrl.c_str());
    if (!info.notes.empty()) std::printf("[update] notes: %s\n", info.notes.c_str());
    return true;
}

bool runUpdate()
{
    const UpdateInfo info = checkForUpdate();
    if (!info.checked) {
        std::printf("[update] check failed: %s\n", info.error.c_str());
        return false;
    }
    std::printf("[update] current %s, latest release %s\n", info.current.c_str(),
        info.latest.empty() ? "?" : info.latest.c_str());
    if (!info.available) {
        std::printf("[update] already up to date\n");
        return true;
    }
    if (!info.notes.empty()) std::printf("[update] notes: %s\n", info.notes.c_str());
    std::string message;
    const bool ok = applyUpdate(info, message);
    std::printf("[update] %s\n", message.c_str());
    return ok;
}

} // namespace app
