"""Fit study for the controller PCB v3 (docs/pcb-v3-concept.md): the board with every part on it, the cell, its contacts
and the box, before the board is drawn in KiCad. Not a print file yet: the board here is a mock-up (its outline and a
body for every part at a place that can be routed), not a KiCad export.

Layout, end A to end B:
  * End A wall, from the room side: corner post, port 1's RJ12 jack, the DC jack (a 5 V charger or the solar
    panels: one jack for both), the reset button behind a pin hole, corner post. The jacks hang over the board's
    edge and stop 0.1 inside the wall's outer face: flush, never proud.
  * The 18650 lies in the board's notch along the back wall, on two tray saddles, between a Keystone 596 button
    contact (+, fixed) and a Keystone 590 leaf contact (-, sprung) that stand on the board at the notch's ends.
    The cell sets the board's length.
  * Beside the cell, on the room side: the ESP32-C6 on sockets (small parts under it), then the ports' parts, the
    fuses, the 470 uF and the battery header.
  * The resistors and small capacitors are ordinary through-hole parts, at the size of KiCad's footprints for them;
    the resistors stand on end.
  * Ports 2 and 3 are whole on an end section joined by a 19 mm neck: jacks, fuses, switches and small parts. Two
    wire links on the main board feed it, so a sawn edge has no live copper. Their jacks come through end wall B. PORTS = 1 builds the short box for a board with the end section sawn off.
  * The box stands on four 2 mm foam pads (the blind's lift cords run under it), so its floor is 2 mm above the
    rail's. The rod's groove is where the v2.2 box has it flat on the rail's floor, measured from the rail: same
    center, floor height, radius. So on its pads this box keeps 1.8 mm under the rod's corners; v2.2 on its pads does not.

Two printed parts. The housing is the main one: the top with the rod's groove and all four walls. The board goes
into it parts-first, so it carries everything that takes load: the four corner posts with the screws' inserts, the
upper half of the cell's cradle, and solid plastic behind both cell contacts. The floor tray is shallow: the floor, a
rim up to the jacks' sills with a tongue the housing sits over, a boss under each screw, the lower half of the
cradle. Every jack's opening is a notch in the housing's wall that the tray's rim closes, so nothing slides. Four
M3 screws come up through the tray's corners, under the foam pads. (In the code the housing is the 'Lid' group and
the floor tray the 'Tray' group.)

The contacts are made for a cell that rests on the board. Here the cell hangs through the board, so each contact's
center leg (on the plate's line, right under the cell's end) is clipped off and the notch starts just behind the
plate; the two outer legs, 3.0 behind the plate, hold it. To be proven with sample parts before the layout.

Coordinates (mm): X along the rail from end A's outer face, Y across (-Y room side), Z up from the rail floor.
Board coordinates (bx across from the room-side edge, by along from the end A edge): X = by + pcb_x, Y = bx + pcb_y.

  python3 hardware/mechanical/fusion/fusion.py exec tools/fusion_controller_v3.py --timeout 1800
"""

import importlib.util
import math
import os

_spec = importlib.util.spec_from_file_location('fits', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'fits.py'))
FIT = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(FIT)

PORTS = 3          # 3 = the full board; 1 = the end section sawn off (short box)


