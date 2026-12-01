"""PCB v3: how each part on the board is known to be right, and what the board draws when nothing is happening.

A part's value used to be checked only if somebody thought to simulate it. The charge light's resistor was not, and
at 1 k it would have used up a weak panel's whole charge. So every part in netlist_v3.py must be named here with the
way it was checked, the simulations' numbers must be the netlist's numbers, and the idle currents are added up from
the netlist itself. test_geometry.py fails when a part is added without a line here.

    python3 hardware/pcb/proof_v3.py        prints the list and the idle currents
"""
import re

import netlist_v3 as N

SIM_IN = 'sim_v3_input.py'
SIM_REST = 'sim_v3_rest.py'
SUM = 'idle-current sum below'
RATED = 'rating worked out in docs/pcb-v3-concept.md'
BENCH = 'not provable on the computer: bench test listed in the doc'

# ref -> how it was checked. A trailing * covers a numbered family (ports 1 to 3 use the same parts).
HOW = {
    # the jack's input
    'J4': 'datasheet footprint; fit study',
    'Q4': SIM_IN, 'R1': SIM_IN, 'D1': SIM_IN, 'U3': SIM_IN + ' (behavioral model); ' + BENCH, 'U4': SIM_IN + ' (behavioral model); ' + BENCH,
    'R2': SIM_IN, 'R3': SIM_IN, 'R4': SIM_IN, 'R5': SIM_IN, 'Q5': SIM_IN, 'R6': SIM_IN, 'R7': SIM_IN + '; ' + RATED,
    'R8': SIM_IN, 'R18': SIM_IN, 'C9': SIM_IN, 'R19': SIM_IN, 'C1': SIM_IN, 'C15': SIM_IN + ' (idle cases)',
    'R13': SIM_REST + ' dividers; ' + SUM, 'R14': SIM_REST + ' dividers; ' + SUM, 'C3': 'filter only: 1 M x 100 nF = 0.1 s',
    # the charger
    'U1': SIM_IN + ' (as a load); pins against the datasheet; ' + BENCH, 'R9': 'datasheet: 540 / 1 k = 0.54 A',
    'C2': 'datasheet: 1 uF at the output', 'R10': 'datasheet TS window: 4 to 43 C', 'R11': 'datasheet TS window: 4 to 43 C',
    'TH1': 'datasheet TS window: 4 to 43 C', 'R12': SUM, 'D5': SUM, 'R54': SUM + '; ESP high level 2.48 V',
    # the cell's line
    'BT1': 'fit study; ' + BENCH, 'BT2': 'fit study; ' + BENCH, 'J5': 'fit study', 'F4': SIM_REST + ' (as 40 mohm)',
    'Q6': SIM_REST, 'Q7': SIM_REST, 'Q8': SIM_REST, 'Q9': SIM_REST, 'R50': SIM_REST + '; ' + SUM, 'R51': SIM_REST + '; ' + SUM,
    'R52': SIM_REST + '; ' + SUM, 'R53': SIM_REST, 'D6': SIM_REST + '; ' + SUM, 'C5': SIM_REST,
    'R15': SIM_REST + ' dividers; ' + SUM, 'R16': SIM_REST + ' dividers; ' + SUM, 'C4': 'filter only: 0.5 M x 100 nF = 0.05 s',
    # 3.3 V
    'U2': 'pins against the datasheet; ' + SUM + '; ' + BENCH, 'C6': 'datasheet: 1 uF or more at the input',
    'C7': SIM_REST + ' sensor switch', 'R17': SIM_REST + ' reset', 'C8': SIM_REST + ' reset', 'SW1': SIM_REST + ' reset',
    # the ESP and the holes
    'J1': 'ESP32-C6 datasheet: strapping pins, analog pins', 'J2': 'ESP32-C6 datasheet: strapping pins, analog pins',
    'J9': 'holes only', 'J10': 'holes only; GPIO9 must stay high at start-up',
    # a port (1 to 3 alike)
    'J6': 'v2.2 pinout, in use', 'J7': 'v2.2 pinout, in use', 'J8': 'v2.2 pinout, in use',
    'F*': 'datasheet: holds 1.1 A, a motor stalls at 1 A',
    'Q1': SIM_REST + ' sensor switch', 'Q2': SIM_REST + ' sensor switch', 'Q3': SIM_REST + ' sensor switch',
    'R20': SIM_REST + ' sensor switch', 'R30': SIM_REST + ' sensor switch', 'R40': SIM_REST + ' sensor switch',
    'R21': SIM_REST + ' sensor switch', 'R31': SIM_REST + ' sensor switch', 'R41': SIM_REST + ' sensor switch',
    'R22': SIM_REST + ' sensor switch; ' + SUM, 'R32': SIM_REST + ' sensor switch; ' + SUM, 'R42': SIM_REST + ' sensor switch; ' + SUM,
    'C10': SIM_REST + ' sensor switch', 'C20': SIM_REST + ' sensor switch', 'C30': SIM_REST + ' sensor switch',
    'C14': SIM_REST + ' sensor switch', 'C24': SIM_REST + ' sensor switch', 'C34': SIM_REST + ' sensor switch',
    'R23': 'as v2.2, in use', 'R33': 'as v2.2, in use', 'R43': 'as v2.2, in use',
    'C11': 'as v2.2, in use', 'C21': 'as v2.2, in use', 'C31': 'as v2.2, in use',
    'R24': 'as v2.2, in use', 'R25': 'as v2.2, in use', 'R34': 'as v2.2, in use', 'R35': 'as v2.2, in use',
    'R44': 'as v2.2, in use', 'R45': 'as v2.2, in use',
    'C12': 'static only: 220 ohm x 10 nF = 2 us', 'C13': 'static only: 220 ohm x 10 nF = 2 us',
    'C22': 'static only: 220 ohm x 10 nF = 2 us', 'C23': 'static only: 220 ohm x 10 nF = 2 us',
    'C32': 'static only: 220 ohm x 10 nF = 2 us', 'C33': 'static only: 220 ohm x 10 nF = 2 us',
    'W*': 'a wire', 'H*': 'fit study',
}


