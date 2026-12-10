#pragma once
#include "../vendor/dr_flac.h"

class FlacReader {
public:
    bool open(FIL &file)
    {
        // Require native FLAC with a bounded stereo block size before allocation.
        uint8_t header[42];
        UINT bytes = 0;
        if (f_read(&file, header, sizeof(header), &bytes) != FR_OK ||
            bytes != sizeof(header) || memcmp(header, "fLaC", 4) ||
            (header[4] & 0x7f) != 0 || header[5] || header[6] || header[7] != 34)
            return false;
        const unsigned max_block = (unsigned(header[10]) << 8) | header[11];
        const unsigned rate = (unsigned(header[18]) << 12) |
                              (unsigned(header[19]) << 4) | (header[20] >> 4);
        const unsigned channels = ((header[20] >> 1) & 7) + 1;
        const unsigned bits = ((header[20] & 1) << 4 | (header[21] >> 4)) + 1;
        if (max_block < 16 || max_block > 4608 || rate != 48000 ||
            channels != 2 || bits != 16 || f_lseek(&file, 0) != FR_OK)
            return false;

        const drflac_allocation_callbacks alloc = {this, allocate, nullptr, release};
        decoder_ = drflac_open(read_file, seek_file, tell_file, &file, &alloc);
        if (!decoder_) return false;
        if (!decoder_->totalPCMFrameCount) {
            close();
            return false;
        }
        return true;
    }

    uint64_t frames() const { return decoder_->totalPCMFrameCount; }

    unsigned read(int16_t *destination, unsigned frames)
    {
        return drflac_read_pcm_frames_s16(decoder_, frames, destination);
    }

    void close()
    {
        if (decoder_) drflac_close(decoder_);
        decoder_ = nullptr;
    }

private:
    static size_t read_file(void *context, void *destination, size_t size)
    {
        UINT bytes = 0;
        return f_read(static_cast<FIL *>(context), destination, size, &bytes) == FR_OK
               ? bytes : 0;
    }

    static drflac_bool32 seek_file(void *context, int offset, drflac_seek_origin origin)
    {
        auto *file = static_cast<FIL *>(context);
        int64_t target = offset;
        if (origin == DRFLAC_SEEK_CUR) target += f_tell(file);
        if (origin == DRFLAC_SEEK_END) target += f_size(file);
        return target >= 0 && static_cast<uint64_t>(target) <= f_size(file) &&
               f_lseek(file, static_cast<uint32_t>(target)) == FR_OK;
    }

    static drflac_bool32 tell_file(void *context, drflac_int64 *offset)
    {
        auto *file = static_cast<FIL *>(context);
        *offset = f_tell(file);
        return DRFLAC_TRUE;
    }

    static void *allocate(size_t size, void *context)
    {
        auto *self = static_cast<FlacReader *>(context);
        if (size > sizeof(self->storage_) || self->allocated_) return nullptr;
        self->allocated_ = true;
        return self->storage_;
    }

    static void release(void *, void *context)
    {
        static_cast<FlacReader *>(context)->allocated_ = false;
    }

    alignas(16) uint8_t storage_[64 * 1024];
    drflac *decoder_ = nullptr;
    bool allocated_ = false;
};
