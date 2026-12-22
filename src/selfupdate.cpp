#include "selfupdate.hpp"

#include "app.hpp"
#include "update_schedule.hpp"

#include <ctime>

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace app {

const char* versionString()
{
    return "1.67";
}

namespace {

std::string trim(const std::string& text)
{
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r' || text[a] == '\n')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r' || text[b - 1] == '\n')) --b;
    return text.substr(a, b - a);
}

std::string lower(std::string text)
{
    for (char& c : text) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

bool readJsonString(const std::string& json, size_t& from, std::string& out)
{
    size_t i = json.find('"', from);
    if (i == std::string::npos) return false;
    out.clear();
    ++i;
    while (i < json.size()) {
        const char c = json[i];
        if (c == '\\' && i + 1 < json.size()) {
            const char e = json[i + 1];
            switch (e) {
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
                // 1.66: \uXXXX is 6 characters (backslash, u, 4 hex digits);
                // the old +5 here plus the +2 below skipped the next char.
                if (i + 5 < json.size()) out += "?";
                i += 4;
                break;
            default: out.push_back(e); break;
            }
            i += 2;
            continue;
        }
        if (c == '"') {
            from = i + 1;
            return true;
        }
        out.push_back(c);
        ++i;
    }
    return false;
}

bool skipJsonValue(const std::string& text, size_t& cursor)
{
    while (cursor < text.size() && (text[cursor] == ' ' || text[cursor] == '\t'
               || text[cursor] == '\n' || text[cursor] == '\r'))
        ++cursor;
    if (cursor >= text.size()) return false;
    const char c = text[cursor];
    if (c == '"') {
        std::string tmp;
        return readJsonString(text, cursor, tmp);
    }
    if (c == '{' || c == '[') {
        const char open = c, close = (c == '{') ? '}' : ']';
        int depth = 0;
        bool inString = false;
        while (cursor < text.size()) {
            const char ch = text[cursor];
            if (inString) {
                if (ch == '\\' && cursor + 1 < text.size()) { cursor += 2; continue; }
                if (ch == '"') inString = false;
            } else if (ch == '"') {
                inString = true;
            } else if (ch == open) {
                ++depth;
            } else if (ch == close) {
                --depth;
                if (depth == 0) { ++cursor; return true; }
            }
            ++cursor;
        }
        return false;
    }
    while (cursor < text.size() && text[cursor] != ',' && text[cursor] != '}' && text[cursor] != ']')
        ++cursor;
    return true;
}

// Walks the "assets" array. Asset objects nest "uploader", so read key/value
// pairs and skip nested values instead of scanning for the first '}'.
void collectAssets(const std::string& json, UpdateInfo& info)
{
    const size_t assets = json.find("\"assets\"");
    if (assets == std::string::npos) return;
    size_t pos = json.find('[', assets);
    if (pos == std::string::npos) return;
    ++pos;
    while (pos < json.size()) {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n'
                   || json[pos] == '\r' || json[pos] == ','))
            ++pos;
        if (pos >= json.size() || json[pos] == ']') break;
        if (json[pos] != '{') break;
        ++pos;
        std::string name, url;
        while (pos < json.size()) {
            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n'
                       || json[pos] == '\r' || json[pos] == ','))
                ++pos;
            if (pos >= json.size() || json[pos] == '}') { ++pos; break; }
            if (json[pos] != '"') { ++pos; continue; }
            std::string key;
            if (!readJsonString(json, pos, key)) break;
            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n'
                       || json[pos] == '\r'))
                ++pos;
            if (pos < json.size() && json[pos] == ':') ++pos;
            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n'
                       || json[pos] == '\r'))
                ++pos;
            if (pos >= json.size()) break;
            if (json[pos] == '"') {
                std::string value;
                if (!readJsonString(json, pos, value)) break;
                if (key == "name") name = value;
                else if (key == "browser_download_url") url = value;
            } else if (!skipJsonValue(json, pos)) {
                break;
            }
        }
        if (!name.empty() && !url.empty()) {
            if (name == "nightfall.exe") info.exeUrl = url;
            else if (name == "SHA256SUMS.txt") info.sumsUrl = url;
            else if (name == "offsets.json") info.offsetsUrl = url;
        }
    }
}

