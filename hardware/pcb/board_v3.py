"""Build the controller PCB v3 in KiCad from netlist_v3.py: outline, parts at the fit study's places, nets, copper,
ground fills, silkscreen. Run with KiCad's Python (after footprints_v3.py and schematic_v3.py):

  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 hardware/pcb/board_v3.py

Coordinates in mm: x across from the room-side edge, y along from end A (port 1, the reset button, the DC jack), seen
from the parts' side. All parts are on the top. Nearly all are through-hole, so their legs join both copper sides.
"""
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import copper_v3  # noqa: E402
import netlist_v3 as N  # noqa: E402

FPLIB = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/'
OUT = os.path.join(HERE, 'controller-v3')
PCB = os.path.join(OUT, 'controller-v3.kicad_pcb')
MM = pcbnew.FromMM
TO = pcbnew.ToMM
C = N.C

CLEAR = 0.2                         # copper to copper; the board houses' limit is 0.127
EDGE = 0.55                         # copper to the board's edge; KiCad's rule is 0.5
HOLE_KEEP = 2.2                     # an M3 screw passes through; the screw's head is under the box's floor, and the
                                    # printed boss and post that clamp the board rest on solder mask
# Homebrew's Java first: macOS has a /usr/bin/java that only says no Java is installed
VIA, VIA_HOLE = 0.6, 0.3            # a signal's via
PVIA, PVIA_HOLE = 1.0, 0.5          # a power net's via: its barrel is as much copper as a 1.5 mm track
SVIA, SVIA_HOLE = 0.8, 0.4          # a ground via that joins the two sides' fills
POWER = set(copper_v3.WIDTH) - {'GND'}
# The routing program lays a power line as a track it can get through everywhere. Afterwards each of these lines is
# widened with fill to this width (mm) wherever nothing is in the way: the track is the line's least, not its size.
WIDEN = {'CELL+': 3.0, 'CELL_F': 3.0, 'VBAT': 2.4, 'VBAT_T': 2.4, 'P1_VBAT': 1.6, 'P2_VBAT': 1.6, 'P3_VBAT': 1.6,
         'CHG_IN': 1.2, 'DCIN': 1.2, 'VPROT': 1.2, '+3V3': 1.2, '+3V3_T': 1.2}
GROUND_RIBBON = 1.0                 # and each ground track, ahead of the power lines: where the ground fill cannot
                                    # reach a pad between other copper, the pad's own track is at least this much fill
HEAT = 2.5                          # half the side of the square of back copper kept whole under the charger chip (mm)
TWIN_DISC = 2.4                     # the radius of the fill laid round a power line's via, for its second via (mm)
LANE_W = {'VBAT_T': 1.0}            # a lane wider than its line's track

# The saw line. A one-blind board is sawn off at the start of the neck, so what crosses there is laid by hand, not by
# the routing program: each line straight across in its own lane, 1 mm of bare board between lanes on a side, ground as
# two broad strips of fill. A burr from the saw then has nothing near to bridge to.
SAW = C['main_len']
STRIP = (SAW - 1.0, SAW + 1.0)      # y from, to: no fill, no other track, no via
LANES = ([('+3V3_T', 'F.Cu', 16.79)]                                # straight down from its wire link's pad
         + [('P2_' + n, 'F.Cu', 18.2 + 1.2 * k) for k, n in enumerate(('EN_E', 'ADC', 'IN1_E', 'IN2_E'))]
         + [('P3_' + n, 'F.Cu', 27.4 + 1.2 * k) for k, n in enumerate(('IN2_E', 'ADC', 'IN1_E', 'EN_E'))]
         + [('VBAT_T', 'B.Cu', 18.7), ('GND', 'F.Cu', 24.6)])       # ground's own track runs inside its strip of fill
GROUND_STRIPS = {'F.Cu': [(22.9, 26.3)], 'B.Cu': [(C['neck'][0] + 0.55, 17.2), (20.2, C['neck'][1] - 0.55)]}       # x from, to

JAVA = [p for p in ('/opt/homebrew/opt/openjdk/bin/java', shutil.which('java')) if p and os.path.exists(p)]
JAR = os.environ.get('FREEROUTING_JAR', os.path.expanduser('~/.local/share/freerouting/freerouting-2.6.0.jar'))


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


def lane_tracks(board):
    """The hand-laid crossings of the saw line, if they are not there yet."""
    have = {(t.GetNetname(), round(TO(t.GetStart().x), 2)) for t in board.GetTracks()
            if t.Type() != pcbnew.PCB_VIA_T and t.GetStart().x == t.GetEnd().x
            and {round(TO(t.GetStart().y), 2), round(TO(t.GetEnd().y), 2)} == {round(v, 2) for v in STRIP}}
    nets = board.GetNetsByName()
    for net, layer, x in LANES:
        if (net, round(x, 2)) in have:
            continue
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(P(x, STRIP[0]))
        t.SetEnd(P(x, STRIP[1]))
        t.SetWidth(MM(LANE_W.get(net, WIDTH.get(net, 0.2))))
        t.SetLayer(board.GetLayerID(layer))
        t.SetNet(nets[net])
        t.SetLocked(True)
        board.Add(t)


def strip_blocks(layer, gap):
    """The strip at the saw line on one side, less its lanes (and less the ground strips, if asked): [(x0, x1)]. gap = how
    far a block keeps from a lane's copper."""
    cuts = [(x - LANE_W.get(net, WIDTH.get(net, 0.2)) / 2 - gap, x + LANE_W.get(net, WIDTH.get(net, 0.2)) / 2 + gap)
            for net, ly, x in LANES if ly == layer]
    out, x = [], C['neck'][0] - 1.5
    for a, b in sorted(cuts):
        if a > x:
            out.append((x, a))
        x = max(x, b)
    out.append((x, C['neck'][1] + 1.5))
    return out


def strip_zones(board):
    """Rule areas at the saw line: no ground fill there, but for the two ground strips."""
    for layer, strips in GROUND_STRIPS.items():
        x = C['neck'][0] - 1.5
        for a, b in sorted(strips) + [(C['neck'][1] + 1.5, None)]:
            z = pcbnew.ZONE(board)
            z.SetIsRuleArea(True)
            z.SetLayer(board.GetLayerID(layer))
            z.SetDoNotAllowTracks(False)
            z.SetDoNotAllowVias(False)
            z.SetDoNotAllowPads(False)
            z.SetDoNotAllowFootprints(False)
            for name in ('SetDoNotAllowZoneFills', 'SetDoNotAllowCopperPour'):
                if hasattr(z, name):
                    getattr(z, name)(True)
                    break
            ol = z.Outline()
            ol.NewOutline()
            for px, py in ((x, STRIP[0]), (a, STRIP[0]), (a, STRIP[1]), (x, STRIP[1])):
                ol.Append(MM(px), MM(py))
            board.Add(z)
            x = b


def ground_fill(board, layer):
    """The ground fill on one side as it stands: its pieces are the outlines."""
    out = pcbnew.SHAPE_POLY_SET()
    for z in board.Zones():
        if not z.GetIsRuleArea() and z.IsOnLayer(layer) and z.GetNetname() == 'GND':
            out.Append(z.GetFilledPolysList(layer))
    out.Simplify()
    return out


