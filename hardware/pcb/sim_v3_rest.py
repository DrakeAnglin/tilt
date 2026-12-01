"""Simulate the rest of the v3 board (everything but the one-jack input, which is sim_v3_input.py) with the ngspice
that ships inside KiCad: the sensor's power switch, the reset button, the two sense dividers and a cell put in
backwards. Each check names its requirement; --check exits 1 if one is missed.

  python3 hardware/pcb/sim_v3_rest.py [--check]

Modeled from datasheet numbers, not makers' SPICE models: AO3401A as a level-1 P-FET (85 mohm at 2.5 V of drive,
threshold -0.5 / -0.9 / -1.3 V), the tilter's sensor as 6.5 mA and 1 uF behind 0.64 ohm of cord per wire, the
2N3904 from its usual model, a protected cell as its voltage behind 60 mohm, the fuse as 40 mohm.
"""
import ctypes
import math
import sys

import sim_v3_input as S


def spice(lines, meas):
    """Run a deck; meas: {name: 'find v(x) at=..' or 'max i(v) from=.. to=..'} -> {name: value}."""
    ng = S._lib()
    arr = (ctypes.c_char_p * (len(lines) + 1))(*[l.encode() for l in lines], None)
    del S._out[:]
    ng.ngSpice_Circ(arr)
    ng.ngSpice_Command(b'run')
    out = {}
    for name, what in meas.items():
        del S._out[:]
        ng.ngSpice_Command(('meas tran m_%s %s' % (name, what)).encode())
        for l in S._out:
            if 'm_%s' % name in l and '=' in l:
                try:
                    out[name] = float(l.split('=')[1].split()[0])
                except ValueError:
                    pass
    return out


def sensor_switch(vth=-0.9, v33=3.3, short=False):
    """ESP pin goes low at 5 ms: the AO3401A feeds the port's EN line through 6.8 ohm and 3 m of cord."""
    load = ['Rsh en 0 0.05'] if short else ['Rcord en far 0.64', 'Cfar far 0 1u', 'Ifar far 0 PWL(0 0 5m 0 5.1m 6.5m)', 'Rret far 0 1Meg']
    deck = ['sensor switch', 'V33 rail 0 %g' % v33, 'Rreg rail v33 0.3', 'C22 v33 0 22u',
            'Vpin pin 0 PWL(0 %g 5m %g 5.001m 0)' % (v33, v33),
            'Rgate pin gate 10k', 'Rpull v33 gate 100k', 'Cgate v33 gate 100n',
            'M1 sw gate v33 v33 PM', 'Rs sw en 6.8', 'Cen en 0 100n'] + load + [
            '.model PM PMOS(LEVEL=1 VTO=%g KP=%g LAMBDA=0.01)' % (vth, 1 / (0.085 * (2.5 + vth))),
            '.options reltol=2e-3 method=gear', '.tran 5u 60m uic', '.ic v(v33)=%g v(gate)=%g' % (v33, v33), '.end']
    return spice(deck, {'en': 'find v(en) at=59m', 'far': 'find v(%s) at=59m' % ('en' if short else 'far'),
                        'dip': 'min v(v33) from=5m to=59m', 'gate': 'find v(gate) at=59m', 'i': 'find i(V33) at=59m',
                        'off_en': 'find v(en) at=4.9m'})


def reset_button(vbat=3.7):
    """Button held until 10 ms, then let go: how long until the regulator's enable pin is high (1.2 V at most)."""
    deck = ['reset', 'Vb vbat 0 %g' % vbat, 'Rpu vbat en 100k', 'Cen en 0 1u', 'Sbtn en 0 ctl 0 SW', 'Vctl ctl 0 PWL(0 1 10m 1 10.01m 0)',
            '.model SW SW(RON=0.1 ROFF=1e9 VT=0.5)', '.tran 100u 400m uic', '.end']
    return spice(deck, {'held': 'find v(en) at=9m', 't_on': 'when v(en)=1.2 rise=1', 'end': 'find v(en) at=399m'})


R_WAKE, D6_IS, D6_RS = 47e3, 2e-7, 3.0          # R53 and a BAT43, as in netlist_v3.py
N_GUARD = 3            # AO3401A side by side in the cell's + line


