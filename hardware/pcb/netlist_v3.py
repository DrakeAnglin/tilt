"""Controller PCB v3: parts, connections and places. One source for the KiCad schematic (schematic_v3.py) and board
(board_v3.py). The design and its reasons are in docs/pcb-v3-concept.md.

The places come from the fit study (hardware/mechanical/fusion/ControllerV3/ControllerV3.py): every small part sits
where the study's mock-up has it, and every part that meets the box (jacks, the DC jack, button, cell contacts,
ESP sockets, screw holes) is placed from the study's own numbers. So the board that is drawn is the board that was
fitted.

Board coordinates, mm: x across from the room-side edge, y along from the end A edge (KiCad's y, down the screen).
Seen from the parts' side.

  python3 hardware/pcb/netlist_v3.py           # list the nets
  python3 hardware/pcb/netlist_v3.py --check   # compare the ESP pins with the firmware's config.h
"""
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import netlist as V2  # noqa: E402

_spec = importlib.util.spec_from_file_location(
    'ControllerV3', os.path.join(HERE, '..', 'mechanical', 'fusion', 'ControllerV3', 'ControllerV3.py'))
STUDY = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(STUDY)
C = STUDY.params(3)                    # the board is always drawn with its end section; one blind = saw it off

# footprints: KiCad's own libraries, and four of ours in controller-v3/Tilt.pretty (written by footprints_v3.py).
# Resistors and small capacitors are ordinary through-hole parts; the resistors stand on end.
FP = {
    'R': 'Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P2.54mm_Vertical',
    'C': 'Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm',
    'CB': 'Capacitor_THT:C_Rect_L7.0mm_W3.5mm_P5.00mm',
    'LED': 'LED_THT:LED_D3.0mm',
    'DV': 'Diode_THT:D_DO-41_SOD81_P2.54mm_Vertical_CathodeUp',
    'ZV': 'Diode_THT:D_DO-35_SOD27_P2.54mm_Vertical_CathodeUp',
    'TO92': 'Package_TO_SOT_THT:TO-92',             # middle leg bent back 1.27: 0.5 mm between pads (legs in a line: 0.2)
    'SOIC8': 'Package_SO:SOIC-8_3.9x4.9mm_P1.27mm',
    'SOT23': 'Package_TO_SOT_SMD:SOT-23',
    'SOT23-5': 'Package_TO_SOT_SMD:SOT-23-5_HandSoldering',
    'SOT23-6': 'Package_TO_SOT_SMD:SOT-23-6_Handsoldering',
    'PR02': 'Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal',
    'CP8': 'Capacitor_THT:CP_Radial_D8.0mm_P3.50mm',
    'CP6': 'Capacitor_THT:CP_Radial_D6.3mm_P2.50mm',
    'NTC': 'Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm',
    'SOCK10': 'Connector_PinSocket_2.54mm:PinSocket_1x10_P2.54mm_Vertical',
    'XH2': 'Connector_JST:JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical',
    'RJ12': 'Connector_RJ:RJ12_Amphenol_54601-x06_Horizontal',
    'BTN': 'Button_Switch_THT:SW_Tactile_SPST_Angled_PTS645Vx39-2LFS',
    'FUSE4A': 'Fuse:Fuse_Bourns_MF-RG400',
    'HOLE': 'MountingHole:MountingHole_3.2mm_M3',
    'LINK': 'Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P2.54mm_Vertical',      # a wire staple, 2.54 mm
    'HDR5': 'Connector_PinHeader_2.54mm:PinHeader_1x05_P2.54mm_Vertical',        # holes only: nothing is fitted
    'HDR4': 'Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical',
    'FUSE1A': 'Tilt:Fuse_Bourns_MF-R110',
    'DCJACK': 'Tilt:BarrelJack_SameSky_PJ-007',
    'BAT+': 'Tilt:Keystone_596_TwoLegs',
    'BAT-': 'Tilt:Keystone_590_TwoLegs',
}