def stitch(board, held, skip=()):
    """Ground vias wherever both sides have ground fill with room for one: the two fills become one sheet, and no
    piece of fill is left hanging on a part's leg. Closer together round the charger chip, whose ground pin is its way
    to shed heat. held = the fill on each side that is joined to a pad or a track already: a via goes in only where it
    ties its two pieces, through other vias if need be, to such fill (pieces that only hold on to each other would be
    copper joined to nothing). Returns how many."""
    gnd = board.GetNetsByName()['GND']
    whole = [ground_fill(board, layer) for layer in (pcbnew.F_Cu, pcbnew.B_Cu)]
    room = []
    for w in whole:
        r = pcbnew.SHAPE_POLY_SET(w)
        r.Deflate(MM(SVIA / 2 + 0.1), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, MM(0.01))
        room.append(r)
    holes = [(TO(pad.GetPosition().x), TO(pad.GetPosition().y), max(TO(pad.GetSize().x), TO(pad.GetSize().y)) / 2)
             for fp in board.GetFootprints() for pad in fp.Pads()]
    holes += [(TO(t.GetPosition().x), TO(t.GetPosition().y), TO(t.GetWidth(pcbnew.F_Cu)) / 2) for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]
    screws = [N.FIXED[r][:2] for r in N.FIXED if r.startswith('H')]
    # no via under the DC jack or the reset button: their undersides are not known to be all plastic
    bare = [fp.GetCourtyard(pcbnew.F_CrtYd).BBox() for fp in board.GetFootprints() if fp.GetReference() in ('J4', 'SW1')]
    for bb in bare:
        bb.Inflate(MM(SVIA / 2))
    u1 = next((TO(pad.GetPosition().x), TO(pad.GetPosition().y)) for fp in board.GetFootprints() if fp.GetReference() == 'U1'
              for pad in fp.Pads() if pad.GetNumber() == '5')
    xs, ys = [q[0] for q in N.outline_polygon()], [q[1] for q in N.outline_polygon()]
    mine = []

    def put(x, y, apart):
        pt = P(x, y)
        if (round(x, 2), round(y, 2)) in skip or any(bb.Contains(pt) for bb in bare):
            return
        if any(math.hypot(x - hx, y - hy) < apart for hx, hy in mine) or not all(r.Contains(pt) for r in room):
            return
        if any(math.hypot(x - hx, y - hy) < hr + SVIA / 2 + 0.3 for hx, hy, hr in holes):
            return
        if any(math.hypot(x - hx, y - hy) < HOLE_KEEP + SVIA / 2 for hx, hy in screws) or STRIP[0] - 0.5 < y < STRIP[1] + 0.5:
            return
        mine.append((x, y))

    for k in range(25):                                              # round the charger chip first, 1.3 mm apart
        for j in range(25):
            put(u1[0] - 6 + j * 0.5, u1[1] - 6 + k * 0.5, 1.3)
    y = min(ys) + 1.0
    while y < max(ys):                                               # then everywhere, 2 mm apart
        x = min(xs) + 1.0
        while x < max(xs):
            put(x, y, 2.0)
            x += 0.5
        y += 0.5
    # which piece of fill each via would stand in, on each side; pieces tied by vias form groups; a group counts if
    # one of its vias stands in fill that is held already
    group = {}

    def find(k):
        while group.setdefault(k, k) != k:
            group[k] = group[group[k]]
            k = group[k]
        return k

    spots, good = [], set()
    for x, y in mine:
        pt = P(x, y)
        ids = [(side, next(i for i in range(w.OutlineCount()) if w.Contains(pt, i))) for side, w in enumerate(whole)]
        group[find(ids[0])] = find(ids[1])
        spots.append((x, y, ids[0], any(h.Contains(pt) for h in held)))
    for x, y, k, is_held in spots:
        if is_held:
            good.add(find(k))
    n = 0
    for x, y, k, is_held in spots:
        if find(k) in good:
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(P(x, y))
            try:
                v.SetWidth(pcbnew.F_Cu, MM(SVIA))
            except TypeError:
                v.SetWidth(MM(SVIA))
            v.SetDrill(MM(SVIA_HOLE))
            v.SetNet(gnd)
            v.SetLocked(True)                   # a via added here, not by the routing program (routed_from_saved)
            board.Add(v)
            n += 1
    return n


def power_fills(board):
    """Each power line's track widened with fill of its own (see WIDEN): a zone the shape of the track grown to that
    width, ahead of the ground fill. KiCad keeps it clear of everything else. Returns how many zones."""
    nets, n = board.GetNetsByName(), 0
    for net, w in sorted(WIDEN.items()) + [('GND', GROUND_RIBBON)]:
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
            shape = pcbnew.SHAPE_POLY_SET()
            for t in board.GetTracks():
                if t.Type() != pcbnew.PCB_VIA_T and t.GetNetname() == net and t.GetLayer() == layer:
                    t.TransformShapeToPolygon(shape, layer, MM((w - TO(t.GetWidth())) / 2), MM(0.01), pcbnew.ERROR_OUTSIDE)
                elif t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == net and net != 'GND':
                    # round a power line's via, a disc of its fill on both sides: room for a second via (twin_vias)
                    t.TransformShapeToPolygon(shape, layer, MM(TWIN_DISC - PVIA / 2), MM(0.01), pcbnew.ERROR_OUTSIDE)
            shape.Simplify()
            for k in range(shape.OutlineCount()):
                z = pcbnew.ZONE(board)
                z.SetLayer(layer)
                z.SetNet(nets[net])
                z.SetAssignedPriority(2 if net == 'GND' else 1)
                z.SetLocalClearance(MM(0.25))
                z.SetMinThickness(MM(0.25))
                z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
                z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
                if net == 'GND':
                    z.SetZoneName('ground ribbon')
                ol, line = z.Outline(), shape.Outline(k)
                ol.NewOutline()
                for i in range(line.PointCount()):
                    ol.Append(line.CPoint(i).x, line.CPoint(i).y)
                board.Add(z)
                n += 1
    # the charger chip sheds its heat through its ground pin: a square of ground on both sides there, ahead of every
    # other fill (the back is free of tracks there, see specctra()), for stitch() to join with vias
    x, y = next((TO(q.GetPosition().x), TO(q.GetPosition().y)) for f in board.GetFootprints() if f.GetReference() == 'U1'
                for q in f.Pads() if q.GetNumber() == '5')
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(nets['GND'])
        z.SetAssignedPriority(3)
        z.SetLocalClearance(MM(0.25))
        z.SetMinThickness(MM(0.25))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_NEVER)
        z.SetZoneName('ground for the charger chip\'s heat')
        ol = z.Outline()
        ol.NewOutline()
        for px, py in ((x - HEAT, y - HEAT), (x + HEAT, y - HEAT), (x + HEAT, y + HEAT), (x - HEAT, y + HEAT)):
            ol.Append(MM(px), MM(py))
        board.Add(z)
    return n


