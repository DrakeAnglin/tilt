"""Fit study for the controller PCB v3 in a fresh Fusion document (one per length, so the one-port and three-port boxes can be open side by side): the mock-up board with every part, cell, contacts,
tray, lid, foam pads, rail and rod; exact interference check, stays-inside check, board-insertion search, clearances;
pictures in docs/renders. No print files: the box is finished once the real board exists.

  python3 hardware/mechanical/fusion/fusion.py exec tools/fusion_controller_v3.py --timeout 1800

Set PORTS below (3 = full board, 1 = end section sawn off) and SHOTS (False = checks only).
"""
import math
import os

PORTS = 3
SHOTS = False
REAL = True       # also bring in the KiCad board's own 3D model (kicad-cli makes it) and check its real shapes

# REPO, app, ui, adsk and load_script are set by fusion.py exec
KIT = load_script(os.path.join(REPO, 'hardware/mechanical/fusion/fusion_kit.py'))
M = load_script(os.path.join(REPO, 'hardware/mechanical/fusion/ControllerV3/ControllerV3.py'))
C = M.params(PORTS)
PREFIX = 'C3 '
tbm = adsk.fusion.TemporaryBRepManager.get()
B = adsk.fusion.BooleanTypes


def P3(x, y, z):
    return adsk.core.Point3D.create(x / 10.0, y / 10.0, z / 10.0)