ESP_B, ESP_A = V2.ESP_B, V2.ESP_A      # the SuperMini's two rows, pin 1 at its USB end (as on v2.2)
# the port pins do not move from v2.2; '_E' = the ESP's side of a series part. EN is now low = on
ESP_NET = {'GND': 'GND', '3V3': '+3V3',
           'GPIO14': 'P1_IN1_E', 'GPIO18': 'P1_IN2_E', 'GPIO7': 'P1_EN_E', 'GPIO6': 'P1_ADC',
           'GPIO19': 'P2_IN1_E', 'GPIO20': 'P2_IN2_E', 'GPIO5': 'P2_EN_E', 'GPIO4': 'P2_ADC',
           'GPIO16': 'P3_IN1_E', 'GPIO17': 'P3_IN2_E', 'GPIO1': 'P3_EN_E', 'GPIO2': 'P3_ADC',
           'GPIO3': 'VDIV', 'GPIO0': 'DC_SENSE', 'GPIO8': 'CHG',
           'GPIO15': 'IO15', 'GPIO9': 'IO9'}     # the two spare pins: to the spare holes only
# left empty on purpose: 5V (the board feeds the 3V3 pin). GPIO9 is the BOOT pin: whatever is added on the spare
# holes must leave it high at start-up (an I2C part with its pull-ups does)

PARTS = []        # dicts: ref, value, fp (key of FP), pads {pad: net}, study (the mock-up part's name), note


def _add(ref, value, fp, pads, study=None, note=''):
    PARTS.append(dict(ref=ref, value=value, fp=fp, pads={str(k): v for k, v in pads.items()}, study=study, note=note))


# ------------------------------------------------------------------------------------------------ ESP and connectors
_add('J1', 'ESP32-C6 SuperMini socket (5V row)', 'SOCK10', {k + 1: ESP_NET.get(p, '') for k, p in enumerate(ESP_B)}, note='female socket')
_add('J2', 'ESP32-C6 SuperMini socket (TX row)', 'SOCK10', {k + 1: ESP_NET.get(p, '') for k, p in enumerate(ESP_A)}, note='female socket')
_add('J4', 'DC jack (Same Sky PJ-007), center +: a 5 V charger or the panels', 'DCJACK', {1: 'DCIN', 2: 'GND', 3: 'GND'},
     note='1 center pin, 2 sleeve, 3 sleeve switch')
_add('J5', 'Cell with a lead (JST-XH 2-pin)', 'XH2', {1: 'GND', 2: 'CELL+'}, 'JST-XH header', 'pin 1 = -')
_add('BT1', 'Keystone 596 (cell +)', 'BAT+', {1: 'CELL+'}, note='middle leg clipped')
_add('BT2', 'Keystone 590 (cell -)', 'BAT-', {1: 'GND'}, note='middle leg clipped')
_add('SW1', 'Reset (C&K PTS645VL39-2 LFS)', 'BTN', {1: 'REG_EN', 2: 'GND'}, note='holds the regulator off')
_add('J9', 'Test holes: GND, battery line, 3.3 V, charger input, jack', 'HDR5', {1: 'GND', 2: 'VBAT', 3: '+3V3', 4: 'CHG_IN', 5: 'VPROT'},
     'Test holes (5)', 'for a meter or a test jig\'s spring pins, from the floor side; nothing is fitted')
_add('J10', 'Spare holes: 3.3 V, GND, GPIO15, GPIO9', 'HDR4', {1: '+3V3', 2: 'GND', 3: 'IO15', 4: 'IO9'},
     'Spare holes (4)', 'for something not thought of yet (two pins: enough for an I2C part); nothing is fitted')

# ------------------------------------------------------------------------------------------------ one jack: the input
# Simulated in sim_v3_input.py. AO4805 (datasheet p. 1): 1 S2, 2 G2, 3 S1, 4 G1, 5-6 D1, 7-8 D2.
#   FET 1 is the backwards-plug guard: drain to the jack, so its body diode passes a right-way plug and blocks a
#     wrong-way one.
#   FET 2 is the pass FET: fully on for a 5 V charger; it holds the charger's side at 5.9 V when the jack is higher
#     (solar panels); it is off above 8.3 V at the jack (a wrong charger).
# Two TL431s share one cathode node: U3 watches the charger's side (5.9 V), U4 the jack's side (8.3 V). Either one
# pulls the 2N3906 on, which lifts the pass FET's gate. The gate moves slowly (1 uF to its source, 2.2 k up, 100 k
# down): the FET starts off and comes on over about a tenth of a second, and the loop is steady.
_add('Q4', 'AO4805', 'SOIC8', {1: 'VPROT', 2: 'PASS_G', 3: 'VPROT', 4: 'GUARD_G', 5: 'DCIN', 6: 'DCIN', 7: 'CHG_IN', 8: 'CHG_IN'},
     'Q4 input switches AO4805')
