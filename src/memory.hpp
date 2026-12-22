#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <tlhelp32.h>

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace wraith {

// Read-only unless write() is used. Every read validates the pointer and the
// transfer size so a bad chain produces no stale data.
class Process {
public:
    Process() = default;
    ~Process() { detach(); }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    // Finds the first live process that has the given module loaded.
    bool attach(const wchar_t* moduleName)
    {
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return false;

        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        bool found = false;

        if (Process32FirstW(snap, &pe)) {
            do {
                if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4) continue;
                if (!moduleLoaded(pe.th32ProcessID, moduleName)) continue;
                if (!open(pe.th32ProcessID)) continue;
                if (!resolveModule(moduleName)) { close(); continue; }
                found = true;
                break;
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return found;
    }

    // Attaches to an explicit pid and resolves that process's main module. Used
    // by the fixture tests and by anything that already knows the target.
    bool attachPid(DWORD pid)
    {
        if (!pid) return false;
        if (!open(pid)) return false;
        if (!resolveMainModule()) { close(); return false; }
        return true;
    }

    void detach() { close(); }

    // Escalates to a writable handle on demand. Returns false if the open fails.
    bool enableWrite()
    {
        if (writable_) return true;
        if (!pid_) return false;
        const HANDLE h = OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE
                | PROCESS_VM_OPERATION | SYNCHRONIZE,
            FALSE, pid_);
        if (!h) return false;
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = h;
        writable_ = true;
        return true;
    }

    bool writable() const { return writable_; }

    bool alive() const
    {
        return handle_ && handle_ != INVALID_HANDLE_VALUE && WaitForSingleObject(handle_, 0) == WAIT_TIMEOUT;
    }

    DWORD pid() const { return pid_; }
    uintptr_t base() const { return base_; }
    size_t size() const { return size_; }
    std::wstring moduleName() const { return moduleName_; }

    static bool plausible(uintptr_t ptr)
    {
        return ptr >= 0x10000ull && ptr <= 0x00007FFFFFFEFFFFull && (ptr & 7) == 0;
    }

    bool read(uintptr_t address, void* buffer, size_t bytes) const
    {
        if (!handle_ || address == 0 || bytes == 0 || bytes > 0x1000000) return false;
        SIZE_T got = 0;
        return ReadProcessMemory(handle_, reinterpret_cast<const void*>(address), buffer, bytes, &got)
            && got == bytes;
    }

    template <typename T>
    bool readT(uintptr_t address, T& out) const
    {
        return read(address, &out, sizeof(T));
    }

    template <typename T>
    T readOr(uintptr_t address, T fallback) const
    {
        T value{};
        return readT(address, value) ? value : fallback;
    }

    bool write(uintptr_t address, const void* buffer, size_t bytes) const
    {
        if (!handle_ || !writable_ || address == 0 || bytes == 0 || bytes > 0x1000000) return false;
        SIZE_T done = 0;
        return WriteProcessMemory(handle_, reinterpret_cast<void*>(address), buffer, bytes, &done)
            && done == bytes;
    }

    template <typename T>
    bool writeT(uintptr_t address, const T& value) const
    {
        return write(address, &value, sizeof(T));
    }

    // Full image of the main module, read in chunks: a single 120 MB transfer
    // fails on modules with uncommitted pages, per-chunk failures just zero-fill.
    std::vector<uint8_t> readImage(size_t cap = 320u * 1024u * 1024u) const
    {
        std::vector<uint8_t> out;
        if (!handle_ || !base_ || !size_ || size_ > cap) return out;

        constexpr size_t chunk = 1u << 20;
        out.assign(size_, 0);

        size_t readTotal = 0;
        for (size_t off = 0; off < size_; off += chunk) {
            const size_t bytes = (size_ - off) < chunk ? (size_ - off) : chunk;
            SIZE_T got = 0;
            if (ReadProcessMemory(handle_, reinterpret_cast<const void*>(base_ + off),
                    out.data() + off, bytes, &got) && got > 0) {
                readTotal += got;
            }
        }
        if (readTotal < size_ / 2) out.clear();
        return out;
    }

private:
    void close()
    {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = nullptr;
        writable_ = false;
        pid_ = 0;
        base_ = 0;
        size_ = 0;
    }

    // Read-only by default: VM_WRITE is only requested when a patch is about to
    // be applied, so an idle run never holds a writable handle.
    bool open(DWORD pid)
    {
        // Minimal rights: read memory, a limited query right and SYNCHRONIZE
        // for alive() — no debug privilege is requested or enabled.
        const HANDLE h = OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
        if (!h) return false;
        // 1.66: close the previous handle before replacing it so re-attaching
        // (full-auto loop after a game relaunch) never leaks a handle.
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = h;
        pid_ = pid;
        writable_ = false;
        return true;
    }

    static bool moduleLoaded(DWORD pid, const wchar_t* moduleName)
    {
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snap == INVALID_HANDLE_VALUE) return false;

        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        bool found = false;
        if (Module32FirstW(snap, &me)) {
            do {
                if (_wcsicmp(me.szModule, moduleName) == 0) { found = true; break; }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
        return found;
    }

    // First entry of the module snapshot is always the process image itself.
    bool resolveMainModule()
    {
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
        if (snap == INVALID_HANDLE_VALUE) return false;

        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        bool found = false;
        if (Module32FirstW(snap, &me)) {
            base_ = reinterpret_cast<uintptr_t>(me.modBaseAddr);
            size_ = static_cast<size_t>(me.modBaseSize);
            moduleName_ = me.szModule;
            found = base_ != 0 && size_ != 0;
        }
        CloseHandle(snap);
        return found;
    }

    bool resolveModule(const wchar_t* moduleName)
    {
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
        if (snap == INVALID_HANDLE_VALUE) return false;

        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        bool found = false;
        if (Module32FirstW(snap, &me)) {
            do {
                if (_wcsicmp(me.szModule, moduleName) != 0) continue;
                base_ = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                size_ = static_cast<size_t>(me.modBaseSize);
                moduleName_ = me.szModule;
                found = true;
                break;
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
        return found;
    }

    HANDLE handle_ = nullptr;
    bool writable_ = false;
    DWORD  pid_ = 0;
    uintptr_t base_ = 0;
    size_t size_ = 0;
    std::wstring moduleName_;
};

inline int hexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// "42 89 7C C2 20" / "48 8B ?? ??" -> byte mask scan, every match returned.
inline std::vector<size_t> findPattern(const std::vector<uint8_t>& image, const std::string& pattern)
{
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;

    size_t i = 0;
    while (i < pattern.size()) {
        while (i < pattern.size() && pattern[i] == ' ') ++i;
        if (i >= pattern.size()) break;
        if (pattern[i] == '?') {
            bytes.push_back(0);
            mask.push_back(0);
            ++i;
            while (i < pattern.size() && pattern[i] != ' ') ++i;
            continue;
        }
        const int h = hexNibble(pattern[i]);
        const int l = (i + 1 < pattern.size()) ? hexNibble(pattern[i + 1]) : -1;
        if (h < 0 || l < 0) break;
        bytes.push_back(static_cast<uint8_t>((h << 4) | l));
        mask.push_back(0xFF);
        i += 2;
        while (i < pattern.size() && pattern[i] == ' ') ++i;
    }

    std::vector<size_t> hits;
    if (bytes.empty() || bytes.size() > image.size()) return hits;

    const size_t last = image.size() - bytes.size();
    if (!mask[0]) {
        for (size_t off = 0; off <= last; ++off) {
            bool ok = true;
            for (size_t k = 0; k < bytes.size(); ++k) {
                if (mask[k] && image[off + k] != bytes[k]) { ok = false; break; }
            }
            if (ok) hits.push_back(off);
        }
        return hits;
    }

    // First byte is concrete, so memchr carries the scan: a 120 MB module with a
    // 40 byte window is otherwise tens of billions of comparisons.
    const uint8_t* cursor = image.data();
    size_t remaining = image.size();
    while (remaining >= bytes.size()) {
        const void* found = std::memchr(cursor, bytes[0], remaining - bytes.size() + 1);
        if (!found) break;
        const size_t off = static_cast<size_t>(static_cast<const uint8_t*>(found) - image.data());
        bool ok = true;
        for (size_t k = 1; k < bytes.size(); ++k) {
            if (mask[k] && image[off + k] != bytes[k]) { ok = false; break; }
        }
        if (ok) hits.push_back(off);
        cursor = static_cast<const uint8_t*>(found) + 1;
        remaining = image.size() - (off + 1);
    }
    return hits;
}

// Hex string -> bytes, used for the patch table verification.
inline std::vector<uint8_t> parseBytes(const std::string& text)
{
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ') ++i;
        if (i + 1 >= text.size()) break;
        const int h = hexNibble(text[i]);
        const int l = hexNibble(text[i + 1]);
        if (h < 0 || l < 0) break;
        out.push_back(static_cast<uint8_t>((h << 4) | l));
        i += 2;
    }
    return out;
}

} // namespace wraith