def twin_vias(board):
    """A second via beside each via of a power line, where the line's own fill has room for one on both sides, so no
    power line hangs on one via. Call with the power fills filled. Returns (vias with a twin, vias without)."""
    holes = [(TO(pad.GetPosition().x), TO(pad.GetPosition().y), max(TO(pad.GetSize().x), TO(pad.GetSize().y)) / 2)
             for fp in board.GetFootprints() for pad in fp.Pads()]
    vias = [t for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]
    holes += [(TO(t.GetPosition().x), TO(t.GetPosition().y), TO(t.GetWidth(pcbnew.F_Cu)) / 2) for t in vias]
    screws = [N.FIXED[r][:2] for r in N.FIXED if r.startswith('H')]
    room, got, lone = {}, 0, []
    for v in vias:
        net = v.GetNetname()
        if net not in POWER:
            continue
        if net not in room:
            room[net] = {PVIA: [], SVIA: []}
            for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
                for size in room[net]:
                    r = pcbnew.SHAPE_POLY_SET()
                    for z in board.Zones():
                        if not z.GetIsRuleArea() and z.IsOnLayer(layer) and z.GetNetname() == net:
                            r.Append(z.GetFilledPolysList(layer))
                    r.Simplify()
                    r.Deflate(MM(size / 2 + 0.1), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, MM(0.01))
                    room[net][size].append(r)
        vx, vy = TO(v.GetPosition().x), TO(v.GetPosition().y)
        # the big via first; where it has no room, the ground kind (0.8 / 0.4): two barrels still beat one
        for size, hole, d, k in ((size, hole, 1.2 + 0.15 * i, k) for size, hole in ((PVIA, PVIA_HOLE), (SVIA, SVIA_HOLE))
                                 for i in range(10) for k in range(32)):
            x, y = vx + d * math.cos(k * math.pi / 16), vy + d * math.sin(k * math.pi / 16)
            pt = P(x, y)
            if (all(r.Contains(pt) for r in room[net][size]) and not any(math.hypot(x - hx, y - hy) < hr + size / 2 + 0.3 for hx, hy, hr in holes)
                    and not any(math.hypot(x - hx, y - hy) < HOLE_KEEP + size / 2 for hx, hy in screws)
                    and not STRIP[0] - 0.7 < y < STRIP[1] + 0.7):
                t = pcbnew.PCB_VIA(board)
                t.SetPosition(pt)
                try:
                    t.SetWidth(pcbnew.F_Cu, MM(size))
                except TypeError:
                    t.SetWidth(MM(size))
                t.SetDrill(MM(hole))
                t.SetNet(v.GetNet())
                t.SetLocked(True)
                board.Add(t)
                holes.append((x, y, size / 2))
                got += 1
                break
        else:
            lone.append('%s (%.1f, %.1f)' % (net, vx, vy))
    return got, lone


