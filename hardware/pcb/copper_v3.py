"""PCB v3: read the board file's copper and say, without KiCad, whether every pad is joined to its net.

KiCad's own check says the same of the whole board. This one is a second opinion that shares none of its code, it
runs in the tests on any machine, and it answers a question KiCad cannot: is the main board still whole when the end
section (ports 2 and 3) is sawn off? A track of the main board that ran out over the end section and back would be
cut by the saw.

It counts tracks and vias only. The ground fills are left out, so ground has to be joined by its own tracks too.

    python3 hardware/pcb/copper_v3.py        prints what it finds; exit code 1 if a pad is not joined
"""
import math
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, 'controller-v3', 'controller-v3.kicad_pcb')
# track widths (mm); every other net is 0.2. The cell's line and the motors' lines are wide; 0.4 mm carries the
# charger's 0.55 A. Ground has its own thin tracks to every pad; the two ground fills on top of them carry the
# motors' current
WIDTH = {'VBAT': 0.6, 'CELL+': 0.8, 'CELL_F': 0.8, 'GND': 0.3, 'DCIN': 0.4, 'VPROT': 0.4, 'CHG_IN': 0.4,
         '+3V3': 0.4, '+3V3_T': 0.4, 'VBAT_T': 0.6, 'P1_VBAT': 0.5, 'P2_VBAT': 0.5, 'P3_VBAT': 0.5}
POWER_VIA = 1.0                 # a via on any of these nets but ground is at least this wide
TOKEN = re.compile(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()]+')


def parse(text):
    """An s-expression as nested lists; strings keep no quotes."""
    stack = [[]]
    for t in TOKEN.findall(text):
        if t == '(':
            stack.append([])
        elif t == ')':
            done = stack.pop()
            stack[-1].append(done)
        else:
            stack[-1].append(t[1:-1] if t[0] == '"' else t)
    return stack[0][0]


def get(node, key):
    for n in node:
        if isinstance(n, list) and n and n[0] == key:
            return n
    return None


def read(path=PCB):
    """{'pads': [...], 'tracks': [...], 'vias': [...], 'places': {ref: (x, y)}} in mm. A pad: ref, num, net, x, y,
    r (half its narrow side), layers. A track: net, layer, x0, y0, x1, y1, w. A via: net, x, y, r."""
    with open(path) as f:
        top = parse(f.read())
    pads, tracks, vias, places = [], [], [], {}
    for n in top:
        if not isinstance(n, list):
            continue
        if n[0] == 'footprint':
            at = get(n, 'at')
            fx, fy, rot = float(at[1]), float(at[2]), math.radians(float(at[3]) if len(at) > 3 else 0.0)
            ref = [p[2] for p in n if isinstance(p, list) and p[0] == 'property' and p[1] == 'Reference'][0]
            places[ref] = (fx, fy)
            for p in n:
                if isinstance(p, list) and p[0] == 'pad' and get(p, 'net'):
                    a, size, layers = get(p, 'at'), get(p, 'size'), get(p, 'layers')[1:]
                    dx, dy = float(a[1]), float(a[2])
                    # KiCad turns a footprint counter-clockwise on a screen whose y points down
                    x = fx + dx * math.cos(rot) + dy * math.sin(rot)
                    y = fy - dx * math.sin(rot) + dy * math.cos(rot)
                    both = p[2] == 'thru_hole' or '*.Cu' in layers
                    pads.append(dict(ref=ref, num=p[1], net=get(p, 'net')[-1], x=x, y=y, r=min(float(size[1]), float(size[2])) / 2,
                                     layers=('F.Cu', 'B.Cu') if both else tuple(k for k in layers if k.endswith('.Cu'))))
        elif n[0] == 'segment':
            s, e = get(n, 'start'), get(n, 'end')
            tracks.append(dict(net=get(n, 'net')[-1], layer=get(n, 'layer')[1], x0=float(s[1]), y0=float(s[2]), x1=float(e[1]),
                               y1=float(e[2]), w=float(get(n, 'width')[1])))
        elif n[0] == 'via':
            a = get(n, 'at')
            vias.append(dict(net=get(n, 'net')[-1], x=float(a[1]), y=float(a[2]), r=float(get(n, 'size')[1]) / 2))
        elif n[0] == 'arc':
            raise ValueError('an arc track: this check knows straight tracks only')
    return dict(pads=pads, tracks=tracks, vias=vias, places=places)


