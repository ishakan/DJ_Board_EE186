# EE 186 DJ deck - Daisy Seed wiring, SD prep, flashing, first-sound ladder

> **2026-12-09: the code in `Downloads/final` is the build of record. It differs from this document as follows.**
> - **Board:** Daisy Seed2 DFM.
> - **SD card:** MH-SD reader on **SPI**, not the 4-bit SDIO breakout. SCK B2/PG11, MOSI B4/PB5, MISO B1/PB4, CS B6/PG10, plus 3.3 V and GND.
> - **Tracks:** exactly two files, `DECKA.WAV` and `DECKB.WAV`, in the card's root. Stereo, 48,000 Hz, signed 16-bit PCM.
> - **Audio:** goes out as **I2S to the Nucleo**, which plays it through its DAC on PA4/PA5. The Seed codec, the PCM5102 and pins 18-20 are not used. WS D10/PG9 → Nucleo PE4, BCLK E4/PA2 → PE5, DATA E2/PA0 → PE6.
> - **UART:** USART1 (B5/PB7 RX, B3/PB6 TX) at **115200 baud**, with the 7-byte protocol in `final/shared/mixer_protocol.h`.
> - **Flash and first sound:** follow `final/README.md`: `tools/flash_onboard.command`, then `tools/check_audio.command`.
>
> Sections 2.1-2.4 and 5-6 below describe the earlier SDIO/codec design and are kept for reference. The earlier version of this file is in `_archive/`.

Written 2026-11-15. Scope: the Daisy side only (Seed + microSD + PCM5102 cue DAC + master jack + UART to the Nucleo).
Every pin below is taken from the firmware source (`03_daisy_audio_engine/firmware/main.cpp`, `sd_tracks.cpp`, `config.h`) and checked against
libDaisy at the commit the firmware was built against (`f715e48`, which I cloned and built today) and the Daisy Seed pinout CSV in that repo.

Tags: **[V]** verified today from a primary source named in section 9. **[I]** inferred, reasoning given. **[B]** needs a bench check; the check is given.

---

## 0. Code vs README: where they disagree (code wins)

| # | README says | Code / libDaisy says | Effect |
|---|---|---|---|
| 1 | FMT "must be high", marked *inferred* (README s9) | libDaisy `SAI_24BIT` = HAL `SAI_I2S_MSBJUSTIFIED` = left-justified. TI: FMT high = left-justified. **FMT = HIGH is now [V] for the protocol; [B] for the PCM5102A's LRCK polarity** (section 3.4) | Resolved |
| 2 | "SCK -> GND" for the PCM5102A | The Adafruit 6250 has **no SCK pin**; it has an optional `MCK` pad and the guide says the chip self-generates its clock from BCK [V]. Firmware drives D24 (MCLK) anyway | **Leave D24 and the DAC's MCK unconnected** |
| 3 | "47 kOhm pull-ups on D1-D6" | Seed datasheet Fig 1.6: "47K pullup resistors necessary, except for Pin 7" (pin 7 = D6 = CLK, so **5 pull-ups: CMD + DAT0-3**, not 6). The Adafruit 4682 provides pull-ups on all SDIO pins (value not published) | No external resistors; confirm on the bench (section 2.1) |
| 4 | "Seed UART D13/D14, SD D1-D6" | Same in code. **Confirmed** | none |
| 5 | Implies the SD list is visible over USB serial | **Stock firmware prints nothing to USB** unless built with `CPU_PROFILE=1`, and even then it prints CPU/UART counters, not the file list. LED on = mounted + root dir readable. Nothing in `main.cpp` auto-plays | Use the bring-up sketch (section 5, `bringup/`) for SD listing; playing needs a PLAY packet from the panel |
| 6 | Firmware Makefile `LIBDAISY_DIR ?= ../../../libDaisy` | That resolves to `<outputs>/libDaisy`, not wherever you cloned | Always pass `LIBDAISY_DIR=` explicitly |

Board version: libDaisy `f715e48` auto-detects Seed 1.0 / 1.1 / 2 DFM / 1.2 / **3** (`CheckBoardVersion`, GPIO PH6 low = Seed 3). Seed 3 takes the same code path as Seed 1.0 and 1.2 (`codec.Init(reset=PB11)`), so the firmware needs no change [V, source read]. I could not find a Seed 3 pinout document; **the pin tables below are the Rev4/1.x 40-pin pinout and I assume Seed 3 keeps the same footprint [I]**. Check the silkscreen names (D0..D30, AGND, 3V3A, 3V3D, VIN, GND) when the board arrives before powering anything.

Header numbering used below is the datasheet's pin number 1-40 (pin 1 = D0, pin 15 = D14, pin 16-19 = audio, pin 20 = AGND, pin 21 = 3V3A, pin 22 = D15 ... pin 37 = D30, pin 38 = 3V3D, pin 39 = VIN, pin 40 = GND) [V, datasheet table 2 + libDaisy `Daisy_Seed_Rev4_Pinout.csv`]. Physical layout (pins 1-20 down one side, 21-40 back up the other, so 20 faces 21 and 40 faces 1) is from memory [I]; **count from the silkscreen, not from this sentence.**

---

## 1. Master pin map (summary)

