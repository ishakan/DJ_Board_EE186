# EE 186 DJ deck v7: print and assembly guide

**Status:** ready to print. Batch 0 tests the fits. The modules can follow, with one caveat in "Before the big prints" at the end.

The STLs are in mm. In PrusaSlicer, pick the Lab64 MK3.9S (or XL) profile.

## Print settings

| Setting | Value |
|---|---|
| Material | PLA or PETG |
| Layers | 0.2 mm |
| Walls / infill | 3 perimeters, 15 % infill |
| Brim | 5 mm brim on the three modules |
| Supports | none needed anywhere |
| Nozzle | **0.4 mm for every small part** (sleeves, caps, knobs, screw holes, press fits). A larger nozzle is fine for the three modules only |
| Screw holes in large-nozzle prints | Run a **2.5 mm drill** through every M3 pilot hole (module corners, servo cradle posts). Big nozzles print them too small, and the screws will split the posts |

| Part | How it goes on the bed |
|---|---|
| deck_left, deck_right, mixer | **Panel face down** (Place on Face → panel top). Turn it so the 240 mm side runs along the bed's 250 mm axis |
| platter | Disc down, hub up |
| cal_post | Post top down, peg up |
| All other parts | As they import (the button caps now print upright with no supports) |

## Batch 0: print first (about 5 h on one printer)

| File | Qty |
|---|---|
| batch0_test_first/coupon_v7.stl | 1 |
| batch0_test_first/coupon_v7_bore_rings.stl | 1 |
| print/pot_knob_robot.stl | 1 |
| print/encoder_knob_robot.stl | 1 |
| print/fader_cap_robot.stl | 1 |
| print/button_cap_robot.stl | 1 |
| print/switch_puck.stl | 1 |
| print/slide_pot_holder.stl | 1 |
| print/servo_cradle_9g.stl | 1 |
| print/cal_post.stl (bright colour) | 1 |
| print/tpu_grip_sleeve_TPU.stl (TPU) | 1 |

These count toward the full set, so print one fewer of each later.

Check each of these before the modules:

1. **Pot hole:** which of 7.3 / 7.5 / 7.7 takes the B100K pot snugly?
2. **Crush-rib ring:** does it press onto the knurled shaft and grip?
3. **D-ring:** does it fit the encoder shaft?
4. **Button stack:** cap in the coupon's cup from below, a 6 mm switch in the puck, puck screwed on (2 × M2). Does it click, and does pressing near the edge still work?
5. **Slide pot:** put it in the holder and screw the holder under the coupon's slot (2 × M2×10 from the top). Does the lever run the full slot?
6. **OLED:** do its holes line up with the coupon's?
7. **Jack:** does the nut thread on through the 1.5 mm wall?
8. **TPU sleeve** on the 12 mm stub: snug?
9. **CAL post** in the 8.2 mm hole: snug?
10. **Servo cradle:** does your MS18 (convert it first, so you test the real unit) drop in, and do the tab screws reach the slots?

**The module gate:** if checks 1, 4, 5, 6 and 7 pass, start the decks and mixer. The others only affect small parts, which are cheap to reprint.

## Batch 1: the modules

| File | Time (est.) | Filament |
|---|---|---|
| deck_left | 12 h 10 m | 288 g |
| deck_right | 12 h 10 m | 289 g |
| mixer | 9 h 55 m | 227 g |

## Batch 2: the rest of the small parts (about 14 h)

| File | Total qty | Notes |
|---|---|---|
| pot_knob_robot | 8 | 6 EQ + 2 tempo |
| encoder_knob_robot | 1 | |
| fader_cap_robot | 3 | white; slides over the stock slide-pot knob |
| tpu_grip_sleeve_TPU | 12 | **TPU**, 0.4 mm nozzle; goes on every stick top |
| button_cap_robot | 6 | 2 green (PLAY), 2 red (CUE), 2 blue (SYNC) |
| switch_puck | 6 | |
| platter | 2 | |
| servo_cradle_9g | 2 | |
| slide_pot_holder | 3 | |
| nucleo_tray, daisy_tray | 1 each | |

**Totals:** about 51 h of printer time, about 1.1 kg PLA/PETG + 15 g TPU.

| Printers at once | Time from first print to last |
|---|---|
| 1 | about 51 h |
| 2 | about 27 h (printer 1: deck_left, then mixer; printer 2: deck_right, then Batch 2) |
| 3 | about 17 h |

