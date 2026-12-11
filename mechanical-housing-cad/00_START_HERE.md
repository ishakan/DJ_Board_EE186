# EE 186 DJ Deck: start here

Updated 2026-12-09. Demo: Friday Dec 11.

## Where things are

| Folder or file | What's in it |
|---|---|
| **EE186_DJ_tracker.xlsx** (open with Google Sheets) | Everything done and still open, plus tabs for the **Print list**, **Pin map** and **Demo checklist**. Change a row's Status when you finish something |
| Assembly and wiring guide (web page) | Step-by-step build with exploded drawings and wiring diagrams: https://claude.ai/artifact/V2yTMnERqm5EKB3PYRSdwN |
| 01 Wiring | NUCLEO_WIRING and DAISY_WIRING: full pin tables. **Read the 2026-12-09 banner at the top of each first** |
| 02 Print (STL) | Every part to print, already in mm. The Print list tab gives quantities, material and orientation |
| 03 Laser (DXF) | Plywood base, 564 × 345 mm, red lines = cut |
| 04 CAD (STEP) | The full v7 assembly plus one STEP per printed part, for anyone who wants to edit or measure |
| 05 Code | Firmware source (final_clean.zip, 1 MB) and its README (build, flash, test) |
| 06 Reference | Renders and the older v7 print guide (its servo parts are superseded) |

These files are **snapshots**. The working copies live on Marlon's laptop. If you find a mistake, add a row to the tracker rather than editing the docs here.

## How the system works now

- **Daisy Seed2 DFM:** reads `DECKA.WAV` and `DECKB.WAV` from the SD card (MH-SD reader on SPI), mixes them and sends the audio to the Nucleo over I2S.
- **NUCLEO-L4R5ZI-P:**
  - Reads the panel: 3 slide pots on A0–A2, and 6 buttons (PLAY, CUE and SYNC per deck).
  - Sends commands to the Daisy over UART at 115200 baud.
  - Plays the mix through its DAC (PA4/PA5) into the jack and the speaker's AUX input.
- **Not in the firmware yet:** EQ, tempo, beat sync, the display and spinning platters. Those pots and buttons can be wired, but they don't do anything yet.
- **SO-101 arm:** presses PLAY and drags the crossfader. It re-zeroes on the yellow CAL post first.

## The three things most likely to go wrong

1. **Pins:**
   - The slide pots must be on **A0 (channel A), A1 (channel B) and A2 (crossfader)**.
   - **CUE A goes on PF0 and SYNC A on PF1, not PE4/PE5.** Those pins now carry the audio from the Daisy.
2. **Songs:** both songs must be the **same BPM**, because there's no tempo or sync. Use stereo, 48 kHz, 16-bit WAV, named exactly `DECKA.WAV` and `DECKB.WAV`.
3. **Power:**
   - Never power the servos from the Nucleo. The MG995s need their own 6 V supply of at least 4 A.
   - Don't connect the Daisy's and Nucleo's 3V3 pins together.

## Printing in one paragraph

- **Settings:** PLA or PETG, 0.2 mm layers, 3 walls, 15 % infill. Use a 0.4 mm nozzle for every small part.
- **Batch 0 first:** print the test coupon and check the fits.
- **Superseded parts:** the v7 switch puck, the 9 g servo cradle and the v7 platter are replaced by `switch_puck_v7_1` and the MG995 cage and platter.
- **Platter hub length:** pick it from the table in "MG995 parts README". It depends on your servo's horn height.
