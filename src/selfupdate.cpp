#include "selfupdate.hpp"

#include "app.hpp"
#include "update_schedule.hpp"

#include <ctime>

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace app {

const char* versionString()
{
    return "1.68";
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

std::wstring lowerWide(std::wstring text)
{
    for (wchar_t& c : text) if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    return text;
}

bool startsWithNoCase(const std::wstring& text, const std::wstring& prefix)
{
    if (text.size() < prefix.size()) return false;
    return lowerWide(text.substr(0, prefix.size())) == lowerWide(prefix);
}

int hexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool hexToBytes(const std::string& hex, std::vector<unsigned char>& out)
{
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int hi = hexNibble(hex[i]);
        const int lo = hexNibble(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<unsigned char>((hi << 4) | lo));
    }
    return true;
}

// 1.68: raw SHA-256 digest (32 bytes) with BCrypt.
bool sha256Digest(const std::string& data, std::vector<unsigned char>& digest)
{
    digest.clear();
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0) {
        DWORD objSize = 0, cb = 0, hashSize = 0;
        BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSize), sizeof(objSize), &cb, 0);
        BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashSize), sizeof(hashSize), &cb, 0);
        std::vector<uint8_t> obj(objSize);
        digest.assign(hashSize, 0);
        if (BCryptCreateHash(alg, &hash, obj.data(), objSize, nullptr, 0, 0) >= 0) {
            if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                    static_cast<ULONG>(data.size()), 0) >= 0
                && BCryptFinishHash(hash, digest.data(), hashSize, 0) >= 0) {
                ok = true;
            }
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    if (!ok) digest.clear();
    return ok;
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

bool findJsonBool(const std::string& json, const char* key, bool& out)
{
    out = false;
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r'))
        ++pos;
    if (pos >= json.size() || json[pos] != ':') return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r'))
        ++pos;
    if (json.compare(pos, 4, "true") == 0) out = true;
    return true;
}

bool isHttpsUrl(const std::wstring& url)
{
    if (!startsWithNoCase(url, L"https://")) return false;
    const std::wstring rest = url.substr(8);
    const size_t end = rest.find_first_of(L"/?#");
    const std::wstring authority = end == std::wstring::npos ? rest : rest.substr(0, end);
    if (authority.empty()) return false;
    if (authority.find(L'@') != std::wstring::npos) return false;
    if (authority.find(L'\\') != std::wstring::npos) return false;
    for (wchar_t c : authority) {
        if (c <= 0x20 || c == 0x7F) return false;
    }
    std::wstring host = lowerWide(authority);
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos) {
        if (host.substr(colon) != L":443") return false;
        host = host.substr(0, colon);
    }
    return !host.empty();
}

bool isAllowedOffsetsUrl(const std::wstring& url)
{
    if (!isHttpsUrl(url)) return false;
    const std::wstring rest = url.substr(8);
    const size_t end = rest.find_first_of(L"/?#");
    std::wstring host = lowerWide(end == std::wstring::npos ? rest : rest.substr(0, end));
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos) host = host.substr(0, colon);
    return host == L"raw.githubusercontent.com" || host == L"cdn.jsdelivr.net";
}

bool resolveRedirectWith(const std::wstring& baseUrl, const std::wstring& location, bool githubOnly, std::wstring& out)
{
    std::wstring loc = location;
    size_t a = 0, b = loc.size();
    while (a < b && (loc[a] == L' ' || loc[a] == L'\t' || loc[a] == L'\r' || loc[a] == L'\n')) ++a;
    while (b > a && (loc[b - 1] == L' ' || loc[b - 1] == L'\t' || loc[b - 1] == L'\r' || loc[b - 1] == L'\n')) --b;
    loc = loc.substr(a, b - a);
    if (loc.empty()) return false;
    std::wstring candidate;
    if (startsWithNoCase(loc, L"https://")) {
        candidate = loc;
    } else if (loc.rfind(L"//", 0) == 0) {
        candidate = L"https:" + loc;
    } else if (loc[0] == L'/') {
        const size_t scheme = baseUrl.find(L"://");
        if (scheme == std::wstring::npos) return false;
        const size_t pathStart = baseUrl.find_first_of(L"/?#", scheme + 3);
        const std::wstring origin = pathStart == std::wstring::npos ? baseUrl : baseUrl.substr(0, pathStart);
        candidate = origin + loc;
    } else {
        return false;
    }
    const bool ok = githubOnly ? isAllowedUpdateUrl(candidate) : isAllowedOffsetsUrl(candidate);
    if (!ok) return false;
    out = candidate;
    return true;
}

bool findFilePath(const std::wstring& url, std::wstring& host, std::wstring& path)
{
    if (!startsWithNoCase(url, L"https://")) return false;
    const std::wstring rest = url.substr(8);
    const size_t slash = rest.find_first_of(L"/?#");
    host = slash == std::wstring::npos ? rest : rest.substr(0, slash);
    path = slash == std::wstring::npos ? L"/" : rest.substr(slash);
    if (!path.empty() && path[0] != L'/') path = L"/" + path;
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos) host = host.substr(0, colon);
    return !host.empty() && !path.empty();
}

