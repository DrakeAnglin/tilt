"""Write the v3 controller's KiCad schematic from netlist_v3.py (the same source as the board), so the two always
agree. Every part is a KiCad library symbol; every pin gets a net label or a no-connect flag, grouped by function on
an A3 sheet. Checked by KiCad's ERC and by the board DRC's schematic-parity check:

  python3 hardware/pcb/schematic_v3.py
  kicad-cli sch erc hardware/pcb/controller-v3/controller-v3.kicad_sch
  kicad-cli pcb drc --schematic-parity hardware/pcb/controller-v3/controller-v3.kicad_pcb
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import netlist_v3 as N  # noqa: E402
import schematic as S  # noqa: E402  (the v2 writer: its symbol-reading helpers)

OUT = os.path.join(HERE, 'controller-v3', 'controller-v3.kicad_sch')
PROJECT = 'controller-v3'

SYM = {  # footprint key -> (library, symbol)
    'R': ('Device', 'R'), 'PR02': ('Device', 'R'), 'C': ('Device', 'C'), 'CB': ('Device', 'C'),
    'CP8': ('Device', 'C_Polarized'), 'CP6': ('Device', 'C_Polarized'), 'LED': ('Device', 'LED'), 'DV': ('Device', 'D'), 'ZV': ('Device', 'D_Zener'),
    'NTC': ('Device', 'Thermistor_NTC'), 'FUSE4A': ('Device', 'Polyfuse'), 'FUSE1A': ('Device', 'Polyfuse'),
    'SOCK10': ('Connector_Generic', 'Conn_01x10'), 'XH2': ('Connector_Generic', 'Conn_01x02'),
    'RJ12': ('Connector_Generic', 'Conn_01x06'), 'BAT+': ('Connector_Generic', 'Conn_01x01'),
    'BAT-': ('Connector_Generic', 'Conn_01x01'),
    'DCJACK': ('Connector', 'Barrel_Jack_Switch'), 'BTN': ('Switch', 'SW_Push'),
    'HOLE': ('Mechanical', 'MountingHole'), 'LINK': ('Jumper', 'Jumper_2_Open'),
    'HDR5': ('Connector_Generic', 'Conn_01x05'), 'HDR4': ('Connector_Generic', 'Conn_01x04'),
    # KiCad's AO3401A is drawn from its TP0610T (a P-channel FET: 1 gate, 2 source, 3 drain)
    'SOT23': ('Transistor_FET', 'TP0610T'),
    'SOT23-6': ('Battery_Management', 'BQ21040DBV'),
    # KiCad has no RT9080 symbol; the AP2204K's (which KiCad's AP2112K is drawn from) is the same package with the same pins (1 VIN, 2 GND, 3 EN, 4 NC, 5 VOUT)
    'SOT23-5': ('Regulator_Linear', 'AP2204K-1.5'),
    'SOIC8': ('Tilt', 'AO4805'),
}
# TL431 in TO-92: 1 reference, 2 anode, 3 cathode. 2N3906's symbol is drawn from Q_PNP_EBC: 1 emitter, 2 base, 3 collector
BY_REF = {'U3': ('Reference_Voltage', 'TL431LP'), 'U4': ('Reference_Voltage', 'TL431LP'), 'Q5': ('Transistor_BJT', 'Q_PNP_EBC'),
          'Q9': ('Transistor_BJT', 'Q_NPN_EBC'), 'D6': ('Device', 'D_Schottky')}
FLAGS = ('GND', 'CHG_IN')                        # nets fed from a connector or the cell: tell ERC they are powered


def _pin(num, name, x, y, ang):
    return ('      (pin passive line (at %s %s %s) (length 2.54) (name "%s" (effects (font (size 1.27 1.27)))) '
            '(number "%s" (effects (font (size 1.27 1.27)))))' % (x, y, ang, name, num))


# our own symbol for the AO4805 (two P-channel FETs in a SOIC-8; pins from its datasheet, p. 1)
AO4805 = '\n'.join([
    '  (symbol "AO4805" (pin_names (offset 0.508)) (exclude_from_sim no) (in_bom yes) (on_board yes)',
    '    (property "Reference" "Q" (at 0 8.89 0) (effects (font (size 1.27 1.27))))',
    '    (property "Value" "AO4805" (at 0 -8.89 0) (effects (font (size 1.27 1.27))))',
    '    (property "Footprint" "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))',
    '    (property "Datasheet" "https://www.aosmd.com/res/data_sheets/AO4805.pdf" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))',
    '    (symbol "AO4805_0_1" (rectangle (start -7.62 6.35) (end 7.62 -6.35) (stroke (width 0.254) (type default)) (fill (type background))))',
    '    (symbol "AO4805_1_1"',
    _pin(1, 'S2', -10.16, 3.81, 0), _pin(2, 'G2', -10.16, 1.27, 0), _pin(3, 'S1', -10.16, -1.27, 0), _pin(4, 'G1', -10.16, -3.81, 0),
    _pin(5, 'D1', 10.16, -3.81, 180), _pin(6, 'D1', 10.16, -1.27, 180), _pin(7, 'D2', 10.16, 1.27, 180), _pin(8, 'D2', 10.16, 3.81, 180),
    '    )', '  )'])
OURS = {'AO4805': AO4805}

P = N.PORT
GROUPS = [  # (title, refs, (x, y) of the first, (dx, dy) between them)
    ('ESP32-C6 SuperMini (sockets)', ['J1', 'J2'], (40, 45), (45, 0)),
    ('DC jack and its input: a 5 V charger or the panels', ['J4', 'Q4', 'R1', 'D1', 'U3', 'R2', 'R3', 'U4', 'R4', 'R5', 'Q5', 'R6', 'R7', 'R8', 'R18', 'C9', 'R19', 'R13', 'R14', 'C3'], (140, 45), (15, 0)),
    ('Charger', ['U1', 'C1', 'C15', 'C2', 'R9', 'R10', 'R11', 'TH1', 'R12', 'D5', 'R54'], (40, 105), (26, 0)),
    ('Cell, fuse, 3.3 V', ['BT1', 'BT2', 'J5', 'F4', 'Q6', 'Q7', 'Q8', 'Q9', 'R50', 'R51', 'R52', 'R53', 'D6', 'C5', 'R15', 'R16', 'C4', 'U2', 'C6', 'C7', 'R17', 'C8', 'SW1'], (40, 150), (16, 0)),
]
for _n in (1, 2, 3):
    _r, _c = 20 + 10 * (_n - 1), 10 + 10 * (_n - 1)
    GROUPS.append(('Port %d' % _n, [P[_n]['jack'], P[_n]['fuse'], P[_n]['switch']] + ['R%d' % (_r + k) for k in range(6)]
                   + ['C%d' % (_c + k) for k in range(5)], (40, 195 + 32 * (_n - 1)), (24, 0)))
GROUPS.append(('Screw holes; wire links to the end section', ['H1', 'H2', 'H3', 'H4', 'H5', 'H6', 'W1', 'W2', 'J9', 'J10'], (330, 105), (14, 0)))


def main():
    root = S.uid()
    libs, out, labels = {}, [], []

    def place(ref, value, lib, name, fp, pads, x, y, in_bom='yes'):
        lid = '%s:%s' % (lib, name)
        if lid not in libs:
            libs[lid] = (OURS[name].replace('(symbol "%s"' % name, '(symbol "Tilt:%s"' % name, 1) if lib == 'Tilt'
                         else S.lib_symbol(lib, name))
        x, y = S.snap(x), S.snap(y)
        pin_uuid = ''.join('(pin "%s" (uuid "%s"))' % (num, S.uid()) for num, *_ in S.pins(libs[lid]))
        out.append('''(symbol (lib_id "%s") (at %.2f %.2f 0) (unit 1) (exclude_from_sim no) (in_bom %s) (on_board yes) (dnp no) (uuid "%s")
  (property "Reference" "%s" (at %.2f %.2f 0) (effects (font (size 1.27 1.27))))
  (property "Value" "%s" (at %.2f %.2f 0) (effects (font (size 1.0 1.0))))
  (property "Footprint" "%s" (at %.2f %.2f 0) (effects (font (size 1.27 1.27)) (hide yes)))
  (property "Datasheet" "" (at %.2f %.2f 0) (effects (font (size 1.27 1.27)) (hide yes)))
  %s
  (instances (project "%s" (path "/%s" (reference "%s") (unit 1)))))''' % (
            lid, x, y, in_bom, S.uid(), ref, x + 2, y - 9, value.replace('"', "'"), x + 2, y + 11, fp, x, y, x, y,
            pin_uuid, PROJECT, root, ref))
        for num, px, py, ang in S.pins(libs[lid]):
            wx, wy = x + px, y - py                    # symbol y is up, sheet y is down
            net = pads.get(num)
            if net:
                la = (ang + 180) % 360               # the label points away from the part
                labels.append('(global_label "%s" (shape passive) (at %.2f %.2f %d) (fields_autoplaced yes) '
                              '(effects (font (size 1.0 1.0)) (justify %s)) (uuid "%s"))'
                              % (net, wx, wy, la, 'right' if la in (180, 270) else 'left', S.uid()))
            else:
                labels.append('(no_connect (at %.2f %.2f) (uuid "%s"))' % (wx, wy, S.uid()))

    for title, refs, (x0, y0), (dx, dy) in GROUPS:
        labels.append('(text "%s" (exclude_from_sim no) (at %.2f %.2f 0) (effects (font (size 2 2) bold) (justify left)) (uuid "%s"))'
                      % (title, x0 - 10, y0 - 22, S.uid()))
        for k, ref in enumerate(refs):
            p = N.BY_REF[ref]
            lib, name = BY_REF.get(ref) or SYM[p['fp']]
            place(ref, p['value'], lib, name, N.FP[p['fp']], p['pads'], x0 + k * dx, y0 + k * dy, 'no' if ref[0] == 'H' else 'yes')
    for k, net in enumerate(FLAGS):
        place('#FLG%d' % (k + 1), 'PWR_FLAG', 'power', 'PWR_FLAG', '', {'1': net}, 330 + 20 * k, 60, 'no')
    drawn = {r for g in GROUPS for r in g[1]}
    missing = [p['ref'] for p in N.PARTS if p['ref'] not in drawn]
    assert not missing, 'not on the sheet: %s' % missing
    sch = '''(kicad_sch (version 20231120) (generator "eeschema") (generator_version "8.0") (uuid "%s") (paper "A3")
  (title_block (title "Tilt controller v3") (company "github.com/DrakeAnglin/tilt") (comment 1 "Generated from hardware/pcb/netlist_v3.py"))
  (lib_symbols
%s
  )
%s
%s
  (sheet_instances (path "/" (page "1")))
)
''' % (root, '\n'.join(libs.values()), '\n'.join(out), '\n'.join(labels))
    d = os.path.dirname(OUT)
    os.makedirs(d, exist_ok=True)
    open(OUT, 'w').write(sch)
    # project library tables: KiCad's own libraries, and ours beside the project
    sym_libs = sorted({lib for lib, _ in list(SYM.values()) + list(BY_REF.values())} | {'power'})
    open(os.path.join(d, 'Tilt.kicad_sym'), 'w').write('(kicad_symbol_lib (version 20231120) (generator "schematic_v3.py")\n%s\n)\n' % '\n'.join(OURS.values()))
    open(os.path.join(d, 'sym-lib-table'), 'w').write('(sym_lib_table\n  (version 7)\n%s)\n' % ''.join(
        '  (lib (name "%s")(type "KiCad")(uri "%s")(options "")(descr ""))\n'
        % (l, '${KIPRJMOD}/Tilt.kicad_sym' if l == 'Tilt' else S.SYMLIB + l + '.kicad_sym') for l in sym_libs))
    fplib = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/'
    fp_libs = sorted({v.split(':')[0] for v in N.FP.values()})
    open(os.path.join(d, 'fp-lib-table'), 'w').write('(fp_lib_table\n  (version 7)\n%s)\n' % ''.join(
        '  (lib (name "%s")(type "KiCad")(uri "%s")(options "")(descr ""))\n'
        % (l, '${KIPRJMOD}/Tilt.pretty' if l == 'Tilt' else fplib + l + '.pretty') for l in fp_libs))
    pro = os.path.join(d, PROJECT + '.kicad_pro')
    if not os.path.exists(pro):
        open(pro, 'w').write('{"meta": {"filename": "%s.kicad_pro", "version": 1}}\n' % PROJECT)
    print('wrote', OUT, '(%d symbols)' % len(out))


if __name__ == '__main__':
    main()
