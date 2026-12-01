"""A small grid router for the controller PCB (pure Python, runs inside KiCad's Python with pcbnew).

Both copper layers are a grid of cells (PITCH mm). Every pad, hole, track and via is painted onto the grid with the
net that owns it; a cell is usable for a new track of net n only if nothing of another net lies within half the track
width plus the clearance. Each net is routed pad by pad with A*: from the next pad to ANY copper the net already has,
so multi-pin nets grow as a tree. Layer changes cost a via. KiCad's own DRC checks the result afterward.
"""
import heapq
import math

import pcbnew

PITCH = 0.125         # mm
CLEAR = 0.2           # copper-to-copper clearance, mm
EDGE = 0.5            # copper-to-board-edge, mm
VIA_D, VIA_DRILL = 0.7, 0.35
VIA_COST = 12.0
BEND_COST = 0.6
BLOCK = -1            # owner value for "nobody may use this cell"
FREE = 0
MM = pcbnew.FromMM
TO = pcbnew.ToMM


class Grid:
    def __init__(self, outline_pts):
        xs = [p[0] for p in outline_pts]
        ys = [p[1] for p in outline_pts]
        self.x0, self.y0 = min(xs), min(ys)
        self.nx = int(math.ceil((max(xs) - self.x0) / PITCH)) + 1
        self.ny = int(math.ceil((max(ys) - self.y0) / PITCH)) + 1
        self.own = [[FREE] * (self.nx * self.ny) for _ in range(2)]       # per layer: 0 F.Cu, 1 B.Cu
        self.outline = outline_pts
        self._offs = {}
        for iy in range(self.ny):                                          # outside the board / too near its edge
            for ix in range(self.nx):
                x, y = self.xy(ix, iy)
                if not self.inside(x, y, EDGE):
                    self.own[0][iy * self.nx + ix] = BLOCK
                    self.own[1][iy * self.nx + ix] = BLOCK

    # geometry helpers
    def xy(self, ix, iy):
        return self.x0 + ix * PITCH, self.y0 + iy * PITCH

    def cell(self, x, y):
        return int(round((x - self.x0) / PITCH)), int(round((y - self.y0) / PITCH))

    def inside(self, x, y, margin):
        """Point in the (axis-aligned, rectilinear) outline and at least 'margin' from every edge."""
        pts = self.outline
        n = len(pts)
        inside = False
        for k in range(n):
            (x0, y0), (x1, y1) = pts[k], pts[(k + 1) % n]
            if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
                inside = not inside
            # distance to this edge segment
            dx, dy = x1 - x0, y1 - y0
            t = max(0.0, min(1.0, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)))
            if math.hypot(x - (x0 + t * dx), y - (y0 + t * dy)) < margin:
                return False
        return inside

    def offsets(self, r):
        """Cell offsets within radius r (mm) of a cell center."""
        k = round(r, 3)
        if k not in self._offs:
            n = int(math.ceil(r / PITCH))
            self._offs[k] = [(dx, dy) for dx in range(-n, n + 1) for dy in range(-n, n + 1)
                             if math.hypot(dx, dy) * PITCH <= r + 1e-9]
        return self._offs[k]

    # painting
    def paint_disc(self, layer, x, y, r, owner):
        cx, cy = self.cell(x, y)
        for dx, dy in self.offsets(r):
            ix, iy = cx + dx, cy + dy
            if 0 <= ix < self.nx and 0 <= iy < self.ny:
                i = iy * self.nx + ix
                if self.own[layer][i] in (FREE, owner) or owner == BLOCK:
                    self.own[layer][i] = owner if self.own[layer][i] != BLOCK else BLOCK

    def paint_rect(self, layer, xa, ya, xb, yb, owner):
        ia, ja = self.cell(xa, ya)
        ib, jb = self.cell(xb, yb)
        for iy in range(max(0, ja), min(self.ny, jb + 1)):
            for ix in range(max(0, ia), min(self.nx, ib + 1)):
                x, y = self.xy(ix, iy)
                if xa - 1e-9 <= x <= xb + 1e-9 and ya - 1e-9 <= y <= yb + 1e-9:
                    i = iy * self.nx + ix
                    if self.own[layer][i] != BLOCK:
                        self.own[layer][i] = owner

    def block_free(self, layer, xa, ya, xb, yb):
        """Close every still-free cell of a rectangle (pads already painted there keep their net)."""
        ia, ja = self.cell(xa, ya)
        ib, jb = self.cell(xb, yb)
        for iy in range(max(0, ja), min(self.ny, jb + 1)):
            for ix in range(max(0, ia), min(self.nx, ib + 1)):
                if self.own[layer][iy * self.nx + ix] == FREE:
                    self.own[layer][iy * self.nx + ix] = BLOCK

    def paint_segment(self, layer, a, b, half_w, owner):
        (x0, y0), (x1, y1) = a, b
        steps = max(1, int(math.hypot(x1 - x0, y1 - y0) / (PITCH / 2)))
        for k in range(steps + 1):
            t = k / steps
            self.paint_disc(layer, x0 + t * (x1 - x0), y0 + t * (y1 - y0), half_w, owner)

    def free_for(self, layer, ix, iy, net, r):
        """Can copper of 'net' with radius r (half width + clearance) be centered on this cell?"""
        own = self.own[layer]
        nx, ny = self.nx, self.ny
        for dx, dy in self.offsets(r):
            jx, jy = ix + dx, iy + dy
            if not (0 <= jx < nx and 0 <= jy < ny):
                return False
            o = own[jy * nx + jx]
            if o != FREE and o != net:
                return False
        return True


