#include <algorithm>
#include <atomic>
#include <cmath>
#ifdef EE186_HOST_TEST
#include "mixer_host_io.h"
#else
#include "daisy_seed.h"
#include "sd_spi.h"
#endif
#include "mixer_protocol.h"
#include "wav_reader.h"

namespace {
using namespace daisy;

// Mixer settings:
// At 48 kHz, 8192 / 48000 seconds is about 171 ms of audio per deck to cover SD read delays.
// Each stereo frame is 4 bytes, so 8192 * 4 = 32768 bytes (32 KiB) per deck.
constexpr unsigned ring_size = 8192;

// 512 frames * 4 bytes = 2048 bytes, or four sectors' worth per full refill.
// Reading in batches lets both decks take turns refilling.
constexpr unsigned refill_frames = 512;

// 512 samples / 2 DMA halves / 2 channels = 128 stereo frames per half.
// 128 / 48000 seconds is about 2.67 ms between render callbacks.
constexpr unsigned dma_samples = 512;

// In Q16, 2^16 = 65536 gives one source frame per output frame (1x speed).
// Half that step, 65536 / 2 = 32768, gives 0.5x speed.
constexpr unsigned rate_one = 65536;

// 48000 frames per second * 0.020 seconds = 960 frames.
// Spreading gain and EQ changes over 20 ms reduces clicks.
constexpr unsigned ramp_frames = 960;

// Every SD track (TRACK1-5, and DECKA/DECKB as copies of 1 and 2) was time-stretched to
// 130 BPM and trimmed to start on its first downbeat, so frame 0 is beat 1 of bar 1.
// MIX_BPM overrides this for a track prepared differently.
constexpr unsigned track_bpm = 130;

// One 4/4 bar lasts 4 beats * 60 s * 48000 frames / BPM source frames.
constexpr double bar_frames_bpm = 4 * 60 * 48000.0;

// A synced deck that is already playing rejoins 12000 / 48000 = 250 ms after the sync
// request, which leaves time to refill its buffer from the new position.
constexpr unsigned join_lead = 12000;

// A joining point closer than 480 frames (10 ms) waits for the next bar instead.
constexpr unsigned join_margin = 480;

constexpr char track_extension[] = ".WAV";

// One instant of stereo audio, with one sample for each channel.
struct Frame { int16_t left, right; };
// Each WAV frame contains one 16-bit sample per channel.
static_assert(sizeof(Frame) == 4, "PCM frame must be four bytes");

// Changes a volume or EQ setting gradually to reduce clicks.
struct SmoothLevel {
    // Start with no active ramp. Remaining counts the output frames left in the ramp.
    float current, target, increment = 0.0f;
    unsigned remaining = 0;

    // Begin at the requested level so the first sample uses that setting.
    explicit SmoothLevel(float initial) : current(initial), target(initial) {}

    void set(float value, bool reset);
    float next();
};

// Adjusts the bass, midrange, and treble of one deck.
struct Equalizer {
    // Keep separate filter history for left and right. Zero band adjustments give a flat response.
    float bass[2]{}, upper[2]{};
    SmoothLevel low{0.0f}, mid{0.0f}, high{0.0f};

    Frame process(Frame input);
};

// Holds one deck's track, buffered audio, and playback settings.
struct Deck {
    FIL file;
    WavData wav;
    unsigned track_number = 0;  // Track ID 0 is reserved for the default deck filenames.
    uint64_t track_frames = 0;
    int16_t buffer[ring_size * 2];
    std::atomic<unsigned> head{0}, tail{0};
    std::atomic<bool> playing{false}, finished{false}, underrun{false};
    std::atomic<unsigned> gain{100};  // 100% is unity deck gain on the 0 to 100 control scale.
    std::atomic<unsigned> eq_target[3]{{50}, {50}, {50}};  // Low, mid and high start at their flat midpoint.
    std::atomic<bool> reset_controls{true};
    SmoothLevel volume{100.0f};  // Start the smoothed gain at the same level as the control.
    Equalizer eq;
    unsigned bpm = 0;  // Zero means unset. Foreground control owns the original BPM.
    std::atomic<unsigned> rate{rate_one};
    unsigned fraction = 0;  // Source position between frames, owned by the renderer.
    uint64_t start_frame = 0;  // Track frame at buffer position 0, set when the deck seeks.
    bool synced = false;       // Follows the other deck's tempo and starts on its bar phase.
    std::atomic<bool> armed{false};  // Waiting for the other deck to reach join_at.
    uint64_t join_at = 0;            // Other deck's track frame at which this deck starts.
    uint64_t remaining = 0;
    bool open = false;
    bool read_error = false;

