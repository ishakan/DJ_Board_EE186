# MG995 jog servos in the printed v7 decks (2026-12-08)

The deck itself doesn't change. These parts replace the 9 g cradle and the v7 platter.

| File | Qty | Print |
|---|---|---|
| `mg995_cage.stl` | 2 (the same part in both decks; turn it 180° for the right deck) | Top plate on the bed, walls up. No supports. 0.4 mm nozzle |
| `platter_mg995_hub4.stl` / `hub7` / `hub10` | 2 of **one** length, chosen below | Disc on the bed, hub up |

## How it fits

- **Servo:** stands on the plywood with its body toward the deck's outer side wall, shaft under the platter hole.
- **Cage:** hangs from the deck's two existing cradle posts, with 2 × M3×8 up into each post's pilot. It only holds the servo sideways; the plywood sets the servo's height. The low end fingers leave a gap for the cable.
- **Platter:** the horn (round, at most Ø21 mm, or a cross horn trimmed to 21 mm) is glued into the recess under the platter's Ø23 mm hub. The hub passes through the Ø25 mm panel hole. The horn screw goes in through the Ø6 mm centre hole.

## Choosing the platter

Stand one MG995 on the table with the horn fitted. Measure from the table to the top of the horn (H):

| H | Print |
|---|---|
| 45 to 49.5 mm | `platter_mg995_hub4` |
| 42 to 45 mm | `platter_mg995_hub7` |
| 39 to 42 mm | `platter_mg995_hub10` |

Each choice leaves the disc 1.5 to 6 mm above the panel.

## Checked in the CAD

- Cage, servo, horn and platter overlap the printed `deck_left` and `deck_right` by 0.0 mm³ in all three hub cases (mesh boolean against the real v7 STLs).
- The servo model used for this check is built from the published 40.7 × 19.7 × 42.9 mm. The shaft offset (10.2 mm from the body centre) and the tab height are typical standard-servo values, not MG995 data. The opening has ±0.6 mm of slack along the body. If the platter hub rubs the panel hole, file the hole out; the platter centres itself.

## Power and signal

- **Supply:** 6 V at 4 A or more. Components101 lists 1.2 A per servo at maximum load. Add a 1000 µF capacitor and run one shared GND wire to the Nucleo.
- **Signal:** PE9/PE11, 50 Hz. Find each servo's stop pulse near 1500 µs.
- **If the 3.3 V signal isn't enough:** use open-drain with the pull-up to **5 V**, never the 6 V rail. The pins are only 5 V tolerant.

`mg995_parts.py` (CadQuery) rebuilds everything. `mg995_cage.step` imports into Fusion.