def bx(x0, x1, y0, y1, z0, z1):
    x0, x1 = sorted((x0, x1)); y0, y1 = sorted((y0, y1)); z0, z1 = sorted((z0, z1))
    obb = adsk.core.OrientedBoundingBox3D.create(P3((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2),
                                                 adsk.core.Vector3D.create(1, 0, 0), adsk.core.Vector3D.create(0, 1, 0),
                                                 (x1 - x0) / 10, (y1 - y0) / 10, (z1 - z0) / 10)
    return tbm.createBox(obb)


def obox(c, u, w, L, W, H):
    obb = adsk.core.OrientedBoundingBox3D.create(P3(*c), adsk.core.Vector3D.create(*u), adsk.core.Vector3D.create(*w),
                                                 L / 10, W / 10, H / 10)
    return tbm.createBox(obb)


def cyl(p1, p2, r):
    return tbm.createCylinderOrCone(P3(*p1), r / 10, P3(*p2), r / 10)


def cone(p1, r1, p2, r2):
    return tbm.createCylinderOrCone(P3(*p1), r1 / 10, P3(*p2), r2 / 10)


def uni(a, *bs):
    for b in bs:
        tbm.booleanOperation(a, b, B.UnionBooleanType)
    return a


def cut(a, *bs):
    for b in bs:
        tbm.booleanOperation(a, b, B.DifferenceBooleanType)
    return a


def rbox(x0, x1, y0, y1, z0, z1, r):
    r = max(min(r, (x1 - x0) / 2 - 0.01, (y1 - y0) / 2 - 0.01), 0.05)
    b = uni(bx(x0 + r, x1 - r, y0, y1, z0, z1), bx(x0, x1, y0 + r, y1 - r, z0, z1))
    for xx in (x0 + r, x1 - r):
        for yy in (y0 + r, y1 - r):
            b = uni(b, cyl((xx, yy, z0), (xx, yy, z1), r))
    return b


groups = M.build(bx, cyl, cone, uni, cut, rbox, obox, C)
outline = groups.pop('outline')
L = C['L']
rh, rt, gy = M.FIT.RAIL_W / 2, M.FIT.RAIL_WALL, C['groove_y']
RH, RZ, RS = M.FIT.RAIL_H, M.FIT.ROD_Z, M.FIT.ROD / 2
groups['Rail'] = [('Rail floor', bx(-20, L + 20, gy - rh - rt, gy + rh + rt, -rt, 0)),
                  ('Rail wall room', bx(-20, L + 20, gy - rh - rt, gy - rh, -rt, RH)),
                  ('Rail wall back', bx(-20, L + 20, gy + rh, gy + rh + rt, -rt, RH)),
                  ('Rail lip room', bx(-20, L + 20, gy - rh, gy - rh + M.FIT.LIP_IN, RH - M.FIT.LIP_H, RH)),
                  ('Rail lip back', bx(-20, L + 20, gy + rh - M.FIT.LIP_IN, gy + rh, RH - M.FIT.LIP_H, RH)),
                  ('Tilt rod (4 mm square)', bx(-20, L + 20, gy - RS, gy + RS, RZ - RS, RZ + RS)),
                  ('Lift cord 1', cyl((-20, gy - 4, 0.8), (L + 20, gy - 4, 0.8), 0.7)),
                  ('Lift cord 2', cyl((-20, gy + 4, 0.8), (L + 20, gy + 4, 0.8), 0.7))]
# what the square rod sweeps as it turns: checked against the box, not drawn
rod_sweep = cyl((-20, gy, RZ), (L + 20, gy, RZ), M.FIT.ROD_CORNER_R)

design = KIT.fresh_document(app, 'controller-v3-%dport' % PORTS)      # one document per length, so both can stay open
root = design.rootComponent

GROUPS = ('Tray', 'Lid', 'Board', 'Parts', 'Screws', 'Pads', 'Rail', 'Plugs')
own = [(g, nm, b) for g in GROUPS for nm, b in groups[g]]


def vol(a, b):
    A, Bb = a.boundingBox, b.boundingBox
    if (A.maxPoint.x <= Bb.minPoint.x or Bb.maxPoint.x <= A.minPoint.x or A.maxPoint.y <= Bb.minPoint.y or
            Bb.maxPoint.y <= A.minPoint.y or A.maxPoint.z <= Bb.minPoint.z or Bb.maxPoint.z <= A.minPoint.z):
        return None
    cc = tbm.copy(a)
    tbm.booleanOperation(cc, tbm.copy(b), B.IntersectionBooleanType)
    try:
        return cc if cc.faces.count and cc.volume * 1000 > 0.01 else None
    except Exception:
        return None


# parts that are meant to touch or pass through each other
MATES = [('RJ12 1', 'RJ12 1'), ('RJ12 2', 'RJ12 2'), ('RJ12 3', 'RJ12 3'), ('ESP', 'ESP'),
         ('M3', 'Board'), ('M3', 'Housing'), ('M3', 'Floor tray'), ('DC plug', 'DC jack'),
         ('RJ12 plug', 'RJ12 1'),
         ('ESP flashing plug', 'Housing')]         # that cable is only plugged in with the lid off


def mated(a, b):
    return any((a.startswith(p) and b.startswith(q)) or (b.startswith(p) and a.startswith(q)) for p, q in MATES)


hits = []
for i in range(len(own)):
    for j in range(i + 1, len(own)):
        gi, ni, bi = own[i]
        gj, nj, bj = own[j]
        if gi == gj and gi in ('Tray', 'Lid', 'Screws', 'Rail', 'Board', 'Pads'):
            continue
        if 'Rail' in (gi, gj) and ({gi, gj} & {'Parts', 'Board', 'Screws', 'Plugs', 'Pads'}):
            continue
        if mated(ni, nj):
            continue
        cc = vol(bi, bj)
        if cc:
            q = cc.boundingBox
            hits.append('%s / %s: %.2f mm3 at X %.1f-%.1f Y %.1f-%.1f Z %.1f-%.1f' % (
                ni, nj, cc.volume * 1000, q.minPoint.x * 10, q.maxPoint.x * 10, q.minPoint.y * 10, q.maxPoint.y * 10, q.minPoint.z * 10, q.maxPoint.z * 10))

# nothing may reach outside the box's outside shape
pokes = KIT.stays_inside(tbm, [(nm, b) for g, nm, b in own if g not in ('Rail', 'Plugs', 'Pads')], outline)
fronts = {}
for g, nm, b in own:
    if g == 'Parts' and (('RJ12' in nm and 'jack' in nm) or nm in ('DC jack', 'Reset button')):
        q = b.boundingBox
        end_b = nm.startswith('RJ12') and nm[5] in '23'
        fronts[nm] = round((L - q.maxPoint.x * 10) if end_b else q.minPoint.x * 10, 2)     # + = inside the wall's outer face


def gap_up(name_part):
    lid = groups['Lid'][0][1]
    res = []
    for g, nm, b in own:
        if name_part in nm and g in ('Parts', 'Board'):
            for dz in (0.2, 0.4, 0.6, 0.8, 1.0, 1.5, 2.0, 3.0):
                t = adsk.core.Matrix3D.create()
                t.translation = adsk.core.Vector3D.create(0, 0, dz / 10)
                cpy = tbm.copy(b)
                tbm.transform(cpy, t)
                if vol(cpy, lid):
                    res.append('%s: under %.1f' % (nm, dz))
                    break
            else:
                res.append('%s: over 3' % nm)
    return res


gaps = (gap_up('18650') + gap_up('ESP pin tips') + gap_up('ESP32-C6 board') + gap_up('jack') + gap_up('Cell contact') + gap_up('C 470uF')
        + gap_up('fuse') + gap_up('JST'))

# the rod's sweep against the box: the groove must clear it
rod_hit = vol(rod_sweep, groups['Lid'][0][1]) or vol(rod_sweep, groups['Tray'][0][1])

# printed parts must each be one piece
lumps = {g: groups[g][0][1].lumps.count for g in ('Tray', 'Lid')}


# ------------------------------------------------------------------ can the board be put in?
# The assembly path, walked backwards from seated: tilt end B up about the foot of end wall A, slide the board back out
# of wall A along its own tilted length, then lift it clear. A search over (tilt, slide, lift) finds a way or reports
# none. Only the board and the parts near its edges are moved: the rest stand inside them.
EDGE = ('Board', 'RJ12', 'DC jack', 'Reset button', 'Cell contact', 'C 470uF', 'ESP32-C6 board', 'ESP socket', 'JST',
        'F cell', 'D backwards', 'P1 fuse', 'P2 ', 'P3 ', 'W ', 'D in 3', 'R guard', 'Q4 ', 'Z guard')


def path_check():
    tray = groups['Tray'][0][1]
    names = [nm for g, nm, b in own if g in ('Board', 'Parts') and nm.startswith(EDGE)]
    moving = [b for g, nm, b in own if g in ('Board', 'Parts') and nm.startswith(EDGE)]
    pivot = P3(C['ia'], 0, C['zt'])
    out_of_wall = 0.0     # every opening is a notch in the housing, closed by the floor tray's rim: nothing slides

    def pose(theta, d, lift=0.0):
        m = adsk.core.Matrix3D.create()
        m.setToRotation(-math.radians(theta), adsk.core.Vector3D.create(0, 1, 0), pivot)
        t = adsk.core.Matrix3D.create()
        t.translation = adsk.core.Vector3D.create(d * math.cos(math.radians(theta)) / 10, 0, (d * math.sin(math.radians(theta)) + lift) / 10)
        m.transformBy(t)
        return m

    def free0(theta, d, lift=0.0):
        m = pose(theta, d, lift)
        for b in moving:
            cpy = tbm.copy(b)
            tbm.transform(cpy, m)
            if vol(cpy, tray):
                return False
        return True

    ON_WAY = C['win_lip'] - C['sol_in'] + 0.1          # in the lip the jack has only the opening's own clearance

    def free(theta, d, lift=0.0):
        # once the DC jack's face is out of its opening's tight outer lip, every pose must also be free 0.15 mm to either side along
        # the slide and 0.15 up / 0.1 down: the path found has that much margin, it does not scrape through
        if not free0(theta, d, lift):
            return False
        return d < ON_WAY or all(free0(theta, d + dx, lift + dz) for dx, dz in ((0.15, 0), (-0.15, 0), (0, 0.15), (0, -0.1)))

    TS, DS, LS = 0.5, 0.1, 0.125          # steps: tilt (deg), slide (mm), lift (mm)
    if not free(0, 0):
        return 'the seated board touches the tray'
    # the way it is meant to go: lifted a hair off its bosses, slid flat toward end B until the DC jack's face is out
    # of end wall A, then straight up
    n = int(math.ceil(out_of_wall / DS - 1e-9))
    flat = [(0, 0, LS)] + [(0, k * DS, LS) for k in range(1, n + 1)]
    if all(free(*q) for q in flat) and all(free(0, n * DS, LS + lift) for lift in (1, 2, 3, 4, 5, 7, 10, 15, 20, 30, 40)):
        return 'ok (0.15 mm to spare all the way): slid %.2f mm flat out of end wall A, then lifted straight out; %.2f mm left at end wall B' % (
            n * DS, C['end_gap_b'] - n * DS)
    # the flat way is blocked: say where, so the report shows it
    flat_block = ''
    for th, d, lf in flat + [(0, n * DS, LS + lift) for lift in (1, 2, 3, 4, 5, 7, 10, 15, 20, 30, 40)]:
        bad = set()
        for dx, dz in ((0, 0), (0.15, 0), (-0.15, 0), (0, 0.15), (0, -0.1)) if d >= ON_WAY else ((0, 0),):
            m = pose(th, d + dx, lf + dz)
            for nm, b in zip(names, moving):
                cpy = tbm.copy(b)
                tbm.transform(cpy, m)
                if vol(cpy, tray):
                    bad.add('%s (%+.2f, %+.2f)' % (nm, dx, dz))
        if bad:
            flat_block = '; flat way blocked at slide %.2f lift %.2f by %s' % (d, lf, ', '.join(sorted(bad)))
            break
    start = (0, 0, 0)
    seen, queue = {start}, [start]
    while queue and len(seen) < 2500:
        it, id_, il = queue.pop(0)
        theta, d, lf = it * TS, id_ * DS, il * LS
        if d >= out_of_wall and all(free(theta, d, lf + lift) for lift in (1, 2, 3, 4, 5, 7, 10, 15, 20, 30, 40)):
            return 'ok (0.15 mm to spare all the way): slid %.2f mm out of end wall A (end B up %.1f deg, lifted %.2f mm), then lifted straight out' % (d, theta, lf) + flat_block
        for nt, nd, nl in ((it + 1, id_, il), (it - 1, id_, il), (it, id_ + 1, il), (it, id_ - 1, il), (it, id_, il + 1), (it, id_, il - 1)):
            if 0 <= nt <= 32 and 0 <= nd <= 40 and 0 <= nl <= 24 and (nt, nd, nl) not in seen:
                seen.add((nt, nd, nl))
                if free(nt * TS, nd * DS, nl * LS):
                    queue.append((nt, nd, nl))
    why = []
    for th, d, lf in ((0, 0.5, 0), (0, 1.0, 0), (0, 1.4, 0), (0, 1.4, 1.0), (0, 1.4, 5.0), (2, 1.0, 0.25), (7, 0.5, 0.5)):
        bad = set()
        for dx, dz in ((0, 0), (0.15, 0), (-0.15, 0), (0, 0.15), (0, -0.1)):
            m = pose(th, d + dx, lf + dz)
            for nm, b in zip(names, moving):
                cpy = tbm.copy(b)
                tbm.transform(cpy, m)
                if vol(cpy, tray):
                    bad.add('%s (%+.2f, %+.2f)' % (nm, dx, dz))
        why.append('tilt %.1f slide %.2f lift %.2f: %s' % (th, d, lf, ', '.join(sorted(bad)) or 'free'))
    reach = {}
    for it, id_, il in seen:
        if free(it * TS, id_ * DS, il * LS):
            reach[id_] = max(reach.get(id_, 0), it)
    far = ', '.join('slide %.2f: tilt to %.1f' % (k * DS, v * TS) for k, v in sorted(reach.items()))
    return 'no way found to put the board in (%d poses reached: %s); ' % (len(seen), far) + ' | '.join(why)


path = path_check()
layout = M.layout_problems(C)

# ------------------------------------------------------------------ the real board
# The KiCad board's own 3D model (the board with its holes, and KiCad's model of every part that has one), put where
# the mock-up stands. The mock-up takes each part at the size of its solder pads; this takes its real shape. Checked:
# the board's outline against the mock-up's, the screws through its holes, every real part against the housing, the
# floor tray, the screws, the cell and the parts KiCad has no model for, real parts against each other (KiCad's own
# courtyard rules are off for this board), nothing outside the box, nothing across the saw line. Pin headers are
# left out: the test and spare holes are empty.
PCB = os.path.join(REPO, 'hardware/pcb/controller-v3/controller-v3.kicad_pcb')
NO_MODEL = ('RJ12', 'DC jack', 'ESP32-C6 board', '18650 cell', 'Cell contact', 'F cell fuse', 'P1 fuse', 'P2 fuse', 'P3 fuse')
SKIP_REAL = ('PinHeader',)
real, real_occ = {}, None


def real_board():
    import tempfile
    out = {'problems': [], 'notes': []}
    # made outside Fusion (kicad-cli started from inside Fusion never returns): board_v3.py --step
    step = os.path.join(tempfile.gettempdir(), 'tilt-controller-v3.step')
    if not os.path.exists(step) or os.path.getmtime(step) < os.path.getmtime(PCB):
        out['problems'].append('the board\'s 3D model is missing or older than the board: run board_v3.py --step with KiCad\'s Python first')
        return out, None
    out['parts with no 3D model in KiCad (the mock-up stands in)'] = open(step + '.txt').read().split()
    K3 = load_script(os.path.join(REPO, 'hardware/pcb/copper_v3.py'))
    pads = [(q['ref'], q['x'], q['y']) for q in K3.read(PCB)['pads']]
    before = root.occurrences.count
    app.importManager.importToTarget(app.importManager.createSTEPImportOptions(step), root)
    top = root.occurrences.item(before)
    # KiCad's model: x across the board, y = minus the board's length, z up from the board's underside, in mm
    T = adsk.core.Matrix3D.create()
    T.setWithArray([0, -1, 0, C['pcb_x'] / 10, 1, 0, 0, C['pcb_y'] / 10, 0, 0, 1, C['zb'] / 10, 0, 0, 0, 1])
    saw = C['pcb_x'] + C['main_len']
    keep = bx(-50, saw, -200, 200, -50, 100)
    items, board, crossing = [], None, []
    subs = top.childOccurrences
    for i in range(subs.count):
        o = subs.item(i)
        bodies = []
        leaves = [o] + [o.childOccurrences.item(k) for k in range(o.childOccurrences.count)]
        for lf in leaves:
            for k in range(lf.bRepBodies.count):
                src = lf.bRepBodies.item(k)
                b = tbm.copy(src)
                if abs(b.boundingBox.minPoint.x - src.boundingBox.minPoint.x) > 1e-4 or abs(b.boundingBox.minPoint.y - src.boundingBox.minPoint.y) > 1e-4:
                    tbm.transform(b, lf.transform2)          # the copy came back in the part's own frame
                bodies.append(b)
        if not bodies:
            continue
        body = uni(*bodies) if len(bodies) > 1 else bodies[0]
        q = body.boundingBox
        kx, ky = (q.minPoint.x + q.maxPoint.x) * 5, -(q.minPoint.y + q.maxPoint.y) * 5
        tbm.transform(body, T)
        model = o.component.name.split(' (')[0]
        if model.endswith('_PCB'):
            name = 'Real board'
        else:
            ref = min(pads, key=lambda q: (q[1] - kx) ** 2 + (q[2] - ky) ** 2)[0]          # the part whose pad is nearest its middle
            name = 'Real %s (%s)' % (ref, model)
        if PORTS == 1:
            q = body.boundingBox
            if q.minPoint.x * 10 >= saw - 0.01:
                continue                                      # on the end section: sawn off
            if q.maxPoint.x * 10 > saw + 0.01 and name != 'Real board':
                crossing.append(name)
            tbm.booleanOperation(body, tbm.copy(keep), B.IntersectionBooleanType)
        if name == 'Real board':
            board = body
        elif not model.startswith(SKIP_REAL):
            items.append((name, body))
    if board is None:
        out['problems'].append('no board in the 3D model')
        return out, top
    # also on a three-port board no part may stand across the saw line: a one-blind build saws there
    for nm, b in items:
        q = b.boundingBox
        if PORTS == 3 and q.minPoint.x * 10 < saw - 0.01 and q.maxPoint.x * 10 > saw + 0.01:
            crossing.append(nm)
    mock = groups['Board'][0][1]
    over = tbm.copy(board)
    tbm.booleanOperation(over, tbm.copy(mock), B.DifferenceBooleanType)
    for hx, hy in (M.K(*h, c=C) for h in M.board_holes(C)):        # the screw holes are compared by the screws, below:
        if over.faces.count:                                       # the board's are 3.2 mm, the mock-up's wider
            tbm.booleanOperation(over, cyl((hx, hy, C['zb'] - 1), (hx, hy, C['zt'] + 1), 1.9), B.DifferenceBooleanType)
    over_v = over.volume * 1000 if over.faces.count else 0.0
    qb, qm = board.boundingBox, mock.boundingBox
    size = [round(v * 10, 2) for v in (qb.maxPoint.x - qb.minPoint.x, qb.maxPoint.y - qb.minPoint.y, qb.maxPoint.z - qb.minPoint.z)]
    off = max(abs(a - b) * 10 for a, b in ((qb.minPoint.x, qm.minPoint.x), (qb.maxPoint.x, qm.maxPoint.x), (qb.minPoint.y, qm.minPoint.y), (qb.maxPoint.y, qm.maxPoint.y)))
    out['real board (mm)'] = size
    out['real board outside the mock-up board (mm3)'] = round(over_v, 3)
    out['real board edges against the mock-up (mm, worst)'] = round(off, 3)
    if over_v > 0.05 or off > 0.05:
        q = over.boundingBox
        out['problems'].append('the real board is not the mock-up board: %.2f mm3 outside it (X %.1f-%.1f Y %.1f-%.1f), edges off by %.2f mm' % (
            over_v, q.minPoint.x * 10, q.maxPoint.x * 10, q.minPoint.y * 10, q.maxPoint.y * 10, off))

    def where(cc):
        q = cc.boundingBox
        return '%.2f mm3 at X %.1f-%.1f Y %.1f-%.1f Z %.1f-%.1f' % (cc.volume * 1000, q.minPoint.x * 10, q.maxPoint.x * 10, q.minPoint.y * 10,
                                                                   q.maxPoint.y * 10, q.minPoint.z * 10, q.maxPoint.z * 10)

    hit = []
    for g, nm, b in own:
        if g == 'Screws':
            cc = vol(b, board)
            if cc:
                hit.append('%s / Real board: %s' % (nm, where(cc)))
    against = [(nm, b) for g, nm, b in own if g in ('Tray', 'Lid', 'Screws') or (g == 'Parts' and nm.startswith(NO_MODEL))]
    for nm, b in items:
        for onm, ob in against:
            cc = vol(b, ob)
            if cc:
                hit.append('%s / %s: %s' % (nm, onm, where(cc)))
    for i in range(len(items)):
        for j in range(i + 1, len(items)):
            cc = vol(items[i][1], items[j][1])
            if cc:
                hit.append('%s / %s: %s' % (items[i][0], items[j][0], where(cc)))
    out['real parts checked'] = len(items)
    out['interference'] = hit or 'none'
    if hit:
        out['problems'].append('real shapes collide: %d pairs' % len(hit))
    poke = KIT.stays_inside(tbm, items + [('Real board', board)], outline)
    out['pokes out of the box'] = poke or 'none'
    if poke:
        out['problems'].append('real shapes poke out of the box: %d' % len(poke))
    if crossing:
        out['problems'].append('across the saw line: ' + ', '.join(sorted(set(crossing))))
    # room: how far each real part can move up before it meets the housing, and down before it meets the floor tray
    lid, tray = groups['Lid'][0][1], groups['Tray'][0][1]

    def first_touch(b, other, sign):
        for dz in (0.2, 0.4, 0.6, 0.8, 1.0):
            t = adsk.core.Matrix3D.create()
            t.translation = adsk.core.Vector3D.create(0, 0, sign * dz / 10)
            cpy = tbm.copy(b)
            tbm.transform(cpy, t)
            if vol(cpy, other):
                return dz
        return None

    tight = []
    for nm, b in items:
        up, down = first_touch(b, lid, 1), first_touch(b, tray, -1)
        if up:
            tight.append('%s: housing within %.1f above' % (nm, up))
        if down:
            tight.append('%s: floor tray within %.1f below' % (nm, down))
    out['real parts within 1 mm of the housing above or the tray below'] = tight or 'none'
    # below, KiCad's models have their legs at full length; a builder clips them. Only the room above is a failure
    close = [t for t in tight if 'within 0.2 above' in t]
    if close:
        out['problems'].append('real shapes with under 0.2 mm of room above: %d' % len(close))
    real['items'] = items
    real['board'] = board
    top.transform2 = T
    return out, top


real_report = None
if REAL:
    real_report, real_occ = real_board()

# ------------------------------------------------------------------ components
APPEAR = {'Tray': 'Plastic - Matte (White)', 'Lid': 'Plastic - Matte (White)', 'Parts': 'Plastic - Matte (Black)', 'Board': 'Plastic - Matte (Green)',
          'Screws': 'Steel - Satin', 'Rail': 'Plastic - Matte (White)', 'Plugs': 'Plastic - Matte (Gray)', 'Pads': 'Plastic - Matte (Black)'}
# by the start of a part's name
COLOR = [('ESP32-C6 board', 'Plastic - Glossy (Blue)'), ('18650 cell', 'Plastic - Glossy (Blue)'), ('Cell contact', 'Steel - Satin'),
         ('Tilt rod', 'Steel - Satin'), ('Lift cord', 'Plastic - Matte (Yellow)'),
         ('C 470uF', 'Plastic - Glossy (Blue)'), ('Charge light', 'Plastic - Glossy (Red)'), ('Temperature', 'Plastic - Matte (Yellow)'),
         ('P1 fuse', 'Plastic - Matte (Yellow)'), ('P2 fuse', 'Plastic - Matte (Yellow)'), ('P3 fuse', 'Plastic - Matte (Yellow)'), ('F cell', 'Plastic - Matte (Yellow)'),
         ('JST', 'Plastic - Matte (White)'), ('P1 R 6.8', 'Plastic - Matte (Gray)'), ('P2 R 6.8', 'Plastic - Matte (Gray)'), ('P3 R 6.8', 'Plastic - Matte (Gray)')]


def color_of(nm, g):
    for pre, col in COLOR:
        if nm.startswith(pre):
            return col
    return APPEAR[g]


def appearance(name):
    a = design.appearances.itemByName(name)
    if a:
        return a
    for i in range(app.materialLibraries.count):
        try:
            src = app.materialLibraries.item(i).appearances.itemByName(name)
        except Exception:
            src = None
        if src:
            return design.appearances.addByCopy(src, name)


occs = {}
for g in GROUPS:
    occ = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    occ.component.name = PREFIX + g
    occs[g] = occ
    for nm, b in groups[g]:
        bb = occ.component.bRepBodies.add(b)
        bb.name = nm
        a2 = appearance(color_of(nm, g))
        if a2:
            bb.appearance = a2

# ------------------------------------------------------------------ pictures
res = []
if SHOTS:
    ui.activeSelections.clear()
    KIT.hide_helpers(design)
    vp = app.activeViewport
    try:
        vp.visualStyle = adsk.core.VisualStyles.ShadedWithVisibleEdgesOnlyVisualStyle
    except Exception:
        pass
    out = os.path.join(REPO, 'docs/renders')
    tag = 'pcb-v3-fit-%dport' % PORTS

    def vis(hide=()):
        for i in range(root.occurrences.count):
            o = root.occurrences.item(i)
            o.isLightBulbOn = not any(h in o.component.name for h in hide) and o is not real_occ and 'controller-v3' not in o.component.name
            for j in range(o.component.bRepBodies.count):
                b = o.component.bRepBodies.item(j)
                if b.name.startswith('Rail'):
                    b.opacity = 0.25

    def move(g, dz):
        mm = adsk.core.Matrix3D.create()
        mm.translation = adsk.core.Vector3D.create(0, 0, dz / 10.0)
        occs[g].transform2 = mm

    def shot(name, eye, target=(L / 2, 0, 12), fit=True, ortho=False, extent=None, up=(0, 0, 1)):
        cam = vp.camera
        cam.cameraType = adsk.core.CameraTypes.OrthographicCameraType if ortho else adsk.core.CameraTypes.PerspectiveCameraType
        cam.eye = P3(*eye)
        cam.target = P3(*target)
        cam.upVector = adsk.core.Vector3D.create(*up)
        cam.isFitView = fit
        vp.camera = cam
        if fit:
            vp.fit()
        if extent:
            cam = vp.camera
            cam.viewExtents = extent
            vp.camera = cam
        p = os.path.join(out, '%s-%s.png' % (tag, name))
        vp.saveAsImageFile(p, 1800, 1100)
        res.append(p)

    vis(hide=('Rail', 'Lid', 'Screws', 'Tray', 'Plugs', 'Pads')); shot('board', (L / 2 - 120, -150, 190))
    shot('board-top', (L / 2, -1.5, 320), target=(L / 2, -1.5, 0), up=(0, 1, 0), ortho=True)
    vis(hide=('Rail', 'Lid', 'Screws', 'Plugs')); shot('open', (L / 2 - 120, -150, 190))
    vis(hide=('Rail', 'Lid', 'Screws', 'Plugs', 'Board', 'Parts', 'Pads')); shot('tray', (L / 2 - 60, 110, 200))
    vis(hide=('Rail', 'Tray', 'Screws', 'Plugs', 'Board', 'Parts', 'Pads')); shot('housing', (L / 2 - 60, -110, -200))
    vis(hide=('Rail', 'Tray', 'Screws', 'Plugs', 'Pads')); shot('housing-board', (L / 2 - 60, -110, -200))
    move('Lid', 40)
    vis(hide=('Rail', 'Plugs')); shot('exploded', (L / 2 - 170, -190, 170))
    move('Lid', 0)
    vis(hide=('Rail', 'Plugs')); shot('end-a', (-150, -70, 75), (10, -1.5, 13))
    shot('end-b', (L + 150, 70, 75), (L - 10, -1.5, 13))
    vis(hide=('Rail',)); shot('end-a-plugs', (-170, -90, 90), (0, -1.5, 13))
    vis(hide=('Plugs',)); shot('in-rail-end', (-200, gy, 18), (0, gy, 18), ortho=True, extent=7.5)
    shot('in-rail', (-140, -100, 110))
    vis(hide=('Rail', 'Plugs'))

sq = M.facts(C)['leaf_squeeze']
failures = ((['interference: %d pairs' % len(hits)] if hits else []) + (['pokes out of the box: %d bodies' % len(pokes)] if pokes else [])
            + (['the rod touches the box'] if rod_hit else []) + ([] if path.startswith('ok') else ['board cannot be put in: ' + path])
            + (['a printed part is in %s pieces' % lumps] if max(lumps.values()) > 1 else [])
            + (['leaf squeeze out of range: %s' % sq] if min(sq.values()) < 0.8 or max(sq.values()) > 3.4 else [])
            + (['parts layout: %d problems' % len(layout)] if layout else [])
            + (['real board: ' + q for q in real_report['problems']] if real_report else []))
result = {'ok': not failures, 'failures': failures, 'ports': PORTS, 'box': 'L %.1f x W %.1f x H %.1f' % (L, C['out_hi'] - C['room_out'], C['height']),
          'interference': hits or 'none', 'pokes out of the box': pokes or 'none', 'rod clears the groove': not rod_hit,
          'putting the board in': path, 'pieces per printed part': lumps, 'parts layout': layout or 'ok',
          'fronts inside the wall face (mm; minus = proud)': fronts, 'bodies checked': len(own),
          'room above (mm, first contact with the lid)': gaps, 'facts': M.facts(C), 'real board': real_report or 'not checked', 'pictures': res}
