#pragma once

// 1.24: portable profile share blob — gzip (RFC 1952) + base64, header-only and
// pure so tests.cpp covers the codec without a clipboard or file system.
//
// The encoder emits stored (uncompressed) DEFLATE blocks: the result is a valid
// gzip stream any tool can gunzip, with zero third-party dependencies. The
// decoder below is a full inflate (stored / fixed / dynamic Huffman), so blobs
// produced by real gzip implementations decode as well. Blobs are wrapped in a
// short "NF1:" prefix so a paste handler can reject unrelated clipboard text
// before any decoding work happens.

#include <cmath>
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace nf::profile {

// ---- base64 (standard alphabet, padded; decode skips whitespace) ------------

inline const char* const kBase64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline std::string base64Encode(const std::string& raw)
{
    std::string out;
    out.reserve((raw.size() + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < raw.size()) {
        const uint32_t v = (static_cast<unsigned char>(raw[i]) << 16)
            | (static_cast<unsigned char>(raw[i + 1]) << 8)
            | static_cast<unsigned char>(raw[i + 2]);
        out += kBase64Alphabet[(v >> 18) & 63];
        out += kBase64Alphabet[(v >> 12) & 63];
        out += kBase64Alphabet[(v >> 6) & 63];
        out += kBase64Alphabet[v & 63];
        i += 3;
    }
    if (i + 1 == raw.size()) {
        const uint32_t v = static_cast<unsigned char>(raw[i]) << 16;
        out += kBase64Alphabet[(v >> 18) & 63];
        out += kBase64Alphabet[(v >> 12) & 63];
        out += "==";
    } else if (i + 2 == raw.size()) {
        const uint32_t v = (static_cast<unsigned char>(raw[i]) << 16)
            | (static_cast<unsigned char>(raw[i + 1]) << 8);
        out += kBase64Alphabet[(v >> 18) & 63];
        out += kBase64Alphabet[(v >> 12) & 63];
        out += kBase64Alphabet[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

inline bool base64Decode(const std::string& text, std::string& out)
{
    out.clear();
    int accum = 0, bits = 0;
    for (const char c : text) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        if (c == '=') break;
        const char* at = std::strchr(kBase64Alphabet, c);
        if (!at || c == '\0') return false; // strchr never returns the terminator; kept for clarity
        accum = ((accum << 6) | static_cast<int>(at - kBase64Alphabet)) & 0xFFFFFF;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((accum >> bits) & 0xFF));
        }
    }
    return true;
}

// ---- crc32 (IEEE, reflected, poly 0xEDB88320) — the gzip trailer checksum ---

inline uint32_t crc32(const void* data, size_t len)
{
    static uint32_t table[256];
    static bool tableReady = false;
    if (!tableReady) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[n] = c;
        }
        tableReady = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

// ---- inflate (DEFLATE, RFC 1951) --------------------------------------------

namespace detail {

constexpr int kMaxBits = 15;

struct Huff {
    uint16_t count[kMaxBits + 1]{};
    uint16_t symbol[288 + 32]{};
};

// Canonical Huffman: lengths -> symbols sorted by (length, symbol). Same
// construction as the classic puff reference decoder.
inline int huffBuild(Huff& h, const uint8_t* lengths, int n)
{
    for (int i = 0; i <= kMaxBits; ++i) h.count[i] = 0;
    for (int i = 0; i < n; ++i) {
        if (lengths[i] > kMaxBits) return -1;
        ++h.count[lengths[i]];
    }
    if (h.count[0] == n) return 0; // empty (all lengths zero) is valid
    // Leftify: no code may be over-subscribed; check with the Kraft sum.
    int left = 1;
    for (int len = 1; len <= kMaxBits; ++len) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) return left;
    }
    uint16_t offs[kMaxBits + 1]{};
    for (int len = 1; len < kMaxBits; ++len) offs[len + 1] = offs[len] + h.count[len];
    for (int i = 0; i < n; ++i)
        if (lengths[i]) h.symbol[offs[lengths[i]]++] = static_cast<uint16_t>(i);
    return left;
}

struct BitReader {
    const uint8_t* in = nullptr;
    size_t inLen = 0;
    size_t inPos = 0;
    int bitbuf = 0;
    int bitcnt = 0;

    int bits(int need)
    {
        long long val = bitbuf;
        while (bitcnt < need) {
            if (inPos >= inLen) return -1;
            val |= static_cast<long long>(in[inPos++]) << bitcnt;
            bitcnt += 8;
        }
        bitbuf = static_cast<int>(val >> need);
        bitcnt -= need;
        return static_cast<int>(val & ((1LL << need) - 1));
    }

    void alignByte() { bitbuf = 0; bitcnt = 0; }
};

inline int huffDecode(BitReader& br, const Huff& h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
        const int bit = br.bits(1);
        if (bit < 0) return -1;
        code |= bit;
        const int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -10;
}

constexpr uint16_t kLenBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
constexpr uint8_t kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
constexpr uint16_t kDistBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
constexpr uint8_t kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

inline int codes(BitReader& br, const Huff& lit, const Huff& dist, std::string& out, size_t maxOut)
{
    for (;;) {
        int sym = huffDecode(br, lit);
        if (sym < 0) return sym;
        if (sym < 256) {
            if (out.size() >= maxOut) return -5;
            out.push_back(static_cast<char>(sym));
        } else if (sym == 256) {
            return 0; // end of block
        } else {
            sym -= 257;
            if (sym >= 29) return -10;
            const int lenBits = kLenExtra[sym];
            const int eb = lenBits ? br.bits(lenBits) : 0;
            if (eb < 0) return eb;
            const size_t len = kLenBase[sym] + static_cast<size_t>(eb);
            const int dsym = huffDecode(br, dist);
            if (dsym < 0 || dsym >= 30) return -10;
            const int db = kDistExtra[dsym] ? br.bits(kDistExtra[dsym]) : 0;
            if (db < 0) return db;
            const size_t d = kDistBase[dsym] + static_cast<size_t>(db);
            if (d > out.size() || out.size() + len > maxOut) return -5;
            for (size_t i = 0; i < len; ++i) out.push_back(out[out.size() - d]);
        }
    }
}

inline int stored(BitReader& br, std::string& out, size_t maxOut)
{
    br.alignByte();
    if (br.inPos + 4 > br.inLen) return -2;
    const int len = br.in[br.inPos] | (br.in[br.inPos + 1] << 8);
    const int nlen = br.in[br.inPos + 2] | (br.in[br.inPos + 3] << 8);
    br.inPos += 4;
    if (len != (~nlen & 0xFFFF)) return -3;
    if (br.inPos + static_cast<size_t>(len) > br.inLen) return -2;
    if (out.size() + static_cast<size_t>(len) > maxOut) return -5;
    out.append(reinterpret_cast<const char*>(br.in + br.inPos), static_cast<size_t>(len));
    br.inPos += static_cast<size_t>(len);
    return 0;
}

inline int fixedTables(Huff& lit, Huff& dist)
{
    uint8_t lengths[288 + 30]{};
    int i = 0;
    while (i < 144) lengths[i++] = 8;
    while (i < 256) lengths[i++] = 9;
    while (i < 280) lengths[i++] = 7;
    while (i < 288) lengths[i++] = 8;
    if (huffBuild(lit, lengths, 288) != 0) return -1;
    for (i = 0; i < 30; ++i) lengths[i] = 5;
    if (huffBuild(dist, lengths, 30) != 0) return -1;
    return 0;
}

inline int dynamicTables(BitReader& br, Huff& lit, Huff& dist)
{
    static const uint16_t kLenOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    const int nlen = br.bits(5), ndist = br.bits(5), ncode = br.bits(4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return -1;
    const int nlit = nlen + 257, ndis = ndist + 1, ncod = ncode + 4;
    if (nlit > 286 || ndis > 30) return -10;
    uint8_t lengths[288 + 30]{};
    for (int i = 0; i < ncod; ++i) {
        const int v = br.bits(3);
        if (v < 0) return v;
        lengths[kLenOrder[i]] = static_cast<uint8_t>(v);
    }
    Huff clen;
    if (huffBuild(clen, lengths, 19) != 0) return -1;

    uint8_t lens[288 + 30]{};
    int n = 0;
    while (n < nlit + ndis) {
        const int sym = huffDecode(br, clen);
        if (sym < 0) return sym;
        int len = 0;
        uint8_t value = 0;
        if (sym < 16) {
            len = 1;
            value = static_cast<uint8_t>(sym);
        } else {
            if (sym == 16) {
                if (n == 0) return -5;
                len = 3 + br.bits(2);
                value = lens[n - 1];
            } else if (sym == 17) {
                len = 3 + br.bits(3);
            } else {
                len = 11 + br.bits(7);
            }
        }
        if (n + len > nlit + ndis) return -6;
        for (int i = 0; i < len; ++i) lens[n++] = value;
    }
    if (lens[256] == 0) return -7; // no end-of-block code
    const int litErr = huffBuild(lit, lens, nlit);
    const int distErr = huffBuild(dist, lens + nlit, ndis);
    if (litErr < 0 || distErr < 0) return litErr ? litErr : distErr;
    return litErr == 0 && distErr == 0 ? 0 : -1; // both empty is fine (short streams)
}

inline int inflate(const uint8_t* in, size_t inLen, std::string& out, size_t maxOut)
{
    BitReader br{ in, inLen };
    int last = 0;
    do {
        const int type = br.bits(3);
        if (type < 0) return type;
        last = type & 1;
        const int btype = type >> 1;
        int err = 0;
        if (btype == 0) {
            err = stored(br, out, maxOut);
        } else if (btype == 1) {
            Huff lit, dist;
            if (fixedTables(lit, dist) != 0) return -1;
            err = codes(br, lit, dist, out, maxOut);
        } else if (btype == 2) {
            Huff lit, dist;
            const int terr = dynamicTables(br, lit, dist);
            if (terr != 0) return terr;
            err = codes(br, lit, dist, out, maxOut);
        } else {
            return -10;
        }
        if (err != 0) return err;
    } while (!last);
    return 0;
}

} // namespace detail

// ---- gzip wrap (RFC 1952) ----------------------------------------------------

// Stored-block DEFLATE gzip stream: valid gzip, no third-party code. Empty
// input produces one final empty stored block so the round trip still checks.
inline std::string gzipCompress(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size() + raw.size() / 65535 * 5 + 18);
    const uint8_t header[10] = { 0x1F, 0x8B, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0xFF };
    out.append(reinterpret_cast<const char*>(header), 10);
    size_t off = 0;
    do {
        const size_t chunk = raw.size() - off < 65535 ? raw.size() - off : 65535;
        const uint16_t len = static_cast<uint16_t>(chunk);
        out.push_back(static_cast<char>(off + chunk >= raw.size() ? 1 : 0)); // BFINAL, BTYPE=00
        out.push_back(static_cast<char>(len & 0xFF));
        out.push_back(static_cast<char>(len >> 8));
        const uint16_t nlen = static_cast<uint16_t>(~len);
        out.push_back(static_cast<char>(nlen & 0xFF));
        out.push_back(static_cast<char>(nlen >> 8));
        out.append(raw, off, chunk);
        off += chunk;
    } while (off < raw.size());
    const uint32_t crc = crc32(raw.data(), raw.size());
    const uint32_t isize = static_cast<uint32_t>(raw.size());
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((crc >> (8 * i)) & 0xFF));
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((isize >> (8 * i)) & 0xFF));
    return out;
}

