#pragma once
#include <stdint.h>
#include <string.h>

struct WavData {
    uint32_t offset, size;
};

inline uint32_t wav_u32(const uint8_t *p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Reader supplies exact reads at a byte offset. Skip unknown RIFF chunks and their padding.
template <typename Reader>
bool parse_wav(Reader read, uint32_t length, WavData &data)
{
    uint8_t header[16];
    if (length < 12 || !read(0, header, 12) ||
        memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4))
        return false;
    const uint32_t riff_size = wav_u32(header + 4);
    if (riff_size < 4 || riff_size > length - 8) return false;
    const uint32_t end = riff_size + 8;
    bool format = false;
    for (uint32_t pos = 12; end - pos >= 8;) {
        if (!read(pos, header, 8)) return false;
        const uint32_t size = wav_u32(header + 4);
        pos += 8;
        if (size > end - pos || (size & 1) > end - pos - size) return false;
        if (!memcmp(header, "fmt ", 4)) {
            if (size < 16 || !read(pos, header, 16) ||
                wav_u32(header) != 0x00020001 || wav_u32(header + 4) != 48000 ||
                wav_u32(header + 8) != 192000 || wav_u32(header + 12) != 0x00100004)
                return false;
            format = true;
        } else if (!memcmp(header, "data", 4)) {
            if (!format || !size || (size & 3)) return false;
            data = {pos, size};
            return true;
        }
        pos += size + (size & 1);
    }
    return false;
}
