# NUCLEO-L4R5ZI-P wiring table - EE 186 DJ deck (actual parts)

> **2026-12-09: the code in `Downloads/final` is the build of record. Read this before the v7 banner below.**
> The team's working firmware changed the system architecture, so these rows now win over anything further down:
>
> | Function | Nucleo pin (header) | Notes |
> |---|---|---|
> | UART to Daisy | PD8 TX (CN10-14), PD9 RX (CN10-16), GND | **115200 baud**, 7-byte packets (`final/shared/mixer_protocol.h`), not the 1 Mbaud COBS protocol |
> | I2S audio **from** the Daisy | PE4 WS (CN9-16), PE5 BCLK (CN9-18), PE6 DATA (CN9-20) | SAI1 block A receiver. These pins are taken, so v7's CUE A, SYNC A and ERROR LED moved (below) |
> | **Audio out** (master) | PA4 left, PA5 right: DAC1 outputs | **The master jack is fed from the Nucleo, not the Daisy.** 10 µF in series per channel (+ toward the Nucleo), sleeve to GND. PA5 is no longer free for the display's SPI clock |
> | Channel fader A / B, crossfader | PA3 (CN9-1), PC0 (CN9-3), PC3 (CN9-5) | Unchanged. Read by `mixer_controller.c` since 2026-12-09 |
> | PLAY A / CUE A / SYNC A | PE2 (CN9-14) / **PF0 (CN9-21)** / **PF1 (CN9-19)** | CUE A and SYNC A moved off PE4/PE5 |
> | PLAY B / CUE B / SYNC B | PF8 (CN9-24) / PF7 (CN9-26) / PF9 (CN9-28) | Unchanged |
> | Error indicator | On-board LD3 (red, PB14) | Panel LED4 dropped; PE6 is I2S data |
> | Display | Not in this build | If you add it, use SPI3 (PC10 SCK / PC12 MOSI), not SPI1: PA5 is the DAC |
> | EQ ×6, tempo ×2, browse encoder | Pins as in the table below | **Wired but unused**: the Daisy mixer has no EQ, tempo or browse yet, so these do nothing until it does |
> | Jog servos | PE9 / PE11 (TIM1) | Unchanged, but not driven by this build's firmware yet |
>
> The Daisy side (Seed2 DFM, MH-SD card reader on SPI, I2S out) is summarised at the top of `DAISY_WIRING.md`. Earlier versions of this file are in `_archive/`.

> **v7 update, 2026-12-01: read this first.** These changes bring the table in line with the v7 CAD and the parts in hand. The 2026-11-15 original is in `_archive/`.
>
> | What changed | Before | Now | Why |
> |---|---|---|---|
> | Jog platters | STS3215 servos, IDs 7 and 8 on the follower bus | **2 × MG995 (continuous-rotation version; 2026-12-08, replaces the converted MS18s), driven by PWM**: TIM1_CH1 on PE9 (CN10-4, D6) and TIM1_CH2 on PE11 (CN10-6, D5). They run on **their own 5 V supply** with a shared ground | A hobby servo takes a 50 Hz pulse, not bus packets. Mechanics: `09_cad/v7/mg995_2026-12-08/` (cage on the existing deck posts) |
> | ERROR LED (LED4) | PE11 | **PE6** (CN9-20, D59) | PE11 is now the second servo PWM pin |
> | Buttons | 11 direct buttons (PLAY, CUE, LOAD, HOTCUE 1–2 per deck + SHIFT) | **6 panel buttons: PLAY, CUE and SYNC per deck.** LOAD is the browse-encoder push. The HOTCUE and SHIFT pins become spares | The v7 panel has exactly 6 button cups (PLAY/CUE/SYNC × 2). The protocol already has SYNC as button 2 |
> | Tactile switches | Lab64 12 mm, 4 legs | **Adafruit 367, 6 × 6 mm, 4 legs.** Same wiring rule: use diagonally opposite legs | The v7 cap and puck are sized for it |
> | Rotary pots | "10 k" | **B100K (100 kΩ)**: up to 25 kΩ source at mid-travel. The 100 nF wiper cap is **required**, and the ADC sample time goes from 92.5 to **247.5 cycles** | See section 2 |
>
> Firmware impact (`04_control_surface_fw`): the skeleton still implements the October plan (4×4 pad matrix, I2C SSD1306, TIM1/TIM3 jog encoders, STS jog servos, 92.5-cycle sampling). It has to be ported to this table before it runs on the board.

