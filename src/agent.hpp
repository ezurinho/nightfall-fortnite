#pragma once

// 1.93: the repo agent.
//
// One small self-learning agent for this repository. No LLM, no chat service,
// no network. Every cycle runs the same four steps:
//   OBSERVE: read real repo signals (version, saved test result, offsets,
//            settings, README truth, README layout, agent docs, CHANGELOG
//            count, docs freshness, English check, CI files, workflow pins,
//            deps, .gitignore, memory). Offsets and docs are read once.
//   DECIDE:  rank safe fix actions with rules and the learned success rate.
//   ACT:     apply the best action that is not blocked (dry-run only reports).
//            When the top action is blocked the next ranked action runs.
//   LEARN:   save the outcome in agent-memory.json. A kind + context that
//            failed twice in a row is blocked for a cooldown, then retried.
//
// Learning math:
//   rate(kind)          = (wins + 1) / (wins + losses + 2)   (Laplace prior)
//   rate(kind, context) = Laplace rate of that kind + context when it has tries
//   recent(kind, ctx)   = recency-weighted Laplace over the last 10 outcomes
//                         (newest weight 1, each older one times 0.75)
//   effective rate      = w * context rate + (1 - w) * recency rate, where
//                         w is the confidence of the context (or kind) tries
//   streak penalty      = -8% per recent failure, up to -16%
//   score               = base * (0.25 + 0.75 * effective rate) * penalty
//   confidence(kind)    = tries / (tries + 2)
//   cooldown(failures)  = 6h * 2^(failures - 2), capped at 48h
//   hit_rate            = total wins / total tries
// Memory file: agent-memory.json at the repo root.

#include "offsetsfeed.hpp"
#include "sdk.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace agent {

constexpr int kHistoryCap = 200;
constexpr const char* kMemoryFile = "agent-memory.json";
constexpr int kRecencyWindow = 10;
constexpr double kRecencyDecay = 0.75;
constexpr int kBlockCooldownSeconds = 6 * 60 * 60; // 6 hours before a blocked action may be retried
constexpr int kMaxBlockCooldownSeconds = 48 * 60 * 60; // 1.93: backoff cap after failed retries
constexpr double kStreakPenalty = 0.08; // 1.93: score cut per recent failure
constexpr int kStreakPenaltyCap = 2;    // 1.93: at most two steps of streak penalty
constexpr int kRecencyHalfLifeHours = 24 * 7; // 1.94: old outcomes fade with a 7 day half-life

// ---- basic helpers ----------------------------------------------------------

inline std::string nowIso()
{
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _MSC_VER
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
        tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

inline bool parseIsoDigits(const std::string& text, size_t pos, size_t len, int& out)
{
    if (pos + len > text.size()) return false;
    int value = 0;
    for (size_t i = 0; i < len; ++i) {
        const char c = text[pos + i];
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    out = value;
    return true;
}

// Converts "YYYY-MM-DDTHH:MM:SSZ" to seconds since the Unix epoch without
// depending on the platform time zone. Returns false on a malformed string.
inline bool isoToEpoch(const std::string& iso, long long& out)
{
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (iso.size() < 19) return false;
    if (!parseIsoDigits(iso, 0, 4, y) || iso[4] != '-' || !parseIsoDigits(iso, 5, 2, mo) || iso[7] != '-'
        || !parseIsoDigits(iso, 8, 2, d) || (iso[10] != 'T' && iso[10] != ' ')
        || !parseIsoDigits(iso, 11, 2, h) || iso[13] != ':' || !parseIsoDigits(iso, 14, 2, mi)
        || iso[16] != ':' || !parseIsoDigits(iso, 17, 2, s)) return false;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 60) return false;
    const int yy = y - (mo <= 2 ? 1 : 0);
    const int era = (yy >= 0 ? yy : yy - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(yy - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(mo + (mo > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    const long long days = static_cast<long long>(era) * 146097LL + static_cast<long long>(doe) - 719468LL;
    out = days * 86400LL + h * 3600LL + mi * 60LL + s;
    return true;
}

inline std::string joinPath(const std::string& root, const std::string& rel)
{
    if (root.empty()) return rel;
    return (std::filesystem::path(root) / rel).string();
}

inline bool pathExists(const std::string& path)
{
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::path(path), ec);
}

inline bool fileExists(const std::string& path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::path(path), ec);
}

inline bool readText(const std::string& path, std::string& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

inline bool writeTextAtomic(const std::string& path, const std::string& text)
{
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out.good()) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

inline std::string exeDirectory()
{
#ifdef _WIN32
    wchar_t buf[1024]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, 1024);
    if (n > 0 && n < 1024) {
        std::filesystem::path p(std::wstring(buf, n));
        return p.parent_path().string();
    }
#endif
    std::error_code ec;
    return std::filesystem::current_path(ec).string();
}

inline bool looksLikeRepo(const std::string& dir)
{
    if (dir.empty()) return false;
    return fileExists(joinPath(dir, "README.md")) && fileExists(joinPath(dir, "CHANGELOG.md"));
}

inline std::string findRoot(const std::string& hint = "")
{
    if (!hint.empty()) return looksLikeRepo(hint) ? hint : std::string();
    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec && looksLikeRepo(cwd.string())) return cwd.string();
    const std::string exe = exeDirectory();
    if (looksLikeRepo(exe)) return exe;
    if (!exe.empty()) {
        const std::filesystem::path parent = std::filesystem::path(exe).parent_path();
        if (!parent.empty() && looksLikeRepo(parent.string())) return parent.string();
    }
    return {};
}

inline std::string lowerAscii(std::string text)
{
    for (char& c : text) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

inline std::string trimCopy(const std::string& text)
{
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r' || text[a] == '\n')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r' || text[b - 1] == '\n')) --b;
    return text.substr(a, b - a);
}

inline std::string joinList(const std::vector<std::string>& items, const std::string& sep)
{
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

inline bool isVersionChar(char c)
{
    return (c >= '0' && c <= '9') || c == '.';
}

inline std::string readVersionToken(const std::string& text, size_t pos)
{
    size_t end = pos;
    while (end < text.size()) {
        const char c = text[end];
        if (c >= '0' && c <= '9') { ++end; continue; }
        if (c == '.' && end + 1 < text.size() && text[end + 1] >= '0' && text[end + 1] <= '9') { ++end; continue; }
        break;
    }
    return text.substr(pos, end - pos);
}

// Replaces the version token that follows "at " after the anchor. Returns
// true only when the text really changed.
inline bool replaceVersionAfter(std::string& text, const std::string& anchor, const std::string& version)
{
    const size_t a = text.find(anchor);
    if (a == std::string::npos) return false;
    const size_t at = text.find("at ", a + anchor.size());
    if (at == std::string::npos) return false;
    const size_t start = at + 3;
    const std::string old = readVersionToken(text, start);
    if (old.empty() || old == version) return false;
    text.replace(start, old.size(), version);
    return true;
}

inline std::string replaceVersionBefore(std::string& text, const std::string& phrase, const std::string& version)
{
    const size_t p = text.find(phrase);
    if (p == std::string::npos) return {};
    size_t end = p;
    while (end > 0 && text[end - 1] == ' ') --end;
    size_t start = end;
    while (start > 0 && isVersionChar(text[start - 1])) --start;
    const std::string old = text.substr(start, end - start);
    if (old.empty() || old.find('.') == std::string::npos) return {};
    if (old != version) text.replace(start, end - start, version);
    return old;
}

// ---- data types -------------------------------------------------------------

struct Check {
    std::string name;
    bool ok = false;
    std::string detail;
};

struct TestsInfo {
    int total = 0;
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    std::string command;
    std::string version; // 1.92: version saved in the test result file
    bool known = false;
};

struct DepsInfo {
    int missing = 0;
    int outdated = 0;
    int pinned = 0;
    std::string detail;
};

struct Observation {
    std::string version;
    TestsInfo tests;
    std::vector<Check> checks;
    std::string ci = "unknown";
    std::vector<std::string> errors;
    DepsInfo deps;
    std::string timestamp;
    std::string root;
    int checksOk = 0;     // 1.92: passed check count
    double observeMs = 0; // 1.92: wall time of the observe step
};

struct Candidate {
    std::string id;
    std::string kind;
    std::string context;
    std::string title;
    std::string reason;
    double base = 0.5;
    double score = 0.5;
    std::string expected;
    bool explored = false; // 1.92: chosen as a lower-ranked or retried action
};

struct ActOptions {
    bool dryRun = false;
};

struct ActionResult {
    bool ok = false;
    bool changed = false;
    std::string detail;
};

struct KindStats {
    int wins = 0;
    int losses = 0;
    int tries = 0;
    std::string last;
    int streak = 0; // 1.92: consecutive losses, resets to 0 on success
};

struct ContextStats {
    int wins = 0;
    int losses = 0;
    int tries = 0;
    int streak = 0;
    std::string last;
};

struct ObservationSnapshot {
    bool valid = false;
    std::string ts;
    std::string version;
    int checksOk = 0;
    int checksTotal = 0;
    int testsTotal = 0;
    int testsFailed = 0;
    int errors = 0;
    std::string chosen;
};

struct BlockedEntry {
    std::string kind;
    std::string context;
    int failures = 2;
    std::string since; // start of the current cooldown window
};

struct HistoryEntry {
    std::string ts;
    std::string kind;
    std::string context;
    double score = 0.0;
    bool ok = false;
    std::string detail;
    bool explored = false; // 1.92: lower-ranked or cooldown retry action
};

struct Memory {
    int version = 1;
    std::map<std::string, KindStats> stats;
    std::map<std::string, ContextStats> contexts; // 1.92: key is kind + "@" + context
    std::vector<BlockedEntry> blocked;
    std::vector<HistoryEntry> history;
    ObservationSnapshot lastObservation; // 1.92: last observed repo state
};

struct Options {
    std::string root;       // empty = find the repo root
    std::string memoryPath; // empty = <root>/agent-memory.json
    bool dryRun = false;
    std::string timestamp;  // empty = now (UTC ISO 8601)
};

struct MemorySummary {
    double hit_rate = 0.0;
    int wins = 0;
    int tries = 0;
    int blocked = 0;
    std::map<std::string, KindStats> per_kind;
    std::map<std::string, ContextStats> contexts;
    std::map<std::string, double> confidence; // 1.92: per-kind confidence
    std::map<std::string, double> recent;     // 1.94: recent time-weighted rate per kind
    std::vector<BlockedEntry> blocked_list;
    bool has_last = false;
    HistoryEntry last;
    bool hasObservation = false;
    ObservationSnapshot lastObservation;
    std::string line;
};

struct CycleReport {
    Observation observation;
    std::vector<Candidate> candidates;
    Candidate chosen;
    bool hasChosen = false;
    ActionResult result;
    bool dryRun = false;
    bool explored = false;    // 1.92: top ranked action was blocked
    bool retried = false;     // 1.92: blocked action retried after its cooldown
    int blockedSkipped = 0;   // 1.92: blocked candidates skipped this cycle
    MemorySummary memory;
    std::string report_line;
};

// ---- memory -----------------------------------------------------------------

inline std::string memoryPathFor(const std::string& root, const Options& options)
{
    if (!options.memoryPath.empty()) return options.memoryPath;
    return joinPath(root.empty() ? std::string(".") : root, kMemoryFile);
}

inline nlohmann::json memoryToJson(const Memory& mem)
{
    nlohmann::json j;
    j["version"] = mem.version;
    nlohmann::json stats = nlohmann::json::object();
    for (const auto& kv : mem.stats) {
        stats[kv.first] = nlohmann::json{
            { "wins", kv.second.wins }, { "losses", kv.second.losses },
            { "tries", kv.second.tries }, { "last", kv.second.last },
            { "streak", kv.second.streak }
        };
    }
    j["stats"] = stats;
    nlohmann::json contexts = nlohmann::json::object();
    for (const auto& kv : mem.contexts) {
        contexts[kv.first] = nlohmann::json{
            { "wins", kv.second.wins }, { "losses", kv.second.losses },
            { "tries", kv.second.tries }, { "streak", kv.second.streak },
            { "last", kv.second.last }
        };
    }
    j["contexts"] = contexts;
    nlohmann::json blocked = nlohmann::json::array();
    for (const auto& b : mem.blocked) {
        blocked.push_back(nlohmann::json{
            { "kind", b.kind }, { "context", b.context },
            { "failures", b.failures }, { "since", b.since }
        });
    }
    j["blocked"] = blocked;
    nlohmann::json history = nlohmann::json::array();
    for (const auto& h : mem.history) {
        history.push_back(nlohmann::json{
            { "ts", h.ts }, { "kind", h.kind }, { "context", h.context },
            { "score", h.score }, { "ok", h.ok }, { "detail", h.detail },
            { "explored", h.explored }
        });
    }
    j["history"] = history;
    if (mem.lastObservation.valid) {
        const ObservationSnapshot& o = mem.lastObservation;
        j["last_observation"] = nlohmann::json{
            { "ts", o.ts }, { "version", o.version },
            { "checks_ok", o.checksOk }, { "checks_total", o.checksTotal },
            { "tests_total", o.testsTotal }, { "tests_failed", o.testsFailed },
            { "errors", o.errors }, { "chosen", o.chosen }
        };
    } else {
        j["last_observation"] = nullptr;
    }
    return j;
}

inline std::string memoryText(const Memory& mem)
{
    return memoryToJson(mem).dump(2) + "\n";
}

inline int jsonIntOr(const nlohmann::json& j, const char* key, int fallback)
{
    if (!j.is_object() || !j.contains(key)) return fallback;
    const auto& v = j[key];
    if (v.is_number_integer()) return v.get<int>();
    if (v.is_number_unsigned()) return static_cast<int>(v.get<unsigned int>());
    return fallback;
}

inline double jsonDoubleOr(const nlohmann::json& j, const char* key, double fallback)
{
    if (!j.is_object() || !j.contains(key)) return fallback;
    const auto& v = j[key];
    if (v.is_number()) return v.get<double>();
    return fallback;
}

inline bool jsonBoolOr(const nlohmann::json& j, const char* key, bool fallback)
{
    if (!j.is_object() || !j.contains(key)) return fallback;
    const auto& v = j[key];
    if (v.is_boolean()) return v.get<bool>();
    return fallback;
}

inline std::string jsonStringOr(const nlohmann::json& j, const char* key, const std::string& fallback = {})
{
    if (!j.is_object() || !j.contains(key)) return fallback;
    const auto& v = j[key];
    if (v.is_string()) return v.get<std::string>();
    return fallback;
}

// Fills `out` with every valid part it finds and reports the first schema
// problem in `why`. Strict validity means `why` stays empty.
inline bool parseMemory(const nlohmann::json& j, Memory& out, std::string& why)
{
    out = Memory{};
    if (!j.is_object()) { why = "memory root is not an object"; return false; }
    const int version = jsonIntOr(j, "version", 0);
    out.version = version == 1 ? 1 : 1;
    if (version != 1) why = "memory version is not 1";
    if (!j.contains("stats") || !j["stats"].is_object()) {
        if (why.empty()) why = "stats is not an object";
    } else {
        for (auto it = j["stats"].begin(); it != j["stats"].end(); ++it) {
            if (!it.value().is_object()) {
                if (why.empty()) why = "stats entry " + it.key() + " is not an object";
                continue;
            }
            KindStats ks;
            ks.wins = std::max(0, jsonIntOr(it.value(), "wins", 0));
            ks.losses = std::max(0, jsonIntOr(it.value(), "losses", 0));
            ks.tries = std::max(0, jsonIntOr(it.value(), "tries", ks.wins + ks.losses));
            ks.last = jsonStringOr(it.value(), "last");
            ks.streak = std::max(0, jsonIntOr(it.value(), "streak", 0));
            out.stats[it.key()] = ks;
        }
    }
    // 1.92: contexts, streak and last_observation are optional so memory files
    // written by 1.91 still load as valid schema version 1.
    if (j.contains("contexts") && j["contexts"].is_object()) {
        for (auto it = j["contexts"].begin(); it != j["contexts"].end(); ++it) {
            if (!it.value().is_object()) continue;
            const size_t at = it.key().find('@');
            if (at == std::string::npos || at == 0 || at + 1 >= it.key().size()) continue;
            ContextStats cs;
            cs.wins = std::max(0, jsonIntOr(it.value(), "wins", 0));
            cs.losses = std::max(0, jsonIntOr(it.value(), "losses", 0));
            cs.tries = std::max(0, jsonIntOr(it.value(), "tries", cs.wins + cs.losses));
            cs.streak = std::max(0, jsonIntOr(it.value(), "streak", 0));
            cs.last = jsonStringOr(it.value(), "last");
            out.contexts[it.key()] = cs;
        }
    }
    if (j.contains("last_observation") && j["last_observation"].is_object()) {
        const auto& o = j["last_observation"];
        ObservationSnapshot s;
        s.valid = true;
        s.ts = jsonStringOr(o, "ts");
        s.version = jsonStringOr(o, "version");
        s.checksOk = std::max(0, jsonIntOr(o, "checks_ok", 0));
        s.checksTotal = std::max(0, jsonIntOr(o, "checks_total", 0));
        s.testsTotal = std::max(0, jsonIntOr(o, "tests_total", 0));
        s.testsFailed = std::max(0, jsonIntOr(o, "tests_failed", 0));
        s.errors = std::max(0, jsonIntOr(o, "errors", 0));
        s.chosen = jsonStringOr(o, "chosen");
        out.lastObservation = s;
    }
    if (!j.contains("blocked") || !j["blocked"].is_array()) {
        if (why.empty()) why = "blocked is not an array";
    } else {
        for (const auto& b : j["blocked"]) {
            if (!b.is_object()) {
                if (why.empty()) why = "blocked entry is not an object";
                continue;
            }
            BlockedEntry e;
            e.kind = jsonStringOr(b, "kind");
            e.context = jsonStringOr(b, "context");
            e.failures = jsonIntOr(b, "failures", 0);
            e.since = jsonStringOr(b, "since");
            if (e.kind.empty() || e.failures < 2) {
                if (why.empty()) why = "blocked entry has no kind or failures below 2";
                continue;
            }
            out.blocked.push_back(e);
        }
    }
    if (!j.contains("history") || !j["history"].is_array()) {
        if (why.empty()) why = "history is not an array";
    } else {
        if (j["history"].size() > static_cast<size_t>(kHistoryCap)) {
            if (why.empty()) why = "history has more than 200 entries";
        }
        for (const auto& h : j["history"]) {
            if (!h.is_object()) {
                if (why.empty()) why = "history entry is not an object";
                continue;
            }
            HistoryEntry e;
            e.ts = jsonStringOr(h, "ts");
            e.kind = jsonStringOr(h, "kind");
            e.context = jsonStringOr(h, "context");
            e.score = jsonDoubleOr(h, "score", 0.0);
            e.ok = jsonBoolOr(h, "ok", false);
            e.detail = jsonStringOr(h, "detail");
            e.explored = jsonBoolOr(h, "explored", false);
            if (e.kind.empty()) {
                if (why.empty()) why = "history entry has no kind";
                continue;
            }
            out.history.push_back(e);
        }
        if (out.history.size() > static_cast<size_t>(kHistoryCap)) {
            out.history.erase(out.history.begin(), out.history.end() - kHistoryCap);
        }
    }
    return why.empty();
}

inline Memory loadMemory(const std::string& path, bool* ok = nullptr, std::string* why = nullptr)
{
    std::string reason;
    Memory mem;
    bool good = false;
    std::string text;
    if (!fileExists(path)) {
        reason = "agent-memory.json is missing";
    } else if (!readText(path, text)) {
        reason = "agent-memory.json cannot be read";
    } else {
        try {
            const nlohmann::json j = nlohmann::json::parse(text);
            good = parseMemory(j, mem, reason);
        } catch (const std::exception&) {
            reason = "agent-memory.json is not valid JSON";
            mem = Memory{};
            good = false;
        }
    }
    if (ok) *ok = good;
    if (why) *why = good ? std::string() : reason;
    return mem;
}

inline bool saveMemory(const std::string& path, const Memory& mem)
{
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    return writeTextAtomic(path, memoryText(mem));
}

inline double laplaceRate(int wins, int losses)
{
    const double w = static_cast<double>(wins);
    const double l = static_cast<double>(losses);
    return (w + 1.0) / (w + l + 2.0);
}

inline double rateFor(const Memory& mem, const std::string& kind)
{
    const auto it = mem.stats.find(kind);
    if (it == mem.stats.end()) return 0.5;
    return laplaceRate(it->second.wins, it->second.losses);
}

inline std::string contextKey(const std::string& kind, const std::string& context)
{
    return kind + "@" + context;
}

inline const ContextStats* findContextStats(const Memory& mem, const std::string& kind, const std::string& context)
{
    const auto it = mem.contexts.find(contextKey(kind, context));
    return it == mem.contexts.end() ? nullptr : &it->second;
}

// 1.92: context-aware rate. Uses the Laplace rate of this exact kind + context
// when it has outcomes, otherwise the kind rate.
inline double contextRateFor(const Memory& mem, const std::string& kind, const std::string& context)
{
    const ContextStats* cs = findContextStats(mem, kind, context);
    if (cs && cs->wins + cs->losses > 0) return laplaceRate(cs->wins, cs->losses);
    return rateFor(mem, kind);
}

// 1.92: recency-weighted rate over the last kRecencyWindow outcomes for kind
// (and context when given). The newest outcome has weight 1 and each older one
// is multiplied by kRecencyDecay, with the same Laplace prior.
// 1.94: when `now` is a valid ISO UTC time, each outcome also fades with its
// age (7 day half-life), so old wins and losses stop pulling the rate.
inline double recentRateFor(const Memory& mem, const std::string& kind, const std::string& context = {}, const std::string& now = {})
{
    long long nowEpoch = 0;
    const bool hasNow = !now.empty() && isoToEpoch(now, nowEpoch);
    double wWins = 0.0, wLosses = 0.0, weight = 1.0;
    int seen = 0;
    for (size_t i = mem.history.size(); i > 0 && seen < kRecencyWindow; --i) {
        const HistoryEntry& h = mem.history[i - 1];
        if (h.kind != kind) continue;
        if (!context.empty() && h.context != context) continue;
        double w = weight;
        long long ts = 0;
        if (hasNow && isoToEpoch(h.ts, ts)) {
            const double ageHours = ts >= nowEpoch ? 0.0 : static_cast<double>(nowEpoch - ts) / 3600.0;
            w *= std::pow(0.5, ageHours / static_cast<double>(kRecencyHalfLifeHours));
        }
        if (h.ok) wWins += w; else wLosses += w;
        weight *= kRecencyDecay;
        ++seen;
    }
    if (seen == 0) return 0.5;
    return (wWins + 1.0) / (wWins + wLosses + 2.0);
}

// 1.92: per-kind confidence grows with the number of tries (0, 1/3, 1/2, 2/3, 4/5).
inline double confidenceFor(int tries)
{
    const double t = static_cast<double>(std::max(0, tries));
    return t / (t + 2.0);
}

inline double confidenceFor(const KindStats& stats)
{
    return confidenceFor(stats.tries);
}

// 1.93: effective learned rate used for ranking. Blends the context-aware
// Laplace rate with the recency-weighted rate by confidence: the more tries
// the context (or kind) has, the more its lifetime rate counts, and while
// data is thin the fresh recency rate leads.
inline double effectiveRateFor(const Memory& mem, const std::string& kind, const std::string& context, const std::string& now = {})
{
    if (context.empty()) return rateFor(mem, kind);
    const ContextStats* cs = findContextStats(mem, kind, context);
    const bool hasContext = cs && (cs->wins + cs->losses > 0);
    const auto kindIt = mem.stats.find(kind);
    if (!hasContext && kindIt == mem.stats.end()) return recentRateFor(mem, kind, context, now);
    const double ctxRate = hasContext ? laplaceRate(cs->wins, cs->losses) : rateFor(mem, kind);
    const double recRate = recentRateFor(mem, kind, context, now);
    double weight = 0.5;
    if (hasContext) weight = confidenceFor(cs->tries);
    else if (kindIt != mem.stats.end()) weight = confidenceFor(kindIt->second.tries);
    return weight * ctxRate + (1.0 - weight) * recRate;
}

// 1.93: current failure streak for a kind + context (the larger of the two).
inline int failureStreakFor(const Memory& mem, const std::string& kind, const std::string& context)
{
    int streak = 0;
    const auto kindIt = mem.stats.find(kind);
    if (kindIt != mem.stats.end()) streak = std::max(streak, kindIt->second.streak);
    const ContextStats* cs = findContextStats(mem, kind, context);
    if (cs) streak = std::max(streak, cs->streak);
    return streak;
}

inline double scoreFor(double base, const Memory& mem, const std::string& kind)
{
    return base * (0.25 + 0.75 * rateFor(mem, kind));
}

// 1.93: a recent failure cuts the score a little even before the action is
// blocked, so a kind that keeps failing loses to a clean one sooner.
inline double scoreFor(double base, const Memory& mem, const std::string& kind, const std::string& context, const std::string& now = {})
{
    double score = base * (0.25 + 0.75 * effectiveRateFor(mem, kind, context, now));
    const int streak = failureStreakFor(mem, kind, context);
    if (streak > 0) score *= 1.0 - kStreakPenalty * std::min(streak, kStreakPenaltyCap);
    return score;
}

inline bool isBlocked(const Memory& mem, const std::string& kind, const std::string& context)
{
    for (const auto& b : mem.blocked) {
        if (b.kind == kind && b.context == context && b.failures >= 2) return true;
    }
    return false;
}

// 1.93: cooldown grows with repeated failures: 6h after two failures, then
// 12h, 24h and 48h (cap) after each failed retry.
inline long long blockCooldownFor(int failures)
{
    const int steps = std::max(0, failures - 2);
    long long seconds = kBlockCooldownSeconds;
    for (int i = 0; i < steps && seconds < kMaxBlockCooldownSeconds; ++i) seconds *= 2;
    return std::min<long long>(seconds, kMaxBlockCooldownSeconds);
}

// 1.92: a blocked action waits its cooldown after `since` before it
// may be retried once. A missing or bad timestamp keeps the action blocked.
inline bool blockCooldownElapsed(const BlockedEntry& b, const std::string& now)
{
    long long since = 0, at = 0;
    if (!isoToEpoch(b.since, since) || !isoToEpoch(now, at)) return false;
    return at >= since + blockCooldownFor(b.failures);
}

inline bool isBlockedActive(const Memory& mem, const std::string& kind, const std::string& context, const std::string& now)
{
    for (const auto& b : mem.blocked) {
        if (b.kind == kind && b.context == context && b.failures >= 2) return !blockCooldownElapsed(b, now);
    }
    return false;
}

inline bool isBlockedCooled(const Memory& mem, const std::string& kind, const std::string& context, const std::string& now)
{
    for (const auto& b : mem.blocked) {
        if (b.kind == kind && b.context == context && b.failures >= 2) return blockCooldownElapsed(b, now);
    }
    return false;
}

inline long long blockCooldownRemainingSeconds(const Memory& mem, const std::string& kind, const std::string& context, const std::string& now)
{
    long long since = 0, at = 0;
    if (!isoToEpoch(now, at)) return 0;
    for (const auto& b : mem.blocked) {
        if (b.kind == kind && b.context == context && b.failures >= 2) {
            if (!isoToEpoch(b.since, since)) return 0;
            const long long ready = since + blockCooldownFor(b.failures);
            return at < ready ? ready - at : 0;
        }
    }
    return 0;
}

inline std::string kindTitle(const std::string& kind)
{
    if (kind == "bump_version_consistency") return "Version sync";
    if (kind == "fix_readme_truth") return "Fix README claims";
    if (kind == "fix_changelog_count") return "Fix CHANGELOG test count";
    if (kind == "fix_gitignore") return "Fix .gitignore patterns";
    if (kind == "fix_readme_layout") return "Fix README layout";
    if (kind == "fix_agent_docs") return "Refresh Repo agent docs";
    if (kind == "fix_docs_freshness") return "Refresh docs version notes";
    if (kind == "fix_offsets_file") return "Repair offsets.json";
    if (kind == "fix_settings_defaults") return "Clamp settings";
    if (kind == "fix_english_text") return "Fix English text";
    if (kind == "fix_failing_tests") return "Fix failing tests";
    if (kind == "fix_agent_memory") return "Repair agent memory";
    if (kind == "memory_health") return "Memory health check";
    return kind.empty() ? "idle" : kind;
}

inline MemorySummary summarize(const Memory& mem)
{
    MemorySummary s;
    s.per_kind = mem.stats;
    s.contexts = mem.contexts;
    s.blocked_list = mem.blocked;
    s.blocked = static_cast<int>(mem.blocked.size());
    const std::string now = nowIso();
    for (const auto& kv : mem.stats) {
        s.wins += kv.second.wins;
        s.tries += kv.second.tries;
        s.confidence[kv.first] = confidenceFor(kv.second);
        s.recent[kv.first] = recentRateFor(mem, kv.first, "", now);
    }
    s.hit_rate = s.tries > 0 ? static_cast<double>(s.wins) / static_cast<double>(s.tries) : 0.0;
    if (!mem.history.empty()) {
        s.has_last = true;
        s.last = mem.history.back();
    }
    s.hasObservation = mem.lastObservation.valid;
    s.lastObservation = mem.lastObservation;
    return s;
}

inline int hitRatePercent(double hitRate)
{
    return static_cast<int>(std::lround(hitRate * 100.0));
}

inline std::string formatHitRate(const MemorySummary& s)
{
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "hit rate %d%% (%d/%d)", hitRatePercent(s.hit_rate), s.wins, s.tries);
    return buf;
}

inline std::string agentLine(const Memory& mem)
{
    const MemorySummary s = summarize(mem);
    std::string last = "idle";
    if (!mem.history.empty()) last = kindTitle(mem.history.back().kind);
    return "agent: " + last + " \u00b7 " + formatHitRate(s) + " \u00b7 " + std::to_string(s.blocked) + " blocked";
}

// 1.92: compact per-kind confidence text for the status CLI and Info card.
// Shows up to three kinds, highest confidence first.
inline std::string confidenceLine(const std::string& rootHint = "")
{
    const std::string root = findRoot(rootHint);
    if (root.empty()) return "no repo";
    const Memory mem = loadMemory(memoryPathFor(root, Options{}), nullptr);
    if (mem.stats.empty()) return "no tries yet";
    std::vector<std::pair<std::string, double>> rows;
    for (const auto& kv : mem.stats) rows.push_back({ kv.first, confidenceFor(kv.second) });
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
    });
    std::string out;
    for (size_t i = 0; i < rows.size() && i < 3; ++i) {
        if (i) out += " \u00b7 ";
        out += kindTitle(rows[i].first) + " " + std::to_string(static_cast<int>(std::lround(rows[i].second * 100.0))) + "%";
    }
    return out;
}