bool winHttpGet(const std::wstring& url, std::string& body, std::string& error, size_t maxBytes = 4 * 1024 * 1024)
{
    std::wstring host, path;
    bool https = false;
    if (url.rfind(L"https://", 0) == 0) { host = url.substr(8); https = true; }
    else if (url.rfind(L"http://", 0) == 0) host = url.substr(7);
    else { error = "unsupported URL"; return false; }
    const size_t slash = host.find(L'/');
    if (slash != std::wstring::npos) {
        path = host.substr(slash);
        host = host.substr(0, slash);
    } else {
        path = L"/";
    }

    HINTERNET session = WinHttpOpen(L"nightfall-updater/1.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { error = "WinHttpOpen failed"; return false; }
    WinHttpSetTimeouts(session, 6000, 6000, 6000, 8000);

    HINTERNET connect = WinHttpConnect(session, host.c_str(),
        https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        error = "WinHttpConnect failed";
        return false;
    }
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        error = "WinHttpOpenRequest failed";
        return false;
    }
    WinHttpAddRequestHeaders(request, L"User-Agent: nightfall-updater\r\nAccept: */*\r\n",
        static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    bool ok = false;
    if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)
        && WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (status >= 200 && status < 300) {
            body.clear();
            DWORD available = 0;
            bool over = false;
            bool dropped = false;
            for (;;) {
                // 1.66: a failed WinHttpQueryDataAvailable is a dropped
                // connection, not a clean end of body (the old loop treated
                // the truncated body as a successful download).
                if (!WinHttpQueryDataAvailable(request, &available)) { dropped = true; break; }
                if (available == 0) break;
                std::vector<char> buffer(available);
                DWORD read = 0;
                if (!WinHttpReadData(request, buffer.data(), available, &read) || read == 0) {
                    dropped = true;
                    break;
                }
                body.append(buffer.data(), read);
                if (body.size() > maxBytes) { over = true; break; }
            }
            if (over) error = "response too large";
            else if (dropped) error = "connection dropped";
            else ok = true;
        } else {
            error = "HTTP " + std::to_string(status);
        }
    } else {
        error = "request failed (" + std::to_string(GetLastError()) + ")";
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok;
}

// 1.23: download with retries and Range resume. A dropped connection keeps the
// bytes it already has and asks for the rest (Range: bytes=<have>-); a 200
// answer restarts cleanly. Up to 3 attempts with a short backoff.
bool winHttpDownload(const std::wstring& url, std::string& body, std::string& error, size_t maxBytes)
{
    body.clear();
    error.clear();
    for (int attempt = 0; attempt < 3; ++attempt) {
        std::wstring host, path;
        bool https = false;
        if (url.rfind(L"https://", 0) == 0) { host = url.substr(8); https = true; }
        else if (url.rfind(L"http://", 0) == 0) host = url.substr(7);
        else { error = "unsupported URL"; return false; }
        const size_t slash = host.find(L'/');
        if (slash != std::wstring::npos) { path = host.substr(slash); host = host.substr(0, slash); }
        else path = L"/";
        HINTERNET session = WinHttpOpen(L"nightfall-updater/1.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) { error = "WinHttpOpen failed"; return false; }
        WinHttpSetTimeouts(session, 6000, 6000, 6000, 8000);
        HINTERNET connect = WinHttpConnect(session, host.c_str(),
            https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT, 0);
        HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0) : nullptr;
        if (!request) {
            error = "WinHttpConnect failed";
            if (connect) WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            Sleep(400 * (attempt + 1));
            continue;
        }
        WinHttpAddRequestHeaders(request, L"User-Agent: nightfall-updater\r\nAccept: */*\r\n",
            static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        if (!body.empty()) {
            const std::wstring range = L"Range: bytes=" + std::to_wstring(body.size()) + L"-\r\n";
            WinHttpAddRequestHeaders(request, range.c_str(), static_cast<DWORD>(-1L),
                WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        }
        bool ok = false;
        bool retry = true;
        if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)
            && WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0, size = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
            if (status == 206) {
                // append to what we already had
            } else if (status >= 200 && status < 300) {
                body.clear();
            } else {
                error = "HTTP " + std::to_string(status);
                if (status == 416) body.clear();
                retry = status >= 500 || status == 408 || status == 429 || status == 416;
            }
            if (status == 206 || (status >= 200 && status < 300)) {
                DWORD available = 0;
                bool over = false;
                bool dropped = false;
                for (;;) {
                    // 1.66: a failed WinHttpQueryDataAvailable means the
                    // connection dropped, so the Range-resume retry runs
                    // instead of accepting a truncated body as complete.
                    if (!WinHttpQueryDataAvailable(request, &available)) { dropped = true; break; }
                    if (available == 0) break;
                    std::vector<char> buffer(available);
                    DWORD read = 0;
                    if (!WinHttpReadData(request, buffer.data(), available, &read) || read == 0) {
                        dropped = true;
                        break;
                    }
                    body.append(buffer.data(), read);
                    if (body.size() > maxBytes) { over = true; break; }
                }
                if (over) { error = "response too large"; retry = false; }
                else if (dropped) { error = "connection dropped"; retry = true; }
                else ok = true;
            }
        } else {
            error = "request failed (" + std::to_string(GetLastError()) + ")";
        }
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        if (ok) { error.clear(); return true; }
        if (!retry) return false;
        Sleep(400 * (attempt + 1));
    }
    return false;
}