def gnd_zones(board, skip=()):
    net = board.GetNetsByName()['GND']
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(net)
        z.SetLocalClearance(MM(0.25))
        z.SetMinThickness(MM(0.25))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)      # first: only what a pad or a track holds
        z.SetZoneName('ground')
        ol = z.Outline()
        ol.NewOutline()
        for x, y in N.outline_polygon():
            ol.Append(MM(x), MM(y))
        board.Add(z)
    for fp in board.GetFootprints():                 # the charger chip's ground pin: solid into the fill, for its heat
        if fp.GetReference() == 'U1':
            for pad in fp.Pads():
                if pad.GetNumber() == '5':
                    pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
    def fill(mode):
        for z in board.Zones():
            if not z.GetIsRuleArea() and z.GetNetname() == 'GND' and z.GetZoneName() != 'ground ribbon':
                z.SetIslandRemovalMode(mode)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())

    fill(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    held = [ground_fill(board, layer) for layer in (pcbnew.F_Cu, pcbnew.B_Cu)]
    fill(pcbnew.ISLAND_REMOVAL_MODE_NEVER)                             # then every piece, so stitch() can join them
    n = stitch(board, held, skip)
    fill(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)                            # last: a piece that nothing joins goes
    more, _left = mend(board)
    return n + more


# Tracks moved by hand after the routing program (net, side, the corners as routed, the corners wanted). The routing
# program ran HOLD down the back 0.3 mm beside ground's only track past the notch corner, so ground there was a bare
# 0.3 mm track for the whole far half of the board (the third outside review's neck). HOLD now runs at the board's
# edge and ground's ribbon of fill has the room. A move whose tracks are not found (the copper was laid anew) is
# left out and said so.
GONE = []                           # items taken off a board are kept here: pcbnew's Python layer loses its types
                                    # (a zone comes back as a bare pointer) once one of them is thrown away
MOVES = [('HOLD', 'B.Cu', [(27.48, 13.46), (25.59, 15.35), (25.59, 23.85)], [(27.48, 13.46), (26.3, 14.64), (26.3, 23.14), (25.59, 23.85)])]


def routed_from_saved():
    """The routed copper again from the saved board, for --finish when the routing program's own result is gone (it is
    kept in the temp folder only): a fresh board from the parts list with the saved board's tracks and the vias that
    are not locked (the ground vias and second vias that the finishing adds are locked)."""
    old = pcbnew.LoadBoard(PCB)
    new = build()
    keepout_zones(new)
    nets = new.GetNetsByName()
    tracks = [t for t in old.GetTracks() if t.Type() != pcbnew.PCB_VIA_T]
    for t in tracks:
        q = pcbnew.PCB_TRACK(new)
        q.SetStart(t.GetStart())
        q.SetEnd(t.GetEnd())
        q.SetWidth(t.GetWidth())
        q.SetLayer(t.GetLayer())
        q.SetNet(nets[t.GetNetname()])
        q.SetLocked(t.IsLocked())
        new.Add(q)
    for t in old.GetTracks():
        if t.Type() == pcbnew.PCB_VIA_T and not t.IsLocked():
            q = pcbnew.PCB_VIA(new)
            q.SetPosition(t.GetPosition())
            q.SetWidth(pcbnew.F_Cu, t.GetWidth(pcbnew.F_Cu))
            q.SetDrill(t.GetDrillValue())
            q.SetNet(nets[t.GetNetname()])
            new.Add(q)
    new.Save(ROUTED)


def move_tracks(board):
    """Apply MOVES to the routed copper. Returns what was done, as text."""
    out = []
    for net, layer, old, new in MOVES:
        ly = board.GetLayerID(layer)
        have = {frozenset(((round(TO(t.GetStart().x), 2), round(TO(t.GetStart().y), 2)), (round(TO(t.GetEnd().x), 2), round(TO(t.GetEnd().y), 2))))
                for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T and t.GetNetname() == net and t.GetLayer() == ly}
        if all(frozenset(q) in have for q in zip(new, new[1:])):
            out.append('%s is where it was moved to' % net)
            continue
        found = []
        for a, b_ in zip(old, old[1:]):
            for t in board.GetTracks():
                if t.Type() != pcbnew.PCB_VIA_T and t.GetNetname() == net and t.GetLayer() == ly:
                    e = {(round(TO(t.GetStart().x), 2), round(TO(t.GetStart().y), 2)), (round(TO(t.GetEnd().x), 2), round(TO(t.GetEnd().y), 2))}
                    if e == {a, b_}:
                        found.append(t)
                        break
        if len(found) != len(old) - 1:
            out.append('%s not moved: its tracks are not where they were' % net)
            continue
        w, n_ = found[0].GetWidth(), found[0].GetNet()
        for t in found:
            board.Remove(t)
            GONE.append(t)
        for a, b_ in zip(new, new[1:]):
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(P(*a))
            t.SetEnd(P(*b_))
            t.SetWidth(w)
            t.SetLayer(ly)
            t.SetNet(n_)
            board.Add(t)
        out.append('%s moved' % net)
    return out


MEND = 2                            # vias added beside a via that ground hung on
MEND_REACH = 4.0                    # how far from it they are looked for (mm)


def mend(board):
    """No part of ground may hang on one via (the third outside review found two such vias in a row, small ones,
    carrying every milliamp of ports 2 and 3 back to the cell). stitch() sets its vias 2 mm apart on a coarse grid;
    here, round each via that ground would fall apart without, more vias go in wherever both fills have room, as close
    as the drill rule allows, until it is one of three or more. A spot counts only if KiCad then finds ground whole
    without the first via. Call with the fills filled. Returns (vias added, places still on one via)."""
    gnd = board.GetNetsByName()['GND']
    whole = [ground_fill(board, layer) for layer in (pcbnew.F_Cu, pcbnew.B_Cu)]
    room = {}
    for size in (SVIA, VIA):
        room[size] = []
        for w in whole:
            r = pcbnew.SHAPE_POLY_SET(w)
            r.Deflate(MM(size / 2 + 0.05), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, MM(0.01))
            room[size].append(r)
    pads = [(TO(pad.GetPosition().x), TO(pad.GetPosition().y), max(TO(pad.GetSize().x), TO(pad.GetSize().y)) / 2)
            for fp in board.GetFootprints() for pad in fp.Pads() if pad.GetDrillSize().x > 0]
    screws = [N.FIXED[r][:2] for r in N.FIXED if r.startswith('H')]
    bare = [fp.GetCourtyard(pcbnew.F_CrtYd).BBox() for fp in board.GetFootprints() if fp.GetReference() in ('J4', 'SW1')]
    for bb in bare:
        bb.Inflate(MM(SVIA / 2))

    def holds(v):
        """Is ground whole without this via?"""
        board.Remove(v)
        board.BuildConnectivity()
        ok = board.GetConnectivity().GetUnconnectedCount(False) == 0
        board.Add(v)
        return ok

    added, left = 0, []
    for vx, vy in lone_vias(board).get('GND', []):
        first = next(t for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == 'GND'
                     and abs(TO(t.GetPosition().x) - vx) < 0.006 and abs(TO(t.GetPosition().y) - vy) < 0.006)
        got = 0
        for size, hole in ((SVIA, SVIA_HOLE), (VIA, VIA_HOLE)):
            for d, k in ((0.7 + 0.1 * i, k) for i in range(int((MEND_REACH - 0.7) / 0.1) + 1) for k in range(48)):
                if got >= MEND:
                    break
                x, y = vx + d * math.cos(k * math.pi / 24), vy + d * math.sin(k * math.pi / 24)
                pt = P(x, y)
                vias = [(TO(t.GetPosition().x), TO(t.GetPosition().y), TO(t.GetDrillValue()) / 2) for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]
                if (not all(r.Contains(pt) for r in room[size]) or any(bb.Contains(pt) for bb in bare)
                        or any(math.hypot(x - hx, y - hy) < hr + size / 2 + 0.25 for hx, hy, hr in pads)
                        or any(math.hypot(x - hx, y - hy) < hr + hole / 2 + 0.55 for hx, hy, hr in vias)      # hole to hole: 0.5
                        or any(math.hypot(x - hx, y - hy) < HOLE_KEEP + size / 2 for hx, hy in screws)
                        or STRIP[0] - 0.7 < y < STRIP[1] + 0.7):
                    continue
                v = pcbnew.PCB_VIA(board)
                v.SetPosition(pt)
                v.SetWidth(pcbnew.F_Cu, MM(size))
                v.SetDrill(MM(hole))
                v.SetNet(gnd)
                v.SetLocked(True)
                board.Add(v)
                if holds(first):
                    got += 1
                else:
                    board.Remove(v)                 # it stands in other pieces of fill: no help here
                    GONE.append(v)
        added += got
        if not got:
            left.append((vx, vy))
    board.BuildConnectivity()
    return added, left


def text(board, s, x, y, size=0.8, ang=0, layer=pcbnew.F_SilkS):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(s)
    t.SetLayer(layer)
    size = max(size, 0.8)               # the board houses' least: 0.8 high with a 0.15 line (1.0 for the parts' names)
    t.SetTextSize(pcbnew.VECTOR2I(MM(size), MM(size)))
    t.SetTextThickness(MM(0.15))
    t.SetPosition(P(x, y))
    t.SetTextAngleDegrees(ang)
    if layer == pcbnew.B_SilkS:
        t.SetMirrored(True)
    board.Add(t)
    return t


SILK = 0.8                          # the height of a part's name on the board
# Words on the board besides the parts' names: (text, x, y, size, angle, side)
LABELS = [('CUT HERE FOR 1 BLIND', sum(C['neck'][:2]) / 2, SAW + 1.9, 1.0, 0, side) for side in 'FB']
# words that go wherever there is room, as near as can be to (x, y): the ports' numbers behind their jacks, the name
NEAR = [('PORT 1', N.FIXED['J6'][0] - 3.2, 20.0, 1.0), ('PORT 2', N.FIXED['J7'][0] + 3.2, 115.0, 1.0),
        ('PORT 3', N.FIXED['J8'][0] + 3.2, 115.0, 1.0), ('TILT V3', 10.0, 4.0, 1.0),
        ('USB', (N.FIXED['J1'][0] + N.FIXED['J2'][0]) / 2, N.FIXED['J1'][1] + 2.0, 1.0),     # the ESP's USB end
        # which way round a cell's lead goes in J5: each sign by its own pin, no further off than 3 mm
        ('-', 3.6, 63.9, 1.0, 3.0), ('+', 6.1, 63.9, 1.0, 3.0)]       # J5's pins: 1 (-) at x 3.6, 2 (+) at x 6.1
# the test holes and the spare holes are used from the floor side: their names are on the underside
HOLE_NAMES = {'J9': ('GND', 'BAT', '3V3', 'CH', 'DC'),     # CH: the charger chip's input; DC: the jack's line (longer words run off the board)
               'J10': ('3V3', 'GND', 'IO15', 'IO9')}


def hole_names(board):
    """The test and spare holes' names on the underside, each beside its hole on the side where the whole word is on
    the board and off the saw line. Returns the names that fit on neither side."""
    none = []
    edge = pcbnew.SHAPE_POLY_SET()
    edge.NewOutline()
    for px, py in N.outline_polygon():
        edge.Append(MM(px), MM(py))
    for ref, names in HOLE_NAMES.items():
        fp = next(f for f in board.GetFootprints() if f.GetReference() == ref)
        pads = sorted(fp.Pads(), key=lambda q: int(q.GetNumber()))
        along_x = abs(pads[1].GetPosition().x - pads[0].GetPosition().x) > abs(pads[1].GetPosition().y - pads[0].GetPosition().y)
        for pad, name in zip(pads, names):
            x, y = TO(pad.GetPosition().x), TO(pad.GetPosition().y)
            probe = text(board, name, x, y, 0.8, 0, pcbnew.B_SilkS)
            w = TO(probe.GetBoundingBox().GetWidth()) / 2 + TO(pad.GetSize().x) / 2 + 0.15      # clear of the hole's own pad
            board.Remove(probe)
            GONE.append(probe)
            for dx, dy, ang in (((0, w, 90), (0, -w, 90)) if along_x else ((w, 0, 0), (-w, 0, 0))):
                t = text(board, name, x + dx, y + dy, 0.8, ang, pcbnew.B_SilkS)
                bb = t.GetBoundingBox()
                bb.Inflate(MM(0.1))
                if (all(edge.Contains(pcbnew.VECTOR2I(px, py)) for px in (bb.GetLeft(), bb.GetRight()) for py in (bb.GetTop(), bb.GetBottom()))
                        and not (TO(bb.GetTop()) < STRIP[1] and TO(bb.GetBottom()) > STRIP[0])):
                    break
                board.Remove(t)                     # it would run over the board's edge: the other side
                GONE.append(t)
            else:
                none.append('%s (%s)' % (name, ref))
    return none


def silk(board):
    """Each part's name beside it where there is room clear of every solder pad, hole and other name; a part with no
    room for its name is in the list returned (the placement map in the docs shows them all). Then the port numbers,
    the cut line and the holes' names."""
    edge = pcbnew.SHAPE_POLY_SET()
    edge.NewOutline()
    for x, y in N.outline_polygon():
        edge.Append(MM(x), MM(y))
    edge.Deflate(MM(0.4), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, MM(0.01))
    taken = []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            bb = pad.GetBoundingBox()
            bb.Inflate(MM(0.15))
            taken.append(bb)
        fp.Value().SetVisible(False)
        fp.Reference().SetVisible(False)

    # each part's own box (KiCad's courtyard): a name inside another part's box would be read as that part's
    boxes = {}
    for fp in board.GetFootprints():
        bb = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if bb.GetWidth() > 0 and not fp.GetReference().startswith('H'):
            bb.Inflate(-MM(0.05))
            boxes[fp.GetReference()] = bb

    def fits(bb, own):
        corners = ((bb.GetLeft(), bb.GetTop()), (bb.GetRight(), bb.GetTop()), (bb.GetLeft(), bb.GetBottom()), (bb.GetRight(), bb.GetBottom()))
        return (all(edge.Contains(pcbnew.VECTOR2I(x, y)) for x, y in corners) and not any(bb.Intersects(t) for t in taken)
                and not any(bb.Intersects(b) for r, b in boxes.items() if r != own))

    def place(t, spots, own=None):
        for x, y, ang in spots:
            t.SetPosition(P(x, y))
            t.SetTextAngleDegrees(ang)
            bb = t.GetBoundingBox()
            if STRIP[0] - 0.3 < TO(bb.GetBottom()) and TO(bb.GetTop()) < STRIP[1] + 0.3 and C['neck'][0] - 1 < TO(bb.GetRight()):
                continue                                           # nothing printed on the saw line but the line
            if fits(bb, own):
                bb.Inflate(MM(0.1))
                taken.append(bb)
                return True
        return False

    for s_, x, y, size, ang, side in LABELS:
        t = text(board, s_, x, y, size, ang, pcbnew.F_SilkS if side == 'F' else pcbnew.B_SilkS)
        if side == 'F':
            taken.append(t.GetBoundingBox())
    for side in (pcbnew.F_SilkS, pcbnew.B_SilkS):                  # the cut line, on both sides
        ln = pcbnew.PCB_SHAPE(board)
        ln.SetShape(pcbnew.SHAPE_T_SEGMENT)
        ln.SetStart(P(C['neck'][0] + 0.3, SAW))
        ln.SetEnd(P(C['neck'][1] - 0.3, SAW))
        ln.SetLayer(side)
        ln.SetWidth(MM(0.15))
        board.Add(ln)
    none = []
    for word, wx, wy, size, *reach in NEAR:
        probe = pcbnew.PCB_TEXT(board)
        probe.SetText(word)
        probe.SetLayer(pcbnew.F_SilkS)
        probe.SetTextSize(pcbnew.VECTOR2I(MM(size), MM(size)))
        probe.SetTextThickness(MM(0.15))
        spots = sorted(((x / 2.0, y / 2.0, ang) for y in range(4, 2 * int(C['pcb_len'])) for x in range(4, 92) for ang in (0, 90)),
                       key=lambda q: (q[0] - wx) ** 2 + (q[1] - wy) ** 2)
        if reach:
            spots = [q for q in spots if q[2] == 0 and math.hypot(q[0] - wx, q[1] - wy) <= reach[0]]
        if place(probe, spots[:20000]):
            board.Add(probe)
        else:
            none.append(word)
    for fp in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
        ref = fp.GetReference()
        if ref.startswith('H'):
            continue
        t = fp.Reference()
        t.SetLayer(pcbnew.F_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(MM(SILK), MM(SILK)))
        t.SetTextThickness(MM(0.15))
        t.SetKeepUpright(True)
        bb = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if bb.GetWidth() <= 0:
            bb = fp.GetBoundingBox(False)
        x0, x1, y0, y1 = TO(bb.GetLeft()), TO(bb.GetRight()), TO(bb.GetTop()), TO(bb.GetBottom())
        cx, cy, w = (x0 + x1) / 2, (y0 + y1) / 2, SILK * 0.5 * len(ref) + 0.3
        spots = []
        for d in (0.0, 0.3, 0.7):
            spots += [(cx, y0 - 0.5 - d, 0), (cx, y1 + 0.5 + d, 0), (x0 - 0.5 - d, cy, 90), (x1 + 0.5 + d, cy, 90),
                      (x0 - w - d, cy, 0), (x1 + w + d, cy, 0), (cx, y0 - w - d, 90), (cx, y1 + w + d, 90)]
        spots = [(cx, cy, 0), (cx, cy, 90)] + spots               # in its own outline first
        t.SetVisible(True)
        if not place(t, spots, ref):
            t.SetVisible(False)
            none.append(ref)
    return none + hole_names(board)


WIDTH = copper_v3.WIDTH
PASSES = 60
TRIES = 16                          # Freerouting runs at most, each with its own seed
SIDE_BY_SIDE = 4
FIRST = []                  # the seeds that gave a board with no fault last time: tried first


def um(v):
    return '%d' % round(v * 1000)


def specctra(board, text):
    """KiCad's Specctra export, changed in three ways: the routing area ends EDGE inside the board's edge, no copper
    comes within HOLE_KEEP of a screw hole's center, and each net has its own track width."""
    area = pcbnew.SHAPE_POLY_SET()
    area.NewOutline()
    for x, y in N.outline_polygon():
        area.Append(MM(x), MM(y))
    area.Deflate(MM(EDGE - CLEAR), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, MM(0.01))
    line = area.Outline(0)
    pts = [line.CPoint(k) for k in range(line.PointCount())]
    pts.append(pts[0])
    path = '(boundary\n      (path pcb 0 %s)\n    )' % ' '.join('%s %s' % (um(TO(p.x)), um(-TO(p.y))) for p in pts)
    a = text.index('(boundary')
    b = min(i for i in (text.find('(keepout', a), text.find('(via ', a)) if i > 0)
    holes = ''
    for fp in board.GetFootprints():
        if fp.GetReference().startswith('H'):
            x, y = TO(fp.GetPosition().x), TO(fp.GetPosition().y)
            for layer in ('F.Cu', 'B.Cu'):
                holes += '(keepout "" (circle %s %s %s %s))\n    ' % (layer, um(2 * (HOLE_KEEP - CLEAR)), um(x), um(-y))
    for layer in ('F.Cu', 'B.Cu'):                   # the strip at the saw line: only the hand-laid lanes pass
        for x0, x1 in strip_blocks(layer, CLEAR + 0.1):
            holes += '(keepout "" (polygon %s 0 %s))\n    ' % (layer, ' '.join('%s %s' % (um(x), um(-y)) for x, y in (
                (x0, STRIP[0] + 0.2), (x1, STRIP[0] + 0.2), (x1, STRIP[1] - 0.2), (x0, STRIP[1] - 0.2), (x0, STRIP[0] + 0.2))))
    # the back is kept free of tracks under the charger chip's ground pin, so the ground fill there is whole and the
    # vias that carry the chip's heat to it have somewhere to land
    for fp in board.GetFootprints():
        if fp.GetReference() == 'U1':
            for pad in fp.Pads():
                if pad.GetNumber() == '5':
                    x, y = TO(pad.GetPosition().x), TO(pad.GetPosition().y)
                    holes += '(keepout "" (polygon B.Cu 0 %s))\n    ' % ' '.join('%s %s' % (um(px), um(-py)) for px, py in (
                        (x - HEAT, y - HEAT), (x + HEAT, y - HEAT), (x + HEAT, y + HEAT), (x - HEAT, y + HEAT), (x - HEAT, y - HEAT)))
    text = text[:a] + path + '\n    ' + holes + text[b:]
    small, big = '"Via[0-1]_%d:%d_um"' % (VIA * 1000, VIA_HOLE * 1000), '"Via[0-1]_%d:%d_um"' % (PVIA * 1000, PVIA_HOLE * 1000)
    assert '(via %s)' % small in text and '(padstack %s' % small in text, 'the via is not the one expected'
    text = text.replace('(via %s)' % small, '(via %s %s)' % (small, big))
    k = text.index('(padstack %s' % small)
    text = (text[:k] + '(padstack %s\n      (shape (circle F.Cu %d))\n      (shape (circle B.Cu %d))\n      (attach off)\n    )\n    ' % (
        big, PVIA * 1000, PVIA * 1000) + text[k:])
    m = re.search(r'\(class kicad_default (.*?)\(circuit', text, re.S)
    names = re.findall(r'"[^"]*"|\S+', m.group(1))
    by_w = {}
    for n in names:
        by_w.setdefault((WIDTH.get(n, 0.2), n.strip('"') in POWER), []).append(n)
    classes = ''
    for (w, power), ns in sorted(by_w.items()):
        classes += ('(class %s %s\n      (circuit\n        (use_via %s)\n      )\n      (rule\n        (width %s)\n'
                    '        (clearance %s)\n      )\n    )\n    ') % ('kicad_default' if (w, power) == (0.2, False) else 'w%s%s' % (um(w), 'p' * power),
                                                                    ' '.join(ns), big if power else small, um(w), um(CLEAR))
    return text[:m.start()] + classes.rstrip() + '\n  )\n  ' + text[text.index('(wiring'):]


def route(verbose):
    """Lay the copper with Freerouting (freerouting.org, needs Java). Freerouting's result depends on the order it
    takes the nets in, and not every result will do (see faults()), so several runs are made side by side, each with
    its own seed, until one has no fault. The board is saved with that copper. Returns its faults (none, if it worked)."""
    if not JAVA or not os.path.exists(JAR):
        sys.exit('Freerouting is needed for the copper: Java (brew install openjdk) and %s' % JAR)
    with tempfile.TemporaryDirectory() as d:
        pcb, dsn = os.path.join(d, 'v3.kicad_pcb'), os.path.join(d, 'v3.dsn')
        board = build()
        keepout_zones(board)
        lane_tracks(board)
        board.Save(pcb)
        if not pcbnew.ExportSpecctraDSN(pcbnew.LoadBoard(pcb), dsn):
            sys.exit('KiCad could not write the Specctra file')
        text = specctra(board, open(dsn).read())
        open(dsn, 'w').write(text)
        bad = ['Freerouting was not run']
        order = FIRST + [k for k in range(1, TRIES + 1) if k not in FIRST]
        for first in range(0, len(order), SIDE_BY_SIDE):
            seeds = order[first:first + SIDE_BY_SIDE]
            jobs = [subprocess.Popen([JAVA[0], '-Djava.awt.headless=true', '-jar', JAR, '-de', dsn, '-do', os.path.join(d, '%d.ses' % k),
                                      '--gui.enabled=false', '--router.autorouter.max_passes=%d' % PASSES,
                                      '--router.autorouter.item_order_seed=%d' % k, '--router.max_threads=2',
                                      # no thinning of a track to 0.15 mm to squeeze it through
                                      '--router.automatic_neckdown=false', '--router.autorouter.start_necked=false'],
                                     stdout=open(os.path.join(d, '%d.log' % k), 'w'), stderr=subprocess.STDOUT, cwd=d) for k in seeds]
            for job in jobs:
                job.wait()
            for k in seeds:
                log, ses = open(os.path.join(d, '%d.log' % k)).read(), os.path.join(d, '%d.ses' % k)
                if verbose:
                    print(log)
                done = re.findall(r'Auto-routing stage completed.*?\((\d+) unrouted and (\d+) violations?\)', log)
                if not done or not os.path.exists(ses):
                    sys.exit('Freerouting did not finish:\n' + log[-2000:])
                b = pcbnew.LoadBoard(pcb)
                if not pcbnew.ImportSpecctraSES(b, ses):
                    sys.exit('KiCad could not read the routed session')
                lane_tracks(b)
                b.Save(PCB)
                bad = faults()
                print('seed %d: left open by Freerouting: %s; %s' % (k, done[-1][0], '; '.join(bad) or 'no faults'), flush=True)
                if not bad:
                    return []
    return bad


ROUTED = os.path.join(tempfile.gettempdir(), 'tilt-controller-v3-routed.kicad_pcb')     # the copper as Freerouting left it
KICAD_CLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
# the two courtyard rules are off for this board: a courtyard is a plain box round a part and its pads, and the parts
# here stand closer than boxes allow. Whether the parts' real shapes clear each other is the fit study's check
# The rules KiCad's check holds the board to. They are in the project file, which is where kicad-cli reads them: set
# on the board in code, they never reached the check.
RULES = dict(min_clearance=CLEAR, min_track_width=0.2, min_via_diameter=VIA, min_via_annular_width=0.15,
             min_through_hole_diameter=VIA_HOLE, min_copper_edge_clearance=0.5, min_hole_to_hole=0.5, min_hole_clearance=0.25,
             min_text_height=0.8, min_text_thickness=0.15)
PROJECT = {'meta': {'filename': 'controller-v3.kicad_pro', 'version': 1},
           'board': {'design_settings': {'rules': RULES,
                                         'rule_severities': {'courtyards_overlap': 'ignore', 'pth_inside_courtyard': 'ignore',
                                                             'hole_to_hole': 'error', 'copper_sliver': 'warning'}}},
           'net_settings': {'classes': [dict(name='Default', clearance=CLEAR, track_width=0.2, via_diameter=VIA, via_drill=VIA_HOLE)]}}


def pictures():
    """The saved board drawn: both sides in 3D, and the placement map (every part's outline with its name, from KiCad's
    own drawing layer: the names that have no room on the board itself are all on it)."""
    for side in ('top', 'bottom'):
        subprocess.run([KICAD_CLI, 'pcb', 'render', '--side', side, '--width', '1600', '--height', '2400', '--quality', 'basic',
                        '-o', os.path.join(OUT, 'render-%s.png' % side), PCB], capture_output=True, text=True)
    subprocess.run([KICAD_CLI, 'pcb', 'export', 'svg', '--layers', 'F.Fab,Edge.Cuts', '--exclude-drawing-sheet', '--page-size-mode', '2',
                    '--black-and-white', '-o', os.path.join(OUT, 'placement.svg'), PCB], capture_output=True, text=True)
    write_project()


def write_project():
    """The project file as PROJECT has it. KiCad writes its own (every rule at its default) when a board is saved from
    Python, so this is written again before each check and after the last save."""
    with open(os.path.join(OUT, 'controller-v3.kicad_pro'), 'w') as f:
        json.dump(PROJECT, f, indent=1)
        f.write('\n')


STEP = os.path.join(tempfile.gettempdir(), 'tilt-controller-v3.step')     # where the fit study looks for it


def step(path=STEP):
    """The saved board as a 3D model (the board with its holes, and KiCad's model of every part that has one), for the
    fit study. Beside it, a list of the parts KiCad has no model for. Returns that list."""
    run = subprocess.run([KICAD_CLI, 'pcb', 'export', 'step', '--subst-models', '--no-dnp', '--user-origin', '0x0mm', '-f', '-o', path, PCB],
                         capture_output=True, text=True)
    none = sorted(ln.split()[-1].rstrip('.') for ln in (run.stdout + run.stderr).splitlines() if ln.startswith('Could not add 3D model'))
    if not os.path.exists(path):
        sys.exit('kicad-cli made no 3D model:\n' + (run.stdout + run.stderr)[-1000:])
    with open(path + '.txt', 'w') as f:
        f.write(' '.join(none))
    write_project()
    return none


ORDER = os.path.join(OUT, 'gerbers')
ORDER_ZIP = os.path.join(OUT, 'controller-v3-gerbers.zip')
ORDER_LAYERS = ('F.Cu', 'B.Cu', 'F.Mask', 'B.Mask', 'F.SilkS', 'B.SilkS', 'Edge.Cuts')
ORDER_FILES = ['controller-v3-' + n for n in ('F_Cu.gtl', 'B_Cu.gbl', 'F_Mask.gts', 'B_Mask.gbs', 'F_Silkscreen.gto',
                                               'B_Silkscreen.gbo', 'Edge_Cuts.gm1', 'PTH.drl', 'NPTH.drl')]


def board_hash():
    """The saved board file's SHA-256: the order files carry it, so files made from an older board are found."""
    return hashlib.sha256(open(PCB, 'rb').read()).hexdigest()


def holes_of(board):
    """{(drill mm, plated?): count} over every pad and via."""
    n = {}
    for f in board.GetFootprints():
        for q in f.Pads():
            d = q.GetDrillSize()
            if d.x > 0:
                k = (round(TO(min(d.x, d.y)), 2), q.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH)
                n[k] = n.get(k, 0) + 1
    for t in board.GetTracks():
        if t.Type() == pcbnew.PCB_VIA_T:
            k = (round(TO(t.GetDrillValue()), 2), True)
            n[k] = n.get(k, 0) + 1
    return n


def order():
    """The files a board house needs, from the saved board: Gerbers for both coppers, both masks, both prints and the
    outline, and the drill files (plated and unplated apart), in gerbers/ and zipped. Beside them order.json: the board
    file's hash and what to type into the order form. Returns that record."""
    shutil.rmtree(ORDER, ignore_errors=True)
    os.makedirs(ORDER)
    runs = [subprocess.run([KICAD_CLI, 'pcb', 'export', 'gerbers', '-o', ORDER + os.sep, '--layers', ','.join(ORDER_LAYERS),
                            '--subtract-soldermask', '--no-netlist', PCB], capture_output=True, text=True),
            subprocess.run([KICAD_CLI, 'pcb', 'export', 'drill', '-o', ORDER + os.sep, '--format', 'excellon', '--excellon-units', 'mm',
                            '--excellon-separate-th', '--generate-map', '--map-format', 'gerberx2', PCB], capture_output=True, text=True)]
    write_project()
    lost = [f for f in ORDER_FILES if not os.path.exists(os.path.join(ORDER, f)) or os.path.getsize(os.path.join(ORDER, f)) < 200]
    if lost:
        sys.exit('kicad-cli did not write %s:\n%s' % (', '.join(lost), ''.join(r.stdout + r.stderr for r in runs)[-1500:]))
    job = os.path.join(ORDER, 'controller-v3-job.gbrjob')
    if os.path.exists(job):
        os.remove(job)                                      # it names layers that are not sent
    board = pcbnew.LoadBoard(PCB)
    box = board.GetBoardEdgesBoundingBox()
    hs = holes_of(board)
    tracks = [t for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T]
    rec = {'board file sha256': board_hash(),
           'size mm': [round(TO(box.GetWidth()) - 0.1, 2), round(TO(box.GetHeight()) - 0.1, 2)],
           'layers': 2, 'thickness mm': 1.6, 'copper': '1 oz',
           'smallest track mm': round(min(TO(t.GetWidth()) for t in tracks), 3),
           'smallest gap mm (the rule)': RULES['min_clearance'],
           'smallest hole mm': min(d for d, _ in hs),
           'holes': {'%.2f %s' % (d, 'plated' if pl else 'not plated'): n for (d, pl), n in sorted(hs.items())},
           'files': sorted(os.listdir(ORDER))}
    with open(os.path.join(OUT, 'order.json'), 'w') as f:
        json.dump(rec, f, indent=1)
        f.write('\n')
    if os.path.exists(ORDER_ZIP):
        os.remove(ORDER_ZIP)
    with zipfile.ZipFile(ORDER_ZIP, 'w', zipfile.ZIP_DEFLATED) as z:
        for f in sorted(os.listdir(ORDER)):
            z.write(os.path.join(ORDER, f), f)
    return rec


def drc():
    """KiCad's design-rule check of a saved board: {'violations': [...], 'unconnected_items': [...], ...}."""
    write_project()
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, 'drc.json')
        subprocess.run([KICAD_CLI, 'pcb', 'drc'] + ['--schematic-parity', '--severity-all', '--format', 'json', '-o', out, PCB],
                       capture_output=True, text=True)
        return json.load(open(out))