bool readBody(HINTERNET request, std::string& body, size_t maxBytes, std::string& error)
{
    body.clear();
    DWORD available = 0;
    bool over = false;
    bool dropped = false;
    for (;;) {
        if (!WinHttpQueryDataAvailable(request, &available)) { dropped = true; break; }
        if (available == 0) break;
        const DWORD chunk = available > 64 * 1024 ? 64 * 1024 : available;
        std::vector<char> buffer(chunk);
        DWORD read = 0;
        if (!WinHttpReadData(request, buffer.data(), chunk, &read) || read == 0) { dropped = true; break; }
        body.append(buffer.data(), read);
        if (body.size() > maxBytes) { over = true; break; }
    }
    if (over) error = "response too large";
    else if (dropped) error = "connection dropped";
    return !over && !dropped;
}

bool queryStatus(HINTERNET request, DWORD& status)
{
    status = 0;
    DWORD size = sizeof(status);
    return WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) != 0;
}

bool queryLocation(HINTERNET request, std::wstring& location)
{
    wchar_t buffer[4096]{};
    DWORD bytes = sizeof(buffer);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
            buffer, &bytes, WINHTTP_NO_HEADER_INDEX))
        return false;
    location.assign(buffer);
    return true;
}

bool winHttpGetImpl(const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes, bool githubOnly)
{
    reply.body.clear();
    reply.finalUrl.clear();
    std::wstring current = url;
    for (int hop = 0; hop < 6; ++hop) {
        const bool allowed = githubOnly ? isAllowedUpdateUrl(current) : isAllowedOffsetsUrl(current);
        if (!allowed) { error = "blocked URL"; return false; }
        std::wstring host, path;
        if (!findFilePath(current, host, path)) { error = "unsupported URL"; return false; }
        HINTERNET session = WinHttpOpen(L"nightfall-updater/1.68", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) { error = "WinHttpOpen failed"; return false; }
        WinHttpSetTimeouts(session, 6000, 6000, 6000, 8000);
        HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!connect) {
            WinHttpCloseHandle(session);
            error = "WinHttpConnect failed";
            return false;
        }
        HINTERNET request = WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) {
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            error = "WinHttpOpenRequest failed";
            return false;
        }
        DWORD disableRedirects = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disableRedirects, sizeof(disableRedirects));
        WinHttpAddRequestHeaders(request, L"User-Agent: nightfall-updater\r\nAccept: */*\r\n",
            static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

        bool ok = false;
        bool redirect = false;
        std::wstring nextUrl;
        if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)
            && WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0;
            if (!queryStatus(request, status)) {
                error = "no HTTP status";
            } else if (status >= 300 && status < 400) {
                std::wstring location;
                if (queryLocation(request, location)) {
                    if (resolveRedirectWith(current, location, githubOnly, nextUrl)) redirect = true;
                    else error = "blocked redirect";
                } else {
                    error = "redirect without Location";
                }
            } else if (status >= 200 && status < 300) {
                ok = readBody(request, reply.body, maxBytes, error);
                if (ok) reply.finalUrl = current;
            } else {
                error = "HTTP " + std::to_string(status);
            }
        } else {
            error = "request failed (" + std::to_string(GetLastError()) + ")";
        }
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        if (ok) return true;
        if (redirect) { current = nextUrl; continue; }
        return false;
    }
    error = "too many redirects";
    return false;
}

bool winHttpGetUpdate(const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes)
{
    return winHttpGetImpl(url, reply, error, maxBytes, true);
}

bool winHttpGetOffsets(const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes)
{
    return winHttpGetImpl(url, reply, error, maxBytes, false);
}

