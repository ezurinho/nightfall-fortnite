#pragma once

#include <string>

namespace app {

// 1.3: real auto update. Queries the public GitHub release feed for
// ezurinho/nightfall-fortnite, compares the tag with the version built into
// this exe, downloads the new nightfall.exe plus SHA256SUMS.txt, verifies the
// checksum and swaps the exe in place (the running file becomes .old first).
// 1.63: what to do about an interrupted update, decided purely from what
// exists on disk. The swap is rename/rename; a crash between the two renames
// leaves the exe missing with either the staged .new or the previous .old
// still present.
enum class RecoveryPlan { Nothing, RestoreNew, RestoreOld };
inline RecoveryPlan recoveryPlan(bool exeExists, bool newExists, bool oldExists) {
    if (exeExists) return RecoveryPlan::Nothing;
    if (newExists) return RecoveryPlan::RestoreNew;
    if (oldExists) return RecoveryPlan::RestoreOld;
    return RecoveryPlan::Nothing;
}

// 1.63: startup recovery for a crashed update swap.
void recoverInterruptedUpdate();

struct UpdateInfo {
    std::string current;
    std::string latest;
    std::string tag;
    std::string exeUrl;
    std::string sumsUrl;
    std::string offsetsUrl; // optional: latest offsets.json shipped with the release
    std::string notes;
    bool available = false;
    bool checked = false;
    std::string error;
};

const char* versionString();

// Pure helpers (covered by tests.cpp).
std::string normalizeVersion(const std::string& tag);
bool isNewerVersion(const std::string& candidate, const std::string& current);
bool parseLatestRelease(const std::string& json, UpdateInfo& info);
std::string checksumFor(const std::string& sumsText, const std::string& assetName);

// 1.23: periodic check. The overlay loop calls this each frame; it spawns a
// background lookup at launch, every 10 minutes, and on focus regained (at
// most one per minute). Never blocks. Returns true when a lookup was started.
bool pollUpdateCheck(bool focusRegained, long long nowSeconds);
// 1.23: test/preview hook: publish a finished lookup without the network.
void setUpdateInfoForTest(const UpdateInfo& info);
// 1.23: start the freshly swapped exe again (same command line).
bool relaunchSelf(std::string& error);
UpdateInfo checkForUpdate();
bool applyUpdate(const UpdateInfo& info, std::string& message);
// 1.12: dry run of the update path: check + download + SHA256 verify, writes nothing.
bool verifyUpdate(const UpdateInfo& info, std::string& message);

// 1.7: shared HTTPS text fetch (WinHTTP) used by the offsets freshness pipeline
// as well as the updater. Returns false with a short error on any failure.
bool fetchText(const std::wstring& url, std::string& body, std::string& error);

} // namespace app
