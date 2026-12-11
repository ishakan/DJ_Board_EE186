#pragma once
#include <stdint.h>
#include <string.h>

// Byte offset and length of the audio data inside the WAV file.
struct WavData {
    uint32_t offset, size;
};

// WAV stores numbers least significant byte first.
inline uint32_t wav_u32(const uint8_t *p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Check the first 16 bytes of the format chunk for 48 kHz, 16-bit stereo PCM.
inline bool wav_format_supported(const uint8_t *format)
{
    // The first word packs the PCM format code and channel count.
    // The last word packs four bytes per stereo frame and 16 bits per sample.
    return wav_u32(format) == 0x00020001 && wav_u32(format + 4) == 48000 &&
           wav_u32(format + 8) == 192000 && wav_u32(format + 12) == 0x00100004;
}

// read(offset, buffer, count) returns true once it has filled the buffer with exactly count bytes.
// On success, data tells the mixer where to start reading samples and where to stop.
template <typename Reader>
bool parse_wav(Reader read, uint32_t length, WavData &data)
{
    uint8_t header[16];
    // A WAV file starts with a RIFF header whose type is WAVE.
    if (length < 12 || !read(0, header, 12) ||
        memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4))
        return false;
    // The RIFF size counts the bytes after the initial four-byte ID and size field.
    const uint32_t riff_size = wav_u32(header + 4);
    if (riff_size < 4 || riff_size > length - 8) return false;
    const uint32_t end = riff_size + 8;
    bool format = false;
    // Each chunk begins with a four-byte ID and a four-byte payload size.
    for (uint32_t pos = 12; end - pos >= 8;) {
        if (!read(pos, header, 8)) return false;
        const uint32_t size = wav_u32(header + 4);
        pos += 8;
        // Both the payload and any padding must fit inside the RIFF boundary.
        if (size > end - pos || (size & 1) > end - pos - size) return false;
        if (!memcmp(header, "fmt ", 4)) {
            if (size < 16 || !read(pos, header, 16) || !wav_format_supported(header))
                return false;
            format = true;
        } else if (!memcmp(header, "data", 4)) {
            // Require a valid format and a nonempty sequence of complete four-byte stereo frames.
            if (!format || !size || (size & 3)) return false;
            data = {pos, size};
            return true;
        }
        // Odd-sized payloads have one padding byte before the next chunk.
        pos += size + (size & 1);
    }
    return false;
}