// 1.23: download with retries and Range resume. A dropped connection keeps the
// bytes it already has and asks for the rest (Range: bytes=<have>-); a 200
// answer restarts cleanly. Up to 3 attempts with a short backoff. 1.68: only
// GitHub hosts over https; redirects are followed by hand and checked.
bool winHttpDownload(const std::wstring& url, std::string& body, std::string& error, size_t maxBytes)
{
    body.clear();
    error.clear();
    for (int attempt = 0; attempt < 3; ++attempt) {
        std::wstring current = url;
        bool ok = false;
        bool retry = true;
        for (int hop = 0; hop < 6; ++hop) {
            if (!isAllowedUpdateUrl(current)) { error = "blocked URL"; return false; }
            std::wstring host, path;
            if (!findFilePath(current, host, path)) { error = "unsupported URL"; return false; }
            HINTERNET session = WinHttpOpen(L"nightfall-updater/1.68", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!session) { error = "WinHttpOpen failed"; return false; }
            WinHttpSetTimeouts(session, 6000, 6000, 6000, 8000);
            HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
            HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
            if (!request) {
                error = "WinHttpConnect failed";
                if (connect) WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                retry = true;
                break;
            }
            DWORD disableRedirects = WINHTTP_DISABLE_REDIRECTS;
            WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disableRedirects, sizeof(disableRedirects));
            WinHttpAddRequestHeaders(request, L"User-Agent: nightfall-updater\r\nAccept: */*\r\n",
                static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
            if (!body.empty()) {
                const std::wstring range = L"Range: bytes=" + std::to_wstring(body.size()) + L"-\r\n";
                WinHttpAddRequestHeaders(request, range.c_str(), static_cast<DWORD>(-1L),
                    WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
            }
            bool redirect = false;
            std::wstring nextUrl;
            if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)
                && WinHttpReceiveResponse(request, nullptr)) {
                DWORD status = 0;
                if (!queryStatus(request, status)) {
                    error = "no HTTP status";
                } else if (status >= 300 && status < 400) {
                    std::wstring location;
                    if (queryLocation(request, location) && resolveRedirectTarget(current, location, nextUrl)) {
                        redirect = true;
                    } else {
                        error = "blocked redirect";
                        retry = false;
                    }
                } else if (status == 206) {
                    std::string extra;
                    if (readBody(request, extra, maxBytes, error)) {
                        body += extra;
                        if (body.size() > maxBytes) { error = "response too large"; retry = false; }
                        else ok = true;
                    } else {
                        retry = error != "response too large";
                    }
                } else if (status >= 200 && status < 300) {
                    body.clear();
                    if (readBody(request, body, maxBytes, error)) ok = true;
                    else retry = error != "response too large";
                } else {
                    error = "HTTP " + std::to_string(status);
                    if (status == 416) body.clear();
                    retry = status >= 500 || status == 408 || status == 429 || status == 416;
                }
            } else {
                error = "request failed (" + std::to_string(GetLastError()) + ")";
            }
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            if (ok) { error.clear(); return true; }
            if (redirect) { current = nextUrl; continue; }
            break;
        }
        if (ok) { error.clear(); return true; }
        if (error.empty()) { error = "too many redirects"; retry = false; }
        if (!retry) return false;
        Sleep(400 * (attempt + 1));
    }
    return false;
}

bool winHttpDownloadReply(const std::wstring& url, HttpReply& reply, std::string& error, size_t maxBytes)
{
    reply.body.clear();
    reply.finalUrl.clear();
    return winHttpDownload(url, reply.body, error, maxBytes);
}

// ECDSA P-256 public key (X || Y, 64 bytes) for SHA256SUMS.txt.sig.
// The private key lives only in the GitHub Actions secret NIGHTFALL_SIGNING_KEY.
const unsigned char kUpdatePublicKey[64] = {
    0x7c, 0x16, 0x6b, 0x98, 0xa3, 0x9e, 0xee, 0x1b, 0x5f, 0x65, 0xe7, 0x46, 0xc9, 0xbd, 0x05, 0x87,
    0x40, 0x90, 0x9e, 0x02, 0xad, 0x43, 0x83, 0x3a, 0x86, 0xe4, 0x9b, 0xb8, 0x5d, 0x94, 0xc6, 0xa9,
    0x26, 0xf3, 0xe1, 0x5d, 0xce, 0x18, 0xf0, 0x95, 0x33, 0x25, 0x94, 0xaf, 0xb7, 0xf2, 0xc0, 0x08,
    0x60, 0x7f, 0x3f, 0xe6, 0x7e, 0x0a, 0x48, 0x79, 0x31, 0xe7, 0x5b, 0x0b, 0x02, 0x26, 0xae, 0x9b,
};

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
        std::string name, url, digest, state;
        long long sizeVal = 0;
        bool hasSize = false;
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
                else if (key == "digest") digest = value;
                else if (key == "state") state = value;
            } else if (json[pos] == '-' || (json[pos] >= '0' && json[pos] <= '9')) {
                long long number = 0;
                bool negative = json[pos] == '-';
                if (negative) ++pos;
                while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
                    number = number * 10 + (json[pos] - '0');
                    ++pos;
                }
                if (key == "size") {
                    sizeVal = negative ? 0 : number;
                    hasSize = true;
                }
            } else if (!skipJsonValue(json, pos)) {
                break;
            }
        }
        const bool uploaded = state.empty() || state == "uploaded";
        if (!name.empty() && !url.empty() && uploaded && isAllowedUpdateUrl(widen(url))) {
            std::string digestHex;
            if (digest.size() == 71 && lower(digest.substr(0, 7)) == "sha256:") {
                const std::string hex = lower(digest.substr(7));
                bool hexOk = true;
                for (char c : hex) {
                    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) { hexOk = false; break; }
                }
                if (hexOk) digestHex = hex;
            }
            if (name == "nightfall.exe") {
                info.exeUrl = url;
                info.exeDigest = digestHex;
                info.exeSize = hasSize && sizeVal > 0 ? static_cast<size_t>(sizeVal) : 0;
            } else if (name == "SHA256SUMS.txt") {
                info.sumsUrl = url;
            } else if (name == "SHA256SUMS.txt.sig") {
                info.sigUrl = url;
            } else if (name == "offsets.json") {
                info.offsetsUrl = url;
                info.offsetsDigest = digestHex;
                info.offsetsSize = hasSize && sizeVal > 0 ? static_cast<size_t>(sizeVal) : 0;
            }
        }
    }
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
    if (ok && written == data.size()) FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok || written != data.size()) {
        error = "cannot write " + toNarrow(path) + " (" + std::to_string(writeError) + ")";
        return false;
    }
    return true;
}

