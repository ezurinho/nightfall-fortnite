#include "app.hpp"
#include "offsetsfeed.hpp"
#include "sdk.hpp"
#include "selfupdate.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>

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
        "  nightfall --check-offsets check the remote build against offsets.json (read-only)\n"
        "  nightfall --version       print the version and exit\n"
        "  nightfall --update-check  ask GitHub for the latest release and compare versions (read-only)\n"
        "  nightfall --update        download the latest nightfall.exe, verify SHA256 and replace this exe\n"
        "  nightfall --menu          start with the menu open\n"
        "  nightfall --no-console    hide the console window\n"
        "  nightfall --preset NAME   apply a preset (legit, legit+, semi-rage, rage), save, exit\n"
        "  nightfall --info          live state as JSON (read-only, for scripts)\n"
        "  nightfall --export-profile FILE  write a portable profile bundle (settings JSON)\n"
        "  nightfall --import-profile FILE  load a profile bundle and save it to offsets.json\n"
        "  nightfall --verify-update check + download + SHA256 verify the latest exe, write nothing\n"
        "  nightfall --agent-run     run one repo agent cycle (observe, decide, act, learn)\n"
        "  nightfall --agent-dry-run observe and decide, change no files and no memory\n"
        "  nightfall --agent-status  print the repo agent memory summary, confidence and hit rate\n"
        "  nightfall --agent-json    machine-readable output (with --agent-run, --agent-dry-run or --agent-status)\n"
        "  nightfall --agent-reset   archive agent-memory.json and start fresh\n"
        "  nightfall --agent-root DIR  point the agent at another repo checkout\n"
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
    if (state.zone.valid) {
        double lx = 0.0, ly = 0.0;
        bool hasLocal = false;
        for (const auto& p : state.players) {
            if (p.self && p.hasRoot) { lx = p.root.x; ly = p.root.y; hasLocal = true; break; }
        }
        if (!hasLocal && state.camera.valid) {
            lx = state.camera.location.x; ly = state.camera.location.y; hasLocal = true;
        }
        std::printf("[state] zone %s\n", nf::zoneChipText(nf::zoneView(state.zone, lx, ly, hasLocal)).c_str());
    } else {
        std::printf("[state] zone n/a\n");
    }
    if (!state.spectators.empty()) {
        std::string names;
        for (const auto& s : state.spectators) {
            if (!names.empty()) names += ", ";
            names += s.name;
            if (s.hasPlatform && !s.platform.empty()) names += " (" + nf::platformShortName(s.platform) + ")";
        }
        std::printf("[state] spectators %zu: %s\n", state.spectators.size(), names.c_str());
    }

    const int width = gScreenWidth.load() > 0 ? gScreenWidth.load() : 1920;
    const int height = gScreenHeight.load() > 0 ? gScreenHeight.load() : 1080;
    for (const auto& p : state.players) {
        float hx = 0.f, hy = 0.f;
        const bool onScreen = p.hasHead && nf::worldToScreen(state.camera, p.head, width, height, hx, hy);
        std::string vitals;
        if (p.hasHealth) {
            char buf[48]{};
            std::snprintf(buf, sizeof(buf), "  hp %.0f/%.0f", p.health, p.maxHealth);
            vitals += buf;
        }
        if (p.hasShield) {
            char buf[48]{};
            std::snprintf(buf, sizeof(buf), "  sh %.0f/%.0f", p.shield, p.maxShield);
            vitals += buf;
        }
        if (p.hasOvershield) {
            char buf[48]{};
            std::snprintf(buf, sizeof(buf), "  os %.0f/%.0f", p.overshield, p.maxOvershield);
            vitals += buf;
        }
        std::string flags = nf::playerStateText(p.crouched, p.sliding, p.targeting,
            p.skydiving, p.parachute, true, p.driving, p.inStorm, p.redeploy, p.jetpack,
            p.talking, p.rebooting);
        if (!flags.empty()) flags = "  " + flags;
        std::string lvl;
        if (p.hasLevel) lvl = "  Lv " + std::to_string(p.level);
        std::string gear;
        if (p.hasWeapon) {
            gear = "  " + nf::weaponShortName(p.weapon, 18);
            if (p.hasAmmo) gear += p.reloading ? " (reload)" : (" " + std::to_string(p.ammo));
        } else if (p.hasAmmo) {
            gear = p.reloading ? "  reloading" : ("  " + std::to_string(p.ammo) + " ammo");
        }
        std::printf("  %-24s team %2d  dist %6.1f m  %s%s%s%s  head %s%s  render %.3f/%.3f %s%s%s%s%s\n",
            p.name.c_str(), p.team, p.distance, p.self ? "SELF " : "", p.bot ? "BOT " : "",
            p.dbno ? "DBNO " : "", p.dying ? "DYING " : "",
            p.hasHead ? "ok" : "none", onScreen ? " (on screen)" : "",
            p.renderPrimary, p.renderAlt, p.visible ? "visible" : "hidden", vitals.c_str(),
            lvl.c_str(), flags.c_str(), gear.c_str());
    }
}