// ---- observation helpers ----------------------------------------------------

inline std::string sourceVersion(const std::string& root)
{
    std::string text;
    if (!readText(joinPath(root, "src/selfupdate.cpp"), text)) return {};
    const size_t fn = text.find("versionString()");
    if (fn == std::string::npos) return {};
    const size_t ret = text.find("return \"", fn);
    if (ret == std::string::npos) return {};
    const size_t start = ret + 8;
    const size_t end = text.find('"', start);
    if (end == std::string::npos) return {};
    return text.substr(start, end - start);
}

inline std::string readmeBadgeVersion(const std::string& readme)
{
    const size_t p = readme.find("Download-v");
    if (p == std::string::npos) return {};
    return readVersionToken(readme, p + 10);
}

struct ReadmeClaims {
    bool hasQuick = false;
    bool hasTested = false;
    int quickCount = 0;
    int testedCount = 0;
    std::string quickVersion;
    std::string testedVersion;
};

inline int readIntToken(const std::string& text, size_t pos)
{
    int value = 0;
    bool any = false;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
        value = value * 10 + (text[pos] - '0');
        any = true;
        ++pos;
    }
    return any ? value : -1;
}

inline std::string readVersionAfterAt(const std::string& text, size_t from, size_t limit)
{
    const size_t at = text.find("at ", from);
    if (at == std::string::npos || at >= limit) return {};
    return readVersionToken(text, at + 3);
}

inline ReadmeClaims parseReadmeClaims(const std::string& readme)
{
    ReadmeClaims c;
    {
        const size_t a = readme.find("headless checks (");
        if (a != std::string::npos) {
            const size_t open = a + 17;
            const int count = readIntToken(readme, open);
            const size_t checksWord = readme.find(" checks, 0 failures", open);
            if (count >= 0 && checksWord != std::string::npos) {
                const size_t close = readme.find(')', checksWord);
                if (close != std::string::npos) {
                    c.hasQuick = true;
                    c.quickCount = count;
                    c.quickVersion = readVersionAfterAt(readme, checksWord, close);
                }
            }
        }
    }
    {
        const size_t a = readme.find("prints **");
        if (a != std::string::npos) {
            const size_t open = a + 9;
            const int count = readIntToken(readme, open);
            const size_t checksWord = readme.find(" checks, 0 failures**", open);
            if (count >= 0 && checksWord != std::string::npos) {
                const size_t lineEnd = readme.find('\n', checksWord);
                const size_t limit = lineEnd == std::string::npos ? readme.size() : lineEnd;
                c.hasTested = true;
                c.testedCount = count;
                c.testedVersion = readVersionAfterAt(readme, checksWord, limit);
            }
        }
    }
    return c;
}

inline bool readmeHasAgentSection(const std::string& readme)
{
    return readme.find("## Repo agent") != std::string::npos;
}

inline std::string changelogTopVersion(const std::string& changelog)
{
    size_t pos = 0;
    while (pos < changelog.size()) {
        const size_t lineEnd = changelog.find('\n', pos);
        const std::string line = changelog.substr(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos);
        if (line.rfind("## ", 0) == 0) {
            return readVersionToken(line, 3);
        }
        if (lineEnd == std::string::npos) break;
        pos = lineEnd + 1;
    }
    return {};
}