bool readFileBytes(const std::wstring& path, std::string& data, std::string& error, size_t maxBytes)
{
    data.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot read " + toNarrow(path) + " (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || static_cast<unsigned long long>(size.QuadPart) > maxBytes) {
        CloseHandle(file);
        error = "file too large or unreadable: " + toNarrow(path);
        return false;
    }
    data.resize(static_cast<size_t>(size.QuadPart));
    size_t done = 0;
    bool ok = true;
    while (done < data.size()) {
        const DWORD want = static_cast<DWORD>((data.size() - done) > 64 * 1024 ? 64 * 1024 : (data.size() - done));
        DWORD read = 0;
        if (!ReadFile(file, data.data() + done, want, &read, nullptr) || read == 0) {
            ok = false;
            break;
        }
        done += read;
    }
    CloseHandle(file);
    if (!ok || done != data.size()) {
        data.clear();
        error = "cannot read " + toNarrow(path);
        return false;
    }
    return true;
}

bool fileLooksLikeExe(const std::wstring& path)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char header[2]{};
    DWORD read = 0;
    const BOOL ok = ReadFile(file, header, 2, &read, nullptr);
    CloseHandle(file);
    return ok && read == 2 && header[0] == 'M' && header[1] == 'Z';
}

std::wstring exeDirFromPath(const std::wstring& exePath)
{
    const size_t slash = exePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return exePath.substr(0, slash + 1);
}

std::string releaseTagFromUrl(const std::wstring& url)
{
    if (!isAllowedUpdateUrl(url)) return {};
    const std::wstring rest = url.substr(8);
    const size_t slash = rest.find(L'/');
    if (slash == std::wstring::npos) return {};
    std::wstring host = lowerWide(rest.substr(0, slash));
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos) host = host.substr(0, colon);
    if (host != L"github.com") return {};
    std::wstring path = rest.substr(slash);
    const size_t cut = path.find_first_of(L"?#");
    if (cut != std::wstring::npos) path = path.substr(0, cut);
    const std::wstring prefix = L"/ezurinho/nightfall-fortnite/releases/tag/";
    if (path.rfind(prefix, 0) != 0) return {};
    const std::wstring tagWide = path.substr(prefix.size());
    if (tagWide.empty()) return {};
    for (wchar_t c : tagWide) {
        const bool ok = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9')
            || c == L'.' || c == L'_' || c == L'-';
        if (!ok) return {};
    }
    return toNarrow(tagWide);
}

std::string missingAssets(const UpdateInfo& info)
{
    std::string missing;
    if (info.exeUrl.empty()) missing += "nightfall.exe ";
    if (info.sumsUrl.empty()) missing += "SHA256SUMS.txt ";
    if (info.sigUrl.empty()) missing += "SHA256SUMS.txt.sig ";
    return trim(missing);
}

// 1.68: download SHA256SUMS.txt + its signature, check the signature, then
// download nightfall.exe and check its hash, GitHub digest and size. Any
// missing or bad piece stops the update (fail closed).
bool downloadVerified(const UpdateInfo& info, const HttpGetFn& httpGet, std::string& binary,
    std::string& expected, std::string& sumsText, std::string& message)
{
    if (info.exeUrl.empty()) {
        message = "release has no nightfall.exe asset";
        return false;
    }
    if (info.sumsUrl.empty()) {
        message = "release has no SHA256SUMS.txt asset";
        return false;
    }
    if (info.sigUrl.empty()) {
        message = "release has no SHA256SUMS.txt.sig asset";
        return false;
    }
    if (!isAllowedUpdateUrl(widen(info.exeUrl)) || !isAllowedUpdateUrl(widen(info.sumsUrl))
        || !isAllowedUpdateUrl(widen(info.sigUrl))
        || (!info.offsetsUrl.empty() && !isAllowedUpdateUrl(widen(info.offsetsUrl)))) {
        message = "blocked update URL";
        return false;
    }
    HttpReply reply;
    std::string error;
    if (!httpGet(widen(info.sumsUrl), reply, error, 256 * 1024)) {
        message = "SHA256SUMS.txt could not be downloaded" + (error.empty() ? std::string() : " (" + error + ")");
        return false;
    }
    sumsText = reply.body;
    if (!httpGet(widen(info.sigUrl), reply, error, 4 * 1024)) {
        message = "SHA256SUMS.txt.sig could not be downloaded" + (error.empty() ? std::string() : " (" + error + ")");
        return false;
    }
    if (!verifySumsSignature(sumsText, reply.body)) {
        message = "SHA256SUMS.txt signature is not valid";
        return false;
    }
    expected = checksumFor(sumsText, "nightfall.exe");
    if (expected.empty()) {
        message = "SHA256SUMS.txt has no line for nightfall.exe";
        return false;
    }
    if (info.exeSize > 32 * 1024 * 1024) {
        message = "nightfall.exe asset is too large";
        return false;
    }
    if (!httpGet(widen(info.exeUrl), reply, error, 32 * 1024 * 1024)) {
        message = "nightfall.exe download failed (" + error + ")";
        return false;
    }
    binary = reply.body;
    const std::string actual = sha256Hex(binary);
    if (actual.empty() || lower(actual) != expected) {
        message = "checksum mismatch: expected " + expected + ", got " + (actual.empty() ? "?" : actual);
        return false;
    }
    if (info.exeDigest.empty()) {
        if (!info.fallback) {
            message = "release asset has no sha256 digest";
            return false;
        }
    } else if (lower(info.exeDigest) != actual) {
        message = "GitHub digest mismatch: expected " + lower(info.exeDigest) + ", got " + actual;
        return false;
    }
    if (info.exeSize != 0 && binary.size() != info.exeSize) {
        message = "size mismatch: expected " + std::to_string(info.exeSize) + " bytes, got "
            + std::to_string(binary.size());
        return false;
    }
    if (binary.size() < 2 || binary[0] != 'M' || binary[1] != 'Z') {
        message = "the update is not a Windows executable (MZ header missing)";
        return false;
    }
    return true;
}

} // namespace