// Full gzip decode: header fields, inflate, trailer CRC32 + ISIZE verify.
// Any real gzip stream (fixed/dynamic Huffman) decodes, not just our own.
inline bool gzipDecompress(const std::string& data, std::string& out)
{
    out.clear();
    const size_t n = data.size();
    if (n < 18) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(data.data());
    if (p[0] != 0x1F || p[1] != 0x8B || p[2] != 0x08) return false;
    const uint8_t flg = p[3];
    if (flg & 0xE0) return false; // reserved bits must be zero
    size_t pos = 10;
    if (flg & 0x04) { // FEXTRA
        if (pos + 2 > n) return false;
        const size_t xlen = static_cast<size_t>(p[pos]) | (static_cast<size_t>(p[pos + 1]) << 8);
        pos += 2 + xlen;
        if (pos > n) return false;
    }
    if (flg & 0x08) { // FNAME: zero-terminated
        while (pos < n && p[pos]) ++pos;
        if (pos >= n) return false;
        ++pos;
    }
    if (flg & 0x10) { // FCOMMENT: zero-terminated
        while (pos < n && p[pos]) ++pos;
        if (pos >= n) return false;
        ++pos;
    }
    if (flg & 0x02) pos += 2; // FHCRC
    if (pos >= n) return false;

    const size_t maxOut = 4u * 1024u * 1024u; // profile JSON never reaches this; a corrupt stream cannot run away
    if (detail::inflate(p + pos, n - pos, out, maxOut) != 0) { out.clear(); return false; }

    // The trailer is the last 8 bytes of a well-formed gzip stream (CRC32 then
    // ISIZE, both little-endian); verify both so a truncated or corrupted paste
    // never lands in the settings.
    if (n < pos + out.size() + 8) { out.clear(); return false; }
    const uint8_t* tail = p + n - 8;
    const uint32_t crc = static_cast<uint32_t>(tail[0]) | (static_cast<uint32_t>(tail[1]) << 8)
        | (static_cast<uint32_t>(tail[2]) << 16) | (static_cast<uint32_t>(tail[3]) << 24);
    const uint32_t isize = static_cast<uint32_t>(tail[4]) | (static_cast<uint32_t>(tail[5]) << 8)
        | (static_cast<uint32_t>(tail[6]) << 16) | (static_cast<uint32_t>(tail[7]) << 24);
    if (crc != crc32(out.data(), out.size()) || isize != static_cast<uint32_t>(out.size())) {
        out.clear();
        return false;
    }
    return true;
}

// ---- blob (NF1: + base64) ----------------------------------------------------

inline std::string encodeProfileBlob(const std::string& json)
{
    return "NF1:" + base64Encode(gzipCompress(json));
}

// Accepts the NF1: prefix and also bare base64; whitespace is ignored. Returns
// false (and clears out) when the base64 or the gzip payload does not check.
inline bool decodeProfileBlob(const std::string& text, std::string& out)
{
    out.clear();
    std::string body = text;
    const size_t prefix = body.find("NF1:");
    if (prefix != std::string::npos) body.erase(0, prefix + 4);
    std::string raw;
    if (!base64Decode(body, raw)) return false;
    return gzipDecompress(raw, out);
}

} // namespace nf::profile
