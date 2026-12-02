"""Build the controller PCB v3 in KiCad from netlist_v3.py: outline, parts at the fit study's places, nets, copper,
ground fills, silkscreen. Run with KiCad's Python (after footprints_v3.py and schematic_v3.py):

  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 hardware/pcb/board_v3.py

Coordinates in mm: x across from the room-side edge, y along from end A (port 1, the reset button, the DC jack), seen
from the parts' side. All parts are on the top. Nearly all are through-hole, so their legs join both copper sides.
"""
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile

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
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_AREA)        # a scrap of fill joined to one pad is no use
        z.SetMinIslandArea(MM(1) * MM(1) * 12)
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


WIDTH = copper_v3.WIDTH
PASSES = 60
TRIES = 16                          # Freerouting runs at most, each with its own seed
SIDE_BY_SIDE = 4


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
    text = text[:a] + path + '\n    ' + holes + text[b:]
    m = re.search(r'\(class kicad_default (.*?)\(circuit', text, re.S)
    names = re.findall(r'"[^"]*"|\S+', m.group(1))
    via = re.search(r'\(use_via ("[^"]*")\)', text).group(1)
    by_w = {}
    for n in names:
        by_w.setdefault(WIDTH.get(n, 0.2), []).append(n)
    classes = ''
    for w, ns in sorted(by_w.items()):
        classes += ('(class %s %s\n      (circuit\n        (use_via %s)\n      )\n      (rule\n        (width %s)\n'
                    '        (clearance %s)\n      )\n    )\n    ') % ('kicad_default' if w == 0.2 else 'w' + um(w), ' '.join(ns), via, um(w), um(CLEAR))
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
        board.Save(pcb)
        if not pcbnew.ExportSpecctraDSN(pcbnew.LoadBoard(pcb), dsn):
            sys.exit('KiCad could not write the Specctra file')
        text = specctra(board, open(dsn).read())
        open(dsn, 'w').write(text)
        bad = ['Freerouting was not run']
        for first in range(1, TRIES + 1, SIDE_BY_SIDE):
            seeds = list(range(first, min(first + SIDE_BY_SIDE, TRIES + 1)))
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
                done = re.findall(r'Auto-routing stage completed.*?\((\d+) unrouted and (\d+) violations\)', log)
                if not done or not os.path.exists(ses):
                    sys.exit('Freerouting did not finish:\n' + log[-2000:])
                b = pcbnew.LoadBoard(pcb)
                if not pcbnew.ImportSpecctraSES(b, ses):
                    sys.exit('KiCad could not read the routed session')
                b.Save(PCB)
                bad = faults()
                print('seed %d: left open by Freerouting: %s; %s' % (k, done[-1][0], '; '.join(bad) or 'no faults'), flush=True)
                if not bad:
                    return []
    return bad


KICAD_CLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
# the two courtyard rules are off for this board: a courtyard is a plain box round a part and its pads, and the parts
# here stand closer than boxes allow. Whether the parts' real shapes clear each other is the fit study's check
PROJECT = {'meta': {'filename': 'controller-v3.kicad_pro', 'version': 1},
           'board': {'design_settings': {'rule_severities': {'courtyards_overlap': 'ignore', 'pth_inside_courtyard': 'ignore'}}}}


def drc():
    """KiCad's design-rule check of a saved board: {'violations': [...], 'unconnected_items': [...], ...}."""
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, 'drc.json')
        subprocess.run([KICAD_CLI, 'pcb', 'drc'] + ['--schematic-parity', '--severity-all', '--format', 'json', '-o', out, PCB],
                       capture_output=True, text=True)
        return json.load(open(out))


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
    return out + ['thinned track: %s' % n for n in copper_v3.thin(c, WIDTH)]


def main():
    os.makedirs(OUT, exist_ok=True)
    json.dump(PROJECT, open(os.path.join(OUT, 'controller-v3.kicad_pro'), 'w'), indent=1)
    bad = route('-v' in sys.argv)
    b = pcbnew.LoadBoard(PCB)
    tracks = list(b.GetTracks())
    vias = sum(t.Type() == pcbnew.PCB_VIA_T for t in tracks)
    print('%d track segments, %d vias' % (len(tracks) - vias, vias))
    gnd_zones(b)
    silk(b)
    b.Save(PCB)
    solid = solid_where_starved(b)
    print('ground pads joined solid to the fill:', ' '.join('%s-%s' % p for p in solid) or 'none')
    left = errors(drc())
    for v in left:
        print('DRC:', v['type'], v['description'], [i['description'] for i in v['items']])
    print('saved %s; DRC errors: %d; copper faults: %d' % (PCB, len(left), len(bad)))
    return 1 if bad or left else 0


if __name__ == '__main__':
    if '--check' in sys.argv:              # the saved board only: no routing
        _e, _f = errors(drc()), faults()
        print('DRC errors: %d; copper faults: %d' % (len(_e), len(_f)))
        for _v in _e:
            print(' ', _v['type'], _v['description'], [i['description'] for i in _v['items']])
        for _v in _f:
            print(' ', _v)
        sys.exit(1 if _e or _f else 0)
    sys.exit(main())