_add('R1', '100k', 'R', {1: 'GUARD_G', 2: 'GND'}, 'R guard gate', 'guard on for a right-way plug')
_add('D1', '12V zener (BZX79-C12)', 'ZV', {1: 'VPROT', 2: 'GUARD_G'}, 'Z guard gate 12V', 'keeps the gate inside its limit at 24 V; pad 1 = cathode')
# TL431 in TO-92 (flat side toward you, legs down, left to right): reference, anode, cathode
_add('U3', 'TL431B (TO-92)', 'TO92', {1: 'HOLD', 2: 'GND', 3: 'TL_K'}, 'U3 TL431 (hold 5.9 V)', '1 reference, 2 anode, 3 cathode')
_add('R2', '41.2k 1%', 'R', {1: 'CHG_IN', 2: 'HOLD'}, 'R hold a', 'the charger side is held at 2.495 x (1 + 41.2 / 30.1) = 5.91 V')
_add('R3', '30.1k 1%', 'R', {1: 'HOLD', 2: 'GND'}, 'R hold b')
_add('U4', 'TL431B (TO-92)', 'TO92', {1: 'CUT', 2: 'GND', 3: 'TL_K'}, 'U4 TL431 (off above 8.3 V)', '1 reference, 2 anode, 3 cathode')
_add('R4', '69.8k 1%', 'R', {1: 'VPROT', 2: 'CUT'}, 'R cut a', 'off above 2.495 x (1 + 69.8 / 30.1) = 8.28 V at the jack')
_add('R5', '30.1k 1%', 'R', {1: 'CUT', 2: 'GND'}, 'R cut b')
_add('Q5', '2N3906', 'TO92', {1: 'VPROT', 2: 'Q5_B', 3: 'Q5_C'}, 'Q5 2N3906', '1 emitter, 2 base, 3 collector')
_add('R6', '680', 'R', {1: 'VPROT', 2: 'Q5_B'}, 'R drive a', 'the TL431s work at about 1 mA')
_add('R7', '2.2k 0.6W (Vishay MRS25)', 'R', {1: 'Q5_B', 2: 'TL_K'}, 'R drive b', '0.21 W with a 24 V adapter in the jack: not a 1/4 W part')
_add('R8', '2.2k', 'R', {1: 'Q5_C', 2: 'PASS_G'}, 'R gate slow', 'gate toward off: 2 ms')
_add('R18', '100k', 'R', {1: 'PASS_G', 2: 'GND'}, 'R pass gate', 'gate toward on: 0.1 s; at 24 V it leaves the gate 0.5 V from off')
_add('C9', '1uF', 'C', {1: 'PASS_G', 2: 'VPROT'}, 'C gate slow 1u', 'the slow gate')
_add('R19', '100k', 'R', {1: 'CHG_IN', 2: 'GND'}, 'R bleed', 'the charger side falls to zero in the dark, which resets the chip\'s timer')

# ------------------------------------------------------------------------------------------------ charging
_add('U1', 'BQ21040DBV', 'SOT23-6', {1: 'TS', 2: 'VBAT', 3: 'CHG', 4: 'ISET', 5: 'GND', 6: 'CHG_IN'}, 'U1 charger BQ21040')
_add('R9', '1k', 'R', {1: 'ISET', 2: 'GND'}, 'R ISET 1k', '540 mA charge current')
_add('C1', '1uF', 'C', {1: 'CHG_IN', 2: 'GND'}, 'C charger in 1u')
_add('C2', '1uF', 'C', {1: 'VBAT', 2: 'GND'}, 'C charger out 1u')
_add('R10', '1.0k', 'R', {1: 'TS', 2: 'NTC'}, 'R TS 1.0k', 'in series with the sensor')
_add('R11', '237k 1%', 'R', {1: 'TS', 2: 'GND'}, 'R TS 237k', 'a broken sensor lead cannot switch the timer off')
_add('TH1', '10k NTC (Vishay NTCLE100E3103JB0)', 'NTC', {1: 'NTC', 2: 'GND'}, 'Temperature sensor NTC', 'bead bent over to the cell')
_add('R12', '22k', 'R', {1: '+3V3', 2: 'LED_A'}, 'R charge light', '60 uA: it must not eat a weak panel\'s charge')
_add('D5', 'LED 3 mm', 'LED', {1: 'CHG', 2: 'LED_A'}, 'Charge light', 'pad 1 = cathode (short leg)')
_add('R54', '1M', 'R', {1: '+3V3', 2: 'CHG'}, 'R charge line pull-up', 'with the chip\'s output off, the light alone leaves the ESP\'s pin at about 1.9 V: not a high. This makes it 3.3 V for 3 uA')
_add('C15', '220uF 16V', 'CP6', {1: 'CHG_IN', 2: 'GND'}, 'C charger in 220uF', 'keeps the 5.9 V hold steady when the chip takes almost nothing (cell full, panel in the sun); pad 1 = +')