std::string sha256Hex(const std::string& data)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string out;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return out;
    DWORD objSize = 0, cb = 0, hashSize = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSize), sizeof(objSize), &cb, 0);
    BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashSize), sizeof(hashSize), &cb, 0);
    std::vector<uint8_t> obj(objSize);
    std::vector<uint8_t> digest(hashSize);
    if (BCryptCreateHash(alg, &hash, obj.data(), objSize, nullptr, 0, 0) >= 0) {
        if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                static_cast<ULONG>(data.size()), 0) >= 0
            && BCryptFinishHash(hash, digest.data(), hashSize, 0) >= 0) {
            static const char digits[] = "0123456789abcdef";
            for (uint8_t b : digest) {
                out.push_back(digits[b >> 4]);
                out.push_back(digits[b & 0xF]);
            }
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return out;
}

bool writeFileBytes(const std::wstring& path, const std::string& data, std::string& error)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot write " + toNarrow(path) + " (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD written = 0;
    const BOOL ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    const DWORD writeError = ok ? 0 : GetLastError();
    CloseHandle(file);
    if (!ok || written != data.size()) {
        error = "cannot write " + toNarrow(path) + " (" + std::to_string(writeError) + ")";
        return false;
    }
    return true;
}

} // namespace

std::string normalizeVersion(const std::string& tag)
{
    std::string text = trim(tag);
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.erase(0, 1);
    if (text.size() > 8 && lower(text.substr(0, 8)) == "release-") text.erase(0, 8);
    std::string out;
    for (char c : text) {
        if ((c >= '0' && c <= '9') || c == '.') out.push_back(c);
        else break;
    }
    while (!out.empty() && out.back() == '.') out.pop_back();
    if (out.empty() || out[0] == '.') return {};
    return out;
}

namespace {
std::vector<int> versionParts(const std::string& text)
{
    std::vector<int> parts;
    int current = 0;
    bool any = false;
    for (char c : text) {
        if (c >= '0' && c <= '9') {
            current = current * 10 + (c - '0');
            any = true;
        } else if (c == '.') {
            if (!any) return {};
            parts.push_back(current);
            current = 0;
            any = false;
        } else {
            return {};
        }
    }
    if (!any) return {};
    parts.push_back(current);
    return parts;
}
} // namespace

bool isNewerVersion(const std::string& candidate, const std::string& current)
{
    const std::vector<int> a = versionParts(normalizeVersion(candidate));
    const std::vector<int> b = versionParts(normalizeVersion(current));
    if (a.empty() || b.empty()) return false;
    const size_t n = a.size() > b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; ++i) {
        const int x = i < a.size() ? a[i] : 0;
        const int y = i < b.size() ? b[i] : 0;
        if (x != y) return x > y;
    }
    return false;
}

