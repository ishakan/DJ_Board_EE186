#include <cassert>
#include <vector>
#include "../daisy/src/mixer.cpp"

namespace {
constexpr unsigned block = 128;
using Samples = std::vector<int16_t>;

void expect(uint8_t command, MixResult expected, uint8_t deck = 0, uint8_t value = 0)
{
    static uint8_t sequence = 0;
    uint8_t packet[MIX_PACKET_SIZE];
    mix_packet(packet, command, ++sequence, deck, value);
    const auto before = uart.replies;
    receive(packet, 3, nullptr, UartHandler::Result::OK);
    service_control();
    assert(uart.replies == before);
    receive(packet + 3, sizeof(packet) - 3, nullptr, UartHandler::Result::OK);
    service_control();
    uint8_t reply[MIX_PACKET_SIZE];
    mix_packet(reply, MIX_REPLY, sequence, deck, expected);
    if (uart.replies != before + 1 || std::memcmp(reply, uart.reply, sizeof(reply))) {
        std::fprintf(stderr, "Command %u deck %u expected %u, got %u\n",
                     command, deck, expected, uart.reply[4]);
        std::abort();
    }
}

Samples render_frames(unsigned frames, bool refill = true)
{
    Samples result;
    while (frames) {
        if (refill) for (auto &deck : decks) deck.fill();
        const unsigned count = std::min(frames, block);
        int32_t samples[block * 2];
        render(nullptr, samples, count * 2);
        for (unsigned i = 0; i < count * 2; ++i)
            result.push_back(static_cast<int16_t>(samples[i]));
        frames -= count;
    }
    return result;
}

void silence(unsigned frames)
{
    assert(render_frames(frames) == Samples(frames * 2, 0));
}

Samples track(uint8_t deck, unsigned frames)
{
    expect(MIX_CUE, MIX_OK, deck);
    expect(MIX_PLAY, MIX_OK, deck);
    auto samples = render_frames(frames);
    expect(MIX_PAUSE, MIX_OK, deck);
    return samples;
}

Samples read_fixture(const char *path)
{
    std::FILE *file = std::fopen(path, "rb");
    assert(file && std::fseek(file, 44, SEEK_SET) == 0);
    Samples samples(48000 * 2);
    assert(std::fread(samples.data(), sizeof(int16_t), samples.size(), file) == samples.size());
    std::fclose(file);
    return samples;
}

Samples during_load;

void render_during_read(UINT bytes)
{
    // Model SD time by the bytes requested so small header reads do not
    // each consume an entire audio block.
    constexpr unsigned bytes_per_callback = 1024;
    static unsigned pending_bytes = 0;
    pending_bytes += bytes;
    while (pending_bytes >= bytes_per_callback) {
        const auto samples = render_frames(block, false);
        during_load.insert(during_load.end(), samples.begin(), samples.end());
        pending_bytes -= bytes_per_callback;
    }
}
}