# ------------------------------------------------------------------------------------------------ sense lines
_add('R13', '1M', 'R', {1: 'VPROT', 2: 'DC_SENSE'}, 'R DC sense a', 'jack divider top, behind the guard')
_add('R14', '470k', 'R', {1: 'DC_SENSE', 2: 'GND'}, 'R DC sense b', 'jack divider bottom: 7 V reads 2.2 V')
_add('C3', '100nF', 'C', {1: 'DC_SENSE', 2: 'GND'}, 'C DC sense 100n')
_add('R15', '1M', 'R', {1: 'VBAT', 2: 'VDIV'}, 'R cell sense 1M a', 'cell divider top')
_add('R16', '1M', 'R', {1: 'VDIV', 2: 'GND'}, 'R cell sense 1M b', 'cell divider bottom')
_add('C4', '100nF', 'C', {1: 'VDIV', 2: 'GND'}, 'C cell sense 100n')

# ------------------------------------------------------------------------------------------------ battery line, 3.3 V
_add('F4', 'Bourns MF-RG400 (4 A)', 'FUSE4A', {1: 'CELL_F', 2: 'CELL+'}, 'F cell fuse MF-RG400')
# The cell guard (simulated in sim_v3_rest.py): three AO3401A side by side in the cell's + line, drains to the cell.
# Their gates are pulled up to the board's side (off) and pulled down by a 2N3904 that is on only while the cell's
# terminal is positive. A cell put in backwards, with or without a charger plugged in, stays cut off.
_add('Q6', 'AO3401A', 'SOT23', {1: 'GUARD2_G', 2: 'VBAT', 3: 'CELL_F'}, 'Q6 cell guard AO3401A', '1 gate, 2 source, 3 drain')
_add('Q7', 'AO3401A', 'SOT23', {1: 'GUARD2_G', 2: 'VBAT', 3: 'CELL_F'}, 'Q7 cell guard AO3401A')
_add('Q8', 'AO3401A', 'SOT23', {1: 'GUARD2_G', 2: 'VBAT', 3: 'CELL_F'}, 'Q8 cell guard AO3401A')
_add('Q9', '2N3904', 'TO92', {1: 'GND', 2: 'Q9_B', 3: 'GUARD2_G'}, 'Q9 cell guard 2N3904', '1 emitter, 2 base, 3 collector')
_add('R50', '1M', 'R', {1: 'VBAT', 2: 'GUARD2_G'}, 'R cell guard pull-up', 'off unless the 2N3904 pulls the gates down')
_add('R51', '1M', 'R', {1: 'CELL_F', 2: 'Q9_B'}, 'R cell guard base', 'on only while the cell\'s terminal is positive')
_add('R52', '1M', 'R', {1: 'Q9_B', 2: 'GND'}, 'R cell guard base to ground')
_add('R53', '47k', 'R', {1: 'VBAT', 2: 'CELL_F'}, 'R cell wake', 'lets a charger wake a cell whose own protection has opened')
_add('D6', 'BAT43', 'DV', {1: 'VBAT', 2: 'GND'}, 'D battery line clamp BAT43', 'a small low-leak Schottky (a 1N5819 would leak 10 uA and more from the cell, all the time); catches the 0.1 mA the wake resistor passes from a backwards cell; pad 1 = cathode (band, up)')
_add('C5', '470uF 10V', 'CP8', {1: 'VBAT', 2: 'GND'}, 'C 470uF', 'pad 1 = +')
_add('U2', 'RT9080-33GJ5', 'SOT23-5', {1: 'VBAT', 2: 'GND', 3: 'REG_EN', 4: '', 5: '+3V3'}, 'U2 regulator RT9080')
_add('C6', '10uF ceramic', 'CB', {1: 'VBAT', 2: 'GND'}, 'C 10u (regulator in)')
_add('C7', '22uF ceramic', 'CB', {1: '+3V3', 2: 'GND'}, 'C 22u (regulator out)')
_add('R17', '100k', 'R', {1: 'VBAT', 2: 'REG_EN'}, 'R EN pull-up', 'regulator on unless the button is held')
_add('C8', '1uF', 'C', {1: 'REG_EN', 2: 'GND'}, 'C EN', 'a clean restart after the button')