Date 2026-11-15. Supersedes the pin plan of PINMAP.md (2026-10-19) for everything on the Nucleo side. Team wires by **connector label**; every row gives MCU pin AND connector pin.
Tags: **[V-DS]** verified in DS12023 Rev 5 (the provided PDF) · **[V-Z]** verified against Zephyr/Mbed pin tables (Arduino D0-D15/A0-A5) · **[V-UM]** from the ST UM2179 Zio table as returned by the fetch tool (page summary, not the PDF; ST PDF itself returned 403) and consistent with PINMAP.md · **[U]** unverified, check before soldering.

Dropped from the October plan: TIM1/TIM3 encoder jogs (PE9/PE11/PE3/PE4) - jog platters are now PWM-driven 9 g servos on TIM1 (v7; see the banner) · 4x4 pad matrix + COL4/5 (PF12-15, PE13/10/8/7) - replaced by 11 direct buttons · I2C1 SSD1306 on PB8/PB9 - OLED is now SSD1327 on SPI1 · FILT_A/FILT_B pots (PA6/PA7) and MASTER/CUE optional pots - no filter pots; PA6/PA7 freed for SPI1 · analog mux fallback (CD74HC4067) - not needed with 11 channels · BROWSE2 (PG0/PG1) off-by-default second encoder - PG0/PG1 reused for push/button · Part-2 RECORD/REPLAY/MODE buttons (PD14/PD15) - PD14/PD15 reused for OLED CS/DC.

## 1. Master table (sorted by connector, then pin)

Power rule: **one** 3V3 pin exists on the Zio headers (CN8-7); GND pins exist on CN7-8, CN8-11, CN8-13, CN9-12, CN9-23, CN10-5, CN10-17, CN10-22, CN10-27 (9 total, plus AGND CN10-3) [V-UM]. Put a **breadboard 3V3 rail fed from CN8-7 and a GND rail fed from CN8-11 (+ CN9-12 for a second tie)**; everything below that says "3V3 rail" / "GND rail" goes there. Total load is small (11 pots ~4 mA, OLED ~20-40 mA, LEDs ~5 mA each).

