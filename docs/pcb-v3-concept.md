# Controller PCB v3: design (rev 6, through-hole, one jack)

The next controller board. **Nothing is ordered yet.** This is the design to review before the schematic, the
KiCad layout and the box are drawn ([#23](https://github.com/DrakeAnglin/tilt/issues/23)). Not needed to build the
current version (PCB v2.2).

**Rev 6 (2026-11-28)** replaces rev 5. Two changes, both to make the board easier to build from what a maker has:

- **The resistors and capacitors are ordinary through-hole parts**, as in any kit. Rev 5 had about 50 small
  surface-mount chips (0805).
- **One DC jack takes a 5 V charger or the solar panels.** The USB-C socket is gone, and with it the hardest
  solder joints on the board.

The box is 9 mm longer for one blind and 11 mm longer for three than rev 5's. It is a **bare board, hand-soldered**.
Every part that is not a plain resistor, capacitor or diode has a maker's datasheet, linked in
[the parts table](#parts-and-their-datasheets).
## What it is, in short

One board, 47 mm wide and a little longer than the cell with its contacts, that carries everything: the cell, the
charger, one DC jack for a charger or solar, the ESP32-C6 and the ports. No wires, no harness, no separate charger board.

![the board with all its parts](renders/pcb-v3-fit-3port-board.png)

A mock-up from the [fit study](#fit-study-the-board-in-the-box): the real board is not drawn yet.

| | v2.2 today | v3 |
|---|---|---|
| Charger | Adafruit 6092 board ($8.95) on a hand-made 3-wire harness | A TI charger chip (BQ21040, about $1) soldered to the board |
| Cell | 18650 with a soldered lead and plug | Any protected 18650, dropped in between two contacts on the board. A cell with a lead plugs in instead |
| Charging from the wall | USB-C on the charger board | a 5 V charger in the DC jack: a 5 V adapter with a 3.5 × 1.35 mm plug, or a USB-to-barrel cable on any phone charger |
| Solar | 2-pin plug inside the box | the same DC jack, at the end wall |
| 3.3 V for the ESP and the sensors | sags to about 3.0 V (sensors drop out, [#139](https://github.com/DrakeAnglin/tilt/issues/139)) | its own regulator: 3.3 V down to about a 3.5 V cell |
| Reset | unplug the cell | a button behind a pin hole in the end wall |
| One blind | same long board | cut the end section off: 34 mm shorter, and nothing on the board is left empty |
| Charger or solar | cannot tell | one sense line on the jack: a steady 5 V is a charger |
| Soldering | about 45 through-hole parts + a crimped harness | about 87 parts for three ports (about 59 for one). All have wire legs except six chips that are not made that way ([decision 1](#1-hand-soldered-with-ordinary-through-hole-parts)) |
| Box | 157.4 × 51.8 × 23.0 mm | 137.8 × 51.8 × 23.0 mm, or 104.1 mm long for one blind. Same width and height; the rod groove is where the v2.2 box has it flat on the rail's floor, measured from the rail (on pads v3 keeps 1.8 mm under the rod's corners, v2.2 does not) |
| Cost per board, 3 ports, no ESP or cell | about $21 | about $16–18 |

## Decisions and why

### 1. Hand-soldered, with ordinary through-hole parts
No factory assembly, no stencil. The resistors and the small capacitors are the ordinary kind with wire legs, from
any maker's kit: 1/4 W resistors and ceramic capacitors with legs 5 mm apart. So are the connectors, fuses, diodes,
the 6.8 Ω resistors, the 470 µF and the sockets.

- **The resistors stand on end**, one leg bent over, legs 2.54 mm apart. Lying flat they would take twice the room.
- **Six parts are surface-mount**, because they are not made with long legs: the charger (6 legs), the regulator
  (5 legs), the three sensor switches (3 legs each) and the input switches (8 legs, 1.27 mm apart, the easiest of
  the six). A fine tip, flux and tweezers. Their legs are 0.95 mm apart.
- **What it costs in size:** the box is 104.1 mm for one blind and 137.8 mm for three. With 0805 chips and USB-C
  (rev 5) it was 96.4 and 114.5 mm. v2.2 is 157.4 mm.
- **Order:** the parts between the ESP's two sockets go on first and are tested before the sockets are soldered.
- **Fuses are through-hole too:** Bourns says not to hand-solder its surface-mount resettable fuses.
- The 10 µF and 22 µF capacitors at the regulator must be **ceramic** ones with legs (not electrolytic): the
  regulator needs their low resistance.
### 2. The charger is a TI BQ21040
A linear charger for one cell, in a 6-leg package, with a full TI datasheet. It only charges; the cell feeds the
board, as on v2.2.

- **Why this one:** when the input sags it holds the input at 4.3 V and takes what current there is, instead of
  dragging a small solar panel down. It survives 30 V on its input. It draws 1 µA from the cell when idle. It has a
  temperature input, so charging stops when the box is too hot or too cold (requirement E-4, open until now).
- **Charge current: 540 mA** (a 1 kΩ resistor). A 2600 mAh cell fills in about 5.5 hours. Higher would only make the
  small chip throttle on heat. Its safety timer is 10 hours.
- **One jack for a charger or the panels.** A 3.5 × 1.35 mm barrel jack, center positive. It takes a **5 V
  charger, 1 A or more** (a 5 V adapter with that plug, or a USB-to-barrel cable on any phone charger), or one to
  six 6 V panels. The parts list will name the charger.
- **Why that needs a few extra parts:** the chip switches off above 6.5 V, and a panel in sun with no load sits at
  about 7 V. Three plain diodes in series (1N4001) bring a panel under 6.5 V. A 5 V charger through those diodes
  would arrive too low, so a switch shorts the diodes whenever the jack is under about 6.1 V. The switch is a
  transistor (half of an AO4805); a TL431 and a 2N3906 watch the jack's voltage and work it. v3 has no zener clamp:
  it would burn the panels' whole power as heat in the box whenever the cell is full.
  - **5 V charger:** the switch is on. The chip sees the charger's voltage less about 0.03 V and charges at
    540 mA.
  - **Panels:** with no load they are above 6.1 V, so the switch is off, the chip sees about 1.6 V less and
    starts. Charging pulls one to four panels under 6.1 V; the switch closes, and the chip holds them near 4.3 V
    and takes what current they give. Five or six panels in full sun stay above 6.1 V. They then charge
    through the diodes: simulated at 0.37 A for six panels, with 0.96 W of heat in the three diodes.
  - **Cell full:** the panels rest at their open voltage. The board draws about 2 mA from them.
- **A wrong charger: safe at 12 to 24 V, not yet at 9 V.** Simulated (below): with 12 or 24 V in the jack the chip
  sees more than 6.5 V and stays off (it survives 30 V), with 0.04 to 0.16 W of heat in resistors. A plug wired
  backwards (center negative) is blocked by the AO4805's other transistor: no current at 5, 12 or 24 V.
  **With 9 V the circuit as drawn does charge, through the three diodes, and they make about 1.5 W of heat.** That
  is a defect found by the simulation; the input circuit is being reworked for it before any board is ordered.
- **The amps on a charger's label do not matter.** The board takes about 0.55 A. A weaker charger charges slower:
  the chip backs off when its input sags to 4.3 V.
- **A long, thin charger cable** can lose 0.1 to 0.2 V. The chip then lowers its current earlier near the end of a
  charge. The cell still fills.
- **Simulated, not yet built.** `hardware/pcb/sim_v3_input.py` runs this circuit in the ngspice that ships with
  KiCad: 15 cases (a 5 V charger at 4.75, 5.00 and 5.25 V; one to six panels; a cold panel; weak light; 9, 12 and
  24 V; a backwards plug at 5, 12 and 24 V), each at three corners of the parts' tolerances. 39 of 45 runs meet
  their requirement. What it shows:
  - **5 V charger:** 0.54 A at every corner, with the chip at 4.6 to 5.1 V and 0.02 W of heat.
  - **One to four panels in full sun:** the chip takes all they give (0.13 to 0.53 A) with the switch on and no
    heat to speak of. Weak light (a tenth of full sun): still charging.
  - **Six panels in full sun:** only 0.37 A, less than four panels give, with 0.96 W in the diodes. Cold (7.9 V
    open): 0.54 A with 1.46 W. More panels than four gain nothing in full sun with this circuit.
  - **9 V charger:** charges at 0.54 A with 1.46 W of heat. A defect.
  - One of the 45 runs did not finish (six cold panels, typical parts): the simulator could not step through the
    switch-over. To be looked at with the rework.
  The chips are modeled from their datasheet numbers, not from makers' SPICE models, so this proves the circuit's
  logic and margins, not the real parts' curves. The bench test ([open items](#open-items-before-the-layout))
  stays, as the check of the simulation, not in place of it.
- **Charging ends** when the current falls to about 50 mA. If the board itself draws more than that for hours
  with a charger in, charging never ends and the 10-hour timer stops it. The firmware keeps its plugged-in average
  under about 40 mA.
- **Not used:** the TP4056 (a thin 3-page datasheet, and no input regulation), and ready-made charger modules (no
  datasheet at all).
- No power path: with no cell in, a charger alone does not run the ESP reliably. Same as v2.2.
- Temperature: a 10 kΩ sensor by the cell with 1.0 kΩ in series, and 237 kΩ (1 %) on the board from the chip's
  temperature pin to ground. Charging is allowed from about 5 to 43 °C (47 °C at the chip's worst tolerance), and a
  broken sensor lead cannot switch the safety timer off.

### 3. The ESP32-C6 stays a SuperMini on sockets
v3 feeds the SuperMini's **3V3 pin** from the board's own regulator, and leaves its 5V pin empty.

- Why: on v2.2 the ESP gets the cell through a diode and then its own regulator, which costs about 0.6 V. At a 3.6 V
  cell the 3.3 V line is 3.0 V, under what the AS5600 sensor needs.
- The regulator is a Richtek RT9080-33: 600 mA, 2 µA idle. It loses about 0.08 V at 150 mA and 0.16 V at 300 mA
  (0.27 V at worst). So the 3.3 V line holds down to about a 3.5 V cell, and is about 3.2 V at the 3.35 V motor
  cut-off.
- It gets 10 µF on its input and 22 µF on its output, for the radio's 300 mA bursts (1 µF is only what keeps it
  stable).
- **Rule: put the cell in before plugging USB into the ESP itself.** With no cell, that USB would push the 3.3 V
  line backwards through the regulator. (A diode to guard this was considered and dropped: its leakage could lift
  the 3.3 V line while the board sleeps.) With that USB in, the reset button does nothing: unplug it first.
- The SuperMini has no maker's datasheet, and its own parts (its regulator, back-fed, and its two lights) may draw
  40 to 400 µA asleep, going by other people's measurements. It is the one part chosen on bench results, not
  paper, so it is the first bench test.

### 4. Each sensor gets a real power switch
Today an ESP pin powers each tilter's sensor directly and loses 0.26 V on the way. v3 puts a transistor (AO3401A)
on each port's EN line, fed from the 3.3 V line, with 6.8 Ω in series instead of 10 Ω (low enough to cost only
0.04 V, high enough that a crushed cord cannot pull the 3.3 V line down). The firmware change is small:
the pin is low for "on" instead of high.

This fixes the controller's end only. At the far end of a 3 m cord a running motor lifts the tilter's ground: thin
phone cord is about 0.64 Ω per wire, so 0.3 A costs about 0.2 V. With a 3.3 V line the sensor then sees about
3.1 V; at a low cell and a hard start it can still dip under its 3.0 V. So: a bench check at 3 m with a low cell,
cords of 26 AWG where they are long, and the firmware keeps ignoring a dropout during a start.

### 5. The cell drops into a notch, between two contacts
The board has a notch the size of the cell. The cell lies in the notch on two saddles in the box, exactly where it
lies on v2.2, between a fixed contact (+) and a spring contact (−) soldered to the board at the notch's ends.

- **Why not a holder on top of the board:** it was the first choice (Keystone 1043P). The review put it in the box
  numbers: the holder stands 18 mm above the board and its inner edge is under the tilt rod's groove, so it cuts
  into the groove. The groove may not move, so the holder is out.
- **The contacts:** Keystone 596 (a fixed button, +) and Keystone 590 (a leaf spring, −). Both are real board-mount
  parts from Keystone's catalog, stocked at DigiKey and Mouser at about $0.25 each. They are made for AA cells,
  which puts their contact 6 to 7 mm above the board: the height of this cell's center. The + contact is at end B,
  next to the cell fuse and the 470 µF, so the battery line on the board is short.
- **The holder is the box:** a trough the whole length of the cell in the housing, and a matching one in the floor
  tray, like a normal battery holder. A + and a − are sunk into the tray's trough.
- **Solid plastic behind both contacts.** Behind each contact's plate the housing is one mass with its ceiling, its
  back wall, the corner post and the end wall, 0.2 mm off the plate. A knock on the cell pushes the plate onto
  that, not onto its two solder joints.
- **They take one length of cell: protected button-top cells of 68 to 70 mm**, the common size. The leaf is pressed
  1.3 to 3.3 mm over that range.
- **One change to the parts:** each has three legs, and the middle one sits right under the cell's end, where the
  board has to be cut away. The middle leg is clipped off and the contact stands on its two outer legs and its base.
  On paper that holds; it is the first thing to prove with sample parts ([open items](#open-items-before-the-layout)).
- The cell goes in from the floor side, through the board's cut-out, with the floor tray off. It needs no finger notch.
- If the contacts fail their test, the fallback is the cell with a lead, as today.
- **A cell put in backwards:** the board has a 4 A resettable fuse in the cell's + lead and a diode (1N5822) across the
  board side of it. A backwards cell is shorted through the diode, and the fuse or the cell's own protection opens.
  The chips see about −0.6 to −0.9 V for a moment instead of −4 V. That is still past their −0.3 V rating, and the
  4 A fuse is slow, so this leans on the cell's own protection and has to pass a bench test before it is trusted.
- A thin printed gate in front of the + contact, which a button top passes and a flat end does not, may still be
  possible. It is tried with the sample parts, as an extra.
- **A cell with a lead** (about 66 mm) lies in the same notch and plugs into a 2-pin JST-XH header on the same
  guarded line; it does not reach the contacts. One or the other: never two cells.
- Protected cells only, as today.

### 6. One cell, not two
A second cell does not fix battery life; the idle drain does.

| Average drain | One 2600 mAh cell | Two cells |
|---|---|---|
| 25–30 mA (measured now, [#6](https://github.com/DrakeAnglin/tilt/issues/6)) | about 4 days | about 8 days |
| 1.5 mA | about 2 months | about 4 months |
| 0.5 mA (the target) | about 6 months | about a year |

The drain is the idle current plus the moves (three blinds, six moves a day each, add roughly 0.1 to 0.4 mA).
At today's drain two cells still mean charging every week. Once the firmware sleeps properly, one cell meets the
2-month goal with room to spare. For more life in the same space: a protected 3400–3500 mAh cell, if it is
no longer than 69 mm.

### 7. Ports 2 and 3 are on a cut-off section
Port 1 is at end A with the DC jack. Ports 2 and 3 sit on a section at end B, one jack each side of the rod groove,
joined to the board by a 19 mm neck with a printed **cut line**.

- **Everything ports 2 and 3 need is on that section:** their jacks, fuses, sensor switches, 6.8 Ω resistors and
  small parts. A board with the section sawn off has no empty places.
- **For one blind:** cut the neck with a small saw and file the edge. The board is then 100.3 mm instead of
  134.0 mm, and goes in the short box.
- **No live copper at the sawn edge.** The section's battery line and 3.3 V line each come through a wire link on
  the main board (W1, W2). They are fitted only when the section is kept. What else crosses the neck is ground
  and eight signal lines from ESP pins that a one-blind build does not use.
- The section's end corners have their own two screws, so a cord pushed into its jacks does not lever on the neck.
  The copper stays 0.5 mm back from the cut line.
- **For two blinds:** keep the section, fit one port's parts. Same box as three.
- **A factory-built board** can be ordered in either outline: with the section, or without it.
### 8. No power monitor chip; three sense lines instead
| Signal | Pin | Tells the firmware |
|---|---|---|
| Cell voltage | GPIO3 (as today) | Battery level |
| DC jack voltage, behind the backwards-plug guard | GPIO0 | a panel is lit (Light Schedules), or a charger is in |
| Charging (the chip's status line) | GPIO8 | the first charge after power arrives is running |

- **Charger or panel:** a charger reads as a steady 5 V; a panel's voltage moves with the light. While a charger is
  plugged in, the jack cannot serve as the light sensor.
- The jack's divider is 1 MΩ over 470 kΩ with 100 nF: 7 V reads 2.2 V, and 24 V from a wrong charger puts only a
  few microamps into the pin.
- The charger's status line is low for the first charge and for a temperature stop, and off for top-ups, so the
  firmware treats it as a hint. Its light runs from the 3.3 V line. While it is low, the ESP cannot be put in
  flashing mode with the BOOT button: unplug the charger first.
- GPIO8 also carries one of the SuperMini's lights. Whether it still reads cleanly is part of the first bench test.
- GPIO15 is free again (rev 5 used it to sense USB).
### 9. No low-light harvester
A window with no direct sun gives about 1 mA per panel, which no linear charger can use. A harvester chip costs $5–6
and brings in about 5 mAh a day per panel. Left out.

### 10. No capacitor for the tilter on this board
A capacitor only helps a motor driver if it sits next to the driver, and the driver is at the other end of the cord.
The controller carries the reservoir for motor starts: the 470 µF on battery +.

## The circuit

```
DC jack ── guard ──┬── switch (on under 6.1 V) ──┬─► IN  BQ21040  OUT ── BAT ──┬── 1 M / 1 M ─► GPIO3
 (5 V charger      │                             │        │   │                ├── 4 A fuse ── cell + contact / JST-XH
  or panels)       └── ►|─►|─►| (3 × 1N4001) ────┘        │   └ 10 k sensor    │                      (cell −: GND)
       (sense→GPIO0)                        status→GPIO8 ─┘     by the cell    ├── 1N5822 to GND (backwards-cell diode), 470 µF
                                                + light                        ├── RT9080 3.3 V ─► ESP 3V3 pin, sensor switches ×3
                                                                               │        ▲ reset button holds it off
                                                                               └── 1.1 A fuse ×3 ─► RJ12 pin 1
guard and switch: the two P-channel FETs of one AO4805. A TL431 with 14.3 k / 10.0 k and a 2N3906 turn the switch off
  above 6.1 V at the jack (5.92 to 6.26 V over tolerance and temperature).
RJ12 (unchanged): 1 battery +, 2 IN1, 3 GND, 4 angle, 5 EN, 6 IN2
  IN1, IN2: ESP pin ─ 220 Ω ─ jack      angle: jack ─ 1 k ─ ESP pin, 100 nF
  EN: 3.3 V ─ AO3401A (ESP pin low = on, slowed so the 3.3 V line does not dip) ─ 6.8 Ω ─ jack
  against static, at each jack: 10 nF on IN1 and IN2, 100 nF on EN (the angle line has its 100 nF already)
```
- **Everything runs straight from the cell**, as today: motors through their fuses, the ESP through the regulator.
- **Reset button:** it holds the 3.3 V regulator off. Hold it for 2 seconds. It sits behind the end wall and is
  pressed with a pin or a paper clip through a small hole, so it cannot be pressed by accident.
- **Idle cost of the board itself:** about 15 to 50 µA (charger 1, regulator 2, cell divider 2, the 470 µF's
  leakage, and each plugged-in tilter's sleeping driver at about 2 µA). The SuperMini comes on top.
- **The board has no USB of its own.** Flashing by cable still means the ESP's own USB, with the floor tray off and the board out of the housing.

### Pins
The port pins do not move.

| Port | IN1 | IN2 | EN (low = on) | Angle |
|---|---|---|---|---|
| 1 | GPIO14 | GPIO18 | GPIO7 | GPIO6 |
| 2 | GPIO19 | GPIO20 | GPIO5 | GPIO4 |
| 3 | GPIO16 | GPIO17 | GPIO1 | GPIO2 |

Cell voltage GPIO3, DC jack voltage GPIO0, charging GPIO8. GPIO15 is spare. GPIO9 (the BOOT button) stays free:
it must be high at start-up, so nothing may pull it low.

## Parts and their datasheets

Numbers are from the datasheet named, read 2026-11-27. "Stock" parts are already on hand from v2.2.

| Part | Exact part | Datasheet | What was checked |
|---|---|---|---|
| Charger | TI **BQ21040DBVR** (SOT-23-6) | [bq21040.pdf](https://www.ti.com/lit/ds/symlink/bq21040.pdf) | input 4.45–6.45 V, off above 6.5–6.8 V, survives 30 V; holds a weak input at 4.3 V; 540 / R for the current, 800 mA max; 1 µA from the cell; 10 h timer; temperature input for a 10 k sensor |
| 3.3 V regulator | Richtek **RT9080-33GJ5** (TSOT-23-5) | [DS9080](https://www.richtek.com/assets/product_file/RT9080/DS9080-09.pdf) | 600 mA; dropout 310 mV typical, 530 max at 600 mA; 2 µA idle; 5.5 V max in; 1 µF in and out; enable pin |
| Sensor switch ×3 | Alpha & Omega **AO3401A** (SOT-23) | [AO3401A](https://www.aosmd.com/pdfs/datasheet/AO3401A.pdf) | 85 mΩ at 2.5 V drive |
| Cell contact + | Keystone **596** (button) | [catalog p. 11](https://www.keyelco.com/userAssets/file/M65p11.pdf), [holes p. 35](https://www.keyelco.com/userAssets/file/M65p35.pdf) | plate 9.1 × 11.4 mm, button 7.0 mm above the board; middle leg clipped |
| Cell contact − | Keystone **590** (leaf) | same pages | leaf reaches 4.1 mm; spacing = cell + 2.3 mm; middle leg clipped. Force and resistance are not published: measured on samples |
| Cell fuse | Bourns **MF-RG400** (radial) | [mfrg.pdf](https://www.bourns.com/docs/Product-Datasheets/mfrg.pdf) | holds 4 A (2.8 A at 60 °C), 16 V; 21 to 60 mΩ (60 after a trip; the aim was 50); 9.9 × 3.0 × 12.8 mm. The 3 A one (MF-RG300) is up to 98 mΩ, which would cost the 3.3 V line too much at a low cell |
| Backwards-cell diode | **1N5822** (3 A Schottky) | onsemi 1N5820 series | to read at the schematic: surge rating |
| Input switches | Alpha & Omega **AO4805** (SOIC-8, two P-channel FETs) | [AO4805](https://www.aosmd.com/res/data_sheets/AO4805.pdf) | 30 V; gate ±25 V; 29 mΩ at 4.5 V drive (the sheet does not say whether that is typical or the most) |
| Input comparator | TI **TL431BILP** (TO-92, 0.5 %) | [tl431.pdf](https://www.ti.com/lit/ds/symlink/tl431.pdf) | with 14.3 k / 10.0 k (1 %) it trips at 6.09 V: 5.92 to 6.26 V over tolerance and temperature |
| Its transistor | **2N3906** (TO-92) | [onsemi](https://www.onsemi.com/pdf/datasheet/2n3906-d.pdf) | any small PNP |
| Guard's gate zener | 12 V, **1N5242B** or BZX79-C12 | to read at the schematic | keeps the guard's gate inside ±25 V with 24 V in the jack |
| DC jack | Same Sky (CUI) **PJ-007** | [pj-007.pdf](https://www.sameskydevices.com/product/resource/pj-007.pdf) | for a 3.5 × 1.35 mm plug; through-hole; 7.4 mm high; 24 V, 3.5 A |
| Reset button | C&K **PTS645VL39-2 LFS** | [datasheet](https://www.farnell.com/datasheets/3762905.pdf) | right-angle, through-hole; its tip is 3.85 mm in front of its legs and 4.05 mm above the board |
| Temperature sensor | Vishay **NTCLE100E3103JB0** (10 k) | [ntcle100.pdf](https://www.vishay.com/docs/29049/ntcle100.pdf) | B 3977; with 1.0 kΩ in series, charging is allowed from about 5 to 43 °C (worked out from the charger's thresholds) |
| Input diodes ×3 | **1N4001** | [onsemi](https://www.onsemi.com/pdf/datasheet/1n4001-d.pdf) | 1.1 V at most at 1 A; low leakage; their drop at 1 mA (about 0.5 V each) is an estimate |
| ESP32-C6 chip | Espressif | [datasheet](https://documentation.espressif.com/esp32-c6_datasheet_en.html) | 3.0–3.6 V supply; start-up pins; transmit peaks up to about 315 mA |
| ESP32-C6 SuperMini board | no maker's datasheet | bench-measured | pin order as on v2.2 |
| RJ12 jack | Amphenol **87180-066LF** | stock | as v2.2 |
| Port fuse ×3 | Bourns **MF-R110** (radial) | [mfr.pdf](https://www.bourns.com/docs/Product-Datasheets/mfr.pdf) | holds 1.1 A (0.75 A at 60 °C), 30 V; 0.27 Ω at most after a trip; 8.9 × 3.0 × 14.0 mm |
| 6.8 Ω resistor ×3 | Vishay **PR02** 2 W, copper leads | [pr010203.pdf](https://www.vishay.com/docs/28729/pr010203.pdf) | body 3.9 × 10 mm; 2 W only with copper leads |
| Diodes, 470 µF, JST-XH header, sockets | 1N5819 and the rest | stock | as v2.2 |
| Resistors, capacitors, lights | from the kits | | |

To buy new for v3: the charger, regulator, three transistors, the input switches and comparator, cell contacts, the two
kinds of fuse, the diodes, the 2 W resistors, DC jack, button, sensor, and a 5 V charger or a USB-to-barrel cable. The resistors and capacitors are kit parts, but for the 1 % ones (14.3 k, 10.0 k, 237 k) and the 10 and 22 µF ceramics. DigiKey's live stock was not checked. The 6.2 V zeners on hand are not used.

## Cost

Per board, 3 ports, without the ESP and the cell.

| | v2.2 | v3 |
|---|---|---|
| Bare board | about $2 | about $2 |
| Charger | $8.95 | about $1 |
| Cell contacts, cell fuse and diode | none (the cell has a lead) | about $2 |
| 3 RJ12 jacks, 3 fuses | about $5.60 | about $5.60 |
| Everything else | about $4.50 (harness parts, zener, sockets, capacitor, small parts) | about $6–8 (regulator, switches, the input parts, DC jack, button, sensor, sockets, capacitors, small parts) |
| **Total** | **about $21** | **about $16–18** |

These are estimates from list prices, without shipping and without the charger or its cable (about $3 to $6). Having JLCPCB solder everything was costed at about $29 a
board with US duty, which is why rev 4 was dropped.

## Open items before the layout

1. **Sample parts for the cell contacts, first.** One Keystone 596 and one 590, middle legs clipped, soldered to
   a scrap board: push on the button with about 3 kg, put a cell in and out 50 times; nothing may rock or lift.
   Measure how far the 596's button stands out and how far the 590's leaf reaches, then the resistance through both
   contacts with a 68 mm and a 70 mm cell (20 mΩ is the aim). Only then are the two footprints and the notch's ends
   fixed. Everything else on the board can be drawn before that.
2. **Bench test: the SuperMini fed at its 3V3 pin.** 3.3 V from a bench supply into 3V3, 5V pin empty. Check that it
   runs Thread and Bluetooth, measure its sleep current (the 0.5 mA target depends on it), check that plugging USB
   into the ESP at the same time does no harm, and that GPIO8 reads an on/off line with the light on it.
3. **Bench test: a low cell, a 3 m cord and a motor start.** Cell at 3.35 V, the ESP fed at 3V3 from a regulator on
   the cell, the sensor switched by an AO3401A with 6.8 Ω: stall a motor, start three together. The ESP must not
   restart, and the sensor must read. Measure the sensor's supply at the tilter.
4. **Bench test: the charger and its one-jack input.** One BQ21040 on a breakout with the input parts in front of
   it. The input circuit is on paper only, so this test decides it:
   - a 5 V charger (and one at 4.75 V through a long cable): about 540 mA;
   - one panel, three and six panels in sun: charging starts by itself, and how much current each gives;
   - the panels' voltage with no load, cold (if it stays at or under 7.4 V, two diodes are enough);
   - a full cell in bright sun: nothing warm, and charging starts again after a load;
   - 9, 12 and 24 V, and a backwards plug: nothing warm, nothing damaged, charging works again afterwards;
   - plugging in 24 V with the cable live (ringing), and the moment charging ends (the switch must not chatter).
5. **Shorted EN line.** The 6.8 Ω resistor is rated 2 W (it carries about 1.6 W into a shorted cord), and the
   firmware switches a port off within a second when no sensor answers, and leaves it off after a restart during
   switch-on. Bench: short pin 5 to ground; the ESP stays up and the port is reported.
6. **Bench test: a backwards cell.** The 4 A fuse and the 1N5822 with a charger and a regulator on the line (log the
   diode's temperature): cell in
   backwards with and without a charger. Nothing is damaged, and it works again with the cell turned round.
7. **Bench tests: the rest.** Charging stops near 43 °C and near 5 °C, and with the sensor lead open; charging
   ends with the board's own load on; the 3.3 V line holds through radio bursts at a 3.5 V cell.
8. **At layout:** keep to the fit study's places for everything that meets the box (jacks, the DC jack,
   button, contacts, sockets, screw holes, the tall parts). Copper for the charger chip goes on the board's
   underside. The RJ12 jacks hang 1.8 mm over the board's edge at both ends (2.95 on v2.2): check the jack's pegs
   against the drawing. The fuses' sizes come from Bourns' tables; check them on the parts.
9. **Measure an ESP32-C6 SuperMini:** its length, width and pin rows (the study takes 26 × 18 mm).

## Fit study: the board in the box

Built in Fusion from a mock-up of the board with **every part on it**, at the size of its solder pads, before the
board is drawn (`hardware/mechanical/fusion/ControllerV3/ControllerV3.py`, run by `tools/fusion_controller_v3.py`).
It is not a print file yet.

![the board, from above](renders/pcb-v3-fit-3port-board-top.png)
![end A](renders/pcb-v3-fit-3port-end-a.png)
![end B](renders/pcb-v3-fit-3port-end-b.png)
![the housing from below: corner posts, the cell's cradle, solid plastic behind both contacts](renders/pcb-v3-fit-1port-housing.png)
![the board and the cell in the housing, from below](renders/pcb-v3-fit-1port-housing-board.png)
![housing lifted](renders/pcb-v3-fit-3port-exploded.png)
![the floor tray, with the cell's lower trough](renders/pcb-v3-fit-3port-tray.png)
![in the rail, from end A](renders/pcb-v3-fit-3port-in-rail-end.png)
![the one-blind box](renders/pcb-v3-fit-1port-open.png)

**How it is laid out**

- **Two printed parts.** The **housing** is the main part: the top with the rod groove and all four walls. It
  carries everything that takes load: the four corner posts with the screws' inserts (each joined to both walls),
  the upper half of the cell's cradle, and the solid plastic behind both cell contacts. The **floor tray** is
  shallow: the floor, a rim up to the jacks' sills, a boss under each screw and the lower half of the cradle.
- **The board goes into the housing parts-first.** With the housing upside down on the bench, the board drops in,
  contacts down; the cell drops into the board's cut-out; the floor tray closes it. Nothing slides: every jack's
  opening is a notch in the housing's wall, closed by the tray's rim.
- **The seam** runs round the box at the jacks' sills. The tray has a tongue on its rim and the housing sits over
  it, so the seam stays closed and in line between the screws.
- **Four screws, one in each corner**: M3 from below through the tray and the board into the housing's posts. The
  board has a hole in each corner (six on the long board; the main board's end B holes are then left empty).
- **Foam pads** sit 5.5 mm from the ends and 9.5 mm from the long edges. Nearer the long edges the box does not
  tilt into the rail. Each pad covers the middle of its screw's head and most of the rest.
- **The length** (one blind, 104.1 mm): the cell with its two contacts is 71.3 mm; in front of it are the reset
  button and the − contact's base, 15.5 mm; behind it the + contact's base and the corner posts' room, 13.5 mm;
  the end walls and gaps, 3.8 mm.
- **End A, from the room side:** corner post, port 1's jack, the DC jack, the reset button's pin hole, corner post.
  The one-jack input parts stand between and behind the two jacks. **End B (three ports):** jacks 2 and 3 between
  the two corner posts, one each side of the rod groove.
- **Flush fronts.** The RJ12 jacks and the DC jack hang over the board's edge and stop 0.1 mm inside the wall's
  outer face, the same at both ends: flush to the eye and to a finger. Exactly even would leave some builds with a
  jack standing proud, since the parts and the print each vary by a tenth or two.
- **Tight openings.** 0.2 mm round the RJ12 jacks, 0.25 mm round the DC jack (the part itself varies by 0.2 mm).
  Each opening is that tight for its outer 0.8 mm and wider behind.
- **How full the board is.** About three quarters of the three-port board is under a part or a post. The rest is
  not spare: through-hole legs close both sides of the board to tracks, so the copper has to pass between the parts.
- **Real footprints.** Every part takes the room of KiCad's own footprint for it: a standing resistor 3.1 × 5.2 mm,
  a kit capacitor 3.1 × 7.2 mm.
- **No cut-outs for the board.** The board's corners are rounded 2 mm to follow the box. The tray has no pockets.
- **The box stands on its four foam pads** (2 mm, already in the parts list), so the lift cords pass under it. The
  rod groove is 2 mm deeper into the box than on v2.2, so it is where the v2.2 box has it flat on the rail's floor,
  measured from the rail: 1.8 mm under the corners of the square rod as it turns. On its pads the v3 box keeps that
  1.8 mm; the v2.2 box on its pads does not.

| Check, both lengths | Result |
|---|---|
| Box | 137.8 mm (3 ports) or 104.1 mm (1 port) × 51.8 × 23.0 mm, on 2 mm pads. v2.2 is 157.4 mm long |
| Every part has a place | 80 small parts (52 for one port) plus the connectors: none off the board, none overlapping, none too tall for the room above it |
| Parts against each other, the floor tray and the housing | no collisions (120 bodies; 88 for one port) |
| Nothing outside the box's outside shape | none |
| Rod groove | the square rod's corners clear it by 1.8 mm with the box on its pads |
| Tilting into the rail | goes in without spreading the rail's walls (the top bevel is 3.5 mm; v2.2 has 3.0) |
| Cell | 0.3 mm under the housing's ceiling, 2.4 mm from the groove, 1.1 mm from the board's edge |
| Putting the board in | straight in, no slide, with 0.15 mm to spare all the way |
| Wall between end A's openings | 2.9 mm (DC jack to the reset pin hole) and 6.1 mm |
| DC plug | up to 10.9 mm across between port 1 and the reset pin hole |
| Printed parts | housing and floor tray are each one piece |
| A cable in the ESP's own USB, board out of the housing | clear path |

An outside reviewer went through rev 5's model twice. The first round found a lid 0.3 mm thick under the groove, a
contact's base hanging off the board, footprints drawn as part bodies and not as solder pads, and thin wall at
end A. All are fixed above. The second round agreed, once two parts that had dropped off the list were back.

Not proven by this study: the contacts on two legs (sample test), the ESP board's exact size, the RJ12 jack's pegs
with 1.8 mm of overhang, and the real copper. The first KiCad routing tries joined all but 16 to 20 of about 250
connections, so the copper is not done and these places may still have to move. To check on the first print:
the housing printed top-down (the rod groove is then an arch over the bed), the tongue's fit, the corner posts'
inserts, and how the cell goes in between the contacts from the floor side. The outside review above was of
rev 5's study; this box has not had one yet.

## What gets made before any order

1. Schematic and KiCad board, generated like v2 (`hardware/pcb`), DRC and ERC clean, with a 3D model of the board
   and its parts, to the outline of the fit study.
2. The fit study run again with that 3D model in place of the mock-up, in both lengths, and the print files.
3. Pictures of the board and of the board in the box.
4. A printed box and a printed dummy board, tried in a real headrail.
5. An outside review of the schematic, the board and the fit, as was done for this design (three rounds, by a
   reviewer with no part in writing it, until both sides agreed). Changes agreed there go in.
6. Firmware: EN low = on, the new sense pins, a v3 line in the pin table.
7. Then the order.

## First-board checks

1. No cell, charger in: note what the charge light does (the 470 µF can look like a cell to the chip).
2. Cell in: charge light on, about 0.55 A on a meter in the charger's lead; 3.3 V on the ESP socket's 3V3 pin; the
   ESP starts.
3. Charger out: the ESP keeps running. Reset button: it restarts.
4. A panel in sun in place of the charger: charging starts by itself.
5. All three ports moving at once on a 3.5 V cell: no restart, sensors read.
6. Idle current with a meter in the cell lead.