namespace {

const wchar_t* const kOffsetsUrls[] = {
    L"https://raw.githubusercontent.com/itsunderscores/Fortnite-Offsets/main/offsets.json",
    L"https://cdn.jsdelivr.net/gh/itsunderscores/Fortnite-Offsets@main/offsets.json",
};
const wchar_t* const kReadmeUrls[] = {
    L"https://raw.githubusercontent.com/itsunderscores/Fortnite-Offsets/main/README.md",
    L"https://cdn.jsdelivr.net/gh/itsunderscores/Fortnite-Offsets@main/README.md",
};

// Tries each mirror in order; the first success wins.
bool fetchFirst(const wchar_t* const* urls, size_t count, std::string& body, std::string& error)
{
    for (size_t i = 0; i < count; ++i) {
        std::string bodyAttempt, attemptError;
        if (app::fetchText(urls[i], bodyAttempt, attemptError)) {
            body = std::move(bodyAttempt);
            return true;
        }
        error = attemptError.empty() ? "download failed" : attemptError;
    }
    return false;
}

bool writeTextAtomic(const std::string& path, const std::string& content)
{
    const std::string temp = path + ".tmp";
    HANDLE file = CreateFileW(widen(temp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool wrote = WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr)
        && written == content.size();
    if (wrote) FlushFileBuffers(file);
    CloseHandle(file);
    if (!wrote) {
        DeleteFileW(widen(temp).c_str());
        return false;
    }
    return MoveFileExW(widen(temp).c_str(), widen(path).c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

struct RefreshOutcome {
    bool ok = false;
    bool changed = false;
    std::string localBuild;
    std::string remoteBuild;
    std::string remoteUpdated;
    std::string message;
};

// Shared freshness pipeline. Fetches the README build line first; when the
// remote build differs (or force is set) it downloads offsets.json, validates
// it, merges it into the local file (keeping bones/settings), keeps the old
// file as offsets.json.bak and writes atomically. Network is only attempted
// here, never in the pure helpers of offsetsfeed.hpp.
RefreshOutcome refreshOffsets(const std::string& configPath, bool force, bool verbose)
{
    RefreshOutcome out;
    std::string readme, readmeError;
    if (fetchFirst(kReadmeUrls, 2, readme, readmeError)) {
        out.remoteBuild = nf::parseBuildFromText(readme);
        out.remoteUpdated = nf::parseLastUpdatedFromText(readme);
    } else if (verbose) {
        std::printf("[offsets] README unavailable (%s), using offsets.json only\n", readmeError.c_str());
    }

    nlohmann::json local;
    {
        std::lock_guard<std::mutex> lock(app::gConfigFileMtx);
        std::ifstream in(configPath);
        try {
            in >> local;
        } catch (const std::exception&) {
            out.message = "local offsets.json is not readable";
            return out;
        }
        in.close();
    }
    if (local.contains("meta") && local["meta"].is_object())
        out.localBuild = local["meta"].value("build", std::string());

    if (verbose) {
        std::printf("[offsets] local build  %s\n", out.localBuild.empty() ? "(unknown)" : out.localBuild.c_str());
        std::printf("[offsets] remote build %s%s%s%s\n",
            out.remoteBuild.empty() ? "(unknown)" : out.remoteBuild.c_str(),
            out.remoteUpdated.empty() ? "" : "  (updated ",
            out.remoteUpdated.empty() ? "" : out.remoteUpdated.c_str(),
            out.remoteUpdated.empty() ? "" : ")");
    }

    if (!force && !nf::buildNeedsUpdate(out.localBuild, out.remoteBuild)) {
        if (!out.remoteBuild.empty()) {
            out.ok = true;
            out.message = "offsets up to date (" + out.remoteBuild + ")";
            if (verbose) std::printf("[offsets] %s\n", out.message.c_str());
            app::setOffsetsStatus(out.message);
            return out;
        }
        // README did not yield a build: fall through and compare the payload.
    }

    std::string body, fetchError;
    if (!fetchFirst(kOffsetsUrls, 2, body, fetchError)) {
        out.message = "offsets download failed (" + fetchError + ")";
        if (verbose) std::printf("[offsets] %s\n", out.message.c_str());
        app::setOffsetsStatus(out.message);
        return out;
    }
    nlohmann::json remote;
    try {
        remote = nlohmann::json::parse(body);
    } catch (const std::exception& e) {
        out.message = std::string("remote offsets.json is not valid JSON: ") + e.what();
        if (verbose) std::printf("[offsets] %s\n", out.message.c_str());
        app::setOffsetsStatus(out.message);
        return out;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char stamp[32]{};
    std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    const long long epoch = static_cast<long long>(std::time(nullptr));

    const nf::OffsetsMergeReport report = nf::mergeRemoteOffsets(local, remote, out.remoteBuild, epoch, stamp);
    if (!report.ok()) {
        out.message = report.errors.empty() ? "remote dump had no usable keys"
            : ("remote dump rejected: " + report.errors.front());
        if (verbose) std::printf("[offsets] %s\n", out.message.c_str());
        app::setOffsetsStatus(out.message);
        return out;
    }

    {
        std::lock_guard<std::mutex> lock(app::gConfigFileMtx);
        CopyFileW(widen(configPath).c_str(), widen(configPath + ".bak").c_str(), FALSE);
        if (!writeTextAtomic(configPath, local.dump(2) + "\n")) {
            out.message = "cannot write " + configPath;
            if (verbose) std::printf("[offsets] %s\n", out.message.c_str());
            app::setOffsetsStatus(out.message);
            return out;
        }
    }

    out.ok = true;
    out.changed = true;
    out.message = "offsets updated to " + (out.remoteBuild.empty() ? std::string("remote dump") : out.remoteBuild);
    if (verbose) {
        std::printf("[offsets] merged %d keys into %s (previous file kept as offsets.json.bak)\n",
            report.applied, configPath.c_str());
        if (!report.missing.empty()) {
            std::printf("[offsets] keys not in the remote dump (local values kept):");
            for (const std::string& key : report.missing) std::printf(" %s", key.c_str());
            std::printf("\n");
        }
    }
    app::setOffsetsStatus(out.message);
    return out;
}

} // namespace

// Downloads the public offset dump, validates it and merges every
// engine/player/aim key into the local offsets.json. Bones, settings and meta
// stay local; the previous file is kept as offsets.json.bak.
bool updateOffsets(const std::string& configPath)
{
    const RefreshOutcome outcome = refreshOffsets(configPath, true, true);
    if (!outcome.ok) return false;

    // Re-load through Offsets so a merge that still fails validation is never
    // reported as a success.
    nf::Offsets check;
    std::string error;
    if (!check.load(configPath, error)) {
        std::printf("[offsets] updated file failed validation: %s\n", error.c_str());
        return false;
    }
    std::printf("[offsets] active: %s\n", check.build.empty() ? "unknown build" : check.build.c_str());
    return true;
}

int checkOffsets(const std::string& configPath)
{
    std::string readme, error;
    if (!fetchFirst(kReadmeUrls, 2, readme, error)) {
        std::printf("[offsets] check failed: %s\n", error.c_str());
        return 1;
    }
    const std::string remoteBuild = nf::parseBuildFromText(readme);
    if (remoteBuild.empty()) {
        std::printf("[offsets] check failed: README has no build line\n");
        return 1;
    }
    nlohmann::json local;
    {
        std::lock_guard<std::mutex> lock(app::gConfigFileMtx);
        std::ifstream in(configPath);
        try {
            in >> local;
        } catch (const std::exception&) {
            std::printf("[offsets] check failed: local offsets.json is not readable\n");
            return 1;
        }
    }
    const std::string localBuild = local.contains("meta") && local["meta"].is_object()
        ? local["meta"].value("build", std::string()) : std::string();
    const std::string updated = nf::parseLastUpdatedFromText(readme);
    std::printf("[offsets] local  %s\n", localBuild.empty() ? "(unknown)" : localBuild.c_str());
    std::printf("[offsets] remote %s%s%s\n", remoteBuild.c_str(),
        updated.empty() ? "" : "  (updated ", updated.empty() ? "" : (updated + ")").c_str());
    if (!nf::buildNeedsUpdate(localBuild, remoteBuild)) {
        std::printf("[offsets] up to date\n");
        app::setOffsetsStatus("offsets up to date (" + localBuild + ")");
        return 0;
    }
    std::printf("[offsets] update available - run nightfall --update-offsets\n");
    app::setOffsetsStatus("offsets update available: " + remoteBuild);
    return 2;
}

// Background startup refresh (1.7): checks the remote build once and only
// writes offsets.json when the game patched since the last dump. Never throws,
// never blocks the overlay; the result is shown in the menu status strip.
// 1.70: returns true when offsets.json changed, so full auto can reload it.
bool autoRefreshOffsets(std::string configPath)
{
    if (!gSet.autoUpdateOffsets.load()) return false;
    const RefreshOutcome outcome = refreshOffsets(configPath, false, false);
    if (!outcome.ok) {
        app::setOffsetsStatus(outcome.message);
        return false;
    }
    return outcome.changed;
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
    if (!info.error.empty()) {
        std::printf("[update] %s\n", info.error.c_str());
        return false;
    }
    if (!info.available) {
        std::printf("[update] already up to date\n");
        return true;
    }
    std::printf("[update] %s is available%s: %s\n", info.latest.c_str(),
        info.fallback ? " (fallback feed)" : "",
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
    if (!info.error.empty()) {
        std::printf("[update] %s\n", info.error.c_str());
        return false;
    }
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
