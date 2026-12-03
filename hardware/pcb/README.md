# Controller PCB (v2.2, carrier board)

**v2.2 (2026-11-07): the jack edge is 3.5 mm shorter.** For the controller box's end wall, the RJ12 jacks come through
the wall, so the board's jack edge moves 3.5 mm in and the jacks overhang it by 2.95 mm. Everything else is v2.1:
same parts, same copper, same holes. Only the outline moved, the ground fill pulled back with it, and the 11 ground
stitching vias that sat 2 mm from the old edge are gone. Back silkscreen reads "v2.2". The v2.1 boards already
made get the same edge cut by hand, 3–4 mm (see [the build guide, step 0](../../docs/pcb-build.md)). v2.1 as ordered
is tagged `pcb-v2.1-ordered` in git.

The controller's board: a 2-layer PCB where the **ESP32-C6 SuperMini** plugs into female header sockets; the
**18650**, the **charger** (an **Adafruit 6092**, through a 6-pin harness) and the optional **solar panel** plug into
three *different* JST headers; the **three RJ12 jacks** sit on the board edge with a fuse and
protection resistors behind each. Everything is through-hole and hand-soldered; there is no hand wiring.

The board was drawn for an MCP73871 charger module and a separate USB-C board (J3). The build now uses the Adafruit
6092 with its own USB-C instead, with no copper change: the harness and the battery splice in the J5 plug are in
[the build guide, step 11](../../docs/pcb-build.md#step-11-the-charger-the-battery-and-solar). J3 stays empty.

**Build it:** [docs/pcb-build.md](../../docs/pcb-build.md) (a picture per step). **Parts:** [BOM](../BOM.md#one-controller). **Box:** [docs/controller-box.md](../../docs/controller-box.md).

![top, 3D](controller/render-top.png)

| | |
|---|---|
| Size | 47 × 121.5 mm (v2.2; v2.1 was 125), T-shaped: a 47 mm strip at the port end carries the jacks and their fuses / resistors, the 27 mm body runs alongside the 18650 |
| Layers | 2, GND poured on both and stitched with ~80 vias; 1 mm motor-return GND track from the jacks to the battery / charger GND |
| Tracks | 0.3 mm signals, 0.6–0.8 mm power; 0.2 mm clearance; vias 0.7 / 0.35 mm |
| Checks | KiCad 10: **DRC 0 violations, 0 unconnected; ERC 0 violations; schematic ↔ board parity 0 differences** (re-run 2026-11-07, v2.2) |
| Files | [schematic (PDF)](controller/controller-schematic.pdf), [controller.kicad_pro](controller/controller.kicad_pro) (open in KiCad), [parts list (CSV)](controller/controller-bom.csv) (the RJ12 jacks and fuses are only for the ports you use: buy from the [BOM](../BOM.md#parts-on-the-pcb)), [controller-pcbway.zip](controller/controller-pcbway.zip) (Gerbers + drill: upload this) |

Generated, not drawn: [netlist.py](netlist.py) holds the parts and connections; [schematic.py](schematic.py) writes the
schematic from it; [board.py](board.py) places the parts, routes the copper with [router.py](router.py), pours and
stitches GND and adds the silkscreen. Rebuild:

```bash
python3 hardware/pcb/schematic.py
/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 hardware/pcb/board.py
```

## What changed from v1 (after the peer review)
| Review item | v2 |
|---|---|
| Battery plug fits the wrong 2-pin header (could short the cell) | Three different connectors: battery JST-XH 2, charger JST-XH **6**, solar JST-**ZH** 2. The charger header is pinned **GND, BATT+, –, LOAD+, –, PWR+** so the battery's 2-pin plug, pushed into it at any offset, either lands correctly or touches one live pin: never a short |
| EN floating at boot | 100 kΩ pull-down on each EN |
| Cable lines straight into ESP pins | 220 Ω series on IN1 / IN2; **10 Ω** on EN (EN also powers the tilter's AS5600, ~6.5 mA: 220 Ω would starve it) |
| No per-port overcurrent protection | 0.75 A resettable fuse (Bel Fuse 0ZRE0075FF) on each port's battery + |
| No bulk capacitance near the jacks | 470 µF on battery + |
| Angle shifts while a motor runs | Firmware note ([firmware/README.md](../../firmware/README.md)): final reading with the motor stopped |
| Zener heat in sun | 3 W zener (1N5920B, 6.2 V) on a 5 W-size footprint (the 1N5341B's 8.9 mm body is too long for the 10.16 mm pitch, and the small panel never needs 5 W) |
| Input-power divider unfiltered | 100 nF added |
| GND pour in islands | ~80 stitching vias; filter-cap GND pads solid to the pour |
| Motor return through the analog ground | Dedicated 1 mm GND track: jacks → bulk cap → battery / charger GND |
| No test points | Pads for BAT+, 5V, 3V3, PWR, GND |
| ESP USB unreachable | ESP turned: its USB faces end B over low parts, so a cable fits with the ESP plugged in |
| No schematic | Real KiCad schematic, ERC clean, parity-checked against the board |
| Brown-out ~15 % early (Schottky to the ESP's 5V) | **Kept.** The real fix is an ideal-diode IC or a P-MOSFET with a gate driver, which are surface-mount; planned for the integrated v3 |

## Pre-order review (2026-11-02)
Checked on the files being ordered: ERC 0, DRC 0 (0 unconnected), schematic ↔ board parity 0; every ESP socket pin
traced to its GPIO; diode bands (pad 1 = cathode) and the 470 µF's + checked against their nets; drill file: 2 layers,
1.6 mm, smallest hole 0.35 mm (vias), hole counts match the parts (18 RJ12 pins, 6 jack posts, 3 mounting holes).
Added for v2.1: **+/− and pin labels on the battery, charger and solar connectors** (silkscreen only).

Things that can still be adjusted at assembly, so they don't need a new order:
- **Battery header orientation:** the 2-pin JST-XH footprint is symmetric, so the header can be soldered either way
  round. **Before soldering J4, push the cell's plug into the loose header and hold it over the footprint: the red
  wire must sit over the hole marked "+".** If not, turn the header around before soldering. (J4: pin 1 −, pin 2 +.)
- **D3 (ESP supply diode):** if the ESP browns out at low battery and you never plug USB into the ESP itself with the
  battery fitted, solder a wire link in D3's place (no 0.3 V drop).
- **Pin plan:** all in firmware (per-board pin table), no copper change.

Known limits (by design, not blockers): no reverse-battery protection beyond the keyed, labeled connectors (a
MOSFET-based one is surface-mount or a TO-220; planned for v3); each port's battery + passes a 0.75 A PTC (~0.3 Ω)
and the cord (~0.6 Ω per wire for 3 m of flat cord), which costs some motor voltage on long runs.

## Ordering
1. pcbway.com → PCB Instant Quote → **Quick-order PCB** → upload [controller-pcbway.zip](controller/controller-pcbway.zip).
2. **2 layers, FR-4, 1.6 mm, 1 oz copper, HASL lead-free**, min track / spacing **6/6 mil**, min hole **0.3 mm**,
   solder mask green (or white to match the build), silkscreen white, **quantity 5**.
3. Check the quote before paying (roughly $5–20 for 5 plus shipping). Bring one board up fully before building three.

## Pin plan (v2)
| Port | IN1 | IN2 | EN | Angle (ADC) |
|---|---|---|---|---|
| 1 | GPIO14 | GPIO18 | GPIO7 | GPIO6 |
| 2 | GPIO19 | GPIO20 | GPIO5 | GPIO4 |
| 3 | GPIO16 (TX) | GPIO17 (RX) | GPIO1 | GPIO2 |

Battery voltage GPIO3, input-power voltage GPIO0. RJ12 pinout (both ends): 1 battery +, 2 IN1, 3 GND, 4 angle, 5 EN, 6 IN2.

## Rebuild the files
```bash
K=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
$K sch erc hardware/pcb/controller/controller.kicad_sch
$K pcb drc --schematic-parity hardware/pcb/controller/controller.kicad_pcb
$K pcb export gerbers --layers F.Cu,B.Cu,F.Mask,B.Mask,F.Silkscreen,B.Silkscreen,Edge.Cuts --subtract-soldermask -o hardware/pcb/controller/gerbers/ hardware/pcb/controller/controller.kicad_pcb
$K pcb export drill --format excellon --excellon-separate-th -o hardware/pcb/controller/gerbers/ hardware/pcb/controller/controller.kicad_pcb
```

## Later (v3)
Design proposal: [docs/pcb-v3-concept.md](../../docs/pcb-v3-concept.md). Nothing is ordered yet.

**The copper is laid; the board is not ready to order.** The hand-solder v3 is generated the same way as v2:

- [netlist_v3.py](netlist_v3.py): parts and connections, with every part placed where the fit study has it.
- [schematic_v3.py](schematic_v3.py) writes [controller-v3/controller-v3.kicad_sch](controller-v3/controller-v3.kicad_sch). KiCad's ERC: 0 violations.
- [footprints_v3.py](footprints_v3.py) writes the four footprints KiCad's libraries lack, into `controller-v3/Tilt.pretty`.
- [sim_v3_input.py](sim_v3_input.py) simulates the one-jack input in KiCad's own ngspice: a 5 V charger, one to six
  panels, weak light, wrong chargers and a backwards plug, at the parts' tolerance corners. 60 of 60 runs pass. (Its
  first version found two faults in the circuit, which was reworked for them.)
- [proof_v3.py](proof_v3.py) names, for every part, how it was checked, compares the simulations' values with the
  parts list and adds up the idle currents. A part without a check fails the tests.
- [sim_v3_rest.py](sim_v3_rest.py) simulates the rest: the sensor's power switch, the reset button, the sense
  dividers and the cell guard (a cell the right way, backwards, backwards with a charger in, and one whose own
  protection has opened). All pass.
- [board_v3.py](board_v3.py) places the parts, lays the copper and writes
  [controller-v3/controller-v3.kicad_pcb](controller-v3/controller-v3.kicad_pcb). The tracks are laid by
  [Freerouting](https://freerouting.org) 2.6.0, a free routing program (it needs Java: `brew install openjdk`, and
  the jar in `~/.local/share/freerouting/`). Four runs are made side by side, each with its own seed, and the first
  with no fault is kept (about ten minutes a batch). Then: the hand-laid lanes at the saw line, fill along every
  power line, the two ground fills and the vias that join them, and the print. KiCad's DRC: 0 errors, 0
  unconnected, schematic ↔ board parity 0, with the rules in `controller-v3.kicad_pro` (written by this script;
  KiCad overwrites that file with defaults when a board is saved from Python, so it is written again before every
  check). The two courtyard rules are off for this board; the parts' real shapes are the fit study's check.
- [copper_v3.py](copper_v3.py) reads the board file without KiCad and checks the copper a second way: every pad
  joined to its net by tracks alone, no track thinner than asked for, no small via on a power line, what crosses
  the saw line, and **the main board still whole with the end section sawn off**. It runs in the tests.

```bash
PY=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
python3 hardware/pcb/footprints_v3.py && python3 hardware/pcb/schematic_v3.py
$PY hardware/pcb/board_v3.py            # lays the copper: ten minutes or more
$PY hardware/pcb/board_v3.py --finish   # the last copper again: only fills, vias and print
$PY hardware/pcb/board_v3.py --finish --saved   # the same from the saved board's own tracks (the routing result is kept in the temp folder only)
$PY hardware/pcb/board_v3.py --check    # the saved board: DRC, the copper checks, ground on its fills alone
$PY hardware/pcb/board_v3.py --pictures # both sides in 3D and the placement map
$PY hardware/pcb/board_v3.py --step     # the board's 3D model, for the fit study (tools/fusion_controller_v3.py)
$PY hardware/pcb/board_v3.py --order    # the check, then Gerbers, drill files, their zip and order.json
python3 hardware/pcb/factory_v3.py      # the assembler's parts list and placement file (controller-v3/factory/); no KiCad needed
python3 hardware/pcb/factory_v3.py --stock 5   # ask the assembler's catalog what it has today, for 5 boards
python3 hardware/pcb/copper_v3.py
```

Pictures: [top](controller-v3/render-top.png), [underside](controller-v3/render-bottom.png),
[placement map](controller-v3/placement.svg) (every part's outline with its name). An outside reviewer has been
through the board three times and measured the last changes twice more; what was found and changed is in
[docs/pcb-v3-concept.md](../../docs/pcb-v3-concept.md#the-copper). The order files are
[controller-v3/controller-v3-gerbers.zip](controller-v3/controller-v3-gerbers.zip), with
[order.json](controller-v3/order.json) for the order form; a test fails if the board has changed since they were
made. Finishing the board again changes it a little (KiCad's fills are not the same twice): make the order files
again after any finish, and have the copper looked at again. For a factory-built board, the assembler's parts
list and placement file are in [controller-v3/factory/](controller-v3/factory/); what they leave to do by hand and
what is not proven is in [the concept](../../docs/pcb-v3-concept.md#the-factory-files).