# ------------------------------------------------------------------------------------------------ the three ports
PORT = {}         # {port: {role: ref}}
for _n in (1, 2, 3):
    _r, _c = 20 + 10 * (_n - 1), 10 + 10 * (_n - 1)
    p = 'P%d_' % _n
    # ports 2 and 3 are whole on the end section: their battery and 3.3 V lines come through the two wire links
    _vb, _v3 = ('VBAT', '+3V3') if _n == 1 else ('VBAT_T', '+3V3_T')
    PORT[_n] = dict(jack='J%d' % (5 + _n), fuse='F%d' % _n, switch='Q%d' % _n, r68='R%d' % _r)
    _add('J%d' % (5 + _n), 'RJ12 port %d (Amphenol 87180-066LF)' % _n, 'RJ12',
         {1: p + 'VBAT', 2: p + 'IN1', 3: 'GND', 4: p + 'ANG', 5: p + 'EN', 6: p + 'IN2'}, note='6P6C')
    _add('F%d' % _n, 'Bourns MF-R110 (1.1 A)', 'FUSE1A', {1: _vb, 2: p + 'VBAT'}, 'P%d fuse MF-R110' % _n)
    _add('Q%d' % _n, 'AO3401A', 'SOT23', {1: p + 'GATE', 2: _v3, 3: p + 'SW'}, 'P%d switch AO3401A' % _n, '1 gate, 2 source, 3 drain')
    _add('R%d' % _r, '6.8 2W (Vishay PR02)', 'PR02', {1: p + 'SW', 2: p + 'EN'}, 'P%d R 6.8R 2W' % _n)
    _add('R%d' % (_r + 1), '10k', 'R', {1: p + 'EN_E', 2: p + 'GATE'}, 'P%d R gate' % _n, 'ESP pin low = sensor on')
    _add('R%d' % (_r + 2), '100k', 'R', {1: _v3, 2: p + 'GATE'}, 'P%d R pull-up' % _n, 'off while the ESP pin floats')
    _add('C%d' % _c, '100nF', 'C', {1: _v3, 2: p + 'GATE'}, 'P%d C gate' % _n, 'slow switch-on: the 3.3 V line does not dip')
    _add('R%d' % (_r + 3), '1k', 'R', {1: p + 'ANG', 2: p + 'ADC'}, 'P%d R angle 1k' % _n)
    _add('C%d' % (_c + 1), '100nF', 'C', {1: p + 'ADC', 2: 'GND'}, 'P%d C angle 100n' % _n)
    _add('R%d' % (_r + 4), '220', 'R', {1: p + 'IN1', 2: p + 'IN1_E'}, 'P%d R IN1 220' % _n)
    _add('R%d' % (_r + 5), '220', 'R', {1: p + 'IN2', 2: p + 'IN2_E'}, 'P%d R IN2 220' % _n)
    _add('C%d' % (_c + 2), '10nF', 'C', {1: p + 'IN1', 2: 'GND'}, 'P%d C IN1 10n' % _n, 'static')
    _add('C%d' % (_c + 3), '10nF', 'C', {1: p + 'IN2', 2: 'GND'}, 'P%d C IN2 10n' % _n, 'static')
    _add('C%d' % (_c + 4), '100nF', 'C', {1: p + 'EN', 2: 'GND'}, 'P%d C EN 100n' % _n, 'static')
