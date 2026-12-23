#pragma once

#include <nlohmann/json.hpp>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// 1.7: offsets freshness pipeline (pure helpers).
//
// The public offset dump (itsunderscores/Fortnite-Offsets) ships offsets.json
// without a build string; the build lives in README.md ("Status | Fortnite+
// Release-44.10-CL-61568780"). These helpers parse the build, merge the remote
// dump into the local offsets.json schema while keeping bones / settings /
// meta, and validate that the required chain keys are present and sane before
// anything is written. Network I/O lives in modes.cpp; this header is covered
// by tests.cpp with offline fixtures.
namespace nf {

inline std::string trimText(const std::string& text)
{
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r' || text[a] == '\n')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r' || text[b - 1] == '\n')) --b;
    return text.substr(a, b - a);
}

// Finds the first "Fortnite+Release-..." token in README markdown or a build
// banner. Stops at whitespace, markdown table pipes and quotes.
inline std::string parseBuildFromText(const std::string& text)
{
    const std::string marker = "Fortnite+";
    const size_t start = text.find(marker);
    if (start == std::string::npos) return {};
    size_t end = start;
    while (end < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[end]);
        if (std::isalnum(c) || c == '+' || c == '-' || c == '.' || c == '_') {
            ++end;
            continue;
        }
        break;
    }
    std::string build = text.substr(start, end - start);
    if (build.size() <= marker.size()) return {};
    return build;
}

// Extracts the README "Last updated" cell when present ("December 17, 2026").
inline std::string parseLastUpdatedFromText(const std::string& text)
{
    size_t pos = 0;
    while ((pos = text.find("Last updated", pos)) != std::string::npos) {
        const size_t pipe = text.find('|', pos);
        if (pipe == std::string::npos) break;
        const size_t endLine = text.find('\n', pipe);
        const size_t cellEnd = endLine == std::string::npos ? text.size() : endLine;
        const size_t nextPipe = text.find('|', pipe + 1);
        const size_t stop = nextPipe != std::string::npos && nextPipe < cellEnd ? nextPipe : cellEnd;
        const std::string raw = text.substr(pipe + 1, stop - pipe - 1);
        const std::string cell = trimText(raw);
        if (!cell.empty() && cell.size() < 48) return cell;
        pos += 12;
    }
    return {};
}

inline std::string hexFromJson(const nlohmann::json& section, const char* key)
{
    if (!section.is_object() || !section.contains(key)) return {};
    const auto& v = section[key];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_unsigned()) {
        char buffer[32]{};
        std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(v.get<uint64_t>()));
        return buffer;
    }
    if (v.is_number_integer()) {
        const long long n = v.get<long long>();
        if (n < 0) return {};
        char buffer[32]{};
        std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(n));
        return buffer;
    }
    return {};
}

inline uint64_t parseHexValue(const std::string& text)
{
    std::string clean = trimText(text);
    if (clean.rfind("0x", 0) == 0 || clean.rfind("0X", 0) == 0) clean = clean.substr(2);
    if (clean.empty() || clean.size() > 16) return 0;
    uint64_t value = 0;
    for (char c : clean) {
        int digit = -1;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else return 0;
        value = (value << 4) | static_cast<uint64_t>(digit);
    }
    return value;
}

struct OffsetsMergeReport {
    int applied = 0;
    std::vector<std::string> missing; // optional keys absent from the remote dump
    std::vector<std::string> errors;  // fatal problems; nothing was applied
    bool ok() const { return errors.empty() && applied > 0; }
};