def without_tracks(net='GND'):
    """Is the net still whole with every one of its tracks taken out, on fills and vias alone? KiCad's check of a
    copy of the board without them: the connections it then reports open (none, if the fills carry the net alone)."""
    write_project()
    text = open(PCB).read()
    cut = re.sub(r'\n\t\(segment\n(?:\t\t.*\n)*?\t\)', lambda m: '' if '(net "%s")' % net in m.group(0) else m.group(0), text)
    assert cut != text, 'no %s track found to take out' % net
    with tempfile.TemporaryDirectory() as d:
        for name in os.listdir(OUT):
            if name.endswith(('.kicad_pro', '.kicad_sch')) or name in ('fp-lib-table', 'sym-lib-table'):
                shutil.copy(os.path.join(OUT, name), d)
        with open(os.path.join(d, 'controller-v3.kicad_pcb'), 'w') as f:
            f.write(cut)
        out = os.path.join(d, 'drc.json')
        subprocess.run([KICAD_CLI, 'pcb', 'drc', '--severity-all', '--format', 'json', '-o', out, os.path.join(d, 'controller-v3.kicad_pcb')],
                       capture_output=True, text=True)
        # a piece of fill that only a track held shows up too, with no pad in it: what counts is a pad left alone
        return [' / '.join(i['description'] for i in v['items']) for v in json.load(open(out)).get('unconnected_items', [])
                if any('pad' in i['description'].lower() for i in v['items'])]