HOLE_KEEP = 3.0      # no tracks within this of a mounting hole's center (the screw's head), mm
HOLE_GAP = 0.3       # drill edge to drill edge, mm (PCBWay asks for >= 0.25)


def via_hole_ok(grid, x, y):
    """A via's drill must keep HOLE_GAP from every other drill, whatever its net."""
    for hx, hy, hr in grid.holes:
        if (x - hx) ** 2 + (y - hy) ** 2 < (hr + VIA_DRILL / 2 + HOLE_GAP) ** 2:
            return False
    return True


def pad_layers(pad):
    """Which grid layers a pad's copper is on: both for a through-hole pad, one for a surface-mount pad."""
    return tuple(l for l, lid in ((0, pcbnew.F_Cu), (1, pcbnew.B_Cu)) if pad.IsOnLayer(lid))


def paint_board(board, grid, netcode):
    """Paint every pad and hole already on the board."""
    grid.holes = []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            x, y = TO(pad.GetPosition().x), TO(pad.GetPosition().y)
            if pad.GetDrillSize().x > 0:
                grid.holes.append((x, y, max(TO(pad.GetDrillSize().x), TO(pad.GetDrillSize().y)) / 2))
            net = netcode.get(pad.GetNetname(), BLOCK) if pad.GetNetname() else BLOCK
            if pad.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:           # bare holes: keep everything clear
                r = TO(pad.GetDrillSize().x) / 2 + CLEAR
                for layer in (0, 1):
                    grid.paint_disc(layer, x, y, r, BLOCK)
                continue
            if not pad.GetNumber() and pad.GetDrillSize().x > 0:       # a part's unnumbered metal leg: nobody's copper
                net = BLOCK
            sx, sy = TO(pad.GetSize(pcbnew.F_Cu).x), TO(pad.GetSize(pcbnew.F_Cu).y)
            rot = pad.GetOrientationDegrees() % 180
            if rot not in (0, 90):
                sx = sy = max(sx, sy)
            if rot == 90:
                sx, sy = sy, sx
            for layer in pad_layers(pad):
                if pad.GetShape(pcbnew.F_Cu) == pcbnew.PAD_SHAPE_CIRCLE:
                    grid.paint_disc(layer, x, y, sx / 2, net)
                else:
                    grid.paint_rect(layer, x - sx / 2, y - sy / 2, x + sx / 2, y + sy / 2, net)
        # mounting holes: no copper under the screw head (6 mm)
        if fp.GetReference().startswith('H'):
            x, y = TO(fp.GetPosition().x), TO(fp.GetPosition().y)
            for layer in (0, 1):
                grid.paint_disc(layer, x, y, HOLE_KEEP + CLEAR, BLOCK)


def pad_cells(grid, pad):
    """Grid cells lying on a pad's copper (both layers: THT)."""
    x, y = TO(pad.GetPosition().x), TO(pad.GetPosition().y)
    s = min(TO(pad.GetSize(pcbnew.F_Cu).x), TO(pad.GetSize(pcbnew.F_Cu).y)) / 2 * 0.7
    cx, cy = grid.cell(x, y)
    return [(cx + dx, cy + dy) for dx, dy in grid.offsets(s)] or [(cx, cy)]