bool parseLatestRelease(const std::string& json, UpdateInfo& info)
{
    info.tag.clear();
    info.latest.clear();
    info.exeUrl.clear();
    info.sumsUrl.clear();
    info.offsetsUrl.clear();
    info.notes.clear();
    info.available = false;
    info.checked = true;

    const size_t tagPos = json.find("\"tag_name\"");
    if (tagPos == std::string::npos) return false;
    size_t cursor = tagPos + 10;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == ':' || json[cursor] == '\t'
               || json[cursor] == '\n' || json[cursor] == '\r'))
        ++cursor;
    std::string tag;
    if (!readJsonString(json, cursor, tag)) return false;
    info.tag = tag;
    info.latest = normalizeVersion(tag);

    const size_t bodyPos = json.find("\"body\"");
    if (bodyPos != std::string::npos) {
        size_t from = bodyPos + 6;
        while (from < json.size() && (json[from] == ' ' || json[from] == ':' || json[from] == '\t'
                   || json[from] == '\n' || json[from] == '\r'))
            ++from;
        // 1.66: only read a string body; a null body must not scan forward
        // into the next key and report it as the changelog.
        std::string body;
        if (from < json.size() && json[from] == '"' && readJsonString(json, from, body)) {
            body = trim(body);
            if (body.size() > 400) body = body.substr(0, 400) + "...";
            info.notes = body;
        }
    }
    collectAssets(json, info);
    info.available = !info.latest.empty() && !info.exeUrl.empty();
    return true;
}