| Function | Daisy pins | Header pins | Peripheral (code) |
|---|---|---|---|
| SD card, 4-bit | D6 CLK, D5 CMD, D4 DAT0, D3 DAT1, D2 DAT2, D1 DAT3 | 7, 6, 5, 4, 3, 2 | SDMMC1, fixed in libDaisy (`per/sdmmc.h`), 25 MHz |
| Cue DAC (PCM5102) | D28 BCK, D27 LRCK, D26 DIN (D24 MCLK, D25 SD_B unused) | 35, 34, 33 | SAI2: block B master (clocks), block A transmit (data) |
| UART to Nucleo | D13 TX, D14 RX | 14, 15 | USART1, 1,000,000 baud 8N1, DMA RX |
| Master audio out | AUDIO OUT L / R / AGND | 18, 19, 20 | SAI1, onboard codec (fixed on the Seed) |
| Power / ground | 3V3D out, GND, AGND | 38, 40, 20 | |
| Free (do not use) | D0, D7-D12, D15-D23, D24, D25, D29, D30 | | D29/D30 = USB host pins; D24/D25 are claimed by SAI2 config even though unused |

---

## 2. Wiring tables

Format: Part pin | Daisy pin (D#) | Daisy header pin # | Signal | Notes. Everything is 3.3 V logic. **Never connect 5 V to any Seed pin except VIN** (GPIO are rated "+5 V" max in the datasheet, but nothing here needs it; the 3V3 pins are output-only).

### 2.1 Adafruit 4682 microSD breakout (SDIO, 4-bit)

Adafruit labels the SDIO signals `CLK, CMD, D0, D1, DAT2, D3` plus `3V, GND, DET` [V, Learn guide Pinouts]. The SPI names printed on the same pads (`DI, DO, CS`) are **not** mapped to SDIO names on the Adafruit pages; by the SD-card standard `DI = CMD`, `DO = DAT0`, `CS = DAT3`. Wire by the SDIO name; if your silkscreen only shows SPI names use that standard mapping, and confirm with a continuity check from the card slot (SD pin 1 = DAT3, 2 = CMD, 7 = DAT0, 8 = DAT1, 9 = DAT2) [I, B].

| Breakout pin | Daisy pin | Header pin | Signal | Notes |
|---|---|---|---|---|
| 3V | 3V3D | 38 | power | **3.3 V only**; Adafruit: 5 V or VBAT destroys the card. Do not use VIN |
| GND | GND | 40 | ground | |
| CLK | D6 (PC12) | 7 | SDMMC1_CK | Keep this wire shortest; firmware runs 25 MHz (`Speed::STANDARD`) |
| CMD (silk: DI) | D5 (PD2) | 6 | SDMMC1_CMD | Adafruit pull-up on board |
| D0 (silk: DO) | D4 (PC8) | 5 | SDMMC1_D0 | |
| D1 | D3 (PC9) | 4 | SDMMC1_D1 | |
| DAT2 | D2 (PC10) | 3 | SDMMC1_D2 | |
| D3 (silk: CS) | D1 (PC11) | 2 | SDMMC1_D3 | |
| DET | not connected | - | card detect | Firmware does not use it |

Note the order is reversed (breakout D0 goes to Daisy D4, breakout D3 goes to Daisy D1). That is correct: the Daisy D-numbers count the other way. Adafruit's own warning applies: "wire these in the correct order". All four data lines must be wired, since the Daisy bootloader's SD feature also needs 4-bit [V, Daisy bootloader tutorial]. Pull-ups: the Seed datasheet wants 47k on CMD/DAT0-3; Adafruit says pull-ups are provided on all SDIO pins but does not publish the value [V, I]. If the card mounts but is flaky, add 47k from each of D1-D5 to 3V3D on the breadboard.

Sources for the pin mapping: libDaisy `src/per/sdmmc.h` / `sdmmc.cpp` (PC12 CK, PD2 CMD, PC8 D0, PC9 D1, PC10 D2, PC11 D3) and `src/daisy_seed.h` (D1=PC11, D2=PC10, D3=PC9, D4=PC8, D5=PD2, D6=PC12) [V].

### 2.2 Adafruit 6250 PCM5102 I2S DAC (cue / headphones)

Pin labels on the board (Learn guide "Pinouts"): `VIN, 3V, GND, WSEL, DIN, BCK, MCK, Lout, Rout, G, DE, FIL, MU, FM` plus an onboard 3.5 mm jack [V]. The product page and your brief use the TI names; mapping: `LCK/LRCK = WSEL`, `SCK = MCK`, `FMT = FM`, `XSMT = MU`, `FLT = FIL`, `DEMP = DE`.

| Breakout pin | Daisy pin | Header pin | Signal | Notes |
|---|---|---|---|---|
| VIN | 3V3D | 38 | power | Board accepts 3-5 V into its own regulator; 3.3 V is fine, **never connect the board's `3V` pin (it is an output) to a Seed pin** |
| GND | GND | 40 | ground | |
| BCK | D28 (PA2) | 35 | SAI2_SCK_B | bit clock, 64 x 48 kHz = 3.072 MHz |
| WSEL (LRCK) | D27 (PG9) | 34 | SAI2_FS_B | word clock, 48 kHz |
| DIN | D26 (PD11) | 33 | SAI2_SD_A | serial data; code: `sai2.pin_config.sa = seed::D26` |
| MCK | **not connected** | - | - | Chip derives its clock from BCK. Do **not** wire D24 here [V Adafruit, I for the D24 advice] |
| FM (FMT) | tie **HIGH** (to 3V3D, pin 38) | - | format = left-justified | See section 3.4 |
| MU (XSMT) | tie **HIGH** (to 3V3D) | - | un-mute | TI: XSMT high = un-mute; Adafruit: pulling low mutes. Tying high is harmless if the board already pulls it up |
| FIL (FLT) | tie LOW (GND) | - | normal filter | optional; Adafruit says default normal |
| DE (DEMP) | tie LOW (GND) | - | de-emphasis off | optional; Adafruit says default off |
| Lout / Rout / G | to the board's onboard jack (already connected) or pads | - | line level, ~2.1 Vrms | **Not for headphones**: Adafruit says loads must be at least 1 kOhm. Use powered speakers or a headphone amp for the cue |

Pins D24 (MCLK) and D25 (SD_B) are configured by the firmware but need no wire: D24 would only matter if the DAC wanted an external SCK, and D25 is an unused receive input (block B must exist because it is the clock master).

Power note: both 4682 and 6250 hang off the Seed's 3V3D. The Seed datasheet gives **no current limit** for the 3V3 pins [V: "not specified"]; the SD card is the big draw (tens of mA, spikes during writes; we only read). If the card browns out under load, power the 6250 from a separate 3.3 V or USB 5 V rail (its VIN takes 3-5 V) with grounds shared.

### 2.3 Master out: Seed codec -> Adafruit 3692 panel jack -> Adafruit 2698 cable -> JBL

Jack 3692: Adafruit states "tip is left channel, ring is right channel, sleeve is ground", the jack is "completely sealed ... non-switching", so there are no switch lugs [V, product page]. The page does **not** say which physical lug is which; find out with a multimeter in continuity mode and the 2698 cable plugged in (tip of the plug to the pad that beeps) [B].

| Jack lug | Daisy pin | Header pin | Signal | Notes |
|---|---|---|---|---|
| Tip | AUDIO OUT L | 18 | master left | rated 0 dBFS = 1 Vrms, 100 Ohm output impedance [V, datasheet] |
| Ring | AUDIO OUT R | 19 | master right | |
| Sleeve | AGND | 20 | analog ground | Run this wire to pin 20, not pin 40 |

Coupling: the Seed datasheet states that inputs are AC coupled; **for outputs it is silent** [V]. Electro-Smith community replies say the outputs are "not DC coupled so you can't output CV" and that coupling caps are in the signal path [V as community statement, not official]. Treat it as AC coupled; **no external capacitor is needed** to feed a speaker's AUX input. If you ever see a thump at power-on, that is the codec, not the wiring [I].

Ground rule (datasheet): "For all applications, AGND must be connected to DGND" [V]. Do that with a short wire pin 20 -> pin 40. Practically: AGND (pin 20) goes to the jack sleeve only, and pin 20 also gets one jumper to pin 40. Do not run the jack sleeve to a noisy ground (UART adapter, Nucleo) separately; one star point at the Seed.

**Which output goes to the JBL for the demo: the MASTER (Seed codec, this jack).** The cue / PFL bus is on the PCM5102 (SAI2) and is for the DJ's headphones or a second small speaker. If the Seed arrives but the PCM5102 path fails, the demo still works on master alone (cue is a feature, not a dependency). Level: start with the JBL volume low; the output is a 1 Vrms line-level signal.

### 2.4 UART link to the Nucleo (NUCLEO-L4R5ZI-P)

Nucleo side from the team's own `04_control_surface_fw/PINMAP.md`: USART3, PD8 = TX (Zio D1, CN10-14), PD9 = RX (Zio D0, CN10-16) [V against that file; I did not re-check against ST's board manual].