// Merges the public dump into a local offsets.json document.
//   - core / player / aim keys listed in the mapping are copied as hex strings;
//   - loot / pickup sections are copied whole when present;
//   - bones, settings and meta.module stay untouched;
//   - meta.build / meta.updated / meta.updated_epoch / meta.source refreshed.
inline OffsetsMergeReport mergeRemoteOffsets(nlohmann::json& local,
    const nlohmann::json& remote, const std::string& build, long long epochSeconds,
    const std::string& stamp)
{
    OffsetsMergeReport report;
    if (!local.is_object() || !local.contains("core") || !local["core"].is_object()) {
        report.errors.push_back("local offsets.json has no core object");
        return report;
    }
    if (!remote.is_object() || !remote.contains("core") || !remote["core"].is_object()) {
        report.errors.push_back("remote dump has no core object");
        return report;
    }

    struct Mapping { const char* section; const char* key; bool required; };
    const Mapping mappings[] = {
        // world / engine chain
        { "core", "gEngine", true },
        { "core", "UWORLD", false },
        { "core", "GameViewport", true },
        { "core", "GameInstance", true },
        { "core", "GameState", true },
        { "core", "PlayerArray", false },
        { "core", "RootComponent", false },
        { "core", "ComponentToWorld", false },
        { "core", "BoneArray", false },
        { "core", "LocationPointer", false },
        { "core", "RotationPointer", false },
        { "core", "FOV", false },
        { "core", "Seconds", false },
        { "core", "LastRenderTime", false },
        { "core", "PersistentLevel", true },
        { "core", "Levels", true },
        { "core", "Actors", true },
        // local player chain
        { "player", "LocalPlayers", false },
        { "player", "PlayerController", false },
        { "player", "LocalPawn", false },
        { "player", "PlayerState", false },
        { "player", "PawnPrivate", false },
        { "player", "Mesh", false },
        { "player", "TeamIndex", false },
        { "player", "PlayerName", false },
        { "player", "KillScore", false },
        { "player", "bIsDying", false },
        { "player", "bIsDBNO", false },
        { "player", "bIsABot", false },
        { "player", "bIsCrouched", false },
        { "player", "bIsSliding", false },
        { "player", "bIsSkydiving", false },
        { "player", "bIsParachuteOpen", false },
        { "player", "Platform", false },
        { "player", "HabaneroComponent", false },
        // aim
        { "aim", "TargetedFortPawn", false },
        { "aim", "LocationUnderReticle", false },
        { "aim", "NetConnection", false },
        { "aim", "RotationInput", false },
        { "aim", "WeaponOffsetCorrection", false },
        { "aim", "WeaponRecoilOffset", false },
        { "aim", "PlayerAimOffset", false },
    };

    // Validate the required chain keys before mutating anything, so a partial
    // or malformed remote dump never leaves the local file half updated.
    for (const Mapping& m : mappings) {
        if (!m.required) continue;
        const auto& section = remote.contains(m.section) ? remote[m.section] : nlohmann::json::object();
        const std::string value = hexFromJson(section, m.key);
        if (value.empty() || parseHexValue(value) == 0) {
            report.errors.push_back(std::string("remote dump is missing required ") + m.section + "." + m.key);
        }
    }
    if (!report.errors.empty()) return report;

    for (const Mapping& m : mappings) {
        const auto& section = remote.contains(m.section) ? remote[m.section] : nlohmann::json::object();
        const std::string value = hexFromJson(section, m.key);
        if (value.empty()) {
            report.missing.push_back(std::string(m.section) + "." + m.key);
            continue;
        }
        if (!local.contains(m.section) || !local[m.section].is_object())
            local[m.section] = nlohmann::json::object();

        // 1.7: public dumps disagree on core.LastRenderTime for 44.10 (0x328 in
        // the live SDK viewer and sihost, 0x32C in itsunderscores). Keep the
        // local primary when the remote value is already the known alternate,
        // and demote the old primary to LastRenderTimeAlt when a new patch
        // really moves the field. The reader checks both candidates anyway.
        if (std::string(m.section) == "core" && std::string(m.key) == "LastRenderTime") {
            const std::string currentPrimary = local["core"].contains("LastRenderTime")
                && local["core"]["LastRenderTime"].is_string()
                ? local["core"]["LastRenderTime"].get<std::string>() : std::string();
            const std::string currentAlt = local["core"].contains("LastRenderTimeAlt")
                && local["core"]["LastRenderTimeAlt"].is_string()
                ? local["core"]["LastRenderTimeAlt"].get<std::string>() : std::string();
            const uint64_t incomingValue = parseHexValue(value);
            if (!currentPrimary.empty() && parseHexValue(currentPrimary) != incomingValue) {
                if (!currentAlt.empty() && parseHexValue(currentAlt) == incomingValue) {
                    ++report.applied; // already covered by the alternate slot
                    continue;
                }
                local["core"]["LastRenderTimeAlt"] = currentPrimary;
            }
        }

        local[m.section][m.key] = value;
        ++report.applied;
    }

    for (const char* extra : { "loot", "pickup" }) {
        if (remote.contains(extra) && remote[extra].is_object()) local[extra] = remote[extra];
    }

    if (!local.contains("meta") || !local["meta"].is_object()) local["meta"] = nlohmann::json::object();
    if (!build.empty()) local["meta"]["build"] = build;
    if (!stamp.empty()) local["meta"]["updated"] = stamp;
    if (epochSeconds > 0) local["meta"]["updated_epoch"] = epochSeconds;
    local["meta"]["source"] = "itsunderscores/Fortnite-Offsets";
    local["meta"]["note"] =
        "UWORLD is encrypted in current builds; the world comes from GEngine -> GameViewport -> World. "
        "Auto-merged from the public dump by nightfall --update-offsets (backup kept as offsets.json.bak).";
    return report;
}

// True when the remote build should replace the local one (different or local
// unknown). Comparison is case-insensitive on the build token.
inline bool buildNeedsUpdate(const std::string& localBuild, const std::string& remoteBuild)
{
    if (remoteBuild.empty()) return false;
    if (localBuild.empty()) return true;
    if (localBuild.size() != remoteBuild.size()) return true;
    for (size_t i = 0; i < localBuild.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(localBuild[i]);
        const unsigned char b = static_cast<unsigned char>(remoteBuild[i]);
        if (std::tolower(a) != std::tolower(b)) return true;
    }
    return false;
}

// 1.70: when to refresh offsets while waiting for the game. Attempt 0 is the
// first bootstrap try after attach; then every 15 failed tries (about 30 s at
// one try per 2 s). Off when the auto-refresh setting is off.
inline bool offsetsRefreshDue(int failedAttempts, bool autoRefresh)
{
    if (!autoRefresh || failedAttempts < 0) return false;
    return failedAttempts == 0 || (failedAttempts % 15) == 0;
}

} // namespace nf