DIRS = [(1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)]


GRID_MARGIN = 0.15           # painted copper can reach this far past a cell center: keep that much extra room


def astar(grid, net, starts, goals, half_w, layers_allowed=(0, 1), start_layers=(0, 1)):
    """From any start cell (both layers) to any goal cell (layer, ix, iy): the part of the net already connected."""
    r = half_w + CLEAR + GRID_MARGIN
    rv = max(VIA_D / 2 + CLEAR + GRID_MARGIN, r)     # a via is also where a (possibly wide) track starts
    nx = grid.nx
    # a track may only start / end where its full width clears other nets (a wide track ending on a pad's rim could
    # otherwise reach a neighbor); keep at least the pad center
    start_layers = tuple(l for l in start_layers if l in layers_allowed)
    ok_starts = [c for c in starts if all(grid.free_for(l, c[0], c[1], net, r) for l in start_layers)]
    starts = ok_starts or starts[:1]
    start_set = {(l, ix, iy) for ix, iy in starts for l in start_layers}
    goals = {g for g in goals if grid.free_for(g[0], g[1], g[2], net, r)} or goals
    if not goals:
        return None
    gpts = [(gx, gy) for _, gx, gy in goals]

    def h(ix, iy):
        return min(abs(ix - gx) + abs(iy - gy) for gx, gy in gpts[:: max(1, len(gpts) // 60)]) * 0.9

    openq, came, cost = [], {}, {}
    for (ix, iy) in starts:
        for l in start_layers:
            st = (l, ix, iy, -1)
            cost[st] = 0.0
            heapq.heappush(openq, (h(ix, iy), 0.0, st))
            came[st] = None
    ok_cache = {}
    while openq:
        f, g, st = heapq.heappop(openq)
        if g > cost.get(st, 1e18) + 1e-9:
            continue
        l, ix, iy, d = st
        if (l, ix, iy) in goals:
            path = []
            while st is not None:
                path.append(st[:3])
                st = came[st]
            return path[::-1]
        for k, (dx, dy) in enumerate(DIRS):
            jx, jy = ix + dx, iy + dy
            key = (l, jx, jy)
            if key not in ok_cache:
                ok_cache[key] = (0 <= jx < nx and 0 <= jy < grid.ny and
                                 (key in goals or key in start_set or grid.free_for(l, jx, jy, net, r)))
            if not ok_cache[key]:
                continue
            step = 1.0 if dx == 0 or dy == 0 else 1.4142
            ng = g + step + (BEND_COST if d not in (-1, k) else 0.0)
            ns = (l, jx, jy, k)
            if ng < cost.get(ns, 1e18):
                cost[ns] = ng
                came[ns] = st
                heapq.heappush(openq, (ng + h(jx, jy), ng, ns))
        # via to the other layer
        ol = 1 - l
        if ol in layers_allowed:
            vkey = ('v', ix, iy)
            if vkey not in ok_cache:
                ok_cache[vkey] = (grid.free_for(0, ix, iy, net, rv) and grid.free_for(1, ix, iy, net, rv)
                                  and via_hole_ok(grid, *grid.xy(ix, iy)))
            if ok_cache[vkey]:
                ns = (ol, ix, iy, -1)
                ng = g + VIA_COST
                if ng < cost.get(ns, 1e18):
                    cost[ns] = ng
                    came[ns] = st
                    heapq.heappush(openq, (ng + h(ix, iy), ng, ns))
    return None


def blockers(grid, base, net, starts, goals, half_w, start_layers=(0, 1), cross_cost=40.0):
    """Which nets' tracks lie across the cheapest way from a pad to its net's copper. Like astar, but a cell held by
    another net's TRACK may be crossed at a price; a pad, a hole or the board's edge (what `base` holds) may not.
    Returns the set of net codes crossed, or None if there is no way even then."""
    r = half_w + CLEAR + GRID_MARGIN
    nx, ny = grid.nx, grid.ny
    offs = grid.offsets(r)

    def look(l, ix, iy):
        own, bas = grid.own[l], base[l]
        found = set()
        for dx, dy in offs:
            jx, jy = ix + dx, iy + dy
            if not (0 <= jx < nx and 0 <= jy < ny):
                return None
            i = jy * nx + jx
            b = bas[i]
            if b != FREE and b != net:
                return None
            o = own[i]
            if o != FREE and o != net:
                found.add(o)
        return found

    gpts = [(gx, gy) for _, gx, gy in goals]
    step_g = max(1, len(gpts) // 60)

    def h(ix, iy):
        return min(abs(ix - gx) + abs(iy - gy) for gx, gy in gpts[::step_g]) * 0.9

    openq, cost, came, seen = [], {}, {}, {}
    for ix, iy in starts:
        for l in start_layers:
            cost[(l, ix, iy)] = 0.0
            came[(l, ix, iy)] = None
            heapq.heappush(openq, (h(ix, iy), 0.0, (l, ix, iy)))
    start_set = {(l, ix, iy) for ix, iy in starts for l in start_layers}
    while openq:
        f, g, st = heapq.heappop(openq)
        if g > cost.get(st, 1e18) + 1e-9:
            continue
        if st in goals:
            crossed = set()
            while st is not None:
                crossed |= seen.get(st, set())
                st = came[st]
            return crossed
        l, ix, iy = st
        nxt = [((l, ix + dx, iy + dy), 1.0 if dx == 0 or dy == 0 else 1.4142) for dx, dy in DIRS] + [((1 - l, ix, iy), VIA_COST)]
        for key, step in nxt:
            if key not in seen:
                if key in goals or key in start_set:
                    seen[key] = set()
                else:
                    a = look(key[0], key[1], key[2])
                    if a is not None and key[0] != l:               # a via: the other layer's cell and both drills must be clear too
                        b = look(l, ix, iy)
                        a = None if b is None or not via_hole_ok(grid, *grid.xy(ix, iy)) else a | b
                    seen[key] = a
            a = seen[key]
            if a is None:
                continue
            ng = g + step + cross_cost * len(a)
            if ng < cost.get(key, 1e18):
                cost[key] = ng
                came[key] = st
                heapq.heappush(openq, (ng + h(key[1], key[2]), ng, key))
    return None


def split_at(board, netinfo, layer, pt):
    """If pt lies inside a track of this net on this layer (not at an end), split that track there."""
    p = pcbnew.VECTOR2I(MM(pt[0]), MM(pt[1]))
    for t in list(board.GetTracks()):
        if t.GetClass() != 'PCB_TRACK' or t.GetNetCode() != netinfo.GetNetCode() or t.GetLayer() != layer:
            continue
        a, b = t.GetStart(), t.GetEnd()
        if a == p or b == p:
            return
        # point on the segment (collinear and between the ends, to within 1 um)
        cross = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)
        seg = ((b.x - a.x) ** 2 + (b.y - a.y) ** 2) ** 0.5
        if seg and abs(cross) / seg < 1000 and min(a.x, b.x) - 1000 <= p.x <= max(a.x, b.x) + 1000 \
                and min(a.y, b.y) - 1000 <= p.y <= max(a.y, b.y) + 1000:
            t2 = pcbnew.PCB_TRACK(board)
            t2.SetStart(p)
            t2.SetEnd(b)
            t2.SetWidth(t.GetWidth())
            t2.SetLayer(layer)
            t2.SetNet(netinfo)
            board.Add(t2)
            t.SetEnd(p)
            return


def emit(board, grid, net, netinfo, path, half_w):
    """Turn a cell path into straight tracks and vias, add them to the board and paint them."""
    layer_id = (pcbnew.F_Cu, pcbnew.B_Cu)
    pts = [(l, grid.xy(ix, iy)) for l, ix, iy in path]
    runs, cur = [], [pts[0]]
    for prev, p in zip(pts, pts[1:]):
        if p[0] != prev[0]:                             # via
            runs.append(cur)
            runs.append(('via', p[1]))
            cur = [p]
        else:
            cur.append(p)
    runs.append(cur)
    n_tracks = n_vias = 0
    for run in runs:
        if isinstance(run, tuple):
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(pcbnew.VECTOR2I(MM(run[1][0]), MM(run[1][1])))
            v.SetWidth(MM(VIA_D))
            v.SetDrill(MM(VIA_DRILL))
            v.SetNet(netinfo)
            board.Add(v)
            grid.holes.append((run[1][0], run[1][1], VIA_DRILL / 2))
            for layer in (0, 1):
                grid.paint_disc(layer, run[1][0], run[1][1], VIA_D / 2, net)
            n_vias += 1
            continue
        if len(run) < 2:
            continue
        l = run[0][0]
        # merge collinear points
        corners = [run[0][1]]
        for k in range(1, len(run) - 1):
            (x0, y0), (x1, y1), (x2, y2) = run[k - 1][1], run[k][1], run[k + 1][1]
            if abs((x1 - x0) * (y2 - y1) - (y1 - y0) * (x2 - x1)) > 1e-9:
                corners.append(run[k][1])
        corners.append(run[-1][1])
        for end in (corners[0], corners[-1]):
            split_at(board, netinfo, layer_id[l], end)
        for a, b in zip(corners, corners[1:]):
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(pcbnew.VECTOR2I(MM(a[0]), MM(a[1])))
            t.SetEnd(pcbnew.VECTOR2I(MM(b[0]), MM(b[1])))
            t.SetWidth(MM(2 * half_w))
            t.SetLayer(layer_id[l])
            t.SetNet(netinfo)
            board.Add(t)
            grid.paint_segment(l, a, b, half_w, net)
            n_tracks += 1
    return n_tracks, n_vias


def route(board, outline_pts, widths, order, default_w=0.3, first=None, keep=(), log=None, early=(), smd_only=(), ripups=0):
    """Route every net in 'order' (net names). widths: {net: track width mm}. first: {net: ([(ref, pad), ...], width)}
    pads joined first, in that order, as one tree of that width (e.g. the motor-return GND). early: nets whose 'first'
    group is laid before anything else, while the board is still empty; the rest of each such net follows at its own
    place in 'order'. Returns (failures, stats, grid)."""
    grid = Grid(outline_pts)
    nets = board.GetNetsByName()
    netcode = {name: k + 1 for k, name in enumerate(list(order) + [n for n in early if n not in order])}
    paint_board(board, grid, netcode)
    for layer, xa, ya, xb, yb in keep:                      # keep: (layer, x0, y0, x1, y1) no new copper here (pads stay)
        grid.block_free(layer, xa, ya, xb, yb)
    pads_of = {}
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            if pad.GetNetname():
                pads_of.setdefault(pad.GetNetname(), []).append(pad)
    base = [list(layer) for layer in grid.own]              # pads, holes and edges only: what a rip-up goes back to
    code_name = {v: k for k, v in netcode.items()}
    failures, stats = [], [0, 0]
    trees, joined = {}, {}                                  # per net: the cells of its copper so far; the pads on it

    def join(name, pad, half_w, trunk=False):
        net = netcode[name]
        cells = pad_cells(grid, pad)
        own = {(l, ix, iy) for ix, iy in cells for l in pad_layers(pad)}
        if name not in trees:                               # the net's first pad: the tree starts here
            trees[name] = own
            joined[name] = [pad]
            return
        # a trunk between through-hole pads stays on the underside, so the tracks laid later can cross it on top
        only = (1,) if trunk and len(pad_layers(pad)) == 2 else (0, 1)
        path = astar(grid, net, cells, trees[name], half_w, layers_allowed=only, start_layers=pad_layers(pad))
        if path is None and only != (0, 1):
            path = astar(grid, net, cells, trees[name], half_w, start_layers=pad_layers(pad))
        if path is None:
            failures.append('%s: %s-%s' % (name, pad.GetParentFootprint().GetReference(), pad.GetNumber()))
        else:
            t, v = emit(board, grid, net, nets[name], path, half_w)
            stats[0] += t
            stats[1] += v
            trees[name] |= set(path)
            trees[name] |= own
        joined[name].append(pad)

    def pre_pads(name):
        pre, pre_w = (first or {}).get(name, ([], None))
        want = set(pre)
        got = [p for p in pads_of.get(name, []) if (p.GetParentFootprint().GetReference(), p.GetNumber()) in want]
        got.sort(key=lambda p: pre.index((p.GetParentFootprint().GetReference(), p.GetNumber())))
        return got, pre_w

    for name in early:
        got, pre_w = pre_pads(name)
        if log:
            log('%s trunk (%d pads)' % (name, len(got)))
        for pad in got:
            join(name, pad, pre_w / 2, trunk=True)

    def route_net(name):
        pads = pads_of.get(name, [])
        if len(pads) < 2:
            return
        half_w = widths.get(name, default_w) / 2
        got, pre_w = pre_pads(name)
        for pad in got:
            if pad not in joined.get(name, []):
                join(name, pad, pre_w / 2, trunk=True)
        todo = [p for p in pads if p not in joined.get(name, [])]
        if name in smd_only:                                # the rest of this net is left to a copper fill
            todo = [p for p in todo if len(pad_layers(p)) == 1]
        while todo:
            if name in joined:                              # nearest pad to what is already joined, each time
                done = joined[name]
                todo.sort(key=lambda p: min((p.GetPosition() - q.GetPosition()).EuclideanNorm() for q in done))
            join(name, todo.pop(0), half_w)

    def rip(name):
        """Take a net's tracks and vias off the board and off the grid; its pads stay."""
        code = netcode[name]
        gone = set()
        for t in list(board.GetTracks()):
            if t.GetNetname() == name:
                if t.GetClass() == 'PCB_VIA':
                    gone.add((round(TO(t.GetPosition().x), 3), round(TO(t.GetPosition().y), 3)))
                board.Remove(t)
        grid.holes = [h_ for h_ in grid.holes if (round(h_[0], 3), round(h_[1], 3)) not in gone]
        for layer in (0, 1):
            own, bas = grid.own[layer], base[layer]
            for i_, c_ in enumerate(own):
                if c_ == code:
                    own[i_] = bas[i_]
        trees.pop(name, None)
        joined.pop(name, None)
        failures[:] = [f_ for f_ in failures if not f_.startswith(name + ':')]

    for name in order:
        if log:
            log('%s (%d pads), %d not routed so far' % (name, len(pads_of.get(name, [])), len(failures)))
        route_net(name)
    # rip-up: for a pad that could not be joined, find whose tracks are in the way, lift them and this net, lay this
    # net first and then the others again. Kept only if it leaves fewer pads unjoined than before.
    key_of = {(p.GetParentFootprint().GetReference(), p.GetNumber(), name): p for name, ps in pads_of.items() for p in ps}
    for _ in range(ripups):
        if not failures:
            break
        progress = False
        for f in list(failures):
            if f not in failures:
                continue
            name, rest = f.split(': ')
            ref, num = rest.rsplit('-', 1)
            pad = key_of.get((ref, num, name))
            if pad is None or name not in trees or name in early:
                continue
            half_w = widths.get(name, default_w) / 2
            crossed = blockers(grid, base, netcode[name], pad_cells(grid, pad), trees[name], half_w, pad_layers(pad))
            names = [code_name[c] for c in (crossed or ()) if c in code_name]
            if not crossed or any(n in early for n in names) or len(names) > 4:
                continue
            before = len(failures)
            for n in [name] + names:
                rip(n)
            for n in [name] + names:
                route_net(n)
            if log:
                log('rip-up for %s: lifted %s; unjoined %d -> %d' % (f, ', '.join(names), before, len(failures)))
            progress = progress or len(failures) < before
        if not progress:
            break
    return failures, stats, grid


def stitch(board, grid, name, step):
    """GND stitching vias on a 'step' mm grid wherever both layers are free, so the two GND pours act as one."""
    net = grid_net = None
    nets = board.GetNetsByName()
    # the GND code is whatever paint_board / route gave it: read it back from a GND pad
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            if pad.GetNetname() == name:
                ix, iy = grid.cell(TO(pad.GetPosition().x), TO(pad.GetPosition().y))
                grid_net = grid.own[0][iy * grid.nx + ix]
                break
        if grid_net:
            break
    rv = VIA_D / 2 + CLEAR + GRID_MARGIN + 0.1
    n = 0
    y = grid.y0 + step / 2
    while y < grid.y0 + grid.ny * PITCH:
        x = grid.x0 + step / 2
        while x < grid.x0 + grid.nx * PITCH:
            ix, iy = grid.cell(x, y)
            if 0 <= ix < grid.nx and 0 <= iy < grid.ny and grid.free_for(0, ix, iy, -999, rv) and grid.free_for(1, ix, iy, -999, rv) \
                    and via_hole_ok(grid, x, y):
                grid.holes.append((x, y, VIA_DRILL / 2))
                v = pcbnew.PCB_VIA(board)
                v.SetPosition(pcbnew.VECTOR2I(MM(x), MM(y)))
                v.SetWidth(MM(VIA_D))
                v.SetDrill(MM(VIA_DRILL))
                v.SetNet(nets[name])
                board.Add(v)
                for layer in (0, 1):
                    grid.paint_disc(layer, x, y, VIA_D / 2, grid_net)
                n += 1
            x += step
        y += step
    return n
