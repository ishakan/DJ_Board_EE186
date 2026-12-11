/**
  ******************************************************************************
  * @file    sd_spi.h
  * @brief   Read-only SD card driver for FatFs over SPI1.
  ******************************************************************************
  * @note    The FatFs callback names and driver table layout follow the libDaisy
  *          driver bundled with DaisyDrive64.
  *          https://github.com/nopjne/DaisyDrive64/blob/master/external/libdaisy/src/util/sd_diskio.c
  ******************************************************************************
  */

#pragma once

/* Includes ------------------------------------------------------------------*/
#ifndef EE186_SD_SPI_TEST
#include "daisy_seed.h"
#include "ff_gen_drv.h"
#endif
#include "mixer_protocol.h"

namespace sd_spi {
using namespace daisy;
using Config = SpiHandle::Config;

/* Private variables ---------------------------------------------------------*/
static SpiHandle bus;
static GPIO select;
static DSTATUS status = STA_NOINIT | STA_PROTECT;
static bool block_addressing;
static bool transfer_ok;
static MixResult failure = MIX_SD_SPI;
constexpr unsigned sector_size = 512;
constexpr uint32_t read_timeout_ms = 100;
static uint8_t filler[sector_size + 2], sector_data[sector_size + 2];
static volatile DWORD last_failed_sector = 0;
static volatile uint8_t last_command_response = 0;
static volatile uint8_t last_data_token = 0;
static volatile bool last_transfer_ok = true;
static volatile uint32_t last_hal_status = 0xFFFFFFFF;
static volatile uint32_t last_hal_error = 0;

/* SPI and SD card helpers ---------------------------------------------------*/
static bool configure(Config::BaudPrescaler speed)
{
    Config cfg;
    cfg.periph = Config::Peripheral::SPI_1;
    cfg.mode = Config::Mode::MASTER;
    cfg.direction = Config::Direction::TWO_LINES;
    cfg.nss = Config::NSS::SOFT;
    cfg.pin_config = {seed::D8, seed::D9, seed::D10, Pin()};
    cfg.baud_prescaler = speed;
    return bus.Init(cfg) == SpiHandle::Result::OK;
}
 
static uint8_t exchange(uint8_t tx = 0xff)
{
    uint8_t rx = 0xff;
    if (transfer_ok)
        transfer_ok = bus.BlockingTransmitAndReceive(&tx, &rx, 1, 5)
                      == SpiHandle::Result::OK;
    return rx;
}

static void deselect()
{
    select.Write(true);
    exchange();
}

/**
  * @brief  Sends an SD command and leaves the card selected for any follow-up bytes.
  * @param  number   SD command number.
  * @param  argument Value sent with the command.
  * @return The card's response byte, or 0xff if no response was received.
  */
static uint8_t command(uint8_t number, uint32_t argument)
{
    // CMD12 stops an active CMD18 stream without releasing CS.
    if (number != 12) {
        deselect();
        select.Write(false);
        exchange();
    }
    exchange(0x40 | number);
    for (int shift = 24; shift >= 0; shift -= 8)
        exchange(static_cast<uint8_t>(argument >> shift));
    exchange(number == 0 ? 0x95 : number == 8 ? 0x87 : 0x01);
    if (number == 12) exchange();  // Discard the stuff byte before R1b.
    for (int i = 0; i < 10 && transfer_ok; ++i) {
        const uint8_t response = exchange();
        if (!(response & 0x80)) return response;
    }
    return 0xff;
}

/**
  * @brief  Puts the card in SPI mode and determines how it addresses sectors.
  * @retval true if the card is ready to read.
  */
static bool negotiate()
{
    failure = MIX_SD_RESET;
    for (int i = 0; i < 10; ++i) exchange();
    const uint32_t start = System::GetNow();
    while (command(0, 0) != 1)
        if (!transfer_ok || System::GetNow() - start > 250) return false;
    failure = MIX_SD_VERSION;
    if (command(8, 0x1aa) != 1) return false;
    exchange();
    exchange();
    const uint8_t voltage = exchange();
    if (voltage != 1 || exchange() != 0xaa) return false;

    failure = MIX_SD_READY;
    for (;;) {
        const uint8_t prefix = command(55, 0);
        if (prefix > 1) return false;
        const uint8_t response = command(41, 1UL << 30);
        if (response == 0) break;
        if (response != 1 || System::GetNow() - start > 1500) return false;
    }
    failure = MIX_SD_ADDRESS;
    if (command(58, 0) != 0) return false;
    const uint8_t ocr = exchange();
    for (int i = 0; i < 3; ++i) exchange();
    if (!transfer_ok || !(ocr & 0x80)) return false;
    block_addressing = (ocr & 0x40) != 0;
    return block_addressing || command(16, 512) == 0;
}

static uint16_t data_crc(const uint8_t *data, unsigned size)
{
    // SD data CRC uses polynomial 0x1021 with an initial value of zero.
    uint16_t crc = 0;
    while (size--) {
        unsigned byte = (crc >> 8) ^ *data++;
        byte ^= byte >> 4;
        crc = (crc << 8) ^ (byte << 12) ^ (byte << 5) ^ byte;
    }
    return crc;
}

static void remember_read_failure(DWORD sector, uint8_t response, uint8_t token)
{
    last_failed_sector = sector;
    last_command_response = response;
    last_data_token = token;
    last_transfer_ok = transfer_ok;
    last_hal_status = daisy_spi_last_hal_status;
    last_hal_error = daisy_spi_last_hal_error;
}

/**
  * @brief  Waits for the data token and copies the sector after verifying its CRC.
  * @param  buffer   Destination for the 512-byte sector.
  * @param  sector   Logical sector number used in diagnostics.
  * @param  response Status byte from the read command.
  * @param  start    Starting time in milliseconds for the token timeout.
  * @param  single   Whether to release chip select after reading the sector.
  * @retval true if the sector was verified and copied.
  */
static bool receive_sector(BYTE *buffer, DWORD sector, uint8_t response,
                           uint32_t start, bool single)
{
    uint8_t token = 0xff;
    while (response == 0 && transfer_ok && token == 0xff &&
           System::GetNow() - start < read_timeout_ms)
        token = exchange();
    if (token == 0xfe && transfer_ok)
        transfer_ok = bus.BlockingTransmitAndReceive(filler, sector_data, sizeof(sector_data), 10)
                      == SpiHandle::Result::OK;
    if (single) deselect();
    const unsigned expected = (unsigned(sector_data[sector_size]) << 8) |
                              sector_data[sector_size + 1];
    if (token == 0xfe && transfer_ok && data_crc(sector_data, sector_size) == expected) {
        memcpy(buffer, sector_data, sector_size);
        return true;
    }

    remember_read_failure(sector, response, token);
    return false;
}

static bool read_sector(BYTE *buffer, DWORD sector, uint32_t start)
{
    transfer_ok = true;
    const uint8_t response = command(17, block_addressing ? sector : sector * sector_size);
    return receive_sector(buffer, sector, response, start, true);
}

static bool stop_read(DWORD sector)
{
    transfer_ok = true;
    const uint8_t response = command(12, 0);
    const uint32_t start = System::GetNow();
    uint8_t ready = 0;
    while (response == 0 && transfer_ok && ready != 0xff &&
           System::GetNow() - start < read_timeout_ms)
        ready = exchange();
    deselect();
    if (response == 0 && ready == 0xff && transfer_ok) return true;
    remember_read_failure(sector, response, 0xff);
    return false;
}

/* FatFs callbacks -----------------------------------------------------------*/

/**
  * @brief  Initializes the card at low speed, then switches to the read clock.
  * @return Disk status flags, including STA_NOINIT if initialization failed.
  */
static DSTATUS SD_initialize(BYTE)
{
    select.Init(seed::D7, GPIO::Mode::OUTPUT);
    select.Write(true);
    memset(filler, 0xff, sizeof(filler));
    status = STA_NOINIT | STA_PROTECT;
    failure = MIX_SD_SPI;
    // SPI1 uses the 25 MHz PLL2P clock. Identify the card below 400 kHz.
    transfer_ok = configure(Config::BaudPrescaler::PS_64);
    if (!transfer_ok) return status;
    const bool ready = negotiate();
    deselect();
    if (ready) {
        failure = MIX_SD_SPI;
        // At /16, even one WAV deck outruns CMD17 once framing is counted.
        // /4 gives 6.25 MHz and headroom for both decks on the same bus.
        if (transfer_ok && configure(Config::BaudPrescaler::PS_4))
            status = STA_PROTECT;
    }
    return status;
}

/**
  * @brief  Returns the last recorded disk status flags.
  */
static DSTATUS SD_status(BYTE) { return status; }

/**
  * @brief  Reads consecutive sectors and retries unread sectors individually when possible.
  * @param  buffer Destination for the sector data.
  * @param  sector First logical sector to read.
  * @param  count  Number of sectors to read.
  * @retval RES_OK All requested sectors were read.
  * @retval RES_NOTRDY The card needs initialization.
  * @retval RES_ERROR A read failed.
  */
static DRESULT SD_read(BYTE, BYTE *buffer, DWORD sector, UINT count)
{
    if (status & STA_NOINIT) return RES_NOTRDY;
    if (count > 1) {
        transfer_ok = true;
        const uint8_t response = command(18, block_addressing ? sector : sector * sector_size);
        if (response == 0) {
            while (count && receive_sector(buffer, sector, response, System::GetNow(), false)) {
                buffer += sector_size;
                ++sector;
                --count;
            }
        }
        // An accepted burst or a lost response can leave the card streaming.
        if (response == 0 || !transfer_ok || response == 0xff) {
            if (!stop_read(count ? sector : sector - 1)) return RES_ERROR;
        } else {
            deselect();
        }
    }
    // Retry the unread part of a rejected or interrupted burst as single sectors.
    while (count--) {
        // Retry transient command, token or CRC failures within the same wait window.
        const uint32_t start = System::GetNow();
        if (!read_sector(buffer, sector, start) &&
            (System::GetNow() - start >= read_timeout_ms || !read_sector(buffer, sector, start)))
            return RES_ERROR;
        buffer += sector_size;
        ++sector;
    }
    return RES_OK;
}

#if _USE_WRITE == 1
/**
  * @brief  Reports that the driver supports read-only access.
  * @retval RES_WRPRT for every write request.
  */
static DRESULT SD_write(BYTE, const BYTE *, DWORD, UINT) { return RES_WRPRT; }
#endif

#if _USE_IOCTL == 1
/**
  * @brief  Acknowledges CTRL_SYNC because the driver has no pending writes.
  * @param  request FatFs control command.
  * @retval RES_OK The command was CTRL_SYNC.
  * @retval RES_PARERR The command is unsupported.
  */
static DRESULT SD_ioctl(BYTE, BYTE request, void *)
{
    return request == CTRL_SYNC ? RES_OK : RES_PARERR;
}
#endif

/* FatFs driver table --------------------------------------------------------*/
static const Diskio_drvTypeDef driver = {
    SD_initialize,
    SD_status,
    SD_read,
#if _USE_WRITE == 1
    SD_write,
#endif
#if _USE_IOCTL == 1
    SD_ioctl,
#endif
};
}