| Nucleo pin | Daisy pin | Header pin | Signal | Notes |
|---|---|---|---|---|
| PD8 (USART3_TX, Zio D1) | D14 (PB7, USART1_RX) | 15 | MCU -> Daisy | **TX goes to RX** |
| PD9 (USART3_RX, Zio D0) | D13 (PB6, USART1_TX) | 14 | Daisy -> MCU | **RX comes from TX** |
| GND (any, e.g. CN10 GND) | GND | 40 | common ground | Mandatory; without it the link is garbage |

3.3 V logic on both sides, no level shifter, no resistors. 1,000,000 baud 8N1, COBS framing [V, code + PROTOCOL.md]. Keep the three wires under ~20 cm on a breadboard. The Seed is powered from its own USB; the Nucleo from its own USB or ST-LINK. **Do not connect the two boards' 3V3 rails together.**

For rung (f) the same two Daisy pins are used with a USB-UART adapter instead of the Nucleo: adapter TX -> D14 (pin 15), adapter RX -> D13 (pin 14), adapter GND -> pin 40, adapter set to **3.3 V** logic and capable of 1 Mbaud. Unplug the Nucleo wires first.

### 2.5 Power

| Option | How | Notes |
|---|---|---|
| **Recommended: USB** | Laptop or 5 V phone charger -> the Seed's USB connector | Also gives you DFU flashing and the USB serial log. Datasheet: safe to power from VIN and USB at the same time [V] |
| VIN | 4-17 V DC into pin 39 (+ GND pin 40) | Only if the enclosure has a bench supply. Not needed for the demo |

Rules: (1) the only pin that takes 5 V from outside is VIN (or the USB connector); (2) pins 21 (3V3A) and 38 (3V3D) are **outputs**: never feed them; (3) the Nucleo and a USB-UART adapter share GND with the Seed; (4) analog ground = pin 20 (jack sleeve), digital ground = pin 40 (everything else), tied together at the Seed.

---

## 3. Details that decide whether it works

### 3.1 SAI2 configuration the firmware sets (`main.cpp`)

`SAI_2`, 48 kHz, `SAI_24BIT`, block A = slave transmit (data on D26), block B = master receive (clocks on D28 BCK, D27 FS; D24 MCLK; D25 SD_B unused). This is copied from libDaisy `examples/ExternalCodec`. The pin set matches the Seed pinout (D24 = PA1 SAI2_MCLK_B, D25 = PA0 SAI2_SD_B, D26 = PD11 SAI2_SD_A, D27 = PG9 SAI2_FS_B, D28 = PA2 SAI2_SCK_B) [V, pinout CSV].

