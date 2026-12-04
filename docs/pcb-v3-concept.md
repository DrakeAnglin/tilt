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

A mock-up from the [fit study](#fit-study-the-board-in-the-box). The real board is drawn now: see
[The copper](#the-copper) and its [placement map](../hardware/pcb/controller-v3/placement.svg).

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
| Soldering | about 45 through-hole parts + a crimped harness | about 98 parts for three ports (about 68 for one). All have wire legs except nine small chips that are not made that way ([decision 1](#1-hand-soldered-with-ordinary-through-hole-parts)) |
| Box | 157.4 × 51.8 × 23.0 mm | 138.7 × 51.8 × 23.0 mm, or 104.1 mm long for one blind. Same width and height; the rod groove is where the v2.2 box has it flat on the rail's floor, measured from the rail (on pads v3 keeps 1.8 mm under the rod's corners, v2.2 does not) |
| Cost per board, 3 ports, no ESP or cell | about $21 | about $16–18 |

## Decisions and why

### 1. Hand-soldered, with ordinary through-hole parts
No factory assembly, no stencil. The resistors and the small capacitors are the ordinary kind with wire legs, from
any maker's kit: 1/4 W resistors and ceramic capacitors with legs 5 mm apart. So are the connectors, fuses, diodes,
the 6.8 Ω resistors, the 470 µF and the sockets.

- **The resistors stand on end**, one leg bent over, legs 2.54 mm apart. Lying flat they would take twice the room.
- **Nine parts are surface-mount**, because they are not made with long legs: the charger (6 legs), the regulator
  (5 legs), six small transistors of one kind (3 legs each: three sensor switches and the cell guard's three) and
  the input switches (8 legs, 1.27 mm apart, the easiest). A fine tip, flux and tweezers. Their legs are 0.95 mm
  apart.
- **What it costs in size:** the box is 104.1 mm for one blind and 138.7 mm for three. With 0805 chips and USB-C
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
  7 V or more. So between the jack and the chip is a transistor (half of an AO4805) that does three things:
  - **5 V charger:** fully on. The chip sees the charger's voltage less 0.02 V and charges at 540 mA.
  - **Panels:** it holds the chip's side at 5.9 V whatever the panels' voltage. One to four panels are pulled down
    to 4.4 V by the chip, which takes all they give. Five or six in full sun give more than the chip takes; they
    sit near 6.8 V and the transistor drops the difference (0.5 W, or 0.9 W when cold).
  - **Above 8.3 V at the jack:** off. Nothing reaches the chip.
  A TL431 watches the chip's side (5.9 V), a second TL431 the jack's side (8.3 V); either one turns the transistor
  off through a 2N3906. The transistor's gate moves slowly (a 1 µF capacitor), so it starts off and comes on over
  about a tenth of a second. A 220 µF capacitor at the chip's input keeps the 5.9 V steady when the chip takes
  almost nothing (cell full, panel in the sun); without it the simulation shows the input swinging between 3 and
  6 V in that state. v3 has no zener clamp and no series diodes.
- **A wrong charger does no harm.** 9, 12 or 24 V: the transistor stays off. At 24 V one resistor (R7, 2.2 kΩ) takes 0.21 W, so it is a 0.6 W part,
  not a ¼ W one. A plug wired
  backwards (center negative) is blocked by the AO4805's other transistor: no current at 5, 12 or 24 V.
  **One gap:** a charger of 6.5 to 8.3 V does charge, and the transistor then takes the difference as heat: 0.3 W
  at 6.5 V, 0.8 W at 7.5 V, 1.1 W at 8 V. In a closed box that is at the edge of what the part stands for hours
  (its 2 W figure is for ten seconds), so the rule is: **do not use a 6 to 9 V adapter.** The cut-off cannot be lower: a cold
  panel with no load reaches 7.9 V and must not be shut out.
- **The amps on a charger's label do not matter.** The board takes about 0.55 A. A weaker charger charges slower:
  the chip backs off when its input sags to 4.3 V.
- **A long, thin charger cable** can lose 0.1 to 0.2 V. The chip then lowers its current earlier near the end of a
  charge. The cell still fills.
- **Simulated, not yet built.** `hardware/pcb/sim_v3_input.py` runs this circuit in the ngspice that ships with
  KiCad: 20 cases (a 5 V charger at 4.75, 5.00 and 5.25 V; one to six panels, warm and cold; weak and dim light;
  6.5, 7.5, 8, 9, 12 and 24 V; a backwards plug at 5, 12 and 24 V), each at three corners of the parts'
  tolerances. **All 60 runs meet their requirement**, and so do 14 more cases with the chip idle or tapering (168 runs): in
  every one the chip's input is steady (no swing).
  The first version of this circuit (a switch across three diodes) failed two of them, which is why it changed:
  a 9 V charger charged with 1.5 W of heat, and six panels gave less than four.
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
- **A cell put in backwards is cut off.** In the cell's + line, behind the fuse, are three small transistors
  (AO3401A) side by side. They are on only while the cell's own terminal is positive: a 2N3904 watches that
  terminal and holds them on; with a backwards cell it lets go and they are off. Because the cell's side decides,
  a charger plugged in at the same time cannot turn them on.
  Simulated (`hardware/pcb/sim_v3_rest.py`), at the transistors' tolerance corners:
  - backwards cell: the battery line moves to −0.04 V with 0.1 mA flowing (the chips are rated −0.3 V);
  - backwards cell with a charger in, or pushed in while a charger is in: the line stays at 0 V, 0.2 mA;
  - right way round: the guard costs 0.03 to 0.08 V at 2 to 3 A, down to a 3.0 V cell;
  - a cell whose own protection has opened: a 47 kΩ resistor past the transistors lets the charger wake it, and
    the guard then comes on and it charges at 540 mA.
  The guard adds 7 µA to the idle drain. A small BAT43 diode across the battery line catches the 0.1 mA that the wake
  resistor passes from a backwards cell. (It was a 1N5819 with 4.7 kΩ: that diode leaks about 10 µA from the cell
  all the time, and several times more in a hot window.) The first design (a diode across the line, leaning on the cell's own protection)
  let the line go to −1.3 V at 29 A in the same simulation, which is why it changed
  ([#327](https://github.com/DrakeAnglin/tilt/issues/327)).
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
  134.9 mm, and goes in the short box.
- **No live copper at the sawn edge.** The section's battery line and 3.3 V line each come through a wire link on
  the main board (W1, W2). They are fitted only when the section is kept. What else crosses the neck is ground
  and eight signal lines from ESP pins that a one-blind build does not use.
- The section's end corners have their own two screws, so a cord pushed into its jacks does not lever on the neck.
- **What the saw meets** is laid by hand, not by the routing program: each line straight across in its own lane,
  1 mm of bare board between lanes on a side, and ground as broad strips. No via and no other copper within 1 mm
  of the line, so a burr from the saw has nothing near to bridge to. The line is printed on both sides.
- **For two blinds:** keep the section, fit one port's parts. Same box as three.
- **A factory-built board** for one blind is built with the section left empty, and sawn off the same way
  (see [The factory files](#the-factory-files)). There is one outline and one set of Gerbers.
- **The board can tell whether the section is there.** The enable pins of ports 2 and 3 (GPIO5 and GPIO1) each run
  across the neck to a 100 kΩ pull-up on the section. With the pin's own pull-down switched on, the pin reads about
  1 V if its port is there and 0 V if the section is sawn off (or that port's parts are left out). So the firmware
  knows how many ports the board has, port by port, and says so (`there` in `/api/cfg`, `/api/s` and the push to
  the hub), so the hub and the app never offer more blinds than that. It is a hard-wired marker with no added part and no extra pin. The one spare pin (GPIO15) is not used for
  it: it also drives a light on the ESP board, which would blur the reading. Not built or tested yet.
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
### 9. Solar in weak light: how many panels
The panels are what keeps a blind running, and most windows do not put them in direct sun all day.

- **Charging starts at about 1.2 mA from the panels** (simulated). The charger chip itself takes up to 1 mA and the
  board's own parts 0.2 mA; every milliamp above that reaches the cell. Panels in parallel add their currents, and
  the 1.2 mA is paid once, however many there are.
- **What the board needs:** about 15 to 22 mAh a day once the firmware sleeps properly (0.5 mA idle plus the day's
  moves). At today's measured drain (25 to 30 mA, [#6](https://github.com/DrakeAnglin/tilt/issues/6)) it is 600 to
  700 mAh a day, which only hours of direct sun on several panels can give.

| Light at the panels | One panel gives | Into the cell per day: 1 panel | 2 | 4 | 6 |
|---|---|---|---|---|---|
| Direct sun through the glass, 2 hours | 13 to 100 mA | 24 to 198 mAh | 50 to 398 | 100 to 798 | 155 to about 600 (the chip slows itself when it is hot) |
| Bright window, no direct sun, 8 hours | 6 to 13 mA | 38 to 94 | 86 to 198 | 182 to 406 | 278 to 614 |
| North window, clear day, 8 hours | 0.3 to 5 mA | 0 to 30 | 0 to 70 | 0 to 150 | 5 to 230 |
| Overcast, at the window, 8 hours | 1 to 2 mA at most | 0 to 6 | 6 to 22 | 22 to 54 | 38 to 86 |

These are estimates: the light levels are published figures for windows (they differ a lot between sources), and
a panel's current is taken as following the light. Six panels in direct sun are held to the chip's 540 mA.

- **What to fit, once the firmware sleeps:** one panel where it gets an hour or more of direct sun or sits in a
  bright window; two for margin. Four at a north window. Six at a north window in a dull climate, and expect to
  top up by cable in the darkest months.
- **Measure, do not guess:** hold a multimeter set to milliamps across one panel at the window at midday. Take
  1.2 mA off the total for all panels, multiply by the hours of that light, and compare with the 15 to 22 mAh.
- **The panel must also hold 4.4 V.** A 6 V panel (12 cells) does down to roughly 1 to 2 % of full sun. Below
  that it gives nothing, whatever its current. This is an estimate from published cell data, not measured.
- **What the board does to keep the power coming:** it takes only 0.2 mA for itself, and its charge light 0.06 mA; a 100 kΩ resistor lets the
  chip's input fall to zero in the dark, which resets the chip's safety timer every night (in weak light the timer
  runs for 20 hours); in weak light the cell is held near 4.1 V, not 4.2 V, because the chip calls the charge done
  under 54 mA.
- **Not known:** at power-up the chip runs a short test at 100 mA. Whether it gets through that on a few
  milliamps is not in its datasheet. It is part of the charger bench test.
- **A harvester chip** would start from a tenth of a milliamp and is the real answer for a dim window. It costs
  $5 to $6 and comes only in a leadless package, so it is not on this board.
### 10. No capacitor for the tilter on this board
A capacitor only helps a motor driver if it sits next to the driver, and the driver is at the other end of the cord.
The controller carries the reservoir for motor starts: the 470 µF on battery +.

### 11. Test holes, spare holes, one light
- **Five test holes in a row:** ground, the battery line, 3.3 V, the charger chip's input, the jack. They are
  reached from the floor side with the tray off. A meter's probes fit them, and so do the spring pins of a test
  jig, if boards are ever made in numbers.
- **Both rows of holes are the same kind as the ESP's:** 2.54 mm apart, 1.0 mm holes, left empty. Each has the
  room on the board and under the roof for whatever is wanted later: a socket strip like the ESP's, a pin header,
  a JST XH header (4-pin or 5-pin, its plug included), or just a wire soldered through. The ports are tested through their own jacks.
  To measure what the board draws from the cell, put the meter in the lead of a cell with a plug.
- **Four spare holes:** 3.3 V, ground and the ESP's two unused pins (GPIO15 and GPIO9). Two pins are enough for
  an I2C part (a light or temperature sensor, say). GPIO9 is the ESP's BOOT pin: whatever is added must leave it
  high at start-up, which I2C's pull-ups do. GPIO15 also drives a light on the ESP board.
- **No surge diode at the jack.** One was drawn (P6KE27CA) and taken out again. The outside review showed it
  would not hold a real surge under the input transistor's 30 V, and the only free place for it was far from the
  jack, where it does little. Surges from the mains are the charger's job: it is an isolated supply. The input
  stands 24 V either way round as simulated. The port lines have a capacitor and a resistor each against static.
- **The ESP reads the charge line through its own 1 MΩ pull-up** (R54). With the light alone, the pin would sit
  at about 1.9 V when the chip is not charging, which the ESP does not read as high.
- **One light, the charge light,** on while the chip is charging. Its resistor is 22 kΩ (60 µA), not 1 kΩ: at
  1.3 mA it would have used up a weak panel's whole charge. A second light for "power is there" is left out for
  the same reason: with one panel in a dim window it would take most of what the panel gives. The app shows the
  battery level and whether it is charging.
- **The charge light shines through the box's roof.** A small tube hangs from the roof down over the light (bore
  3.6 mm for the 3 mm light, its mouth 4.5 mm above the board and widened to lead the light in), and over the tube
  the roof is left 0.4 mm thick: two printed layers, the first ones on the bed, since the housing is printed
  top-down. There is no hole in the box; in white plastic the spot glows while the cell charges. The light stays an
  ordinary 3 mm one soldered flat on the board, and goes into the tube as the board goes into the housing.
  It is in the roof because that is where the light already stands: the rail is open at the top, and an end wall
  would have meant moving the light and laying the copper again. **At 60 µA an old-style light will not show
  through plastic:** fit a clear, high-brightness one (green or white, 5000 mcd or more at 20 mA). How well it shows
  is a first-print check; if it is too dim, the 22 kΩ resistor can come down for boxes that only ever see a charger.
- **No clock crystal.** A 32 kHz crystal needs the two ESP pins that the jack's sense line and port 3 use, and the
  SuperMini has no place for one. The time for schedules comes from the hub. A clock chip would need two pins and
  only the two spare ones are left. To look at again if a later board carries the bare ESP chip.

### 12. Outside review, 2026-11-30
The charge light's 1 kΩ resistor had passed every check, because no check looked at it. So an outside reviewer
went through the whole parts list against the datasheets and the simulations. What it found, and what was done:

| Found | Done |
|---|---|
| The 5.9 V hold swings when the chip takes almost nothing (cell full, panel in sun). Never simulated | 220 µF at the chip's input; 14 idle cases added to the simulation, all steady |
| The ESP cannot read the charge line: 1.9 V is not a high | 1 MΩ pull-up R54 |
| R7 takes 0.21 W at 24 V, on a ¼ W part; the simulation's heat sum used an old value | 0.6 W part; sum corrected |
| The 1N5819 across the battery line leaks 10 µA and more, all the time | BAT43 and a 47 kΩ wake resistor; simulated again |
| A 6.5 to 8.3 V adapter heats the input transistor to the edge of its rating | the rule is now: do not use one |
| The surge diode does not clamp under 30 V in a real surge, and has no place by the jack | taken out |
| Flashing by USB with no cell feeds back through the regulator | flash the ESP off its sockets |

Still open, and written into the bench tests: the charger chip throttles itself when hot, so five or six panels
in sun, or a 5 V charger on an empty cell, charge slower than 540 mA (about 280 mA at worst); a cold panel with
no load can reach the 8.3 V cut-off and stay shut out until the light falls; the TL431's leg order must be
checked with a meter on a real part before soldering (turn it round if it is the other way); the simulations'
transistor models are built from datasheet numbers.

**So that this cannot happen quietly again:** `hardware/pcb/proof_v3.py` names, for every part on the board,
how it was checked. A test fails when a part is added without a check, when a simulation's value differs from
the parts list, or when the idle currents (added up from the parts list) pass their limits.

## The circuit

```
DC jack ── guard ── pass FET ──► IN  BQ21040  OUT ── BAT ──┬── 1 M / 1 M ─► GPIO3
 (5 V charger       (on at 5 V; holds 5.9 V   │   │              ├── 4 A fuse ── cell + contact / JST-XH
  or panels)         for panels; off above    │   └ 10 k sensor  │                      (cell −: GND)
       (sense→GPIO0)  8.3 V at the jack)      │     by the cell  ├── cell guard (3 × AO3401A, on only for a right-way cell), 470 µF
                                 status→GPIO8 ┘                  ├── RT9080 3.3 V ─► ESP 3V3 pin, sensor switches ×3
                                     + light                     │        ▲ reset button holds it off
                                                                 └── 1.1 A fuse ×3 ─► RJ12 pin 1
guard and pass FET: the two P-channel FETs of one AO4805. Two TL431s on one node, with a 2N3906, work the pass FET's
  gate: one holds the charger's side at 5.91 V (41.2 k / 30.1 k), one turns it off above 8.28 V at the jack (69.8 k / 30.1 k).
RJ12 (unchanged): 1 battery +, 2 IN1, 3 GND, 4 angle, 5 EN, 6 IN2
  IN1, IN2: ESP pin ─ 220 Ω ─ jack      angle: jack ─ 1 k ─ ESP pin, 100 nF
  EN: 3.3 V ─ AO3401A (ESP pin low = on, slowed so the 3.3 V line does not dip) ─ 6.8 Ω ─ jack
  against static, at each jack: 10 nF on IN1 and IN2, 100 nF on EN (the angle line has its 100 nF already)
```
- **Everything runs straight from the cell**, as today: motors through their fuses, the ESP through the regulator.
- **Reset button:** it holds the 3.3 V regulator off. Hold it for 2 seconds. It sits behind the end wall and is
  pressed with a pin or a paper clip through a small hole, so it cannot be pressed by accident.
- **Idle cost of the board itself:** about 15 µA, added up part by part from the parts list by
  `hardware/pcb/proof_v3.py` (cell guard 7, 470 µF's leakage 3, regulator 2, cell divider 2, charger 1), plus
  about 2 µA for each plugged-in tilter's sleeping driver. A test fails if it passes 20 µA. The SuperMini comes
  on top.
- **The board has no USB of its own.** Flashing by cable means the ESP's own USB. **Pull the ESP off its sockets
  to flash it**, or have a cell connected: USB power on a board with no cell would feed back through the 3.3 V
  regulator, which its datasheet does not allow.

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
| Cell guard ×3 | Alpha & Omega **AO3401A** (SOT-23), with a **2N3904** | [AO3401A](https://www.aosmd.com/pdfs/datasheet/AO3401A.pdf) | 85 mΩ at 2.5 V drive each; threshold 0.5 to 1.3 V, so fully on down to a 3.0 V cell |
| Battery line clamp | **BAT43** (DO-35) | to buy | carries 0.1 mA at most here; chosen for its low leak (under 1 µA at room temperature) |
| Charger input capacitor | **220 µF, 16 V**, 6.3 mm across or less | kit | keeps the 5.9 V hold steady with the chip idle |
| Drive resistor R7 | **2.2 kΩ, 0.6 W** (Vishay MRS25 or like it) | to buy | same size as a ¼ W part; 0.21 W with 24 V in the jack |
| Input switches | Alpha & Omega **AO4805** (SOIC-8, two P-channel FETs) | [AO4805](https://www.aosmd.com/res/data_sheets/AO4805.pdf) | 30 V; gate ±25 V; 29 mΩ at 4.5 V drive (the sheet does not say whether that is typical or the most) |
| Input regulator and cut-off ×2 | TI **TL431BILP** (TO-92, 0.5 %) | [tl431.pdf](https://www.ti.com/lit/ds/symlink/tl431.pdf) | one holds 5.91 V with 41.2 k / 30.1 k (1 %), one cuts off at 8.28 V with 69.8 k / 30.1 k |
| Its transistor | **2N3906** (TO-92) | [onsemi](https://www.onsemi.com/pdf/datasheet/2n3906-d.pdf) | any small PNP |
| Guard's gate zener | 12 V, **1N5242B** or BZX79-C12 | to read at the schematic | keeps the guard's gate inside ±25 V with 24 V in the jack |
| DC jack | Same Sky (CUI) **PJ-007** | [pj-007.pdf](https://www.sameskydevices.com/product/resource/pj-007.pdf) | for a 3.5 × 1.35 mm plug; through-hole; 7.4 mm high; 24 V, 3.5 A |
| Reset button | C&K **PTS645VL39-2 LFS** | [datasheet](https://www.farnell.com/datasheets/3762905.pdf) | right-angle, through-hole; its tip is 3.85 mm in front of its legs and 4.05 mm above the board |
| Temperature sensor | Vishay **NTCLE100E3103JB0** (10 k) | [ntcle100.pdf](https://www.vishay.com/docs/29049/ntcle100.pdf) | B 3977; with 1.0 kΩ in series, charging is allowed from about 5 to 43 °C (worked out from the charger's thresholds) |
| ESP32-C6 chip | Espressif | [datasheet](https://documentation.espressif.com/esp32-c6_datasheet_en.html) | 3.0–3.6 V supply; start-up pins; transmit peaks up to about 315 mA |
| ESP32-C6 SuperMini board | no maker's datasheet | bench-measured | pin order as on v2.2 |
| RJ12 jack | Amphenol **87180-066LF** | stock | as v2.2 |
| Port fuse ×3 | Bourns **MF-R110** (radial) | [mfr.pdf](https://www.bourns.com/docs/Product-Datasheets/mfr.pdf) | holds 1.1 A (0.75 A at 60 °C), 30 V; 0.27 Ω at most after a trip; 8.9 × 3.0 × 14.0 mm |
| 6.8 Ω resistor ×3 | Vishay **PR02** 2 W, copper leads | [pr010203.pdf](https://www.vishay.com/docs/28729/pr010203.pdf) | body 3.9 × 10 mm; 2 W only with copper leads |
| 470 µF, JST-XH header, sockets | | stock | as v2.2 |
| Resistors, capacitors | from the kits | | |
| Charge light | a clear, high-brightness 3 mm LED, green or white (5000 mcd or more at 20 mA) | | it runs at 60 µA and shines through the box's roof: a kit's tinted LED will not show |

To buy new for v3: the charger, regulator, three transistors, the input's AO4805, two TL431s and 2N3906, three more AO3401A and a 2N3904 for the cell guard, cell contacts, the two
kinds of fuse, the 12 V zener, the 2 W resistors, DC jack, button, sensor, and a 5 V charger or a USB-to-barrel cable. The resistors and capacitors are kit parts, but for the 1 % ones (41.2 k, 69.8 k, two 30.1 k, 237 k) and the 10 and 22 µF ceramics. DigiKey's live stock was not checked. The 6.2 V zeners on hand are not used.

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
   it. The simulation says what to expect; this test checks the simulation against the real parts:
   - a 5 V charger (and one at 4.75 V through a long cable): about 540 mA;
   - one panel, three and six panels in sun: charging starts by itself; the chip's side sits at 5.9 V with six;
   - one panel in a dim window: the smallest current that still charges (the simulation says 1.2 mA), and whether
     the chip gets through its 100 mA start-up test on a few milliamps;
   - the panels' voltage with no load, cold (the cut-off at 8.3 V must stay above it);
   - a full cell in bright sun: nothing warm, and charging starts again after a load;
   - 6.5 to 8 V: it charges, and how warm the AO4805 gets; 9, 12 and 24 V and a backwards plug: nothing warm,
     nothing damaged, charging works again afterwards;
   - the chip's side on a scope while a panel is covered and uncovered: steady at 5.9 V, no swinging.
5. **Shorted EN line.** The 6.8 Ω resistor is rated 2 W (it carries about 1.6 W into a shorted cord), and the
   firmware switches a port off within a second when no sensor answers, and leaves it off after a restart during
   switch-on. Bench: short pin 5 to ground; the ESP stays up and the port is reported.
6. **Bench test: a backwards cell.** The cell guard with a charger and a regulator on the line: a cell in
   backwards with and without a charger, and pushed in backwards while the charger is in. The battery line stays
   above −0.3 V (the simulation says −0.18 V), nothing warms, and it works again with the cell turned round.
   Then a cell whose own protection has opened: the charger wakes it.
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
![the housing from below: corner posts, the cell's cradle, solid plastic behind both contacts, the charge light's tube](renders/pcb-v3-fit-1port-housing.png)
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
| Box | 138.7 mm (3 ports) or 104.1 mm (1 port) × 51.8 × 23.0 mm, on 2 mm pads. v2.2 is 157.4 mm long |
| Every part has a place | 93 small parts and places (65 for one port) plus the connectors: none off the board, none overlapping, none too tall for the room above it |
| Parts against each other, the floor tray and the housing | no collisions (129 bodies; 97 for one port) |
| Nothing outside the box's outside shape | none |
| Rod groove | the square rod's corners clear it by 1.8 mm with the box on its pads |
| Tilting into the rail | goes in without spreading the rail's walls (the top bevel is 3.5 mm; v2.2 has 3.0) |
| Cell | 0.3 mm under the housing's ceiling, 2.4 mm from the groove, 1.1 mm from the board's edge |
| Putting the board in | straight in, no slide, with 0.15 mm to spare all the way |
| Wall between end A's openings | 2.9 mm (DC jack to the reset pin hole) and 6.1 mm |
| DC plug | up to 10.9 mm across between port 1 and the reset pin hole |
| Printed parts | housing and floor tray are each one piece |
| A cable in the ESP's own USB, board out of the housing | clear path |

**With the real board.** The study is now run a second way as well: KiCad's 3D model of the finished board (the
board with its holes, and KiCad's own model of every part that has one, 90 parts) is put where the mock-up stands,
in both lengths. Result: the board's outline is the mock-up's, the screws pass its holes, no real part touches the
housing, the floor tray, a screw, the cell or another part, nothing is outside the box, and no part stands across
the saw line. KiCad has no model for the RJ12 jacks and the 4 A fuse, and none exists for the DC jack, the contacts,
the 1.1 A fuses and the ESP board: for those the mock-up stands in. Legs are drawn at full length below the board
(the reset button's reach the tray's floor): they are clipped after soldering, to 2 mm.

This run was started by an outside review of the board, which found that **the jack mock-up was 1.2 mm short at
its back**: the study took the jack's body to end at its rear pins, and it runs 1.23 mm past them (18.0 mm deep,
Amphenol's drawings 87180 and C-BMJ-0082). Six capacitors touched the jacks' backs by 0.35 mm. The mock-up is now
18.0 mm deep, port 1's parts sit 0.6 mm further back, and the end section is 0.9 mm longer (the three-port box went
from 137.8 to 138.7 mm; the one-port box is unchanged). The pictures above show the box as it is now, with the
charge light's tube in the housing.

An outside reviewer went through rev 5's model twice. The first round found a lid 0.3 mm thick under the groove, a
contact's base hanging off the board, footprints drawn as part bodies and not as solder pads, and thin wall at
end A. All are fixed above. The second round agreed, once two parts that had dropped off the list were back.

Not proven by this study: the contacts on two legs (sample test), the ESP board's exact size, the RJ12 jack's pegs
with 1.8 mm of overhang (its hole pattern does match Amphenol's drawing). To check on the first print:
how the charge light shows through the roof, the housing printed top-down (the rod groove is then an arch over the bed), the tongue's fit, the corner posts'
inserts, and how the cell goes in between the contacts from the floor side. The outside review above was of
rev 5's study; this box has not had one yet.

## The copper

The board file is `hardware/pcb/controller-v3/controller-v3.kicad_pcb`, two copper sides, every part at the fit
study's place. A free routing program (Freerouting) lays the tracks; `hardware/pcb/board_v3.py` runs it and then
adds the fills, the vias and the print. Pictures: [top](../hardware/pcb/controller-v3/render-top.png),
[underside](../hardware/pcb/controller-v3/render-bottom.png),
[placement map](../hardware/pcb/controller-v3/placement.svg).

**How it is laid**

- **Tracks first, as wide as will go through everywhere:** the cell's line 0.8 mm, the battery line 0.6, each
  port's battery line 0.5, charger and 3.3 V lines 0.4, signals 0.2. Wider tracks (1.5 mm for the cell) were tried:
  the routing program could not join everything on a board this full.
- **Then each power line is widened with fill** wherever nothing is in the way: the cell's line to 3 mm, the
  battery line to 2.4, the ports' to 1.6, the others to 1.2. The track is the line's least, not its size.
- **A power line's via is a big one** (1.0 mm with a 0.5 mm hole: its barrel is about as much copper as a 0.9 mm
  track). The routing program sometimes thins a track to 0.15 mm, or uses a small via, to get a line through: such
  a routing is thrown away.
- **Ground** has a fill on both sides, 246 vias that join the two fills into one sheet, and its own track to every
  pad with a 1 mm ribbon of fill along it. A piece of fill that joins nothing is taken out. No ground via under the
  DC jack or the reset button, and no copper at all on the top under the two cell contacts' metal bases.
- **No part of ground hangs on one via.** Where ground would fall apart without some via, two more are set beside
  it. One track (HOLD) is moved by hand to the board's edge at the notch corner, where the routing program had run
  it beside ground's only track there and left ground 0.3 mm wide.
- **At the saw line** the crossings are laid by hand (see decision 7).
- **The print:** each part's name where there is room clear of every pad and of every other part's outline, the
  ports' names, the ESP's USB end, a − by the cell lead's plug (J5) at its ground pin, the cut line, and the test
  and spare holes' names on the underside. All of it is 0.8 mm high or more with 0.15 mm lines, which the cheapest
  board services still print cleanly. 38 names have no room at that size (most of the standing resistors, the
  small transistors and three chips): the
  [placement map](../hardware/pcb/controller-v3/placement.svg) shows every part with its name.
- **The DC jack's three holes are round, 1.3 mm.** The maker draws slots 1.5 × 1.0 mm for its 1.0 × 0.4 mm tabs.
  Round holes take the tabs as well and every board house drills them without a question.
- Vias are covered by solder mask on both sides, so solder does not run into one beside a chip's pad.

**The checks**

- **KiCad's check: 0 errors**, nothing left unjoined, the board matches the schematic. The rules it holds the
  board to are in the project file (copper to copper 0.2 mm, to the edge 0.5, hole to hole 0.5, smallest via
  0.6 / 0.3, ring 0.15). Before this they were set in code, never reached the check, and it ran on KiCad's
  defaults: the outside review found that. The two courtyard rules are off (the parts stand closer than boxes
  round them allow); the parts' real shapes are the fit study's check.
- **A second check that shares no code with KiCad** (`hardware/pcb/copper_v3.py`, in the tests): it reads the file
  and follows every net from pad to pad along the tracks. All 62 nets are whole, ground too without its fills.
- **Sawn off:** the same with everything past 100.3 mm taken away. The main board's 48 nets are still whole. This
  once found a spare-pin line that ran out over the end section and back; such a routing is thrown away.
- **Ground on its fills alone:** with every ground track deleted from a copy of the board, KiCad still finds every
  ground pad joined, through the fills and their vias.
- **At the saw line:** 11 tracks cross, each once, straight, 1.0 mm or more from the next copper on its side; only
  ground's fill crosses, in its strips; no via within 1 mm.
- **Both jacks' hole patterns against their makers' drawings** (Same Sky PJ-007, Amphenol 87180): terminal places,
  which side the DC jack's third terminal is on, the RJ12's pin order and pegs. They match.
- **Each ground via taken out in turn** (all 246): ground stays whole every time. A power line's via is checked
  the same way and those that stand alone are listed below.
- **Under the contacts' bases:** no fill, no via and no track on the top (in the tests, since a rebuilt board
  once lost its keep-outs there).
- **The order files are this board's:** they carry the board file's checksum, and a test fails if the board has
  changed since they were made.

**An outside reviewer went through the board twice**, measuring it from the file. Round one, on the first copper:
no part names on the board, ground fill in 66 pieces with 17 joined to nothing, power lines hanging on single small
vias, 150 to 200 mΩ of copper from the cell to a load, the check running on default rules, fill and tracks 0.25 mm
apart at the saw line, TO-92 pads 0.2 mm apart, and capacitors against the jacks' backs. All of that is changed
above (the TO-92s now have their middle leg bent back: 0.5 mm between pads). Round two measured the result:

| Path, copper only | First copper | Now |
|---|---|---|
| Cell + to its fuse | 36 mΩ | 10 mΩ |
| Fuse to the cell guard | 19 mΩ | 12 mΩ |
| Guard to the regulator | 54 mΩ | 12 mΩ |
| Guard to port 1's fuse | 23 mΩ | 19 mΩ |
| Battery line to ports 2 and 3's fuses | 82 and 71 mΩ | 26 and 28 mΩ |
| Ground, ports 2 and 3 back to the cell | 46 mΩ | 37 mΩ |
| Loop, cell to regulator and back | 150 mΩ | 67 mΩ |

Three motors stalled at once now lose 0.07 V in the cell's line (0.18 V before). The reviewer's figures in this
table are from the copper before round two's last changes; round three measured the final copper (below).

**Round three, on the finished copper, said: do not order.** Ground for the far half of the board (ports 2 and 3,
the regulator, the 470 µF) reached the cell through two small vias one after the other: take either out and
ground was in two pieces. The check "ground whole on its fills alone" had passed, because it never asked what
the fills hung on. The reviewer also found the print too small for the cheapest services (0.7 mm with 0.11 mm
lines), no + or − at the cell lead's plug, contact holes with no margin (1.3 mm, now 1.4), and 11 tracks of no
length. Keeping one strip of the back copper for ground alone was tried first and did not route (16 runs, each
left 2 to 6 connections open). So the tracks stayed, vias were added, and one track was moved. The reviewer
measured the board twice more. The first of those found that remaking the board had lost the keep-outs under the
contacts' bases (ground and four ground vias lay under the + contact's base) and that ground was still 0.3 mm
wide at the notch corner; both are fixed and tested. **The last answer: no must-fix items, order it.** Measured
on that file (copper only, 1 oz):

| Path | Round three's start | Final |
|---|---|---|
| Cell + to its fuse | 12 mΩ | 12 mΩ |
| Fuse to the cell guard | 11 | 11 |
| Guard to the regulator | 15 | 15 |
| Guard to port 1's fuse | 30 | 29 |
| Guard to ports 2 and 3's fuses | 26 and 28 | 25 and 27 |
| Ground, port 1 back to the cell | 12 | 12 |
| Ground, ports 2 and 3 back to the cell | 52 and 53 | 46 and 47 |
| Ground, regulator back to the cell | 63 | 57 |

The power-line rows of the final column are from the look before the last (the tracks did not change after it);
the ground rows are from the last. A stalled motor on port 2 or 3 loses 0.10 V in the ground (0.20 V with both
stalled) and about 0.23 V round the whole loop. After the reviewer's last look only the underside's hole names
were set again (three printed over pads); tracks, vias and fills are the same, compared item by item.

**Known, and left as it is**

- **Six power-line vias stand alone:** the cell's (13.8, 94.4), two on the charger's output to the cell
  (15.9, 45.4 and 19.4, 48.3), the jack's (24.0, 20.8) and two on the charger's input (20.9, 9.7 and 10.1, 51.0).
  The line's own copper has no room for a second via on both sides there. Each is the big kind (1.0 / 0.5 mm, as
  much copper as a 1 mm track), and the board house tests every board for open lines. Six others now have a
  second via beside them.
- **Ground is thin across the middle of the board.** Past the ESP it is whole down to 0.3 mm of copper but not
  down to 0.4: the thinnest stretch is a track about 0.3 to 0.4 mm wide for 5 mm, carrying at most two thirds of
  ports 2 and 3's current, and warming under 10 °C with both stalled. Ground from ports 2 and 3 back to the cell
  is 46 mΩ.
- **The charger chip has little copper to shed heat into:** about 8 mm² of ground on top and 24 mm² on the back at
  its ground pin, joined by one via. At 5 V into an empty cell it will throttle itself and charge slower than
  540 mA. It does no harm; it is in the bench tests.
- **The 3.3 V output capacitor is 38 mΩ of copper from the regulator,** though 8 mm away. The regulator needs
  1 µF within reach and has 22 µF; left.
- **Only a − at the cell lead's plug,** 4 mm from its pin: there was no room for a + by the other pin.
- KiCad's warnings: print over print in 54 places and over 3 pads (the fab leaves it off there), the DC jack's
  outline at the board's edge, 3 copper slivers.
- Each time the board is finished, KiCad fills the power lines a little differently where two of them meet, so a
  second via may come or go. The file in the repo is the one that was reviewed; finishing it again makes a board
  that passes the same checks but is not the same to the last via.

## The order files

`hardware/pcb/controller-v3/controller-v3-gerbers.zip` is what a board house needs (the same files lie unpacked in
`gerbers/`): both coppers, both solder masks, both prints, the outline, and the drill files, plated and unplated
holes apart. `order.json` beside it has what the order form asks for:

| | |
|---|---|
| Size | 47.0 × 134.9 mm, 2 layers, 1.6 mm, 1 oz copper |
| Smallest track and gap | 0.2 mm and 0.2 mm |
| Smallest hole | 0.3 mm (87 of them); 574 plated holes in all, 12 not plated |
| Vias | covered by solder mask |
| Anything special | none: no slots, no cut-outs beyond the outline, no gold, no impedance |

They are made by `board_v3.py --order`, which refuses if the board has any fault. The reviewer's own export from
the same file had the same holes, size by size. **Nothing is ordered yet.** The same files serve the
hand-soldered board and the factory-built one.

## The factory files

For having the board built instead of soldering it by hand. It is the same board and the same Gerbers; the
assembler (JLCPCB's form) also needs a parts list with its catalog numbers and a placement file. Both are in
`hardware/pcb/controller-v3/factory/`, made by `hardware/pcb/factory_v3.py` from the board file and the parts list:

| File | For |
|---|---|
| `bom-3-ports.csv`, `cpl-3-ports.csv` | the whole board: 95 parts of 40 kinds, 244 solder joints |
| `bom-1-port.csv`, `cpl-1-port.csv` | one blind: the end section is left empty (67 parts, 178 joints) and sawn off afterwards |
| `factory.json` | the board file's checksum and the counts above |

**Still by hand, on a factory-built board:**

- **The two cell contacts.** Each has its middle leg clipped off before it goes in; an assembler will not do that.
- **The charge light.** Which LED shows through the roof is a first-print check, so it is not bought in bulk yet.
- **The two wire links** (three blinds only), and **bending the temperature sensor's bead** over to the cell.
- The ESP board and the cell plug in, as always.

**What the catalog had on 2026-12-03**, for five boards: 36 of the 40 kinds. Short were:

| Part | In stock | Way out |
|---|---|---|
| Cell fuse, Bourns MF-RG400 | 2 | have the assembler order it in, or send your own |
| 69.8 kΩ 1 % resistor | 0 (two makers) | the same |
| 6.8 Ω 2 W resistor, Vishay PR02 | 0 | a stand-in is in stock: a 2 W metal-film part, 4.5 × 11 mm, which the footprint takes |
| Reset button, C&K PTS645VL39-2 | 2 | a stand-in is in stock: the same body with twice the push (2.6 N) |

`python3 hardware/pcb/factory_v3.py --stock 5` asks the catalog again; stock moves daily. The stand-ins are named in
the tool, not in the parts list: the list has the exact part until someone chooses otherwise.

**What it would cost,** five boards with three ports, from the assembler's price page on the same day: parts about
$20 a board, soldering about $3.40 a board (207 hand-fitted joints), about $13 an order for setup, and a fee of
about $3 for each kind of part that is not in the assembler's basic set. Whether through-hole kinds pay that fee
could not be confirmed, so the sum is **about $28 to $50 a board**, before the bare boards, shipping and duty. The
hand-soldered board is about $16 to $18 in parts.

**Not proven, and to settle with the assembler before an order:**

- **Will they stand resistors on end?** 39 resistors and two diodes stand with one leg bent over. JLCPCB fits
  through-hole parts by hand, but no page of theirs says they bend legs this way. Ask first.
- **The turn of the nine surface-mount parts.** The assembler's idea of "not turned" differs from KiCad's for some
  packages. The placement file adds the usual correction (180° for the small three- to six-leg packages, 270° for
  the eight-leg one). The check is the assembler's own placement picture at order time: pin 1 of U1, U2, Q4 and
  the six small transistors.
- **The 22 µF ceramic capacitor's body** against its footprint (7.0 × 3.5 mm) is not checked.
- The four TO-92 parts come with straight legs; the footprint wants the middle leg bent back.
- Prices and fees are from one day's catalog and price page.

## What gets made before any order

1. Schematic and KiCad board, generated like v2 (`hardware/pcb`), DRC and ERC clean, with a 3D model of the board
   and its parts, to the outline of the fit study.
2. The fit study run again with that 3D model in place of the mock-up, in both lengths (done), and the print files.
   The board's order files are made (see [The order files](#the-order-files)).
3. Pictures of the board and of the board in the box.
4. A printed box and a printed dummy board, tried in a real headrail.
5. An outside review of the schematic, the board and the fit, as was done for this design (three rounds, by a
   reviewer with no part in writing it, until both sides agreed). Changes agreed there go in.
6. Firmware (done, on the Mac's stand-in board only; see [The firmware](#the-firmware)): EN low = on, the new sense
   pins, and which ports are there read from the section's markers at start-up.
7. Then the order.

## The firmware

One firmware runs on the v2.2 board and on v3, and there is one release file. A controller keeps its board's kind in
its storage. A v3 board is told once, at its first flash by USB (`build.sh -DTILT_BOARD=3`, `firmware/README.md`);
updates after that need nothing, and a factory reset keeps it. A board that was never told is a v2.2, so the boards
in use are not touched. The kind must be right: on the wrong rules either board keeps its sensors switched on and
drains its cell.

| | v2.2 | v3 |
|---|---|---|
| Sensor power pin (EN) | high = on | low = on |
| Sensor's supply under the 3.3 V line | 0.26 V (measured) | 0.04 V (worked out) |
| Input voltage | pin × 2 | pin × 3.13 (1 MΩ over 470 kΩ) |
| Charging | from the cell's voltage | the same, and "charging" while the chip's line (GPIO8) is low |
| Ports | always three | port 1, and ports 2 and 3 if their markers read 0.25 V or more |

A port the board does not have is never switched on, reads as "no tilter", and a move on it is refused.

**Not proven: no v3 board exists yet.** All of this ran only on the Mac's stand-in board. For the first board:

- the markers: about 1 V on GPIO5 and GPIO1 with the section, 0 V without (the start line in the event log says
  what was read);
- GPIO8 reads cleanly with the ESP board's own light on it;
- the sensor's full scale (the 0.04 V) against a real reading at the 0/360 point.

The controller reports which ports are there (#386): the hub makes no Apple Home tile and the app shows no blind
for a port the board does not have.

**Not done:** telling a panel from a charger at the one jack.

## First-board checks

1. No cell, charger in: note what the charge light does (the 470 µF can look like a cell to the chip).
2. Cell in: charge light on, about 0.55 A on a meter in the charger's lead; 3.3 V on the ESP socket's 3V3 pin; the
   ESP starts.
3. Charger out: the ESP keeps running. Reset button: it restarts.
4. A panel in sun in place of the charger: charging starts by itself.
5. All three ports moving at once on a 3.5 V cell: no restart, sensors read.
6. Idle current with a meter in the cell lead.
7. A one-port board (end section sawn off): one blind in the app and one tile in Apple Home.
