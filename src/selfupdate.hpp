#pragma once

#include <string>

namespace app {

// 1.3: real auto update. Queries the public GitHub release feed for
// ezurinho/nightfall-fortnite, compares the tag with the version built into
// this exe, downloads the new nightfall.exe plus SHA256SUMS.txt, verifies the
// checksum and swaps the exe in place (the running file becomes .old first).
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

UpdateInfo checkForUpdate();
bool applyUpdate(const UpdateInfo& info, std::string& message);
// 1.12: dry run of the update path: check + download + SHA256 verify, writes nothing.
bool verifyUpdate(const UpdateInfo& info, std::string& message);

// 1.7: shared HTTPS text fetch (WinHTTP) used by the offsets freshness pipeline
// as well as the updater. Returns false with a short error on any failure.
bool fetchText(const std::wstring& url, std::string& body, std::string& error);

} // namespace app