def lone_vias(board=None):
    """{net: [(x, y)]}: every via that a net hangs on, found by taking each via out in turn and asking KiCad whether
    the net is still whole (fills counted)."""
    board = board or pcbnew.LoadBoard(PCB)
    board.BuildConnectivity()
    assert board.GetConnectivity().GetUnconnectedCount(False) == 0, 'the board has open connections'
    out = {}
    for v in [t for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]:
        board.Remove(v)
        board.BuildConnectivity()
        if board.GetConnectivity().GetUnconnectedCount(False):
            out.setdefault(v.GetNetname(), []).append((round(TO(v.GetPosition().x), 2), round(TO(v.GetPosition().y), 2)))
        board.Add(v)
    board.BuildConnectivity()
    return out


def ground_faults():
    """Faults of the finished board's ground: not whole on its fills alone, or hanging on one via somewhere."""
    return (['ground is not whole on its fills alone: ' + q for q in without_tracks()]
            + ['ground hangs on one via at (%.2f, %.2f)' % q for q in lone_vias().get('GND', [])])


def errors(report):
    return [v for k in ('violations', 'unconnected_items', 'schematic_parity') for v in report.get(k, []) if v['severity'] == 'error']


def solid_where_starved(board):
    """A ground pad that the fill reaches with one spoke only gets a solid join to the fill instead (it has its own
    track as well). Returns the pads changed."""
    changed = []
    for _ in range(4):
        starved = set()
        for v in drc()['violations']:
            if v['type'] == 'starved_thermal':
                for i in v['items']:
                    m = re.match(r'PTH pad (\S+) \[GND\] of (\S+)', i['description'])
                    if m:
                        starved.add((m.group(2), m.group(1)))
        if not starved:
            break
        for fp in board.GetFootprints():
            for pad in fp.Pads():
                if (fp.GetReference(), pad.GetNumber()) in starved:
                    pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
        changed += sorted(starved)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        board.Save(PCB)
    return changed