    void close();
    void reset_buffer();
    void prepare_controls();
    void fill();
    void preload(Deck &other);
    Frame next(unsigned step);
    // Track frame that plays next. The renderer's sub-frame fraction is ignored.
    uint64_t position() const { return start_frame + tail.load(); }
};

// Shared mixer state.
Deck decks[2];  // Deck A is index 0 and Deck B is index 1.
FATFS filesystem;
bool mounted = false;
char drive[4];  // FatFs writes the drive path (for example, "0:/") plus its terminator.
uint8_t library[MIX_LIBRARY_BYTES];
UartHandler uart;
uint8_t uart_queue[128];  // Queue two DMA buffers' worth while the foreground services the SD card.
std::atomic<unsigned> uart_head{0}, uart_tail{0};
std::atomic<unsigned> fade{50};  // The centered fader gives both decks equal weight at startup.
std::atomic<bool> tone{false};
MixParser parser{};

}  // namespace

// Daisy hardware setup and diagnostics. Host tests supply simulated replies below.
#ifndef EE186_HOST_TEST
namespace {
using TrackDirectory = DIR;
DaisySeed board;
SaiHandle audio;
DMA_BUFFER_MEM_SECTION int32_t rx_audio[dma_samples], tx_audio[dma_samples];
// Align to the 32-byte cache line. A 64-byte DMA buffer holds several seven-byte commands.
alignas(32) DMA_BUFFER_MEM_SECTION uint8_t rx_uart[64];

// Shared audio and serial functions used by the Daisy hardware setup below.
void render(int32_t *, int32_t *out, size_t size);
void receive(uint8_t *data, size_t size, void *, UartHandler::Result result);
void service_control();

// Turn an SD card or filesystem error into a status the Nucleo can report.
MixResult mount_error(FRESULT result)
{
    if (result == FR_NOT_READY) return sd_spi::failure;
    if (result == FR_NO_FILESYSTEM) return MIX_SD_FILESYSTEM;
    return result == FR_DISK_ERR ? MIX_SD_SECTOR : MIX_NO_CARD;
}

// Check whether the I2S left/right clock is toggling or holding one level.
MixResult word_select_state()
{
    // Read the physical PG9 input while SAI2 retains ownership of the pin.
    const uint32_t initial = GPIOG->IDR & GPIO_PIN_9;
    const uint32_t start = HAL_GetTick();
    // A 10 ms observation window covers hundreds of cycles at 48 kHz.
    while (HAL_GetTick() - start < 10) {
        if ((GPIOG->IDR & GPIO_PIN_9) != initial) return MIX_WS_TOGGLING;
    }
    return initial ? MIX_WS_HIGH : MIX_WS_LOW;
}

// Read one byte of SD error details for the serial diagnostics.
uint8_t read_sd_diagnostic(unsigned field)
{
    switch (field) {
        case MIX_DIAG_SECTOR_BYTE_0:
            return sd_spi::last_failed_sector & 0xff;
        case MIX_DIAG_SECTOR_BYTE_1:
            return (sd_spi::last_failed_sector >> 8) & 0xff;
        case MIX_DIAG_SECTOR_BYTE_2:
            return (sd_spi::last_failed_sector >> 16) & 0xff;
        case MIX_DIAG_SECTOR_BYTE_3:
            return (sd_spi::last_failed_sector >> 24) & 0xff;
        case MIX_DIAG_COMMAND_RESPONSE:
            return sd_spi::last_command_response;
        case MIX_DIAG_DATA_TOKEN:
            return sd_spi::last_data_token;
        case MIX_DIAG_TRANSFER_OK:
            return sd_spi::last_transfer_ok ? 1 : 0;
        case MIX_DIAG_HAL_STATUS:
            return sd_spi::last_hal_status;
        case MIX_DIAG_HAL_ERROR_LO:
            return sd_spi::last_hal_error & 0xff;
        case MIX_DIAG_HAL_ERROR_HI:
            return (sd_spi::last_hal_error >> 8) & 0xff;
        default:
            return 0xff;
    }
}

// Start collecting incoming serial commands in the UART receive buffer.
bool listen()
{
    return uart.DmaListenStart(rx_uart, sizeof(rx_uart), receive, nullptr)
           == UartHandler::Result::OK;
}

// Set the UART pins and baud rate for the Nucleo control link.
bool start_uart()
{
    UartHandler::Config cfg;
    cfg.periph = UartHandler::Config::Peripheral::USART_1;
    cfg.mode = UartHandler::Config::Mode::TX_RX;
    // Match the Nucleo's 115200 baud link on PB6 TX and PB7 RX.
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

// Set up the I2S link and start sending stereo audio in blocks using DMA.
bool start_audio()
{
    using Config = SaiHandle::Config;
    Config cfg{};
    cfg.periph = Config::Peripheral::SAI_2;
    // The WAV format and Nucleo's I2S receiver both use 48 kHz, 16-bit stereo PCM.
    cfg.sr = Config::SampleRate::SAI_48KHZ;
    cfg.bit_depth = Config::BitDepth::SAI_16BIT;
    cfg.a_sync = Config::Sync::SLAVE;
    cfg.b_sync = Config::Sync::MASTER;
    cfg.a_dir = Config::Direction::RECEIVE;
    cfg.b_dir = Config::Direction::TRANSMIT;
    // libDaisy uses block A RX DMA to time the callback. No external A input
    // or MCLK is needed, so reuse the SD_B pin in those configuration fields.
    cfg.pin_config = {seed::D25, seed::D27, seed::D28, seed::D25, seed::D25};
    // Send silence until the first render callback fills the output buffer.
    std::fill_n(tx_audio, dma_samples, 0);
    return audio.Init(cfg) == SaiHandle::Result::OK &&
           audio.StartDma(rx_audio, tx_audio, dma_samples, render) == SaiHandle::Result::OK;
}
}  // namespace

// Start the Daisy, then keep both decks supplied with audio and handle commands.
int main()
{
    board.Init();
    if (!start_uart() || !start_audio()) {
        // A 5 Hz blink (100 ms on and 100 ms off) flags an initialization error.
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
#else
namespace {
// Turn filesystem errors in the test build into mixer status codes.
MixResult mount_error(FRESULT result)
{
    return result == FR_DISK_ERR ? MIX_SD_SECTOR : MIX_NO_CARD;
}

// Report the I2S clock check as unsupported in the host test.
MixResult word_select_state()
{
    return MIX_BAD_COMMAND;
}

// Return the placeholder value for SD diagnostic details in the host test.
uint8_t read_sd_diagnostic(unsigned)
{
    return 0xff;
}
}  // namespace
#endif

namespace {

// Apply the level immediately on reset or ease toward it during playback.
inline void SmoothLevel::set(float value, bool reset)
{
    if (reset) {
        current = target = value;
        remaining = 0;
    } else if (value != target) {
        target = value;
        increment = (target - current) * (1.0f / ramp_frames);
        remaining = ramp_frames;
    }
}

// Take one step toward the requested level and return the level for this frame.
inline float SmoothLevel::next()
{
    if (remaining) current = --remaining ? current + increment : target;
    return current;
}

// Adjust the three bands for both channels and keep boosted peaks in range.
inline Frame Equalizer::process(Frame input)
{
    const float lo = low.next(), mi = mid.next(), hi = high.next();
    const int16_t samples[] = {input.left, input.right};
    int16_t pcm[2];
    for (unsigned channel = 0; channel < 2; ++channel) {
        const float sample = samples[channel];
        // At 48 kHz, 1 - exp(-2*pi*cutoff/48000) gives these coefficients
        // for the first-order splits at 250 Hz and 3 kHz.
        bass[channel] += 0.0321951f * (sample - bass[channel]);
        upper[channel] += 0.3247681f * (sample - upper[channel]);
        float shaped = sample + lo * bass[channel]
                              + mi * (upper[channel] - bass[channel])
                              + hi * (sample - upper[channel]);
        if (lo != 0 || mi != 0 || hi != 0) {
            // Start soft limiting at 87.5% of full scale. The remaining
            // 4,095 counts bring the upper limit to 32,767 for signed 16-bit PCM.
            constexpr float knee = 28672.0f, room = 4095.0f;
            const bool negative = shaped < 0;
            const float magnitude = negative ? -shaped : shaped;
            if (magnitude > knee) {
                const float excess = magnitude - knee;
                const float limited = knee + room * excess / (room + excess);
                shaped = negative ? -limited : limited;
            }
        }
        pcm[channel] = static_cast<int16_t>(shaped);
    }
    return {pcm[0], pcm[1]};
}

// Stop playback, close the WAV file, and clear the deck's track information.
inline void Deck::close()
{
    playing.store(false);
    if (open) f_close(&file);
    open = false;
    read_error = false;
    track_number = 0;
    track_frames = 0;
    start_frame = 0;
    bpm = 0;
    synced = false;
    rate.store(rate_one);
    reset_buffer();
}

// Mark the deck's audio buffer as empty so it can be filled again.
inline void Deck::reset_buffer()
{
    head.store(0);
    tail.store(0);
    finished.store(false);
    underrun.store(false);
    armed.store(false);
    remaining = track_frames - start_frame;
    reset_controls.store(true);
}

// Pick up the latest volume and EQ settings before mixing the next block.
inline void Deck::prepare_controls()
{
    const bool reset = reset_controls.exchange(false);
    if (reset) {
        fraction = 0;
        for (float &state : eq.bass) state = 0.0f;
        for (float &state : eq.upper) state = 0.0f;
    }
    volume.set(gain.load(), reset);
    // Each knob step is 1/50 of the band adjustment, from -1 to +1 with 50 flat.
    eq.low.set((static_cast<int>(eq_target[0].load()) - 50) * 0.02f, reset);
    eq.mid.set((static_cast<int>(eq_target[1].load()) - 50) * 0.02f, reset);
    eq.high.set((static_cast<int>(eq_target[2].load()) - 50) * 0.02f, reset);
}

// Read another batch of song samples from the SD card when the buffer has room.
inline void Deck::fill()
{
    if (!open || read_error || !remaining) return;
    const unsigned write = head.load();
    const unsigned index = write % ring_size;
    unsigned count = std::min(refill_frames, ring_size - index);
    if (count > remaining) count = remaining;
    if (ring_size - (write - tail.load()) < count) return;
    UINT bytes = 0;
    const UINT requested = count * sizeof(Frame);
    const bool read_ok = f_read(&file, buffer + index * 2, requested, &bytes) == FR_OK &&
                         bytes == requested;
    if (!read_ok) {
        read_error = true;
        playing.store(false);
        return;
    }
    remaining -= count;
    head.store(write + count);
    if (!remaining) finished.store(true);
}

// Buffer audio ahead of playback while keeping the other deck supplied.
inline void Deck::preload(Deck &other)
{
    while (remaining && !read_error && head.load() < ring_size) {
        // Load/cue runs in the foreground. Keep feeding the other deck
        // between reads so it can keep playing through this operation.
        if (other.playing.load()) other.fill();
        fill();
    }
}

// Fetch the next stereo sample pair at this deck's chosen playback speed.
inline Frame Deck::next(unsigned step)
{
    const unsigned read = tail.load();
    const unsigned available = head.load() - read;
    const unsigned position = fraction + step;
    const unsigned advance = position / rate_one;
    // Interpolation needs the current frame plus its neighbor at fractional positions.
    const unsigned needed = std::max(advance, fraction ? 2U : 1U);
    if (available < needed && !finished.load()) {
        underrun.store(true);
        return {};
    }
    if (!available) return {};

    const unsigned index = (read % ring_size) * 2;
    Frame sample{buffer[index], buffer[index + 1]};
    if (fraction && available > 1) {
        const unsigned following = ((read + 1) % ring_size) * 2;
        // Blend neighboring samples when the playback position falls between them.
        const auto interpolate = [this](int32_t from, int32_t to) -> int16_t {
            return from + (static_cast<int64_t>(to - from) * fraction) / rate_one;
        };
        sample.left = interpolate(sample.left, buffer[following]);
        sample.right = interpolate(sample.right, buffer[following + 1]);
    }
    fraction = position % rate_one;
    tail.store(read + std::min(advance, available));
    return sample;
}

// Start an armed deck once the other deck reaches its joining frame.
inline bool join(Deck &deck, const Deck &reference)
{
    if (!deck.armed.load() || reference.position() < deck.join_at) return false;
    deck.armed.store(false);
    deck.playing.store(true);
    return true;
}

// Fill the next stereo output block with the deck mix or the test tones.
void render(int32_t *, int32_t *out, size_t size)
{
    static unsigned phase = 0;
    const unsigned balance = fade.load();
    const bool test = tone.load();
    bool playing_a = decks[0].playing.load();
    bool playing_b = decks[1].playing.load();
    const unsigned rate_a = decks[0].rate.load();
    const unsigned rate_b = decks[1].rate.load();
    for (auto &deck : decks) deck.prepare_controls();
    for (size_t i = 0; i < size; i += 2) {
        if (test) {
            // At 48 kHz, periods of 96 and 48 frames give 500 Hz left and 1 kHz right.
            // Switch sign halfway through each period at one-eighth full scale (4,096).
            out[i] = phase % 96 < 48 ? 4096 : -4096;
            out[i + 1] = phase % 48 < 24 ? 4096 : -4096;
            phase = (phase + 1) % 96;
            continue;
        }
        // Check every frame so a synced deck starts on the exact frame of its bar phase.
        if (!playing_a && playing_b) playing_a = join(decks[0], decks[1]);
        if (!playing_b && playing_a) playing_b = join(decks[1], decks[0]);
        const Frame a = playing_a ? decks[0].eq.process(decks[0].next(rate_a)) : Frame{};
        const Frame b = playing_b ? decks[1].eq.process(decks[1].next(rate_b)) : Frame{};
        // Deck gain and crossfader weight are both percentages, so divide by 100 * 100.
        const int scale_a = static_cast<int>(decks[0].volume.next() * (100 - balance));
        const int scale_b = static_cast<int>(decks[1].volume.next() * balance);
        out[i] = (a.left * scale_a + b.left * scale_b) / 10000;
        out[i + 1] = (a.right * scale_a + b.right * scale_b) / 10000;
    }
}

// Queue incoming serial bytes so the main loop can handle the commands.
void receive(uint8_t *data, size_t size, void *, UartHandler::Result result)
{
    if (result != UartHandler::Result::OK) return;
    unsigned write = uart_head.load();
    while (size-- && write - uart_tail.load() < sizeof(uart_queue))
        uart_queue[write++ % sizeof(uart_queue)] = *data++;
    uart_head.store(write);
}

// Connect the mixer to the SD card and check that its files can be accessed.
MixResult mount()
{
    if (mounted) return MIX_OK;
    if (FATFS_LinkDriver(&sd_spi::driver, drive) != 0) return MIX_SD_DRIVER;
    // Immediate mount checks the card now so the load command can report failure.
    const FRESULT result = f_mount(&filesystem, drive, 1);
    mounted = result == FR_OK;
    if (mounted) return MIX_OK;

    f_mount(nullptr, drive, 0);
    FATFS_UnLinkDriver(drive);
    return mount_error(result);
}

// Get the song number from a filename like TRACK007.WAV. Zero means the name was skipped.
unsigned numbered_track(const char *name)
{
    // Match filenames regardless of whether the letters are uppercase or lowercase.
    const auto uppercase = [](char letter) {
        return letter >= 'a' && letter <= 'z' ? letter - ('a' - 'A') : letter;
    };
    const char *prefix = "TRACK";
    while (*prefix) {
        if (uppercase(*name++) != *prefix++)
            return 0;
    }
    const bool leading_zero = *name == '0';
    unsigned number = 0, digits = 0;
    // The track ID occupies one byte. Accept 1 to 255, with optional padding to three digits.
    while (*name >= '0' && *name <= '9' && digits < 3) {
        number = number * 10 + (*name++ - '0');
        ++digits;
    }
    if (!number || number > 255 || (leading_zero && digits != 3)) return 0;
    for (const char *extension = track_extension; ; ++extension)
        if (uppercase(*name++) != *extension)
            return 0;
        else if (!*extension)
            return number;
}

// Scan the SD card's root folder and remember which numbered tracks are available.
MixResult scan_library()
{
    const MixResult mounted_status = mount();
    if (mounted_status != MIX_OK) return mounted_status;

    TrackDirectory directory{};
    if (f_opendir(&directory, "0:/") != FR_OK) return MIX_IO_ERROR;
    uint8_t found[MIX_LIBRARY_BYTES]{};
    FILINFO entry{};
    FRESULT status;
    for (;;) {
        // Directory reads share the SD bus with audio refills.
        for (auto &deck : decks)
            if (deck.playing.load()) deck.fill();
        status = f_readdir(&directory, &entry);
        if (status != FR_OK || !entry.fname[0]) break;
        if (entry.fattrib & AM_DIR) continue;
        const unsigned track = numbered_track(entry.fname);
        // Pack eight track-presence flags per byte for the library replies.
        if (track) found[track / 8] |= 1U << (track % 8);
    }
    f_closedir(&directory);
    if (status != FR_OK) return MIX_IO_ERROR;
    memcpy(library, found, sizeof(library));
    return MIX_OK;
}

// Open the requested WAV file, check its format, and prefill the selected deck.
MixResult load(unsigned index, unsigned track_number)
{
    Deck &deck = decks[index];
    const MixResult mount_status = mount();
    if (mount_status != MIX_OK) return mount_status;
    const char *path = index == 0 ? "0:/DECKA.WAV" : "0:/DECKB.WAV";
    // Build the three-digit filename in place by filling the hundreds, tens and ones.
    char numbered_path[] = "0:/TRACK000.WAV";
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
        // Prefer the padded filename. Below 100, skip one or two zeros for the fallback.
        const char *unpadded = digits + (track_number < 10 ? 2 : 1);
        memmove(digits, unpadded, strlen(unpadded) + 1);
        opened = f_open(&candidate, path, FA_READ);
    }
    if (opened != FR_OK)
        return opened == FR_NO_FILE ? MIX_BAD_WAV : MIX_IO_ERROR;

    WavData wav;
    // Read exactly the bytes the WAV parser requests at a given file position.
    auto read = [&candidate](uint32_t offset, uint8_t *buffer, unsigned count) {
        UINT bytes = 0;
        return f_lseek(&candidate, offset) == FR_OK &&
               f_read(&candidate, buffer, count, &bytes) == FR_OK && bytes == count;
    };
    if (!parse_wav(read, f_size(&candidate), wav)) {
        f_close(&candidate);
        return MIX_BAD_WAV;
    }
    if (f_lseek(&candidate, wav.offset) != FR_OK) {
        f_close(&candidate);
        return MIX_IO_ERROR;
    }

    deck.close();
    decks[1 - index].armed.store(false);
    // Transfer ownership of the read-only FatFs handle and its sector cache.
    deck.file = candidate;
    deck.open = true;
    deck.wav = wav;
    deck.track_frames = wav.size / sizeof(Frame);
    deck.track_number = track_number;
    deck.reset_buffer();
    deck.preload(decks[1 - index]);
    if (deck.read_error) return MIX_IO_ERROR;
    deck.bpm = track_bpm;
    return MIX_OK;
}

// Report whether the deck is empty, playing, paused, finished, or has a read error.
MixResult deck_state(const Deck &deck)
{
    if (!deck.open) return MIX_EMPTY;
    if (deck.read_error) return MIX_IO_ERROR;
    if (deck.finished.load() && deck.head.load() == deck.tail.load()) return MIX_ENDED;
    return deck.playing.load() ? MIX_PLAYING : MIX_PAUSED;
}

// Move to a track frame (0 is the start) and, when requested, keep an already playing deck going.
MixResult seek_deck(unsigned index, uint64_t frame, bool preserve_playback)
{
    Deck &deck = decks[index];
    if (!deck.open) return MIX_EMPTY;
    if (frame >= deck.track_frames) return MIX_ENDED;
    const bool resume = preserve_playback && deck_state(deck) == MIX_PLAYING;
    deck.playing.store(false);
    // A deck waiting to join this one would start at the wrong point after the jump.
    decks[1 - index].armed.store(false);
    deck.read_error = f_lseek(&deck.file, deck.wav.offset + frame * sizeof(Frame)) != FR_OK;
    deck.start_frame = frame;
    deck.reset_buffer();
    deck.preload(decks[1 - index]);
    const MixResult result = deck.read_error ? MIX_IO_ERROR : MIX_OK;
    if (result == MIX_OK && resume) deck.playing.store(true);
    return result;
}

// Fraction of a bar, 0 to just under 1, at a track frame. 0 is a downbeat.
inline double bar_phase(double frame, double bar)
{
    const double bars = frame / bar;
    return bars - std::floor(bars);
}

// Line up this deck's downbeats with the playing deck's. The deck is armed and the
// renderer starts it on the frame where the other deck reaches the same point in its bar.
// Without seek, a paused deck keeps its position, so a deck cued to beat 1 enters on the
// other deck's next downbeat. With seek, a playing deck jumps to the bar position the other
// deck will reach in join_lead frames, so it goes silent only while its buffer refills.
MixResult phase_lock(unsigned index, bool seek)
{
    Deck &deck = decks[index];
    const Deck &reference = decks[1 - index];
    const double deck_bar = bar_frames_bpm / deck.bpm;
    const double reference_bar = bar_frames_bpm / reference.bpm;
    const double deck_speed = deck.rate.load() / double(rate_one);
    const double reference_speed = reference.rate.load() / double(rate_one);
    if (seek) {
        const double phase = bar_phase(reference.position() + join_lead * reference_speed,
                                       reference_bar);
        // Choose the matching point nearest to where this deck would have been by then.
        const double natural = deck.position() + join_lead * deck_speed;
        double target = (std::round(natural / deck_bar - phase) + phase) * deck_bar;
        if (target < 0) target += deck_bar;
        const MixResult moved = seek_deck(index, static_cast<uint64_t>(target + 0.5), false);
        if (moved != MIX_OK) return moved;
    }
    // Measure after any refill, so a slow SD read only delays the start to a later bar.
    const double earliest = reference.position() + join_margin * reference_speed;
    double wait = bar_phase(deck.position(), deck_bar) - bar_phase(earliest, reference_bar);
    if (wait < 0) wait += 1;
    deck.join_at = static_cast<uint64_t>(earliest + wait * reference_bar + 0.5);
    deck.armed.store(true);
    return MIX_OK;
}

// Find an available deck for a numbered song and play it if requested.
MixResult auto_load(unsigned track, bool start)
{
    if (!track) return MIX_BAD_COMMAND;
    int available = -1;  // Negative until a free deck is found. Valid indexes are 0 and 1.
    for (unsigned i = 0; i < 2; ++i) {
        const auto state = deck_state(decks[i]);
        if (state == MIX_PLAYING) continue;
        if (available < 0 || (deck_state(decks[available]) == MIX_PAUSED && state != MIX_PAUSED))
            available = i;
        if (start && state == MIX_PAUSED && decks[i].track_number == track) {
            decks[i].playing.store(true);
            return i == 0 ? MIX_ASSIGNED_A : MIX_ASSIGNED_B;
        }
    }
    if (available < 0) return MIX_DECKS_BUSY;
    const MixResult loaded = load(available, track);
    if (loaded != MIX_OK) return loaded;
    if (start) decks[available].playing.store(true);
    return available == 0 ? MIX_ASSIGNED_A : MIX_ASSIGNED_B;
}

// Return the track number or the deck state and audio level for the OLED display.
uint8_t panel_status(const Deck &deck, unsigned field)
{
    if (field == MIX_PANEL_TRACK) return deck.track_number;
    // Use 0xff to report an unsupported panel field.
    if (field != MIX_PANEL_STATUS_PEAK) return 0xff;
    const MixResult state = deck_state(deck);
    unsigned peak = 0;
    if (state == MIX_PLAYING || state == MIX_PAUSED) {
        const unsigned tail = deck.tail.load();
        // Look ahead about 21 ms at 48 kHz. Check every eighth frame to cap the work at 128 frames.
        const unsigned count = std::min(1024U, deck.head.load() - tail);
        for (unsigned i = 0; i < count; i += 8) {
            const unsigned pos = ((tail + i) % ring_size) * 2;
            for (unsigned channel = 0; channel < 2; ++channel) {
                const int sample = deck.buffer[pos + channel];
                peak = std::max(peak, static_cast<unsigned>(sample < 0 ? -sample : sample));
            }
        }
    }
    // Store deck state in the upper four bits and a level capped at 15 in the lower four.
    // Each level step is 2,048 PCM counts. Adding 1,023 rounds to the nearest step with ties down.
    return (state << 4) | std::min(15U, (peak + 1023U) >> 11);
}

// Run one mixer command from the Nucleo and return its result.
MixResult execute(uint8_t command, unsigned index, unsigned value)
{
    if (index >= 2) return MIX_BAD_COMMAND;
    Deck &deck = decks[index];
    switch (command) {
        case MIX_SOURCE_WS: return word_select_state();
        case MIX_LOAD: return load(index, value);
        case MIX_AUTO_PLAY: return auto_load(value, true);
        case MIX_AUTO_CUE: return auto_load(value, false);
        case MIX_GAIN:
            if (value > 100) return MIX_BAD_COMMAND;
            deck.gain.store(value);
            return MIX_OK;
        case MIX_LOW:
        case MIX_MID:
        case MIX_HIGH:
            if (value > 100) return MIX_BAD_COMMAND;
            deck.eq_target[command - MIX_LOW].store(value);
            return MIX_OK;
        case MIX_BPM:
            if (!deck.open) return MIX_EMPTY;
            if (value < MIX_BPM_MIN || value > MIX_BPM_MAX) return MIX_BAD_COMMAND;
            deck.bpm = value;
            deck.synced = false;
            deck.rate.store(rate_one);
            return MIX_OK;
        case MIX_TEMPO_SYNC: {
            const Deck &reference = decks[1 - index];
            if (!deck.open || !reference.open) return MIX_EMPTY;
            if (!deck.bpm || !reference.bpm) return MIX_BPM_UNKNOWN;
            const unsigned target = reference.bpm * reference.rate.load();
            // Add half the divisor to round to the nearest Q16 playback step.
            const unsigned new_rate = (target + deck.bpm / 2) / deck.bpm;
            // Allow half speed through double speed to bound the pitch change and SD read demand.
            if (new_rate < rate_one / 2 || new_rate > rate_one * 2) return MIX_TEMPO_RANGE;
            deck.rate.store(new_rate);
            deck.synced = true;
            // A deck that is already playing alongside the other jumps onto its bar phase.
            // A paused deck locks when it starts (see MIX_PLAY).
            if (deck_state(deck) == MIX_PLAYING && deck_state(reference) == MIX_PLAYING)
                return phase_lock(index, true);
            return MIX_OK;
        }
        case MIX_TEMPO_RESET:
            if (!deck.open) return MIX_EMPTY;
            deck.synced = false;
            deck.rate.store(rate_one);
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
        case MIX_PLAY_PAUSE: {
            if (command == MIX_PLAY && value != 0) {
                const MixResult loaded = load(index, value);
                if (loaded != MIX_OK) return loaded;
            }
            // A second press cancels a start that is still waiting for the downbeat.
            const bool was_armed = deck.armed.exchange(false);
            const MixResult state = deck_state(deck);
            if (state != MIX_PLAYING && state != MIX_PAUSED) return state;
            if (was_armed && command == MIX_PLAY_PAUSE && state == MIX_PAUSED) return MIX_PAUSED;
            const bool start = command == MIX_PLAY || state == MIX_PAUSED;
            const MixResult reply = command == MIX_PLAY ? MIX_OK : start ? MIX_PLAYING : MIX_PAUSED;
            // A synced deck waits for the bar position that matches its own.
            if (start && state == MIX_PAUSED && deck.synced &&
                deck_state(decks[1 - index]) == MIX_PLAYING) {
                const MixResult locked = phase_lock(index, false);
                return locked == MIX_OK ? reply : locked;
            }
            deck.playing.store(start);
            return reply;
        }
        case MIX_PAUSE:
            if (!deck.open) return MIX_EMPTY;
            deck.armed.store(false);
            deck.playing.store(false);
            return MIX_OK;
        case MIX_CUE:
            return value ? load(index, value) : seek_deck(index, 0, false);
        case MIX_REWIND: {
            // A synced deck restarts on the other deck's next downbeat.
            if (deck.synced && deck_state(deck) == MIX_PLAYING &&
                deck_state(decks[1 - index]) == MIX_PLAYING) {
                const MixResult moved = seek_deck(index, 0, false);
                return moved == MIX_OK ? phase_lock(index, false) : moved;
            }
            return seek_deck(index, 0, true);
        }
        case MIX_STATUS: {
            const auto state = deck_state(deck);
            if (state != MIX_EMPTY && state != MIX_IO_ERROR && deck.underrun.exchange(false))
                return MIX_UNDERRUN;
            return state;
        }
        default: return MIX_BAD_COMMAND;
    }
}

// Check queued serial bytes for a valid packet, handle the request, and send a reply.
void service_control()
{
    unsigned read = uart_tail.load();
    while (read != uart_head.load()) {
        const uint8_t byte = uart_queue[read++ % sizeof(uart_queue)];
        uart_tail.store(read);
        if (!mix_feed(&parser, byte)) continue;
        const uint8_t *packet = parser.data;
        uint8_t response_value;

        if (packet[MIX_OFFSET_COMMAND] == MIX_DIAG) {
            // Each reply carries one byte. Multi-byte diagnostic values go low byte first.
            response_value = read_sd_diagnostic(packet[MIX_OFFSET_VALUE]);
        } else if (packet[MIX_OFFSET_COMMAND] == MIX_LIBRARY) {
            const unsigned page = packet[MIX_OFFSET_VALUE];
            if (page == MIX_LIBRARY_SCAN) response_value = scan_library();
            else response_value = page < sizeof(library) ? library[page] : 0;
        } else if (packet[MIX_OFFSET_COMMAND] == MIX_PANEL && packet[MIX_OFFSET_DECK] < 2) {
            response_value = panel_status(decks[packet[MIX_OFFSET_DECK]], packet[MIX_OFFSET_VALUE]);
        } else {
            response_value = execute(packet[MIX_OFFSET_COMMAND], packet[MIX_OFFSET_DECK],
                                     packet[MIX_OFFSET_VALUE]);
        }

        uint8_t reply[MIX_PACKET_SIZE];
        mix_packet(reply, MIX_REPLY, packet[MIX_OFFSET_SEQUENCE], packet[MIX_OFFSET_DECK],
                   response_value);
        // A seven-byte reply takes about 0.6 ms at 115200 baud. Cap the wait at 10 ms.
        uart.BlockingTransmit(reply, sizeof(reply), 10);
        return;
    }
}
}  // namespace