std::string checksumFor(const std::string& sumsText, const std::string& assetName)
{
    const std::string want = lower(assetName);
    size_t pos = 0;
    while (pos < sumsText.size()) {
        const size_t end = sumsText.find('\n', pos);
        const std::string line = trim(sumsText.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
        pos = end == std::string::npos ? sumsText.size() : end + 1;
        if (line.empty()) continue;
        const size_t space = line.find_first_of(" \t");
        if (space == std::string::npos) continue;
        const std::string hash = lower(line.substr(0, space));
        std::string name = trim(line.substr(space));
        if (!name.empty() && name[0] == '*') name.erase(0, 1);
        if (lower(name) == want && hash.size() == 64) return hash;
    }
    return {};
}

UpdateInfo checkForUpdate()
{
    UpdateInfo info;
    info.current = versionString();
    const std::wstring url = L"https://api.github.com/repos/ezurinho/nightfall-fortnite/releases/latest";
    std::string body, error;
    if (!winHttpGet(url, body, error)) {
        info.error = error;
        info.checked = false;
        return info;
    }
    if (!parseLatestRelease(body, info)) {
        info.error = "release feed had no tag_name";
        info.checked = false;
        return info;
    }
    info.checked = true;
    info.available = isNewerVersion(info.latest, info.current) && !info.exeUrl.empty();
    return info;
}

bool verifyUpdate(const UpdateInfo& info, std::string& message)
{
    if (!info.checked) {
        message = "update check failed: " + info.error;
        return false;
    }
    if (info.exeUrl.empty()) {
        message = "release has no nightfall.exe asset";
        return false;
    }
    std::string sumsText, error;
    if (info.sumsUrl.empty() || !winHttpDownload(widen(info.sumsUrl), sumsText, error, 256 * 1024)) {
        message = "SHA256SUMS.txt could not be downloaded" + (error.empty() ? std::string() : " (" + error + ")");
        return false;
    }
    const std::string expected = checksumFor(sumsText, "nightfall.exe");
    if (expected.empty()) {
        message = "SHA256SUMS.txt has no line for nightfall.exe";
        return false;
    }
    std::string binary;
    if (!winHttpDownload(widen(info.exeUrl), binary, error, 32 * 1024 * 1024)) {
        message = "nightfall.exe download failed (" + error + ")";
        return false;
    }
    const std::string actual = sha256Hex(binary);
    if (actual.empty() || lower(actual) != expected) {
        message = "checksum mismatch: expected " + expected + ", got " + (actual.empty() ? "?" : actual);
        return false;
    }
    message = "verified " + (info.latest.empty() ? std::string("latest") : info.latest)
        + " (" + std::to_string(binary.size()) + " bytes, sha256 " + actual.substr(0, 12) + "...)";
    return true;
}

bool applyUpdate(const UpdateInfo& info, std::string& message)
{
    if (!info.checked) {
        message = "update check failed: " + info.error;
        return false;
    }
    if (!info.available) {
        message = "already up to date (" + info.current + ")";
        return true;
    }
    if (info.exeUrl.empty()) {
        message = "release has no nightfall.exe asset";
        return false;
    }

    std::string sumsText, error;
    if (info.sumsUrl.empty() || !winHttpDownload(widen(info.sumsUrl), sumsText, error, 256 * 1024)) {
        message = "SHA256SUMS.txt could not be downloaded" + (error.empty() ? std::string() : " (" + error + ")");
        return false;
    }
    const std::string expected = checksumFor(sumsText, "nightfall.exe");
    if (expected.empty()) {
        message = "SHA256SUMS.txt has no line for nightfall.exe";
        return false;
    }

    std::string binary;
    if (!winHttpDownload(widen(info.exeUrl), binary, error, 32 * 1024 * 1024)) {
        message = "nightfall.exe download failed (" + error + ")";
        return false;
    }
    const std::string actual = sha256Hex(binary);
    if (actual.empty() || lower(actual) != expected) {
        message = "checksum mismatch: expected " + expected + ", got " + (actual.empty() ? "?" : actual);
        return false;
    }

    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) {
        message = "cannot locate the running exe";
        return false;
    }
    const std::wstring exePath(module);
    const std::wstring oldPath = exePath + L".old";
    const std::wstring newPath = exePath + L".new";

    if (!writeFileBytes(newPath, binary, error)) {
        message = error;
        return false;
    }
    // 1.63: re-hash the staged file from disk right before the swap; the
    // bytes in memory were verified, but a bad write already proved it can
    // lie (written == size is not corruption-free).
    std::string staged;
    {
        std::ifstream in(newPath, std::ios::binary);
        staged.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if (staged.size() < 2 || staged[0] != 'M' || staged[1] != 'Z') {
        DeleteFileW(newPath.c_str());
        message = "the staged update is not a Windows executable (MZ header missing)";
        return false;
    }
    const std::string stagedDigest = sha256Hex(staged);
    if (stagedDigest.empty() || lower(stagedDigest) != lower(expected)) {
        DeleteFileW(newPath.c_str());
        message = "the staged update no longer matches its checksum; re-run the update";
        return false;
    }

    DeleteFileW(oldPath.c_str());
    if (!MoveFileExW(exePath.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(newPath.c_str());
        message = "cannot rename the running exe (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!MoveFileExW(newPath.c_str(), exePath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(oldPath.c_str(), exePath.c_str(), MOVEFILE_REPLACE_EXISTING);
        DeleteFileW(newPath.c_str());
        message = "cannot put the new exe in place (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    message = "updated " + info.current + " -> " + info.latest + ", previous exe kept as nightfall.exe.old";

    // Offsets are shipped with the release; refresh them too when they verify.
    if (!info.offsetsUrl.empty()) {
        const std::string expectedOffsets = checksumFor(sumsText, "offsets.json");
        std::string offsetsText;
        if (!expectedOffsets.empty() && winHttpDownload(widen(info.offsetsUrl), offsetsText, error, 512 * 1024)
            && lower(sha256Hex(offsetsText)) == expectedOffsets) {
            // 1.66: wide path (exeDir is UTF-8, CreateFileA broke on non-ASCII
            // folders), atomic temp+replace, and failures are reported.
            const std::wstring offsetsPath = widen(exeDir() + "offsets.json");
            const std::wstring tempPath = offsetsPath + L".tmp";
            if (writeFileBytes(tempPath, offsetsText, error)
                && MoveFileExW(tempPath.c_str(), offsetsPath.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                message += ", offsets.json refreshed";
            } else {
                if (error.empty()) error = "cannot replace offsets.json (" + std::to_string(GetLastError()) + ")";
                DeleteFileW(tempPath.c_str());
                message += ", offsets.json refresh failed (" + error + ")";
            }
        }
    }
    return true;
}

bool fetchText(const std::wstring& url, std::string& body, std::string& error)
{
    return winHttpGet(url, body, error, 1024 * 1024);
}

namespace {
std::mutex gUpdateMtx;
UpdateInfo gUpdateInfo;
bool gUpdateChecked = false;
bool gUpdateRunning = false;
bool gUpdateEverStarted = false;
long long gLastCheckAt = 0;
long long gLastFocusAt = 0;

void startWorkerLocked()
{
    gUpdateRunning = true;
    gUpdateEverStarted = true;
    std::thread([]() {
        const UpdateInfo info = checkForUpdate();
        std::lock_guard<std::mutex> lock(gUpdateMtx);
        gUpdateInfo = info;
        gUpdateChecked = true;
        gUpdateRunning = false;
        gLastCheckAt = static_cast<long long>(std::time(nullptr));
    }).detach();
}

} // namespace

void startUpdateCheck()
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    if (gUpdateEverStarted) return;
    startWorkerLocked();
}

// 1.67: manual check from the Info page. Returns false while one is running.
bool forceUpdateCheck()
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    if (gUpdateRunning) return false;
    gUpdateChecked = false;
    startWorkerLocked();
    return true;
}

bool pollUpdateCheck(bool focusRegained, long long nowSeconds)
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    if (gUpdateRunning) return false;
    const long long now = nowSeconds > 0 ? nowSeconds : static_cast<long long>(std::time(nullptr));
    const bool autoDue = nf::autoCheckDue(gLastCheckAt, now);
    bool focusDue = false;
    if (focusRegained && gLastCheckAt > 0) {
        focusDue = nf::focusCheckDue(gLastCheckAt, gLastFocusAt, now);
        if (focusDue) gLastFocusAt = now;
    }
    if (!autoDue && !focusDue) return false;
    startWorkerLocked();
    return true;
}

void setUpdateInfoForTest(const UpdateInfo& info)
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    gUpdateInfo = info;
    gUpdateChecked = true;
    gUpdateRunning = false;
}

