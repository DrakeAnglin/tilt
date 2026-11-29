"""Simulate the v3 board's one-jack input (docs/pcb-v3-concept.md, decision 2) with the ngspice that ships inside
KiCad: what the charger chip sees, and what gets warm, for a 5 V charger, one to six solar panels, a wrong charger
and a backwards plug, at the parts' tolerance corners.

  python3 hardware/pcb/sim_v3_input.py            # the table
  python3 hardware/pcb/sim_v3_input.py --check    # exit 1 if any case misses its requirement

The circuit is the netlist's (netlist_v3.py): AO4805 guard and bypass FETs, three 1N4001, TL431 + 2N3906 comparator.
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


def netlist(source, vth=-1.9, vref=2.495, r_top=14.3e3, r_bot=10.0e3):
    """source: ('adapter', volts) | ('panel', count, open-circuit volts, sun 0..1)."""
    if source[0] == 'adapter':
        src = ['Vs js 0 PWL(0 0 5m %g)' % source[1], 'Rc js dcin 0.2']
    else:
        _, n, voc, sun = source
        src = ['Bp 0 dcin I = %g * max(1 - exp((V(dcin) - %g) / 0.35), 0) * min(time / 5m, 1)' % (n * 0.133 * sun, voc),
               'Rleak dcin 0 1Meg']
    return ['one-jack input'] + src + [
        '* guard FET: drain to the jack, source to VPROT; its gate to ground through 100k, clamped by a 12 V zener',
        'M1 dcin guard_g vprot vprot PM', 'Db1 dcin vprot DB', 'R1 guard_g 0 100k', 'Dz guard_g vprot DZ',
        '* bypass FET across three 1N4001 in series',
        'M2 chg_a byp_g vprot vprot PM', 'Db2 chg_a vprot DB', 'Vf chg_a chg_in 0',
        '* gate capacitance of each FET (1.3 nF, datasheet Ciss) and small capacitances at the comparator',
        'Cg1 guard_g vprot 1.3n', 'Cg2 byp_g vprot 1.3n', 'Ctl tlk 0 100p', 'Cq q5b vprot 20p', 'Ctrip trip 0 10p',
        'D2 vprot da D4001', 'D3 da db D4001', 'D4 db dc D4001', 'Vd dc chg_in 0',
        '* comparator: TL431 (reference on the divider) pulls the 2N3906 on above the trip point; that lifts the bypass gate',
        'R2 vprot trip %g' % r_top, 'R3 trip 0 %g' % r_bot, 'R7 byp_g trip 1Meg', 'Iref trip 0 2u',
        'Btl tlk 0 I = 0.05 * (1 + tanh(60 * (V(trip) - %g))) * 0.5 * (1 + tanh(20 * (V(tlk) - 1.9)))' % vref,
        'Q5 byp_g q5b vprot QP', 'R4 vprot q5b 2.2k', 'R5 q5b tlk 4.7k', 'R6 byp_g 0 100k', 'R8 chg_in 0 10k', 'C1 chg_in 0 1u',
        '* the charger chip: 0.54 A, backing off to hold its input near 4.4 V; nothing above 6.65 V',
        'Vm chg_in chg2 0',
        'Bchg chg2 0 I = 1m * 0.5 * (1 + tanh(10 * (V(chg2) - 3.3))) + 0.54 * 0.5 * (1 + tanh(40 * (V(chg2) - 4.4))) * 0.5 * (1 - tanh(40 * (V(chg2) - 6.65)))',
        '.model PM PMOS(LEVEL=1 VTO=%g KP=%g LAMBDA=0.01)' % (vth, 1 / (0.029 * (4.5 + vth))),
        '.model DB D(IS=1e-11 RS=0.02 N=1.1)', '.model DZ D(IS=1e-14 BV=12 IBV=5m)',
        '.model D4001 D(IS=29.5n RS=73.5m N=1.96 BV=50)',
        '.model QP PNP(IS=1.41f BF=180 VAF=18.7 RB=10)',
        '.options reltol=2e-3 abstol=1e-9 gmin=1e-10 method=gear itl4=200', '.tran 20u 40m uic', '.end']


WANT = ('dcin', 'vprot', 'chg_in', 'guard_g', 'byp_g')


def run(source, **kw):
    ng = _lib()
    net = netlist(source, **kw)
    arr = (ctypes.c_char_p * (len(net) + 1))(*[l.encode() for l in net], None)
    del _out[:]
    ng.ngSpice_Circ(arr)
    ng.ngSpice_Command(b'run')
    why = [l.split(None, 1)[-1] for l in _out if 'Timestep too small' in l or 'aborted' in l]
    r = {}
    for name, expr in [(n, 'v(%s)' % n) for n in WANT] + [('i_chg', 'i(Vm)'), ('i_fet', 'i(Vf)'), ('i_dio', 'i(Vd)')]:
        del _out[:]
        ng.ngSpice_Command(('meas tran m_%s find %s at=39.9m' % (name, expr)).encode())
        for l in _out:
            if 'm_%s' % name in l and '=' in l:
                try:
                    r[name] = float(l.split('=')[1].split()[0])
                except ValueError:
                    pass
    if len(r) < len(WANT) + 3:
        return {'error': (why or ['no result'])[0][:90]}
    r['w_diodes'] = max(r['vprot'] - r['chg_in'], 0) * max(r['i_dio'], 0)
    r['w_fets'] = abs(r['dcin'] - r['vprot']) * abs(r['i_fet'] + r['i_dio']) + abs(r['vprot'] - r['chg_in']) * abs(r['i_fet'])
    r['w_resistors'] = (r['vprot'] ** 2 / 24.3e3 + abs(r['vprot'] - 2.0) ** 2 / 6.9e3 * (r['byp_g'] > r['vprot'] - 1 and r['vprot'] > 5.5)
                        + r['guard_g'] ** 2 / 100e3 + r['byp_g'] ** 2 / 100e3 + r['chg_in'] ** 2 / 10e3)
    r['vgs_guard'] = r['guard_g'] - r['vprot']
    return r


CORNERS = [dict(), dict(vth=-1.3, vref=2.483, r_top=14.3e3 * 0.99, r_bot=10e3 * 1.01), dict(vth=-2.5, vref=2.507, r_top=14.3e3 * 1.01, r_bot=10e3 * 0.99)]
# (what is plugged in, source, requirement on the result: a function returning the complaints)
CASES = [
    ('5 V charger, 5.00 V', ('adapter', 5.0), 'charge'), ('5 V charger, 4.75 V', ('adapter', 4.75), 'charge'),
    ('5 V charger, 5.25 V', ('adapter', 5.25), 'charge'),
    ('1 panel, full sun', ('panel', 1, 7.2, 1.0), 'solar'), ('2 panels, full sun', ('panel', 2, 7.2, 1.0), 'solar'),
    ('4 panels, full sun', ('panel', 4, 7.2, 1.0), 'solar'), ('6 panels, full sun', ('panel', 6, 7.2, 1.0), 'solar'),
    ('6 panels, full sun, cold (7.9 V open)', ('panel', 6, 7.9, 1.0), 'solar'),
    ('1 panel, weak light (10 %)', ('panel', 1, 6.6, 0.1), 'solar'),
    ('wrong charger, 9 V', ('adapter', 9.0), 'safe'), ('wrong charger, 12 V', ('adapter', 12.0), 'safe'),
    ('wrong charger, 24 V', ('adapter', 24.0), 'safe'),
    ('backwards plug, 5 V', ('adapter', -5.0), 'blocked'), ('backwards plug, 12 V', ('adapter', -12.0), 'blocked'),
    ('backwards plug, 24 V', ('adapter', -24.0), 'blocked'),
]


def judge(kind, source, r):
    bad = []
    heat = r['w_diodes'] + r['w_fets'] + r['w_resistors']
    if kind == 'charge':
        if r['i_chg'] < 0.50:
            bad.append('charges at %.2f A, want 0.5 or more' % r['i_chg'])
        if heat > 0.15:
            bad.append('%.2f W of heat' % heat)
    elif kind == 'solar':
        avail = source[1] * 0.133 * source[3]
        if r['i_chg'] < min(0.9 * avail, 0.30):
            bad.append('takes %.3f A of %.3f A' % (r['i_chg'], avail))
        if r['chg_in'] > 6.45:
            bad.append('charger input at %.2f V, over its 6.45 V' % r['chg_in'])
        if heat > 1.2:
            bad.append('%.2f W of heat' % heat)
    elif kind == 'safe':
        if r['i_chg'] > 0.005:
            bad.append('charges at %.3f A from a wrong charger' % r['i_chg'])
        if heat > 0.3:
            bad.append('%.2f W of heat' % heat)
        if r['chg_in'] > 28.0 or abs(r['vgs_guard']) > 20.0:
            bad.append('over a rating: charger input %.1f V, guard gate %.1f V' % (r['chg_in'], r['vgs_guard']))
    else:
        if r['chg_in'] < -0.3 or abs(r['i_fet'] + r['i_dio']) > 1e-3:
            bad.append('backwards plug reaches the charger: %.2f V, %.4f A' % (r['chg_in'], r['i_fet'] + r['i_dio']))
    return bad


def main():
    if not os.path.exists(LIB):
        print('KiCad\'s ngspice is not at', LIB)
        return 2
    fails = 0
    print('%-38s %-7s %6s %6s %6s %7s %6s  %s' % ('plugged in', 'corner', 'jack V', 'chg V', 'chg A', 'bypass', 'heat W', 'result'))
    for name, source, kind in CASES:
        for k, corner in enumerate(CORNERS):
            r = run(source, **corner)
            if 'error' in r:
                fails += 1
                print('%-38s %-7s the simulation did not finish: %s' % (name, ('typical', 'low', 'high')[k], r['error']))
                continue
            bad = judge(kind, source, r)
            fails += bool(bad)
            heat = r['w_diodes'] + r['w_fets'] + r['w_resistors']
            print('%-38s %-7s %6.2f %6.2f %6.3f %7s %6.3f  %s' % (
                name, ('typical', 'low', 'high')[k], r['dcin'], r['chg_in'], r['i_chg'],
                'on' if r['vprot'] - r['byp_g'] > 2.5 else 'off', heat, '; '.join(bad) or 'ok'))
    print('%d of %d runs miss their requirement' % (fails, len(CASES) * len(CORNERS)))
    return 1 if fails and '--check' in sys.argv else 0


if __name__ == '__main__':
    sys.exit(main())