int main()
{
    constexpr unsigned frames = 48000;
    const auto a = read_fixture("DECKA.WAV");
    const auto b = read_fixture("DECKB.WAV");
    expect(MIX_PLAY, MIX_EMPTY);
    expect(MIX_TONE, MIX_OK, 0, 1);
    const auto tone_samples = render_frames(96);
    assert(tone_samples[0] == 4096 && tone_samples[48] == 4096 && tone_samples[49] == -4096);
    expect(MIX_TONE, MIX_OK, 0, 0);
    expect(MIX_LOAD, MIX_OK);
    expect(MIX_LOAD, MIX_OK, 1);
    expect(MIX_STATUS, MIX_PAUSED);
    silence(block);

    expect(MIX_FADE, MIX_OK, 0, 0);
    assert(track(0, frames) == a);
    expect(MIX_STATUS, MIX_ENDED);
    expect(MIX_PLAY, MIX_ENDED);
    silence(block);

    expect(MIX_CUE, MIX_OK);
    expect(MIX_PLAY, MIX_OK);
    const auto start = render_frames(block);
    assert(std::equal(start.begin(), start.end(), a.begin()));
    expect(MIX_PAUSE, MIX_OK);
    silence(block);
    expect(MIX_PLAY, MIX_OK);
    const auto resumed = render_frames(block);
    assert(std::equal(resumed.begin(), resumed.end(), a.begin() + block * 2));
    expect(MIX_PAUSE, MIX_OK);

    expect(MIX_FADE, MIX_OK, 0, 100);
    assert(track(1, frames) == b);
    expect(MIX_FADE, MIX_OK, 0, 50);
    expect(MIX_GAIN, MIX_OK, 0, 80);
    expect(MIX_GAIN, MIX_BAD_COMMAND, 0, 101);
    for (uint8_t deck : {0, 1}) {
        expect(MIX_CUE, MIX_OK, deck);
        expect(MIX_PLAY, MIX_OK, deck);
    }
    const auto mixed = render_frames(frames);
    for (size_t i = 0; i < mixed.size(); ++i)
        assert(mixed[i] == (a[i] * 4000 + b[i] * 5000) / 10000);
    silence(block);
    expect(MIX_STATUS, MIX_ENDED);
    expect(MIX_STATUS, MIX_ENDED, 1);

    expect(MIX_CUE, MIX_OK);
    expect(MIX_PLAY, MIX_OK);
    render_frames(ring_size + block, false);
    expect(MIX_STATUS, MIX_UNDERRUN);
    assert(render_frames(block) != Samples(block * 2, 0));
    expect(MIX_STATUS, MIX_PLAYING);
    expect(MIX_PAUSE, MIX_OK);

    // Let A run low, then simulate audio interrupts while B is loaded.
    expect(MIX_GAIN, MIX_OK, 0, 100);
    expect(MIX_FADE, MIX_OK, 0, 0);
    expect(MIX_CUE, MIX_OK);
    assert(decks[0].head.load() == ring_size);
    expect(MIX_PLAY, MIX_OK);
    constexpr unsigned played = ring_size - 1024;
    const auto before_load = render_frames(played, false);
    assert(std::equal(before_load.begin(), before_load.end(), a.begin()));
    host_during_read = render_during_read;
    expect(MIX_CUE, MIX_OK, 1, 255);
    host_during_read = nullptr;
    assert(during_load.size() > (ring_size - played) * 2);
    assert(during_load.size() <= a.size() - played * 2);
    assert(decks[0].head.load() > ring_size);
    assert(std::equal(during_load.begin(), during_load.end(), a.begin() + played * 2));
    expect(MIX_STATUS, MIX_PLAYING);
    expect(MIX_STATUS, MIX_PAUSED, 1);
    expect(MIX_PAUSE, MIX_OK);

    // Either deck uses the padded file when both spellings exist.
    expect(MIX_PLAY, MIX_OK, 0, 7);
    const auto selected = render_frames(block);
    assert(std::equal(selected.begin(), selected.end(), b.begin()));
#ifdef EE186_FLAC
    expect(MIX_CUE, MIX_BAD_FLAC, 0, 8);
#else
    expect(MIX_CUE, MIX_BAD_WAV, 0, 8);
    std::FILE *invalid = std::fopen("TRACK009.WAV", "wbx");
    assert(invalid && std::fputs("RIFF", invalid) >= 0 && std::fclose(invalid) == 0);
    expect(MIX_LOAD, MIX_BAD_WAV, 0, 9);
#endif
    expect(MIX_STATUS, MIX_PLAYING);
    expect(MIX_PAUSE, MIX_OK);
    expect(MIX_PLAY, MIX_OK);
    const auto continued = render_frames(block);
    assert(std::equal(continued.begin(), continued.end(), b.begin() + block * 2));
    expect(MIX_CUE, MIX_OK);
    expect(MIX_STATUS, MIX_PAUSED);
    silence(block);
    expect(MIX_PLAY, MIX_OK);
    assert(render_frames(block) == selected);
    expect(MIX_LOAD, MIX_OK, 1, 7);
    expect(MIX_STATUS, MIX_PAUSED, 1);
    expect(MIX_PLAY, MIX_OK, 1);
    expect(MIX_FADE, MIX_OK, 0, 50);
    const auto both_selected = render_frames(block);
    for (unsigned i = 0; i < both_selected.size(); ++i)
        assert(both_selected[i] == (b[block * 2 + i] * 5000 + b[i] * 5000) / 10000);

    // Single- and two-digit filenames work without padding.
    expect(MIX_LOAD, MIX_OK, 0, 1);
    expect(MIX_CUE, MIX_OK, 1, 42);
    expect(MIX_STATUS, MIX_PAUSED);
    expect(MIX_STATUS, MIX_PAUSED, 1);
    expect(MIX_PLAY, MIX_OK);
    expect(MIX_PLAY, MIX_OK, 1);
    const auto unpadded_mix = render_frames(block);
    for (unsigned i = 0; i < unpadded_mix.size(); ++i)
        assert(unpadded_mix[i] == (a[i] * 5000 + b[i] * 5000) / 10000);
    for (auto &deck : decks) deck.close();

    std::FILE *out = std::fopen("mix.pcm", "wb");
    assert(out);
    assert(std::fwrite(mixed.data(), sizeof(int16_t), mixed.size(), out) == mixed.size());
    assert(std::fclose(out) == 0);
    #ifdef EE186_FLAC
    // Exercise rejection through the same reload path used by the firmware.
    assert(std::rename("DECKB.FLAC", "DECKB.valid.flac") == 0);
    std::FILE *bad = std::fopen("DECKB.FLAC", "wb");
    assert(bad && std::fputs("fLaC", bad) >= 0 && std::fclose(bad) == 0);
    expect(MIX_LOAD, MIX_BAD_FLAC, 1);
    assert(std::rename("DECKB.valid.flac", "DECKB.FLAC") == 0);
    expect(MIX_LOAD, MIX_OK, 1);
    decks[1].close();
    std::puts("PASS: malformed FLAC rejected and a valid track can reload");
#endif
    std::puts("PASS: UART framing, stereo tone, transport, gain, crossfade, EOF, underrun recovery and playback during other-deck load");
    std::puts("PASS: padded and unpadded numbered tracks, cue, direct play, and keeping playback after a missing track");
}
