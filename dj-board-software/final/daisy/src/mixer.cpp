#include <algorithm>
#include <atomic>
#ifdef EE186_HOST_TEST
#include "mixer_host_io.h"
#else
#include "daisy_seed.h"
#include "sd_spi.h"
#endif
#include "mixer_protocol.h"
#ifdef EE186_FLAC
#include "flac_reader.h"
#else
#include "wav_reader.h"
#endif

namespace {
using namespace daisy;
constexpr unsigned ring_size = 8192;
constexpr unsigned refill_frames = 512;
constexpr unsigned dma_samples = 512;
struct Frame { int16_t left, right; };
static_assert(sizeof(Frame) == 4, "PCM frame must be four bytes");

struct Deck {
    FIL file;
#ifdef EE186_FLAC
    FlacReader flac;
    unsigned track_number = 0;
#else
    WavData wav;
#endif
    uint64_t track_frames = 0;
    int16_t buffer[ring_size * 2];
    std::atomic<unsigned> head{0}, tail{0};
    std::atomic<bool> playing{false}, finished{false}, underrun{false};
    std::atomic<unsigned> gain{100};
    uint64_t remaining = 0;
    bool open = false;
    bool read_error = false;

    void close()
    {
        playing.store(false);
#ifdef EE186_FLAC
        flac.close();
#endif
        if (open) f_close(&file);
        open = false;
        read_error = false;
        track_frames = 0;
        reset_buffer();
    }

    void reset_buffer()
    {
        head.store(0);
        tail.store(0);
        finished.store(false);
        underrun.store(false);
        remaining = track_frames;
    }

    void fill()
    {
        if (!open || read_error || !remaining) return;
        const unsigned write = head.load();
        const unsigned index = write % ring_size;
        unsigned count = std::min(refill_frames, ring_size - index);
        if (count > remaining) count = remaining;
        if (ring_size - (write - tail.load()) < count) return;
#ifdef EE186_FLAC
        const bool read_ok = flac.read(buffer + index * 2, count) == count;
#else
        UINT bytes = 0;
        const UINT requested = count * sizeof(Frame);
        const bool read_ok = f_read(&file, buffer + index * 2, requested, &bytes) == FR_OK &&
                             bytes == requested;
#endif
        if (!read_ok) {
            read_error = true;
            playing.store(false);
            return;
        }
        remaining -= count;
        head.store(write + count);
        if (!remaining) finished.store(true);
    }

    void preload(Deck &other)
    {
        while (remaining && !read_error && head.load() < ring_size) {
            // Load/cue runs in the foreground. Keep feeding the other deck
            // between reads so it can keep playing through this operation.
            if (other.playing.load()) other.fill();
            fill();
        }
    }

