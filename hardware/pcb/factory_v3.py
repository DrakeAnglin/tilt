"""PCB v3: the files an assembler needs to build the board (JLCPCB's form): a parts list with its catalog numbers and
a placement file, for three ports and for one. Made from the saved board file and the parts list in netlist_v3.py;
no KiCad needed.

    python3 hardware/pcb/factory_v3.py              write controller-v3/factory/
    python3 hardware/pcb/factory_v3.py --stock 5    ask the assembler's catalog what it has today, for 5 boards

The board is the hand-solder board: the same Gerbers. The assembler fits everything but what is in BY_HAND.
docs/pcb-v3-concept.md, "The factory files", says what is checked and what is not.
"""
import csv
import hashlib
import io
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import copper_v3 as K  # noqa: E402
import netlist_v3 as N  # noqa: E402

PCB = K.PCB
OUT = os.path.join(HERE, 'controller-v3', 'factory')

# Not fitted by the assembler, and why. Holes (J9, J10, H1 to H6) are not parts at all.
BY_HAND = {
    'BT1': 'the + contact: its middle leg is clipped off first',
    'BT2': 'the - contact: its middle leg is clipped off first',
    'D5': 'the charge light: which LED shows through the roof is a first-print check',
    'W1': 'wire link, only for three blinds',
    'W2': 'wire link, only for three blinds',
}
NOT_PARTS = ('J9', 'J10', 'H')