inline std::string securityVersion(const std::string& security)
{
    const size_t p = security.find("latest release, `v");
    if (p == std::string::npos) return {};
    return readVersionToken(security, p + 18);
}

inline std::string noNewOffsetsVersion(const std::string& readme)
{
    const size_t p = readme.find(" adds no new memory offsets");
    if (p == std::string::npos) return {};
    size_t start = p;
    while (start > 0 && isVersionChar(readme[start - 1])) --start;
    const std::string v = readme.substr(start, p - start);
    return v.find('.') == std::string::npos ? std::string() : v;
}

inline TestsInfo readSavedTests(const std::string& root, std::vector<std::string>* failureLines = nullptr)
{
    TestsInfo info;
    const std::string candidates[2] = {
        joinPath(root, "build/last-test-result.json"),
        joinPath(root, "last-test-result.json")
    };
    for (const std::string& path : candidates) {
        std::string text;
        if (!fileExists(path) || !readText(path, text)) continue;
        try {
            const nlohmann::json j = nlohmann::json::parse(text);
            if (!j.is_object()) continue;
            info.total = std::max(0, jsonIntOr(j, "total", 0));
            info.passed = std::max(0, jsonIntOr(j, "passed", 0));
            info.failed = std::max(0, jsonIntOr(j, "failed", 0));
            info.skipped = std::max(0, jsonIntOr(j, "skipped", 0));
            info.command = jsonStringOr(j, "command", "tests.bat");
            info.version = jsonStringOr(j, "version");
            info.known = info.total > 0;
            if (failureLines && j.contains("failures") && j["failures"].is_array()) {
                for (const auto& f : j["failures"]) {
                    if (f.is_string() && failureLines->size() < 10) failureLines->push_back(f.get<std::string>());
                }
            }
            if (info.known) return info;
        } catch (const std::exception&) {
            continue;
        }
    }
    info.command = "tests.bat";
    return info;
}

inline const Check* findCheck(const Observation& obs, const std::string& name)
{
    for (const auto& c : obs.checks) {
        if (c.name == name) return &c;
    }
    return nullptr;
}

// ---- English check ----------------------------------------------------------

struct WordPair {
    const char* es;
    const char* en;
};

// Unambiguous Spanish words: no English homographs (con, sin, son, solo, todo,
// red, hay, ver, error, visible, color, modo, normal, real, simple, extra...).
inline const std::vector<WordPair>& spanishPairs()
{
    static const std::vector<WordPair> pairs = {
        { "configuraci\u00f3n", "configuration" }, { "versi\u00f3n", "version" },
        { "funci\u00f3n", "function" }, { "b\u00fasqueda", "search" },
        { "se\u00f1al", "signal" }, { "dise\u00f1o", "design" },
        { "tama\u00f1o", "size" }, { "l\u00ednea", "line" }, { "l\u00edneas", "lines" },
        { "p\u00e1gina", "page" }, { "p\u00e1ginas", "pages" },
        { "secci\u00f3n", "section" }, { "secciones", "sections" },
        { "opci\u00f3n", "option" }, { "opciones", "options" },
        { "n\u00famero", "number" }, { "n\u00fameros", "numbers" },
        { "d\u00eda", "day" }, { "d\u00edas", "days" },
        { "espa\u00f1ol", "Spanish" }, { "ingl\u00e9s", "English" },
        { "c\u00f3digo", "code" }, { "tambi\u00e9n", "also" }, { "m\u00e1s", "more" },
        { "est\u00e1", "is" }, { "est\u00e1n", "are" }, { "as\u00ed", "so" },
        { "aqu\u00ed", "here" }, { "despu\u00e9s", "after" }, { "seg\u00fan", "according to" },
        { "trav\u00e9s", "through" }, { "adem\u00e1s", "also" },
        { "podr\u00eda", "could" }, { "deber\u00eda", "should" },
        { "a\u00f1adir", "add" }, { "a\u00f1ade", "adds" },
        { "arreglar", "fix" }, { "arreglo", "fix" }, { "corregir", "fix" },
        { "actualizar", "update" }, { "actualizaci\u00f3n", "update" },
        { "descargar", "download" }, { "ejecutar", "run" }, { "iniciar", "start" },
        { "cerrar", "close" }, { "salir", "exit" }, { "guardar", "save" },
        { "cargar", "load" }, { "borrar", "delete" }, { "eliminar", "remove" },
        { "activar", "enable" }, { "desactivar", "disable" },
        { "mostrar", "show" }, { "ocultar", "hide" },
        { "velocidad", "speed" }, { "distancia", "distance" }, { "rango", "range" },
        { "texto", "text" }, { "textos", "texts" }, { "pantalla", "screen" },
        { "rat\u00f3n", "mouse" }, { "tecla", "key" }, { "teclas", "keys" },
        { "partida", "match" }, { "equipo", "team" }, { "enemigo", "enemy" },
        { "enemigos", "enemies" }, { "compa\u00f1ero", "teammate" }, { "compa\u00f1eros", "teammates" },
        { "bot\u00edn", "loot" }, { "tormenta", "storm" }, { "c\u00edrculo", "circle" },
        { "mapa", "map" }, { "br\u00fajula", "compass" }, { "salud", "health" },
        { "munici\u00f3n", "ammo" }, { "recarga", "reload" }, { "disparar", "fire" },
        { "apuntar", "aim" }, { "objetivo", "target" }, { "objetivos", "targets" },
        { "prioridad", "priority" }, { "suavizado", "smooth" }, { "retraso", "delay" },
        { "reacci\u00f3n", "reaction" }, { "predicci\u00f3n", "prediction" },
        { "proyectil", "projectile" }, { "balas", "bullets" },
        { "cabeza", "head" }, { "cuello", "neck" }, { "pecho", "chest" },
        { "hueso", "bone" }, { "huesos", "bones" },
        { "esqueleto", "skeleton" }, { "esqueletos", "skeletons" },
        { "nombre", "name" }, { "nombres", "names" }, { "nivel", "level" },
        { "temporada", "season" }, { "plataforma", "platform" }, { "muertes", "kills" },
        { "espectador", "spectator" }, { "espectadores", "spectators" },
        { "veh\u00edculo", "vehicle" }, { "veh\u00edculos", "vehicles" },
        { "cofre", "chest" }, { "cofres", "chests" }, { "m\u00e1quina", "machine" },
        { "fogata", "campfire" }, { "barril", "barrel" }, { "tirolina", "zipline" },
        { "ocupado", "occupied" }, { "buscado", "searched" }, { "oculto", "hidden" },
        { "nunca", "never" }, { "siempre", "always" }, { "ahora", "now" },
        { "antes", "before" }, { "r\u00e1pido", "fast" }, { "lento", "slow" },
        { "f\u00e1cil", "easy" }, { "dif\u00edcil", "hard" }, { "grande", "large" },
        { "peque\u00f1o", "small" }, { "bueno", "good" }, { "malo", "bad" },
        { "primero", "first" }, { "\u00faltimo", "last" }, { "siguiente", "next" },
        { "anterior", "previous" }, { "abrir", "open" }, { "entrar", "enter" },
        { "jugador", "player" }, { "jugadores", "players" }, { "juego", "game" },
        { "arma", "weapon" }, { "armas", "weapons" }, { "vida", "health" },
        { "escudo", "shield" }, { "da\u00f1o", "damage" },
        { "bot\u00f3n", "button" }, { "botones", "buttons" }, { "men\u00fa", "menu" },
        { "imagen", "image" }, { "im\u00e1genes", "images" },
        { "prueba", "test" }, { "pruebas", "tests" },
        { "cambio", "change" }, { "cambios", "changes" }, { "ajustes", "settings" },
        { "ventana", "window" }, { "captura", "capture" }, { "proyecto", "project" },
        { "archivo", "file" }, { "archivos", "files" }, { "carpeta", "folder" },
        { "lista", "list" }, { "tabla", "table" }, { "fila", "row" },
        { "columna", "column" }, { "t\u00edtulo", "title" }, { "notas", "notes" },
        { "paso", "step" }, { "pasos", "steps" }, { "ejemplo", "example" },
        { "ejemplos", "examples" }, { "uso", "use" }, { "modo", "mode" },
        { "valor", "value" }, { "valores", "values" }, { "fecha", "date" },
        { "hora", "hour" }, { "tiempo", "time" }, { "minuto", "minute" },
        { "minutos", "minutes" }, { "segundo", "second" }, { "segundos", "seconds" },
        { "semana", "week" }, { "mes", "month" }, { "a\u00f1o", "year" }, { "a\u00f1os", "years" },
        { "usuario", "user" }, { "usuarios", "users" }, { "cuenta", "account" },
        { "servidor", "server" }, { "conexi\u00f3n", "connection" }, { "datos", "data" },
        { "resultado", "result" }, { "resultados", "results" },
        { "estado", "state" }, { "estados", "states" },
        { "correcto", "correct" }, { "incorrecto", "wrong" },
        { "verdadero", "true" }, { "falso", "false" }, { "\u00e9xito", "success" },
        { "sobre", "about" }, { "entre", "between" }, { "cuando", "when" },
        { "donde", "where" }, { "desde", "from" }, { "hasta", "until" },
        { "toda", "all" }, { "todas", "all" }, { "puede", "can" }, { "pueden", "can" },
        { "hace", "does" }, { "hacer", "make" }, { "usar", "use" },
        { "nuevo", "new" }, { "nueva", "new" }, { "nuevos", "new" }, { "nuevas", "new" },
        { "mejor", "better" }, { "mejores", "better" },
        { "cambia", "changes" }, { "cambiar", "change" }, { "tiene", "has" }, { "tienen", "have" },
        { "guía", "guide" }, { "ejecuta", "runs" }, { "usa", "uses" }, { "muestra", "shows" },
        { "muestran", "show" }, { "guarda", "saves" }, { "carga", "loads" }, { "abre", "opens" },
        { "cierra", "closes" }, { "inicia", "starts" }, { "termina", "ends" }, { "crea", "creates" },
        { "borra", "deletes" }, { "quita", "removes" }, { "pone", "puts" }, { "dice", "says" },
        { "entra", "enters" }, { "vuelve", "returns" }, { "sigue", "follows" },
        { "necesita", "needs" }, { "permite", "allows" }, { "incluye", "includes" },
        { "contiene", "contains" }, { "aparece", "appears" }, { "falta", "missing" },
        { "faltan", "missing" }, { "funciona", "works" }, { "falla", "fails" }, { "pasa", "happens" },
        { "queda", "stays" }, { "comprueba", "checks" }, { "revisa", "checks" },
        { "explica", "explains" }, { "indica", "indicates" }
    };
    return pairs;
}

// Short function words that only count in Markdown docs (not in code, where
// "de" can sit in a hex dump and "al" can be an identifier).
inline const std::vector<WordPair>& spanishDocPairs()
{
    static const std::vector<WordPair> pairs = {
        { "el", "the" }, { "la", "the" }, { "los", "the" }, { "las", "the" },
        { "de", "of" }, { "del", "of" }, { "que", "that" }, { "por", "by" },
        { "para", "for" }, { "una", "a" }, { "uno", "a" }, { "unos", "some" },
        { "unas", "some" }, { "al", "to" }, { "es", "is" }, { "en", "in" },
        { "como", "as" }, { "pero", "but" }, { "esta", "this" }, { "este", "this" },
        { "esto", "this" }, { "estos", "these" }, { "estas", "these" },
        { "sus", "its" }, { "muy", "very" }
    };
    return pairs;
}

inline std::map<std::string, std::string> wordMap(bool docs)
{
    std::map<std::string, std::string> m;
    for (const auto& p : spanishPairs()) m[p.es] = p.en;
    if (docs) {
        for (const auto& p : spanishDocPairs()) m[p.es] = p.en;
    }
    return m;
}

inline bool isWordByte(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80;
}

inline bool isAsciiUpper(char c) { return c >= 'A' && c <= 'Z'; }
inline bool isAsciiLower(char c) { return c >= 'a' && c <= 'z'; }

inline bool acceptableCase(const std::string& token)
{
    bool anyLower = false;
    for (size_t i = 0; i < token.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(token[i]);
        if (c < 0x80) {
            if (isAsciiLower(static_cast<char>(c))) { anyLower = true; continue; }
            if (isAsciiUpper(static_cast<char>(c))) {
                if (i == 0) continue;
                return false; // mixed case like "aL" is an identifier, not Spanish prose
            }
        }
    }
    return anyLower || !token.empty();
}

inline std::string capitalizeFirst(const std::string& text)
{
    if (text.empty()) return text;
    std::string out = text;
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

inline std::string upperAscii(std::string text)
{
    for (char& c : text) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

struct EnglishFinding {
    std::string file;
    int line = 0;
    std::string word;
    std::string text;
};

inline std::vector<std::string> englishScanFiles(const std::string& root)
{
    std::vector<std::string> out;
    for (const char* name : { "README.md", "CHANGELOG.md", "SECURITY.md", "tests.cpp", "tests_fixture.hpp",
             "build.bat", "tests.bat", "preview.bat", "run.bat" }) {
        if (fileExists(joinPath(root, name))) out.push_back(name);
    }
    std::error_code ec;
    const std::filesystem::path docs(root.empty() ? "." : root);
    for (const char* dir : { "docs", "src", "tools" }) {
        std::filesystem::directory_iterator it(docs / dir, ec);
        if (ec) { ec.clear(); continue; }
        std::vector<std::string> names;
        for (const auto& entry : it) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string name = entry.path().filename().string();
            const std::string ext = lowerAscii(entry.path().extension().string());
            if (std::string(dir) == "docs" && ext != ".md") continue;
            if (std::string(dir) == "src" && ext != ".hpp" && ext != ".cpp") continue;
            if (std::string(dir) == "tools" && ext != ".mjs" && ext != ".js") continue;
            if (name == "fonts_poppins.cpp" || name == "agent.hpp" || name == "agent.cpp") continue;
            names.push_back(std::string(dir) + "/" + name);
        }
        std::sort(names.begin(), names.end());
        for (const auto& n : names) out.push_back(n);
    }
    return out;
}

inline bool hasAccentedLetter(const std::string& line)
{
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(line[i]);
        const unsigned char b = static_cast<unsigned char>(line[i + 1]);
        if (a == 0xC2 && (b == 0xBF || b == 0xA1)) return true; // inverted ? and !
        if (a == 0xC3) {
            switch (b) {
            case 0xA1: case 0xA9: case 0xAD: case 0xB3: case 0xBA: case 0xBC: case 0xB1: // a e i o u u n
            case 0x81: case 0x89: case 0x8D: case 0x93: case 0x9A: case 0x9C: case 0x91: // A E I O U U N
                return true;
            default:
                break;
            }
        }
    }
    return false;
}

inline std::vector<EnglishFinding> scanEnglishText(const std::string& root, const std::string& rel, const std::string& text)
{
    (void)root;
    std::vector<EnglishFinding> out;
    const bool docs = rel.size() > 3 && rel.substr(rel.size() - 3) == ".md";
    const std::map<std::string, std::string> dict = wordMap(docs);
    size_t pos = 0;
    int lineNo = 0;
    while (pos <= text.size()) {
        const size_t lineEnd = text.find('\n', pos);
        const size_t end = lineEnd == std::string::npos ? text.size() : lineEnd;
        const std::string line = text.substr(pos, end - pos);
        ++lineNo;
        if (hasAccentedLetter(line)) {
            out.push_back({ rel, lineNo, "accented text", trimCopy(line).substr(0, 80) });
        }
        size_t i = 0;
        while (i < line.size()) {
            if (!isWordByte(static_cast<unsigned char>(line[i]))) { ++i; continue; }
            size_t j = i;
            while (j < line.size() && isWordByte(static_cast<unsigned char>(line[j]))) ++j;
            const std::string token = line.substr(i, j - i);
            const bool boundedLeft = i == 0 || !(std::isalnum(static_cast<unsigned char>(line[i - 1])) || line[i - 1] == '_');
            const bool boundedRight = j >= line.size() || !(std::isalnum(static_cast<unsigned char>(line[j])) || line[j] == '_');
            if (boundedLeft && boundedRight && acceptableCase(token)) {
                const std::string low = lowerAscii(token);
                if (dict.find(low) != dict.end()) {
                    out.push_back({ rel, lineNo, token, trimCopy(line).substr(0, 80) });
                }
            }
            i = j;
        }
        if (lineEnd == std::string::npos) break;
        pos = lineEnd + 1;
    }
    return out;
}

inline std::vector<EnglishFinding> scanEnglishFiles(const std::string& root, const std::vector<std::string>& files)
{
    std::vector<EnglishFinding> out;
    for (const std::string& rel : files) {
        std::string text;
        if (!readText(joinPath(root, rel), text)) continue;
        const std::vector<EnglishFinding> found = scanEnglishText(root, rel, text);
        for (const auto& f : found) {
            if (out.size() < 40) out.push_back(f);
        }
    }
    return out;
}

inline std::vector<EnglishFinding> scanEnglish(const std::string& root)
{
    return scanEnglishFiles(root, englishScanFiles(root));
}

