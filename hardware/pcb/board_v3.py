"""Build the controller PCB v3 in KiCad from netlist_v3.py: outline, parts at the fit study's places, nets, copper,
ground fills, silkscreen. Run with KiCad's Python (after footprints_v3.py and schematic_v3.py):

  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 hardware/pcb/board_v3.py

Coordinates in mm: x across from the room-side edge, y along from end A (port 1, the reset button, the DC jack), seen
from the parts' side. All parts are on the top. Nearly all are through-hole, so their legs join both copper sides.
"""
import math
import os
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import netlist_v3 as N  # noqa: E402
import router  # noqa: E402

FPLIB = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/'
OUT = os.path.join(HERE, 'controller-v3')
PCB = os.path.join(OUT, 'controller-v3.kicad_pcb')
MM = pcbnew.FromMM
TO = pcbnew.ToMM
C = N.C

router.PITCH = 0.1                   # a finer grid than v2's: tracks must pass between socket pins 2.54 apart
router.GRID_MARGIN = 0.1
router.CLEAR = 0.16                  # copper to copper; the board houses' limit is 0.127
router.HOLE_KEEP = 2.2               # an M3 screw passes through; the screw's head is under the box's floor, and the
                                     # printed boss and post that clamp the board rest on solder mask


def P(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


def outline(board):
    for seg in N.outline():
        s = pcbnew.PCB_SHAPE(board)
        if seg[0] == 'line':
            s.SetShape(pcbnew.SHAPE_T_SEGMENT)
            s.SetStart(P(*seg[1]))
            s.SetEnd(P(*seg[2]))
        else:
            _, (cx, cy), r, a, b = seg
            mx, my = (a[0] + b[0]) / 2 - cx, (a[1] + b[1]) / 2 - cy
            k = r / math.hypot(mx, my)
            s.SetShape(pcbnew.SHAPE_T_ARC)
            s.SetArcGeometry(P(*a), P(cx + mx * k, cy + my * k), P(*b))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(MM(0.1))
        board.Add(s)


def load(key):
    lib, name = N.FP[key].split(':')
    path = os.path.join(OUT, 'Tilt.pretty') if lib == 'Tilt' else FPLIB + lib + '.pretty'
    fp = pcbnew.FootprintLoad(path, name)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))                   # keep the library nickname (schematic parity)
    return fp


def no_connects():
    """KiCad's own names for the pins left empty, as the schematic gives them (schematic parity)."""
    out = {}
    for p in N.PARTS:
        for pad, net in p['pads'].items():
            if not net:
                name = 'NC' if p['ref'] == 'U2' else 'Pin_%s' % pad
                out[(p['ref'], pad)] = 'unconnected-(%s-%s-Pad%s)' % (p['ref'], name, pad)
    return out


def build():
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    ds = board.GetDesignSettings()
    ds.m_TrackMinWidth = MM(0.2)
    ds.m_ViasMinSize = MM(0.7)
    ds.m_MinThroughDrill = MM(0.35)
    ds.m_CopperEdgeClearance = MM(0.3)
    ds.m_MinClearance = MM(0.15)
    outline(board)
    nc = no_connects()
    nets = {}
    for name in sorted(set(N.nets()) | set(nc.values())):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        nets[name] = n
    places = N.study_places()
    for p in N.PARTS:
        ref = p['ref']
        fp = load(p['fp'])
        fp.SetReference(ref)
        fp.SetValue(p['value'])
        if ref in N.FIXED:
            x, y, rot = N.FIXED[ref]
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(P(x, y))
        else:
            cx, cy, along = places[ref]
            fp.SetPosition(P(0, 0))
            fp.SetOrientationDegrees((0 if along == 'x' else 90) + N.TURN.get(ref, 0))
            bb = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
            fp.SetPosition(P(cx - TO(bb.GetCenter().x), cy - TO(bb.GetCenter().y)))
        for pad in fp.Pads():
            num = pad.GetNumber()
            if p['pads'].get(num):
                pad.SetNet(nets[p['pads'][num]])
            elif (ref, num) in nc:
                pad.SetNet(nets[nc[(ref, num)]])
        board.Add(fp)
    return board


def base_rects():
    """Where a contact's metal base lies on the board's top (x0, y0, x1, y1): no other copper there."""
    out = []
    for ref in ('BT1', 'BT2'):
        x, y, rot = N.FIXED[ref]
        y0, y1 = (y - C['ct_base'], y) if rot == 0 else (y, y + C['ct_base'])
        out.append((x - C['ct_w'] / 2 - 0.3, y0 - 0.3, x + C['ct_w'] / 2 + 0.3, y1 + 0.3))
    return out


def keepout_zones(board):
    """Rule areas on the top copper under the contacts' bases: no tracks, no vias, no fill."""
    for x0, y0, x1, y1 in base_rects():
        z = pcbnew.ZONE(board)
        z.SetIsRuleArea(True)
        z.SetLayer(pcbnew.F_Cu)
        z.SetDoNotAllowTracks(True)
        z.SetDoNotAllowVias(True)
        z.SetDoNotAllowPads(False)
        z.SetDoNotAllowFootprints(False)
        for name in ('SetDoNotAllowZoneFills', 'SetDoNotAllowCopperPour'):
            if hasattr(z, name):
                getattr(z, name)(True)
                break
        ol = z.Outline()
        ol.NewOutline()
        for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
            ol.Append(MM(x), MM(y))
        board.Add(z)