def params(ports=PORTS):
    c = dict(
        ports=ports,
        # four stick-on foam pads under the floor (hardware/BOM.md): dia 10, 2 thick, their centers this far in
        pad_d=10.0, pad_t=2.0, pad_in=(5.5, 9.5),
        # the v2.2 box's section: width, height, walls (Controller.py). The floor is one pad above the rail's floor, and
        # the top bevel is 3.5 (v2.2: 3.0) so the box, 2 mm higher on its pads, still tilts in past the rail's lips
        room_out=-27.4, back_in=22.4, height=23.0, wall=2.0, floor=1.2, lid=2.0, end_t=1.6, corner_r=4.0,
        bevel_bot=2.6, bevel_top=3.5, bevel_fill=1.8, lid_fill=2.0, lip_t=1.2, lip_h=1.5,
        # rod groove: the v2.2 box's as it is flat on the rail's floor, from the rail's floor: r 5, its floor 1.8 under the
        # rod's corners (on its pads this box keeps that; v2.2 on its pads does not), channel 1.1
        groove_r=5.0, groove_floor=FIT.ROD_Z - FIT.ROD_CORNER_R - 1.8, groove_t=1.1,
        # board: 2.4 above the floor (RJ12 tails), 1.6 thick, 47 wide, 0.3 off each end wall, corners rounded 2.0
        pcb_gap=2.4, pcb_t=1.6, pcb_y=-25.0, pcb_w=47.0, pcb_body=27.0, pcb_r=2.0, end_gap=0.3,
        # at end B the gap is 1.8: the board is lowered flat, 1.5 toward end B, then slid home into end wall A's openings
        end_gap_b=0.3,
        neck=(14.0, 33.0, 3.0),       # the neck: bx from, to; length
        tab_len=31.6,                 # the end section: a 6 mm strip of small parts, then the two jacks
        # RJ12 Amphenol 87180-066LF: 13.25 W x 11.5 H, 16.77 deep; its front 0.1 inside the wall's outer face
        # (flush to the eye, and never proud whatever the parts' tolerances)
        rj_w=13.25, rj_h=11.5, rj_d=16.77, rj_back=1.23, rj_recess=0.1, rj_bx=(13.5, 13.5, 33.5), rj_mouth_w=9.65, rj_mouth=(1.73, 8.50),
        jack_clear=0.2, jack_clear_top=0.25, jack_clear_bot=0.15, rj_tail=2.1,
        # every opening is tight for its outer 0.8 mm (two lines of a 0.4 nozzle) and 0.5 wider behind that, inside the
        # wall: it looks tight, and a part a little out of square still goes in
        win_lip=0.8, win_flare=0.5,
        # DC jack (a 5 V charger or the solar panels) Same Sky PJ-007 (3.5 x 1.35 plug): 5.0 wide, 11.1 long, 7.4 high (its rear 3.7 is 5.5 high),
        # barrel axis 4.7 above the board, pins 6.0 / 8.3 / 10.9 behind its face (the 8.3 one 2.8 off the axis); its face
        # 0.1 inside the wall's face. Its size is +-0.2, so its window is 0.25 clear
        sol=(29.2, 5.0, 11.1, 7.4), sol_axis=4.7, sol_in=0.1, sol_clear=0.25,
        # reset button C&K PTS645VL39 (right-angle): actuator dia 3.5, its tip 3.85 in front of the front leads and
        # 4.05 above the board; body 4.2 deep behind the leads, 7.5 wide (8.5 over its frame legs), 7.3 high. It is all
        # inside the box: its tip stops 0.3 behind the wall, and a dia 2.2 hole lets a pin or a paper clip reach it
        btn=(35.95, 7.5, 4.2, 7.3), btn_frame=8.5, btn_axis=4.05, btn_d=3.5, btn_reach=3.85, btn_gap=0.3, btn_hole_r=1.1,
        # ESP32-C6 SuperMini (26 x 18 taken; to measure) on 8.59 sockets + 2.5 spacers; rows 15.24 apart, on the
        # room side clear of the groove's channel; its USB-C faces end B, with a clear corridor for a cable (lid off)
        esp_l=26.0, esp_w=18.0, esp_t=1.0, esp_by=20.0, sock_h=8.59, spacer=2.5, esp_tip=1.9, esp_rows=(2.2, 17.44),
        esp_plug=(12.4, 6.5, 26.0),   # a USB-C plug's overmold: width, height, length (the cable bends up: the lid is off)
        # 18650 in the notch, where it lies in the v2.2 box. This box takes protected button-top cells of 68 to 70 mm
        bat_d=19.0, bat_l=69.0, bat_lmin=68.0, bat_lmax=70.0, bat_up=0.5,
        # the cell's tray: a trough under the whole cell and a matching one in the lid, with + and - sunk into its floor
        cradle_t=1.5, cradle_y0=2.6, cradle_lid_y0=4.6, cradle_end=1.0, cradle_low=4.0, mark=7.0, mark_w=1.6,
        # Keystone 596 (+ button) and 590 (- leaf), catalog M65 p11 and p35. Both: plate 9.1 wide x 11.4 high on the "L"
        # line, base 6.3 deep behind it, a center leg on the L line (clipped off here) and two legs 3.0 behind it, 8.9
        # apart, in dia 1.3 holes. 596: button dia 6.4, center 7.0 above the board, about 0.2 proud of the plate.
        # 590: leaf 5.1 wide, 4.1 free reach, its contact bend about 6.2 above the board free and 5.0 fully pressed
        # (scaled from the drawing); its top fold stands about 12.5 high. L = cell + 2.3 (p35: AA 50.3 -> 52.6)
        ct_w=9.1, ct_h=11.4, ct_fold=12.5, ct_base=6.3, ct_t=0.3, ct_leg_back=3.0, ct_leg_span=8.9,
        ct_btn_d=6.4, ct_btn_z=7.0, ct_btn_proud=0.2, leaf_w=5.1, leaf_reach=4.1, leaf_z=(6.2, 5.0), ct_l_extra=2.3, ct_by0=15.5,
        # ct_by0: the - contact's line. In front of it: the DC jack (9.9 deep on the board) and the one-jack input parts
        ct_edge=0.5,                  # the notch starts this far behind each plate (the cell's end must not meet the board)
        # four screws, one in each corner, under the foam pads: M3 from below through the floor tray and the board
        # into an insert in a post that is part of the housing's corner. (bx from the side, by from the end)
        boss_d=7.0, post_d=7.0, screw_l=10.0, post_in=(3.3, 3.6), end_post=7.2,
        # fuses standing, through-hole (Bourns says not to hand-solder its surface-mount ones). Per port a Bourns
        # MF-R110 (1.1 A, 30 V): 3.0 thick, 8.9 wide, 14.0 high at most. For the cell a Bourns MF-RG400 (4 A, 16 V,
        # 2.8 A at 60 C): 9.9 wide, 3.0 thick, 12.8 high at most
        fuse=(3.0, 8.9, 14.0), fuse_cell=(10.5, 3.6, 12.8),
        # the charge light shines through the roof: a tube hangs from the roof down over the 3 mm light (bore 3.6, wall
        # 0.7, its mouth 4.5 above the board and widened by 0.5 to lead the light in), and the roof over the bore is
        # left 0.4 thick (two layers, the first ones on the bed: the housing is printed top-down). No hole outside
        light_bore=3.6, light_wall=0.7, light_skin=0.4, light_low=4.5, light_lead=0.5,
    )
    c['floor_z'] = c['pad_t']
    c['top'] = c['floor_z'] + c['height']
    c['iw_lo'] = c['room_out'] + c['wall']
    c['iw_hi'] = c['back_in']
    c['out_hi'] = c['back_in'] + c['wall']
    c['groove_y'] = (c['room_out'] + c['out_hi']) / 2
    c['g_zc'] = c['groove_floor'] + c['groove_r']
    c['fz'] = c['floor_z'] + c['floor']
    c['zl'] = c['top'] - c['lid']
    c['zb'] = c['fz'] + c['pcb_gap']
    c['zt'] = c['zb'] + c['pcb_t']
    c['zj'] = c['zt'] + c['rj_h'] + c['jack_clear_top']      # the top of a jack's opening
    c['zs'] = c['zt'] - c['jack_clear_bot']                  # where floor tray and housing meet: the jacks' sills
    c['pcb_x'] = c['end_t'] + c['end_gap']
    c['ct_span'] = c['bat_l'] + c['ct_l_extra']
    c['ct_x'] = (c['pcb_x'] + c['ct_by0'], c['pcb_x'] + c['ct_by0'] + c['ct_span'])      # the two contacts' L lines
    c['notch'] = (c['ct_by0'] - c['ct_edge'], c['ct_by0'] + c['ct_span'] + c['ct_edge'])
    c['main_len'] = c['ct_by0'] + c['ct_span'] + c['ct_base'] + c['end_post']            # the cell, then the corner posts' room
    c['pcb_len'] = c['main_len'] + (c['neck'][2] + c['tab_len'] if ports > 1 else 0.0)
    c['L'] = c['pcb_x'] + c['pcb_len'] + c['end_gap_b'] + c['end_t']
    c['ia'], c['in_b'] = c['end_t'], c['L'] - c['end_t']
    c['bat_y'] = c['iw_hi'] - 0.3 - c['bat_d'] / 2
    c['bat_zc'] = c['fz'] + c['bat_up'] + c['bat_d'] / 2
    c['bat_x1'] = c['ct_x'][1] - c['ct_t'] / 2 - c['ct_btn_proud']       # the cell's + end rests on the button, at end B
    c['bat_x0'] = c['bat_x1'] - c['bat_l']
    c['btn_tip'] = c['end_t'] + c['btn_gap']
    c['esp_bx'] = sum(c['esp_rows']) / 2
    c['esp_z0'] = c['zt'] + c['sock_h'] + c['spacer']
    # screw holes (bx, by): one line down the middle, under the rod's groove (the pads take the corners). Three on the
    # main board; the end section has its own, between its jacks, so a cord pushed in there does not lever on the neck
    px_, py_ = c['post_in']
    w_, m_ = c['pcb_w'], c['main_len']
    # screw holes (bx, by) in the main board's four corners; the end section has two more in its end corners. The
    # long box is screwed at end A and at the end section's end; the main board's end B holes are then left empty
    c['holes'] = ((px_, py_), (w_ - px_, py_), (px_, m_ - py_), (w_ - px_, m_ - py_))
    c['holes_tab'] = ((px_, c['pcb_len'] - py_), (w_ - px_, c['pcb_len'] - py_))
    return c


C = params()


def K(bx_, by_, c=None):
    """Board (bx, by) -> box (X, Y)."""
    c = c or C
    return by_ + c['pcb_x'], bx_ + c['pcb_y']


def z_under(y, off, c=None):
    """Lower edge of the groove (off 0) or of the channel under it (off = groove_t) at box Y = y; inf outside it."""
    c = c or C
    R, d = c['groove_r'] + off, abs(y - c['groove_y'])
    if d > R:
        return float('inf')
    return c['g_zc'] - math.sqrt(R * R - d * d)


def holes(c=None):
    """The screws' places (X, Y): the four corners of the box."""
    c = c or C
    hs = list(c['holes']) if c['ports'] == 1 else list(c['holes'][:2]) + list(c['holes_tab'])
    return [K(*h, c=c) for h in hs]


def board_holes(c=None):
    """Every hole drilled in the board (bx, by): the long board keeps the main board's end B holes, empty."""
    c = c or C
    return list(c['holes']) + (list(c['holes_tab']) if c['ports'] > 1 else [])


def jacks(c=None):
    """[(port, y center, x front, x back, +1 toward end B / -1 toward end A)]. The body is rj_d from its front to its
    pin 1 row and rj_back more behind that row (18.0 mm in all, Amphenol's drawing C-BMJ-0082)."""
    c = c or C
    deep = c['rj_d'] + c['rj_back']
    out = [(1, K(c['rj_bx'][0], 0, c)[1], c['rj_recess'], c['rj_recess'] + deep, -1)]
    if c['ports'] > 1:
        for p in (2, 3):
            out.append((p, K(c['rj_bx'][p - 1], 0, c)[1], c['L'] - c['rj_recess'], c['L'] - c['rj_recess'] - deep, 1))
    return out


def pads(c=None):
    """Centers (X, Y) of the four foam pads under the floor."""
    c = c or C
    ex, ey = c['pad_in']
    return [(x, y) for x in (ex, c['L'] - ex) for y in (c['room_out'] + ey, c['out_hi'] - ey)]


def leaf_squeeze(cell_len, c=None):
    """How far a cell of this length presses the 590's leaf back (mm): the + end rests on the 596's button, at end B."""
    c = c or C
    free_tip = c['ct_x'][0] + c['ct_t'] / 2 + c['leaf_reach']
    return free_tip - (c['bat_x1'] - cell_len)


def light_tube(c=None):
    """The charge light's tube in the housing: (bx, by) of its axis (the light's center), its outer radius, and the
    height of its mouth above the board."""
    c = c or C
    _, x0, x1, y0, y1, _, _ = next(p for p in comps(c) if p[0] == 'Charge light')
    return (x0 + x1) / 2, (y0 + y1) / 2, c['light_bore'] / 2 + c['light_wall'], c['light_low']


def room_under_lid(y, c=None):
    """Height of the lid's underside (the groove's channel or the lid's corner fill, where lower) above the board's
    top at box Y = y."""
    c = c or C
    fill = min(y - c['iw_lo'], c['iw_hi'] - y)             # the 45 deg fill in the lid's two long top corners
    z = min(c['zl'], z_under(y, c['groove_t'], c), c['zl'] - c['lid_fill'] + max(fill, 0.0))
    return z - c['zt']