inline std::string replaceSpanishWords(const std::string& text, const std::map<std::string, std::string>& dict, int* replaced)
{
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (!isWordByte(c)) { out.push_back(text[i]); ++i; continue; }
        size_t j = i;
        while (j < text.size() && isWordByte(static_cast<unsigned char>(text[j]))) ++j;
        const std::string token = text.substr(i, j - i);
        const bool boundedLeft = i == 0 || !(std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '_');
        const bool boundedRight = j >= text.size() || !(std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_');
        std::string replacement = token;
        if (boundedLeft && boundedRight && acceptableCase(token)) {
            const std::string low = lowerAscii(token);
            const auto it = dict.find(low);
            if (it != dict.end()) {
                bool allUpper = true;
                bool anyAlpha = false;
                for (char ch : token) {
                    if (ch >= 'a' && ch <= 'z') { allUpper = false; anyAlpha = true; }
                    else if (ch >= 'A' && ch <= 'Z') { anyAlpha = true; }
                }
                if (allUpper && anyAlpha) replacement = upperAscii(it->second);
                else if (isAsciiUpper(token[0])) replacement = capitalizeFirst(it->second);
                else replacement = it->second;
                if (replaced) ++(*replaced);
            }
        }
        out += replacement;
        i = j;
    }
    return out;
}

// ---- checks -----------------------------------------------------------------

inline std::string defaultModuleName() { return "FortniteClient-Win64-Shipping.exe"; }

struct SettingsRange {
    const char* key;
    int min;
    int max;
    bool integer;
};

inline const std::vector<SettingsRange>& settingsRanges()
{
    static const std::vector<SettingsRange> ranges = {
        { "menu_key", 1, 255, true }, { "aim_key", 1, 255, true }, { "aim_key_2", 0, 255, true },
        { "trigger_key", 1, 255, true }, { "aim_fov", 10, 600, false }, { "aim_smooth", 1, 30, false },
        { "max_distance", 0, 1000, false }, { "trigger_radius", 1, 40, false },
        { "trigger_delay_ms", 0, 1000, true }, { "trigger_cooldown_ms", 0, 1000, true },
        { "trigger_burst", 1, 5, true }, { "aim_reaction_ms", 0, 600, true },
        { "aim_switch_delay_ms", 0, 1000, true }, { "aim_lead_pct", 0, 200, true },
        { "aim_sticky", 0, 400, false }, { "aim_deadzone", 0, 30, false },
        { "aim_max_speed", 5, 200, false }, { "humanize_jitter", 0, 3, false },
        { "humanize_curve", 0, 2, true }, { "aim_hitbox", 0, 4, true },
        { "aim_priority", 0, 3, true }, { "aim_key2_hitbox", 0, 5, true },
        { "trigger_hold_ms", 15, 300, true }, { "trigger_tap_ms", 50, 2000, true },
        { "trigger_fire_mode", 0, 1, true }, { "trigger_max_distance", 0, 500, false },
        { "fps_cap", 30, 240, true }, { "render_scale", 50, 150, true },
        { "menu_scale", 80, 140, true }, { "theme_id", 0, 4, true },
        { "hit_marker_ms", 80, 500, true }, { "hit_marker_size", 4, 16, false },
        { "hit_marker_style", 0, 3, true }, { "hit_chain_ms", 300, 2000, true },
        { "crosshair_size", 2, 60, false }, { "crosshair_thickness", 1, 8, false },
        { "crosshair_gap", 0, 30, false }, { "crosshair_color", 0, 3, true },
        { "crosshair_style", 0, 3, true }, { "box_style", 0, 7, true },
        { "box_fill_pct", 0, 100, true }, { "box_radius_px", 0, 16, true },
        { "box_thickness", 1, 4, false }, { "near_range", 20, 150, false },
        { "skeleton_width_pct", 50, 300, true }, { "skeleton_color_mode", 0, 2, true },
        { "skeleton_style", 0, 2, true }, { "skeleton_range", 0, 500, false },
        { "fov_circle_style", 0, 3, true }, { "snapline_width", 1, 4, true },
        { "snapline_style", 0, 3, true }, { "snapline_end", 0, 2, true },
        { "head_shape", 0, 6, true }, { "head_size", 2, 8, false },
        { "radar_size", 80, 360, false }, { "radar_range", 20, 800, false },
        { "radar_shape", 0, 1, true }, { "radar_corner", 0, 3, true },
        { "radar_blip_pct", 50, 200, true }, { "radar_opacity", 30, 100, true },
        { "radar_cone_length", 25, 100, true }, { "radar_blip_style", 0, 2, true },
        { "distance_unit", 0, 1, true }, { "sound_volume", 0, 100, true },
        { "aim_smooth_percent", 0, 100, true }, { "max_name_chars", 0, 32, true },
        { "min_distance", 0, 1000, false }, { "battle_mode_range", 10, 200, false },
        { "loot_min_rarity", 0, 5, true }, { "loot_max_distance", 20, 500, false },
        { "loot_fov_radius", 60, 900, false }, { "loot_dot_size", 2, 8, false },
        { "fov_arrow_radius", 0, 600, false }, { "fov_arrow_size", 4, 16, false },
        { "fov_arrow_style", 0, 2, true }, { "smart_health_threshold", 0, 100, true },
        { "smart_shield_threshold", 0, 100, true }, { "container_range", 20, 500, false }
    };
    return ranges;
}

inline const std::vector<const char*>& settingsBoolKeys()
{
    static const std::vector<const char*> keys = {
        "esp_enabled", "box", "snaplines", "names", "distance", "skeleton", "team_check",
        "show_bots", "show_dbno", "aimbot", "triggerbot", "radar", "radar_cone", "fov_circle",
        "hud", "auto_update_offsets", "auto_update", "self_hud", "loot_esp", "auto_play",
        "advanced_view", "onboarding_done", "reduce_motion", "stream_proof", "auto_save"
    };
    return keys;
}

inline bool readJsonFile(const std::string& path, nlohmann::json& out, std::string& error)
{
    std::string text;
    if (!fileExists(path)) { error = "file is missing"; return false; }
    if (!readText(path, text)) { error = "file cannot be read"; return false; }
    try {
        out = nlohmann::json::parse(text);
    } catch (const std::exception& e) {
        error = std::string("not valid JSON: ") + e.what();
        return false;
    }
    return true;
}

inline Check checkVersionConsistency(const std::string& root, const std::string& version, const std::string& readme, const std::string& changelog, const std::string& security)
{
    Check c;
    c.name = "version_consistency";
    std::vector<std::string> problems;
    if (version.empty()) {
        problems.push_back("src/selfupdate.cpp has no versionString()");
    } else {
        const std::string badge = readmeBadgeVersion(readme);
        if (badge.empty()) problems.push_back("README badge has no Download-v version");
        else if (badge != version) problems.push_back("README badge says v" + badge + ", source is " + version);
        const std::string top = changelogTopVersion(changelog);
        if (top.empty()) problems.push_back("CHANGELOG has no ## entry");
        else if (top != version) problems.push_back("CHANGELOG top entry says " + top + ", source is " + version);
        const std::string sec = securityVersion(security);
        if (sec.empty()) problems.push_back("SECURITY.md has no supported version");
        else if (sec != version) problems.push_back("SECURITY.md says v" + sec + ", source is " + version);
        const ReadmeClaims claims = parseReadmeClaims(readme);
        if (!claims.hasQuick) problems.push_back("README quick start test line is missing");
        else if (!claims.quickVersion.empty() && claims.quickVersion != version)
            problems.push_back("README quick start says at " + claims.quickVersion + ", source is " + version);
        if (!claims.hasTested) problems.push_back("README tested line is missing");
        else if (!claims.testedVersion.empty() && claims.testedVersion != version)
            problems.push_back("README tested line says at " + claims.testedVersion + ", source is " + version);
        const std::string noNew = noNewOffsetsVersion(readme);
        if (!noNew.empty() && noNew != version)
            problems.push_back("README says " + noNew + " adds no new memory offsets, source is " + version);
    }
    c.ok = problems.empty();
    c.detail = c.ok ? ("version " + version + " matches README, CHANGELOG, SECURITY and test lines")
                    : joinList(problems, "; ");
    (void)root;
    return c;
}

inline Check checkReadmeTruth(const std::string& readme, const std::string& version, const TestsInfo& tests)
{
    Check c;
    c.name = "readme_truth";
    std::vector<std::string> problems;
    if (readme.empty()) {
        problems.push_back("README.md is missing");
    } else {
        const ReadmeClaims claims = parseReadmeClaims(readme);
        if (!claims.hasQuick) problems.push_back("quick start test line is missing or does not say 0 failures");
        if (!claims.hasTested) problems.push_back("tested line is missing or does not say 0 failures");
        if (claims.hasQuick && claims.hasTested && claims.quickCount != claims.testedCount)
            problems.push_back("quick start says " + std::to_string(claims.quickCount) + " checks, tested line says " + std::to_string(claims.testedCount));
        if (tests.known) {
            if (claims.hasQuick && claims.quickCount != tests.total)
                problems.push_back("README says " + std::to_string(claims.quickCount) + " checks, last test result has " + std::to_string(tests.total));
            if (claims.hasTested && claims.testedCount != tests.total)
                problems.push_back("tested line says " + std::to_string(claims.testedCount) + " checks, last test result has " + std::to_string(tests.total));
            if (tests.failed > 0)
                problems.push_back("last test result has " + std::to_string(tests.failed) + " failures");
        }
        if (!version.empty()) {
            if (claims.hasQuick && !claims.quickVersion.empty() && claims.quickVersion != version)
                problems.push_back("quick start version is " + claims.quickVersion + ", source is " + version);
            if (claims.hasTested && !claims.testedVersion.empty() && claims.testedVersion != version)
                problems.push_back("tested line version is " + claims.testedVersion + ", source is " + version);
        }
        if (!readmeHasAgentSection(readme)) problems.push_back("README has no Repo agent section");
    }
    c.ok = problems.empty();
    if (c.ok) {
        c.detail = "README test lines match " + (tests.known ? "the last test result (" + std::to_string(tests.total) + " checks, 0 failures)" : std::string("each other")) + " and the Repo agent section is present";
    } else {
        c.detail = joinList(problems, "; ");
    }
    return c;
}

inline int jsonIntValue(const nlohmann::json& section, const char* key, int fallback)
{
    if (!section.is_object() || !section.contains(key)) return fallback;
    const auto& v = section[key];
    if (v.is_number_integer()) return v.get<int>();
    if (v.is_number_unsigned()) return static_cast<int>(v.get<unsigned int>());
    if (v.is_number_float()) return static_cast<int>(v.get<double>());
    return fallback;
}

// Pure copy of the required checks in nf::Offsets::load so dry-run and the
// cycle check can validate without reading or writing any file twice.
inline bool validateOffsetsJson(const nlohmann::json& j, std::string& error)
{
    const nlohmann::json core = j.is_object() && j.contains("core") && j["core"].is_object() ? j["core"] : nlohmann::json::object();
    const uint64_t gEngine = nf::parseHexValue(nf::hexFromJson(core, "gEngine"));
    const uint64_t gameViewport = nf::parseHexValue(nf::hexFromJson(core, "GameViewport"));
    const uint64_t gameInstance = nf::parseHexValue(nf::hexFromJson(core, "GameInstance"));
    const uint64_t gameState = nf::parseHexValue(nf::hexFromJson(core, "GameState"));
    if (gEngine == 0 || gameViewport == 0 || gameInstance == 0 || gameState == 0) {
        error = "offsets.json is missing core.gEngine / core.GameViewport / core.GameInstance / core.GameState";
        return false;
    }
    const nlohmann::json bones = j.is_object() && j.contains("bones") && j["bones"].is_object() ? j["bones"] : nlohmann::json::object();
    const int stride = jsonIntValue(bones, "stride", 96);
    const int count = jsonIntValue(bones, "count", 135);
    if (stride < 32 || stride > 512 || count < 16 || count > 1024) {
        error = "offsets.json bones.stride / bones.count are out of range";
        return false;
    }
    return true;
}

inline Check checkOffsetsFromJson(const nlohmann::json& j, bool parsed, const std::string& parseError)
{
    Check c;
    c.name = "offsets_check";
    if (!parsed) {
        c.ok = false;
        c.detail = "offsets.json: " + (parseError.empty() ? std::string("file is missing") : parseError);
        return c;
    }
    std::vector<std::string> problems;
    std::string validationError;
    if (!validateOffsetsJson(j, validationError)) problems.push_back(validationError);
    if (!j.contains("meta") || !j["meta"].is_object()) problems.push_back("meta is missing");
    else {
        if (jsonStringOr(j["meta"], "module").empty()) problems.push_back("meta.module is empty");
        if (jsonStringOr(j["meta"], "build").empty()) problems.push_back("meta.build is empty");
    }
    c.ok = problems.empty();
    if (c.ok) {
        c.detail = "offsets.json valid: build " + jsonStringOr(j["meta"], "build")
            + ", module " + jsonStringOr(j["meta"], "module");
    } else {
        c.detail = joinList(problems, "; ");
    }
    return c;
}

inline Check checkOffsets(const std::string& root)
{
    nlohmann::json j;
    std::string error;
    const bool parsed = readJsonFile(joinPath(root, "offsets.json"), j, error);
    return checkOffsetsFromJson(j, parsed, error);
}

inline Check checkSettingsFromJson(const nlohmann::json& j, bool parsed, const std::string& parseError)
{
    Check c;
    c.name = "settings_check";
    if (!parsed) {
        c.ok = false;
        c.detail = "offsets.json: " + parseError;
        return c;
    }
    if (!j.contains("settings") || !j["settings"].is_object()) {
        c.ok = false;
        c.detail = "settings block is missing";
        return c;
    }
    const nlohmann::json& s = j["settings"];
    std::vector<std::string> problems;
    for (const auto& r : settingsRanges()) {
        if (!s.contains(r.key)) continue;
        const auto& v = s[r.key];
        if (!v.is_number()) {
            problems.push_back(std::string(r.key) + " is not a number");
            continue;
        }
        const double num = v.get<double>();
        if (num < static_cast<double>(r.min) || num > static_cast<double>(r.max)) {
            char buf[128]{};
            std::snprintf(buf, sizeof(buf), "%s is %.4g (range %d..%d)", r.key, num, r.min, r.max);
            problems.push_back(buf);
        }
    }
    for (const char* key : settingsBoolKeys()) {
        if (s.contains(key) && !s[key].is_boolean()) problems.push_back(std::string(key) + " is not a boolean");
    }
    c.ok = problems.empty();
    c.detail = c.ok ? ("settings block has " + std::to_string(s.size()) + " keys and all values are in range")
                    : joinList(problems, "; ");
    return c;
}

inline Check checkSettings(const std::string& root)
{
    nlohmann::json j;
    std::string error;
    const bool parsed = readJsonFile(joinPath(root, "offsets.json"), j, error);
    return checkSettingsFromJson(j, parsed, error);
}

inline Check checkEnglishWith(const std::vector<EnglishFinding>& found, size_t fileCount)
{
    Check c;
    c.name = "english_check";
    if (found.empty()) {
        c.ok = true;
        c.detail = "no Spanish text found in " + std::to_string(fileCount) + " files";
        return c;
    }
    std::vector<std::string> items;
    for (size_t i = 0; i < found.size() && i < 5; ++i) {
        items.push_back(found[i].file + ":" + std::to_string(found[i].line) + " '" + found[i].word + "'");
    }
    c.ok = false;
    c.detail = std::to_string(found.size()) + " Spanish leftovers: " + joinList(items, ", ");
    return c;
}

inline Check checkEnglish(const std::string& root)
{
    const std::vector<std::string> files = englishScanFiles(root);
    return checkEnglishWith(scanEnglishFiles(root, files), files.size());
}

inline Check checkMemory(const std::string& root, const Options& options)
{
    Check c;
    c.name = "memory_valid";
    bool ok = false;
    std::string why;
    const Memory mem = loadMemory(memoryPathFor(root, options), &ok, &why);
    c.ok = ok;
    if (ok) {
        c.detail = "agent-memory.json valid: " + std::to_string(mem.history.size()) + " history entries, "
            + std::to_string(mem.stats.size()) + " kinds, " + std::to_string(mem.blocked.size()) + " blocked";
    } else {
        c.detail = why;
    }
    return c;
}

// ---- README layout and agent docs (1.92) ------------------------------------

struct LayoutLine {
    size_t start = 0;
    size_t end = 0;
    std::string path;
};