def gnd_zones(board):
    net = board.GetNetsByName()['GND']
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(net)
        z.SetLocalClearance(MM(0.25))
        z.SetMinThickness(MM(0.25))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        ol = z.Outline()
        ol.NewOutline()
        for x, y in N.outline_polygon():
            ol.Append(MM(x), MM(y))
        board.Add(z)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())


def text(board, s, x, y, size=0.8, ang=0, layer=pcbnew.F_SilkS):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(s)
    t.SetLayer(layer)
    t.SetTextSize(pcbnew.VECTOR2I(MM(size), MM(size)))
    t.SetTextThickness(MM(max(size * 0.15, 0.1)))
    t.SetPosition(P(x, y))
    t.SetTextAngleDegrees(ang)
    if layer == pcbnew.B_SilkS:
        t.SetMirrored(True)
    board.Add(t)


LABELS = []       # (text, x, y, size, angle): filled in below, once the copper is settled


def silk(board):
    for fp in board.GetFootprints():
        fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
    for s, x, y, size, ang in LABELS:
        text(board, s, x, y, size, ang)
    text(board, 'Tilt controller v3', 12.0, 60.0, 1.0, 90, pcbnew.B_SilkS)


# track widths (mm). The battery line's trunk and the motors' ground return are laid first, wide, on an empty board;
# the branches to the small parts are thin enough to leave their pads cleanly. 0.4 mm carries the charger's 0.55 A
WIDTH = {'VBAT': 0.4, 'CELL+': 0.8, 'CELL_F': 0.8, 'GND': 0.3, 'DCIN': 0.4, 'VPROT': 0.4, 'CHG_IN': 0.4,
         '+3V3': 0.4, '+3V3_T': 0.4, 'VBAT_T': 0.6, 'P1_VBAT': 0.5, 'P2_VBAT': 0.5, 'P3_VBAT': 0.5}
FIRST = {'VBAT': ([('Q6', '2'), ('Q7', '2'), ('Q8', '2'), ('C5', '1'), ('F1', '1'), ('W1', '1')], 0.6),
         'VBAT_T': ([('W1', '2'), ('F2', '1'), ('F3', '1')], 0.6),
         'GND': ([('BT2', '1'), ('J5', '1'), ('D6', '2'), ('C5', '2'), ('J6', '3'), ('J7', '3'), ('J8', '3')], 0.6)}
EARLY = ('GND', 'CELL+', 'CELL_F', 'VBAT', 'VBAT_T')
SMD_ONLY = ('GND',)             # every through-hole GND pad is joined by the two ground fills; only the chips' need a track
TRIES = 1


def base_order():
    jack_side = ['P%d_%s' % (k, sig) for k in (1, 2, 3) for sig in ('IN1', 'IN2', 'EN', 'ANG')]
    power = ['CELL+', 'CELL_F', 'VBAT', 'VBAT_T', '+3V3_T', 'P1_VBAT', 'P2_VBAT', 'P3_VBAT', 'DCIN', 'VPROT', 'CHG_IN', '+3V3']
    # GND comes last: its trunk is laid first of all, every through-hole GND pad is joined by the two ground fills (a
    # through-hole pad touches both), and only the few surface-mount GND pads get a track here
    return jack_side + power + sorted(n for n in N.nets() if n not in power and n not in jack_side and n != 'GND') + ['GND']


def attempt(order, verbose):
    b = build()
    keep = [(0,) + r for r in base_rects()]
    fails, stats, grid = router.route(b, N.outline_polygon(), WIDTH, order, default_w=0.2, first=FIRST, keep=keep,
                                      log=(lambda m: print(m, flush=True)) if verbose else None, early=EARLY, smd_only=SMD_ONLY, ripups=4)
    return b, fails, stats, grid


def main():
    """Route, and when some pads stay unjoined, route again with those nets moved to the front (a net laid early gets
    the short way; the ones after it go round). The best try is kept."""
    os.makedirs(OUT, exist_ok=True)
    order = base_order()
    best = None
    for k in range(TRIES):
        b, fails, (nt, nv), grid = attempt(order, '-v' in sys.argv)
        print('try %d: %d track segments, %d vias, not joined: %s' % (k + 1, nt, nv, fails or 'none'), flush=True)
        if best is None or len(fails) < len(best[1]):
            best = (b, fails, grid, list(order))
        if not fails:
            break
        bad = []
        for f in fails:
            name = f.split(':')[0]
            if name not in bad:
                bad.append(name)
        order = bad + [n for n in order if n not in bad]
    b, fails, grid, order = best
    print('kept the try with %d not joined; order starts %s' % (len(fails), order[:12]))
    if '--no-stitch' not in sys.argv:
        print('GND stitching vias:', router.stitch(b, grid, 'GND', 4.0))
    keepout_zones(b)
    gnd_zones(b)
    silk(b)
    b.Save(PCB)
    print('saved', PCB)
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