# ---------------------------------------------------------------------------------------------- the parts on the board
# Footprints are courtyards, the sizes of KiCad's own footprints for these parts: the part with its solder pads. Two
# courtyards may touch. The resistors and small capacitors are ordinary through-hole parts, as in any maker's kit;
# the resistors stand on end to save room.
RV = (3.1, 5.2, 9.5)          # a 1/4 W resistor standing: legs 2.54 apart, body dia 2.5 x 6.3 upright, the other leg bent over
CK = (3.1, 7.2, 7.0)          # a kit ceramic capacitor: legs 5.08 apart, body 5 x 2.5, 6 high
CB = (4.1, 7.6, 8.5)          # a 10 or 22 uF ceramic capacitor with legs 5.08 apart, body 7 x 3.5
LED3 = (4.6, 5.0, 6.0)        # a 3 mm light
SOT23 = (3.6, 4.4, 1.3)       # SOT-23, SOT-23-5 and -6 with their legs' pads (these chips are not made with long legs)
PR02 = (4.2, 17.2, 3.9)       # Vishay PR02 2 W: body dia 3.9 x 10 (12 over its caps), legs 15 apart
SOIC8 = (5.4, 7.6, 1.8)        # SOIC-8 with its legs' pads
TO92 = (4.9, 5.6, 6.0)        # TO-92, legs in a line
DV = (3.3, 5.6, 9.0)          # a 1N5819 standing


def _p(name, bx0, by0, size=RV, along='y', shape='stand'):
    """A part whose long side runs along the board ('y') or across it ('x')."""
    s, l, h = size
    return (name, bx0, bx0 + (s if along == 'y' else l), by0, by0 + (l if along == 'y' else s), h, shape)


def _port_block(n, bx0, by0, across=False):
    """A port's power parts: the 6.8 ohm 2 W resistor lying, the switch, two standing resistors and two capacitors.
    Along the board it is 11.1 x 17.2 (port 1, beside the ESP); across it, 17.2 x 11.1 (ports 2 and 3, on the end
    section)."""
    nm = 'P%d ' % n
    if across:
        return [_p(nm + 'R 6.8R 2W', bx0, by0, PR02, 'x', 'axial'), _p(nm + 'switch AO3401A', bx0, by0 + 4.3, SOT23, 'x', 'chip'),
                _p(nm + 'R gate', bx0 + 5.4, by0 + 4.3, along='x'), _p(nm + 'R pull-up', bx0 + 10.6, by0 + 4.3, along='x'),
                _p(nm + 'C gate', bx0, by0 + 8.0, CK, 'x', 'cap'), _p(nm + 'C angle 100n', bx0 + 7.3, by0 + 8.0, CK, 'x', 'cap')]
    return [_p(nm + 'R 6.8R 2W', bx0, by0, PR02, shape='axial'), _p(nm + 'switch AO3401A', bx0 + 4.3, by0, SOT23, shape='chip'),
            _p(nm + 'R gate', bx0 + 4.3, by0 + 5.4), _p(nm + 'R pull-up', bx0 + 4.3, by0 + 10.6),
            _p(nm + 'C gate', bx0 + 8.0, by0, CK, shape='cap'), _p(nm + 'C angle 100n', bx0 + 8.0, by0 + 7.2, CK, shape='cap')]


JACK_C = ['C IN1 10n', 'C IN2 10n', 'C EN 100n']        # a port's static capacitors: right behind its jack
JACK_R = ['R IN1 220', 'R IN2 220', 'R angle 1k']       # and its series resistors
JACK_SIDE = JACK_C + JACK_R
ROW = 3.1                                               # one row of standing parts
LINKS = ['W battery to end section', 'W 3V3 to end section']    # wire links, fitted only when the end section is kept


def comps(c=None):
    """Every small part on the board: (name, bx0, bx1, by0, by1, height, shape). Connectors, the ESP, the contacts and
    the cell are built in build() from their own numbers; their footprints are in keepouts().

    Everything ports 2 and 3 need is on the end section, so a board with that section sawn off has no empty places:
    it is left off the one-port board here. The two wire links that feed the end section are on the main board; left
    out, no live copper reaches the sawn edge."""
    c = c or C
    out = []
    e0, e1 = c['esp_by'], c['esp_by'] + c['esp_l']
    ml = c['main_len']
    # --- behind port 1's jack and on between the ESP's two sockets (soldered before the sockets), in rows across:
    # port 1's static capacitors and series resistors first, a capacitor and a resistor to a row
    y = 16.5
    for k, (cn, rn) in enumerate(zip(JACK_C, JACK_R)):
        out += [_p('P1 %s' % cn, 3.7, y + ROW * k, CK, 'x', 'cap'), _p('P1 %s' % rn, 10.9, y + ROW * k, along='x')]
    # the charger with its parts, 4 mm from either socket, with room for a via beside its legs
    y += 3 * ROW
    out += [_p('U1 charger BQ21040', 3.8, y + 1.2, SOT23, shape='chip'),
            _p('C charger in 1u', 7.6, y + 0.1, CK, 'x', 'cap'), _p('C charger out 1u', 7.6, y + 0.1 + ROW, CK, 'x', 'cap'),
            _p('R ISET 1k', 3.7, y + 7.6, along='x'), _p('R TS 1.0k', 8.9, y + 7.6, along='x'),
            _p('R TS 237k', 3.7, y + 7.6 + ROW, along='x'), _p('R charge light', 8.9, y + 7.6 + ROW, along='x')]
    # the rest of the room between the sockets is left for the tracks from the ESP's pins
    out.append(_p('C EN', 3.7, y + 7.6 + 2 * ROW + 0.3, CK, 'x', 'cap'))     # the regulator's on/off capacitor
    # --- one jack for a 5 V charger or the panels (docs/pcb-v3-concept.md, decision 2). End A, from the room side:
    # port 1's jack, the DC jack, the reset button, all between the two corner posts. Between the two jacks stand
    # the cut-off's TL431, the slow gate's capacitor, the guard's gate resistor and its zener; behind them the two
    # FETs in one SOIC-8; the regulator's TL431 beside the DC jack; then, beside the ESP at the cell's edge (the
    # 3 mm left beside the ESP's socket is where the tracks from its pins run), the eight resistors and the 2N3906
    out += [_p('U4 TL431 (off above 8.3 V)', 20.2, 0.6, TO92, shape='box'),
            _p('C gate slow 1u', 20.2, 6.3, CK, shape='cap'), _p('R guard gate', 23.4, 7.6),
            _p('Z guard gate 12V', 20.2, 13.6, along='x'),
            _p('Q4 input switches AO4805', 19.0, 16.8, SOIC8, 'x', 'chip'),
            _p('U3 TL431 (hold 5.9 V)', 26.9, 9.7, TO92, 'x', 'box')]
    y = 22.3
    names = ['R hold a', 'R hold b', 'R cut a', 'R cut b', 'R drive a', 'R drive b', 'R gate slow']
    out += [_p(nm, 21.5, y + ROW * k, along='x') for k, nm in enumerate(names)]
    y += ROW * len(names) + 0.1
    out += [_p('Q5 2N3906', 21.6, y, TO92, shape='box'), _p('R pass gate', 21.5, y + 5.7, along='x')]
    # --- past the ESP: port 1's fuse standing at the room-side edge, and its power parts
    ft, fl, fh = c['fuse']
    out.append(('P1 fuse MF-R110', 0.4, 0.4 + ft, e1 + 1.0, e1 + 1.0 + fl, fh, 'box'))
    out += _port_block(1, 3.8, e1 + 0.6)
    # the two sense dividers, clear of the screw's post
    names = [('R DC sense a', RV), ('R DC sense b', RV), ('R cell sense 1M a', RV), ('R cell sense 1M b', RV)]
    out += [_p(nm, 15.2, e1 + 3.7 + ROW * k, along='x') for k, (nm, _) in enumerate(names)]
    out += [_p('C DC sense 100n', 15.2, e1 + 16.2, CK, shape='cap'), _p('C cell sense 100n', 15.2, e1 + 23.5, CK, shape='cap')]
    # --- the battery line: backwards-cell diode along the cell's edge; then the header for a cell with a lead, the
    # charge light, the fuse and the 470 uF (the tall ones clear of a cable in the ESP's own USB)
    cl, ct_, ch = c['fuse_cell']
    # the cell guard, at the cell's edge: three AO3401A one above the other, the 2N3904 that works their gates, then
    # its three resistors, the wake resistor and the battery line's small clamp diode
    out += [_p('Q%d cell guard AO3401A' % (6 + k), 21.6, e1 + 7.0 + 3.8 * k, SOT23, 'x', 'chip') for k in range(3)]
    out += [_p('Q9 cell guard 2N3904', 21.0, e1 + 18.5, TO92, 'x', 'box')]
    out += [_p(nm, 15.2, e1 + 31.0 + ROW * k, along='x') for k, nm in enumerate(
        ('R cell guard pull-up', 'R cell guard base', 'R cell guard base to ground', 'R cell wake'))]
    out += [_p('D battery line clamp BAT43', 15.2, e1 + 31.0 + ROW * 4, DV, 'x', 'stand'),
            ('Temperature sensor NTC', 24.5, 26.6, e1 + 23.7, e1 + 28.3, 6.0, 'box'),  # its bead is bent over to touch the cell
            ('JST-XH header', 0.6, 9.1, e1 + 18.2, e1 + 25.1, 7.0, 'box'),             # its plug stands 10 high
            _p('Charge light', 9.4, e1 + 18.2, LED3, 'x', 'led'), _p('R bleed', 9.4, e1 + 23.0, along='x'),
            ('C 470uF', 0.5, 9.1, e1 + 26.8, e1 + 35.4, 11.5, 'radial'),
            ('F cell fuse MF-RG400', 9.3, 9.3 + ct_, e1 + 26.8, e1 + 26.8 + cl, ch, 'box'),
            # the regulator with its two capacitors and its on/off resistor, at end B's room-side corner
            _p('U2 regulator RT9080', 1.5, e1 + 38.0, SOT23, shape='chip'),
            _p('C 10u (regulator in)', 7.0, e1 + 37.8, CB, 'x', 'cap'), _p('C 22u (regulator out)', 7.0, e1 + 42.0, CB, 'x', 'cap'),
            _p('R EN pull-up', 7.0, e1 + 46.2, along='x')]
    # --- a row of five test holes at the cell's edge
    # and four spare holes at end B. Both rows are at the ESP sockets' 2.54 mm pitch and are left empty; each has the
    # room of a JST XH header (5.8 wide) and of a socket strip or pin header (8.6 high) or the XH's plug (10 high), so any of those can be
    # soldered in later, or just a wire
    # the charger input's 220 uF stands in the room-side corner at end A (the roof is highest there); the charge
    # line's pull-up beside port 1's fuse
    out += [('C charger in 220uF', 0.3, 6.8, 7.6, 14.1, 11.5, 'radial'),
            _p('R charge line pull-up', 0.5, e1 + 10.6),
            ('Test holes (5)', 20.4, 26.2, e1 + 28.4, e1 + 43.3, 10.0, 'box'),
            ('Spare holes (4)', 18.2, 30.6, ml - 7.3, ml - 1.5, 10.0, 'box')]
    if c['ports'] > 1:
        # --- the two wire links to the end section, at the main board's end
        out += [_p(LINKS[0], 7.3, ml - 3.5, along='x'), _p(LINKS[1], 12.7, ml - 3.5, along='x')]
        # --- the end section: ports 2 and 3 complete. Fuses standing at the two outer edges (clear of the groove),
        # each port's power parts across the board, then its static capacitors in one row behind the jacks and its
        # series resistors between the jacks, round the screw's post
        t0 = ml + c['neck'][2]
        d = 11.4
        for n, fx, b0, k0, res in ((2, 0.6, 4.0, 0, [(21.9, 0.5, 'y'), (20.9, d + 3.8, 'x'), (20.9, d + 3.8 + ROW, 'x')]),
                                   (3, 43.4, 25.8, 3, [(21.9, 5.8, 'y'), (20.9, d + 3.8 + 2 * ROW, 'x'), (20.9, d + 3.8 + 3 * ROW, 'x')])):
            out.append(('P%d fuse MF-R110' % n, fx, fx + ft, t0 + 2.2, t0 + 2.2 + fl, fh, 'box'))
            out += _port_block(n, b0, t0 + 0.5, across=True)
            out += [_p('P%d %s' % (n, nm), 1.9 + 7.2 * (k0 + k), t0 + d + 0.6, CK, 'x', 'cap') for k, nm in enumerate(JACK_C)]
            out += [_p('P%d %s' % (n, nm), b0_, t0 + dy, along=al) for nm, (b0_, dy, al) in zip(JACK_R, res)]
    return out