inline std::vector<LayoutLine> readmeLayoutLines(const std::string& readme, bool* hasBlock, size_t* blockStart, size_t* blockEnd)
{
    std::vector<LayoutLine> out;
    if (hasBlock) *hasBlock = false;
    const size_t heading = readme.find("## Layout");
    if (heading == std::string::npos) return out;
    const size_t fenceOpen = readme.find("```", heading);
    if (fenceOpen == std::string::npos) return out;
    const size_t bodyStart = readme.find('\n', fenceOpen);
    if (bodyStart == std::string::npos) return out;
    const size_t fenceClose = readme.find("```", bodyStart + 1);
    if (fenceClose == std::string::npos) return out;
    if (hasBlock) *hasBlock = true;
    if (blockStart) *blockStart = bodyStart + 1;
    if (blockEnd) *blockEnd = fenceClose;
    size_t pos = bodyStart + 1;
    while (pos < fenceClose) {
        const size_t lineEnd = readme.find('\n', pos);
        const size_t end = (lineEnd == std::string::npos || lineEnd > fenceClose) ? fenceClose : lineEnd;
        const std::string line = readme.substr(pos, end - pos);
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        size_t j = i;
        while (j < line.size() && line[j] != ' ' && line[j] != '\t' && line[j] != '\r') ++j;
        const std::string token = line.substr(i, j - i);
        if (!token.empty()) out.push_back(LayoutLine{ pos, end, token });
        if (lineEnd == std::string::npos || lineEnd >= fenceClose) break;
        pos = lineEnd + 1;
    }
    return out;
}

struct LayoutRequired {
    const char* path;
    const char* description;
};

inline const std::vector<LayoutRequired>& layoutRequiredEntries()
{
    static const std::vector<LayoutRequired> entries = {
        { "src/selfupdate.cpp", "GitHub feed, SHA-256 verify, exe swap and recovery" },
        { "src/agent.hpp", "repo agent: observe, decide, act, learn, memory" },
        { "offsets.json", "version-dependent numbers" },
        { "agent-memory.json", "repo agent memory (stats, blocked actions, history)" }
    };
    return entries;
}

// agent-memory.json is created by the agent, so it may be listed before the
// file exists on disk.
inline bool layoutRuntimeFile(const std::string& path)
{
    return path == "agent-memory.json";
}

inline bool layoutPathExists(const std::string& root, const std::string& token)
{
    std::string path = token;
    while (!path.empty() && path.back() == '/') path.pop_back();
    if (path.empty()) return true;
    return pathExists(joinPath(root, path));
}

inline Check checkReadmeLayout(const std::string& root, const std::string& readme)
{
    Check c;
    c.name = "readme_layout";
    if (readme.empty()) {
        c.ok = false;
        c.detail = "README.md is missing";
        return c;
    }
    bool hasBlock = false;
    const std::vector<LayoutLine> lines = readmeLayoutLines(readme, &hasBlock, nullptr, nullptr);
    if (!hasBlock) {
        c.ok = false;
        c.detail = "README has no Layout block";
        return c;
    }
    std::vector<std::string> problems;
    std::set<std::string> listed;
    for (const auto& line : lines) {
        listed.insert(line.path);
        if (layoutRuntimeFile(line.path)) continue;
        if (!layoutPathExists(root, line.path))
            problems.push_back("Layout lists " + line.path + " but it is missing");
    }
    for (const auto& req : layoutRequiredEntries()) {
        const std::string p = req.path;
        if ((layoutRuntimeFile(p) || layoutPathExists(root, p)) && !listed.count(p))
            problems.push_back("Layout is missing " + p);
    }
    c.ok = problems.empty();
    c.detail = c.ok ? ("README Layout lists " + std::to_string(lines.size()) + " real paths and all key files")
                    : joinList(problems, "; ");
    return c;
}

inline std::string readmeAgentSectionText(const std::string& readme)
{
    const size_t h = readme.find("## Repo agent");
    if (h == std::string::npos) return {};
    const size_t next = readme.find("\n## ", h + 3);
    return readme.substr(h, next == std::string::npos ? std::string::npos : next - h);
}

inline Check checkAgentDocs(const std::string& readme)
{
    Check c;
    c.name = "agent_docs";
    if (readme.empty()) {
        c.ok = false;
        c.detail = "README.md is missing";
        return c;
    }
    const std::string section = readmeAgentSectionText(readme);
    if (section.empty()) {
        c.ok = false;
        c.detail = "README has no Repo agent section";
        return c;
    }
    const char* tokens[] = { "--agent-run", "--agent-dry-run", "--agent-status", "--agent-json",
        "agent-memory.json", "hit rate" };
    std::vector<std::string> missing;
    for (const char* t : tokens) {
        if (section.find(t) == std::string::npos) missing.push_back(t);
    }
    c.ok = missing.empty();
    c.detail = c.ok ? "README Repo agent section lists the CLI, memory file and report format"
                    : "Repo agent section is missing: " + joinList(missing, ", ");
    return c;
}

inline Check checkDocsFreshness(const std::string& root, const std::string& version)
{
    Check c;
    c.name = "docs_freshness";
    std::vector<std::string> problems;
    std::string offsetsDoc, researchDoc;
    const bool hasOffsets = readText(joinPath(root, "docs/OFFSETS-CURRENT.md"), offsetsDoc);
    const bool hasResearch = readText(joinPath(root, "docs/RESEARCH-NOTES.md"), researchDoc);
    if (!hasOffsets) problems.push_back("docs/OFFSETS-CURRENT.md is missing");
    if (!hasResearch) problems.push_back("docs/RESEARCH-NOTES.md is missing");
    if (version.empty()) {
        problems.push_back("source version is missing");
    } else {
        if (hasOffsets && offsetsDoc.find(version + " notes") == std::string::npos)
            problems.push_back("docs/OFFSETS-CURRENT.md has no " + version + " notes section");
        if (hasResearch && researchDoc.find(version + " research") == std::string::npos)
            problems.push_back("docs/RESEARCH-NOTES.md has no " + version + " research section");
    }
    c.ok = problems.empty();
    c.detail = c.ok ? ("docs mention " + version + " in offsets notes and research notes")
                    : joinList(problems, "; ");
    return c;
}

inline Check checkTestsResult(const TestsInfo& tests, const std::string& version = {})
{
    Check c;
    c.name = "tests_result";
    if (!tests.known) {
        c.ok = true;
        c.detail = "no saved test result yet (run tests.bat to refresh build/last-test-result.json)";
        return c;
    }
    c.ok = tests.failed == 0;
    c.detail = std::to_string(tests.passed) + "/" + std::to_string(tests.total) + " passed, "
        + std::to_string(tests.failed) + " failed (" + tests.command + ")";
    if (!version.empty() && !tests.version.empty() && tests.version != version) {
        c.ok = false;
        c.detail += "; saved result is from " + tests.version + ", source is " + version;
    }
    return c;
}

inline Check checkCiWorkflows(const std::string& root)
{
    Check c;
    c.name = "ci_workflows";
    const char* names[3] = { "release.yml", "windows.yml", "offsets-check.yml" };
    std::vector<std::string> present;
    std::vector<std::string> missing;
    for (const char* n : names) {
        if (fileExists(joinPath(root, std::string(".github/workflows/") + n))) present.push_back(n);
        else missing.push_back(n);
    }
    c.ok = missing.empty();
    c.detail = std::to_string(present.size()) + " of 3 workflows present";
    if (!present.empty()) c.detail += " (" + joinList(present, ", ") + ")";
    if (!missing.empty()) c.detail += "; missing: " + joinList(missing, ", ");
    return c;
}

inline Check checkDeps(const std::string& root, DepsInfo& deps)
{
    Check c;
    c.name = "deps_vendored";
    const bool imgui = fileExists(joinPath(root, "third_party/imgui/imgui.cpp"));
    const bool json = fileExists(joinPath(root, "third_party/json/nlohmann/json.hpp"));
    deps.pinned = (imgui ? 1 : 0) + (json ? 1 : 0);
    deps.missing = 2 - deps.pinned;
    deps.outdated = 0;
    deps.detail = std::to_string(deps.pinned) + " of 2 vendored dependencies present (imgui, nlohmann/json)";
    if (deps.missing > 0) deps.detail += "; missing " + std::to_string(deps.missing);
    c.ok = deps.missing == 0;
    c.detail = deps.detail;
    return c;
}

// ---- workflow pins, gitignore and CHANGELOG truth (1.93) --------------------

inline Check checkWorkflowPins(const std::string& root)
{
    Check c;
    c.name = "workflow_pins";
    const std::string dir = joinPath(root, ".github/workflows");
    std::error_code ec;
    std::vector<std::string> files;
    std::filesystem::directory_iterator it(dir, ec);
    if (!ec) {
        for (const auto& entry : it) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string ext = lowerAscii(entry.path().extension().string());
            if (ext != ".yml" && ext != ".yaml") continue;
            files.push_back(entry.path().filename().string());
        }
    }
    std::sort(files.begin(), files.end());
    int total = 0, pinned = 0;
    std::vector<std::string> problems;
    for (const std::string& name : files) {
        std::string text;
        if (!readText(joinPath(dir, name), text)) continue;
        size_t pos = 0;
        while (pos < text.size()) {
            const size_t lineEnd = text.find('\n', pos);
            const std::string line = trimCopy(text.substr(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos));
            size_t usesAt = std::string::npos;
            if (line.rfind("uses:", 0) == 0) usesAt = 0;
            else if (line.rfind("- uses:", 0) == 0) usesAt = 2;
            if (usesAt != std::string::npos) {
                std::string value = trimCopy(line.substr(usesAt + 5));
                const size_t hash = value.find('#');
                if (hash != std::string::npos) value = trimCopy(value.substr(0, hash));
                if (!value.empty() && (value.front() == '"' || value.front() == '\'')) value = value.substr(1);
                if (!value.empty() && (value.back() == '"' || value.back() == '\'')) value.pop_back();
                if (!value.empty() && value.rfind("./", 0) != 0 && value.rfind("docker://", 0) != 0) {
                    ++total;
                    bool ok = false;
                    const size_t at = value.rfind('@');
                    if (at != std::string::npos) {
                        const std::string ref = value.substr(at + 1);
                        ok = ref.size() == 40;
                        for (char ch : ref) {
                            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok) ++pinned;
                    else problems.push_back(name + ": " + value + " is not pinned to a commit SHA");
                }
            }
            if (lineEnd == std::string::npos) break;
            pos = lineEnd + 1;
        }
    }
    if (total == 0) {
        c.ok = true;
        c.detail = "no workflow uses lines to pin";
        return c;
    }
    c.ok = problems.empty();
    c.detail = c.ok ? (std::to_string(pinned) + " of " + std::to_string(total) + " workflow actions pinned to commit SHAs")
                    : joinList(problems, "; ");
    return c;
}

// 1.94: release workflow truth. The release job is what ships every update, so
// the agent checks that release.yml still runs tests, build, version check,
// signing, notes and the 5 published assets, and that the tools exist.
inline Check checkReleaseWorkflow(const std::string& root)
{
    Check c;
    c.name = "release_workflow_truth";
    const std::string rel = joinPath(root, ".github/workflows/release.yml");
    std::string text;
    if (!readText(rel, text)) {
        c.ok = false;
        c.detail = ".github/workflows/release.yml is missing";
        return c;
    }
    struct Required { const char* token; const char* label; };
    static const Required required[] = {
        { "tests.bat", "run tests.bat" },
        { "build.bat", "run build.bat" },
        { "--version", "check the exe version" },
        { "nightfall $version", "compare the exe version to the tag" },
        { "tools/sign-update.mjs", "sign the checksums" },
        { "tools/release-notes.mjs", "build notes from CHANGELOG" },
        { "nightfall.exe", "publish nightfall.exe" },
        { "offsets.json", "publish offsets.json" },
        { "README.md", "publish README.md" },
        { "SHA256SUMS.txt", "publish SHA256SUMS.txt" },
        { "SHA256SUMS.txt.sig", "publish SHA256SUMS.txt.sig" },
    };
    std::vector<std::string> problems;
    for (const Required& r : required) {
        if (text.find(r.token) == std::string::npos)
            problems.push_back(std::string("release.yml does not ") + r.label);
    }
    if (!fileExists(joinPath(root, "tools/sign-update.mjs"))) problems.push_back("tools/sign-update.mjs is missing");
    if (!fileExists(joinPath(root, "tools/release-notes.mjs"))) problems.push_back("tools/release-notes.mjs is missing");
    c.ok = problems.empty();
    c.detail = c.ok ? "release workflow runs tests, build, version check, signing, notes and 5 assets"
                    : joinList(problems, "; ");
    return c;
}

inline const std::vector<const char*>& gitignoreRequiredPatterns()
{
    static const std::vector<const char*> patterns = { "build/", "*.obj", "*.exe", "*.pdb", "SHA256SUMS.txt" };
    return patterns;
}

inline std::set<std::string> gitignorePatternSet(const std::string& text)
{
    std::set<std::string> out;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t lineEnd = text.find('\n', pos);
        const std::string line = trimCopy(text.substr(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos));
        if (!line.empty() && line[0] != '#') out.insert(line);
        if (lineEnd == std::string::npos) break;
        pos = lineEnd + 1;
    }
    return out;
}

inline Check checkGitignore(const std::string& root)
{
    Check c;
    c.name = "gitignore_hygiene";
    std::string text;
    if (!readText(joinPath(root, ".gitignore"), text)) {
        c.ok = false;
        c.detail = ".gitignore is missing";
        return c;
    }
    const std::set<std::string> have = gitignorePatternSet(text);
    std::vector<std::string> missing;
    for (const char* p : gitignoreRequiredPatterns()) {
        if (!have.count(p)) missing.push_back(p);
    }
    c.ok = missing.empty();
    c.detail = c.ok ? ".gitignore ignores build output and checksum files"
                    : ".gitignore is missing " + joinList(missing, ", ");
    return c;
}

inline std::string changelogTopSection(const std::string& changelog)
{
    size_t pos = 0;
    size_t start = std::string::npos;
    while (pos < changelog.size()) {
        const size_t lineEnd = changelog.find('\n', pos);
        const std::string line = changelog.substr(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos);
        if (line.rfind("## ", 0) == 0) {
            if (start == std::string::npos) start = pos;
            else return changelog.substr(start, pos - start);
        }
        if (lineEnd == std::string::npos) break;
        pos = lineEnd + 1;
    }
    return start == std::string::npos ? std::string() : changelog.substr(start);
}

// Finds the first "<number> checks" token in a CHANGELOG section. A token
// followed by "total" (like "15 checks total") counts the checks in the agent,
// not the saved test result, so it is skipped.
inline bool changelogChecksRange(const std::string& section, size_t& start, size_t& end)
{
    const std::string word = " checks";
    size_t pos = 0;
    while (true) {
        const size_t p = section.find(word, pos);
        if (p == std::string::npos) return false;
        pos = p + word.size();
        size_t after = pos;
        while (after < section.size() && (section[after] == ' ' || section[after] == '\t')) ++after;
        if (section.compare(after, 5, "total") == 0) continue;
        size_t digits = p;
        while (digits > 0 && section[digits - 1] >= '0' && section[digits - 1] <= '9') --digits;
        if (digits < p && (digits == 0 || !std::isalnum(static_cast<unsigned char>(section[digits - 1])))) {
            start = digits;
            end = p;
            return true;
        }
    }
}

inline int changelogChecksCount(const std::string& section)
{
    size_t start = 0, end = 0;
    if (!changelogChecksRange(section, start, end)) return -1;
    int value = 0;
    for (size_t i = start; i < end; ++i) value = value * 10 + (section[i] - '0');
    return value;
}

inline Check checkChangelogTruth(const std::string& changelog, const std::string& version, const TestsInfo& tests)
{
    Check c;
    c.name = "changelog_truth";
    if (changelog.empty()) {
        c.ok = false;
        c.detail = "CHANGELOG.md is missing";
        return c;
    }
    const std::string top = changelogTopVersion(changelog);
    std::vector<std::string> problems;
    if (top.empty()) problems.push_back("CHANGELOG has no ## entry");
    else if (!version.empty() && top != version) problems.push_back("CHANGELOG top entry is " + top + ", source is " + version);
    if (tests.known && tests.total > 0) {
        const std::string section = changelogTopSection(changelog);
        const int count = changelogChecksCount(section);
        if (count < 0) problems.push_back("top CHANGELOG entry has no test count (add \"" + std::to_string(tests.total) + " checks\")");
        else if (count != tests.total)
            problems.push_back("CHANGELOG says " + std::to_string(count) + " checks, last test result has " + std::to_string(tests.total));
    }
    c.ok = problems.empty();
    if (c.ok) {
        c.detail = tests.known ? ("CHANGELOG " + top + " entry matches " + std::to_string(tests.total) + " checks")
                               : ("CHANGELOG top entry is " + top);
    } else {
        c.detail = joinList(problems, "; ");
    }
    return c;
}

