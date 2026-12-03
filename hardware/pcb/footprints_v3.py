"""Write the four footprints KiCad's libraries do not have, into controller-v3/Tilt.pretty. Each is drawn from the
maker's drawing named beside it (docs/pcb-v3-concept.md lists the datasheets).

  python3 hardware/pcb/footprints_v3.py
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
LIB = os.path.join(HERE, 'controller-v3', 'Tilt.pretty')


def _pad(num, x, y, size, drill, shape='circle'):
    d = '(drill oval %s %s)' % drill if isinstance(drill, tuple) else '(drill %s)' % drill
    return '  (pad "%s" thru_hole %s (at %s %s) (size %s %s) %s (layers "*.Cu" "*.Mask"))' % (num, shape, x, y, size[0], size[1], d)


def _rect(layer, x0, y0, x1, y1, w=0.1):
    return '  (fp_rect (start %s %s) (end %s %s) (stroke (width %s) (type solid)) (fill no) (layer "%s"))' % (x0, y0, x1, y1, w, layer)


def _line(layer, x0, y0, x1, y1, w=0.12):
    return '  (fp_line (start %s %s) (end %s %s) (stroke (width %s) (type solid)) (layer "%s"))' % (x0, y0, x1, y1, w, layer)


def footprint(name, descr, body, pads, extra=()):
    """body: (x0, y0, x1, y1) of the part on the board; the courtyard is 0.25 outside it and the pads."""
    xs = [body[0], body[2]] + [p[1] - p[3][0] / 2 for p in pads] + [p[1] + p[3][0] / 2 for p in pads]
    ys = [body[1], body[3]] + [p[2] - p[3][1] / 2 for p in pads] + [p[2] + p[3][1] / 2 for p in pads]
    c = (round(min(xs) - 0.25, 2), round(min(ys) - 0.25, 2), round(max(xs) + 0.25, 2), round(max(ys) + 0.25, 2))
    rows = ['(footprint "%s" (version 20240108) (generator "footprints_v3.py") (layer "F.Cu")' % name,
            '  (descr "%s")' % descr,
            '  (property "Reference" "REF**" (at 0 %s 0) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.12))))' % (c[1] - 1),
            '  (property "Value" "%s" (at 0 %s 0) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))' % (name, c[3] + 1),
            '  (attr through_hole)',
            _rect('F.Fab', *body), _rect('F.CrtYd', *c, w=0.05)]
    rows += [_pad(*p) for p in pads]
    rows += list(extra)
    return '\n'.join(rows) + '\n)\n'


FOOTPRINTS = {
    # Bourns MF-R110 (mfr.pdf): leads 5.1 apart, dia 0.81; body 8.9 x 3.0 at most
    'Fuse_Bourns_MF-R110': footprint(
        'Fuse_Bourns_MF-R110', 'Bourns MF-R110 resettable fuse, radial, leads 5.1 mm apart',
        (-1.9, -1.5, 7.0, 1.5), [('1', 0, 0, (2.0, 2.0), 1.0), ('2', 5.1, 0, (2.0, 2.0), 1.0)]),
    # Same Sky PJ-007 (pj-007.pdf, recommended PCB layout): origin at the middle of its face, body 5.0 x 11.1 behind
    # it; 2 (sleeve) 6.0 back, 3 (sleeve switch) 8.3 back and 2.8 to the side (seen from above with the face away from
    # you: the left), 1 (center pin) 10.9 back. The maker draws slots 1.5 x 1.0 for the 1.0 x 0.4 tabs; these are round
    # 1.3 mm holes, which take the tabs as well and which every board house drills without a question
    'BarrelJack_SameSky_PJ-007': footprint(
        'BarrelJack_SameSky_PJ-007', 'Same Sky (CUI) PJ-007 DC jack for a 3.5 x 1.35 mm plug; origin at its face',
        (-2.5, 0, 2.5, 11.1),
        [('1', 0, 10.9, (2.6, 2.0), 1.3, 'oval'), ('2', 0, 6.0, (2.6, 2.0), 1.3, 'oval'),
         ('3', -2.8, 8.3, (2.0, 2.6), 1.3, 'oval')],
        [_line('F.SilkS', -2.6, 0.1, -2.6, 5.0), _line('F.SilkS', 2.6, 0.1, 2.6, 5.0)]),
}
# Keystone 590 (leaf, -) and 596 (button, +), catalog M65 p. 11 and p. 35: the plate stands on the "L" line; the base
# is 6.3 deep behind it and 9.1 wide; two legs 3.0 behind the line, 8.9 apart, in dia 1.4 holes (the catalog's 1.3 and
# 0.1 for the board house's plating). The third leg, on
# the line itself, is clipped off: the board is cut away there for the cell. Origin: on the line, at the cell's axis.
for _name, _what, _mark in (('Keystone_590_TwoLegs', 'leaf spring contact (cell -)', '-'), ('Keystone_596_TwoLegs', 'button contact (cell +)', '+')):
    FOOTPRINTS[_name] = footprint(
        _name, 'Keystone %s %s, middle leg clipped; origin on the plate, base behind it' % (_name[9:12], _what),
        (-4.55, -6.3, 4.55, 0), [('1', -4.45, -3.0, (2.4, 2.4), 1.4), ('1', 4.45, -3.0, (2.4, 2.4), 1.4)],
        [_line('F.SilkS', -4.55, -0.2, 4.55, -0.2, 0.2),
         '  (fp_text user "%s" (at 0 -3.0 0) (layer "F.SilkS") (effects (font (size 1.6 1.6) (thickness 0.25))))' % _mark])


def main():
    os.makedirs(LIB, exist_ok=True)
    for name, text in FOOTPRINTS.items():
        with open(os.path.join(LIB, name + '.kicad_mod'), 'w') as f:
            f.write(text)
    print('wrote %d footprints to %s' % (len(FOOTPRINTS), LIB))


if __name__ == '__main__':
    main()
