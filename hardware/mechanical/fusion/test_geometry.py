"""Checks on the pure geometry (no Fusion needed):  python3 -m unittest hardware/mechanical/fusion/test_geometry.py"""

import importlib.util
import math
import os
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))


def _load(path):
    spec = importlib.util.spec_from_file_location(os.path.splitext(os.path.basename(path))[0], path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


GG = _load(os.path.join(_HERE, 'Tilter', 'gear_geom.py'))
FIT = GG.FIT
g = GG.G


class GearTrain(unittest.TestCase):
    def test_ratio_is_20(self):
        ratio = (g['z20'] / g['z9']) * (g['z27'] / g['z9b']) * (1 + g['zr'] / g['zs'])
        self.assertAlmostEqual(ratio, 20.0, places=9)

    def test_planets_fit(self):
        self.assertEqual(g['zr'], g['zs'] + 2 * g['zp'])                       # sun, planets and ring share one center
        self.assertEqual((g['zr'] + g['zs']) % g['n_planets'], 0)             # equal spacing: (ring + sun) / planets whole
        self.assertAlmostEqual(GG.R_ORBIT, GG.GR['rp'] - GG.GP['rp'], places=9)
        # profile shifts cancel, so the plain pitch-circle center distances hold
        self.assertAlmostEqual(GG.GS['x'] + GG.GP['x'], 0.0)
        self.assertAlmostEqual(GG.GR['x'] - GG.GP['x'], 0.0)

    def test_planets_clear_each_other(self):
        pcs = GG.planet_centers()
        for i in range(len(pcs)):
            for j in range(i + 1, len(pcs)):
                self.assertGreater(math.dist(pcs[i], pcs[j]), 2 * GG.GP['ra'] + 0.5)

    def test_cluster_and_motor_on_their_centers(self):
        self.assertAlmostEqual(math.dist(GG.ROD, GG.CL), GG.G27['rp'] + GG.G9B['rp'], places=9)
        self.assertAlmostEqual(math.dist(GG.CL, GG.MO), GG.G20['rp'] + GG.G9['rp'], places=9)

    def test_stations_run_toward_minus_x(self):
        order = ['floor0', 'floor1', 'disc0', 'disc1', 'pl0', 'pl1', 'wall0', 'wall1', 'd0', 'd1', 'a0', 'a1',
                 'plate0', 'plate1']
        xs = [GG.X[k] for k in order]
        self.assertEqual(xs, sorted(xs, reverse=True))


class RodBores(unittest.TestCase):
    def test_square_bores_fit_the_rod(self):
        self.assertGreater(FIT.ROD_BORE, FIT.ROD)                                 # every square bore

    def test_round_bores_clear_a_turning_rod(self):
        for r in (FIT.ROD_HOLE_R, g['sun_bore'], g['nose_r'], g['wheel_bore_hub'], GG.P['barrel_r']):
            self.assertGreater(r, FIT.ROD_CORNER_R)

    def test_sleeve_runs_inside_the_sun(self):
        self.assertGreater(g['sun_bore'], g['nose_r'])
        self.assertGreater(g['nose_r'], FIT.ROD_BORE * math.sqrt(2) / 2)   # wall round the square bore

    def test_carrier_hub_inside_the_wheel(self):
        self.assertGreater(g['wheel_bore_hub'], g['hub_r'])
        self.assertGreater(g['hub_r'], FIT.ROD_BORE * math.sqrt(2) / 2)


class Worm(unittest.TestCase):
    def test_self_locking(self):
        self.assertLess(GG.worm_dims()['lead_deg'], 6.0)

    def test_layout(self):
        L = GG.layout()
        self.assertAlmostEqual(GG.norm(L['d']), 1.0)
        self.assertAlmostEqual(GG.dot(L['d'], L['n']), 0.0)
        self.assertAlmostEqual(math.dist(L['p0'], L['rod_c']), L['wheel']['cd'])
        self.assertLess(L['wheel']['rf'], L['wheel']['R'])
        self.assertLess(L['wheel']['R'], L['wheel']['ra'])

    def test_wheel_section(self):
        wh = GG.wheel_dims()
        pts = GG.wheel_section(0.0)
        self.assertEqual(len(pts), wh['z'] * GG.P['wheel_pts'])
        rs = [math.hypot(*q) for q in pts]
        self.assertGreater(min(rs), wh['rf'] - 0.31)
        self.assertLessEqual(max(rs), wh['ra'] + 1e-9)
        self.assertGreater(max(rs) - min(rs), 1.0)                            # it has teeth

    def test_case_pockets(self):
        cav = GG.worm_case_cavities(GG.layout())
        self.assertEqual(len({c.label for c in cav}), len(cav))
        wheel = cav[0]
        self.assertTrue(wheel.contains((0.0, 0.0, GG.P['rod_z'])))
        self.assertFalse(wheel.contains((0.0, 30.0, GG.P['rod_z'])))


class Fits(unittest.TestCase):
    def test_holes_bigger_than_what_goes_in(self):
        self.assertGreater(2 * FIT.M3_R, 3.0)
        self.assertGreater(FIT.CSINK_R, FIT.M3_R)
        self.assertGreater(FIT.CSINK_CTRL_R, FIT.M3_R)
        self.assertGreater(2 * FIT.M1_6_R, 1.6)
        self.assertGreater(FIT.M1_6_HEAD_R, FIT.M1_6_R)
        self.assertGreater(FIT.PEG_CLEAR, 0)
        self.assertGreater(FIT.PEG_DEPTH_EXTRA, 0)

    def test_inserts(self):
        self.assertGreater(FIT.INSERT_R, FIT.M3_R)
        for n in (FIT.INSERT_LEN, FIT.INSERT_LEN_TILTER):
            self.assertGreaterEqual(n, FIT.INSERT_LEN_MIN)                     # the inserts need 6.7 at least
            self.assertLess(n, 8.0)

    def test_rod_inside_the_rail(self):
        self.assertLess(FIT.ROD_Z + FIT.ROD_CORNER_R, FIT.RAIL_H - FIT.LIP_H)



class ControllerBox(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.T = _load(os.path.join(_HERE, 'Controller', 'tilt_in.py'))
        cls.C = cls.T.C

    def test_tilts_into_the_rail_without_prying(self):
        self.assertLessEqual(self.T.min_spread(self.T.section()), 0.5)                         # on its pads
        self.assertLessEqual(self.T.min_spread(self.T.section(pads=False), STEP=0.5, ASTEP=2.0), 0.5)

    def test_pads(self):
        c, M = self.C, self.T.M
        pads = M.pads()
        self.assertEqual(len(pads), 4)
        r = c['pad_d'] / 2
        for x, y in pads:
            # inside the floor's flat part: clear of the bottom bevels and the rounded ends
            self.assertGreater(y - r, c['room_out'] + c['bevel_bot'])
            self.assertLess(y + r, c['out_hi'] - c['bevel_bot'])
            self.assertGreater(x - r, c['a0'] + c['bevel_bot'])
            self.assertLess(x + r, c['L'] - c['bevel_bot'])
            for sx, sy, _ in M.SCREWS:                                    # off the screw heads
                self.assertGreater(math.dist((x, y), (sx, sy)), r + 3.1)
            self.assertGreater(abs(y - c['groove_y']), 5.0)              # the lift cord's way down the middle

    def test_box_on_pads_stays_under_the_lips(self):
        c = self.C
        self.assertLess(c['pad_t'] + c['top'], FIT.RAIL_H - FIT.LIP_H)

    def test_wall_behind_the_bottom_bevel(self):
        c = self.C
        self.assertGreaterEqual((c['wall'] + c['floor'] + c['bevel_fill'] - c['bevel_bot']) / math.sqrt(2), 1.5)

    def test_rod_clears_the_groove(self):
        c = self.C
        f = self.T.M.facts()
        self.assertAlmostEqual(f['rod_corners_to_groove_no_pads'], 1.8)                  # flat on the rail's floor
        self.assertAlmostEqual(f['rod_corners_to_groove'], 1.8 - c['pad_t'])              # on its pads, taken as hard
        # no worse than the box that turned freely on its pads in a rail (#36): a thicker pad or a shallower groove fails
        self.assertGreaterEqual(f['rod_corners_to_groove'], -0.2 - 1e-9)
        # no bumpers: wherever the box sits across the rail, the rod must stay off the groove's sides
        play = (FIT.RAIL_W - (c['out_hi'] - c['room_out'])) / 2
        self.assertLess(play, c['groove_r'] - FIT.ROD_CORNER_R)
        self.assertAlmostEqual(c['groove_y'], (c['room_out'] + c['out_hi']) / 2)

    def test_groove_channel_clears_the_esp_pin_tips(self):
        c, M = self.C, self.T.M
        tips = c['esp_z0'] + c['esp_t'] + c['esp_tip']
        y_in = M.K(19.74 + 0.32, 0)[1]                       # groove-side edge of the pin row nearest the groove
        self.assertGreaterEqual(M.z_under(y_in, c['groove_t']) - tips, 0.2)

    def test_solar_plug_fits_its_opening(self):
        _, w, h = self.C['solar']
        self.assertGreaterEqual(w, 4.5 + 1.0)       # JST-ZH 2-pin housing: 4.5 x 3.5
        self.assertGreaterEqual(h, 3.5 + 1.0)


V3 = _load(os.path.join(_HERE, 'ControllerV3', 'ControllerV3.py'))
V2 = _load(os.path.join(_HERE, 'Controller', 'Controller.py'))


class ControllerV3Fit(unittest.TestCase):
    """The v3 fit study's numbers (no Fusion): the v2.2 box's width, height and groove, on foam pads; the cell's fit;
    every part of the mock-up board in a place it fits."""

    def test_section_is_the_v22_box_on_pads(self):
        c, o = V3.params(3), V2.C
        for k in ('room_out', 'back_in', 'wall', 'floor', 'lid', 'bevel_bot', 'groove_r', 'groove_t'):
            self.assertEqual(c[k], o[k], k)
        self.assertEqual(c['height'], o['top'])                       # as tall as the v2.2 box
        self.assertEqual(c['floor_z'], 2.0)                           # standing on its 2 mm pads
        self.assertAlmostEqual(c['groove_floor'], o['groove_floor'])  # where the v2.2 box has it flat on the rail's floor
        self.assertAlmostEqual(c['groove_y'], o['groove_y'])
        self.assertAlmostEqual(c['bat_zc'] - c['floor_z'], o['bat_zc'])   # the cell lies where it lies in the v2.2 box
        self.assertAlmostEqual(c['bat_y'], o['bat_y'])
        self.assertAlmostEqual(V3.facts(c)['rod_corners_to_groove'], 1.8)
        self.assertEqual(len(V3.pads(c)), 4)
        for k in ('pad_d', 'pad_t', 'pad_in'):                        # the same pads under both boxes
            self.assertEqual(c[k], o[k], k)

    def test_lengths(self):
        self.assertAlmostEqual(V3.params(3)['L'], 125.6, places=1)
        self.assertAlmostEqual(V3.params(1)['L'], 105.0, places=1)
        self.assertLess(V3.params(3)['L'], V2.C['L'])

    def test_cell_and_contacts(self):
        for ports in (1, 3):
            c = V3.params(ports)
            f = V3.facts(c)
            self.assertGreaterEqual(f['cell_top_to_lid'], 0.3)
            self.assertGreaterEqual(f['cell_to_groove_channel'], 2.0)
            self.assertGreaterEqual(f['cell_to_board_edge'], 1.0)
            self.assertLessEqual(abs(f['button_above_cell_axis']), 1.5)     # the button lands on a dia 5 button top
            for sq in f['leaf_squeeze'].values():                           # the leaf is pressed, and not solid
                self.assertGreaterEqual(sq, 0.8)
                self.assertLessEqual(sq, 3.4)
            self.assertTrue(all(v > 0 for v in f['cell_ends_inside_notch']))
            self.assertAlmostEqual(c['ct_x'][1] - c['ct_x'][0], c['bat_l'] + 2.3)   # Keystone's L for a 596 / 590 pair

    def test_room_under_the_lid(self):
        for ports in (1, 3):
            f = V3.facts(V3.params(ports))
            for k in ('esp_tips_to_lid', 'contact_top_to_lid', 'jack_to_groove_channel'):
                self.assertGreater(f[k], 0.5, k)
            self.assertGreater(f['jack_top_to_seam'], 0.2)

    def test_fronts_are_flush(self):
        f = V3.facts(V3.params(3))['fronts_behind_wall_face']
        for k in ('RJ12', 'DC jack'):                                      # flush: a hair inside the face, never proud
            self.assertLessEqual(f[k], 0.15)
            self.assertGreater(f[k], 0.0)
        self.assertNotIn('USB-C', f)                                       # one jack: a 5 V charger or the panels
        c = V3.params(3)
        self.assertGreater(f['button'], c['end_t'])                        # the button is all inside: a pin reaches it
        self.assertLessEqual(c['btn_hole_r'], 1.2)
        for web in V3.facts(c)['end_a_webs'].values():                     # solid wall between end A's openings
            self.assertGreaterEqual(web, 3.0)
        self.assertGreaterEqual(V3.facts(c)['dc_plug_max_dia'], 9.5)       # room for a barrel plug's body
        # the DC jack is on the back wall's side, away from port 1 and clear of the rod: a dia 8 plug is this far
        # sideways from the groove's edge, and the jack is on the far side of the box's middle from jack 1
        self.assertGreaterEqual(V3.facts(c)['dc_plug_to_groove_edge'], 6.0)
        self.assertGreater(c['sol'][0], c['pcb_w'] / 2 + 10)
        self.assertLess(c['rj_bx'][0], c['pcb_w'] / 2 - 10)
        # the board is slid home into end wall A: the room for that is at end B
        self.assertGreaterEqual(c['end_gap_b'], c['end_t'] - c['sol_in'] + 0.5 - 1e-9)

    def test_every_part_has_a_place(self):
        for ports in (1, 3):
            c = V3.params(ports)
            self.assertEqual(V3.layout_problems(c), [])
        self.assertGreater(len(V3.comps(V3.params(3))), len(V3.comps(V3.params(1))))   # ports 2 and 3 left off
        names = [p[0] for p in V3.comps(V3.params(3))]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(len(names), 78)                                   # none dropped for want of a slot
        self.assertEqual(len(V3.comps(V3.params(1))), 52)
        for must in ('R EN pull-up', 'C EN', 'Charge light'):
            self.assertIn(must, names)
        for must in ('U1 charger BQ21040', 'U2 regulator RT9080', 'R DC sense a', 'C DC sense 100n', 'F cell fuse MF-RG400', 'C 470uF',
                     'P1 fuse MF-R110', 'P3 switch AO3401A', 'Temperature sensor NTC', 'P2 C IN1 10n'):
            self.assertIn(must, names)

    def test_small_parts_are_through_hole(self):
        """Resistors and capacitors are the ordinary kind with legs. Only the six chips that are not made with long
        legs are surface-mount."""
        cs = V3.comps(V3.params(3))
        chips = sorted(p[0] for p in cs if p[6] == 'chip')
        self.assertEqual(chips, ['P1 switch AO3401A', 'P2 switch AO3401A', 'P3 switch AO3401A', 'Q4 input switches AO4805',
                                 'U1 charger BQ21040', 'U2 regulator RT9080'])
        for p in cs:
            nm = p[0].split(' ', 1)[1] if p[0][:1] == 'P' and p[0][1:2].isdigit() else p[0]
            if nm.startswith(('R ', 'C ')):
                self.assertIn(p[6], ('stand', 'cap', 'axial', 'radial'), p[0])
        self.assertFalse([p[0] for p in cs if 'USB' in p[0]])              # one jack: no USB-C parts left

    def test_one_jack_input_parts_are_by_the_jack(self):
        c = V3.params(3)
        cs = {p[0]: p for p in V3.comps(c)}
        for nm in ('Q4 input switches AO4805', 'D in 1 1N4001', 'D in 2 1N4001', 'D in 3 1N4001', 'Z guard gate 12V',
                   'U3 TL431', 'Q5 2N3906', 'R trip 14.3k', 'R trip 10.0k', 'R drive 2.2k', 'R drive 4.7k',
                   'R guard gate 100k', 'R bypass gate 100k', 'R bleed 10k', 'R hold 1M'):
            self.assertIn(nm, cs)
            self.assertLess(cs[nm][4], c['esp_by'] + c['esp_l'])           # all before the ESP's far end: a short power path
        self.assertAlmostEqual(c['ct_by0'], 21.5)                          # the cell starts 8.4 further in to make that room

    def test_layout_check_finds_a_misplaced_part(self):
        c = V3.params(3)
        real = V3.comps

        def moved(cc=None):
            out = real(cc)
            out.append(('Stray tall part', 14.0, 18.0, 50.0, 54.0, 14.0, 'box'))        # on port 2's parts, too tall for its place
            out.append(('Stray off board', 40.0, 44.0, 40.0, 44.0, 1.0, 'box'))          # in the cell's notch
            return out
        V3.comps = moved
        try:
            bad = V3.layout_problems(c)
        finally:
            V3.comps = real
        self.assertTrue(any('Stray tall part is' in b and 'high' in b for b in bad))
        self.assertTrue(any('overlaps Stray tall part' in b for b in bad))
        self.assertTrue(any('Stray off board is off the board' in b for b in bad))

    def test_jacks_and_holes(self):
        self.assertEqual(len(V3.jacks(V3.params(1))), 1)
        self.assertEqual(len(V3.jacks(V3.params(3))), 3)
        self.assertEqual(len(V3.holes(V3.params(1))), 3)
        self.assertEqual(len(V3.holes(V3.params(3))), 4)
        self.assertEqual(len(set(round(y, 3) for x, y in V3.holes(V3.params(3)))), 1)     # the screws are in one line
        self.assertAlmostEqual(V3.holes(V3.params(3))[0][1], V3.params(3)['groove_y'])    # down the middle
        self.assertEqual(len(V3.outline_pts()), 8)
        c = V3.params(3)
        ys = sorted(y for p, y, xf, xr, s in V3.jacks(c) if s > 0)        # jacks 2 and 3: a wide wall between them
        self.assertGreater(ys[1] - ys[0] - c['rj_w'], 10.0)
        for hx, hy in V3.holes(c):                                         # no screw head under a foam pad
            for px, py in V3.pads(c):
                self.assertGreater(math.hypot(hx - px, hy - py), c['pad_d'] / 2 + 3.1)

    def test_tilts_into_the_rail_on_its_pads(self):
        T = _load(os.path.join(_HERE, 'Controller', 'tilt_in.py'))
        pieces = [T.hull(q) for q in V3.tilt_pieces(V3.params(1))]
        self.assertLessEqual(T.min_spread(pieces), 0.2)

if __name__ == '__main__':
    unittest.main()