# The catalog: netlist value -> (what to order, JLCPCB / LCSC number, a stand-in number or '', note).
# Looked up 2026-12-03. Stock moves: --stock asks again.
CATALOG = {
    'BQ21040DBV': ('TI BQ21040DBVR', 'C202311', '', ''),
    'RT9080-33GJ5': ('Richtek RT9080-33GJ5', 'C841192', '', ''),
    'AO3401A': ('Alpha & Omega AO3401A', 'C15127', '', ''),
    'AO4805': ('Alpha & Omega AO4805', 'C38943', '', ''),
    'TL431B (TO-92)': ('TI TL431BILP', 'C1575407', 'C2156575', 'stand-in: the same chip on tape (TL431BILPR)'),
    '2N3906': ('onsemi 2N3906BU', 'C124483', '', ''),
    '2N3904': ('onsemi 2N3904BU', 'C124482', '', ''),
    '12V zener (BZX79-C12)': ('onsemi 1N5242BTR, 12 V', 'C512863', '', ''),
    'BAT43': ('ST BAT43', 'C2969830', 'C2798198', 'stand-in: ST BAT42, the same leak, a higher forward voltage'),
    'Bourns MF-RG400 (4 A)': ('Bourns MF-RG400', 'C2154032', '', ''),
    'Bourns MF-R110 (1.1 A)': ('Bourns MF-R110', 'C208481', '', ''),
    '10k NTC (Vishay NTCLE100E3103JB0)': ('Vishay NTCLE100E3103JB0', 'C141588', '', 'bend the bead over to the cell by hand'),
    'DC jack (Same Sky PJ-007), center +: a 5 V charger or the panels': ('Same Sky (CUI) PJ-007', 'C3095198', '', ''),
    'Reset (C&K PTS645VL39-2 LFS)': ('C&K PTS645VL39-2 LFS', 'C285523', 'C285519',
                                     'stand-in: PTS645VK39-2 LFS, the same body, twice the push (2.6 N)'),
    'Cell with a lead (JST-XH 2-pin)': ('JST B2B-XH-A', 'C158012', '', ''),
    'RJ12 port %d (Amphenol 87180-066LF)': ('Amphenol 87180-066LF', 'C599113', '', ''),
    'ESP32-C6 SuperMini socket': ('1x10 socket, 2.54 mm, 8.5 mm high (HCTL PM254-1-10-Z-8.5)', 'C2897373', '', ''),
    '100k': ('100k 1% 1/4 W (Yageo MFR-25FBF52-100K)', 'C1364475', '', ''),
    '41.2k 1%': ('41.2k 1% (Vishay MRS25000C4122FCT00)', 'C1235861', 'C1367090', 'stand-in: Yageo MFR-25FBF52-41K2'),
    '30.1k 1%': ('30.1k 1% (Yageo MFR-25FBF52-30K1)', 'C1372608', '', ''),
    '69.8k 1%': ('69.8k 1% (Yageo MFR-25FBF52-69K8)', 'C1364213', 'C1366365', 'stand-in: Vishay MRS25000C6982FCT00'),
    '680': ('680 1% 1/4 W (Yageo MFR-25FBF52-680R)', 'C1369893', '', ''),
    '2.2k 0.6W (Vishay MRS25)': ('2.2k 1% 0.6 W (Yageo MF0207FTE52-2K2)', 'C1375165', 'C3523476', 'stand-in: Vishay MRS25000C2201FCT00'),
    '2.2k': ('2.2k 1% 1/4 W (Yageo MFR-25FBF52-2K2)', 'C3454390', '', ''),
    '1k': ('1k 1% 1/4 W (Yageo MFR-25FBF52-1K)', 'C1364484', '', ''),
    '237k 1%': ('237k 1% (Yageo MF0207FTE52-237K)', 'C1375163', 'C1364255', 'stand-in: Yageo MFR-25FBF52-237K'),
    '22k': ('22k 1% 1/4 W (CCO MF1/4W-22K)', 'C119354', '', ''),
    '1M': ('1M 1% 1/4 W (Yageo MFR-25FBF52-1M)', 'C3371307', '', ''),
    '470k': ('470k 1% 1/4 W (CCO MF1/4W-470K)', 'C119381', '', ''),
    '47k': ('47k 1% 1/4 W (Yageo MFR-25FBF52-47K)', 'C1369890', '', ''),
    '10k': ('10k 1% 1/4 W (Yageo MFR-25FBF52-10K)', 'C1519255', '', ''),
    '220': ('220 1% 1/4 W (Yageo MFR-25FBF52-220R)', 'C3537012', '', ''),
    '6.8 2W (Vishay PR02)': ('6.8 ohm 2 W (Vishay PR02000206808JR500)', 'C1741681', 'C479352',
                             'stand-in: VO MF2WS 6.8 ohm 2 W metal film, 4.5 x 11 mm'),
    '1uF': ('1 uF 50 V X7R, legs 5 mm apart (Murata RDER71H105K2M1H03A)', 'C1620132', '', ''),
    '100nF': ('100 nF 50 V X7R, legs 5 mm apart (Murata RDER71H104K0M1H03A)', 'C527620', '', ''),
    '10nF': ('10 nF 50 V C0G, legs 5 mm apart (TDK FG28C0G1H103JNT06)', 'C1620115', '', ''),
    '10uF ceramic': ('10 uF 25 V X7R ceramic, legs 5 mm apart (TDK FG26X7R1E106KRT06)', 'C531341', '', ''),
    '22uF ceramic': ('22 uF 50 V X7S ceramic, legs 5 mm apart (Murata RDEC71H226MWK1H03B)', 'C1620008', '',
                     'its body size against the footprint (7.0 x 3.5 mm) is not checked'),
    '220uF 16V': ('220 uF 16 V, 6.3 x 11 mm (Rubycon 16YXJ220M6.3X11)', 'C88757', '', ''),
    '470uF 10V': ('470 uF 10 V, 8 x 11.5 mm (SamYoung NXA 10V470 M 8*11.5)', 'C350136', '', ''),
}
ALIAS = {'1.0k': '1k'}

# Degrees added to KiCad's angle for the assembler's own idea of "not turned" (the list JLCPCB's KiCad tools use).
# Not proven on this board: the assembler's placement picture is the check, for the nine surface-mount parts.
TURN = {'SOT-23': 180, 'SOT-23-5_HandSoldering': 180, 'SOT-23-6_Handsoldering': 180, 'SOIC-8_3.9x4.9mm_P1.27mm': 270}

BOM_HEAD = ['Comment', 'Designator', 'Footprint', 'JLCPCB Part #']
CPL_HEAD = ['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation']