_add('W1', 'wire link (3 blinds only)', 'LINK', {1: 'VBAT', 2: 'VBAT_T'}, STUDY.LINKS[0], 'battery line to the end section: leave out for one blind')
_add('W2', 'wire link (3 blinds only)', 'LINK', {1: '+3V3', 2: '+3V3_T'}, STUDY.LINKS[1], '3.3 V to the end section: leave out for one blind')
for _k in range(6):
    _add('H%d' % (_k + 1), 'M3', 'HOLE', {}, note='corner screw hole' if _k < 4 else 'corner screw hole, end section')

BY_REF = {p['ref']: p for p in PARTS}

# ------------------------------------------------------------------------------------------------ places
# Parts that meet the box: (x, y, rotation) of the KiCad footprint's origin, worked out from the study's numbers.
_px = C['pcb_x']
_cell_x = C['bat_y'] - C['pcb_y']                       # the cell's axis, across the board
_pin1_y = C['esp_by'] + C['esp_l'] / 2 + 4.5 * 2.54     # ESP pin 1 (its USB end) is toward end B


def _jack(n):
    """An RJ12 jack: footprint origin at pin 1, body center 3.18 across from it, front 16.77 from it."""
    bx = C['rj_bx'][n - 1]
    if n == 1:
        return (bx + 3.18, C['rj_recess'] - _px + C['rj_d'], 180)
    return (bx - 3.18, C['L'] - C['rj_recess'] - _px - C['rj_d'], 0)


FIXED = {
    'J1': (C['esp_rows'][0], _pin1_y, 180), 'J2': (C['esp_rows'][1], _pin1_y, 180),
    # PJ-007: our footprint's origin is the center of its face
    'J4': (C['sol'][0], C['sol_in'] - _px, 0),
    # PTS645: origin at pin 1, pins 4.5 apart, the actuator's tip 3.85 in front of them
    'SW1': (C['btn'][0] - 2.25, C['btn_tip'] - _px + C['btn_reach'], 0),
    # the contacts: our footprints' origin is on the plate's line, at the cell's axis; the base points away from the cell
    'BT2': (_cell_x, C['ct_by0'], 0), 'BT1': (_cell_x, C['ct_by0'] + C['ct_span'], 180),
    'J6': _jack(1), 'J7': _jack(2), 'J8': _jack(3),
}
for _k, (_hx, _hy) in enumerate(STUDY.board_holes(C)):
    FIXED['H%d' % (_k + 1)] = (_hx, _hy, 0)

# Small parts: the middle of the study's footprint. Turn: degrees added to the part's lying direction, to bring the
# right pad to the right side for the copper.
TURN = {'J9': -90, 'J10': 90}       # a pin header's footprint runs down the screen; the resistors' run across


def study_places():
    """{ref: (x center, y center, 'x' or 'y' = the way the part's long side runs)} for every small part."""
    rects = {c[0]: c for c in STUDY.comps(C)}
    out = {}
    for p in PARTS:
        if p['study']:
            _, x0, x1, y0, y1, _, _ = rects[p['study']]
            out[p['ref']] = ((x0 + x1) / 2, (y0 + y1) / 2, 'x' if x1 - x0 > y1 - y0 else 'y')
    return out


def outline():
    """The board's edge as straight runs and corner arcs: [('line', (x0, y0), (x1, y1)) | ('arc', center, r, start
    angle, end angle)], clockwise on the screen. Corners rounded as in the study; the cell's notch is square."""
    w, body, ln, r = C['pcb_w'], C['pcb_body'], C['main_len'], C['pcb_r']
    n0, n1 = C['notch']
    k0, k1, kl = C['neck']
    end = C['pcb_len']
    t0 = ln + kl
    pts = [('c', 0, 0), ('c', w, 0), ('p', w, n0), ('p', body, n0), ('p', body, n1), ('p', w, n1), ('c', w, ln),
           ('p', k1, ln), ('p', k1, t0), ('c', w, t0), ('c', w, end), ('c', 0, end), ('c', 0, t0), ('p', k0, t0),
           ('p', k0, ln), ('c', 0, ln)]
    out, ends = [], []
    n = len(pts)
    for i, (kind, x, y) in enumerate(pts):
        if kind == 'p':
            ends.append(((x, y), (x, y), None))
            continue
        (_, xa, ya), (_, xb, yb) = pts[i - 1], pts[(i + 1) % n]
        da = ((xa - x) / (abs(xa - x) + abs(ya - y)), (ya - y) / (abs(xa - x) + abs(ya - y)))
        db = ((xb - x) / (abs(xb - x) + abs(yb - y)), (yb - y) / (abs(xb - x) + abs(yb - y)))
        ends.append(((x + da[0] * r, y + da[1] * r), (x + db[0] * r, y + db[1] * r), (x + (da[0] + db[0]) * r, y + (da[1] + db[1]) * r)))
    for i, (a_in, a_out, center) in enumerate(ends):
        if center:
            out.append(('arc', center, r, a_in, a_out))
        out.append(('line', a_out, ends[(i + 1) % n][0]))
    return out