def cell_guard(case, vcell=3.7, amps=3.0, vth=-0.9, charger=False, rwake=R_WAKE, d_is=D6_IS, d_rs=D6_RS):
    """The cell's + line as drawn: fuse, then three AO3401A side by side (drains to the cell, sources to the board).
    Their gates are pulled up to the board's side through 1 M (off) and pulled down by a 2N3904 that is on only while
    the cell's terminal is positive (1 M from the terminal to its base, 1 M base to ground). So a charger on the
    board's side cannot turn them on against a backwards cell. A 4.7 k resistor past the FETs lets a charger wake a
    cell whose own protection has opened; a 1N5819 across the board's side catches what that resistor passes from a
    backwards cell.
      case: 'right' (the board draws `amps` from 6 ms), 'backwards', 'late' (charger in, no cell, then a backwards
      cell at 10 ms), 'asleep' (a cell at 2.4 V whose protection has opened: it can take charge, not give it)."""
    if case == 'right':
        cell = ['Vcell cp 0 %g' % vcell, 'Rcell cp cplus 0.06']
    elif case == 'backwards':
        cell = ['Vcell 0 cp %g' % vcell, 'Rcell cp cplus 0.06']
    elif case == 'late':
        cell = ['Vcell 0 cp %g' % vcell, 'Rcell cp cx 0.06', 'Sin cx cplus ctl 0 SW', 'Vctl ctl 0 PWL(0 0 10m 0 10.01m 1)', 'Rfloat cplus 0 100Meg']
    else:
        cell = ['Vcell cp 0 2.4', 'Rcell cp cx 0.06', 'Dprot cplus cx DP', 'Rfloat cplus 0 100Meg']
    deck = ['cell guard'] + cell + ['Rfuse cplus cf 0.04']
    deck += ['M%d cf g vbat vbat PM' % k for k in range(N_GUARD)]
    deck += ['Db cf vbat DB', 'Cg g vbat 3n', 'Rpu vbat g 1Meg', 'Q9 g b 0 QN', 'Rb cf b 1Meg', 'Rbe b 0 1Meg', 'Rwake vbat cf %g' % rwake,
             'D6 0 vbat DS', 'C470 vbat 0 470u', 'Rload vbat 0 100k',
             'Iload vbat 0 PWL(0 0 5m 0 6m %g)' % (amps if case == 'right' else 0)]
    if charger or case in ('late', 'asleep'):
        deck += ['Bchg 0 vbat I = 0.54 * 0.5 * (1 + tanh(20 * (4.2 - V(vbat)))) * (0.03 + 0.97 * 0.5 * (1 + tanh(20 * (V(vbat) - 0.8))))']
    deck += ['.model PM PMOS(LEVEL=1 VTO=%g KP=%g LAMBDA=0.01)' % (vth, 1 / (0.085 * (2.5 + vth))),
             '.model DB D(IS=1e-11 RS=0.02 N=1.1)', '.model DP D(IS=1e-9 RS=0.05 N=1.2)', '.model DS D(IS=%g RS=%g N=1.05)' % (d_is, d_rs),
             '.model QN NPN(IS=6.7f BF=200 VAF=74 RB=10)', '.model SW SW(RON=0.01 ROFF=1e9 VT=0.5)',
             '.options reltol=2e-3 method=gear', '.tran 20u 200m uic', '.end']
    return spice(deck, {'vbat': 'find v(vbat) at=199m', 'low': 'min v(vbat) from=0 to=199m', 'i': 'find i(Vcell) at=199m',
                        'ipk': 'min i(Vcell) from=0 to=199m', 'ipk2': 'max i(Vcell) from=0 to=199m', 'g': 'find v(g) at=199m', 'cf': 'find v(cf) at=199m'})


def dividers():
    """Plain arithmetic: what the ESP's two analog pins see."""
    out = {}
    for vb in (3.0, 3.35, 4.2):
        out['cell %.2f V' % vb] = vb / 2
    for vj in (5.0, 7.2, 7.9):
        out['jack %.1f V' % vj] = vj * 470.0 / 1470.0
    out['jack 24 V: uA into the pin'] = (24.0 * 470 / 1470 - 3.6) / (1e6 * 470e3 / 1.47e6) * 1e6
    return out