def catalog(value):
    """The catalog entry for a part's value in the parts list."""
    v = ALIAS.get(value, value)
    if v in CATALOG:
        return CATALOG[v]
    if v.startswith('RJ12 port'):
        return CATALOG['RJ12 port %d (Amphenol 87180-066LF)']
    if v.startswith('ESP32-C6 SuperMini socket'):
        return CATALOG['ESP32-C6 SuperMini socket']
    raise KeyError('no catalog entry for %r' % value)


def footprints(path=PCB):
    """{ref: dict(fp, x, y, rot, layer, joints, smd)} from the board file, mm and degrees. x, y: the middle of the
    part's pads. joints: the pads that get solder."""
    with open(path) as f:
        top = K.parse(f.read())
    out = {}
    for n in top:
        if not isinstance(n, list) or n[0] != 'footprint':
            continue
        at = K.get(n, 'at')
        fx, fy, deg = float(at[1]), float(at[2]), float(at[3]) if len(at) > 3 else 0.0
        ref = [p[2] for p in n if isinstance(p, list) and p[0] == 'property' and p[1] == 'Reference'][0]
        pads = [p for p in n if isinstance(p, list) and p[0] == 'pad' and p[2] != 'np_thru_hole']
        xs, ys = [], []
        for p in pads:
            a = K.get(p, 'at')
            dx, dy, rot = float(a[1]), float(a[2]), math.radians(deg)
            xs.append(fx + dx * math.cos(rot) + dy * math.sin(rot))
            ys.append(fy - dx * math.sin(rot) + dy * math.cos(rot))
        out[ref] = dict(fp=n[1].split(':')[-1], rot=deg, layer=K.get(n, 'layer')[1], joints=len(pads),
                        smd=any(p[2] == 'smd' for p in pads),
                        x=(min(xs) + max(xs)) / 2 if xs else fx, y=(min(ys) + max(ys)) / 2 if ys else fy)
    return out


def fitted(ports=3, places=None):
    """The parts the assembler fits, in the parts list's order. ports: 3 = the whole board; 1 = nothing on the end
    section (it is sawn off afterwards)."""
    places = places or footprints()
    out = []
    for p in N.PARTS:
        ref = p['ref']
        if ref in BY_HAND or ref.startswith(NOT_PARTS):
            continue
        if ports == 1 and places[ref]['y'] > N.C['main_len']:
            continue
        out.append(p)
    return out


def _order(ref):
    head = ref.rstrip('0123456789')
    return head, int(ref[len(head):])


def bom_rows(ports=3, places=None):
    """One row for each catalog number: comment, the parts' names, footprint, number."""
    places = places or footprints()
    groups = {}
    for p in fitted(ports, places):
        what, code, _, _ = catalog(p['value'])
        groups.setdefault((code, places[p['ref']]['fp']), (what, []))[1].append(p['ref'])
    rows = [[what, ','.join(sorted(refs, key=_order)), fp, code] for (code, fp), (what, refs) in groups.items()]
    return sorted(rows, key=lambda r: _order(r[1].split(',')[0]))


def cpl_rows(ports=3, places=None):
    """One row for each part: name, x, y (up the page, as in the Gerbers), side, angle."""
    places = places or footprints()
    rows = []
    for p in sorted(fitted(ports, places), key=lambda p: _order(p['ref'])):
        q = places[p['ref']]
        rows.append([p['ref'], '%.3fmm' % q['x'], '%.3fmm' % -q['y'], 'Top' if q['layer'] == 'F.Cu' else 'Bottom',
                     '%g' % ((q['rot'] + TURN.get(q['fp'], 0)) % 360)])
    return rows


def as_csv(head, rows):
    s = io.StringIO()
    w = csv.writer(s, lineterminator='\n')
    w.writerow(head)
    w.writerows(rows)
    return s.getvalue()