def outline_polygon(step=15):
    """The same edge as a closed list of points (arcs cut into short chords): for the router and the tests."""
    import math
    pts = []
    for seg in outline():
        if seg[0] == 'line':
            pts.append(seg[1])
        else:
            _, (cx, cy), r, a, b = seg
            a0, a1 = math.atan2(a[1] - cy, a[0] - cx), math.atan2(b[1] - cy, b[0] - cx)
            d = (a1 - a0 + math.pi) % (2 * math.pi) - math.pi
            m = max(2, int(abs(math.degrees(d)) / step))
            pts += [(cx + r * math.cos(a0 + d * k / m), cy + r * math.sin(a0 + d * k / m)) for k in range(m)]
    return pts


def nets():
    out = {}
    for p in PARTS:
        for pad, net in p['pads'].items():
            if net:
                out.setdefault(net, []).append((p['ref'], pad))
    return out


def problems():
    """What is wrong with the list itself, without KiCad: an empty list means it can be drawn."""
    bad = []
    refs = [p['ref'] for p in PARTS]
    bad += ['%s is listed twice' % r for r in sorted(set(r for r in refs if refs.count(r) > 1))]
    for net, conns in sorted(nets().items()):
        if len(conns) < 2:
            bad.append('net %s has one pad only (%s.%s)' % (net, conns[0][0], conns[0][1]))
    names = [c[0] for c in STUDY.comps(C)]
    used = [p['study'] for p in PARTS if p['study']]
    bad += ['the study has no part named %r' % u for u in used if u not in names]
    bad += ['the study\'s part %r is not in the list' % n for n in names if n not in used]
    bad += ['%s has no place' % p['ref'] for p in PARTS if not p['study'] and p['ref'] not in FIXED]
    return bad


def check(path=V2.CONFIG_H):
    """Mismatches between the firmware's port and cell pins (config.h, read only) and ESP_NET. The charge pin is
    new in v3 and is not in the firmware yet."""
    import re
    with open(path) as f:
        src = f.read()
    gpio = {net: int(pin[4:]) for pin, net in ESP_NET.items() if pin.startswith('GPIO')}
    want = {'P_IN1': 'P%d_IN1_E', 'P_IN2': 'P%d_IN2_E', 'P_EN': 'P%d_EN_E', 'P_ANG': 'P%d_ADC', 'PIN_VBAT': 'VDIV',
            'PIN_VIN': 'DC_SENSE'}
    bad = []
    for name, net in want.items():
        m = re.search(r'\b%s(?:\[\w*\])?\s*=\s*(\{[^}]*\}|\d+)' % name, src)
        if not m:
            bad.append('%s: not found in config.h' % name)
            continue
        fw = [int(v) for v in re.findall(r'\d+', m.group(1))]
        board = [gpio.get(net % k) for k in (1, 2, 3)] if '%d' in net else [gpio.get(net)]
        if fw != board:
            bad.append('%s: config.h %s, netlist %s' % (name, fw, board))
    return bad


if __name__ == '__main__':
    if '--check' in sys.argv:
        bad = check() + problems()
        print('\n'.join(bad) or 'ESP pins match config.h; the list is whole')
        sys.exit(1 if bad else 0)
    for net, conns in sorted(nets().items()):
        print('%-10s %s' % (net, ' '.join('%s.%s' % c for c in conns)))
