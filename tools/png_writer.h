#pragma once

// A small PNG writer with no dependencies: 8-bit RGB, compressed with LZ77
// and the fixed Huffman codes of deflate. Pixel art compresses well even so.

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace pngw {

inline uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

class BitWriter {
public:
    std::vector<uint8_t> out;
    void bits(uint32_t value, int count) {  // least significant bit first
        for (int i = 0; i < count; ++i) {
            acc_ |= ((value >> i) & 1u) << n_;
            if (++n_ == 8) {
                out.push_back(static_cast<uint8_t>(acc_));
                acc_ = 0;
                n_ = 0;
            }
        }
    }
    void huffman(uint32_t code, int length) {  // Huffman codes go most significant bit first
        for (int i = length - 1; i >= 0; --i) bits((code >> i) & 1u, 1);
    }
    void flush() {
        if (n_) out.push_back(static_cast<uint8_t>(acc_));
        acc_ = 0;
        n_ = 0;
    }

private:
    uint32_t acc_ = 0;
    int n_ = 0;
};

inline void literal(BitWriter& w, int v) {
    if (v < 144) w.huffman(0x30 + v, 8);
    else if (v < 256) w.huffman(0x190 + (v - 144), 9);
    else if (v < 280) w.huffman(v - 256, 7);
    else w.huffman(0xC0 + (v - 280), 8);
}

inline void match(BitWriter& w, int length, int distance) {
    static const int lenBase[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const int lenExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const int distBase[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const int distExtra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    int li = 28;
    while (lenBase[li] > length) --li;
    literal(w, 257 + li);
    w.bits(static_cast<uint32_t>(length - lenBase[li]), lenExtra[li]);
    int di = 29;
    while (distBase[di] > distance) --di;
    w.huffman(static_cast<uint32_t>(di), 5);
    w.bits(static_cast<uint32_t>(distance - distBase[di]), distExtra[di]);
}

// zlib stream of `data`.
inline std::vector<uint8_t> zlibCompress(const std::vector<uint8_t>& data) {
    BitWriter w;
    w.out = {0x78, 0x01};
    w.bits(1, 1);  // final block
    w.bits(1, 2);  // fixed Huffman codes
    const int kWindow = 32768, kHashBits = 16;
    std::vector<int> head(1 << kHashBits, -1), prev(data.size(), -1);
    auto hash = [&](size_t i) {
        return ((data[i] << 10) ^ (data[i + 1] << 5) ^ data[i + 2]) & ((1 << kHashBits) - 1);
    };
    size_t i = 0;
    while (i < data.size()) {
        int bestLen = 0, bestDist = 0;
        if (i + 2 < data.size()) {
            int h = hash(i);
            int candidate = head[h];
            for (int tries = 0; candidate >= 0 && tries < 48; ++tries) {
                int dist = static_cast<int>(i) - candidate;
                if (dist > kWindow) break;
                int len = 0;
                while (len < 258 && i + len < data.size() && data[candidate + len] == data[i + len]) ++len;
                if (len > bestLen) {
                    bestLen = len;
                    bestDist = dist;
                    if (len == 258) break;
                }
                candidate = prev[candidate];
            }
        }
        size_t advance = bestLen >= 3 ? static_cast<size_t>(bestLen) : 1;
        if (bestLen >= 3) match(w, bestLen, bestDist);
        else literal(w, data[i]);
        for (size_t k = 0; k < advance; ++k, ++i) {
            if (i + 2 < data.size()) {
                int h = hash(i);
                prev[i] = head[h];
                head[h] = static_cast<int>(i);
            }
        }
    }
    literal(w, 256);  // end of block
    w.flush();
    uint32_t a = 1, b = 0;
    for (uint8_t byte : data) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) w.out.push_back(static_cast<uint8_t>(adler >> s));
    return w.out;
}

// Writes `rgb` (width * height * 3 bytes) as a PNG file.
inline bool write(const std::string& path, int width, int height, const std::vector<uint8_t>& rgb) {
    std::vector<uint8_t> raw;
    raw.reserve(size_t(height) * (width * 3 + 1));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);  // no filter
        raw.insert(raw.end(), rgb.begin() + size_t(y) * width * 3, rgb.begin() + size_t(y + 1) * width * 3);
    }
    std::vector<uint8_t> z = zlibCompress(raw);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    auto u32 = [](std::vector<uint8_t>& v, uint32_t x) {
        for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<uint8_t>(x >> s));
    };
    auto chunk = [&](const char* type, const std::vector<uint8_t>& body) {
        std::vector<uint8_t> c;
        u32(c, static_cast<uint32_t>(body.size()));
        c.insert(c.end(), type, type + 4);
        c.insert(c.end(), body.begin(), body.end());
        u32(c, crc32(c.data() + 4, c.size() - 4));
        std::fwrite(c.data(), 1, c.size(), f);
    };
    const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::fwrite(signature, 1, 8, f);
    std::vector<uint8_t> ihdr;
    u32(ihdr, static_cast<uint32_t>(width));
    u32(ihdr, static_cast<uint32_t>(height));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    std::fclose(f);
    return true;
}

}  // namespace pngw