inline Observation observe(const Options& options = {})
{
    const auto started = std::chrono::steady_clock::now();
    Observation obs;
    obs.timestamp = options.timestamp.empty() ? nowIso() : options.timestamp;
    obs.root = findRoot(options.root);
    const std::string& root = obs.root;

    std::string readme, changelog, security;
    if (!root.empty()) {
        readText(joinPath(root, "README.md"), readme);
        readText(joinPath(root, "CHANGELOG.md"), changelog);
        readText(joinPath(root, "SECURITY.md"), security);
    }
    obs.version = root.empty() ? std::string() : sourceVersion(root);
    std::vector<std::string> failureLines;
    obs.tests = readSavedTests(root, &failureLines);

    // 1.92: read offsets.json once and reuse the parsed JSON for both checks.
    nlohmann::json offsetsJson;
    std::string offsetsError;
    bool offsetsParsed = false;
    if (root.empty()) {
        offsetsError = "no repo root found";
    } else {
        const std::string offsetsPath = joinPath(root, "offsets.json");
        std::string offsetsText;
        if (!fileExists(offsetsPath)) offsetsError = "file is missing";
        else if (!readText(offsetsPath, offsetsText)) offsetsError = "file cannot be read";
        else {
            try {
                offsetsJson = nlohmann::json::parse(offsetsText);
                offsetsParsed = true;
            } catch (const std::exception& e) {
                offsetsError = std::string("not valid JSON: ") + e.what();
            }
        }
    }

    // 1.92: list and scan the English files once and reuse both.
    std::vector<std::string> englishFiles;
    std::vector<EnglishFinding> englishFound;
    if (!root.empty()) {
        englishFiles = englishScanFiles(root);
        englishFound = scanEnglishFiles(root, englishFiles);
    }

    obs.checks.push_back(checkVersionConsistency(root, obs.version, readme, changelog, security));
    obs.checks.push_back(checkReadmeTruth(readme, obs.version, obs.tests));
    obs.checks.push_back(checkChangelogTruth(changelog, obs.version, obs.tests));
    obs.checks.push_back(checkReadmeLayout(root, readme));
    obs.checks.push_back(checkAgentDocs(readme));
    obs.checks.push_back(checkOffsetsFromJson(offsetsJson, offsetsParsed, offsetsError));
    obs.checks.push_back(checkSettingsFromJson(offsetsJson, offsetsParsed, offsetsError));
    obs.checks.push_back(checkEnglishWith(englishFound, englishFiles.size()));
    obs.checks.push_back(checkDocsFreshness(root, obs.version));
    obs.checks.push_back(checkMemory(root, options));
    obs.checks.push_back(checkTestsResult(obs.tests, obs.version));
    const Check ciCheck = checkCiWorkflows(root);
    obs.checks.push_back(ciCheck);
    obs.checks.push_back(checkWorkflowPins(root));
    obs.checks.push_back(checkReleaseWorkflow(root));
    obs.checks.push_back(checkDeps(root, obs.deps));
    obs.checks.push_back(checkGitignore(root));

    if (ciCheck.ok) obs.ci = ciCheck.detail + "; last run unknown";
    else obs.ci = "unknown";

    obs.checksOk = 0;
    for (const auto& c : obs.checks) {
        if (c.ok) ++obs.checksOk;
        else if (obs.errors.size() < 10) obs.errors.push_back(c.name + ": " + c.detail);
    }
    for (const auto& line : failureLines) {
        if (obs.errors.size() >= 10) break;
        obs.errors.push_back("tests: " + line);
    }
    const auto finished = std::chrono::steady_clock::now();
    obs.observeMs = std::chrono::duration<double, std::milli>(finished - started).count();
    return obs;
}

// ---- decide -----------------------------------------------------------------

inline std::vector<Candidate> decide(const Observation& obs, const Memory* memoryOverride = nullptr)
{
    Memory loaded;
    const Memory* mem = memoryOverride;
    if (!mem) {
        loaded = loadMemory(memoryPathFor(obs.root, Options{}), nullptr);
        mem = &loaded;
    }
    std::vector<Candidate> out;
    auto add = [&](const std::string& kind, const std::string& context, const std::string& title,
                   const std::string& reason, double base, const std::string& expected) {
        Candidate c;
        c.id = kind + "@" + context;
        c.kind = kind;
        c.context = context;
        c.title = title;
        c.reason = reason;
        c.base = base;
        c.score = scoreFor(base, *mem, kind, context, obs.timestamp);
        c.expected = expected;
        out.push_back(c);
    };
    auto failed = [&](const std::string& name, const Check** outCheck) -> bool {
        const Check* c = findCheck(obs, name);
        if (outCheck) *outCheck = c;
        return c != nullptr && !c->ok;
    };

    // A saved test result with real failures can be reported but never faked;
    // a stale result version alone is not an action the agent can run.
    const Check* testsCheck = nullptr;
    if (failed("tests_result", &testsCheck) && obs.tests.failed > 0) {
        add("fix_failing_tests", "tests_result", "Fix failing headless tests", testsCheck->detail, 0.97,
            "tests.bat reports 0 failures");
    }
    const Check* versionCheck = nullptr;
    if (failed("version_consistency", &versionCheck)) {
        add("bump_version_consistency", "version_consistency",
            obs.version.empty() ? "Sync version docs" : ("Sync version docs to " + obs.version),
            versionCheck->detail, 0.98,
            "README, SECURITY, CHANGELOG and test lines match the source version");
    }
    const Check* readmeCheck = nullptr;
    if (failed("readme_truth", &readmeCheck)) {
        add("fix_readme_truth", "readme_truth", "Fix README claims", readmeCheck->detail, 0.95,
            "README test counts match the saved test result and the Repo agent section is present");
    }
    const Check* changelogCheck = nullptr;
    if (failed("changelog_truth", &changelogCheck)) {
        add("fix_changelog_count", "changelog_truth", "Fix CHANGELOG test count", changelogCheck->detail, 0.81,
            "CHANGELOG top entry states the current test count from the saved result");
    }
    const Check* offsetsCheck = nullptr;
    if (failed("offsets_check", &offsetsCheck)) {
        add("fix_offsets_file", "offsets_check", "Repair offsets.json metadata", offsetsCheck->detail, 0.90,
            "offsets.json loads and meta.module / meta.build are present");
    }
    const Check* settingsCheck = nullptr;
    if (failed("settings_check", &settingsCheck)) {
        add("fix_settings_defaults", "settings_check", "Clamp settings to safe ranges", settingsCheck->detail, 0.88,
            "offsets.json settings are in range");
    }
    const Check* englishCheck = nullptr;
    if (failed("english_check", &englishCheck)) {
        add("fix_english_text", "english_check", "Replace Spanish text with English", englishCheck->detail, 0.85,
            "docs and source contain no Spanish leftovers");
    }
    const Check* layoutCheck = nullptr;
    if (failed("readme_layout", &layoutCheck)) {
        add("fix_readme_layout", "readme_layout", "Fix README layout", layoutCheck->detail, 0.83,
            "README Layout lists only real files and all key files");
    }
    const Check* agentDocsCheck = nullptr;
    if (failed("agent_docs", &agentDocsCheck)) {
        add("fix_agent_docs", "agent_docs", "Refresh Repo agent docs", agentDocsCheck->detail, 0.79,
            "README Repo agent section lists the CLI, memory file and report format");
    }
    const Check* docsCheck = nullptr;
    if (failed("docs_freshness", &docsCheck)) {
        add("fix_docs_freshness", "docs_freshness", "Refresh docs version notes", docsCheck->detail, 0.78,
            "docs/OFFSETS-CURRENT.md and docs/RESEARCH-NOTES.md mention the source version");
    }
    const Check* gitignoreCheck = nullptr;
    if (failed("gitignore_hygiene", &gitignoreCheck)) {
        add("fix_gitignore", "gitignore_hygiene", "Fix .gitignore patterns", gitignoreCheck->detail, 0.82,
            ".gitignore ignores build/, *.obj, *.exe, *.pdb and SHA256SUMS.txt");
    }
    const Check* memoryCheck = nullptr;
    const bool memoryFailed = failed("memory_valid", &memoryCheck);
    if (memoryFailed) {
        add("fix_agent_memory", "memory_valid", "Repair agent memory", memoryCheck->detail, 0.80,
            "agent-memory.json is valid and matches schema version 1");
    } else {
        add("memory_health", "memory_health", "Memory health check",
            "repo checks pass; keep memory compact and record the cycle", 0.20,
            "agent memory stays valid, history stays capped at 200 and the observation is saved");
    }

    std::sort(out.begin(), out.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.base != b.base) return a.base > b.base;
        if (a.kind != b.kind) return a.kind < b.kind;
        return a.context < b.context;
    });
    return out;
}

// ---- act --------------------------------------------------------------------

inline ActionResult result(bool ok, bool changed, const std::string& detail)
{
    ActionResult r;
    r.ok = ok;
    r.changed = changed;
    r.detail = detail;
    return r;
}

inline ActionResult actBumpVersion(const std::string& root, const std::string& version, bool dryRun)
{
    if (version.empty()) return result(false, false, "source version is missing");
    std::string readme, security, changelog;
    if (!readText(joinPath(root, "README.md"), readme)) return result(false, false, "README.md is missing");
    readText(joinPath(root, "SECURITY.md"), security);
    readText(joinPath(root, "CHANGELOG.md"), changelog);

    std::vector<std::string> unfixable;
    bool readmeChanged = false;
    {
        const std::string badge = readmeBadgeVersion(readme);
        const size_t p = readme.find("Download-v");
        if (p == std::string::npos || badge.empty()) unfixable.push_back("README badge has no version");
        else if (badge != version) {
            readme.replace(p + 10, badge.size(), version);
            readmeChanged = true;
        }
        if (replaceVersionAfter(readme, "headless checks (", version)) readmeChanged = true;
        if (replaceVersionAfter(readme, "prints **", version)) readmeChanged = true;
        const std::string before = replaceVersionBefore(readme, " adds no new memory offsets", version);
        if (!before.empty() && before != version) readmeChanged = true;
    }
    bool securityChanged = false;
    if (!security.empty()) {
        const std::string sec = securityVersion(security);
        const size_t p = security.find("latest release, `v");
        if (p == std::string::npos || sec.empty()) unfixable.push_back("SECURITY.md has no supported version");
        else if (sec != version) {
            security.replace(p + 18, sec.size(), version);
            securityChanged = true;
        }
    }
    if (!changelog.empty()) {
        const std::string top = changelogTopVersion(changelog);
        if (top.empty()) unfixable.push_back("CHANGELOG has no ## entry");
        else if (top != version) unfixable.push_back("CHANGELOG top entry says " + top + " (add a changelog entry for " + version + " first)");
    }
    const bool wouldChange = readmeChanged || securityChanged;
    if (dryRun) {
        if (!unfixable.empty()) return result(false, wouldChange, "dry run: manual edit needed: " + joinList(unfixable, "; "));
        return result(true, wouldChange, wouldChange ? ("dry run: would sync README and SECURITY to " + version) : ("dry run: version docs already match " + version));
    }
    if (readmeChanged && !writeTextAtomic(joinPath(root, "README.md"), readme)) return result(false, false, "could not write README.md");
    if (securityChanged && !writeTextAtomic(joinPath(root, "SECURITY.md"), security)) return result(false, readmeChanged, "could not write SECURITY.md");
    if (!unfixable.empty()) {
        return result(false, wouldChange, (wouldChange ? "updated version docs; " : "") + std::string("manual edit needed: ") + joinList(unfixable, "; "));
    }
    return result(true, wouldChange, wouldChange ? ("README and SECURITY now say " + version) : ("version docs already match " + version));
}

inline std::string repoAgentSection()
{
    return "## Repo agent\n"
           "\n"
           "nightfall has a small self-learning agent that checks the repo on its own.\n"
           "It has no LLM and never talks to a chat service. Each cycle runs four steps:\n"
           "\n"
           "1. OBSERVE: reads the version, the last test result, offsets.json, the settings, the README, the CHANGELOG count, the README layout, the agent docs, the docs notes, the English check, the workflow pins, the .gitignore patterns and the agent memory.\n"
           "2. DECIDE: ranks safe fixes with rules and the learned success rate of each action.\n"
           "3. ACT: applies the best action that is not blocked (dry-run only reports). When the top action is blocked, the next ranked action runs.\n"
           "4. LEARN: saves every outcome in `agent-memory.json`. Rates blend a context-aware Laplace prior with a recency-weighted window by confidence, and a failure streak lowers the score. An action that fails twice in the same place waits out a 6 hour cooldown, and the wait doubles after each failed retry.\n"
           "\n"
           "Commands:\n"
           "\n"
           "```bat\n"
           "build\\nightfall.exe --agent-run              :: run one cycle\n"
           "build\\nightfall.exe --agent-dry-run          :: observe and decide, change nothing\n"
           "build\\nightfall.exe --agent-status           :: memory summary, confidence and hit rate\n"
           "build\\nightfall.exe --agent-run --agent-json :: machine-readable report\n"
           "build\\nightfall.exe --agent-reset            :: archive memory and start fresh\n"
           "```\n"
           "\n"
           "Memory file: `agent-memory.json` at the repo root.\n"
           "\n"
           "One-line report example:\n"
           "\n"
           "```text\n"
           "agent: Fix README claims \u00b7 hit rate 67% (4/6) \u00b7 1 blocked\n"
           "```\n";
}

inline ActionResult actFixChangelogCount(const std::string& root, const std::string& version, bool dryRun)
{
    std::string changelog;
    if (!readText(joinPath(root, "CHANGELOG.md"), changelog)) return result(false, false, "CHANGELOG.md is missing");
    const TestsInfo tests = readSavedTests(root);
    if (!tests.known || tests.total <= 0)
        return result(false, false, "no saved test result; run tests.bat to refresh build/last-test-result.json");
    const std::string top = changelogTopVersion(changelog);
    const std::string section = changelogTopSection(changelog);
    size_t start = 0, end = 0;
    if (!changelogChecksRange(section, start, end))
        return result(false, false, "top CHANGELOG entry has no test count; add \"" + std::to_string(tests.total) + " checks\" by hand");
    const int old = changelogChecksCount(section);
    const size_t sectionPos = changelog.find(section);
    bool changed = false;
    if (old != tests.total && sectionPos != std::string::npos) {
        changelog.replace(sectionPos + start, end - start, std::to_string(tests.total));
        changed = true;
    }
    std::vector<std::string> unfixable;
    if (!version.empty() && top != version)
        unfixable.push_back("CHANGELOG top entry says " + top + " (add a changelog entry for " + version + " first)");
    if (dryRun) {
        if (!unfixable.empty()) return result(false, changed, "dry run: manual edit needed: " + joinList(unfixable, "; "));
        return result(true, changed, changed ? ("dry run: would update the CHANGELOG test count to " + std::to_string(tests.total))
                                             : "dry run: CHANGELOG test count already matches");
    }
    if (changed && !writeTextAtomic(joinPath(root, "CHANGELOG.md"), changelog)) return result(false, false, "could not write CHANGELOG.md");
    if (!unfixable.empty()) {
        return result(false, changed, (changed ? "updated CHANGELOG test count; " : "") + std::string("manual edit needed: ") + joinList(unfixable, "; "));
    }
    return result(true, changed, changed ? ("CHANGELOG test count is now " + std::to_string(tests.total))
                                         : ("CHANGELOG test count already matches " + std::to_string(tests.total)));
}

inline ActionResult actFixGitignore(const std::string& root, bool dryRun)
{
    const std::string path = joinPath(root, ".gitignore");
    std::string text;
    readText(path, text);
    const std::set<std::string> have = gitignorePatternSet(text);
    std::vector<std::string> missing;
    for (const char* p : gitignoreRequiredPatterns()) {
        if (!have.count(p)) missing.push_back(p);
    }
    if (missing.empty()) return result(true, false, ".gitignore already ignores build output");
    if (dryRun) return result(true, true, "dry run: would add " + joinList(missing, ", ") + " to .gitignore");
    std::string out = text;
    if (!out.empty() && out.back() != '\n') out += "\n";
    for (const std::string& p : missing) out += p + "\n";
    if (!writeTextAtomic(path, out)) return result(false, false, "could not write .gitignore");
    return result(true, true, "added " + joinList(missing, ", ") + " to .gitignore");
}

inline ActionResult actFixReadmeLayout(const std::string& root, bool dryRun)
{
    std::string readme;
    if (!readText(joinPath(root, "README.md"), readme)) return result(false, false, "README.md is missing");
    bool hasBlock = false;
    size_t blockStart = 0, blockEnd = 0;
    const std::vector<LayoutLine> lines = readmeLayoutLines(readme, &hasBlock, &blockStart, &blockEnd);
    if (!hasBlock) return result(false, false, "README has no Layout block");
    std::set<std::string> listed;
    std::vector<LayoutLine> stale;
    for (const auto& line : lines) {
        listed.insert(line.path);
        if (!layoutRuntimeFile(line.path) && !layoutPathExists(root, line.path)) stale.push_back(line);
    }
    std::vector<std::string> missing;
    for (const auto& req : layoutRequiredEntries()) {
        const std::string p = req.path;
        if ((layoutRuntimeFile(p) || layoutPathExists(root, p)) && !listed.count(p)) missing.push_back(p);
    }
    const bool changed = !stale.empty() || !missing.empty();
    if (!changed) return result(true, false, "README Layout already matches the repo");
    if (dryRun) {
        std::string detail = "dry run:";
        if (!stale.empty()) {
            std::vector<std::string> names;
            for (const auto& s : stale) names.push_back(s.path);
            detail += " would drop " + joinList(names, ", ");
        }
        if (!missing.empty()) {
            if (!stale.empty()) detail += ";";
            detail += " would add " + joinList(missing, ", ");
        }
        return result(true, true, detail);
    }
    std::string out = readme;
    for (size_t i = stale.size(); i > 0; --i) {
        const LayoutLine& s = stale[i - 1];
        size_t start = s.start;
        size_t end = s.end;
        if (end < out.size() && out[end] == '\n') ++end;
        out.erase(start, end - start);
    }
    if (!missing.empty()) {
        bool still = false;
        size_t bStart = 0, bEnd = 0;
        readmeLayoutLines(out, &still, &bStart, &bEnd);
        if (still) {
            std::string add;
            for (const auto& req : layoutRequiredEntries()) {
                if (std::find(missing.begin(), missing.end(), std::string(req.path)) == missing.end()) continue;
                const std::string path = req.path;
                const std::string pad = path.size() < 21 ? std::string(21 - path.size(), ' ') : std::string(" ");
                add += path + pad + req.description + "\n";
            }
            out.insert(bEnd, add);
        }
    }
    if (!writeTextAtomic(joinPath(root, "README.md"), out)) return result(false, false, "could not write README.md");
    std::vector<std::string> parts;
    if (!stale.empty()) {
        std::vector<std::string> names;
        for (const auto& s : stale) names.push_back(s.path);
        parts.push_back("dropped " + joinList(names, ", "));
    }
    if (!missing.empty()) parts.push_back("added " + joinList(missing, ", "));
    return result(true, true, "README Layout updated: " + joinList(parts, "; "));
}

