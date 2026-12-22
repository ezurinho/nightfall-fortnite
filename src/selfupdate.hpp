#pragma once

#include <cstddef>
#include <functional>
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
// 1.68: also cleans stale .new/.old/.tmp leftovers and checks the staged exe.
void recoverInterruptedUpdate();
void recoverInterruptedUpdateAt(const std::wstring& exePath);

struct UpdateInfo {
    std::string current;
    std::string latest;
    std::string tag;
    std::string exeUrl;
    std::string sumsUrl;
    std::string sigUrl;      // 1.68: SHA256SUMS.txt.sig
    std::string offsetsUrl;  // optional: latest offsets.json shipped with the release
    std::string exeDigest;   // 1.68: sha256 hex from the GitHub asset digest field
    size_t exeSize = 0;      // 1.68: asset size in bytes (0 when unknown)
    std::string offsetsDigest;
    size_t offsetsSize = 0;
    std::string notes;
    bool available = false;
    bool checked = false;
    bool fallback = false;   // 1.68: built from the releases/latest redirect (no API JSON)
    std::string error;
};

const char* versionString();

// 1.68: SHA-256 of a byte string as lowercase hex (BCrypt). Empty on failure.
std::string sha256Hex(const std::string& data);

// Pure helpers (covered by tests.cpp).
std::string normalizeVersion(const std::string& tag);
bool isNewerVersion(const std::string& candidate, const std::string& current);
bool parseLatestRelease(const std::string& json, UpdateInfo& info);
std::string checksumFor(const std::string& sumsText, const std::string& assetName);

// 1.68: update safety helpers (covered by tests.cpp).
// ECDSA P-256 signature (raw r||s, 64 bytes, hex text) over SHA256SUMS.txt.
bool verifySumsSignature(const std::string& sumsText, const std::string& sigHex);
bool verifySumsSignatureWithKey(const std::string& sumsText, const std::string& sigHex,
    const unsigned char* publicKey, size_t publicKeyLen);
// True when the URL is https and the host is a GitHub host we trust.
bool isAllowedUpdateUrl(const std::wstring& url);
// Resolves a redirect Location against the current URL. Fails closed on
// non-https, unknown hosts or malformed values.
bool resolveRedirectTarget(const std::wstring& baseUrl, const std::wstring& location, std::wstring& out);

// 1.68: rollback protection. The highest verified version is kept in a small
// state file next to the exe; older releases are never installed.
std::wstring updateStatePath(const std::wstring& exePath);
std::string parseStateVersion(const std::string& text);
std::string readHighestVersion(const std::wstring& exePath);
bool writeHighestVersion(const std::wstring& exePath, const std::string& version, std::string& error);

// 1.68: HTTP getter seam so tests run the whole update path offline.
struct HttpReply {
    std::string body;
    std::wstring finalUrl;
};
using HttpGetFn = std::function<bool(const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes)>;

UpdateInfo checkForUpdateWith(const HttpGetFn& httpGet, const std::string& currentVersion, const std::wstring& exePath);
bool verifyUpdateWith(const UpdateInfo& info, const HttpGetFn& httpGet, std::string& message);
bool applyUpdateWith(const UpdateInfo& info, const HttpGetFn& httpGet, const std::wstring& exePath, std::string& message);

// 1.68: auto-apply policy (pure, tested). One automatic attempt per run.
inline bool shouldAutoApply(bool autoUpdateOn, bool checked, bool available, bool alreadyTried)
{
    return autoUpdateOn && checked && available && !alreadyTried;
}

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

// 1.68: auto-apply state. The background worker downloads, verifies and swaps
// the exe on its own; the overlay loop asks for a restart and main() relaunches.
bool updateRestartRequested();
std::string updateAppliedMessage();
void clearUpdateRestart();

// 1.7: shared HTTPS text fetch (WinHTTP) used by the offsets freshness pipeline
// as well as the updater. Returns false with a short error on any failure.
bool fetchText(const std::wstring& url, std::string& body, std::string& error);

} // namespace app