def main():
    bad = []

    def want(ok, text):
        print(('ok    ' if ok else 'FAIL  ') + text)
        if not ok:
            bad.append(text)

    print('Sensor power switch (AO3401A, 6.8 ohm, 3 m of cord, sensor 6.5 mA)')
    for v33 in (3.3, 3.2):
        for vth in (-0.5, -0.9, -1.3):
            r = sensor_switch(vth, v33)
            want(r.get('far', 0) >= v33 - 0.07, '3.3 V line %.2f V, threshold %.1f V: sensor gets %.3f V (line less %.0f mV), gate at %.2f V'
                 % (v33, vth, r.get('far', 0), (v33 - r.get('far', 0)) * 1000, r.get('gate', 9)))
            want(r.get('dip', 0) >= v33 - 0.05 and abs(r.get('off_en', 9)) < 0.05, '   switching on dips the 3.3 V line to %.3f V; off before that: EN at %.3f V'
                 % (r.get('dip', 0), r.get('off_en', 9)))
    r = sensor_switch(short=True)
    amps = -r.get('i', 0)
    want(amps < 0.55 and r.get('dip', 0) > 3.0, 'EN shorted to ground: %.2f A, %.1f W in the 6.8 ohm (rated 2 W), 3.3 V line at %.2f V'
         % (amps, amps * amps * 6.8, r.get('dip', 0)))
    print('Reset button (100 k to the cell, 1 uF, button to ground)')
    for vb in (3.35, 3.7, 4.2):
        r = reset_button(vb)
        want(r.get('held', 9) < 0.05 and 0 < r.get('t_on', 0) - 0.010 < 0.2, 'cell %.2f V: held, enable at %.3f V (off); on again %.0f ms after letting go'
             % (vb, r.get('held', 9), (r.get('t_on', 0) - 0.010) * 1000))
    print('Sense dividers')
    d = dividers()
    for k, v in d.items():
        if k.startswith('jack 24'):
            want(v < 50, '%s: %.0f (through 1 M: harmless)' % (k, v))
        else:
            want(v <= 3.3, '%s: pin at %.2f V' % (k, v))
    print('Cell guard (%d x AO3401A in the cell\'s + line, on only while the cell\'s terminal is positive)' % N_GUARD)
    for vc, vth in ((3.0, -1.3), (3.35, -1.3), (3.7, -0.9), (4.2, -0.5)):
        for amps in (2.0, 3.0):
            r = cell_guard('right', vc, amps, vth)
            drop = vc - amps * 0.10 - r.get('vbat', 0)
            want(0 <= drop < 0.10, 'cell %.2f V, %.0f A drawn, threshold %.1f V: the guard costs %.0f mV' % (vc, amps, vth, drop * 1000))
    for chg in (False, True):
        for vth in (-0.5, -1.3):
            r = cell_guard('backwards', 4.2, vth=vth, charger=chg)
            want(r.get('low', -9) > -0.3 and abs(r.get('i', 9)) < 0.003,
                 'cell in backwards%s, threshold %.1f V: battery line no lower than %.2f V, %.1f mA through the cell'
                 % (', charger plugged in' if chg else '', vth, r.get('low', -9), abs(r.get('i', 9)) * 1000))
    for vth in (-0.5, -1.3):
        r = cell_guard('late', 4.2, vth=vth)
        want(r.get('low', -9) > -0.3 and abs(r.get('i', 9)) < 0.003,
             'charger in, then a cell pushed in backwards, threshold %.1f V: battery line no lower than %.2f V, %.1f mA after it settles'
             % (vth, r.get('low', -9), abs(r.get('i', 9)) * 1000))
        r = cell_guard('asleep', vth=vth)
        want(r.get('g', 9) < 0.5 and r.get('i', 0) > 0.3, 'a cell whose protection has opened, charger in, threshold %.1f V: the guard comes on (gate %.2f V) and it charges at %.2f A'
             % (vth, r.get('g', 9), r.get('i', 0)))
    print('   the guard adds %.0f uA to the board\'s idle drain at 3.7 V' % ((3.7 / 1e6 + (3.7 - 0.6) / 1e6) * 1e6))
    print('%d checks missed' % len(bad))
    return 1 if bad and '--check' in sys.argv else 0


if __name__ == '__main__':
    sys.exit(main())