    Frame next()
    {
        if (!playing.load()) return {};
        const unsigned read = tail.load();
        if (read == head.load()) {
            if (!finished.load()) underrun.store(true);
            return {};
        }
        const unsigned index = (read % ring_size) * 2;
        const Frame sample{buffer[index], buffer[index + 1]};
        tail.store(read + 1);
        return sample;
    }
};

Deck decks[2];
FATFS filesystem;
bool mounted = false;
char drive[4];
#ifndef EE186_HOST_TEST
DaisySeed board;
SaiHandle audio;
DMA_BUFFER_MEM_SECTION int32_t rx_audio[dma_samples], tx_audio[dma_samples];
alignas(32) DMA_BUFFER_MEM_SECTION uint8_t rx_uart[64];
#endif
UartHandler uart;
uint8_t uart_queue[128];
std::atomic<unsigned> uart_head{0}, uart_tail{0};
std::atomic<unsigned> fade{50};
std::atomic<bool> tone{false};
MixParser parser{};

void render(int32_t *, int32_t *out, size_t size)
{
    static unsigned phase = 0;
    const unsigned balance = fade.load();
    const int scale_a = decks[0].gain.load() * (100 - balance);
    const int scale_b = decks[1].gain.load() * balance;
    const bool test = tone.load();
    for (size_t i = 0; i < size; i += 2) {
        if (test) {
            out[i] = phase % 96 < 48 ? 4096 : -4096;
            out[i + 1] = phase % 48 < 24 ? 4096 : -4096;
            phase = (phase + 1) % 96;
            continue;
        }
        const Frame a = decks[0].next();
        const Frame b = decks[1].next();
        out[i] = (a.left * scale_a + b.left * scale_b) / 10000;
        out[i + 1] = (a.right * scale_a + b.right * scale_b) / 10000;
    }
}

void receive(uint8_t *data, size_t size, void *, UartHandler::Result result)
{
    if (result != UartHandler::Result::OK) return;
    unsigned write = uart_head.load();
    while (size-- && write - uart_tail.load() < sizeof(uart_queue))
        uart_queue[write++ % sizeof(uart_queue)] = *data++;
    uart_head.store(write);
}

MixResult mount()
{
    if (mounted) return MIX_OK;
    if (FATFS_LinkDriver(&sd_spi::driver, drive) != 0) return MIX_SD_DRIVER;
    const FRESULT result = f_mount(&filesystem, drive, 1);
    mounted = result == FR_OK;
    if (!mounted) {
        f_mount(nullptr, drive, 0);
        FATFS_UnLinkDriver(drive);
    }
    if (mounted) return MIX_OK;
#ifndef EE186_HOST_TEST
    if (result == FR_NOT_READY) return sd_spi::failure;
    if (result == FR_NO_FILESYSTEM) return MIX_SD_FILESYSTEM;
#endif
    if (result == FR_DISK_ERR) return MIX_SD_SECTOR;
    return MIX_NO_CARD;
}

MixResult load(unsigned index, unsigned track_number)
{
    Deck &deck = decks[index];
    const MixResult mount_status = mount();
    if (mount_status != MIX_OK) return mount_status;
#ifdef EE186_FLAC
    const char *path = index == 0 ? "0:/DECKA.FLAC" : "0:/DECKB.FLAC";
    char numbered_path[] = "0:/TRACK000.FLAC";
    constexpr MixResult invalid_track = MIX_BAD_FLAC;
#else
    const char *path = index == 0 ? "0:/DECKA.WAV" : "0:/DECKB.WAV";
    char numbered_path[] = "0:/TRACK000.WAV";
    constexpr MixResult invalid_track = MIX_BAD_WAV;
#endif
    char *const digits = numbered_path + sizeof("0:/TRACK") - 1;
    if (track_number != 0) {
        digits[0] = '0' + track_number / 100;
        digits[1] = '0' + track_number / 10 % 10;
        digits[2] = '0' + track_number % 10;
        path = numbered_path;
    }

    FIL candidate{};
    FRESULT opened = f_open(&candidate, path, FA_READ);
    if (opened == FR_NO_FILE && track_number > 0 && track_number < 100) {
        // Keep padded names preferred when both forms are present.
        const char *unpadded = digits + (track_number < 10 ? 2 : 1);
        memmove(digits, unpadded, strlen(unpadded) + 1);
        opened = f_open(&candidate, path, FA_READ);
    }
    if (opened != FR_OK)
        return opened == FR_NO_FILE ? invalid_track : MIX_IO_ERROR;
#ifndef EE186_FLAC
    WavData wav;
    auto read = [&candidate](uint32_t offset, uint8_t *buffer, unsigned count) {
        UINT bytes = 0;
        return f_lseek(&candidate, offset) == FR_OK &&
               f_read(&candidate, buffer, count, &bytes) == FR_OK && bytes == count;
    };
    if (!parse_wav(read, f_size(&candidate), wav)) {
        f_close(&candidate);
        return invalid_track;
    }
    if (f_lseek(&candidate, wav.offset) != FR_OK) {
        f_close(&candidate);
        return MIX_IO_ERROR;
    }
#endif

    deck.close();
    // Transfer ownership of the read-only FatFs handle and its sector cache.
    deck.file = candidate;
    deck.open = true;
#ifdef EE186_FLAC
    if (!deck.flac.open(deck.file)) {
        deck.close();
        return invalid_track;
    }
    deck.track_number = track_number;
    deck.track_frames = deck.flac.frames();
#else
    deck.wav = wav;
    deck.track_frames = wav.size / sizeof(Frame);
#endif
    deck.reset_buffer();
    deck.preload(decks[1 - index]);
    return deck.read_error ? MIX_IO_ERROR : MIX_OK;
}

MixResult execute(uint8_t command, unsigned index, unsigned value)
{
    if (index >= 2) return MIX_BAD_COMMAND;
    Deck &deck = decks[index];
    switch (command) {
#ifndef EE186_HOST_TEST
        case MIX_SOURCE_WS: {
            // Read the physical PG9 input while SAI2 retains ownership of the pin.
            const uint32_t initial = GPIOG->IDR & GPIO_PIN_9;
            const uint32_t start = HAL_GetTick();
            while (HAL_GetTick() - start < 10) {
                if ((GPIOG->IDR & GPIO_PIN_9) != initial) return MIX_WS_TOGGLING;
            }
            return initial ? MIX_WS_HIGH : MIX_WS_LOW;
        }
#endif
        case MIX_LOAD: return load(index, value);
        case MIX_GAIN:
            if (value > 100) return MIX_BAD_COMMAND;
            deck.gain.store(value);
            return MIX_OK;
        case MIX_FADE:
            if (value > 100) return MIX_BAD_COMMAND;
            fade.store(value);
            return MIX_OK;
        case MIX_TONE:
            if (value > 1) return MIX_BAD_COMMAND;
            tone.store(value != 0);
            return MIX_OK;
        case MIX_PLAY:
            if (value != 0) {
                const MixResult loaded = load(index, value);
                if (loaded != MIX_OK) return loaded;
            }
            if (!deck.open) return MIX_EMPTY;
            if (deck.read_error) return MIX_IO_ERROR;
            if (deck.finished.load() && deck.head.load() == deck.tail.load()) return MIX_ENDED;
            deck.playing.store(true);
            return MIX_OK;
        case MIX_PAUSE:
            if (!deck.open) return MIX_EMPTY;
            deck.playing.store(false);
            return MIX_OK;
        case MIX_CUE:
            if (value != 0) return load(index, value);
            if (!deck.open) return MIX_EMPTY;
#ifdef EE186_FLAC
            return load(index, deck.track_number);
#else
            deck.playing.store(false);
            deck.read_error = f_lseek(&deck.file, deck.wav.offset) != FR_OK;
            deck.reset_buffer();
            deck.preload(decks[1 - index]);
            return deck.read_error ? MIX_IO_ERROR : MIX_OK;
#endif
        case MIX_STATUS:
            if (!deck.open) return MIX_EMPTY;
            if (deck.read_error) return MIX_IO_ERROR;
            if (deck.underrun.exchange(false)) return MIX_UNDERRUN;
            if (deck.finished.load() && deck.head.load() == deck.tail.load()) return MIX_ENDED;
            return deck.playing.load() ? MIX_PLAYING : MIX_PAUSED;
        default: return MIX_BAD_COMMAND;
    }
}

void service_control()
{
    unsigned read = uart_tail.load();
    while (read != uart_head.load()) {
        const uint8_t byte = uart_queue[read++ % sizeof(uart_queue)];
        uart_tail.store(read);
        if (!mix_feed(&parser, byte)) continue;
        uint8_t *packet = parser.data;
	uint8_t response_value = 0;

	if (packet[1] == MIX_DIAG) {
	#ifndef EE186_HOST_TEST
    	switch (packet[4]) {
        	case 0:
            		response_value = (sd_spi::last_failed_sector >> 0) & 0xff;
            		break;
        	case 1:
            		response_value = (sd_spi::last_failed_sector >> 8) & 0xff;
            		break;
        	case 2:
            		response_value = (sd_spi::last_failed_sector >> 16) & 0xff;
            		break;
        	case 3:
            		response_value = (sd_spi::last_failed_sector >> 24) & 0xff;
            		break;
        	case 4:
            		response_value = sd_spi::last_command_response;
            		break;
        	case 5:
            		response_value = sd_spi::last_data_token;
            		break;
        	case 6:
            		response_value = sd_spi::last_transfer_ok ? 1 : 0;
            		break;
		case 7:
    			response_value = sd_spi::last_hal_status;
    			break;

		case 8:
    			response_value = sd_spi::last_hal_error & 0xff;
    			break;

		case 9:
    			response_value = (sd_spi::last_hal_error >> 8) & 0xff;
    			break;
        	default:
            		response_value = 0xff;
            		break;
    	}
	#else
    		response_value = 0xff;
	#endif
	} else {
    		response_value = execute(packet[1], packet[3], packet[4]);
	}

	uint8_t reply[MIX_PACKET_SIZE];
	mix_packet(reply, MIX_REPLY, packet[2], packet[3], response_value);
	uart.BlockingTransmit(reply, sizeof(reply), 10);
	return;
    }
}

#ifndef EE186_HOST_TEST
bool listen()
{
    return uart.DmaListenStart(rx_uart, sizeof(rx_uart), receive, nullptr)
           == UartHandler::Result::OK;
}

bool start_uart()
{
    UartHandler::Config cfg;
    cfg.periph = UartHandler::Config::Peripheral::USART_1;
    cfg.mode = UartHandler::Config::Mode::TX_RX;
    cfg.baudrate = 115200;
    cfg.pin_config = {seed::D13, seed::D14};
    if (uart.Init(cfg) != UartHandler::Result::OK) return false;

    GPIO_InitTypeDef rx{};
    rx.Pin = GPIO_PIN_7;
    rx.Mode = GPIO_MODE_AF_PP;
    rx.Pull = GPIO_PULLUP;
    rx.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOB, &rx);
    return listen();
}

