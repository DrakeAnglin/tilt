"""Simulate the rest of the v3 board (everything but the one-jack input, which is sim_v3_input.py) with the ngspice
that ships inside KiCad: the sensor's power switch, the reset button, the two sense dividers and a cell put in
backwards. Each check names its requirement; --check exits 1 if one is missed.

  python3 hardware/pcb/sim_v3_rest.py [--check]

Modeled from datasheet numbers, not makers' SPICE models: AO3401A as a level-1 P-FET (85 mohm at 2.5 V of drive,
threshold -0.5 / -0.9 / -1.3 V), the tilter's sensor as 6.5 mA and 1 uF behind 0.64 ohm of cord per wire, the 1N5822
as a Schottky with 30 mohm, a protected cell as 4.2 V behind 60 mohm, the fuse as 40 mohm.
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


def backwards_cell():
    """A cell put in the wrong way round, as the board is drawn: a 4 A fuse and a 1N5822 across the board's side of
    it. What the board's battery line sees, and the current, before the fuse or the cell's own protection opens
    (the first 20 ms)."""
    deck = ['backwards cell', 'Vcell 0 cp 4.2', 'Rcell cp cplus 0.06', 'Rfuse cplus vbat 0.04', 'D6 0 vbat DSCH', 'Rload vbat 0 10k', 'C470 vbat 0 470u',
            '.model DSCH D(IS=2e-6 RS=0.03 N=1.05)', '.tran 100u 20m uic', '.end']
    return spice(deck, {'vbat': 'min v(vbat) from=1m to=20m', 'i': 'max i(Vcell) from=1m to=20m'})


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
    print('Cell put in backwards (fuse and 1N5822, as drawn)')
    r = backwards_cell()
    want(r.get('vbat', -9) > -0.3, 'battery line pulled to %.2f V (the chips are rated -0.3 V), %.0f A until the fuse or the cell\'s own protection opens'
         % (r.get('vbat', -9), abs(r.get('i', 0))))
    print('%d checks missed' % len(bad))
    return 1 if bad and '--check' in sys.argv else 0


if __name__ == '__main__':
    sys.exit(main())