### 3.2 What libDaisy puts on the wire for `SAI_24BIT` [V, read in `src/per/sai.cpp` and ST HAL `stm32h7xx_hal_sai.c` at the submodule commit libDaisy pins]

`SAI_24BIT` -> `SAI_I2S_MSBJUSTIFIED`, `SAI_PROTOCOL_DATASIZE_24BIT`, 2 slots. In `SAI_InitI2S` that gives: MSB first, **FS active HIGH**, **FS offset = first bit** (no one-bit delay), 24-bit data in 32-bit slots, **frame = 64 BCK**, FS high for 32 BCK (first slot) then low for 32. That is the left-justified format.

### 3.3 What the PCM5102A needs [V, TI datasheet text]

FMT: "I2S (Low) / Left-justified (High)". Data clocked on the **rising** edge of BCK. 24-bit data is accepted at BCK = 48 or 64 x fS. With SCK tied to ground the internal PLL makes SCK from BCK after 16 LRCK periods; for 48 kHz the PLL accepts **BCK from 1.536 to 3.072 MHz**. Our BCK is exactly 3.072 MHz, **the very top of that range** [V datasheet; margin is zero, so it is a bench item (B2 below)].

### 3.4 FMT decision

**FMT = HIGH (left-justified).** Reasoning: libDaisy's 24-bit mode is left-justified (3.2); the PCM5102A's left-justified is FMT high (3.3). Wiring FM to 3V3D is the decision. This upgrades the October README's "inferred" to verified for the protocol side. Two residual items stay flagged because the TI text I could read did not spell them out: (i) the LRCK polarity of the left-justified figure (standard LJ is LRCK high = left, which is what the SAI produces) and (ii) the 3.072 MHz upper-edge BCK. Both are settled by the 2-minute test:

**Bench test B1 (2 minutes, settles FMT):** flash `bringup` MODE=2 (section 5). Cue left carries 440 Hz at -20 dBFS, cue right is silent. Plug the 6250 jack into powered speakers.
- Clean 440 Hz tone **only in the left** speaker: FM high is right. Done.
- Tone in the **right** speaker, or buzzy/distorted: pull FM low (I2S) and retest. If FM low is clean-left, record it here and swap the wire; no firmware change is needed because the firmware's data alignment never changes.
- Silence or a periodic pop: not a format problem; see B2.

**Bench test B2 (BCK at the PLL edge):** if B1 is silent with FM high and with FM low, the DAC's PLL may not be locking at 3.072 MHz. The fix would be firmware, not wiring: `SAI_16BIT` gives BCK = 32 fS = 1.536 MHz (bottom of the range) in I2S format, so FM would go LOW; cost: the cue is 16-bit. (`SAI_32BIT` does not help: it is also 64 fS.) This is a hypothesis, not a known failure; the 64 fS / 24-bit combination is what libDaisy's own examples drive.

---

## 4. SD card preparation

Rules from `sd_tracks.cpp` and `config.h` (read today) [V]:

