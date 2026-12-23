#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nf {

// 1.77: FName pool layout and decode constants for Fortnite 44.10.
// Source: Vespra public SDK API (fname decode, build ++Fortnite+Release-44.10-CL-61568780).
struct FNameParams {
    uintptr_t pool = 0;
    uintptr_t chunkOff = 0x10;
    uintptr_t entryStride = 2;
    uintptr_t hdrShift = 0;
    uintptr_t hdrMask = 0x3FF;
    uintptr_t hdrXor = 0x5F;
    uintptr_t wideBit = 15;
    uintptr_t numberedIdOff = 2;
    uintptr_t numberedNumOff = 6;
    uintptr_t numberedSize = 0xA;
    uintptr_t indexFallback = 0xC67C4A66;
};

inline uint32_t rol8(uint32_t v) { return (v << 8) | (v >> 24); }
inline uint32_t ror8(uint32_t v) { return (v >> 8) | (v << 24); }

// Raw FName index stored in UObject::NamePrivate -> pool index.
inline uint32_t fnameIndexFromRaw(uint32_t raw, uint32_t fallback = 0xC67C4A66)
{
    if (raw == 0) return 0;
    uint32_t v = raw;
    v += 0xFFFFFFFFu;
    v ^= 0x8C1E2Du;
    v = rol8(v);
    v ^= 0xA3D73374u;
    v *= 0x943B21CFu;
    v += 1u;
    return v ? v : fallback;
}

// Encoded number in a numbered FName entry -> 1-based number.
inline uint32_t fnameNumberFromRaw(uint32_t raw)
{
    if (raw == 0) return 0;
    uint32_t v = raw;
    v += 0xFFFFFFFFu;
    v ^= 0x8C1E2Du;
    v = rol8(v);
    v ^= 0x63FF6FCAu;
    v *= 0x943B21CFu;
    v += 1u;
    return v;
}

inline uint32_t fnameEntryLen(uint16_t hdr, const FNameParams& p)
{
    return (static_cast<uint32_t>(hdr >> p.hdrShift) & static_cast<uint32_t>(p.hdrMask))
        ^ static_cast<uint32_t>(p.hdrXor);
}

inline bool fnameEntryWide(uint16_t hdr, const FNameParams& p)
{
    return ((static_cast<uint32_t>(hdr) >> p.wideBit) & 1u) != 0;
}

inline bool fnameEntryNumbered(uint16_t hdr, const FNameParams& p)
{
    return (static_cast<uint32_t>(hdr >> p.hdrShift) & static_cast<uint32_t>(p.hdrMask))
        == static_cast<uint32_t>(p.hdrXor);
}

// Decrypts the character bytes of one FName entry (header already stripped).
inline bool fnameDecodeChars(const uint8_t* src, uint32_t len, bool wide, std::string& out)
{
    out.clear();
    if (!src || len == 0 || len > 1024) return false;
    const uint32_t n = wide ? len * 2u : len;
    const uint32_t t0 = (len * 0x2164u) + 0x15AB9Du;
    uint32_t s = (t0 >> 13) ^ t0;
    uint8_t prev = static_cast<uint8_t>(s * 0xB7E15163u);
    std::vector<uint8_t> text(n);
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t c = src[i];
        const uint8_t t1 = static_cast<uint8_t>(static_cast<uint8_t>(c - prev) ^ 0x4Au);
        const uint32_t t2 = (s * 0x2164u) + 0x15AB9Du;
        const uint8_t rot = static_cast<uint8_t>((t1 << 4) | (t1 >> 4));
        text[i] = static_cast<uint8_t>(static_cast<uint8_t>(rot ^ static_cast<uint8_t>(s)) * 0x7Fu);
        s = t2 ^ (t2 >> 13);
        prev = c;
    }
    if (wide) {
        std::vector<uint16_t> chars;
        chars.reserve(len);
        for (uint32_t i = 0; i < len; ++i) {
            const uint16_t ch = static_cast<uint16_t>(text[2 * i] | (text[2 * i + 1] << 8));
            if (!ch) break;
            chars.push_back(ch);
        }
        for (uint16_t c : chars) {
            if (c >= 32 && c < 127) out.push_back(static_cast<char>(c));
            else if (c >= 0x80 && c <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (c >> 6)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            } else if (c > 0x7FF) {
                out.push_back(static_cast<char>(0xE0 | (c >> 12)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
        }
    } else {
        out.reserve(len);
        for (uint32_t i = 0; i < len; ++i) {
            const uint8_t ch = text[i];
            if (!ch) break;
            out.push_back(static_cast<char>(ch));
        }
    }
    return !out.empty();
}

// Decodes one plain (non-numbered) FName entry: header + characters.
inline bool fnameDecodeEntry(const uint8_t* entry, size_t n, const FNameParams& p, std::string& out)
{
    out.clear();
    if (!entry || n < 2) return false;
    const uint16_t hdr = static_cast<uint16_t>(entry[0] | (entry[1] << 8));
    if (fnameEntryNumbered(hdr, p)) return false;
    const bool wide = fnameEntryWide(hdr, p);
    const uint32_t len = fnameEntryLen(hdr, p);
    if (len == 0 || len > 1024) return false;
    const size_t need = 2 + (wide ? 2u : 1u) * static_cast<size_t>(len);
    if (n < need) return false;
    return fnameDecodeChars(entry + 2, len, wide, out);
}

} // namespace nf