bool relaunchSelf(std::string& error)
{
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) { error = "cannot locate the running exe"; return false; }
    std::wstring cmd = L"\"";
    cmd += module;
    cmd += L"\"";
    const wchar_t* tail = GetCommandLineW();
    if (tail) {
        // keep the original arguments, drop the program name
        std::wstring all(tail);
        if (!all.empty() && all[0] == L'"') {
            const size_t close = all.find(L'"', 1);
            if (close != std::wstring::npos) cmd += all.substr(close + 1);
        } else {
            const size_t space = all.find(L' ');
            if (space != std::wstring::npos) cmd += all.substr(space);
        }
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(0);
    if (!CreateProcessW(module, mutableCmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        error = "cannot start the new exe (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

UpdateCheckView updateCheckView()
{
    UpdateCheckView view;
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    if (!gUpdateChecked) return view;
    view.checked = true;
    view.available = gUpdateInfo.checked && gUpdateInfo.available;
    view.latest = gUpdateInfo.latest;
    view.current = gUpdateInfo.current;
    view.error = gUpdateInfo.checked ? std::string() : gUpdateInfo.error;
    view.changelog = nf::updateChangelogShort(gUpdateInfo.notes);
    return view;
}

std::string applyAvailableUpdate()
{
    UpdateInfo info;
    {
        std::lock_guard<std::mutex> lock(gUpdateMtx);
        info = gUpdateInfo;
    }
    std::string message;
    if (!applyUpdate(info, message)) return message;
    if (message.find("updated") == std::string::npos) return message;
    std::string error;
    if (relaunchSelf(error)) message += " - restarted nightfall " + info.latest;
    else message += " - restart nightfall (" + error + ")";
    return message;
}

// 1.63: interrupted-swap recovery, called once at startup.
void recoverInterruptedUpdate() {
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) return;
    const std::wstring exePath(module);
    const std::wstring newPath = exePath + L".new";
    const std::wstring oldPath = exePath + L".old";
    const auto exists = [](const std::wstring& path) {
        DWORD attrs = GetFileAttributesW(path.c_str());
        return attrs != INVALID_FILE_ATTRIBUTES;
    };
    switch (recoveryPlan(exists(exePath), exists(newPath), exists(oldPath))) {
        case RecoveryPlan::RestoreNew:
            MoveFileExW(newPath.c_str(), exePath.c_str(), MOVEFILE_REPLACE_EXISTING);
            DeleteFileW(oldPath.c_str());
            break;
        case RecoveryPlan::RestoreOld:
            MoveFileExW(oldPath.c_str(), exePath.c_str(), MOVEFILE_REPLACE_EXISTING);
            DeleteFileW(newPath.c_str());
            break;
        case RecoveryPlan::Nothing:
            break;
    }
}

} // namespace app