def record(places=None):
    """What the files are made from, and the counts the order form and the price depend on."""
    places = places or footprints()
    with open(PCB, 'rb') as f:
        rec = {'board file sha256': hashlib.sha256(f.read()).hexdigest(), 'assembly side': 'top only'}
    for ports in (3, 1):
        parts = fitted(ports, places)
        smd = [p['ref'] for p in parts if places[p['ref']]['smd']]
        rec['%d port%s' % (ports, 's' if ports > 1 else '')] = {
            'parts': len(parts), 'kinds of part': len(bom_rows(ports, places)), 'surface-mount parts': len(smd),
            'through-hole parts': len(parts) - len(smd),
            'solder joints': sum(places[p['ref']]['joints'] for p in parts),
            'through-hole joints': sum(places[p['ref']]['joints'] for p in parts if not places[p['ref']]['smd'])}
    rec['fitted by hand afterwards'] = dict(BY_HAND)
    rec['also by hand'] = [note for _, _, _, note in CATALOG.values() if 'by hand' in note]
    return rec


def files(places=None):
    """{file name: its text} for controller-v3/factory/."""
    places = places or footprints()
    out = {'factory.json': json.dumps(record(places), indent=1) + '\n'}
    for ports, name in ((3, '3-ports'), (1, '1-port')):
        out['bom-%s.csv' % name] = as_csv(BOM_HEAD, bom_rows(ports, places))
        out['cpl-%s.csv' % name] = as_csv(CPL_HEAD, cpl_rows(ports, places))
    return out


def write(out=OUT):
    os.makedirs(out, exist_ok=True)
    made = files()
    for name, text in made.items():
        with open(os.path.join(out, name), 'w') as f:
            f.write(text)
    return sorted(made)


URL = 'https://jlcpcb.com/api/overseas-pcb-order/v1/shoppingCart/smtGood/selectSmtComponentList'


def ask(code):
    """The assembler's catalog on one number: (stock, price each in $ for a few) or None if it is not there."""
    import urllib.request
    body = json.dumps({'keyword': code, 'currentPage': 1, 'pageSize': 25}).encode()
    req = urllib.request.Request(URL, body, {'Content-Type': 'application/json', 'User-Agent': 'Mozilla/5.0'})
    for c in json.load(urllib.request.urlopen(req, timeout=40))['data']['componentPageInfo']['list'] or []:
        if c['componentCode'] == code:
            return c.get('stockCount') or 0, ((c.get('componentPrices') or [{}])[0].get('productPrice') or 0.0)
    return None


def stock(boards=5, ports=3, fetch=ask, places=None):
    """[(number, what, needed, in stock, price each, stand-in number, its stock)] for every row of the parts list,
    and the parts' cost for one board at those prices. A number the catalog does not know has stock None."""
    places = places or footprints()
    out, cost = [], 0.0
    for what, refs, _, code in bom_rows(ports, places):
        need = len(refs.split(',')) * boards
        got = fetch(code)
        alt = next(a for w, c, a, _ in CATALOG.values() if c == code)
        alt_got = fetch(alt) if alt and (got is None or got[0] < need) else None
        price = (got or alt_got or (0, 0.0))[1]
        cost += price * need / boards
        out.append((code, what, need, got and got[0], price, alt, alt_got and alt_got[0]))
    return out, round(cost, 2)


def stock_report(rows, cost, boards):
    """The lines --stock prints: only the rows that are short, then the sum."""
    lines = []
    for code, what, need, got, _, alt, alt_got in rows:
        if got is not None and got >= need:
            continue
        s = '%-9s %s: need %d, has %s' % (code, what, need, 'no such number' if got is None else got)
        if alt:
            s += '; stand-in %s has %s' % (alt, alt_got if alt_got is not None else 'no such number')
        lines.append(s)
    lines.append('%d of %d kinds are in stock for %d boards; the parts for one board cost about $%.2f'
                 % (len(rows) - len(lines), len(rows), boards, cost))
    return lines


if __name__ == '__main__':
    if '--stock' in sys.argv:
        _n = int(sys.argv[sys.argv.index('--stock') + 1]) if sys.argv[-1] != '--stock' else 5
        for _ports in (3, 1):
            print('%d port%s:' % (_ports, 's' if _ports > 1 else ''))
            print('\n'.join('  ' + ln for ln in stock_report(*stock(_n, _ports), _n)))
        sys.exit(0)
    print('wrote', ', '.join(write()), 'in', OUT)