def keepouts(c=None):
    """Footprints of the big parts and the lid's posts on the board: (name, bx0, bx1, by0, by1)."""
    c = c or C
    out = []
    px = c['pcb_x']
    for p, y, xf, xr, s in jacks(c):
        a, b = sorted((xf, xr))
        out.append(('RJ12 %d' % p, y - c['pcb_y'] - c['rj_w'] / 2, y - c['pcb_y'] + c['rj_w'] / 2, a - px, b - px))
    sx, sw, sl, sh = c['sol']
    f0 = c['sol_in'] - px
    out.append(('DC jack', sx - sw / 2, sx + sw / 2, f0, f0 + sl + 0.4))
    out.append(('DC jack pin 3', sx - 2.8 - 1.0, sx - 2.8 + 1.0, f0 + 8.3 - 1.0, f0 + 8.3 + 1.0))       # 2.8 off the axis, toward the room side
    b_, bw, bl, bh = c['btn']
    lead = c['btn_tip'] + c['btn_reach'] - px
    out.append(('Reset button', b_ - c['btn_frame'] / 2, b_ + c['btn_frame'] / 2, c['btn_tip'] - px, lead + bl + 1.0))
    yb = c['bat_y'] - c['pcb_y']
    e_ = c['ct_by0'] + c['ct_span']
    out.append(('Cell contact - (590)', yb - c['ct_w'] / 2, yb + c['ct_w'] / 2, c['ct_by0'] - c['ct_base'], c['ct_by0'] + 0.2))
    out.append(('Cell contact + (596)', yb - c['ct_w'] / 2, yb + c['ct_w'] / 2, e_ - 0.2, e_ + c['ct_base']))
    for r in c['esp_rows']:
        out.append(('ESP socket %.0f' % r, r - 1.27, r + 1.27, c['esp_by'] + 0.3, c['esp_by'] + c['esp_l'] - 0.3))
    hs = board_holes(c)
    for k, (hx, hy) in enumerate(hs):
        out.append(('Post %d' % (k + 1), hx - c['post_d'] / 2, hx + c['post_d'] / 2, hy - c['post_d'] / 2, hy + c['post_d'] / 2))
    return out


def on_board(bx0, bx1, by0, by1, c=None, edge=0.3):
    """True if the rectangle is on the board, `edge` clear of its outline."""
    c = c or C
    n0, n1 = c['notch']

    def inside(x, y):
        if 0 <= y <= c['main_len']:
            return 0 <= x <= (c['pcb_body'] if n0 < y < n1 else c['pcb_w'])
        if c['ports'] > 1 and y <= c['main_len'] + c['neck'][2]:
            return c['neck'][0] <= x <= c['neck'][1]
        return c['ports'] > 1 and y <= c['pcb_len'] and 0 <= x <= c['pcb_w']
    pts = [(x, y) for x in (bx0 - edge, (bx0 + bx1) / 2, bx1 + edge) for y in (by0 - edge, (by0 + by1) / 2, by1 + edge)]
    return all(inside(x, y) for x, y in pts)


def _hit(a, b, gap=0.0):
    """Do two footprints (name, bx0, bx1, by0, by1, ...) overlap? A lid post and a 470 uF are round."""
    ra, rb = a[0].startswith(('Post', 'C 470uF')), b[0].startswith(('Post', 'C 470uF'))
    if ra and not rb:
        a, b, ra, rb = b, a, rb, ra
    if rb:
        qx, qy, r = (b[1] + b[2]) / 2, (b[3] + b[4]) / 2, (b[2] - b[1]) / 2
        if ra:
            return math.hypot(qx - (a[1] + a[2]) / 2, qy - (a[3] + a[4]) / 2) < r + (a[2] - a[1]) / 2 + gap - 1e-9
        return math.hypot(qx - min(max(qx, a[1]), a[2]), qy - min(max(qy, a[3]), a[4])) < r + gap - 1e-9
    return a[1] < b[2] + gap - 1e-9 and a[2] > b[1] - gap + 1e-9 and a[3] < b[4] + gap - 1e-9 and a[4] > b[3] - gap + 1e-9