def point_to_track(x, y, t):
    dx, dy = t['x1'] - t['x0'], t['y1'] - t['y0']
    L2 = dx * dx + dy * dy
    k = 0.0 if L2 == 0 else max(0.0, min(1.0, ((x - t['x0']) * dx + (y - t['y0']) * dy) / L2))
    return math.hypot(x - t['x0'] - k * dx, y - t['y0'] - k * dy)


def _cross(a, b):
    def side(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
    p1, p2, p3, p4 = (a['x0'], a['y0']), (a['x1'], a['y1']), (b['x0'], b['y0']), (b['x1'], b['y1'])
    return side(p1, p2, p3) * side(p1, p2, p4) < 0 and side(p3, p4, p1) * side(p3, p4, p2) < 0


def tracks_touch(a, b):
    """Two tracks on one layer share copper: an end of one lies inside the other, or they cross."""
    reach = (a['w'] + b['w']) / 2 - 0.01
    return (_cross(a, b) or min(point_to_track(a['x0'], a['y0'], b), point_to_track(a['x1'], a['y1'], b),
                                point_to_track(b['x0'], b['y0'], a), point_to_track(b['x1'], b['y1'], a)) < reach)


def groups(copper, saw_at=None):
    """{net: [the pads joined to each other, as 'R1-2', ...]} with one list per piece of the net. saw_at (mm along
    the board): leave out every pad, track and via past that line, as a saw there would."""
    def keep(ys):
        return saw_at is None or max(ys) <= saw_at
    out = {}
    for net in sorted({p['net'] for p in copper['pads']}):
        if net.startswith('unconnected-'):
            continue
        pads = [p for p in copper['pads'] if p['net'] == net and keep([p['y']])]
        tracks = [t for t in copper['tracks'] if t['net'] == net and keep([t['y0'], t['y1']])]
        vias = [v for v in copper['vias'] if v['net'] == net and keep([v['y']])]
        items = [('pad', p) for p in pads] + [('track', t) for t in tracks] + [('via', v) for v in vias]
        parent = list(range(len(items)))

        def find(k):
            while parent[k] != k:
                parent[k] = parent[parent[k]]
                k = parent[k]
            return k
        for i, (ka, a) in enumerate(items):
            for j in range(i + 1, len(items)):
                kb, b = items[j]
                if ka == 'track' and kb == 'track':
                    hit = a['layer'] == b['layer'] and tracks_touch(a, b)
                elif ka == 'pad' and kb == 'track':                    # a track must reach in to the pad's narrow half-width
                    hit = b['layer'] in a['layers'] and point_to_track(a['x'], a['y'], b) < a['r']
                elif ka == 'track' and kb == 'via':
                    hit = point_to_track(b['x'], b['y'], a) < b['r']
                elif ka == 'pad' and kb == 'via':
                    hit = math.hypot(a['x'] - b['x'], a['y'] - b['y']) < a['r']
                elif ka == 'via' and kb == 'via':
                    hit = math.hypot(a['x'] - b['x'], a['y'] - b['y']) < a['r']
                else:
                    hit = False                                        # pad to pad: never, each pad is its own leg
                if hit:
                    parent[find(i)] = find(j)
        by = {}
        for k, (kind, it) in enumerate(items):
            if kind == 'pad':
                by.setdefault(find(k), []).append('%s-%s' % (it['ref'], it['num']))
        if by:
            out[net] = sorted(by.values(), key=lambda g: (-len(g), g))
    return out


def broken(copper, saw_at=None):
    """{net: its pieces} for the nets that are in more than one piece."""
    return {net: g for net, g in groups(copper, saw_at).items() if len(g) > 1}


def thin(copper, widths=WIDTH, default=0.2):
    """Nets with a track narrower than asked for."""
    return sorted({t['net'] for t in copper['tracks'] if t['w'] < widths.get(t['net'], default) - 0.001})


def fills(path=PCB):
    """The copper fills as KiCad stored them: [(net, layer, [(x, y), ...])], one per piece."""
    with open(path) as f:
        top = parse(f.read())
    out = []
    for n in top:
        if n[0] == 'zone':
            net = (get(n, 'net_name') or get(n, 'net') or [None, ''])[-1]
            for f in n:
                if isinstance(f, list) and f[0] == 'filled_polygon':
                    out.append((net, get(f, 'layer')[1], [(float(q[1]), float(q[2])) for q in get(f, 'pts')[1:] if q[0] == 'xy']))
    return out


def fill_crossings(pieces, y):
    """Where fill crosses the line y: [(net, layer, x from, x to)], from each piece's outline."""
    out = []
    for net, layer, pts in pieces:
        xs = sorted(a[0] + (y - a[1]) / (b[1] - a[1]) * (b[0] - a[0]) for a, b in zip(pts, pts[1:] + pts[:1])
                    if min(a[1], b[1]) <= y < max(a[1], b[1]))
        out += [(net, layer, round(xs[k], 3), round(xs[k + 1], 3)) for k in range(0, len(xs) - 1, 2)]
    return sorted(out, key=lambda q: (q[1], q[2]))


def small_vias(copper, widths=WIDTH, least=POWER_VIA, second=0.8, near=3.0):
    """Power nets with a via smaller than a power net's via (its barrel would be the line's narrowest point). A second
    via beside a full-size one of the same net (within `near` mm) may be the `second` size: it only adds copper."""
    big = [v for v in copper['vias'] if 2 * v['r'] >= least - 0.001]
    out = set()
    for v in copper['vias']:
        if v['net'] in widths and v['net'] != 'GND' and 2 * v['r'] < least - 0.001:
            twin = 2 * v['r'] >= second - 0.001 and any(q['net'] == v['net'] and math.hypot(q['x'] - v['x'], q['y'] - v['y']) <= near for q in big)
            if not twin:
                out.add(v['net'])
    return sorted(out)


def _inside(x, y, pts):
    hit = False
    for (xa, ya), (xb, yb) in zip(pts, pts[1:] + pts[:1]):
        if (ya > y) != (yb > y) and x < xa + (y - ya) * (xb - xa) / (yb - ya):
            hit = not hit
    return hit


def under(copper, pieces, rect, layer='F.Cu', step=0.25):
    """Copper on one side inside a rectangle (x0, y0, x1, y1): fill (probed every `step` mm), vias and tracks, as
    [(what, net, x, y)]. The cell contacts' metal bases lie flat on the board's top: nothing may be under them."""
    x0, y0, x1, y1 = rect
    out = [('via', v['net'], v['x'], v['y']) for v in copper['vias'] if x0 - v['r'] < v['x'] < x1 + v['r'] and y0 - v['r'] < v['y'] < y1 + v['r']]
    edges = [dict(x0=a[0], y0=a[1], x1=b[0], y1=b[1], w=0) for a, b in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0)))]
    for t in copper['tracks']:
        if t['layer'] == layer and ((x0 < t['x0'] < x1 and y0 < t['y0'] < y1) or (x0 < t['x1'] < x1 and y0 < t['y1'] < y1)
                                    or any(tracks_touch(t, e) for e in edges)):
            out.append(('track', t['net'], t['x0'], t['y0']))
    polys = [(net, pts) for net, ly, pts in pieces if ly == layer and min(q[0] for q in pts) < x1 and max(q[0] for q in pts) > x0
             and min(q[1] for q in pts) < y1 and max(q[1] for q in pts) > y0]
    nx, ny = int((x1 - x0) / step), int((y1 - y0) / step)
    for i in range(1, nx):
        for j in range(1, ny):
            x, y = x0 + (x1 - x0) * i / nx, y0 + (y1 - y0) * j / ny
            for net, pts in polys:
                if _inside(x, y, pts):
                    out.append(('fill', net, round(x, 2), round(y, 2)))
    return out


def crossing(copper, y):
    """What crosses the line y: [(net, layer, x, width)] for tracks, sorted by x; vias within their own radius of it too
    (layer '*')."""
    out = []
    for t in copper['tracks']:
        if min(t['y0'], t['y1']) <= y < max(t['y0'], t['y1']):
            k = (y - t['y0']) / (t['y1'] - t['y0'])
            out.append((t['net'], t['layer'], round(t['x0'] + k * (t['x1'] - t['x0']), 3), t['w']))
    out += [(v['net'], '*', v['x'], 2 * v['r']) for v in copper['vias'] if abs(v['y'] - y) < v['r']]
    return sorted(out, key=lambda q: q[2])


def main():
    import netlist_v3 as N
    c = read()
    print('%d pads with a net, %d tracks, %d vias' % (len(c['pads']), len(c['tracks']), len(c['vias'])))
    bad = 0
    for title, saw in (('the whole board', None), ('the end section sawn off at %.1f mm' % N.C['main_len'], N.C['main_len'])):
        b = broken(c, saw)
        bad += len(b)
        print('%s: %d nets, not joined: %s' % (title, len(groups(c, saw)), b or 'none'))
    return 1 if bad else 0


if __name__ == '__main__':
    raise SystemExit(main())
