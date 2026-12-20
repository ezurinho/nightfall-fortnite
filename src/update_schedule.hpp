#pragma once

// 1.23: pure helpers for the periodic update check. The overlay loop calls
// pollUpdateCheck() with the current time and whether the game window just got
// focus back; these helpers decide when a new background lookup is due.
// Checked at launch, every 10 minutes, and on focus regained (at most once a
// minute), so a long session picks up a new release without a restart.

#include <string>

namespace nf {

constexpr int kAutoCheckSeconds = 600;
constexpr int kFocusGapSeconds = 60;

inline bool autoCheckDue(long long lastCheckAt, long long now)
{
    if (lastCheckAt <= 0) return true;
    if (now < lastCheckAt) return true; // clock moved back: check again
    return now - lastCheckAt >= kAutoCheckSeconds;
}

inline bool focusCheckDue(long long lastCheckAt, long long lastFocusAt, long long now)
{
    // A focus check only makes sense after the first lookup finished and never
    // more than once per kFocusGapSeconds.
    if (lastCheckAt <= 0) return true;
    if (now < lastFocusAt) return true;
    return now - lastFocusAt >= kFocusGapSeconds;
}

// First non-empty line of the release body, trimmed and shortened, for the
// update pill and the Updates card.
inline std::string updateChangelogLine(const std::string& notes, size_t maxLen = 90)
{
    size_t start = 0;
    while (start < notes.size()) {
        const size_t end = notes.find_first_of("\r\n", start);
        std::string line = notes.substr(start, end == std::string::npos ? std::string::npos : end - start);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(0, 1);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (!line.empty()) return line.size() > maxLen ? line.substr(0, maxLen) + "..." : line;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return {};
}

// Full short changelog: up to maxLines non-empty lines joined by " · ".
inline std::string updateChangelogShort(const std::string& notes, int maxLines = 3, size_t maxLineLen = 90)
{
    std::string out;
    int taken = 0;
    size_t start = 0;
    while (start < notes.size() && taken < maxLines) {
        const size_t end = notes.find_first_of("\r\n", start);
        std::string line = notes.substr(start, end == std::string::npos ? std::string::npos : end - start);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(0, 1);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '-')) line.pop_back();
        if (line.size() > 3 && line.compare(0, 2, "- ") == 0) line.erase(0, 2);
        if (!line.empty() && line[0] != '#' && line.find("http") == std::string::npos) {
            if (line.size() > maxLineLen) line = line.substr(0, maxLineLen) + "...";
            if (!out.empty()) out += " · ";
            out += line;
            ++taken;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

// Full auto policy: with autoPlay on, the three core features stay on so the
// session plays itself after a restart or a game relaunch.
struct AutoPlayState {
    bool aimbot = false;
    bool triggerbot = false;
    bool esp = false;
    bool changed = false;
};

inline AutoPlayState autoPlayApply(bool autoPlay, bool aimbot, bool triggerbot, bool esp)
{
    AutoPlayState s{ aimbot, triggerbot, esp, false };
    if (!autoPlay) return s;
    if (!aimbot) { s.aimbot = true; s.changed = true; }
    if (!triggerbot) { s.triggerbot = true; s.changed = true; }
    if (!esp) { s.esp = true; s.changed = true; }
    return s;
}

} // namespace nf