def layout_problems(c=None):
    """What is wrong with the parts' places, without Fusion: off the board, on top of each other, or too tall for the
    room above them. An empty list means the mock-up can be built."""
    c = c or C
    bad = []
    cs = comps(c)
    ks = keepouts(c)
    e0, e1 = c['esp_by'], c['esp_by'] + c['esp_l']
    er0, er1 = c['esp_bx'] - c['esp_w'] / 2, c['esp_bx'] + c['esp_w'] / 2
    pw, ph, pl = c['esp_plug']
    plug_low = c['esp_z0'] + c['esp_t'] + 1.6 - ph / 2 - c['zt']             # underside of a cable plugged into the ESP
    tube = light_tube(c)
    for i, a in enumerate(cs):
        nm, x0, x1, y0, y1, h, _ = a
        if not on_board(x0, x1, y0, y1, c):
            bad.append('%s is off the board' % nm)
        bad += ['%s overlaps %s' % (nm, b[0]) for b in cs[i + 1:] if _hit(a, b)]
        bad += ['%s is under %s' % (nm, k[0]) for k in ks if _hit(a, k)]
        room = min(room_under_lid(c['pcb_y'] + x, c) for x in (x0, (x0 + x1) / 2, x1)) - 0.5
        if x0 < er1 and x1 > er0 and y0 < e1 and y1 > e0:
            room = min(room, c['sock_h'] + c['spacer'] - 0.5)                 # under the ESP
        if x0 < c['esp_bx'] + pw / 2 + 0.2 and x1 > c['esp_bx'] - pw / 2 - 0.2 and e1 <= y1 and y0 < e1 + pl + 0.7:
            room = min(room, plug_low - 0.5)                                  # under a cable in the ESP's USB-C
        if h > room:
            bad.append('%s is %.1f high, room %.1f' % (nm, h, room))
        if nm != 'Charge light' and h > tube[3] - 0.5 and math.hypot(
                tube[0] - min(max(tube[0], x0), x1), tube[1] - min(max(tube[1], y0), y1)) < tube[2] - 1e-9:
            bad.append('%s is under the charge light\'s tube' % nm)
    for i, a in enumerate(ks):                                                # the big parts against each other
        for b in ks[i + 1:]:
            if a[0][:7] != b[0][:7] and _hit(a, b):
                bad.append('%s overlaps %s' % (a[0], b[0]))
    return bad


def facts(c=None):
    """The numbers the fit depends on, worked out without Fusion (also used by the tests)."""
    c = c or C
    zt, zl = c['zt'], c['zl']
    f = {}
    f['box'] = (round(c['L'], 1), round(c['out_hi'] - c['room_out'], 1), c['height'])
    f['board_len'] = round(c['pcb_len'], 1)
    f['parts_on_board'] = len(comps(c))
    f['floor_above_rail'] = c['floor_z']
    f['rod_corners_to_groove'] = round(FIT.ROD_Z - FIT.ROD_CORNER_R - c['groove_floor'], 2)
    f['cell_top_to_lid'] = round(zl - (c['bat_zc'] + c['bat_d'] / 2), 2)
    f['cell_to_groove_channel'] = round(
        math.hypot(c['bat_y'] - c['groove_y'], c['bat_zc'] - c['g_zc']) - c['bat_d'] / 2 - (c['groove_r'] + c['groove_t']), 2)
    f['cell_to_board_edge'] = round((c['bat_y'] - c['bat_d'] / 2) - (c['pcb_y'] + c['pcb_body']), 2)
    f['cell_axis_above_board'] = round(c['bat_zc'] - zt, 2)
    f['button_above_cell_axis'] = round(zt + c['ct_btn_z'] - c['bat_zc'], 2)
    f['leaf_above_cell_axis'] = tuple(round(zt + z - c['bat_zc'], 2) for z in c['leaf_z'])
    f['leaf_squeeze'] = {ln: round(leaf_squeeze(ln, c), 2) for ln in (c['bat_lmin'], c['bat_l'], c['bat_lmax'])}
    f['leaf_reach'] = c['leaf_reach']
    f['cell_ends_inside_notch'] = (round(c['bat_x1'] - c['bat_lmax'] - (c['pcb_x'] + c['notch'][0]), 2),
                                   round((c['pcb_x'] + c['notch'][1]) - c['bat_x1'], 2))
    f['contact_top_to_lid'] = round(room_under_lid(c['bat_y'], c) - c['ct_fold'], 2)
    f['contact_legs_to_floor'] = round(c['pcb_gap'] - (3.8 - c['pcb_t']), 2)              # the legs are 3.8 long
    f['lid_under_groove'] = c['groove_t']
    tip = c['sock_h'] + c['spacer'] + c['esp_t'] + c['esp_tip']
    f['esp_tips_to_lid'] = round(min(room_under_lid(K(r, 0, c)[1] + d, c) - tip for r in c['esp_rows'] for d in (-0.4, 0.4)), 2)
    f['jack_sill_to_seam'] = round(zt - c['zs'], 2)
    f['jack_top_to_opening'] = round(c['zj'] - (zt + c['rj_h']), 2)
    f['jack_to_groove_channel'] = round(min(z_under(y + s * c['rj_w'] / 2, c['groove_t'], c) - (zt + c['rj_h']) for _, y, _, _, _ in jacks(c) for s in (-1, 1)), 2)
    f['fronts_behind_wall_face'] = {'RJ12': c['rj_recess'], 'DC jack': c['sol_in'], 'button': c['btn_tip']}
    ys = {'jack 1': jacks(c)[0][1], 'button': K(c['btn'][0], 0, c)[1], 'DC jack': K(c['sol'][0], 0, c)[1]}
    hw = {'jack 1': c['rj_w'] / 2 + c['jack_clear'], 'button': c['btn_hole_r'], 'DC jack': c['sol'][1] / 2 + c['sol_clear']}
    order = sorted(ys, key=ys.get)
    f['end_a_webs'] = {'%s | %s' % (a, b): round(ys[b] - hw[b] - ys[a] - hw[a], 2) for a, b in zip(order, order[1:])}
    # the DC plug's room: between port 1's opening and the reset pin hole
    f['dc_plug_max_dia'] = round(2 * min(ys['DC jack'] - ys['jack 1'] - hw['jack 1'], ys['button'] - hw['button'] - ys['DC jack']) - 0.4, 1)
    f['groove'] = (c['groove_y'], round(c['groove_floor'], 2), c['groove_r'], c['groove_t'])
    # the charge light's tube: the roof left over it, the light's dome inside the tube, the gap round the dome (dia 3.0),
    # and the flat roof it needs (clear of the groove's channel and of the corner fill)
    lbx, lby, lr, low = light_tube(c)
    led_h = next(p for p in comps(c) if p[0] == 'Charge light')[5]
    ly = c['pcb_y'] + lbx
    f['light'] = {'skin': c['light_skin'], 'dome_inside_tube': round(led_h - low, 2), 'gap_round_dome': round((c['light_bore'] - 3.0) / 2, 2),
                  'tube_dia': round(2 * lr, 2), 'tube_len': round(zl - zt - low, 2),
                  'flat_roof': all(abs(room_under_lid(ly + d, c) - (zl - zt)) < 1e-9 for d in (-lr, 0.0, lr)),
                  'dome_to_skin': round(c['top'] - c['light_skin'] - zt - led_h, 2)}
    return f


def outline_pts(c=None):
    """The box's cross-section (Y, Z), with its four 45 deg bevels: for the tilt-in check."""
    c = c or C
    lo, hi, z0, z1, bb, bt = c['room_out'], c['out_hi'], c['floor_z'], c['top'], c['bevel_bot'], c['bevel_top']
    return [(lo + bb, z0), (hi - bb, z0), (hi, z0 + bb), (hi, z1 - bt), (hi - bt, z1), (lo + bt, z1), (lo, z1 - bt), (lo, z0 + bb)]


def tilt_pieces(c=None):
    """The box's cross-section and its pads' (taken as hard), centered on the rail: for Controller/tilt_in.py."""
    c = c or C
    m = c['groove_y']
    pcs = [[(y - m, z) for y, z in outline_pts(c)]]
    for y in sorted(set(p[1] for p in pads(c))):
        pcs.append([(y - m - c['pad_d'] / 2, 0.0), (y - m + c['pad_d'] / 2, 0.0), (y - m + c['pad_d'] / 2, c['pad_t'] + 0.1), (y - m - c['pad_d'] / 2, c['pad_t'] + 0.1)])
    return pcs