inline ActionResult actFixAgentDocs(const std::string& root, bool dryRun)
{
    std::string readme;
    if (!readText(joinPath(root, "README.md"), readme)) return result(false, false, "README.md is missing");
    if (checkAgentDocs(readme).ok) return result(true, false, "Repo agent docs already list the CLI and report format");
    const size_t h = readme.find("## Repo agent");
    if (h == std::string::npos) return result(false, false, "README has no Repo agent section (run fix_readme_truth first)");
    const size_t next = readme.find("\n## ", h + 3);
    const std::string section = repoAgentSection();
    std::string out;
    if (next == std::string::npos) out = readme.substr(0, h) + section;
    else out = readme.substr(0, h) + section + "\n" + readme.substr(next + 1);
    const bool changed = out != readme;
    if (dryRun) return result(true, changed, changed ? "dry run: would rewrite the README Repo agent section" : "dry run: Repo agent docs already match");
    if (changed && !writeTextAtomic(joinPath(root, "README.md"), out)) return result(false, false, "could not write README.md");
    return result(true, changed, changed ? "README Repo agent section refreshed" : "Repo agent docs already match");
}

inline std::string rewriteTestLine(const std::string& text, const std::string& anchor,
    const std::string& prefix, const std::string& middle, const std::string& tail,
    int count, const std::string& version, bool* changed)
{
    std::string out = text;
    const size_t anchorPos = out.find(anchor);
    if (anchorPos == std::string::npos) return out;
    const size_t lineStart = out.rfind('\n', anchorPos);
    const size_t start = lineStart == std::string::npos ? 0 : lineStart + 1;
    const size_t lineEnd = out.find('\n', start);
    const size_t end = lineEnd == std::string::npos ? out.size() : lineEnd;
    const std::string line = out.substr(start, end - start);
    std::string indent;
    for (char c : line) {
        if (c == ' ' || c == '\t') indent.push_back(c);
        else break;
    }
    std::string replacement;
    if (count > 0 && !version.empty())
        replacement = indent + prefix + std::to_string(count) + middle + version + tail;
    else
        replacement = line;
    if (replacement != line) {
        out.replace(start, end - start, replacement);
        if (changed) *changed = true;
    }
    return out;
}

inline ActionResult actFixReadmeTruth(const std::string& root, const std::string& version, bool dryRun)
{
    std::string readme;
    if (!readText(joinPath(root, "README.md"), readme)) return result(false, false, "README.md is missing");
    TestsInfo tests = readSavedTests(root);
    if (tests.known && tests.failed > 0)
        return result(false, false, "tests report " + std::to_string(tests.failed) + " failures; fix the tests before updating README");
    const ReadmeClaims claims = parseReadmeClaims(readme);
    if (!tests.known && claims.hasQuick && claims.hasTested && claims.quickCount != claims.testedCount)
        return result(false, false, "no saved test result; run tests.bat to refresh build/last-test-result.json");

    bool changed = false;
    std::string out = readme;
    if (tests.known && tests.total > 0) {
        out = rewriteTestLine(out, "headless checks (", "tests.bat        :: headless checks (", " checks, 0 failures at ", ")", tests.total, version, &changed);
        out = rewriteTestLine(out, "prints **", "- Tested headless: `tests.bat` prints **", " checks, 0 failures** at ", ".", tests.total, version, &changed);
    } else if (!version.empty()) {
        if (replaceVersionAfter(out, "headless checks (", version)) changed = true;
        if (replaceVersionAfter(out, "prints **", version)) changed = true;
    }
    if (!readmeHasAgentSection(out)) {
        const std::string section = repoAgentSection();
        const size_t marker = out.find("## Tested and not tested");
        if (marker != std::string::npos) {
            out.insert(marker, section + "\n");
        } else {
            if (!out.empty() && out.back() != '\n') out += "\n";
            out += "\n" + section;
        }
        changed = true;
    }
    if (dryRun) {
        return result(true, changed, changed ? "dry run: would update README test counts and Repo agent section" : "dry run: README claims already match");
    }
    if (changed && !writeTextAtomic(joinPath(root, "README.md"), out)) return result(false, false, "could not write README.md");
    return result(true, changed, changed ? "README test lines and Repo agent section updated" : "README claims already match");
}

inline ActionResult actFixOffsetsFile(const std::string& root, bool dryRun)
{
    const std::string path = joinPath(root, "offsets.json");
    nlohmann::json j;
    std::string error;
    if (!readJsonFile(path, j, error)) return result(false, false, "offsets.json: " + error);
    if (!j.is_object()) return result(false, false, "offsets.json root is not an object");
    bool changed = false;
    std::vector<std::string> unfixable;
    if (!j.contains("meta") || !j["meta"].is_object()) {
        j["meta"] = nlohmann::json::object();
        changed = true;
    }
    if (jsonStringOr(j["meta"], "game").empty()) {
        j["meta"]["game"] = "Fortnite";
        changed = true;
    }
    if (jsonStringOr(j["meta"], "module").empty()) {
        j["meta"]["module"] = defaultModuleName();
        changed = true;
    }
    if (jsonStringOr(j["meta"], "build").empty()) {
        unfixable.push_back("meta.build is empty (run --update-offsets)");
    }
    const std::string text = j.dump(2) + "\n";
    if (dryRun) {
        std::string loadError;
        if (!validateOffsetsJson(j, loadError)) return result(false, changed, "dry run: offsets.json still fails validation: " + loadError);
        if (!unfixable.empty()) return result(false, changed, "dry run: manual edit needed: " + joinList(unfixable, "; "));
        return result(true, changed, changed ? "dry run: would repair offsets.json metadata" : "dry run: offsets.json metadata already valid");
    }
    if (changed && !writeTextAtomic(path, text)) return result(false, false, "could not write offsets.json");
    nf::Offsets loaded;
    std::string loadError;
    const bool loads = loaded.load(path, loadError);
    if (!loads) {
        return result(false, changed, (changed ? "updated offsets.json metadata; " : "") + std::string("offsets.json needs manual repair: ") + loadError);
    }
    if (!unfixable.empty()) {
        return result(false, changed, (changed ? "updated offsets.json metadata; " : "") + std::string("manual edit needed: ") + joinList(unfixable, "; "));
    }
    return result(true, changed, changed ? "offsets.json metadata repaired" : "offsets.json metadata already valid");
}

inline ActionResult actFixSettingsDefaults(const std::string& root, bool dryRun)
{
    const std::string path = joinPath(root, "offsets.json");
    nlohmann::json j;
    std::string error;
    if (!readJsonFile(path, j, error)) return result(false, false, "offsets.json: " + error);
    if (!j.is_object()) return result(false, false, "offsets.json root is not an object");
    bool changed = false;
    if (!j.contains("settings") || !j["settings"].is_object()) {
        j["settings"] = nlohmann::json::object();
        changed = true;
    }
    nlohmann::json& s = j["settings"];
    for (const auto& r : settingsRanges()) {
        if (!s.contains(r.key)) continue;
        const auto& v = s[r.key];
        if (!v.is_number()) {
            s.erase(r.key);
            changed = true;
            continue;
        }
        const double num = v.get<double>();
        const double lo = static_cast<double>(r.min);
        const double hi = static_cast<double>(r.max);
        if (num < lo || num > hi) {
            const double clamped = std::max(lo, std::min(hi, num));
            if (r.integer) s[r.key] = static_cast<int>(std::lround(clamped));
            else s[r.key] = clamped;
            changed = true;
        }
    }
    for (const char* key : settingsBoolKeys()) {
        if (s.contains(key) && !s[key].is_boolean()) {
            s.erase(key);
            changed = true;
        }
    }
    if (dryRun) {
        return result(true, changed, changed ? "dry run: would clamp settings values in offsets.json" : "dry run: settings already in range");
    }
    if (changed && !writeTextAtomic(path, j.dump(2) + "\n")) return result(false, false, "could not write offsets.json");
    return result(true, changed, changed ? "offsets.json settings clamped to safe ranges" : "settings already in range");
}

inline ActionResult actFixEnglishText(const std::string& root, bool dryRun)
{
    const std::map<std::string, std::string> dict = wordMap(true);
    const std::vector<std::string> files = englishScanFiles(root);
    std::vector<std::string> docFiles;
    for (const std::string& rel : files) {
        if (rel.size() > 3 && rel.substr(rel.size() - 3) == ".md") docFiles.push_back(rel);
    }
    int replaced = 0;
    std::vector<std::string> changedFiles;
    std::map<std::string, std::string> newText;
    for (const std::string& rel : docFiles) {
        std::string text;
        if (!readText(joinPath(root, rel), text)) continue;
        if (scanEnglishText(root, rel, text).empty()) continue;
        int count = 0;
        const std::string updated = replaceSpanishWords(text, dict, &count);
        if (count > 0 && updated != text) {
            replaced += count;
            changedFiles.push_back(rel);
            newText[rel] = updated;
        }
    }
    if (dryRun) {
        std::vector<EnglishFinding> remaining;
        for (const std::string& rel : files) {
            std::string text;
            if (!readText(joinPath(root, rel), text)) continue;
            const std::string updated = newText.count(rel) ? newText[rel] : text;
            for (const auto& f : scanEnglishText(root, rel, updated)) {
                if (remaining.size() < 5) remaining.push_back(f);
            }
        }
        if (!remaining.empty()) {
            std::vector<std::string> items;
            for (const auto& f : remaining) items.push_back(f.file + ":" + std::to_string(f.line) + " '" + f.word + "'");
            return result(false, !changedFiles.empty(), "dry run: would replace " + std::to_string(replaced) + " words; manual edit needed: " + joinList(items, ", "));
        }
        return result(true, !changedFiles.empty(), replaced > 0 ? ("dry run: would replace " + std::to_string(replaced) + " words in " + joinList(changedFiles, ", ")) : "dry run: no Spanish text found");
    }
    for (const auto& kv : newText) {
        if (!writeTextAtomic(joinPath(root, kv.first), kv.second)) return result(false, false, "could not write " + kv.first);
    }
    std::vector<EnglishFinding> remaining = scanEnglish(root);
    if (remaining.empty()) {
        return result(true, !changedFiles.empty(), replaced > 0
            ? ("replaced " + std::to_string(replaced) + " words in " + joinList(changedFiles, ", "))
            : "no Spanish text found");
    }
    std::vector<std::string> items;
    for (size_t i = 0; i < remaining.size() && i < 4; ++i) {
        items.push_back(remaining[i].file + ":" + std::to_string(remaining[i].line) + " '" + remaining[i].word + "'");
    }
    return result(false, !changedFiles.empty(),
        (replaced > 0 ? "replaced " + std::to_string(replaced) + " words; " : "") + std::string("manual edit needed: ") + joinList(items, ", "));
}

// 1.94: docs freshness fix. Appends a short, honest version note to the docs
// that lack the current version marker. Append only and idempotent.
inline std::string docsNoteDate(const std::string& timestamp)
{
    if (timestamp.size() >= 10 && timestamp[4] == '-' && timestamp[7] == '-') return timestamp.substr(0, 10);
    const std::string now = nowIso();
    return now.size() >= 10 ? now.substr(0, 10) : now;
}

inline int docsSectionCount(const std::string& text)
{
    int count = 0;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t lineEnd = text.find('\n', pos);
        const std::string line = text.substr(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos);
        if (line.rfind("## ", 0) == 0) ++count;
        if (lineEnd == std::string::npos) break;
        pos = lineEnd + 1;
    }
    return count;
}

inline ActionResult actFixDocsFreshness(const std::string& root, const std::string& version, bool dryRun, const std::string& timestamp)
{
    if (version.empty()) return result(false, false, "source version is missing");
    const std::string date = docsNoteDate(timestamp);
    const std::string offsetsPath = joinPath(root, "docs/OFFSETS-CURRENT.md");
    const std::string researchPath = joinPath(root, "docs/RESEARCH-NOTES.md");
    std::string offsetsText, researchText;
    const bool hasOffsets = readText(offsetsPath, offsetsText);
    const bool hasResearch = readText(researchPath, researchText);
    const bool offsetsMissing = !hasOffsets || offsetsText.find(version + " notes") == std::string::npos;
    const bool researchMissing = !hasResearch || researchText.find(version + " research") == std::string::npos;
    if (!offsetsMissing && !researchMissing) return result(true, false, "docs already mention " + version);
    if (dryRun) {
        std::string what;
        if (offsetsMissing) what = "docs/OFFSETS-CURRENT.md";
        if (researchMissing) what += (what.empty() ? "" : " and ") + std::string("docs/RESEARCH-NOTES.md");
        return result(true, true, "dry run: would add the " + version + " notes to " + what);
    }
    std::vector<std::string> changed;
    if (offsetsMissing) {
        std::string text = hasOffsets ? offsetsText : std::string("# Fortnite current offsets research\n");
        if (!text.empty() && text.back() != '\n') text += "\n";
        const int next = docsSectionCount(text) + 1;
        text += "\n## " + std::to_string(next) + ". " + version + " notes (" + date + ")\n\n"
            "Version " + version + " notes were added by the repo agent because the docs check\n"
            "was missing them. No new memory offsets were added in " + version + ".\n";
        if (!writeTextAtomic(offsetsPath, text)) return result(false, false, "could not write docs/OFFSETS-CURRENT.md");
        changed.push_back("docs/OFFSETS-CURRENT.md");
    }
    if (researchMissing) {
        std::string text = hasResearch ? researchText : std::string("# nightfall research notes\n");
        if (!text.empty() && text.back() != '\n') text += "\n";
        text += "\n## " + version + " research: docs sync\n\n"
            "Version " + version + " research notes were added by the repo agent because the\n"
            "docs check was missing them. Live Fortnite checks are not possible in this environment.\n";
        if (!writeTextAtomic(researchPath, text)) return result(false, false, "could not write docs/RESEARCH-NOTES.md");
        changed.push_back("docs/RESEARCH-NOTES.md");
    }
    return result(true, true, "docs version notes added for " + version + " in " + joinList(changed, " and "));
}

inline ActionResult actFixFailingTests(const std::string& root)
{
    const TestsInfo tests = readSavedTests(root);
    if (!tests.known) return result(false, false, "no saved test result; run tests.bat");
    if (tests.failed > 0)
        return result(false, false, "tests report " + std::to_string(tests.failed) + " failures; run tests.bat and fix the source");
    const std::string version = sourceVersion(root);
    if (!version.empty() && !tests.version.empty() && tests.version != version)
        return result(false, false, "saved test result is from " + tests.version + ", source is " + version + "; run tests.bat to refresh");
    return result(true, false, "tests pass (" + std::to_string(tests.total) + " checks, 0 failures)");
}

