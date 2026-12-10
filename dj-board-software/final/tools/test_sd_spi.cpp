#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>

using BYTE = uint8_t;
using DWORD = uint32_t;
using UINT = unsigned;
using DSTATUS = unsigned;
enum { STA_NOINIT = 1, STA_PROTECT = 4 };
enum DRESULT { RES_OK, RES_ERROR, RES_NOTRDY };
struct Diskio_drvTypeDef {
    DSTATUS (*init)(BYTE);
    DSTATUS (*status)(BYTE);
    DRESULT (*read)(BYTE, BYTE *, DWORD, UINT);
};

namespace {
struct WireByte {
    uint8_t sent, received;
    bool deselected;
    unsigned elapsed_ms = 0;
};
std::deque<WireByte> wire;
bool deselected;
unsigned now;

void queue_command(uint8_t command = 17, DWORD address = 0x35, uint8_t response = 0)
{
    if (command != 12)
        wire.insert(wire.end(), {{0xff, 0xff, true}, {0xff, 0xff, false}});
    wire.push_back({static_cast<uint8_t>(0x40 | command), 0xff, false});
    for (int shift = 24; shift >= 0; shift -= 8)
        wire.push_back({static_cast<uint8_t>(address >> shift), 0xff, false});
    wire.push_back({0x01, 0xff, false});
    if (command == 12) wire.push_back({0xff, 0x7f, false});
    const unsigned polls = response == 0xff ? 10 : 1;
    for (unsigned i = 0; i < polls; ++i)
        wire.push_back({0xff, response, false});
}

void queue_payload(bool corrupt, uint8_t data = 0xff)
{
    wire.push_back({0xff, 0xfe, false});
    for (unsigned i = 0; i < 512; ++i)
        wire.push_back({0xff, corrupt && i == 0 ? uint8_t(data ^ 1) : data, false});
    // The SD specification gives 0x7fa1 for a sector of 512 bytes of 0xff.
    const uint16_t crc = data == 0xff ? 0x7fa1 : 0;
    wire.push_back({0xff, static_cast<uint8_t>(crc >> 8), false});
    wire.push_back({0xff, static_cast<uint8_t>(crc), false});
}

void queue_sector(bool corrupt, DWORD sector = 0x35, uint8_t data = 0xff)
{
    queue_command(17, sector);
    queue_payload(corrupt, data);
    wire.push_back({0xff, 0xff, true});
}

void queue_stop(bool timeout = false)
{
    queue_command(12, 0);
    wire.push_back({0xff, 0x00, false, timeout ? 100U : 0U});
    if (!timeout) wire.push_back({0xff, 0xff, false});
    wire.push_back({0xff, 0xff, true});
}
}

namespace daisy {
struct Pin {};
namespace seed { constexpr Pin D7{}, D8{}, D9{}, D10{}; }
struct GPIO {
    enum class Mode { OUTPUT };
    void Init(Pin, Mode) {}
    void Write(bool high) { deselected = high; }
};
struct System {
    static uint32_t GetNow() { return now; }
};
uint32_t daisy_spi_last_hal_status, daisy_spi_last_hal_error;
struct SpiHandle {
    struct Config {
        enum class Peripheral { SPI_1 } periph;
        enum class Mode { MASTER } mode;
        enum class Direction { TWO_LINES } direction;
        enum class NSS { SOFT } nss;
        std::array<Pin, 4> pin_config;
        enum class BaudPrescaler { PS_64, PS_4 } baud_prescaler;
    };
    enum class Result { OK };
    Result Init(const Config &) { return Result::OK; }
    Result BlockingTransmitAndReceive(const uint8_t *tx, uint8_t *rx, unsigned size, uint32_t)
    {
        while (size--) {
            assert(!wire.empty());
            const WireByte byte = wire.front();
            wire.pop_front();
            assert(deselected == byte.deselected && *tx++ == byte.sent);
            *rx++ = byte.received;
            now += byte.elapsed_ms;
        }
        return Result::OK;
    }
};
}

#define EE186_SD_SPI_TEST
#include "../daisy/src/sd_spi.h"

int main()
{
    constexpr unsigned sector = 0x35;
    auto &driver = sd_spi::driver;
    std::array<BYTE, 512> buffer{};
    assert(driver.read(0, buffer.data(), sector, 1) == RES_NOTRDY);
    sd_spi::status = STA_PROTECT;
    sd_spi::block_addressing = true;
    std::memset(sd_spi::filler, 0xff, sizeof(sd_spi::filler));

    queue_sector(true);
    queue_sector(false);
    assert(driver.read(0, buffer.data(), sector, 1) == RES_OK);
    for (BYTE byte : buffer) assert(byte == 0xff);
    assert(wire.empty() && deselected);

    buffer.fill(0);
    queue_sector(true);
    queue_sector(true);
    assert(driver.read(0, buffer.data(), sector, 1) == RES_ERROR);
    for (BYTE byte : buffer) assert(byte == 0);
    assert(wire.empty() && deselected && sd_spi::last_failed_sector == sector);

    queue_command();
    wire.insert(wire.end(), {{0xff, 0xff, false, 100}, {0xff, 0xff, true}});
    assert(driver.read(0, buffer.data(), sector, 1) == RES_ERROR);
    assert(wire.empty() && deselected);
    std::puts("PASS: SD sector CRC validation, one retry, and bounded token timeout");

    std::array<BYTE, 1024> burst{};
    queue_command(18, sector);
    queue_payload(false);
    queue_payload(false, 0);
    queue_stop();
    assert(driver.read(0, burst.data(), sector, 2) == RES_OK);
    for (unsigned i = 0; i < burst.size(); ++i)
        assert(burst[i] == (i < 512 ? 0xff : 0));
    assert(wire.empty() && deselected);

    burst.fill(0x55);
    queue_command(18, sector);
    queue_payload(false);
    queue_payload(true, 0);
    queue_stop();
    queue_sector(false, sector + 1, 0);
    assert(driver.read(0, burst.data(), sector, 2) == RES_OK);
    for (unsigned i = 0; i < burst.size(); ++i)
        assert(burst[i] == (i < 512 ? 0xff : 0));
    assert(wire.empty() && deselected && sd_spi::last_failed_sector == sector + 1);

    queue_command(18, sector, 0x04);
    wire.push_back({0xff, 0xff, true});
    queue_sector(false, sector);
    queue_sector(false, sector + 1);
    assert(driver.read(0, burst.data(), sector, 2) == RES_OK);
    assert(wire.empty() && deselected);

    queue_command(18, sector, 0xff);
    queue_stop();
    queue_sector(false, sector);
    queue_sector(false, sector + 1);
    assert(driver.read(0, burst.data(), sector, 2) == RES_OK);
    assert(wire.empty() && deselected);

    sd_spi::block_addressing = false;
    queue_command(18, sector * 512);
    queue_payload(false);
    queue_payload(false);
    queue_stop(true);
    assert(driver.read(0, burst.data(), sector, 2) == RES_ERROR);
    assert(wire.empty() && deselected);
    std::puts("PASS: SD multi-sector reads, CMD12 busy timeout, and single-sector fallback");
}