std::string sha256Hex(const std::string& data)
{
    std::vector<unsigned char> digest;
    if (!sha256Digest(data, digest)) return {};
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(digest.size() * 2);
    for (unsigned char b : digest) {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 0xF]);
    }
    return out;
}

std::string normalizeVersion(const std::string& tag)
{
    std::string text = trim(tag);
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.erase(0, 1);
    if (text.size() > 8 && lower(text.substr(0, 8)) == "release-") text.erase(0, 8);
    if (text.empty()) return {};
    bool prevDot = true;
    for (char c : text) {
        if (c == '.') {
            if (prevDot) return {};
            prevDot = true;
        } else if (c >= '0' && c <= '9') {
            prevDot = false;
        } else {
            return {};
        }
    }
    if (prevDot) return {};
    return text;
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
    info.sigUrl.clear();
    info.offsetsUrl.clear();
    info.exeDigest.clear();
    info.exeSize = 0;
    info.offsetsDigest.clear();
    info.offsetsSize = 0;
    info.notes.clear();
    info.available = false;
    info.checked = true;
    info.fallback = false;
    info.error.clear();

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
    if (info.latest.empty()) info.error = "release tag is not a version";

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
    bool draft = false, prerelease = false;
    findJsonBool(json, "draft", draft);
    findJsonBool(json, "prerelease", prerelease);
    if (draft) info.error = "release is a draft";
    else if (prerelease) info.error = "release is a pre-release";
    collectAssets(json, info);
    info.available = info.error.empty() && !info.latest.empty() && !info.exeUrl.empty()
        && !info.sumsUrl.empty() && !info.sigUrl.empty();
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

bool verifySumsSignatureWithKey(const std::string& sumsText, const std::string& sigHex,
    const unsigned char* publicKey, size_t publicKeyLen)
{
    if (!publicKey || publicKeyLen != 64) return false;
    const std::string clean = trim(sigHex);
    if (clean.size() != 128) return false;
    std::vector<unsigned char> sig;
    if (!hexToBytes(clean, sig) || sig.size() != 64) return false;
    std::vector<unsigned char> digest;
    if (!sha256Digest(sumsText, digest) || digest.size() != 32) return false;

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0) {
        BCRYPT_ECCKEY_BLOB header{};
        header.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
        header.cbKey = 32;
        std::vector<unsigned char> blob(sizeof(header) + 64);
        std::memcpy(blob.data(), &header, sizeof(header));
        std::memcpy(blob.data() + sizeof(header), publicKey, 64);
        if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(),
                static_cast<ULONG>(blob.size()), 0) >= 0) {
            ok = BCryptVerifySignature(key, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                sig.data(), static_cast<ULONG>(sig.size()), 0) >= 0;
            BCryptDestroyKey(key);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

bool verifySumsSignature(const std::string& sumsText, const std::string& sigHex)
{
    return verifySumsSignatureWithKey(sumsText, sigHex, kUpdatePublicKey, sizeof(kUpdatePublicKey));
}

bool isAllowedUpdateUrl(const std::wstring& url)
{
    if (!isHttpsUrl(url)) return false;
    const std::wstring rest = url.substr(8);
    const size_t end = rest.find_first_of(L"/?#");
    std::wstring host = lowerWide(end == std::wstring::npos ? rest : rest.substr(0, end));
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos) host = host.substr(0, colon);
    if (host == L"github.com" || host == L"api.github.com") return true;
    const std::wstring suffix = L".githubusercontent.com";
    if (host.size() > suffix.size() && host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0)
        return true;
    return false;
}

bool resolveRedirectTarget(const std::wstring& baseUrl, const std::wstring& location, std::wstring& out)
{
    return resolveRedirectWith(baseUrl, location, true, out);
}

std::wstring updateStatePath(const std::wstring& exePath)
{
    return exePath + L".state";
}

std::string parseStateVersion(const std::string& text)
{
    std::string line = trim(text);
    if (line.rfind("highest=", 0) == 0) line = line.substr(8);
    return normalizeVersion(line);
}

std::string readHighestVersion(const std::wstring& exePath)
{
    if (exePath.empty()) return {};
    std::string data, error;
    if (!readFileBytes(updateStatePath(exePath), data, error, 4096)) return {};
    return parseStateVersion(data);
}