| Rule | Value |
|---|---|
| Filesystem | **FAT32** (exFAT is disabled in libDaisy's `ffconf.h`; long file names are enabled, `_USE_LFN 1`, 255) |
| Location | **root directory only**; subfolders are ignored (`AM_DIR` skipped) |
| Which files | extension `.wav`, any case (`.WAV` fine) |
| Ignored | names starting with `.` (macOS `._foo.wav`), hidden/system files, directories |
| Max files | the **first 64** in directory order, then sorted by name, case-insensitive (so which 64 you get is arbitrary above 64; stay under 64) |
| Max file name | **under 64 characters** including `.wav` (`strlen >= 64` is skipped silently) |
| Display name | the stem, printable ASCII only (anything else becomes `?`), truncated to 20 characters |
| Which load first | after the sort, **index 0 -> deck A and index 1 -> deck B at boot**. Name files `01_...wav`, `02_...wav` to control this |
| Keep OFF the card | any `.bin`. The Daisy bootloader scans the SD root at power-up and **will flash a `.bin` it finds** over your firmware [V, bootloader tutorial] |

WAV formats the loader accepts (`sample_loader.h`) [V]: RIFF/WAVE, PCM 16-bit, PCM 24-bit, or IEEE float 32; 1 or 2 channels (also WAVE_FORMAT_EXTENSIBLE); any sample rate, but **only 48 kHz is correct and best**: other rates play at the right pitch by pitch-scaling but are not resampled. Rejected: 8-bit, more than 2 channels, RIFX, truncated headers. Stereo is down-mixed to mono at load, and everything is stored as 16-bit mono.

Maximum length: **338.6 s (5 min 38 s) per deck** (31 MiB mono 16-bit pool per deck); longer files play truncated and the panel is **not** told [V, README s6.1 + `config.h`].

### 4.1 Format the card (macOS)

```sh
diskutil list                                   # find the card, e.g. /dev/disk4. Check the size twice.
diskutil eraseDisk FAT32 DJDECK MBRFormat /dev/disk4     # DESTROYS the card. Use a 32 GB or smaller card.
```
Why: the Seed's FatFS reads MBR + FAT32 only; Disk Utility's default "GUID" scheme or exFAT shows up as `f_opendir` error 13 (no filesystem). Why <= 32 GB: FAT32 is the format SD cards of that size ship with; larger cards ship exFAT and are less tolerant of this path [I].

### 4.2 Convert audio (exact command, tested here with ffmpeg)

One file, mono 48 kHz 16-bit, capped at 338 s, metadata stripped:
```sh
ffmpeg -i "input.mp3" -vn -map_metadata -1 -af "pan=mono|c0=0.5*c0+0.5*c1" -ar 48000 -c:a pcm_s16le -t 338 "/Volumes/DJDECK/01_trackname.wav"
```
Whole folder:
```sh
i=1; for f in *.mp3 *.m4a *.flac; do [ -f "$f" ] || continue
  ffmpeg -n -i "$f" -vn -map_metadata -1 -af "pan=mono|c0=0.5*c0+0.5*c1" -ar 48000 -c:a pcm_s16le -t 338 "/Volumes/DJDECK/$(printf %02d $i)_$(basename "${f%.*}" | tr -c 'A-Za-z0-9\n' '_' | cut -c1-40).wav"
  i=$((i+1)); done
```
Why each flag: `-ar 48000` so no pitch scaling; `pcm_s16le` is the stored format already (24-bit would just be rounded at load) and halves the read time; the `pan` filter does (L+R)/2 exactly as the firmware's stereo down-mix does, in one channel, so the file is half the size and loads twice as fast (a 4-minute track is 23 MB); `-t 338` stays under the pool limit; `-map_metadata -1` drops ID3 and cover art; `-n` never overwrites. Mono is a recommendation; stereo input is also accepted. After copying: `dot_clean /Volumes/DJDECK && diskutil eject /Volumes/DJDECK`.

Load time is the SD read: about 23 MB at roughly 10 MB/s is a couple of seconds per mono track [estimate, not measured; the SD path has never run on hardware].

---

## 5. Toolchain and flashing, step by step

Each step: what, why, how. Targets verified in libDaisy `core/Makefile` at `f715e48`: `program-dfu`, `program-boot`, `program`; there is no other flash target.

**Step 1. Install the tools (macOS, Homebrew).**
```sh
xcode-select --install          # gives you make and git (skip if already installed)
brew install dfu-util ffmpeg
brew install --cask gcc-arm-embedded      # arm-none-eabi-gcc
arm-none-eabi-gcc --version; dfu-util --version
```
What: compiler (build firmware), dfu-util (USB flasher), ffmpeg (audio). Why the cask: the compiler is distributed as a Cask, not a formula [V, homebrew-cask file]. Version risk: Homebrew serves **GCC 15.3 on Apple silicon, 14.2 on Intel**; the firmware and libDaisy were built and verified with **13.2.1** (I rebuilt both today on 13.2.1). If a newer GCC fails to build libDaisy, install Arm GNU Toolchain 13.2.Rel1 from Arm's download page and put its `bin` first on `PATH` [B, version drift unverified].

**Step 2. Get libDaisy at the commit the firmware was built against, and build it.**
```sh
git clone https://github.com/electro-smith/libDaisy.git ~/libDaisy
cd ~/libDaisy && git checkout f715e48 && git submodule update --init --recursive
make -j8                         # produces build/libdaisy.a
```
Why that commit: the SD/UART/SAI APIs used by the firmware are as read at `f715e48`; master may move. `--recursive` pulls the ST HAL and CMSIS submodules, which the build needs. I ran exactly this today: `build/libdaisy.a` was produced, no errors.

**Step 3. Build the engine firmware for the bootloader (BOOT_SRAM).**
```sh
cd <project>/ee186_dj_deck_2026-10-19/03_daisy_audio_engine/firmware
make LIBDAISY_DIR=$HOME/libDaisy                   # APP_TYPE=BOOT_SRAM is already the default
ls build/ee186_daisy.bin
```
Expected tail of the output: `SRAM 147904 B (30 %)`, `DTCMRAM 26960 B`, `SDRAM 62 MB`, `QSPIFLASH 0 B`, `FLASH 0 B`, plus newlib `_write is not implemented` warnings, which are harmless [V, I reproduced this build today with 13.2.1; the .bin is about 130 KB]. Why BOOT_SRAM: the internal flash image is at 99 % (README), and our `ee186_sram.lds` puts the SD DMA buffers in AXI SRAM, which SDMMC1 can reach.

**Step 4. One-time: put the Daisy bootloader on the Seed.**
1. Connect the Seed to the laptop by USB.
2. Enter the STM32 system DFU: **hold BOOT, tap RESET, release BOOT** (Seed buttons; libDaisy bootloader doc: "resetting the device with the BOOT button held down"). The LED stays dark. Check: `dfu-util -l` must list a device `0483:df11` [V ID from Makefile].
3. `make LIBDAISY_DIR=$HOME/libDaisy program-boot` (writes `core/dsy_bootloader_v6_4-intdfu-2000ms.bin` to internal flash at `0x08000000`, then `:leave` resets) [V, Makefile].
What/why: the bootloader lives in the 128 KB internal flash and loads our app from QSPI flash into AXI SRAM at each power-up, which is what `BOOT_SRAM` means. It is a one-time step per board. After this the LED pulses for a 2.5 s grace period at each reset (it waits forever if there is no app yet).

**Step 5. Flash the app over USB DFU.**
1. The Seed must be in the **bootloader** grace period (LED pulsing): tap RESET, or press BOOT while pulsing to extend the grace indefinitely (rapid blinks acknowledge) [V, bootloader doc].
2. `make LIBDAISY_DIR=$HOME/libDaisy program-dfu` runs `dfu-util -a 0 -s 0x90040000:leave -D build/ee186_daisy.bin -d ,0483:df11` [V, Makefile]. That writes to QSPI flash at `0x90040000` and resets into your app.
3. If the LED shows an SOS pattern, the bootloader rejected the image (often: the app was built with the wrong `APP_TYPE`, or a stray `.bin` is on the SD card) [V, doc].
`program-dfu` does not build; run `make` first.

**Day-to-day loop:** edit, `make`, tap RESET (or BOOT to hold the grace period), `make program-dfu`.

**Optional profiling build:** `make LIBDAISY_DIR=... CPU_PROFILE=1` adds USB serial output every 2 s (cycles per block and UART counters). `hw.StartLog(false)` does not wait for a terminal. Read it on macOS with `ls /dev/cu.usbmodem*` then `screen /dev/cu.usbmodemXXXX 115200` (baud is ignored for USB CDC; quit with Ctrl-A K).

### 5.0 Optional: SWD debugging with the Treedix JTAG→SWD adapter (added 2026-12-01)

**What it is:** the team bought a Treedix "JTAG (2×10 2.54 mm) to SWD (2×5 1.27 mm)" adapter board with a 200 mm female-to-female ribbon (Amazon B0CNYW7QWQ; listing title only, Amazon blocks automated reads of the full page: https://www.amazon.ca/dp/B0CNYW7QWQ). It lets a debug probe with the classic **20-pin JTAG** plug (a standalone ST-LINK/V2, a J-Link and many lab probes) connect to a **10-pin 1.27 mm Cortex SWD** header.

**Why you might want it:** USB DFU (Steps 4–5) only flashes. A probe gives you breakpoints, single-stepping and live variable watch on the Seed, which is the fastest way to find a hard fault or a stuck SD mount. Daisy's own docs recommend the ST-LINK V3 mini for this and say to centre the probe's connector on the Seed's debug header "so that there are an even number of pins on either side" (https://docs.daisy.audio/tutorials/cpp-dev-env/). That points to a 14-pin STDC14 cable on a 10-pin header (inference). With the Treedix adapter you can use a 20-pin probe instead.

**How:**
1. Find the Seed3's 2×5 fine-pitch debug header and check it is populated. Daisy's docs don't state its position or whether Seed3 ships with it fitted. Look at the board; if there is only a footprint, the adapter can't plug in without soldering a 2×5 1.27 mm header.
2. Probe's 20-pin cable → adapter's 2×10 side. Adapter's 2×5 side → ribbon → Seed header, **red stripe = pin 1** on both ends.
3. Power the Seed from its own USB. The probe only senses VTref.
4. Flash and debug with the Daisy toolchain's OpenOCD path (`task build_and_program` / F5 in VS Code per the docs page above). DFU stays the normal path; the probe is for debugging.

**Physical note (v7 CAD):** the Daisy sits inside the right deck. Debug with that deck lifted off (4 × M3 from under the plywood). Don't plan to route the ribbon through the case.

**The Nucleo doesn't need this adapter.** Its on-board ST-LINK already debugs the L4R5 over the USB cable.

### 5.1 Bring-up sketch (new, in `08_assembly/bringup/`)

The engine has no blink, no sine and no file listing, so I added a 70-line libDaisy-only sketch: `bringup/main.cpp` + `bringup/Makefile`. It uses the same SAI2 and SDMMC settings as the engine. **Compile-checked today with arm-none-eabi-gcc 13.2.1 against `f715e48` for all four modes; it has not run on hardware.** It builds with `APP_TYPE=BOOT_QSPI` (so the SD DMA buffers are already in AXI SRAM and it needs no linker patch); it needs the bootloader from Step 4.
```sh
cd 08_assembly/bringup
make LIBDAISY_DIR=$HOME/libDaisy MODE=0     # blink
make LIBDAISY_DIR=$HOME/libDaisy MODE=1     # master sine
make LIBDAISY_DIR=$HOME/libDaisy MODE=2     # master + cue sine
make LIBDAISY_DIR=$HOME/libDaisy MODE=3     # SD mount + list over USB serial
make LIBDAISY_DIR=$HOME/libDaisy program-dfu     # after RESET into the bootloader
```
Run `make clean` (or delete `build/`) between modes, since the mode is a compile-time define.

---

## 6. First-sound ladder (pass / fail)

Do the rungs in order. Do not go up a rung until the one below passes.

| Rung | What you do | PASS | FAIL, check |
|---|---|---|---|
| **a. Blink** | bring-up `MODE=0`, flash, power from USB | on-board LED blinks 2 Hz (250 ms on / 250 ms off) | No LED: `dfu-util -l` shows nothing -> redo BOOT+RESET; SOS pattern -> wrong APP_TYPE for the bootloader; LED pulsing forever -> app not written, rerun `program-dfu` within the grace period |
| **b. Sine on the codec to the JBL** | `MODE=1`; wire pins 18, 19, 20 to jack 3692, cable 2698 to JBL AUX; JBL volume low | clean tone **left = 440 Hz (A4), right = 660 Hz (E5)**; silent between tones, no hiss, no clicks | One channel dead: tip/ring swapped or jack lug wrong (continuity test, 2.3); hum: sleeve not on AGND; nothing: JBL not on AUX |
| **c. SD mount + list over USB serial** | wire 2.1; card FAT32 with a few `.wav`; `MODE=3`; open serial with `screen` (the sketch waits for a terminal) | prints `sdmmc init: OK`, `f_mount: 0`, `f_opendir: 0`, then one line per entry, and the LED blinks fast (100 ms). Your `.wav` names appear | `f_opendir` 13 = no FAT filesystem (reformat MBR/FAT32); `f_mount`/`f_opendir` nonzero or hangs = wiring: swap-check the reversed D-order (2.1), shorten CLK, add the 47k pull-ups, lower speed is already 25 MHz; slow LED = failure |
| **d. WAV plays on master (the real engine)** | flash the **engine** (Step 3 + 5) with the card inserted; wire the USB-UART adapter (2.4); `python3 fake_panel.py --port /dev/cu.usbserial-XXXX --baud 1000000 --interactive`; press **Space** (Tab selects deck, so deck A first) | engine LED on at boot (SD ok); panel prints the Daisy `HELLO`; track A plays from the **JBL** (master) | LED off = SD failed (back to rung c); no HELLO = UART crossed wrong, adapter not 3.3 V, or baud: swap D13/D14 first; silence with HELLO ok = deck empty (no `.wav`, or file rejected: use 48 kHz 16-bit mono) |
| **e. Cue on the PCM5102** | same session; press **p** to cycle the phones source until deck A is on cue (modes in `fake_panel.py` are A+master, B, A+B, master); powered speakers on the 6250 jack | track A audible on the cue output at the same time as the JBL (or alone) | silence: re-run **bring-up MODE=2** (rung e0) to separate wiring from engine. e0 PASS = clean 440 Hz only on the cue **left** (that is also test B1 / FMT). Cue late or glitchy by a block: the README's two-SAI offset risk (fallback B in README s9) |
| **f. fake_panel moves the crossfader** | `python3 fake_panel.py --port ... --baud 1000000 --scenario crossfade --duration 4` (plays both decks, sweeps xfader A -> B -> A, sets cue to deck B); or interactive **z / x** | on the JBL you hear deck A fade out as deck B fades in over 4 s and back; the crossfader is constant-power (no dip in the middle); no `ERROR` lines printed | `ERROR(WATCHDOG)` = the link stalled; `RESYNC_REQ` bursts = dropped bytes (adapter latency at 1 Mbaud, README risk 3; fall back to `--baud 921600` only if the firmware's `PROTO_BAUD` is changed to match, PROTOCOL.md s10) |

Adapter note: the adapter must be 3.3 V logic and support 1,000,000 baud (FTDI-class chips do, `pip3 install pyserial` first). **[unverified for your specific adapter, per 02_protocol/README]**.

Order of evidence for "what is broken": a, b prove the Seed + codec + flashing; c proves the SD wiring in isolation; d proves SD + UART + decode + master; e0 then e prove SAI2 + DAC; f proves control flow.

---

## 7. If the Daisy is late: laptop stand-in

What exists (`03_daisy_audio_engine/host_test`, read today): the engine's pure-C DSP core compiled on the laptop, driven by `harness.c` as a scripted 10-second performance that **renders offline to WAV files** (`out/demo_master.wav`, `out/demo_cue.wav`) plus 114 DSP checks, 52 UART-link checks and a lock-free stress test; `./harness a.wav b.wav` renders your own 16-bit WAVs. **There is no real-time laptop engine, no audio device output, and no serial input in it.**
Smallest real-time stand-in (describe only, not built), about 100-150 lines:
1. Python with `ee186_proto.py` (the protocol library, already byte-identical to C) and `pyserial` reading the Nucleo's USART from a USB-UART adapter (or fake_panel over a pty for development).
2. Decode MCU packets to a few state variables: crossfader, two channel volumes, play flags, jog deltas.
3. `numpy` + `sounddevice` output callback (48 kHz, blocksize 256) mixing two decoded WAVs (`soundfile`) with a constant-power crossfade and a playback-rate variable driven by jog.
4. Send back HELLO and DECK_STATUS so the panel's NO-DAISY watchdog stays quiet.
That proves the panel and the protocol on real audio. It does not exercise the EQ or scratch DSP (unless you call the C engine through `ctypes`, which is a bigger job).

---

## 8. Quick troubleshooting

| Symptom | Likely cause | Check |
|---|---|---|
| Seed does not appear in `dfu-util -l` | not in DFU | BOOT held, tap RESET, release BOOT; different USB cable (data, not charge-only) |
| App flashed, nothing happens, SOS on LED | bootloader rejected the image | rebuild with `APP_TYPE=BOOT_SRAM` (or BOOT_QSPI), unplug SD, retry |
| Card works on rung c but engine LED off | engine uses the same init; check the card has a `.wav` and no subfolder-only content; engine LED = mounted + root readable | rung c output |
| A `.bin` file on the SD card | bootloader will flash it at boot | delete it |
| UART frames bad after 1 min | adapter or wiring at 1 Mbaud | shorter wires, common ground, lower rate is a firmware change |
| PCM5102 silent | SCK strap, mute, or format | rung e0 and tests B1 / B2 in 3.4 |

---

## 9. Verified vs unverified

### Verified today [V]
| Fact | Source |
|---|---|
| SD pins: PC12 CK, PD2 CMD, PC8 D0, PC9 D1, PC10 D2, PC11 D3, fixed | libDaisy `src/per/sdmmc.h`, `sdmmc.cpp` @ f715e48: https://github.com/electro-smith/libDaisy/blob/f715e48/src/per/sdmmc.h |
| D-number to STM32 pin table (D1=PC11 ... D6=PC12, D13=PB6, D14=PB7, D24-D28) | libDaisy `src/daisy_seed.h` @ f715e48 |
| Header pin numbers 1-40, AUDIO IN/OUT, AGND, 3V3A pin 21, 3V3D pin 38, VIN pin 39, GND pin 40 | libDaisy `doc/Daisy_Seed_Rev4_Pinout.csv` and Daisy Seed datasheet v1.0.5: https://www.electrokit.com/upload/product/41020/41020659/Daisy_Seed_datasheet_v1.0.5.pdf |
| Audio out 0 dBFS = 1 Vrms, 100 Ohm; AGND must connect to DGND; VIN 4-17 V; USB + VIN together is safe; SD wants 47k pull-ups except pin 7 | same datasheet |
| SAI2 pin/config the firmware uses; SAI_24BIT = MSB-justified (FS high, no delay, 64 BCK/frame) | libDaisy `src/per/sai.cpp` @ f715e48; ST HAL `stm32h7xx_hal_sai.c` `SAI_InitI2S`: https://github.com/STMicroelectronics/stm32h7xx_hal_driver (commit 404a70d, the one libDaisy pins) |
| UART1 on D13/D14, SDMMC speed `STANDARD`, 24-bit SAI2, SAI/SD use | `firmware/main.cpp`, `sd_tracks.cpp` (read) |
| Board-version detect, Seed 3 supported by the same init path | libDaisy `src/daisy_seed.cpp` `CheckBoardVersion` / `ConfigureAudio` |
| `program-dfu`, `program-boot`, addresses 0x90040000 / 0x08000000, PID df11, bootloader bin name | libDaisy `core/Makefile` @ f715e48 |
| Bootloader behavior (grace period, BOOT extends it, SOS on error, SD `.bin` auto-flash, needs 4-bit SD) | libDaisy `doc/md/_a7_Getting-Started-Daisy-Bootloader.md`; https://daisy.audio/tutorials/_a7_Getting-Started-Daisy-Bootloader/ |
| Adafruit 4682: 3 V only, SDIO labels CLK/CMD/D0/D1/DAT2/D3, DET (4.7k pull-up), pull-ups on SDIO pins | https://learn.adafruit.com/adafruit-microsd-spi-sdio/pinouts and https://www.adafruit.com/product/4682 |
| Adafruit 6250: labels VIN, 3V, GND, WSEL, DIN, BCK, MCK, Lout, Rout, G, DE, FIL, MU, FM; FM high = left-justified; 3-5 V in, 3.3 V logic; no MCK needed; not for headphones (>= 1 kOhm) | https://learn.adafruit.com/adafruit-pcm510x-i2s-dac/pinouts and https://www.adafruit.com/product/6250 |
| PCM5102A: FMT low = I2S, high = left-justified; rising-edge BCK; 24-bit at 48/64 fS; SCK-low PLL; 48 kHz needs BCK 1.536-3.072 MHz | TI datasheet https://www.ti.com/lit/ds/symlink/pcm5102a.pdf |
| Jack 3692: tip = left, ring = right, sleeve = ground, non-switching | https://www.adafruit.com/product/3692 |
| Cable 2698: 1 m, 3.5 mm male both ends, stereo | https://www.adafruit.com/product/2698 |
| Nucleo USART3 = PD8 TX / PD9 RX, Zio D1/D0, CN10-14/16 | team file `04_control_surface_fw/PINMAP.md` (not re-checked against ST's manual) |
| Homebrew: `gcc-arm-embedded` is a cask; `dfu-util` is a formula | https://github.com/Homebrew/homebrew-cask/blob/HEAD/Casks/g/gcc-arm-embedded.rb ; https://github.com/Homebrew/homebrew-core/blob/HEAD/Formula/d/dfu-util.rb |
| libDaisy `f715e48` builds (`libdaisy.a`), the engine firmware builds for BOOT_SRAM, and the bring-up sketch compiles in all four modes, with arm-none-eabi-gcc 13.2.1 | rebuilt in this sandbox today |
| ffmpeg command yields 48 kHz mono pcm_s16le WAV | run in this sandbox |

### Unverified [I] / needs the bench [B]
| Item | Why | How to settle |
|---|---|---|
| Header orientation (pin 1 corner, 20 faces 21) | datasheet text has no figure description I could read | silkscreen on the board |
| Seed 3 pinout identical to the 1.x pinout | no Seed 3 pinout document found | silkscreen vs section 0 |
| Seed outputs AC-coupled | datasheet silent; only forum statements | scope or multimeter DC offset on pin 18 vs pin 20 (should be about 0 V) |
| Which lug of jack 3692 is tip / ring / sleeve | product page does not say | continuity with the plug inserted |
| 4682 silkscreen aliases DI/DO/CS = CMD/DAT0/DAT3 | Adafruit pages do not state it; SD standard does | continuity from the card slot pins |
| Adafruit pull-up values (4682 SDIO, 6250 FM/MU/FIL/DE defaults) | not published | I tie FM high, MU high, FIL/DE low explicitly; SD: add 47k if flaky |
| PCM5102A LRCK polarity in LJ mode and PLL lock at 3.072 MHz (top of range) | extracted TI text does not describe Fig 13; range edge | tests B1, B2 |
| 3V3 pin current capacity | datasheet: not specified | if the card browns out, power the 6250 from a separate 3.3 V / USB rail |
| Newer GCC (14/15 from Homebrew) builds libDaisy cleanly | only 13.2.1 tested | Arm GNU Toolchain 13.2.Rel1 fallback |
| Everything on hardware: SD at 25 MHz, UART at 1 Mbaud next to the audio IRQ, SAI2 timing, 2-SAI offset race | the engine has never run on a Seed (README s4) | the ladder |
| USB-UART adapter at 1 Mbaud, 3.3 V | not specified | check the adapter's datasheet |
| Bring-up sketch behavior | compiled only | rungs a, b, c, e0 |