def build(bx, cyl, cone, uni, cut, rbox, obox, c=None):
    """{group: [(name, body)]}; the same helper functions as Controller.build."""
    c = c or C
    ilo, ihi, fz, zl, zb, zt, zs = c['iw_lo'], c['iw_hi'], c['fz'], c['zl'], c['zb'], c['zt'], c['zs']
    olo, ohi, L, ia, in_b = c['room_out'], c['out_hi'], c['L'], c['ia'], c['in_b']
    gy = c['groove_y']
    ri = c['corner_r'] - c['wall']
    out = {}
    F0 = c['floor_z'] + 0.3

    def slice_off(body, p, n):
        h = math.hypot(*n)
        ny, nz = n[0] / h, n[1] / h
        return cut(body, obox((L / 2, p[0] + ny * 20, p[1] + nz * 20), (1, 0, 0), (0, nz, -ny), L + 60, 120, 40))

    def groove(off, x0, x1):
        R, zc = c['groove_r'] + off, c['g_zc']
        return uni(cyl((x0, gy, zc), (x1, gy, zc), R), bx(x0, x1, gy - R, gy + R, zc, zc + 20))

    def beveled(body):
        for yw, s in ((olo, 1), (ohi, -1)):
            body = slice_off(body, (yw + s * c['bevel_bot'], c['floor_z']), (-s, -1))
            body = slice_off(body, (yw + s * c['bevel_top'], c['top']), (-s, 1))
        return body

    def stadium(x0, x1, y, zc, hw, hh):
        """A rounded slot along X: half width hw, half height hh, centered (y, zc)."""
        r = min(hw, hh)
        a = bx(x0, x1, y - hw + r, y + hw - r, zc - hh, zc + hh)
        for yy in (y - hw + r, y + hw - r):
            a = uni(a, cyl((x0, yy, zc), (x1, yy, zc), r))
        return a

    jw = c['rj_w'] / 2 + c['jack_clear']
    jz0 = zt - c['jack_clear_bot']
    wl, wf = c['win_lip'], c['win_flare']
    HOLES = holes(c)
    by, bc, rc = c['bat_y'], c['bat_zc'], c['bat_d'] / 2 + 0.2
    bat_xc = c['bat_x0'] + c['bat_l'] / 2
    cx0, cx1 = c['bat_x1'] - c['bat_lmax'] - 0.6, c['bat_x1'] + 0.3          # the cell's place, longest cell
    _, sy = K(c['sol'][0], 0, c)
    sw, sl, sh = c['sol'][1:]
    _, ry = K(c['btn'][0], 0, c)
    x0 = c['pcb_x']

    # ================================================================ the floor tray: the small printed part
    # A shallow tray: the floor, a rim up to the jacks' sills, a boss under the board at each corner screw, and the
    # lower half of the cell's cradle. The foam pads stick under its corners, over the screw heads.
    zj = c['zj']
    tray = cut(rbox(0, L, olo, ohi, c['floor_z'], zs, c['corner_r']), rbox(ia, in_b, ilo, ihi, fz, zs + 1, ri))
    w_ = c['bevel_fill']
    for yw, s in ((ilo, 1), (ihi, -1)):
        tray = uni(tray, slice_off(bx(ia - 0.01, in_b + 0.01, yw - s * 0.01, yw + s * w_, F0, fz + w_), (yw + s * w_, fz), (s, 1)))
    for hx, hy in HOLES:                                                   # bosses under the board at the screws
        tray = uni(tray, cyl((hx, hy, F0), (hx, hy, zb), c['boss_d'] / 2))
    for xa, xb in ((L * 0.35 - 3, L * 0.35 + 3), (L * 0.65 - 3, L * 0.65 + 3)):      # ledges under the board's room-side edge, between the screws
        tray = uni(tray, bx(xa, xb, ilo - 0.01, ilo + 1.4, F0, zb))
    # a tongue on the rim's inner half, 1.5 high: the housing's walls sit over it, so the seam stays closed and in line
    tg = c['lip_h']
    tongue = cut(rbox(0.8, L - 0.8, olo + 1.0, ohi - 1.0, zs - 0.01, zs + tg, c['corner_r'] - 1.0),
                 rbox(ia, in_b, ilo, ihi, zs - 1, zs + tg + 1, ri))
    sc = c['sol_clear']
    for p, y, xf, xr, s in jacks(c):                                       # open at each jack and at the DC jack
        xa, xb = (-1, ia + ri + 0.2) if s < 0 else (in_b - ri - 0.2, L + 1)
        tongue = cut(tongue, bx(xa, xb, y - jw - 0.3, y + jw + 0.3, zs - 0.005, zs + tg + 1))
    tongue = cut(tongue, bx(-1, ia + ri + 0.2, sy - sw / 2 - sc - 0.3, sy + sw / 2 + sc + 0.3, zs - 0.005, zs + tg + 1))
    tray = uni(tray, tongue)
    # the cell's cradle, lower half: a trough the whole length of the cell, up to 2 mm under its axis, with + and -
    # sunk into its floor and a button outline at the + end
    ytrim = c['cradle_y0'] + c['cradle_t']
    chz = math.sqrt(rc * rc - (by - ytrim) ** 2)
    ta, tb = cx0 + c['cradle_end'], cx1 - c['cradle_end']
    trough = cut(bx(ta, tb, c['cradle_y0'], ihi - 0.2, F0, bc - 2.0),
                 cyl((ta - 1, by, bc), (tb + 1, by, bc), rc),
                 bx(ta - 1, tb + 1, c['cradle_y0'] - 1, ytrim, bc - chz, bc + 1))
    m, mw, mz = c['mark'] / 2, c['mark_w'] / 2, fz - 0.3                  # 0.8 deep on the middle line; 0.9 of floor left
    xp, xm = tb - 9.0, ta + 10.0
    trough = cut(trough, bx(xp - m, xp + m, by - mw, by + mw, mz, bc), bx(xp - mw, xp + mw, by - m, by + m, mz, bc),
                 bx(xm - mw, xm + mw, by - m, by + m, mz, bc),
                 bx(tb - 2.6, tb + 1, by - 2.6, by + 2.6, mz, bc))
    tray = uni(tray, trough)
    for sx, sy_ in HOLES:                                                  # screws come up from below
        tray = cut(tray, cyl((sx, sy_, c['floor_z'] - 1), (sx, sy_, zb + 1), FIT.M3_R),
                   cone((sx, sy_, c['floor_z'] - 0.01), FIT.CSINK_CTRL_R, (sx, sy_, c['floor_z'] + FIT.CSINK_CTRL_H), FIT.CSINK_CTRL_R_TOP))
    tray = beveled(tray)
    out['outline'] = beveled(rbox(0, L, olo, ohi, c['floor_z'], c['top'], c['corner_r']))
    out['Tray'] = [('Floor tray', tray)]

    # ================================================================ the housing: the main printed part
    # The top with the rod's groove and all four walls. The board goes into it parts-first. It carries everything that
    # takes load: the corner posts with the screws' inserts, the upper half of the cell's cradle, and a rib behind
    # each cell contact.
    lid = cut(rbox(0, L, olo, ohi, zs, c['top'], c['corner_r']), rbox(ia, in_b, ilo, ihi, zs - 1, zl, ri))
    lf = c['lid_fill']
    for yw, s in ((ilo, 1), (ihi, -1)):                                    # a 45 deg fill in the two long top corners: the bevel outside does not thin them
        lid = uni(lid, slice_off(bx(ia - 0.01, in_b + 0.01, yw - s * 0.01, yw + s * lf, zl - lf, zl + 0.01), (yw + s * lf, zl), (s, -1)))
    # the rabbet that takes the tray's tongue, 0.15 clear
    lid = cut(lid, rbox(0.65, L - 0.65, olo + 0.85, ohi - 0.85, zs - 1, zs + tg + 0.2, c['corner_r'] - 0.85))
    # every jack's opening is a notch open toward the floor, which the tray's rim closes: nothing has to slide
    for p, y, xf, xr, s in jacks(c):
        xa, xb = (-1, ia + ri + 0.2) if s < 0 else (in_b - ri - 0.2, L + 1)
        lid = cut(lid, bx(xa, xb, y - jw, y + jw, zs - 1, zj))
    lid = cut(lid, bx(-1, ia + 0.01, sy - sw / 2 - sc, sy + sw / 2 + sc, zs - 1, zt + sh + sc))
    lid = cut(lid, cyl((-1, ry, zt + c['btn_axis']), (ia + 0.01, ry, zt + c['btn_axis']), c['btn_hole_r']))      # the reset pin hole
    # the groove's channel, 1.1 thick all round the groove
    lid = uni(lid, cut(groove(c['groove_t'], 0, L), bx(-1, L + 1, -30, 30, c['top'], c['top'] + 30)))
    pr = c['post_d'] / 2
    for px, py in HOLES:                                                   # corner posts, joined to both walls, clamp the board
        wx = ia if px < L / 2 else in_b
        wy = ilo if py < gy else ihi
        lid = uni(lid, cyl((px, py, zt), (px, py, zl + 0.01), pr),
                  bx(min(px, wx) - 0.01, max(px, wx) + 0.01, py - pr, py + pr, zs + tg + 0.3, zl + 0.01),
                  bx(px - pr, px + pr, min(py, wy) - 0.01, max(py, wy) + 0.01, zs + tg + 0.3, zl + 0.01))
        lid = cut(lid, cyl((px, py, zt - 0.01), (px, py, zt + FIT.INSERT_LEN), FIT.INSERT_R),
                  cone((px, py, zt - 0.01), FIT.INSERT_R + 0.4, (px, py, zt + 0.4), FIT.INSERT_R),
                  cyl((px, py, zt), (px, py, c['floor_z'] + c['screw_l'] + 0.8), FIT.M3_R))
    # the cell's cradle, upper half: the same trough upside down, the whole length of the cell, from the ceiling down to
    # 1.5 above the cell's axis
    ylt = c['cradle_lid_y0'] + c['cradle_t']
    lhz = math.sqrt(rc * rc - (by - ylt) ** 2)
    lid = uni(lid, cut(bx(ta, tb, c['cradle_lid_y0'], ihi + 0.01, bc + 1.5, zl + 0.01),
                       cyl((ta - 1, by, bc), (tb + 1, by, bc), rc),
                       bx(ta - 1, tb + 1, c['cradle_lid_y0'] - 1, ylt, bc - 1, bc + lhz)))
    # Behind each contact's plate the housing is solid: one mass with the ceiling, the back wall, the corner post and
    # the end wall. It starts 0.2 off the plate and just over the contact's base, is as wide as the plate and runs
    # on to the back wall. A knock on the cell pushes the plate onto this, not onto its two solder joints.
    #   end A: over the base down to 2 mm above the board; from there to the end wall it clears the reset button
    #   end B: down to 2 mm above the board all the way to the end wall (one port) or 7 mm past the base (three)
    y_lo = by - c['ct_w'] / 2
    for k, cxh in enumerate(c['ct_x']):
        s = 1 if k == 0 else -1                                             # the cell is on this side of the plate
        xa = cxh - s * (c['ct_t'] / 2 + 0.2)
        xb = xa - s * c['ct_base']
        lid = uni(lid, bx(min(xa, xb), max(xa, xb), y_lo, ihi + 0.01, zt + 2.0, zl + 0.01))
        if k == 0:
            lid = uni(lid, bx(ia - 0.01, xb + 0.01, y_lo, ihi + 0.01, zt + c['btn'][3] + 0.8, zl + 0.01))
        else:
            xe_ = in_b + 0.01 if c['ports'] == 1 else xb + c['end_post']
            lid = uni(lid, bx(xb - 0.01, xe_, y_lo, ihi + 0.01, zt + 2.0, zl + 0.01))
        for px, py in HOLES:                                                # and a bar along the back wall to the corner post
            if py > gy and abs(px - xb) < 12.0:
                lid = uni(lid, bx(min(px, xb), max(px, xb), by + c['ct_w'] / 2 + 0.3, ihi + 0.01, zt + 2.0, zl + 0.01))
    lid = cut(lid, groove(0, -1, L + 1))
    # the charge light's tube, from the roof down over the light, and its bore up to 0.4 under the roof's top face
    lbx, lby, lr, low = light_tube(c)
    lx, ly = K(lbx, lby, c)
    br = c['light_bore'] / 2
    lid = uni(lid, cyl((lx, ly, zt + low), (lx, ly, zl + 0.01), lr))
    lid = cut(lid, cyl((lx, ly, zt + low - 1), (lx, ly, c['top'] - c['light_skin']), br),
              cone((lx, ly, zt + low - 0.01), br + c['light_lead'], (lx, ly, zt + low + 2 * c['light_lead']), br))
    lid = beveled(lid)
    out['Lid'] = [('Housing', lid)]

    ex0, ex1 = x0 + c['esp_by'], x0 + c['esp_by'] + c['esp_l']
    _, eyc = K(c['esp_bx'], 0, c)

    # ================================================================ pads under the floor
    out['Pads'] = [('Foam pad %d' % (k + 1), cyl((px, py, 0), (px, py, c['pad_t']), c['pad_d'] / 2)) for k, (px, py) in enumerate(pads(c))]

    # ================================================================ the board (mock-up) and its parts
    y0, yb, y1 = c['pcb_y'], c['pcb_y'] + c['pcb_body'], c['pcb_y'] + c['pcb_w']
    n0, n1 = x0 + c['notch'][0], x0 + c['notch'][1]
    xe = x0 + c['main_len']
    r_ = c['pcb_r']
    board = cut(rbox(x0, xe, y0, y1, zb, zt, r_), bx(n0, n1, yb, y1 + 1, zb - 1, zt + 1))
    if c['ports'] > 1:
        nk0, nk1, nl = c['neck']
        board = uni(board, bx(xe - r_, xe + nl + r_, y0 + nk0, y0 + nk1, zb, zt), rbox(xe + nl, xe + nl + c['tab_len'], y0, y1, zb, zt, r_))
    for hx, hy in [K(*h, c=c) for h in board_holes(c)]:
        board = cut(board, cyl((hx, hy, zb - 1), (hx, hy, zt + 1), FIT.M3_R))

    def legs(cxh, s):
        """The two outer legs of a 590 / 596 whose plate is on the L line at cxh (its center leg is clipped off);
        s = +1 if the cell is toward +X."""
        return [(cxh - s * c['ct_leg_back'], by - c['ct_leg_span'] / 2), (cxh - s * c['ct_leg_back'], by + c['ct_leg_span'] / 2)]

    for k, cxh in enumerate(c['ct_x']):
        for lx, ly in legs(cxh, 1 if k == 0 else -1):
            board = cut(board, cyl((lx, ly, zb - 1), (lx, ly, zt + 1), 0.65))
    out['Board'] = [('Board (mock-up)', board)]

    P = []
    for p, y, xf, xr, s in jacks(c):
        a, b_ = sorted((xf, xr))
        j = bx(a, b_, y - c['rj_w'] / 2, y + c['rj_w'] / 2, zt, zt + c['rj_h'])
        m0, m1 = (xf - 1, xf + 12) if s < 0 else (xf - 12, xf + 1)
        j = cut(j, bx(m0, m1, y - c['rj_mouth_w'] / 2, y + c['rj_mouth_w'] / 2, zt + c['rj_mouth'][0], zt + c['rj_mouth'][1]))
        P.append(('RJ12 %d jack' % p, j))
        t0, t1 = (xr - 3.6, xr + 0.6) if s < 0 else (xr - 0.6, xr + 3.6)
        P.append(('RJ12 %d tails' % p, bx(t0, t1, y - 3.8, y + 3.8, zb - c['rj_tail'], zb)))
    # DC jack: its block, the lower rear part, the round socket in its face
    sa = c['sol_in']
    sol = uni(bx(sa, sa + 7.4, sy - sw / 2, sy + sw / 2, zt, zt + sh), bx(sa + 7.39, sa + sl, sy - sw / 2, sy + sw / 2, zt, zt + 5.5))
    sol = cut(sol, cyl((sa - 1, sy, zt + c['sol_axis']), (sa + 6.2, sy, zt + c['sol_axis']), 2.1))
    sol = uni(sol, cyl((sa + 0.8, sy, zt + c['sol_axis']), (sa + 6.2, sy, zt + c['sol_axis']), 0.65))
    P.append(('DC jack', sol))
    # reset button: body behind its front leads, actuator out through the wall
    bw, bl, bh = c['btn'][1:]
    tip = c['btn_tip']
    lead = tip + c['btn_reach']
    P.append(('Reset button', uni(bx(lead, lead + bl, ry - bw / 2, ry + bw / 2, zt, zt + bh),
                                  cyl((tip, ry, zt + c['btn_axis']), (lead, ry, zt + c['btn_axis']), c['btn_d'] / 2))))
    # ESP32-C6 on sockets: socket strips, spacers, board, pin tips
    for r in c['esp_rows']:
        _, yr = K(r, 0, c)
        P.append(('ESP socket %.0f' % r, bx(ex0 + 0.3, ex1 - 0.3, yr - 1.27, yr + 1.27, zt, zt + c['sock_h'])))
        P.append(('ESP spacer %.0f' % r, bx(ex0 + 0.3, ex1 - 0.3, yr - 1.27, yr + 1.27, zt + c['sock_h'], c['esp_z0'])))
        P.append(('ESP pin tips %.0f' % r, bx(ex0 + 1.2, ex1 - 1.2, yr - 0.4, yr + 0.4, c['esp_z0'] + c['esp_t'], c['esp_z0'] + c['esp_t'] + c['esp_tip'])))
    P.append(('ESP32-C6 board', bx(ex0, ex1, eyc - c['esp_w'] / 2, eyc + c['esp_w'] / 2, c['esp_z0'], c['esp_z0'] + c['esp_t'])))
    # every small part
    for nm, a0, a1, b0, b1, h, shape in comps(c):
        xa, ya = K(a0, b0, c)
        xb, yb_ = K(a1, b1, c)
        if shape == 'axial':                                                # a round body lying along the board, a lead out of each end
            yc, r = (ya + yb_) / 2, h / 2
            ln = (xb - xa)
            body = uni(cyl((xa + ln * 0.22, yc, zt + r + 0.2), (xb - ln * 0.22, yc, zt + r + 0.2), r),
                       cyl((xa + 1.1, yc, zt + r + 0.2), (xb - 1.1, yc, zt + r + 0.2), 0.4))
            for xx in (xa + 1.1, xb - 1.1):
                body = uni(body, cyl((xx, yc, zt), (xx, yc, zt + r + 0.2), 0.4))
        elif shape == 'radial':
            body = cyl(((xa + xb) / 2, (ya + yb_) / 2, zt + 0.3), ((xa + xb) / 2, (ya + yb_) / 2, zt + 0.3 + h), (xb - xa) / 2)
        elif shape == 'chip':                                               # body with its legs' pads either side
            body = uni(bx(xa + 0.75, xb - 0.75, ya + 1.15, yb_ - 1.15, zt + 0.1, zt + h), bx(xa + 0.95, xb - 0.95, ya + 0.3, yb_ - 0.3, zt, zt + 0.3))
        elif shape == 'stand':                                              # a resistor on end: its body over one leg, the other leg bent over to its hole
            lx = (xb - xa) > (yb_ - ya)
            a_, b_ = ((xa + 1.35, (ya + yb_) / 2), (xb - 1.45, (ya + yb_) / 2)) if lx else (((xa + xb) / 2, ya + 1.35), ((xa + xb) / 2, yb_ - 1.45))
            body = uni(cyl((a_[0], a_[1], zt + 0.6), (a_[0], a_[1], zt + 6.9), 1.25),
                       cyl((a_[0], a_[1], zt), (a_[0], a_[1], zt + h - 0.3), 0.3),
                       cyl((b_[0], b_[1], zt), (b_[0], b_[1], zt + h - 0.3), 0.3),
                       cyl((a_[0], a_[1], zt + h - 0.3), (b_[0], b_[1], zt + h - 0.3), 0.3))
        elif shape == 'led':                                                # a 3 mm light: its flange (dia 3.8, 1 high), then its round body
            xm, ym = (xa + xb) / 2, (ya + yb_) / 2
            body = uni(cyl((xm, ym, zt), (xm, ym, zt + 1.0), 1.9), cyl((xm, ym, zt), (xm, ym, zt + h), 1.5))
        elif shape == 'cap':                                                # a small capacitor standing on its two legs
            lx = (xb - xa) > (yb_ - ya)
            ix, iy = (max((xb - xa - 4.0) / 2, 0.1), 0.1) if lx else (0.1, max((yb_ - ya - 4.0) / 2, 0.1))
            xm, ym = (xa + xb) / 2, (ya + yb_) / 2
            body = uni(bx(xa + ix, xb - ix, ya + iy, yb_ - iy, zt + 1.0, zt + h), bx(xm - 0.3, xm + 0.3, ym - 0.3, ym + 0.3, zt, zt + 1.0))
        else:
            body = bx(xa, xb, ya, yb_, zt, zt + h)
        P.append((nm, body))
    # the cell at its nominal length, its + end on the button at end B
    P.append(('18650 cell', cyl((c['bat_x0'], by, bc), (c['bat_x0'] + c['bat_l'], by, bc), c['bat_d'] / 2)))
    # the contacts, from the catalog drawing: plate on the L line, base behind it, two legs; the 596's button; the
    # 590's leaf drawn pressed back by the nominal cell (its bend sits lower the harder it is pressed)
    for k, cxh in enumerate(c['ct_x']):
        s = 1 if k == 0 else -1                                             # toward the cell
        top = c['ct_fold'] if k == 0 else c['ct_h']
        base_end = cxh - s * c['ct_base']
        body = uni(bx(cxh - c['ct_t'] / 2, cxh + c['ct_t'] / 2, by - c['ct_w'] / 2, by + c['ct_w'] / 2, zt, zt + top),
                   bx(*sorted((cxh, base_end)), by - c['ct_w'] / 2, by + c['ct_w'] / 2, zt, zt + c['ct_t']))
        for lx, ly in legs(cxh, s):
            body = uni(body, bx(lx - 0.4, lx + 0.4, ly - 0.4, ly + 0.4, zb - 2.2, zt + 0.1))
        if k == 1:
            body = uni(body, cyl((cxh - c['ct_t'] / 2 - c['ct_btn_proud'], by, zt + c['ct_btn_z']), (cxh, by, zt + c['ct_btn_z']), c['ct_btn_d'] / 2))
            P.append(('Cell contact + (596)', body))
        else:
            sq = leaf_squeeze(c['bat_l'], c)
            zc = zt + c['leaf_z'][0] + (c['leaf_z'][1] - c['leaf_z'][0]) * max(min(sq / 3.0, 1.0), 0.0)
            tipx = cxh + c['ct_t'] / 2 + (c['leaf_reach'] - max(sq, 0.0))    # where the leaf's bend is now
            body = uni(body, bx(cxh, tipx, by - c['leaf_w'] / 2, by + c['leaf_w'] / 2, zc - 0.4, zc + 0.4))
            P.append(('Cell contact - (590)', body))
    out['Parts'] = P
    out['Screws'] = [('M3x%.0f %d' % (c['screw_l'], k), uni(cone((x, y, c['floor_z']), 2.95, (x, y, c['floor_z'] + 1.6), 1.45),
                                                          cyl((x, y, c['floor_z'] + 1.55), (x, y, c['floor_z'] + c['screw_l']), 1.45)))
                     for k, (x, y) in enumerate(HOLES)]
    # plugs: the DC plug of a charger cable or the panels (dia 8 body, dia 3.5 barrel), an RJ12 plug in port 1, and a
    # cable in the ESP's own USB-C (lid off: flashing)
    pw, ph, pl = c['esp_plug']
    ez = c['esp_z0'] + c['esp_t'] + 1.6
    y1j = jacks(c)[0][1]
    out['Plugs'] = [('DC plug', uni(cyl((-24, sy, zt + c['sol_axis']), (sa - 0.3, sy, zt + c['sol_axis']), 4.0),
                                       cyl((sa - 0.3, sy, zt + c['sol_axis']), (sa + 6.0, sy, zt + c['sol_axis']), 1.75))),
                    ('RJ12 plug', bx(-14, c['rj_recess'] + 9.0, y1j - c['rj_mouth_w'] / 2 + 0.15, y1j + c['rj_mouth_w'] / 2 - 0.15,
                                     zt + c['rj_mouth'][0] + 0.15, zt + c['rj_mouth'][1] - 0.15)),
                    ('ESP flashing plug', bx(ex1 + 0.5, ex1 + 0.5 + pl, eyc - pw / 2, eyc + pw / 2, ez - ph / 2, ez + ph / 2))]
    return out