def faults():
    """What copper_v3.py finds in the saved board, as lines of text: a pad not joined by tracks, a main-board net that
    the saw would cut, a track thinner than asked for (Freerouting sometimes thins one to 0.15 mm to squeeze it through)."""
    c = copper_v3.read(PCB)
    out = ['not joined: %s %s' % kv for kv in copper_v3.broken(c).items()]
    out += ['cut by sawing the end section off: %s %s' % kv for kv in copper_v3.broken(c, C['main_len']).items()]
    out += ['thinned track: %s' % n for n in copper_v3.thin(c, WIDTH)]
    out += ['small via on a power net: %s' % n for n in copper_v3.small_vias(c)]
    want = sorted((net, layer, round(x, 2), LANE_W.get(net, WIDTH.get(net, 0.2))) for net, layer, x in LANES if net != 'GND')
    got = sorted((q[0], q[1], round(q[2], 2), round(q[3], 2)) for q in copper_v3.crossing(c, SAW) if q[0] != 'GND')         # a doubled track would show twice
    return out + (['at the saw line: %s, not the hand-laid lanes' % got] if got != want else [])


def main():
    os.makedirs(OUT, exist_ok=True)
    write_project()
    if '--finish' in sys.argv and '--saved' in sys.argv:           # the saved board's own tracks, finished again
        routed_from_saved()
    if '--finish' in sys.argv and os.path.exists(ROUTED):          # the last routing again: fills, vias, labels only
        shutil.copy(ROUTED, PCB)
        bad = faults()
    else:
        bad = route('-v' in sys.argv)
        shutil.copy(PCB, ROUTED)
    skip = set()
    for _ in range(6):
        # A ground via is put where both fills have room for it. Now and then the piece of fill it stands in turns out
        # to be joined to nothing else and is taken away, which leaves the via alone: the board is then made again
        # from the routed copper without that via.
        shutil.copy(ROUTED, PCB)
        b = pcbnew.LoadBoard(PCB)
        if sum(z.GetIsRuleArea() and z.GetDoNotAllowTracks() for z in b.Zones()) != len(base_rects()):
            sys.exit('the routed board has lost the keep-outs under the contacts\' bases: lay the copper again')
        for t in list(b.GetTracks()):                  # a track shorter than 0.02 mm: the routing program leaves a few
            if t.Type() != pcbnew.PCB_VIA_T and TO(t.GetLength()) < 0.02:
                b.Remove(t)
                GONE.append(t)
        moved = move_tracks(b)
        tracks = list(b.GetTracks())
        vias = sum(t.Type() == pcbnew.PCB_VIA_T for t in tracks)
        strip_zones(b)
        zones = power_fills(b)
        pcbnew.ZONE_FILLER(b).Fill(b.Zones())
        twins, lone = twin_vias(b)
        stitched = gnd_zones(b, skip)
        unnamed = silk(b)
        b.Save(PCB)
        solid = solid_where_starved(b)
        alone = {(round(i['pos']['x'], 2), round(i['pos']['y'], 2)) for v in drc().get('unconnected_items', []) for i in v['items']
                 if i['description'].startswith('Via [GND]')}
        if not alone - skip:
            break
        skip |= alone
    print('%d track segments, %d vias' % (len(tracks) - vias, vias))
    print('tracks moved by hand: %s' % ('; '.join(moved) or 'none'))
    print('power lines widened with fill: %d zones' % zones)
    print('power vias given a second via beside them: %d; with no room for one: %s' % (twins, ', '.join(lone) or 'none'))
    print('ground vias joining the two fills: %d (%d left out: their piece of fill joined nothing)' % (stitched, len(skip)))
    u1 = next((TO(q.GetPosition().x), TO(q.GetPosition().y)) for f in b.GetFootprints() if f.GetReference() == 'U1' for q in f.Pads() if q.GetNumber() == '5')
    near = [math.hypot(TO(t.GetPosition().x) - u1[0], TO(t.GetPosition().y) - u1[1]) for t in b.GetTracks()
            if t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == 'GND']
    print('ground vias within 3 / 5 mm of the charger chip\'s ground pin: %d / %d' % (sum(d < 3 for d in near), sum(d < 5 for d in near)))
    print('parts with no room for their name on the board (see the placement map): %s' % (' '.join(unnamed) or 'none'))
    print('ground pads joined solid to the fill:', ' '.join('%s-%s' % q for q in solid) or 'none')
    left = errors(drc())
    for v in left:
        print('DRC:', v['type'], v['description'], [i['description'] for i in v['items']])
    bad += ground_faults()
    lone_ = lone_vias()
    print('power lines that still hang on one via: %s' % (', '.join('%s (%.1f, %.1f)' % ((n,) + q) for n in sorted(lone_) if n in POWER for q in lone_[n]) or 'none'))
    for q in bad:
        print('copper fault:', q)
    print('saved %s; DRC errors: %d; copper faults: %d' % (PCB, len(left), len(bad)))
    return 1 if bad or left else 0


if __name__ == '__main__':
    if '--pictures' in sys.argv:           # the saved board's pictures and placement map
        pictures()
        sys.exit(0)
    if '--step' in sys.argv:               # the saved board's 3D model, for the fit study
        print('wrote %s; no 3D model in KiCad for: %s' % (STEP, ' '.join(step()) or 'none'))
        sys.exit(0)
    if '--check' in sys.argv or '--order' in sys.argv:      # the saved board only: no routing
        _r = drc()
        _e, _f = errors(_r), faults() + ground_faults()
        print('DRC errors: %d; copper faults: %d' % (len(_e), len(_f)))
        for _v in _e:
            print(' ', _v['type'], _v['description'], [i['description'] for i in _v.get('items', [])])
        for _v in _f:
            print(' ', _v)
        if _e or _f:
            sys.exit(1)
        if '--order' in sys.argv:          # the order files, only from a board with no fault
            print(json.dumps(order(), indent=1))
        sys.exit(0)
    sys.exit(main())
