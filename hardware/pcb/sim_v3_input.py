"""Simulate the v3 board's one-jack input (docs/pcb-v3-concept.md, decision 2) with the ngspice that ships inside
KiCad: what the charger chip sees, and what gets warm, for a 5 V charger, one to six solar panels, a wrong charger
and a backwards plug, at the parts' tolerance corners.

  python3 hardware/pcb/sim_v3_input.py            # the table
  python3 hardware/pcb/sim_v3_input.py --check    # exit 1 if any case misses its requirement

The circuit is the netlist's (netlist_v3.py): the AO4805's guard FET and pass FET, two TL431s on one node (one holds
the charger's side at 5.9 V, one turns the pass FET off above 8.3 V at the jack), a 2N3906, and a slow gate.
What is modeled from datasheet numbers, not from a maker's SPICE model:
  * AO4805: a level-1 P-FET set to 29 mohm at 4.5 V of gate drive, threshold -1.3 / -1.9 / -2.5 V, with its body diode
  * TL431: turns on over about 50 mV round its reference voltage (2.495 V, +-0.5 %) and cannot pull its cathode under about 2 V
  * BQ21040: takes 0.54 A, backs off to hold its input near 4.4 V, takes nothing above 6.65 V or below 3.3 V
  * a panel: 0.133 A short-circuit (0.8 W at 6 V), 7.2 V open (7.9 V cold), per panel
So this proves the circuit's logic and its margins. It does not prove the real parts' curves: that is the bench test.
"""
import ctypes
import os
import sys

LIB = '/Applications/KiCad/KiCad.app/Contents/PlugIns/sim/libngspice.0.dylib'
_out = []
_ng = None


def _lib():
    global _ng, _cb
    if _ng is None:
        _ng = ctypes.CDLL(LIB)
        P = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_void_p)
        E = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_int, ctypes.c_void_p)
        _cb = (P(lambda s, i, v: _out.append(s.decode()) or 0), P(lambda s, i, v: 0), E(lambda a, b, c, d, v: 0))
        _ng.ngSpice_Init(_cb[0], _cb[1], _cb[2], None, None, None, None)
    return _ng


def netlist(source, vth=-1.9, vref=2.495, tol=0.0, rg=2.2e3, cgs=1e-6, r6=100e3):
    """source: ('adapter', volts) | ('panel', count, open-circuit volts, sun 0..1). tol: the two dividers' resistors
    off by this fraction, in the direction that raises both set points (negative: lowers them)."""
    if source[0] == 'adapter':
        src = ['Vs js 0 PWL(0 0 5m %g)' % source[1], 'Rc js dcin 0.2']
    else:
        _, n, voc, sun = source
        src = ['Bp 0 dcin I = %g * max(1 - exp((V(dcin) - %g) / 0.35), 0) * min(time / 5m, 1)' % (n * 0.133 * sun, voc),
               'Rleak dcin 0 1Meg', 'Cpan dcin 0 100n']
    up, dn = 1 + tol, 1 - tol
    tl = 'I = 0.05 * (1 + tanh(60 * (V(%%s) - %g))) * 0.5 * (1 + tanh(20 * (V(tlk) - 1.9)))' % vref
    return ['one-jack input'] + src + [
        '* guard FET: drain to the jack, source to VPROT; its gate to ground through 100k, clamped by a 12 V zener',
        'M1 dcin guard_g vprot vprot PM', 'Db1 dcin vprot DB', 'R1 guard_g 0 100k', 'Dz guard_g vprot DZ',
        '* pass FET: fully on for a 5 V charger; holds the charger side at 5.9 V when the jack is higher; off above 8.3 V',
        'M2 chg_a byp_g vprot vprot PM', 'Db2 chg_a vprot DB', 'Vf chg_a chg_in 0',
        '* gate capacitance of each FET (1.3 nF, datasheet Ciss) and small capacitances at the comparator',
        'Cg1 guard_g vprot 1.3n', 'Cg2 byp_g vprot 1.3n', 'Ctl tlk 0 100p', 'Cq q5b vprot 20p',
        '* the gate moves slowly: a capacitor from gate to source, charged through Rg (toward off) and drained by R6\n'
        '* (toward on). The FET starts off and comes on over some milliseconds, and the loop cannot swing rail to rail',
        'Cgs byp_g vprot %g' % cgs, 'Rg q5c byp_g %g' % rg,
        '* regulator: TL431 on a divider from the charger side; it pulls the 2N3906 on, which lifts the gate',
        'R2 chg_in trip %g' % (REG[0] * up), 'R3 trip 0 %g' % (REG[1] * dn), 'Iref trip 0 2u', 'Ctrip trip 0 10p',
        'Btl tlk 0 ' + tl % 'trip',
        '* cut-off: a second TL431 on a divider from the jack side, on the same cathode node',
        'R9 vprot cut %g' % (CUT[0] * up), 'R10 cut 0 %g' % (CUT[1] * dn), 'Iref2 cut 0 2u', 'Ccut cut 0 10p',
        'Btl2 tlk 0 ' + tl % 'cut',
        'Q5 q5c q5b vprot QP', 'R4 vprot q5b 680', 'R5 q5b tlk 2.2k', 'R6 byp_g 0 %g' % r6, 'R8 chg_in 0 100k', 'C1 chg_in 0 1u',
        '* the charger chip: 0.54 A, backing off to hold its input near 4.4 V; nothing above 6.65 V',
        'Vm chg_in chg2 0',
        'Bchg chg2 0 I = 1m * 0.5 * (1 + tanh(10 * (V(chg2) - 3.3))) + 0.54 * 0.5 * (1 + tanh(40 * (V(chg2) - 4.4))) * 0.5 * (1 - tanh(40 * (V(chg2) - 6.65)))',
        '.model PM PMOS(LEVEL=1 VTO=%g KP=%g LAMBDA=0.01)' % (vth, 1 / (0.029 * (4.5 + vth))),
        '.model DB D(IS=1e-11 RS=0.02 N=1.1)', '.model DZ D(IS=1e-14 BV=12 IBV=5m)',
        '.model QP PNP(IS=1.41f BF=180 VAF=18.7 RB=10)',
        '.options reltol=2e-3 abstol=1e-9 gmin=1e-10 method=gear itl4=200', '.tran 50u 400m uic', '.end']