bool start_audio()
{
    using Config = SaiHandle::Config;
    Config cfg{};
    cfg.periph = Config::Peripheral::SAI_2;
    cfg.sr = Config::SampleRate::SAI_48KHZ;
    cfg.bit_depth = Config::BitDepth::SAI_16BIT;
    cfg.a_sync = Config::Sync::SLAVE;
    cfg.b_sync = Config::Sync::MASTER;
    cfg.a_dir = Config::Direction::RECEIVE;
    cfg.b_dir = Config::Direction::TRANSMIT;
    // libDaisy uses block A RX DMA to time the callback. No external A input
    // or MCLK is needed, so reuse the SD_B pin in those configuration fields.
    cfg.pin_config = {seed::D25, seed::D27, seed::D28, seed::D25, seed::D25};
    std::fill_n(tx_audio, dma_samples, 0);
    return audio.Init(cfg) == SaiHandle::Result::OK &&
           audio.StartDma(rx_audio, tx_audio, dma_samples, render) == SaiHandle::Result::OK;
}
#endif
}

#ifndef EE186_HOST_TEST
int main()
{
    board.Init();
    if (!start_uart() || !start_audio()) {
        for (;;) {
            board.SetLed(true);
            System::Delay(100);
            board.SetLed(false);
            System::Delay(100);
        }
    }
    board.SetLed(true);
    for (;;) {
        for (Deck &deck : decks) deck.fill();
        if (!uart.IsListening()) {
            uart.DmaListenStop();
            uart_tail.store(uart_head.load());
            parser.used = 0;
            if (!listen()) uart.DmaListenStop();
        }
        service_control();
    }
}
#endif