def how(ref):
    return HOW.get(ref) or HOW.get(re.sub(r'\d+$', '*', ref))


def unchecked():
    """Parts in the netlist with no line above."""
    return [p['ref'] for p in N.PARTS if not how(p['ref'])]


def ohms(ref):
    m = re.match(r'([\d.]+)\s*([kM]?)', N.BY_REF[ref]['value'])
    return float(m.group(1)) * {'': 1.0, 'k': 1e3, 'M': 1e6}[m.group(2)]


# what the simulations use, against the netlist: (what, the simulation's number, the netlist's)
def sim_values():
    import sim_v3_input as SI
    import sim_v3_rest as SR
    return [('5.9 V hold divider', SI.REG, (ohms('R2'), ohms('R3'))), ('8.3 V cut-off divider', SI.CUT, (ohms('R4'), ohms('R5'))),
            ('wake resistor', SR.R_WAKE, ohms('R53')), ('cell guard FETs side by side', SR.N_GUARD, sum(r in N.BY_REF for r in ('Q6', 'Q7', 'Q8'))),
            ('drive resistor (heat)', 2.2e3, ohms('R7'))]


LED_V = 1.9          # a red light's voltage at 60 uA
# parts whose own idle current comes from a datasheet, in uA: (typical at 25 C, in a hot window at 60 C)
CHIPS = {'U1 charger, out of the cell': (1.0, 1.0), 'U2 regulator': (2.0, 4.0), 'D6 BAT43 leak at 4 V': (0.2, 5.0),
         'C5 470 uF leak': (3.0, 5.0)}


def idle(vcell=3.7, charging=False, vjack=4.35):
    """{path: uA} from the netlist's own resistor values. charging: a weak panel in the jack, held at vjack by the chip."""
    v33 = 3.3
    out = {'cell divider R15 + R16': vcell / (ohms('R15') + ohms('R16')) * 1e6,
           'cell guard pull-up R50': vcell / ohms('R50') * 1e6,
           'cell guard base R51 + R52': (vcell - 0.55) / ohms('R51') * 1e6 + 0.0}
    out.update({k: v[0] for k, v in CHIPS.items()})
    if charging:
        out = {'cell: ' + k: v for k, v in out.items()}
        out['cell: charge light R12 + D5'] = (v33 - LED_V) / ohms('R12') * 1e6
        out['cell: charge line pull-up R54'] = v33 / ohms('R54') * 1e6
        out['panel: charger chip (datasheet, at most)'] = 1000.0
        out['panel: hold divider R2 + R3'] = vjack / (ohms('R2') + ohms('R3')) * 1e6
        out['panel: cut-off divider R4 + R5'] = vjack / (ohms('R4') + ohms('R5')) * 1e6
        out['panel: bleed R19'] = vjack / ohms('R19') * 1e6
        out['panel: jack sense R13 + R14'] = vjack / (ohms('R13') + ohms('R14')) * 1e6
    return out


LIMIT_ASLEEP = 20.0        # uA out of the cell with no charger, the ESP board and the tilters not counted
LIMIT_PANEL = 1300.0       # uA a panel must give before any charge reaches the cell


def main():
    for p in N.PARTS:
        print('%-4s %-28s %s' % (p['ref'], p['value'][:28], how(p['ref']) or '*** NOT CHECKED ***'))
    for what, sim, net in sim_values():
        print('%-30s simulation %s, netlist %s%s' % (what, sim, net, '' if sim == net else '   *** DIFFERENT ***'))
    for title, cur in (('asleep on the cell, no charger', idle()), ('a weak panel charging', idle(charging=True))):
        print('\n%s (uA)' % title)
        for k, v in cur.items():
            print('  %-44s %7.1f' % (k, v))
        cell = sum(v for k, v in cur.items() if not k.startswith('panel'))
        print('  %-44s %7.1f' % ('from the cell', cell))
        if any(k.startswith('panel') for k in cur):
            print('  %-44s %7.1f' % ('from the panel', sum(v for k, v in cur.items() if k.startswith('panel'))))
    return 1 if unchecked() else 0


if __name__ == '__main__':
    raise SystemExit(main())
