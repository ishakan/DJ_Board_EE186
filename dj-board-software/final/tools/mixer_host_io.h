#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace daisy {
struct UartHandler {
    enum class Result { OK };
    uint8_t reply[7]{};
    unsigned replies = 0;
    void BlockingTransmit(const uint8_t *data, size_t size, unsigned)
    {
        if (size != sizeof(reply)) return;
        std::memcpy(reply, data, size);
        ++replies;
    }
};
}

using UINT = unsigned;
struct FIL { std::FILE *stream; uint32_t size; };
struct FATFS {};
enum FRESULT { FR_OK, FR_NO_FILE, FR_DISK_ERR };
constexpr unsigned FA_READ = 1;
namespace sd_spi { constexpr int driver = 0; }
inline int FATFS_LinkDriver(const int *, char *path)
{
    std::memcpy(path, "0:/", 4);
    return 0;
}
inline void FATFS_UnLinkDriver(const char *) {}
inline FRESULT f_mount(FATFS *, const char *, int) { return FR_OK; }
inline FRESULT f_open(FIL *file, const char *path, unsigned)
{
    file->stream = std::fopen(path + 3, "rb");
    if (!file->stream) return FR_NO_FILE;
    std::fseek(file->stream, 0, SEEK_END);
    file->size = std::ftell(file->stream);
    std::rewind(file->stream);
    return FR_OK;
}
inline void f_close(FIL *file) { std::fclose(file->stream); }
inline uint32_t f_tell(const FIL *file) { return std::ftell(file->stream); }
inline uint32_t f_size(const FIL *file) { return file->size; }
inline FRESULT f_lseek(FIL *file, uint32_t offset)
{
    return std::fseek(file->stream, offset, SEEK_SET) == 0 ? FR_OK : FR_DISK_ERR;
}
static void (*host_during_read)(UINT) = nullptr;
inline FRESULT f_read(FIL *file, void *buffer, UINT count, UINT *bytes)
{
    if (host_during_read) host_during_read(count);
    *bytes = std::fread(buffer, 1, count, file->stream);
    return std::ferror(file->stream) ? FR_DISK_ERR : FR_OK;
}