REG = (41.2e3, 30.1e3)        # charger side held at 2.495 * (1 + 41.2 / 30.1) = 5.91 V
CUT = (69.8e3, 30.1e3)        # pass FET off above 2.495 * (1 + 69.8 / 30.1) = 8.28 V at the jack
ICC = 1e-3                    # what the charger chip itself takes from its input (datasheet: 1 mA at most)


WANT = ('dcin', 'vprot', 'chg_in', 'guard_g', 'byp_g')
T_END = '399m'


def run(source, **kw):
    ng = _lib()
    net = netlist(source, **kw)
    arr = (ctypes.c_char_p * (len(net) + 1))(*[l.encode() for l in net], None)
    del _out[:]
    ng.ngSpice_Circ(arr)
    ng.ngSpice_Command(b'run')
    why = [l.split(None, 1)[-1] for l in _out if 'Timestep too small' in l or 'aborted' in l]
    r = {}
    meas = [(n, 'find v(%s) at=%s' % (n, T_END)) for n in WANT] + [('i_chg', 'find i(Vm) at=%s' % T_END), ('i_fet', 'find i(Vf) at=%s' % T_END),
                                                                    ('hi', 'max v(chg_in) from=300m to=%s' % T_END), ('lo', 'min v(chg_in) from=300m to=%s' % T_END),
                                                                    ('peak', 'max v(chg_in) from=0 to=%s' % T_END)]
    for name, what in meas:
        del _out[:]
        ng.ngSpice_Command(('meas tran m_%s %s' % (name, what)).encode())
        for l in _out:
            if 'm_%s' % name in l and '=' in l:
                try:
                    r[name] = float(l.split('=')[1].split()[0])
                except ValueError:
                    pass
    if len(r) < len(meas):
        return {'error': (why or ['no result'])[0][:90]}
    r['ripple'] = r['hi'] - r['lo']
    r['w_fets'] = abs(r['dcin'] - r['vprot']) * abs(r['i_fet']) + abs(r['vprot'] - r['chg_in']) * abs(r['i_fet'])
    v = max(r['vprot'], 0.0)
    r['w_resistors'] = v ** 2 / sum(CUT) + max(r['chg_in'], 0) ** 2 / sum(REG) + max(r['chg_in'], 0) ** 2 / 100e3 + r['byp_g'] ** 2 / 100e3 \
        + r['guard_g'] ** 2 / 100e3 + (max(v - 2.7, 0) ** 2 / 6.9e3 if r['byp_g'] > 1.0 else 0.0)
    r['heat'] = r['w_fets'] + r['w_resistors']
    r['vgs_guard'] = r['guard_g'] - r['vprot']
    return r


CORNERS = [dict(), dict(vth=-1.3, vref=2.483, tol=-0.01), dict(vth=-2.5, vref=2.507, tol=0.01)]
# (what is plugged in, source, what is required of the result)
CASES = [
    ('5 V charger, 5.00 V', ('adapter', 5.0), 'charge'), ('5 V charger, 4.75 V', ('adapter', 4.75), 'charge'),
    ('5 V charger, 5.25 V', ('adapter', 5.25), 'charge'),
    ('1 panel, full sun', ('panel', 1, 7.2, 1.0), 'solar'), ('2 panels, full sun', ('panel', 2, 7.2, 1.0), 'solar'),
    ('4 panels, full sun', ('panel', 4, 7.2, 1.0), 'solar'), ('6 panels, full sun', ('panel', 6, 7.2, 1.0), 'solar'),
    ('6 panels, full sun, cold (7.9 V open)', ('panel', 6, 7.9, 1.0), 'solar'),
    ('1 panel, cold, full sun', ('panel', 1, 7.9, 1.0), 'solar'),
    ('1 panel, weak light (10 %)', ('panel', 1, 6.6, 0.1), 'solar'),
    ('1 panel, dim light (1 %, 1.3 mA)', ('panel', 1, 5.8, 0.01), 'solar'),
    ('wrong charger, 6.5 V', ('adapter', 6.5), 'warm'), ('wrong charger, 7.5 V', ('adapter', 7.5), 'warm'), ('wrong charger, 8.0 V', ('adapter', 8.0), 'warm'),
    ('wrong charger, 9 V', ('adapter', 9.0), 'safe'), ('wrong charger, 12 V', ('adapter', 12.0), 'safe'),
    ('wrong charger, 24 V', ('adapter', 24.0), 'safe'),
    ('backwards plug, 5 V', ('adapter', -5.0), 'blocked'), ('backwards plug, 12 V', ('adapter', -12.0), 'blocked'),
    ('backwards plug, 24 V', ('adapter', -24.0), 'blocked'),
]