inline Memory normalizeMemory(Memory mem, bool* changed)
{
    if (mem.version != 1) { mem.version = 1; if (changed) *changed = true; }
    for (auto it = mem.stats.begin(); it != mem.stats.end();) {
        KindStats& ks = it->second;
        if (ks.wins < 0) { ks.wins = 0; if (changed) *changed = true; }
        if (ks.losses < 0) { ks.losses = 0; if (changed) *changed = true; }
        if (ks.tries < ks.wins + ks.losses) { ks.tries = ks.wins + ks.losses; if (changed) *changed = true; }
        if (ks.streak < 0) { ks.streak = 0; if (changed) *changed = true; }
        if (ks.streak > ks.losses) { ks.streak = ks.losses; if (changed) *changed = true; }
        ++it;
    }
    for (auto it = mem.contexts.begin(); it != mem.contexts.end();) {
        ContextStats& cs = it->second;
        if (cs.wins < 0) { cs.wins = 0; if (changed) *changed = true; }
        if (cs.losses < 0) { cs.losses = 0; if (changed) *changed = true; }
        if (cs.tries < cs.wins + cs.losses) { cs.tries = cs.wins + cs.losses; if (changed) *changed = true; }
        if (cs.streak < 0) { cs.streak = 0; if (changed) *changed = true; }
        if (cs.streak > cs.losses) { cs.streak = cs.losses; if (changed) *changed = true; }
        ++it;
    }
    if (mem.history.size() > static_cast<size_t>(kHistoryCap)) {
        mem.history.erase(mem.history.begin(), mem.history.end() - kHistoryCap);
        if (changed) *changed = true;
    }
    std::vector<BlockedEntry> kept;
    for (const auto& b : mem.blocked) {
        if (b.kind.empty() || b.failures < 2) { if (changed) *changed = true; continue; }
        bool duplicate = false;
        for (auto& k : kept) {
            if (k.kind == b.kind && k.context == b.context) {
                if (b.failures > k.failures) k = b;
                duplicate = true;
                if (changed) *changed = true;
                break;
            }
        }
        if (!duplicate) kept.push_back(b);
    }
    mem.blocked = kept;
    return mem;
}

inline ActionResult actFixAgentMemory(const std::string& root, const Options& options)
{
    const std::string path = memoryPathFor(root, options);
    bool ok = false;
    std::string why;
    Memory mem = loadMemory(path, &ok, &why);
    if (ok) return result(true, false, "agent memory is already valid");
    bool changed = false;
    mem = normalizeMemory(mem, &changed);
    changed = true;
    if (options.dryRun) {
        return result(true, true, "dry run: would repair agent-memory.json (" + why + ")");
    }
    if (!saveMemory(path, mem)) return result(false, false, "could not write " + path);
    return result(true, true, "agent memory repaired (" + why + ")");
}

inline ActionResult actMemoryHealth(const std::string& root, const Options& options)
{
    const std::string path = memoryPathFor(root, options);
    bool ok = false;
    std::string why;
    Memory mem = loadMemory(path, &ok, &why);
    if (!ok) return result(false, false, "agent memory is not valid: " + why);
    bool changed = false;
    mem = normalizeMemory(mem, &changed);
    const MemorySummary summary = summarize(mem);
    if (options.dryRun) {
        return result(true, changed, changed ? "dry run: would compact agent memory" : "dry run: agent memory is healthy");
    }
    if (changed && !saveMemory(path, mem)) return result(false, false, "could not write " + path);
    return result(true, changed, std::string(changed ? "agent memory compacted: " : "agent memory healthy: ")
        + std::to_string(mem.history.size()) + " history entries, " + formatHitRate(summary));
}

inline ActionResult act(const Candidate& candidate, const ActOptions& options = {}, const Options& ctx = {})
{
    const std::string root = findRoot(ctx.root);
    if (root.empty()) return result(false, false, "no repo root found");
    if (candidate.kind == "bump_version_consistency") return actBumpVersion(root, sourceVersion(root), options.dryRun);
    if (candidate.kind == "fix_readme_truth") return actFixReadmeTruth(root, sourceVersion(root), options.dryRun);
    if (candidate.kind == "fix_changelog_count") return actFixChangelogCount(root, sourceVersion(root), options.dryRun);
    if (candidate.kind == "fix_gitignore") return actFixGitignore(root, options.dryRun);
    if (candidate.kind == "fix_readme_layout") return actFixReadmeLayout(root, options.dryRun);
    if (candidate.kind == "fix_agent_docs") return actFixAgentDocs(root, options.dryRun);
    if (candidate.kind == "fix_docs_freshness") return actFixDocsFreshness(root, sourceVersion(root), options.dryRun, ctx.timestamp);
    if (candidate.kind == "fix_offsets_file") return actFixOffsetsFile(root, options.dryRun);
    if (candidate.kind == "fix_settings_defaults") return actFixSettingsDefaults(root, options.dryRun);
    if (candidate.kind == "fix_english_text") return actFixEnglishText(root, options.dryRun);
    if (candidate.kind == "fix_failing_tests") return actFixFailingTests(root);
    if (candidate.kind == "fix_agent_memory") {
        Options o = ctx;
        o.root = root;
        o.dryRun = options.dryRun;
        return actFixAgentMemory(root, o);
    }
    if (candidate.kind == "memory_health") {
        Options o = ctx;
        o.root = root;
        o.dryRun = options.dryRun;
        return actMemoryHealth(root, o);
    }
    return result(false, false, "unknown action kind: " + candidate.kind);
}

// Convenience overload matching the spec shape: act(candidate, options).
inline ActionResult act(const Candidate& candidate, const Options& options)
{
    ActOptions actOptions;
    actOptions.dryRun = options.dryRun;
    return act(candidate, actOptions, options);
}

// ---- learn ------------------------------------------------------------------

inline ObservationSnapshot snapshotFor(const Observation& obs, const std::string& chosenKind)
{
    ObservationSnapshot s;
    s.valid = true;
    s.ts = obs.timestamp;
    s.version = obs.version;
    s.checksOk = obs.checksOk;
    s.checksTotal = static_cast<int>(obs.checks.size());
    s.testsTotal = obs.tests.total;
    s.testsFailed = obs.tests.failed;
    s.errors = static_cast<int>(obs.errors.size());
    s.chosen = chosenKind;
    return s;
}

inline Memory learn(const Candidate& candidate, const ActionResult& outcome, const Options& options = {}, const Observation* observation = nullptr)
{
    const std::string root = findRoot(options.root);
    const std::string path = memoryPathFor(root, options);
    Memory mem = loadMemory(path, nullptr);
    const std::string ts = options.timestamp.empty() ? nowIso() : options.timestamp;

    HistoryEntry entry;
    entry.ts = ts;
    entry.kind = candidate.kind;
    entry.context = candidate.context;
    entry.score = candidate.score;
    entry.ok = outcome.ok;
    entry.detail = outcome.detail;
    entry.explored = candidate.explored;
    mem.history.push_back(entry);
    if (mem.history.size() > static_cast<size_t>(kHistoryCap))
        mem.history.erase(mem.history.begin(), mem.history.end() - kHistoryCap);

    KindStats& ks = mem.stats[candidate.kind];
    ks.tries += 1;
    if (outcome.ok) { ks.wins += 1; ks.streak = 0; }
    else { ks.losses += 1; ks.streak += 1; }
    ks.last = ts;

    ContextStats& cs = mem.contexts[contextKey(candidate.kind, candidate.context)];
    cs.tries += 1;
    if (outcome.ok) { cs.wins += 1; cs.streak = 0; }
    else { cs.losses += 1; cs.streak += 1; }
    cs.last = ts;

    if (outcome.ok) {
        for (auto it = mem.blocked.begin(); it != mem.blocked.end();) {
            if (it->kind == candidate.kind && it->context == candidate.context) it = mem.blocked.erase(it);
            else ++it;
        }
    } else {
        bool found = false;
        for (auto& b : mem.blocked) {
            if (b.kind == candidate.kind && b.context == candidate.context) {
                b.failures += 1;
                b.since = ts; // a failed cooldown retry starts a new cooldown window
                found = true;
                break;
            }
        }
        if (!found) {
            int streak = 0;
            for (size_t i = mem.history.size(); i > 0; --i) {
                const HistoryEntry& h = mem.history[i - 1];
                if (h.kind != candidate.kind || h.context != candidate.context) continue;
                if (h.ok) break;
                ++streak;
            }
            if (streak >= 2) {
                BlockedEntry b;
                b.kind = candidate.kind;
                b.context = candidate.context;
                b.failures = streak;
                const size_t idx = mem.history.size() - static_cast<size_t>(streak);
                b.since = idx < mem.history.size() ? mem.history[idx].ts : ts;
                mem.blocked.push_back(b);
            }
        }
    }
    if (observation) mem.lastObservation = snapshotFor(*observation, candidate.kind);
    saveMemory(path, mem);
    return mem;
}

// 1.92: saves the observation snapshot when the cycle has nothing to run, so
// an idle cycle still leaves its observed state in memory.
inline Memory rememberObservation(const Options& options, const Observation& obs, const std::string& chosenKind)
{
    const std::string root = findRoot(options.root);
    const std::string path = memoryPathFor(root, options);
    Memory mem = loadMemory(path, nullptr);
    mem.lastObservation = snapshotFor(obs, chosenKind);
    saveMemory(path, mem);
    return mem;
}

// ---- run cycle and status ---------------------------------------------------

inline std::string reportLineFor(const std::string& title, const MemorySummary& summary)
{
    return "agent: " + (title.empty() ? std::string("nothing to do") : title) + " \u00b7 "
        + formatHitRate(summary) + " \u00b7 " + std::to_string(summary.blocked) + " blocked";
}

inline CycleReport run_cycle(const Options& options = {})
{
    CycleReport report;
    report.dryRun = options.dryRun;
    const std::string root = findRoot(options.root);
    Options opts = options;
    opts.root = root;
    report.observation = observe(opts);
    const std::string now = report.observation.timestamp;
    const std::string path = memoryPathFor(root, opts);
    const Memory mem = loadMemory(path, nullptr);
    report.candidates = decide(report.observation, &mem);

    const Candidate* chosen = nullptr;
    size_t chosenIndex = 0;
    bool retry = false;
    if (!root.empty()) {
        for (size_t i = 0; i < report.candidates.size(); ++i) {
            const Candidate& c = report.candidates[i];
            if (isBlockedActive(mem, c.kind, c.context, now)) {
                report.blockedSkipped += 1;
                continue;
            }
            chosen = &c;
            chosenIndex = i;
            retry = isBlockedCooled(mem, c.kind, c.context, now);
            break;
        }
    }
    if (chosen) {
        report.chosen = *chosen;
        report.hasChosen = true;
        report.explored = chosenIndex > 0;
        report.retried = retry;
        report.chosen.explored = report.explored || retry;
    }
    if (options.dryRun) {
        report.result = result(false, false, "dry run: no action applied");
        report.memory = summarize(mem);
        report.memory.line = agentLine(mem);
        report.report_line = reportLineFor(report.hasChosen ? report.chosen.title : "nothing to do", report.memory);
        return report;
    }
    if (!report.hasChosen) {
        report.result = result(true, false, root.empty() ? "no repo root found" : "nothing to do");
        const Memory kept = root.empty() ? mem : rememberObservation(opts, report.observation, "nothing to do");
        report.memory = summarize(kept);
        report.memory.line = agentLine(kept);
        report.report_line = reportLineFor("nothing to do", report.memory);
        return report;
    }
    report.result = act(report.chosen, opts);
    const Memory after = learn(report.chosen, report.result, opts, &report.observation);
    report.memory = summarize(after);
    report.memory.line = agentLine(after);
    report.report_line = reportLineFor(report.chosen.title, report.memory);
    return report;
}

inline MemorySummary status(const Options& options = {})
{
    const std::string root = findRoot(options.root);
    const std::string path = memoryPathFor(root, options);
    const Memory mem = loadMemory(path, nullptr);
    MemorySummary s = summarize(mem);
    s.line = agentLine(mem);
    return s;
}

inline std::string panelLine(const std::string& rootHint = "")
{
    const std::string root = findRoot(rootHint);
    if (root.empty()) return "agent: not in repo \u00b7 hit rate 0% (0/0) \u00b7 0 blocked";
    const Memory mem = loadMemory(memoryPathFor(root, Options{}), nullptr);
    return agentLine(mem);
}

inline std::string resetMemory(const Options& options = {})
{
    const std::string root = findRoot(options.root);
    const std::string path = memoryPathFor(root, options);
    const std::string ts = options.timestamp.empty() ? nowIso() : options.timestamp;
    std::string compact;
    for (char c : ts) {
        if (std::isalnum(static_cast<unsigned char>(c))) compact.push_back(c);
    }
    std::string archive;
    std::string existing;
    if (fileExists(path) && readText(path, existing)) {
        const std::filesystem::path p(path);
        archive = (p.parent_path() / (p.stem().string() + ".archive-" + compact + ".json")).string();
        if (!writeTextAtomic(archive, existing)) archive.clear();
    }
    saveMemory(path, Memory{});
    return archive;
}

// ---- JSON output ------------------------------------------------------------

inline nlohmann::json observationJson(const Observation& obs)
{
    nlohmann::json j;
    j["version"] = obs.version;
    j["tests"] = nlohmann::json{
        { "total", obs.tests.total }, { "passed", obs.tests.passed },
        { "failed", obs.tests.failed }, { "skipped", obs.tests.skipped },
        { "command", obs.tests.command }, { "known", obs.tests.known }
    };
    nlohmann::json checks = nlohmann::json::array();
    for (const auto& c : obs.checks) checks.push_back(nlohmann::json{ { "name", c.name }, { "ok", c.ok }, { "detail", c.detail } });
    j["checks"] = checks;
    j["ci"] = obs.ci;
    j["errors"] = obs.errors;
    j["deps"] = nlohmann::json{
        { "missing", obs.deps.missing }, { "outdated", obs.deps.outdated },
        { "pinned", obs.deps.pinned }, { "detail", obs.deps.detail }
    };
    j["timestamp"] = obs.timestamp;
    j["root"] = obs.root;
    j["checks_ok"] = obs.checksOk;
    j["observe_ms"] = obs.observeMs;
    return j;
}

inline nlohmann::json candidateJson(const Candidate& c)
{
    return nlohmann::json{
        { "id", c.id }, { "kind", c.kind }, { "context", c.context },
        { "title", c.title }, { "reason", c.reason }, { "base", c.base },
        { "score", c.score }, { "expected", c.expected }
    };
}

inline nlohmann::json memorySummaryJson(const MemorySummary& s)
{
    nlohmann::json perKind = nlohmann::json::object();
    for (const auto& kv : s.per_kind) {
        const double rate = laplaceRate(kv.second.wins, kv.second.losses);
        perKind[kv.first] = nlohmann::json{
            { "wins", kv.second.wins }, { "losses", kv.second.losses },
            { "tries", kv.second.tries }, { "last", kv.second.last },
            { "rate", rate }, { "streak", kv.second.streak },
            { "confidence", confidenceFor(kv.second) },
            { "recent_rate", s.recent.count(kv.first) ? s.recent.at(kv.first) : 0.5 }
        };
    }
    nlohmann::json contexts = nlohmann::json::object();
    for (const auto& kv : s.contexts) {
        contexts[kv.first] = nlohmann::json{
            { "wins", kv.second.wins }, { "losses", kv.second.losses },
            { "tries", kv.second.tries }, { "streak", kv.second.streak },
            { "last", kv.second.last },
            { "rate", laplaceRate(kv.second.wins, kv.second.losses) },
            { "confidence", confidenceFor(kv.second.tries) }
        };
    }
    nlohmann::json blocked = nlohmann::json::array();
    for (const auto& b : s.blocked_list) {
        blocked.push_back(nlohmann::json{
            { "kind", b.kind }, { "context", b.context },
            { "failures", b.failures }, { "since", b.since },
            { "cooldown_seconds", blockCooldownFor(b.failures) }
        });
    }
    nlohmann::json j;
    j["hit_rate"] = s.hit_rate;
    j["wins"] = s.wins;
    j["tries"] = s.tries;
    j["blocked"] = s.blocked;
    j["per_kind"] = perKind;
    j["contexts"] = contexts;
    j["blocked_list"] = blocked;
    j["line"] = s.line;
    if (s.has_last) {
        j["last"] = nlohmann::json{
            { "ts", s.last.ts }, { "kind", s.last.kind }, { "context", s.last.context },
            { "score", s.last.score }, { "ok", s.last.ok }, { "detail", s.last.detail },
            { "explored", s.last.explored }
        };
    } else {
        j["last"] = nullptr;
    }
    if (s.hasObservation) {
        const ObservationSnapshot& o = s.lastObservation;
        j["last_observation"] = nlohmann::json{
            { "ts", o.ts }, { "version", o.version },
            { "checks_ok", o.checksOk }, { "checks_total", o.checksTotal },
            { "tests_total", o.testsTotal }, { "tests_failed", o.testsFailed },
            { "errors", o.errors }, { "chosen", o.chosen }
        };
    } else {
        j["last_observation"] = nullptr;
    }
    return j;
}

inline nlohmann::json statusJson(const MemorySummary& s)
{
    return memorySummaryJson(s);
}

inline nlohmann::json reportJson(const CycleReport& report)
{
    nlohmann::json j;
    j["observation"] = observationJson(report.observation);
    nlohmann::json candidates = nlohmann::json::array();
    for (const auto& c : report.candidates) candidates.push_back(candidateJson(c));
    j["candidates"] = candidates;
    j["chosen"] = report.hasChosen ? candidateJson(report.chosen) : nlohmann::json(nullptr);
    j["result"] = nlohmann::json{ { "ok", report.result.ok }, { "changed", report.result.changed }, { "detail", report.result.detail } };
    j["memory"] = memorySummaryJson(report.memory);
    j["report_line"] = report.report_line;
    j["dry_run"] = report.dryRun;
    j["explored"] = report.explored;
    j["retried"] = report.retried;
    j["blocked_skipped"] = report.blockedSkipped;
    return j;
}

} // namespace agent
