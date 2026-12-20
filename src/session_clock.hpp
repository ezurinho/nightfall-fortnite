#pragma once

// 1.31: pure helper for the session clock shown in the footer status bar.
// Counts the time the overlay has been open and formats it as mm:ss under an
// hour, or h:mm:ss from the first hour on. No game, no clock: the caller
// passes the elapsed seconds.

#include <cstdint>
#include <string>

namespace nf {

inline std::string sessionClockText(uint64_t elapsedSec)
{
    const uint64_t hours = elapsedSec / 3600;
    const uint64_t minutes = (elapsedSec / 60) % 60;
    const uint64_t seconds = elapsedSec % 60;
    auto two = [](uint64_t v) { return std::string(v < 10 ? "0" : "") + std::to_string(v); };
    if (hours == 0) return two(minutes) + ":" + two(seconds);
    return std::to_string(hours) + ":" + two(minutes) + ":" + two(seconds);
}

// Right side of the footer: the version line, with the session clock in front
// when the toggle is on. Kept pure so the layout text is unit tested.
inline std::string footerRightText(const std::string& version, bool clockOn, uint64_t elapsedSec)
{
    std::string text = "nightfall " + version;
    if (clockOn) text = "session " + sessionClockText(elapsedSec) + "  \u00b7  " + text;
    return text + "  \u00b7  read-only";
}

} // namespace nf
