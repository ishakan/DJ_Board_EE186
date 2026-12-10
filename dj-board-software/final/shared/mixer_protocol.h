#ifndef MIXER_PROTOCOL_H
#define MIXER_PROTOCOL_H
#include <stdint.h>
#include <string.h>

enum { MIX_PACKET_SIZE = 7, MIX_SYNC = 0xa5 };
enum MixCommand {
    MIX_LOAD = 1, MIX_PLAY, MIX_PAUSE, MIX_CUE, MIX_GAIN,
    MIX_FADE, MIX_STATUS, MIX_TONE, MIX_SOURCE_WS, MIX_DIAG,
    MIX_REPLY = 0x80
};
enum MixResult {
    MIX_OK, MIX_BAD_COMMAND, MIX_NO_CARD, MIX_BAD_WAV, MIX_IO_ERROR,
    MIX_EMPTY, MIX_PAUSED, MIX_PLAYING, MIX_ENDED, MIX_UNDERRUN, MIX_BAD_FLAC,
    MIX_WS_LOW, MIX_WS_HIGH, MIX_WS_TOGGLING,
    MIX_SD_SPI, MIX_SD_RESET, MIX_SD_VERSION, MIX_SD_READY, MIX_SD_ADDRESS,
    MIX_SD_SECTOR, MIX_SD_FILESYSTEM, MIX_SD_DRIVER
};
typedef struct { uint8_t data[MIX_PACKET_SIZE]; unsigned used; } MixParser;

static inline uint16_t mix_crc(const uint8_t *data, unsigned size)
{
    uint16_t crc = 0xffff;
    while (size--) {
        crc ^= (uint16_t)*data++ << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

static inline void mix_packet(uint8_t *data, uint8_t command, uint8_t seq,
                              uint8_t deck, uint8_t value)
{
    data[0] = MIX_SYNC;
    data[1] = command;
    data[2] = seq;
    data[3] = deck;
    data[4] = value;
    uint16_t crc = mix_crc(data, 5);
    data[5] = (uint8_t)crc;
    data[6] = (uint8_t)(crc >> 8);
}

static inline int mix_feed(MixParser *parser, uint8_t byte)
{
    if (!parser->used && byte != MIX_SYNC) return 0;
    parser->data[parser->used++] = byte;
    if (parser->used < MIX_PACKET_SIZE) return 0;
    uint16_t crc = mix_crc(parser->data, 5);
    if (parser->data[5] == (uint8_t)crc && parser->data[6] == (uint8_t)(crc >> 8)) {
        parser->used = 0;
        return 1;
    }
    unsigned start = 1;
    while (start < MIX_PACKET_SIZE && parser->data[start] != MIX_SYNC) ++start;
    parser->used = MIX_PACKET_SIZE - start;
    memmove(parser->data, parser->data + start, parser->used);
    return 0;
}
#endif