| Part / signal | Wire to (part pin) | MCU pin | Connector + pin + Zio label | Peripheral / AF | Notes |
|---|---|---|---|---|---|
| **CN7** | | | | | |
| OLED GND | OLED GND | - | CN7-8 GND | - | nearest GND to SPI pins [V-UM] |
| OLED CLK (2026-12-09: **conflict**, PA5 is now DAC out; display not in the build) | OLED CLK | PA5 | CN7-10 D13 | SPI1_SCK AF5 | [V-DS][V-Z]. TT_a pin, 3.3 V only. LD1 must stay on PC7 (see sec. 4) |
| OLED DIN | OLED DIN | PA7 | CN7-14 D11 | SPI1_MOSI AF5 | [V-DS][V-Z]. FT_fla |
| (MISO unused) | leave open | PA6 | CN7-12 D12 | - | set SPI1 "Transmit only master" so PA6 stays free |
| OLED CS | OLED CS | PD14 | CN7-16 D10 | GPIO out, push-pull, init HIGH | software NSS [V-Z] |
| OLED DC | OLED DC | PD15 | CN7-18 D9 | GPIO out | [V-Z] |
| OLED RST | OLED RST | PF12 | CN7-20 D8 | GPIO out, init HIGH | [V-Z] |
| OLED VCC | OLED VCC | - | 3V3 rail (CN8-7) | - | 3.3 V/5 V module; use 3.3 V |
| **CN8** | | | | | |
| 3V3 source | rail | - | CN8-7 +3.3V | - | only Zio 3V3 pin [V-UM] |
| GND source | rail | - | CN8-11 GND (also CN8-13) | - | [V-UM] |
| Servo bus F TX | adapter F pin "TX" via **330 ohm** | PC10 | CN8-6 D45 | UART4_TX AF8 | [V-DS] FT |
| Servo bus F RX | adapter F pin "RX" | PC11 | CN8-8 D46 | UART4_RX AF8 | [V-DS] FT (5 V tolerant) |
| **CN9** (A0-A5 left column, D5x-D7x right column) | | | | | |
| VOL_A wiper (slide 4219 #1) | wiper | PA3 | CN9-1 A0 | ADC1_IN8 | [V-DS][V-Z]. TT_a: 3.3 V only |
| E-STOP sense | NC aux contact to GND | PD7 | CN9-2 D51 | GPIO in, pull-up | high = open/pressed/wire cut (fail-safe) [V-UM] |
| VOL_B wiper (slide #2) | wiper | PC0 | CN9-3 A1 | ADC1_IN1 | [V-DS][V-Z] |
| Servo bus L RX | adapter L pin "RX" | PD6 | CN9-4 D52 | USART2_RX AF7 | [V-DS] FT |
| XFADER wiper (slide #3) | wiper | PC3 | CN9-5 A2 | ADC1_IN4 | [V-DS][V-Z] |
| Servo bus L TX | adapter L pin "TX" (direct; add 330 ohm if wanted) | PD5 | CN9-6 D53 | USART2_TX AF7 | [V-DS] |
| EQ LOW A wiper | wiper | PC1 | CN9-7 A3 | ADC1_IN2 | [V-DS][V-Z] |
| EQ MID A wiper | wiper | PC4 | CN9-9 A4 | ADC1_IN13 | [V-DS][V-Z] |
| ARM button | SW to GND | PD3 | CN9-10 D55 | GPIO in, pull-up | PD3 is also USART2_CTS: leave CTS off |
| EQ HIGH A wiper | wiper | PC5 | CN9-11 A5 | ADC1_IN14 | [V-DS][V-Z] |
| GND | - | - | CN9-12 GND | - | switch-strip ground |
| PLAY A | SW leg to GND | PE2 | CN9-14 D56 | GPIO in, pull-up | [V-UM] |
| **CUE A** (2026-12-09: moved, PE4 is I2S WS) | SW | **PF0** | **CN9-21 D68** | GPIO in, pull-up | |
| **SYNC A** (2026-12-09: moved, PE5 is I2S BCLK) | SW | **PF1** | **CN9-19 D69** | GPIO in, pull-up | no Daisy support yet |
| (2026-12-09: PE6 is I2S DATA from the Daisy; the error LED is the on-board LD3) | - | PE6 | CN9-20 D59 | SAI1 | |
| (spare, v7; was HOTCUE 2 A) | - | PE3 | CN9-22 D60 | - | no v7 panel button |
| GND | - | - | CN9-23 GND | - | |
| PLAY B | SW | PF8 | CN9-24 D61 | GPIO in, pull-up | |
| CUE B | SW | PF7 | CN9-26 D62 | GPIO in, pull-up | |
| **SYNC B** (v7; was LOAD B) | SW | PF9 | CN9-28 D63 | GPIO in, pull-up | protocol button 2 |
| (spare, v7; was HOTCUE 1 B) | - | PG1 | CN9-30 D64 | - | FT, VDD domain [V-DS] |
| (spare, v7; was HOTCUE 2 B) | - | PF0 | CN9-21 D68 | - | |
| (spare, v7; was SHIFT) | - | PF1 | CN9-19 D69 | - | |
| Browse enc A | enc pin A | PD0 | CN9-25 D67 | GPIO in, pull-up (EXTI or 1 kHz poll) | |
| Browse enc B | enc pin B | PD1 | CN9-27 D66 | GPIO in, pull-up | |
| Browse enc push (LOAD) | enc switch pin | PG0 | CN9-29 D65 | GPIO in, pull-up | other switch pin to GND. v7 has no LOAD buttons, so which deck a push loads into is Daisy policy (suggest: the deck that is not playing) |
| (spare) | - | PF2 / PB6 / PD4 | CN9-17 D70 / CN9-15 D71 / CN9-8 D54 | - | free spares |
| **CN10** | | | | | |
| EQ LOW B wiper | wiper | PB1 | CN10-7 A6 | ADC1_IN16 | [V-DS] FT_a |
| EQ MID B wiper | wiper | PC2 | CN10-9 A7 | ADC1_IN3 | [V-DS] |
| EQ HIGH B wiper | wiper | PA1 | CN10-11 A8 | ADC1_IN6 | [V-DS] |
| TEMPO A wiper | wiper | PA2 | CN10-13 D26 | ADC1_IN7 | [V-DS]; PA2 is NOT the ST-LINK VCP on this board (that is PG7/PG8) |
| TEMPO B wiper | wiper | PA0 | CN10-29 D32 | ADC1_IN5 | [V-DS] |
| Daisy RX <- Nucleo TX | Daisy UART RX | PD8 | CN10-14 D1 | USART3_TX AF7 | [V-DS][V-Z] |
| Daisy TX -> Nucleo RX | Daisy UART TX | PD9 | CN10-16 D0 | USART3_RX AF7 | [V-DS][V-Z] |
| Daisy GND | Daisy GND | - | CN10-17 GND | - | mandatory common ground |
| LED1 (PLAY A) | resistor to LED anode, cathode to GND | PF15 | CN10-12 D2 | GPIO out | 330 ohm [V-Z] |
| LED2 (PLAY B) | " | PE13 | CN10-10 D3 | GPIO out | |
| LED3 (LINK) | " | PF14 | CN10-8 D4 | GPIO out | |
| **JOG SERVO A signal** (v7) | MS18 A orange wire | PE9 | CN10-4 D6 | TIM1_CH1 AF1 [Zephyr DB, PINMAP] | 50 Hz PWM, see section 2 |
| **JOG SERVO B signal** (v7; LED4 moved to PE6) | MS18 B orange wire | PE11 | CN10-6 D5 | TIM1_CH2 AF1 [Zephyr DB, PINMAP] | 50 Hz PWM |
| Jog servo ground | both MS18 brown wires + 5 V supply GND | - | CN10-5 GND | - | **one** wire from the servo-supply ground to here: the shared reference for the PWM signal |
| GND | - | - | CN10-5 / 22 / 27 | - | extra grounds for LED cathodes |
| **On-board** | | | | | |
| LD1 green / LD2 blue / LD3 red | - | PC7 / PB7 / PB14 | on board | GPIO out | usable as extra status |
| B1 user button | - | PC13 | on board | GPIO in (EXTI13) | active high, board pull-down |

Pot ends (all 11): one end to 3V3 rail, other end to GND rail (rotary: outer lugs; slide: outer legs). Pot wipers share one 100 nF to GND each (see sec. 2).

Count (v7): 11 ADC + 6 buttons + ARM + E-STOP + 3 encoder + 2 jog PWM + 3 UARTs (6 pins) + 5 OLED/SPI (SCK, MOSI, CS, DC, RST) + 4 LEDs. Spares: PE3, PG1, PF0, PF1, PF2, PB6, PD4 (+PA4, PB0, PC6 etc. not verified).

## 2. Per-part recipes

| Part | What / why / how |
|---|---|
| **Rotary pots (8)** | Ends to 3V3 and GND rail; wiper to the ADC pin. Reference is 3.3 V so full travel = full scale and the pin never exceeds VDD. **v7: these are B100K (100 kΩ), so the source resistance seen by the ADC peaks at 25 kΩ at mid-travel (R/4), 10× the 2.5 k this row first assumed.** **100 nF from wiper to GND at the Nucleo pin is required, not optional**: the ADC sample-and-hold cap (a few pF) kicks charge back on every sample, and 100 nF absorbs it (error ≈ C_sh/100 nF ≈ 5e-5 of full scale, well under 1 LSB). Without the cap, a 25 k source needs about 10 time constants (25 k × ~12 pF ≈ 0.3 µs each, so about 3 µs) to settle to 12 bits, which is right at the 92.5-cycle (3.1 µs) limit. That is why the sample time goes to 247.5 cycles (8.3 µs). The RC (25 k × 100 nF = 2.5 ms) is also a low-pass for servo and mains noise, and is still fast for a hand or a gripper. Wire = twisted/short; swap the two end wires to flip direction. |
| **Slide pots Adafruit 4219 (3)** | 10 k linear, 3 legs. Standard 3-terminal: outer legs = ends, centre leg = wiper [U: Adafruit page does not state it - confirm with a meter: outer-to-outer reads 10 k fixed; centre-to-outer changes with the slider]. Same 100 nF recipe. Breadboard-friendly legs. |
| **Encoder Adafruit 377 (PEC11-4215F-S24)** | 3-pin side = A, C (middle, common), B; other side = 2-pin push switch. C to GND rail, A to PD0, B to PD1, MCU internal pull-ups (~40 k). Add 10 nF A-GND and B-GND if the state machine sees bounce. Push: one pin to PG0 (pull-up), other to GND. 24 pulses/rev, detented, so poll at 1 kHz or use EXTI. Pin order from the Bourns PEC11 datasheet convention [U: not shown on the Adafruit page; verify by continuity]. |
| **Tactile switches (6, v7: Adafruit 367 6 × 6 mm)** | Same rule as the Lab64 12 mm 4-leg parts: legs on the same side are internally shorted, so wire **diagonally opposite legs**: one to the GPIO, the other to GND. Internal pull-up on, so pressed = low. Firmware debounce ~5 ms. Use GND at CN9-12 / CN9-23 right next to the strip. |
| **OLED Waveshare 1.5" SSD1327** | Back resistors BS1=BS2=0 selects **4-wire SPI, the factory default** [Waveshare wiki: "Interface selection"; it does not say whether you must re-solder, so check the 0-ohm positions on the board]. Wiring: VCC 3V3, GND, DIN PA7, CLK PA5, CS PD14, DC PD15, RST PF12. SPI mode 0 (CPOL 0, CPHA 0) per wiki. Wiki gives no max clock [U]: run SPI1 at 7.5 MHz (PCLK2 120 MHz / 16), well within SSD1327's ~10 MHz class. 3.3 V operation: wiki says 3.3 V/5 V working voltage; logic level not stated [U]. Pulse RST low 10 ms at boot. |
| **UART to Daisy** | USART3, 1 Mbaud 8N1: Nucleo PD8 (TX) to Daisy RX, Nucleo PD9 (RX) from Daisy TX, **crossed**, plus a GND wire (CN10-17 to Daisy GND). Both 3.3 V. Keep wires <= 30 cm and twisted with GND. 120 MHz / 1 Mbaud = BRR 120, 0 % error (PINMAP). Daisy-side pins per `03_daisy_audio_engine` [U]. |
| **Waveshare Bus Servo Adapter (A) x2** | Jumper cap on **A = UART control** (B = USB) [Waveshare wiki]. Wiki states the UART link is "RX-RX, TX-TX", i.e. the adapter's silkscreen is from the host's point of view: MCU TX goes to the adapter pin labelled TX, MCU RX to the pin labelled RX [wiki wording; the page does not list pin names, logic level or echo: U]. **First power-up test: read the adapter idle level with a meter (3.3 V vs 5 V); if you get no reply to a PING, swap TX/RX.** PD6 and PC11 are 5 V tolerant (FT) so a 5 V adapter output on RX is safe [V-DS]. 330 ohm in series on MCU TX (PINMAP rationale: stops back-powering the follower rail when its E-stop opens). Adapter powered from the servo supply 9-12.6 V (not from the Nucleo); common GND with the Nucleo. Leader = USART2 (PD5/PD6), Follower = UART4 (PC10/PC11); 1 Mbaud. (v7: the jog platters are no longer on this bus; see the MS18 row.) Firmware must discard echoed TX bytes if the adapter echoes [U]. |
| **LEDs (4)** | MCU pin -> 330 ohm -> LED anode, cathode -> GND (4 x ~4 mA at 3.3 V). Active high. 220-470 ohm all fine. Optional 3 more on LD1-3. |
| **Jog servos: 2 × MG995, continuous-rotation version (2026-12-08; this row first described converted MS18s)** | **What:** each platter is spun by a continuous-rotation MG995 (check: unpowered, the shaft turns all the way round by hand), so the pulse width sets **speed and direction**, not angle. **Wires:** orange = signal, red = +, brown = − [components101 MG995]. **Power:** the MS18 is rated 4.8–6.0 V. Use a **separate 5 V supply of at least 2 A**: a 5 V UBEC/buck from the arm's 12 V supply, or a USB phone charger with a cut cable. **Never use the Nucleo's 5 V pin**: two servos starting or stalling draw hundreds of mA each (the manual gives no current figure). Put a 1000 µF electrolytic across + and − near the servos. **Ground:** one wire from the supply ground to Nucleo GND (CN10-5). Without it the PWM signal has no reference and the servos twitch. **Signal:** 3.3 V push-pull from PE9/PE11 drives most hobby servos [U: test]. If one jitters or ignores the pulse, set the pin to AF **open-drain** and add a 2.2 kΩ pull-up to **5 V** (the Nucleo 5V pin is fine for a pull-up), **never to the 6 V servo rail**. PE9 and PE11 are FT (5 V tolerant), not 6 V tolerant. **Timer:** TIM1, 50 Hz, 1 µs per count (CCR = pulse width in µs). **Stop point:** about 1500 µs. A converted servo's real stop point drifts by tens of µs, so keep a per-servo trim constant (`JOG_A_STOP_US`, `JOG_B_STOP_US`) found on the bench (step 1 µs until the platter stands still). The positional MG995 is rated 0.2 s/60° at 4.8 V (about 50 rpm) and 0.16 s/60° at 6 V (about 60 rpm) [components101]; 360° versions are typically similar [U], so 33⅓ rpm is roughly half to two thirds of full speed. Expect a nonlinear, slightly asymmetric speed curve: calibrate 3–4 points, don't assume linear. |
| **E-stop sense / ARM** | ARM: tactile switch to GND, pull-up on. E-stop: NC auxiliary contact to GND, pull-up on, so high = E-stop active or wire cut. |

## 3. CubeMX checklist (one pass)

| Item | Setting |
|---|---|
| Board / clock | NUCLEO-L4R5ZI-P; SYSCLK 120 MHz (PLL from MSI, boost); leave PG11-13 and debug pins at board defaults |
| ADC1 | 12-bit, scan, continuous, DMA continuous requests, 11 ranks in the order of the master table (IN8, IN1, IN4, IN2, IN13, IN14, IN16, IN3, IN6, IN7, IN5), sample time **247.5 cycles** (v7: was 92.5; 100 k pots, see section 2), hardware oversampling 16x shift 4 (full 11-channel scan ≈ 1.5 ms, about 650 scans/s) (single trigger), clock HCLK/4 sync; calibrate at boot |
| ADC pins | PA3 PC0 PC3 PC1 PC4 PC5 PB1 PC2 PA1 PA2 PA0 = Analog, no pull |
| DMA (ADC1) | DMA1 Ch1 ADC1, circular, halfword/halfword, low priority |
| SPI1 | Transmit Only Master, 8-bit, MSB first, CPOL low / CPHA 1 Edge (mode 0), prescaler 16 (7.5 MHz), NSS software; PA5 SCK + PA7 MOSI AF5, speed Very High, no pull. Optional DMA SPI1_TX normal |
| OLED GPIO | PD14 (CS), PD15 (DC), PF12 (RST): output push-pull, no pull, speed High, initial level High on CS/RST |
| USART3 | Async, 1 000 000 baud, 8N1, PD8 TX / PD9 RX AF7; DMA TX normal, DMA RX circular; IDLE interrupt; global interrupt on |
| USART2 | Async, 1 000 000 baud, 8N1, PD5 TX / PD6 RX AF7; hardware flow control OFF (PD3 is CTS, used as ARM GPIO); DMA TX/RX optional |
| UART4 | Async, 1 000 000 baud, 8N1, PC10 TX / PC11 RX AF8; DMA optional |
| Buttons | GPIO input, **Pull-up** (v7): PLAY A PE2, CUE A PE4, SYNC A PE5, PLAY B PF8, CUE B PF7, SYNC B PF9; ARM PD3, E-STOP PD7, encoder PD0 PD1 PG0. Poll at 1 kHz (TIM6) or EXTI for the encoder |
| TIM1 (v7 jog servos) | Clock source internal; CH1 + CH2 **PWM Generation**; PE9 + PE11 AF1. Prescaler = (TIM1 clock in MHz − 1), e.g. 119 if TIM1 runs at 120 MHz (check the Clock Configuration tab: APB2 timers). Counter period 19999 (50 Hz). Pulse 1500 at start. HAL_TIM_PWM_Start() also sets MOE, which TIM1 (an advanced timer) needs or the pins stay dead |
| LEDs | PF15 PE13 PF14 PE6 (v7: LED4 moved off PE11): output push-pull, speed Low, no pull. LD1 PC7, LD2 PB7, LD3 PB14 as board defaults |
| B1 | PC13 EXTI, rising |
| Do not touch | PG7/PG8 (VCP), PA9-PA12 (USB), PA13/PA14/PB3 (SWD/SWO), PG11-13 (SMPS) |

## 4. Conflicts and checks

| Item | Check |
|---|---|
| LD1 vs PA5 (SPI1_SCK) | LD1 goes to PC7 when SB124 ON / SB123 OFF (UM2179 Table, fetched). If your board has SB123 fitted, LD1 sits on D13 and loads SCK. Check the solder bridges before first run. |
| ST-LINK VCP | PG7/PG8 (LPUART1): unused here. PA2/PA3 are **not** the VCP on this board; PA2 (ADC) is safe. |
| USB OTG | PA9-PA12 not used. |
| SMPS (-P variant) | PG11-13: not used. |
| SWD / SWO | PA13, PA14, PB3 not used. PE3-PE6 are TRACE pins: only an issue if parallel trace is enabled. |
| PD3 / PD5 / PD6 | USART2 pins double as ARM (PD3, CTS unused), keep CTS/RTS off. |
| PG0/PG1 | VDD domain (FT, not VDDIO2 "_s"). Fine. |
| Zio duplicates | Some CN10 pins (D30-D39 etc.) share MCU pins (PE12/14/15, PB0, PB10); none of those are used here. |
| 5 V tolerance | PA3, PA4, PA5 are TT (3.6 V max). All other used pins are FT (5 V tolerant) per DS12023 Table 15. Every wire here is 3.3 V anyway. |

## 5. Verified vs. unverified

| Item | Status | Source |
|---|---|---|
| AF numbers: PA5 SPI1_SCK AF5, PA7 SPI1_MOSI AF5, PD8/PD9 USART3 AF7, PD5/PD6 USART2 AF7, PC10/PC11 UART4 AF8 | Verified | DS12023 Rev 5, Table 16 (AF0-AF7 and AF8-AF15) in the provided PDF |
| ADC1 channels (PA0 IN5, PA1 IN6, PA2 IN7, PA3 IN8, PB1 IN16, PC0-PC5) | Verified | DS12023 pin table (additional functions column) |
| FT/TT per pin | Verified | DS12023 Tables 14-15; PA3/PA4/PA5 are TT_a, others FT |
| Arduino labels D0-D15, A0-A5 to MCU pins; LD1-3/B1 pins | Verified | Zephyr `nucleo_l4r5zi/arduino_r3_connector.dtsi`; Mbed `TARGET_NUCLEO_L4R5ZI/PinNames.h` |
| Zio D2x-D7x CN pin numbers; GND/3V3 pin locations; SB123/SB124 | Partly verified | UM2179 Table 11 via the fetch tool's page summary (the PDF itself returned 403 through the sandbox proxy). CN8, CN9 and the pins used on CN10/CN7 are self-consistent with PINMAP and the Arduino layout. The CN7 D20-D25 and CN10 D30-D39 rows in that summary were garbled (duplicate pins) and **are not used**. Check CN7-17 style positions by eye on the board. |
| OLED: default 4-wire SPI (BS1=BS2=0), pins, SPI mode 0, 3.3/5 V working voltage | Verified | Waveshare wiki 1.5inch_OLED_Module |
| OLED max SPI clock, logic level | Unverified | Not on the wiki; 7.5 MHz chosen as conservative |
| Servo adapter: jumper cap on A for UART; "RX-RX, TX-TX"; input 9-12.6 V | Verified (wording) | Waveshare wiki Bus_Servo_Adapter_(A) |
| Adapter pin names, UART logic level, echo | Unverified | Not on the wiki; measure/test |
| Adafruit 4219 pinout (centre = wiper) | Unverified | Product page silent; meter check |
| Adafruit 377 pin order (A, C, B) | Unverified | Product page silent; Bourns PEC11 convention; meter check |
| Daisy-side UART pins | Unverified | Owned by 03_daisy_audio_engine |
| (superseded 2026-12-08 by the MG995) MS18: 4.8–6.0 V, 0.5–2.5 ms / 180° (stock), 8 µs dead band, 0.09 s/60° at 4.8 V, 22.4 × 12.15 × 30 mm, orange/red/brown | Verified (wording), third-party page | Miuzei MS18 manual on manuals.plus (https://manuals.plus/asin/B07KPS9845); no current figure published |
| Display module board 44.5 × 37.0 mm; display 26.86 × 26.86 mm | Verified (wording) | Waveshare product page (https://www.waveshare.com/1.5inch-oled-module.htm). Hole spacing and diameter are **not published**. The CAD's 39.5 × 32 mm, Ø2.6 pattern equals the board size minus a 2.5 mm inset on every edge (inference): confirm with Batch 0 check 6 |
| MG995 3.3 V signal acceptance | Unverified | bench test; open-drain + 2.2 k to 5 V fallback |
