# EE 186 · Two-deck DJ mixer

 This project gives a DJ two decks and a crossfader. The **Daisy Seed2 DFM** reads the songs and computes every output sample. The **NUCLEO-L4R5ZI-P** tells the Daisy what to play, receives the finished stereo mix and converts it to analog audio for a powered speaker. A Mac terminal operates the prototype's controls.

**Start here:** To hear what the mixing code does with no boards, run the host test below. With the programmed boards, start with the tone test. To connect physical controls, go to [Connect a fader or button](#connect-a-fader-or-button). The [protocol appendix](#appendix--how-the-components-communicate) gives the wire map and packet layout.


## Run it without hardware

From the project root (the folder containing `daisy/`, `nucleo/` and `tools/`), with Python 3 and a C++14 compiler installed, run:

```sh
sh tools/test_mixer.sh
```

Look for `PASS` and open the printed `MIXED.WAV` path to hear the generated mix. The test supplies local files and a simulated UART to the production deck, command and render code. It compares samples during solo playback, mixing and other-deck loading. A simulated SPI link exercises single and multi-sector reads, CRC checks, the stop command and fallback after a failed burst.

## Run it on the boards

1. **Prepare the hardware.** Use the Seed2 DFM, Nucleo, MH-SD reader with compatible SD v2 media, verified breakouts, USB data cables and the AC-coupled stereo line output feeding a powered speaker's AUX input. Wire the signals in the appendix with power disconnected. The bench configuration used the reader's 3.3 V input and common ground. The Daisy pin names below identify bank positions. Check continuity to the bank pin on your adapter before using any Treedix header label as a signal name.
2. **Prepare tracks.** Put stereo, 48,000 Hz, signed 16-bit PCM RIFF/WAVE files at the root of the FAT32 card. Use `TRACK1.WAV` through `TRACK255.WAV` for a shared library. Three-digit spellings such as `TRACK001.WAV` also work and take priority if both spellings exist. Keep `DECKA.WAV` and `DECKB.WAV` for the default deck commands and automated checks. To generate a known pair, run `python3 tools/make_test_tracks.py /tmp/ee186-tracks`. Reset the Daisy after exchanging a mounted card.
3. **Build the WAV mixer and onboard DAC controller.** The Mac build requires Make, ARM GCC/G++ and libDaisy. If `daisy/libDaisy` is absent, follow the pinned checkout and recursive submodule steps in [toolchain setup](docs/TESTING.md). From the root, using the toolchain bundled with STM32CubeIDE:

   ```sh
   EE186_ARM="$(find /Applications/STM32CubeIDE.app -name arm-none-eabi-gcc -print -quit)"
   export PATH="${EE186_ARM%/*}:$PATH"
   make -C daisy/libDaisy -j6
   make -C daisy TEST=mixer -j6
   make -C 'nucleo/treedix test' OUTPUT=onboard -j6
   ```

4. **Flash the boards.** Connect the Nucleo ST-LINK USB and Daisy USB. Hold BOOT on the Daisy, pulse RESET, then release BOOT to enter its ROM programmer. Run `./tools/flash_onboard.command` on the Mac with STM32CubeIDE and its programmer installed. This writes the Nucleo's `build_onboard/ee186_controller.elf` over SWD and the Daisy's `build_mixer/ee186_mixer.bin` over USB DFU. After verification, tap Daisy RESET with BOOT released. Already-programmed boards can start at step 5.
5. **Check sound independently of storage.** Close other serial terminals, connect the powered speaker at low volume and run `./tools/check_audio.command --listen`. Expect five seconds of tone (nominally 500 Hz left and 1 kHz right), rising RX blocks and zero relay errors. The script opens the Nucleo's USB serial port, sends commands and prints the log. Both microcontrollers run their flashed code independently of the script.
6. **Check storage and both decks.** Insert the prepared card before booting. Run `./tools/check_audio.command --links` for per-link diagnostics, then `./tools/check_audio.command --sd` for the playback test. Use tracks at least 20 seconds long for the full test. Listen to five seconds of A alone, five seconds of B alone and ten seconds with both playing at the midpoint. The script polls playing decks for errors, compares the Nucleo's audio counters and pauses playback. Each check saves a timestamped log.

### Operating the mixer manually

On a Mac, list ports with `ls /dev/cu.usbmodem*`. Open the Nucleo port using `screen /dev/cu.usbmodemXXXXX 115200` (substitute the listed name). Enter one command per line and wait for its reply. Characters may be invisible while typing. To release the port in screen, press Control-A, then K, then Y. The automated check expects exactly one matching port.

| Type at the console | What happens |
|---|---|
| `tone 1`, `tone 0` | Enable/disable the generated stereo tone. While enabled, the render loop skips the decks and holds their playback positions. |
| `load a`, `load b` | Mount the card if needed, open the assigned file, prefill its buffer and leave the deck paused. Expect `A OK` or `B OK`. |
| `play a`, `pause a`, `cue a` | Start/resume, freeze the current position, or rewind to the start and pause. Substitute `b` for deck B. |
| `load a 7`, `cue b 7` | Put `TRACK7.WAV` or `TRACK007.WAV` on the named deck, paused at the beginning. |
| `play a 7` | Load track 7 onto A and play it from the beginning. Use `play a` to resume the loaded track. |
| `gain a 80`, `gain b 100` | Set each deck's volume percentage. Both default to 100. |
| `fade 0`, `fade 50`, `fade 100` | Select A, equal weights, or B. The initial position is 50. Both playing decks advance even at the endpoints. |
| `status a`, `status b` | Read state, end of track or error. Reading a latched underrun clears that indication. |
| `sourcews`, `pins`, `audio` | Check the Daisy's word-select pin, activity at the receiving pins, and Nucleo block/error counters, respectively. |

For a manual transition, send `tone 0`, `load a`, `load b`, `fade 0`, `play a`, then `play b`. After each load succeeds, both tracks are available. Move from `fade 0` through `fade 50` to `fade 100` while they are playing. End with `pause a` and `pause b`.

For a numbered transition, send `tone 0`, `fade 0`, `play a 1`, then `cue b 7`. With B cued to track 7, send `play b` and move the fader toward `fade 100`. Track numbers run from 1 to 255. Either deck can select any track, and gaps in the file numbering are fine. The FLAC build uses the same commands and filename conventions with the `.FLAC` extension.

## How a fader movement becomes a sound

Follow `fade 75` through the code:

1. **Nucleo reads the input.** In the mixer build, [main.c](nucleo/treedix%20test/Core/Src/main.c) initializes the hardware and calls `MixerController()`. Its loop in [mixer_controller.c](nucleo/treedix%20test/Core/Src/mixer_controller.c) collects the console line. `handle_line()` translates it to `request(MIX_FADE, 0, 75)`. Global commands use deck 0.
2. **Daisy receives the setting.** In [mixer.cpp](daisy/src/mixer.cpp), `receive()` queues UART bytes. The foreground loop calls `service_control()`, which feeds bytes to `mix_feed()`. For a valid packet, `execute()` dispatches `case MIX_FADE`, validates 0–100 and calls `fade.store(value)`. A reply returns with the request's sequence number. The same path uses `deck.gain.store(value)` for per-deck gain.
3. **Daisy renders the next audio block.** `start_audio()` registers `render()` as the DMA callback. At the start of each callback, it snapshots the atomic gain and fade values. For each stereo frame it calls `Deck::next()` on both decks. With gains at 100%, a fade of 75 produces **0.25 × A + 0.75 × B**, separately for left and right. The firmware uses integer weights and divides by 10,000. A control update during one callback takes effect on the next callback.
4. **Nucleo produces the analog output.** Its `SAI1_IRQHandler()` reads a stereo pair from the input FIFO, converts the pair to DAC codes and updates both analog channels together.

The two decks each have an 8,192-frame circular buffer (about 171 ms at 48 kHz). Load and cue prefill the available buffer and service the other playing deck between reads. The foreground `Deck::fill()` waits for space for a 512-frame read or the final shorter chunk. If a playing deck runs dry before EOF, it contributes zero until more data arrives. Keep file reads, printing and waiting for UART replies out of `render()`.

## Connect a fader or button

**For a physical crossfader, all the new code belongs on the Nucleo.** The Daisy already accepts `MIX_FADE`. Reuse the path that works when someone types `fade 75`. The same rule applies to both volume sliders and the transport buttons.

| Physical action | Call inside Nucleo `mixer_controller.c` | Existing Daisy action in `execute()` |
|---|---|---|
| Move crossfader | `request(MIX_FADE, 0, percent)` | Set the shared crossfader |
| Move A / B volume | `request(MIX_GAIN, deck, percent)` | Set that deck's gain |
| Press play / pause | `request(MIX_PLAY, deck, 0)` or `request(MIX_PAUSE, deck, 0)` | Start or pause the loaded deck |
| Press cue | `request(MIX_CUE, deck, 0)` | Rewind that deck and pause |
| Confirm a track number on an encoder | `request(MIX_CUE, deck, track_number, 0)` | Load the numbered track on that deck and leave it paused |

**Where to edit:** configure a free ADC input for the fader and GPIO inputs for buttons in the Nucleo project. Check pin availability against the appendix and existing pin initialization. In `mixer_controller.c`, put a new input-polling helper after the existing static `request()` definition. Call it near the **top** of the `for (;;)` loop in `MixerController()`, before the console receive call. That call has a 20 ms timeout and immediately continues the loop when nobody types. Placing the poll beneath that `continue` makes faders depend on keyboard input.

Example helper for one 12-bit ADC reading, assuming a calibrated range of 0–4095. Supply the reading from your configured ADC channel. The helper below is an integration example.

```c
static void update_crossfader(uint16_t raw)
{
    static int last_sent = -1;
    uint8_t percent = (uint8_t)(((uint32_t)raw * 100U + 2047U) / 4095U);
    if (percent != last_sent) {
        request(MIX_FADE, 0, percent);
        last_sent = percent;
    }
}
```

A raw value near 0, 2048 or 4095 should produce A only, equal weights or B only. Invert the percentage if the physical fader runs backwards. For a panel, smooth noisy ADC values and debounce button edges. Use deck 0 for A and 1 for B. Load each deck before playing it. The existing `request()` blocks for a matching reply for up to three seconds and returns void, so the example remembers the last *attempt*. For reliable retry or play/pause LEDs, return the acknowledgement/result from `request()` and update confirmed state on success. Send from the foreground loop so an unplugged UART cannot stall the audio interrupt.

### Add a control the Daisy does not implement yet

For example, to add a **per-deck mute** that keeps the playhead moving:

1. **Define the command** in [shared/mixer_protocol.h](shared/mixer_protocol.h). Assign an unused explicit ID, e.g. `MIX_MUTE = 10`, preserving existing IDs and `MIX_REPLY = 0x80`. Use the existing deck field and value 0/1. The seven-byte frame already carries everything required.
2. **Send it from the Nucleo.** In `mixer_controller.c`, the button handler can call `request(MIX_MUTE, deck, enabled)`. For console testing, add `mute` to `handle_line()`'s command table, include it in the value-parsing branch, enforce a maximum of 1, and update the help line. The new syntax is `mute a 1` or `mute a 0`.
3. **Receive it on the Daisy.** In `daisy/src/mixer.cpp`, add `std::atomic<bool> muted{false};` to `struct Deck`. Add a `case MIX_MUTE` to the switch in `execute()`: reject values above 1 with `MIX_BAD_COMMAND`, call `deck.muted.store(value != 0)`, then return `MIX_OK`. The existing `service_control()` builds the reply.
4. **Make it audible.** At the top of `render()`, set the muted deck's scale to zero when calculating `scale_a` or `scale_b`. Continue calling both decks' `next()` methods inside the frame loop. Unmuting then reveals the position the track has reached, which differs from pause/resume.
5. **Verify and deploy.** Extend [test_mixer.cpp](tools/test_mixer.cpp) with mute/unmute and invalid-value cases. At `fade 0`, muted A should produce zero on both channels. After unmute, compare against the later frames of A. Run the host test, rebuild both targets and flash both boards. Validate the text command before attaching the button. For a per-deck EQ, put the filter on that deck's samples before the weighted sum and retain independent filter state for each channel across callbacks.

## Troubleshooting and alternate builds

| Observation | What to check |
|---|---|
| No console port or no reply from the Mac | Use the Nucleo ST-LINK data port. Release any open serial session. Check that exactly one matching USB modem is present for the script. |
| Console works but “Daisy reply timed out” | Confirm the Daisy mixer is running after reset, the UART TX/RX connections cross correctly and both boards share ground. |
| WS toggles on Daisy but `pins` reports WS 0 | Follow D10 to CN9-16. Check BCLK separately on CN9-18. A 1 means the pin changed during the sample window. DATA can stay at 0 during digital silence. |
| Blocks increase but the jack is quiet | Enable tone, check the onboard firmware variant, PA4/PA5 routing, jack ground and the powered speaker input. The counters observe digital reception. Listening checks the downstream analog path. |
| CMD8 fails | Inspect SD supply, common ground, CS/SCK/MOSI/MISO wiring, module logic levels and a compatible SD v2 card. A CMD0 reply shows partial SPI communication. CMD8 happens before opening either WAV, so changing a filename cannot fix this error. |
| Playback stops with “SD/file read error” | Run `diag` before reloading. An SD command response of `0x00` and data token of `0xFE` followed by “SPI transfer: FAILED” place the error after the card accepted the read. Keep the sector number and any HAL status or error values. |
| Missing/unsupported WAV or underrun | For a WAV error, check the root filename, channels, encoding and sample rate. For underrun, inspect read errors and whether the card can sustain both decks (384 kB/s of PCM combined). |
| Buzz during muted playback that goes away on pause | With A playing at `fade 0` and `tone 0`, `gain a 0` sends digital silence while SD reads continue. Repeat `pins` during that test. DATA activity suggests checking coupling into I²S wiring. If DATA stays quiet, check the SD reader supply and return path, and route the PA4/PA5 audio leads away from the SPI leads. Connect the jack sleeve directly to Nucleo GND while keeping the common ground between both boards and the reader. |

**Other targets.** `TEST=blink` and `TEST=gpio` build `daisy/src/main.cpp` for early bring-up. `TEST=mixer` and `TEST=flac` build `daisy/src/mixer.cpp`. The FLAC variant decodes into the same deck buffers and uses the same Nucleo commands. See the [FLAC build and format limits](docs/FLAC.md). The default Nucleo mixer Makefile target relays I²S to an external DAC on PE3. Select `OUTPUT=onboard` for the PA4/PA5 jack. The CubeIDE Debug project is the earlier connection test. The [mixer guide](docs/MIXER.md) documents both output variants.

## Appendix · How the components communicate

### Wire map for the onboard DAC build

| Signal | Source | Destination |
|---|---|---|
| UART command | Nucleo PD8, CN10-14 | Daisy B5, PB7 (RX) |
| UART reply | Daisy B3, PB6 (TX) | Nucleo PD9, CN10-16 |
| I²S WS / LRCLK | Daisy D10, PG9 | Nucleo PE4, CN9-16 |
| I²S BCLK | Daisy E4, PA2 | Nucleo PE5, CN9-18 |
| I²S DATA | Daisy E2, PA0 | Nucleo PE6, CN9-20 |
| SPI SCK | Daisy B2, PG11 | MH-SD SCK |
| SPI MOSI | Daisy B4, PB5 | MH-SD MOSI |
| SPI MISO | MH-SD MISO | Daisy B1, PB4 |
| SPI CS | Daisy B6, PG10 | MH-SD CS |
| Ground reference | Daisy A6, Nucleo GND (e.g. CN10-27) | Common with reader GND |
| Analog left / right | Nucleo PA4 / PA5 | AC-coupled line output to powered AUX input |

**USB serial and UART.** The Mac sends newline- or carriage-return-terminated text to the ST-LINK virtual COM port, which bridges to Nucleo LPUART1. The board-to-board link uses Nucleo USART3 and Daisy USART1. Both serial links use 115200 baud, eight data bits, no parity and one stop bit (8N1). UART has no clock wire. The two endpoints agree on the baud rate and a start bit marks each byte.

| Byte offset | Request field | Reply field |
|---|---|---|
| 0 | Sync `0xA5` | Same sync |
| 1 | Command ID from `MixCommand` | `MIX_REPLY` (`0x80`) |
| 2 | Sequence number | Echoed sequence |
| 3 | Deck 0 or 1 (0 for global commands) | Echoed deck |
| 4 | Command value | Result code from `MixResult` |
| 5–6 | CRC low byte, then high byte | Recomputed over reply bytes 0–4 |

For `MIX_LOAD`, `MIX_CUE` and `MIX_PLAY`, values 1–255 select the numbered file. Value 0 preserves the default load or the current deck's cue and play behavior.

`mix_packet()` uses CRC-16/CCITT-FALSE over bytes 0–4 (initial value 0xFFFF, polynomial 0x1021). `mix_feed()` checks the CRC and looks for the next sync after invalid framing. The Nucleo allows one request at a time and checks the reply type, sequence and deck. This is why an `A OK` after a global command confirms a Daisy round trip.

**SPI and the SD command protocol.** Daisy SPI1 supplies the clock and asserts CS to select the reader. It sends commands on MOSI while clocking replies and data in on MISO. In [sd_spi.h](daisy/src/sd_spi.h), CMD0 requests idle, CMD8 checks the card interface and echo, CMD55/ACMD41 starts initialization and CMD58 reads addressing information. CMD16 sets a 512-byte block size when byte addressing requires it. CMD17 reads a single sector. For a contiguous run requested by FatFs, CMD18 streams the sectors and CMD12 ends the transfer. The 25 MHz PLL2P clock is divided by 64 for initialization (391 kHz) and by 4 for reads (6.25 MHz). The driver verifies each sector's CRC before copying its data. If a burst is rejected or interrupted and the card is ready, the driver reads the remaining sectors individually with the existing retry limit.

**FAT32, WAV and PCM.** Above SPI, FatFs turns sectors into directories and files. [wav_reader.h](daisy/src/wav_reader.h) locates and validates the WAV format and data chunks. Each PCM frame contains one signed 16-bit left sample and one signed 16-bit right sample, four bytes total. Each deck consumes 192,000 bytes/s at 48 kHz. The card supplies file bytes on demand, while the audio bus must send frames continuously.

**I²S, SAI and DMA.** The Daisy's SAI2 peripheral transmits Philips I²S. BCLK clocks individual bits. WS identifies the channel (low for left), and the most significant bit follows the WS transition by one bit clock. With two 16-bit slots per frame, WS is nominally 48 kHz and BCLK is 48,000 × 2 × 16 = 1.536 MHz. The Daisy drives both clocks and DATA. DMA moves audio blocks between Daisy RAM and its peripheral and schedules the render callback. Nucleo SAI1 follows the incoming clocks. In the onboard build its receive interrupt handles stereo pairs, and every 128 frames increments the block counter.

**DAC and analog jack.** The onboard build rounds each signed 16-bit PCM sample to a 12-bit DAC code between 1024 and 3072, with silence at 2048. The reduced swing leaves clearance for the STM32L4R5's i donbuffered outputs and lowers the maximum analog level by about 6 dB relative to the full DAC range. The output scaling applies after mixing and keeps the deck gains and crossfade relative to each other. One dual-channel register write updates PA4 and PA5 together. AC coupling removes the DC offset. A stereo TRS jack uses tip for left, ring for right and sleeve for ground. For a TRRS breakout identify the plug's actual ground and leave the microphone contact unused. [STM32L4R5 datasheet, DAC characteristics](https://www.st.com/resource/en/datasheet/stm32l4r5zi.pdf#page=227)

**Programming and bring-up interfaces.** ST-LINK uses SWD to write and verify Nucleo flash. Daisy's USB DFU bootloader receives its binary before the application starts. The early GPIO continuity/edge test used simple high and low levels on a single line. During normal playback the application uses SPI for storage, UART for control and I²S for audio.