def judge(kind, source, r):
    bad = []
    if r['peak'] > 6.45 and kind in ('charge', 'solar', 'warm'):
        bad.append('charger input reached %.2f V, over its 6.45 V' % r['peak'])
    if r['ripple'] > 0.05:
        bad.append('not steady: the charger input swings %.2f V' % r['ripple'])
    if kind == 'charge':
        if r['i_chg'] < 0.50:
            bad.append('charges at %.2f A, want 0.5 or more' % r['i_chg'])
        if r['heat'] > 0.15:
            bad.append('%.2f W of heat' % r['heat'])
    elif kind == 'solar':
        avail = source[1] * 0.133 * source[3]
        if r['i_chg'] < min(0.9 * avail - 0.0012, 0.50):                    # less the 1 mA the chip and the dividers take
            bad.append('takes %.4f A of %.4f A' % (r['i_chg'], avail))
        if r['heat'] > 1.0:
            bad.append('%.2f W of heat' % r['heat'])
    elif kind == 'warm':                                                    # charges; the pass FET takes the difference
        if r['heat'] > 1.2:
            bad.append('%.2f W of heat in the pass FET' % r['heat'])
    elif kind == 'safe':
        if r['i_chg'] > 0.005:
            bad.append('charges at %.3f A from a wrong charger' % r['i_chg'])
        if r['heat'] > 0.3:
            bad.append('%.2f W of heat' % r['heat'])
        if r['peak'] > 28.0 or abs(r['vgs_guard']) > 20.0:
            bad.append('over a rating: charger input %.1f V, guard gate %.1f V' % (r['peak'], r['vgs_guard']))
    else:
        if r['chg_in'] < -0.3 or abs(r['i_fet']) > 1e-3:
            bad.append('backwards plug reaches the charger: %.2f V, %.4f A' % (r['chg_in'], r['i_fet']))
    return bad


def weak_light():
    """How little panel current still charges: one panel's worth of current at falling light. A 12-cell panel's open
    voltage falls about 0.7 V for each tenfold drop in light."""
    import math
    rows = []
    for ma in (100, 30, 13, 6, 3, 2, 1.5, 1.2, 1.0):
        sun = ma / 133.0
        voc = 7.2 + 0.72 * math.log10(sun)
        r = run(('panel', 1, voc, sun))
        if 'error' in r:
            rows.append((ma, voc, None, None))
        else:
            rows.append((ma, voc, r['chg_in'], (r['i_chg'] - ICC) * 1000 if r['chg_in'] > 4.2 else 0.0))
    return rows


def main():
    if not os.path.exists(LIB):
        print('KiCad\'s ngspice is not at', LIB)
        return 2
    fails = 0
    print('%-38s %-7s %6s %6s %6s %7s %6s  %s' % ('plugged in', 'corner', 'jack V', 'chg V', 'chg A', 'drop V', 'heat W', 'result'))
    for name, source, kind in CASES:
        for k, corner in enumerate(CORNERS):
            r = run(source, **corner)
            if 'error' in r:
                fails += 1
                print('%-38s %-7s the simulation did not finish: %s' % (name, ('typical', 'low', 'high')[k], r['error']))
                continue
            bad = judge(kind, source, r)
            fails += bool(bad)
            print('%-38s %-7s %6.2f %6.2f %6.4f %7.2f %6.3f  %s' % (
                name, ('typical', 'low', 'high')[k], r['dcin'], r['chg_in'], r['i_chg'],
                r['vprot'] - r['chg_in'], r['heat'], '; '.join(bad) or 'ok'))
    print('%d of %d runs miss their requirement' % (fails, len(CASES) * len(CORNERS)))
    print()
    print('weak light: panel current mA, open V, charger input V, mA into the cell')
    for ma, voc, v, net in weak_light():
        print('%6.1f %5.2f %s' % (ma, voc, 'did not finish' if v is None else '%5.2f %6.2f' % (v, net)))
    return 1 if fails and '--check' in sys.argv else 0


if __name__ == '__main__':
    sys.exit(main())