These are PrusaSlicer 2.7 estimates with the MK4 Input Shaper profile, which uses the same motion system as the MK3.9S. Expect about ±15 %.

## Laser

`laser/baseplate_6mm_plywood.dxf`: 564 × 345 mm in 6 mm plywood, 24 holes, red cut lines (Lab64 Trotec: set 0.1 pt).

- About 2.1 m of cutting, so roughly 5–10 min on the laser. Book 30 min to cover setup and a test cut.
- **Before cutting:** put the SO-101 follower on a printout of the DXF and check that its 4 base holes line up with the 4.5 mm holes behind the mixer. They come from the SO-ARM100 drawing.

## Assembly

The three modules **don't attach to each other**. The plywood is the chassis: each module screws down from underneath and the plywood keeps them aligned, with 2 mm gaps between them.

**1. Plywood**
- Screw the Nucleo tray (left deck area, front) and the Daisy tray (right deck area, front) on from below with 4 × M3×8 each.
- The Nucleo drops into its pocket. The Daisy goes on a 7 × 9 cm perfboard on female headers, at the board's right edge with its USB-C facing right.
- Solder the microSD breakout at the perfboard's front edge under the "SD" window.

**2. Each module, upside down on a towel**
- **Pots (B100K) and encoder:** snip the anti-rotation tab, push through from below, nut on top.
- **Slide pots:** set each one in a `slide_pot_holder` (legs through the window). Press the holder up under the slot and drive 2 × M2×10 self-tappers down through the panel's holes into the holder.
- **OLED:** glass up against the window, 4 × M2.5 screws from the top, spacers between the panel and the board, nuts below. If the holes don't line up, use foam tape.
- **Buttons:**
  1. Drop a `button_cap_robot` into the cup from below; it stops on its flange.
  2. Put a 6 × 6 tactile switch in the `switch_puck` pocket, legs through the cross window. Solder the wires from below.
  3. Screw the puck onto the cup with 2 × M2×6.
- **Jog servos** (MS18 converted to continuous rotation; the conversion steps are in the illustrated assembly guide):
  - Trim the double-arm horn to **24 mm tip to tip**, so it clears the deck's posts as it spins.
  - Glue it into the slot under the platter's hub.
  - Drop the servo into the `servo_cradle_9g`, tabs on top, 2 × M2 self-tappers in the slots. Slide it until the shaft sits under the platter hole, then tighten.
  - Bolt the cradle to the deck's two posts with M3×20 through the columns.
  - The platter goes on from the top later.
- **Master jack:** in the right deck's front wall, nut on the outside.
- **CAL post:** glue the peg into the left deck's 8.2 mm hole.

**3. Wiring**
- Everything runs inside to the Nucleo (left deck) through the 40 × 15 mm openings where the modules touch.
- The UART runs on to the Daisy (right deck).
- The arm, servo power and supply cables leave through the rear notches.

**4. Close up**
- Set the modules on the plywood and screw them down from underneath with 12 × M3×10 into the corner posts (drill the pilots first if you used a big nozzle).

**5. Top side**
- Knobs: crush-rib bore, push on firmly.
- Fader caps over the stock knobs.
- TPU sleeves on every stick.
- Platters: drive the horn screw through the centre hole.

**6. Arm**
- Bolt the SO-101 follower to the plywood behind the mixer with 4 × M4×30.

**Sound path:** Daisy audio out (L, R, GND) → panel jack (tip L, ring R, sleeve GND) → 3.5 mm cable → the speaker's **AUX input** (check that your JBL has one).

## Hardware

| Screw | Qty | For |
|---|---|---|
| M3×10 | 12 | modules to the plywood |
| M3×8 | 8 | trays |
| M3×20 | 4 | servo cradles |
| M2×6 | 12 | switch pucks |
| M2×10 | 6 | slide-pot holders |
| M2 self-tappers, about 6 mm | 4 | servo tabs |
| M2.5 + spacers + nuts | 4 | OLED |
| M4×30 + nuts/washers | 4 | arm |

## Before the big prints

- **The mixer's grip-stick spacing** assumes the stock SO-101 gripper (finger width and swept radius from the SO-101 CAD). If your gripper is stock, you're fine.
- **Servo heights** use published 9 g servo dimensions. The platter sits 3 mm above the panel to absorb brand differences. If it rubs or wobbles, shim under the servo tabs. Batch 0 test 10 tells you before the decks print.