bool writeHighestVersion(const std::wstring& exePath, const std::string& version, std::string& error)
{
    const std::string normalized = normalizeVersion(version);
    if (normalized.empty()) {
        error = "bad version";
        return false;
    }
    const std::string existing = readHighestVersion(exePath);
    const std::string highest = isNewerVersion(existing, normalized) ? existing : normalized;
    const std::wstring statePath = updateStatePath(exePath);
    const std::wstring tempPath = statePath + L".tmp";
    if (!writeFileBytes(tempPath, "highest=" + highest + "\n", error)) return false;
    if (!MoveFileExW(tempPath.c_str(), statePath.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "cannot save update state (" + std::to_string(GetLastError()) + ")";
        DeleteFileW(tempPath.c_str());
        return false;
    }
    return true;
}

UpdateInfo checkForUpdateWith(const HttpGetFn& httpGet, const std::string& currentVersion, const std::wstring& exePath)
{
    UpdateInfo info;
    info.current = currentVersion;
    const std::string highest = readHighestVersion(exePath);
    const std::string effective = isNewerVersion(highest, currentVersion) ? highest : currentVersion;

    const std::wstring apiUrl = L"https://api.github.com/repos/ezurinho/nightfall-fortnite/releases/latest";
    HttpReply reply;
    std::string apiError;
    if (httpGet(apiUrl, reply, apiError, 4 * 1024 * 1024)) {
        if (parseLatestRelease(reply.body, info)) {
            info.current = currentVersion;
            if (!info.error.empty()) return info;
            const bool newer = isNewerVersion(info.latest, effective);
            if (!newer) {
                if (isNewerVersion(effective, info.latest))
                    info.error = "release " + info.tag + " is older than installed " + effective;
                info.available = false;
                return info;
            }
            const std::string missing = missingAssets(info);
            if (!missing.empty()) {
                info.error = "release " + info.tag + " is missing " + missing;
                info.available = false;
                return info;
            }
            if (info.exeDigest.empty()) {
                info.error = "release " + info.tag + " has no sha256 digest";
                info.available = false;
                return info;
            }
            info.available = true;
            return info;
        }
        apiError = "release feed had no tag_name";
    }

    // 1.68: API failed (rate limit, offline, bad JSON). Follow the public
    // releases/latest redirect instead and build the asset URLs from the tag.
    const std::wstring latestPage = L"https://github.com/ezurinho/nightfall-fortnite/releases/latest";
    HttpReply page;
    std::string pageError;
    if (!httpGet(latestPage, page, pageError, 1024 * 1024)) {
        info.checked = false;
        info.error = "check failed (" + apiError + "); fallback failed (" + pageError + ")";
        return info;
    }
    const std::string tag = releaseTagFromUrl(page.finalUrl);
    if (tag.empty()) {
        info.checked = false;
        info.error = "release redirect had no tag";
        return info;
    }
    info.tag = tag;
    info.latest = normalizeVersion(tag);
    info.fallback = true;
    info.checked = true;
    if (info.latest.empty()) {
        info.error = "release tag is not a version";
        return info;
    }
    const std::wstring base = L"https://github.com/ezurinho/nightfall-fortnite/releases/download/" + widen(tag);
    info.exeUrl = toNarrow(base + L"/nightfall.exe");
    info.sumsUrl = toNarrow(base + L"/SHA256SUMS.txt");
    info.sigUrl = toNarrow(base + L"/SHA256SUMS.txt.sig");
    info.offsetsUrl = toNarrow(base + L"/offsets.json");
    const bool newer = isNewerVersion(info.latest, effective);
    if (newer) {
        info.available = true;
    } else if (isNewerVersion(effective, info.latest)) {
        info.error = "release " + info.tag + " is older than installed " + effective;
        info.available = false;
    }
    return info;
}

bool verifyUpdateWith(const UpdateInfo& info, const HttpGetFn& httpGet, std::string& message)
{
    if (!info.checked) {
        message = "update check failed: " + info.error;
        return false;
    }
    std::string binary, expected, sumsText;
    if (!downloadVerified(info, httpGet, binary, expected, sumsText, message)) return false;
    message = "verified " + (info.latest.empty() ? std::string("latest") : info.latest)
        + " (" + std::to_string(binary.size()) + " bytes, sha256 " + expected.substr(0, 12) + "...)";
    return true;
}

bool applyUpdateWith(const UpdateInfo& info, const HttpGetFn& httpGet, const std::wstring& exePath,
    std::string& message)
{
    if (!info.checked) {
        message = "update check failed: " + info.error;
        return false;
    }
    const std::string current = info.current.empty() ? std::string(versionString()) : info.current;
    const std::string highest = readHighestVersion(exePath);
    const std::string effective = isNewerVersion(highest, current) ? highest : current;
    if (info.latest.empty()) {
        message = "already up to date (" + effective + ")";
        return true;
    }
    if (!isNewerVersion(info.latest, effective)) {
        if (isNewerVersion(effective, info.latest)) {
            message = "refusing downgrade: " + info.latest + " is older than " + effective;
            return false;
        }
        message = "already up to date (" + effective + ")";
        return true;
    }
    std::string binary, expected, sumsText;
    if (!downloadVerified(info, httpGet, binary, expected, sumsText, message)) return false;

    const std::wstring oldPath = exePath + L".old";
    const std::wstring newPath = exePath + L".new";
    const std::wstring tmpPath = exePath + L".new.tmp";
    std::string error;
    if (!writeFileBytes(tmpPath, binary, error)) {
        message = error;
        return false;
    }
    // Re-read the staged file from disk and check it again before the swap.
    std::string staged;
    if (!readFileBytes(tmpPath, staged, error, 32 * 1024 * 1024)) {
        DeleteFileW(tmpPath.c_str());
        message = error;
        return false;
    }
    if (staged.size() != binary.size() || staged.size() < 2 || staged[0] != 'M' || staged[1] != 'Z') {
        DeleteFileW(tmpPath.c_str());
        message = "the staged update is not a Windows executable (MZ header missing)";
        return false;
    }
    const std::string stagedDigest = sha256Hex(staged);
    if (stagedDigest.empty() || lower(stagedDigest) != expected) {
        DeleteFileW(tmpPath.c_str());
        message = "the staged update no longer matches its checksum; re-run the update";
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), newPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        message = "cannot stage the new exe (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!readFileBytes(newPath, staged, error, 32 * 1024 * 1024)
        || staged.size() != binary.size() || staged.size() < 2 || staged[0] != 'M' || staged[1] != 'Z'
        || lower(sha256Hex(staged)) != expected) {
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
    message = "updated " + current + " -> " + info.latest + ", previous exe kept as nightfall.exe.old";

    std::string stateError;
    if (!writeHighestVersion(exePath, info.latest, stateError)) {
        message += ", update state not saved (" + stateError + ")";
    }

    // Offsets are shipped with the release; refresh them too when they verify.
    if (!info.offsetsUrl.empty()) {
        const std::string expectedOffsets = checksumFor(sumsText, "offsets.json");
        if (!expectedOffsets.empty()) {
            HttpReply offsetsReply;
            std::string offsetsError;
            bool refreshed = false;
            if (!httpGet(widen(info.offsetsUrl), offsetsReply, offsetsError, 512 * 1024)) {
                message += ", offsets.json refresh failed (" + offsetsError + ")";
            } else {
                const std::string offsetsText = offsetsReply.body;
                const std::string actualOffsets = sha256Hex(offsetsText);
                bool offsetsOk = !actualOffsets.empty() && lower(actualOffsets) == expectedOffsets;
                if (offsetsOk && !info.offsetsDigest.empty() && lower(info.offsetsDigest) != actualOffsets)
                    offsetsOk = false;
                if (offsetsOk && info.offsetsSize != 0 && offsetsText.size() != info.offsetsSize)
                    offsetsOk = false;
                if (!offsetsOk) {
                    message += ", offsets.json refresh failed (checksum mismatch)";
                } else {
                    // 1.66: wide path (exeDir is UTF-8, CreateFileA broke on
                    // non-ASCII folders), atomic temp+replace, failures reported.
                    const std::wstring offsetsPath = exeDirFromPath(exePath) + L"offsets.json";
                    const std::wstring tempPath = offsetsPath + L".tmp";
                    if (writeFileBytes(tempPath, offsetsText, offsetsError)
                        && MoveFileExW(tempPath.c_str(), offsetsPath.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                        message += ", offsets.json refreshed";
                        refreshed = true;
                    } else {
                        if (offsetsError.empty())
                            offsetsError = "cannot replace offsets.json (" + std::to_string(GetLastError()) + ")";
                        DeleteFileW(tempPath.c_str());
                        message += ", offsets.json refresh failed (" + offsetsError + ")";
                    }
                }
            }
            (void)refreshed;
        }
    }
    return true;
}

bool fetchText(const std::wstring& url, std::string& body, std::string& error)
{
    HttpReply reply;
    if (!winHttpGetImpl(url, reply, error, 1024 * 1024, false)) return false;
    body = reply.body;
    return true;
}

namespace {
std::mutex gUpdateMtx;
UpdateInfo gUpdateInfo;
bool gUpdateChecked = false;
bool gUpdateRunning = false;
bool gUpdateEverStarted = false;
bool gUpdateAutoTried = false;
bool gUpdateRestart = false;
std::string gUpdateAppliedMessage;
long long gLastCheckAt = 0;
long long gLastFocusAt = 0;

void startWorkerLocked()
{
    gUpdateRunning = true;
    gUpdateEverStarted = true;
    if (!gUpdateRestart) gUpdateAppliedMessage.clear();
    std::thread([]() {
        UpdateInfo info = checkForUpdate();
        bool shouldTry = false;
        {
            std::lock_guard<std::mutex> lock(gUpdateMtx);
            shouldTry = shouldAutoApply(gSet.autoUpdate.load(), info.checked, info.available, gUpdateAutoTried);
            if (shouldTry) gUpdateAutoTried = true;
        }
        bool restart = false;
        std::string appliedMessage;
        if (shouldTry) {
            wchar_t module[MAX_PATH]{};
            if (GetModuleFileNameW(nullptr, module, MAX_PATH)) {
                std::string msg;
                if (applyUpdateWith(info, winHttpDownloadReply, std::wstring(module), msg)) {
                    if (msg.find("updated") != std::string::npos) {
                        restart = true;
                        appliedMessage = msg;
                        info.available = false;
                    }
                } else {
                    appliedMessage = msg;
                }
            } else {
                appliedMessage = "cannot locate the running exe";
            }
        }
        std::lock_guard<std::mutex> lock(gUpdateMtx);
        gUpdateInfo = info;
        gUpdateChecked = true;
        gUpdateRunning = false;
        gLastCheckAt = static_cast<long long>(std::time(nullptr));
        if (restart) {
            gUpdateRestart = true;
            gUpdateAppliedMessage = appliedMessage;
        } else if (!appliedMessage.empty()) {
            gUpdateAppliedMessage = appliedMessage;
        }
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
    gUpdateRestart = false;
    gUpdateAppliedMessage.clear();
    gUpdateAutoTried = false;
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
    view.available = gUpdateInfo.checked && gUpdateInfo.available && !gUpdateRestart;
    view.latest = gUpdateInfo.latest;
    view.current = gUpdateInfo.current;
    view.error = gUpdateInfo.error;
    view.changelog = nf::updateChangelogShort(gUpdateInfo.notes);
    view.restarting = gUpdateRestart;
    view.message = gUpdateAppliedMessage;
    return view;
}

std::string applyAvailableUpdate()
{
    UpdateInfo info;
    {
        std::lock_guard<std::mutex> lock(gUpdateMtx);
        if (gUpdateRunning) return "update already in progress";
        info = gUpdateInfo;
    }
    std::string message;
    const bool ok = applyUpdate(info, message);
    if (ok && message.find("updated") != std::string::npos) {
        std::lock_guard<std::mutex> lock(gUpdateMtx);
        gUpdateRestart = true;
        gUpdateAppliedMessage = message;
        gUpdateInfo.available = false;
        return message + " - restarting nightfall " + info.latest;
    }
    {
        std::lock_guard<std::mutex> lock(gUpdateMtx);
        gUpdateAppliedMessage = message;
    }
    return message;
}

bool updateRestartRequested()
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    return gUpdateRestart;
}

std::string updateAppliedMessage()
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    return gUpdateAppliedMessage;
}

void clearUpdateRestart()
{
    std::lock_guard<std::mutex> lock(gUpdateMtx);
    gUpdateRestart = false;
    gUpdateAppliedMessage.clear();
}

UpdateInfo checkForUpdate()
{
    wchar_t module[MAX_PATH]{};
    std::wstring exePath;
    if (GetModuleFileNameW(nullptr, module, MAX_PATH)) exePath = module;
    return checkForUpdateWith(winHttpGetUpdate, versionString(), exePath);
}

bool verifyUpdate(const UpdateInfo& info, std::string& message)
{
    return verifyUpdateWith(info, winHttpDownloadReply, message);
}

bool applyUpdate(const UpdateInfo& info, std::string& message)
{
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) {
        message = "cannot locate the running exe";
        return false;
    }
    return applyUpdateWith(info, winHttpDownloadReply, std::wstring(module), message);
}

// 1.63: interrupted-swap recovery, called once at startup.
// 1.68: when the exe is healthy, clean stale .new/.old/.tmp leftovers.
void recoverInterruptedUpdateAt(const std::wstring& exePath)
{
    const std::wstring newPath = exePath + L".new";
    const std::wstring oldPath = exePath + L".old";
    const std::wstring tmpPath = exePath + L".new.tmp";
    const std::wstring stateTmp = updateStatePath(exePath) + L".tmp";
    const auto exists = [](const std::wstring& path) {
        DWORD attrs = GetFileAttributesW(path.c_str());
        return attrs != INVALID_FILE_ATTRIBUTES;
    };
    const bool exeExists = exists(exePath);
    bool newExists = exists(newPath);
    const bool oldExists = exists(oldPath);
    if (!exeExists && newExists && !fileLooksLikeExe(newPath)) {
        DeleteFileW(newPath.c_str());
        newExists = false;
    }
    switch (recoveryPlan(exeExists, newExists, oldExists)) {
        case RecoveryPlan::RestoreNew:
            MoveFileExW(newPath.c_str(), exePath.c_str(), MOVEFILE_REPLACE_EXISTING);
            DeleteFileW(oldPath.c_str());
            break;
        case RecoveryPlan::RestoreOld:
            MoveFileExW(oldPath.c_str(), exePath.c_str(), MOVEFILE_REPLACE_EXISTING);
            DeleteFileW(newPath.c_str());
            break;
        case RecoveryPlan::Nothing:
            if (exeExists) {
                if (newExists) DeleteFileW(newPath.c_str());
                if (oldExists) DeleteFileW(oldPath.c_str());
            }
            break;
    }
    DeleteFileW(tmpPath.c_str());
    DeleteFileW(stateTmp.c_str());
}

void recoverInterruptedUpdate()
{
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) return;
    recoverInterruptedUpdateAt(std::wstring(module));
}

} // namespace app
