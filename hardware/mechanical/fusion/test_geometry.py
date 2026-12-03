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
        for k in ('pad_d', 'pad_t'):                                  # the same pads under both boxes
            self.assertEqual(c[k], o[k], k)
        # v3's sit nearer the corners, over its corner screws, as near the long edges as tilting into the rail allows
        self.assertLess(c['pad_in'][0], o['pad_in'][0])
        self.assertGreaterEqual(c['pad_in'][1], 9.5)

    def test_lengths(self):
        self.assertAlmostEqual(V3.params(3)['L'], 138.7, places=1)
        # the RJ12 jack is 18.0 deep, 1.23 of it behind its pin 1 row (Amphenol's drawing 87180): the parts behind a
        # jack are checked against that, not against the pin row
        c = V3.params(3)
        self.assertAlmostEqual(c['rj_d'] + c['rj_back'], 18.0)
        self.assertEqual({round(abs(xr - xf), 2) for _, _, xf, xr, _ in V3.jacks(c)}, {18.0})
        self.assertAlmostEqual(V3.params(1)['L'], 104.1, places=1)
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
            self.assertGreater(f['jack_top_to_opening'], 0.2)
            self.assertAlmostEqual(f['jack_sill_to_seam'], 0.15)           # floor tray and housing meet at the jacks' sills

    def test_the_charge_light_shines_through_the_roof(self):
        for ports in (1, 3):
            c = V3.params(ports)
            f = V3.facts(c)['light']
            self.assertAlmostEqual(f['skin'], 0.4)                 # two printed layers left over the bore: no hole outside
            self.assertGreaterEqual(f['dome_inside_tube'], 1.5)    # the light's dome stands inside the tube
            self.assertGreaterEqual(f['gap_round_dome'], 0.25)     # a light soldered a little off still goes in
            self.assertTrue(f['flat_roof'])                        # clear of the rod groove's channel and the corner fill
            bx, by, r, low = V3.light_tube(c)
            self.assertEqual((round(bx, 2), round(by, 2)), (11.9, 66.5))    # D5's center on the real board
            self.assertEqual(V3.layout_problems(c), [])
            # a part taller than the tube's mouth, moved under the tube's wall, is found
            real = V3.comps
            try:
                V3.comps = lambda cc=None: real(cc) + [('R test', bx + r - 0.5, bx + r + 2.6, by - 1.5, by + 1.5, 9.5, 'stand')]
                self.assertTrue(any('tube' in p for p in V3.layout_problems(c)))
            finally:
                V3.comps = real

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
            self.assertGreaterEqual(web, 2.5)
        self.assertGreaterEqual(V3.facts(c)['dc_plug_max_dia'], 9.5)       # room for a barrel plug's body
        # end A, from the room side: port 1, the DC jack, the reset pin hole, all between the two corner posts
        self.assertLess(c['rj_bx'][0], c['sol'][0])
        self.assertLess(c['sol'][0], c['btn'][0])
        self.assertGreaterEqual(c['rj_bx'][0] - c['rj_w'] / 2, c['post_in'][0] + c['post_d'] / 2)
        self.assertLessEqual(c['btn'][0] + c['btn_frame'] / 2, c['pcb_w'] - c['post_in'][0] - c['post_d'] / 2 + 1e-9)

    def test_every_part_has_a_place(self):
        for ports in (1, 3):
            c = V3.params(ports)
            self.assertEqual(V3.layout_problems(c), [])
        self.assertGreater(len(V3.comps(V3.params(3))), len(V3.comps(V3.params(1))))   # ports 2 and 3 left off
        names = [p[0] for p in V3.comps(V3.params(3))]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(len(names), 93)                                   # none dropped for want of a slot
        self.assertEqual(len(V3.comps(V3.params(1))), 65)
        for must in ('R EN pull-up', 'C EN', 'Charge light'):
            self.assertIn(must, names)
        for must in ('U1 charger BQ21040', 'U2 regulator RT9080', 'R DC sense a', 'C DC sense 100n', 'F cell fuse MF-RG400', 'C 470uF',
                     'P1 fuse MF-R110', 'P3 switch AO3401A', 'Temperature sensor NTC', 'P2 C IN1 10n'):
            self.assertIn(must, names)

    def test_small_parts_are_through_hole(self):
        """Resistors and capacitors are the ordinary kind with legs. Only the nine chips that are not made with
        long legs are surface-mount."""
        cs = V3.comps(V3.params(3))
        chips = sorted(p[0] for p in cs if p[6] == 'chip')
        self.assertEqual(chips, ['P1 switch AO3401A', 'P2 switch AO3401A', 'P3 switch AO3401A', 'Q4 input switches AO4805',
                                 'Q6 cell guard AO3401A', 'Q7 cell guard AO3401A', 'Q8 cell guard AO3401A',
                                 'U1 charger BQ21040', 'U2 regulator RT9080'])
        for p in cs:
            nm = p[0].split(' ', 1)[1] if p[0][:1] == 'P' and p[0][1:2].isdigit() else p[0]
            if nm.startswith(('R ', 'C ')):
                self.assertIn(p[6], ('stand', 'cap', 'axial', 'radial'), p[0])
        self.assertFalse([p[0] for p in cs if 'USB' in p[0]])              # one jack: no USB-C parts left

    def test_ports_2_and_3_are_whole_on_the_end_section(self):
        """Sawn off, the board has no empty places: every part of ports 2 and 3 is past the neck, and the one-port
        board carries none of them, nor the two wire links that feed them."""
        c = V3.params(3)
        cut = c['main_len'] + c['neck'][2]
        cs = V3.comps(c)
        tab = [p for p in cs if p[0].startswith(('P2 ', 'P3 '))]
        self.assertEqual(len(tab), 2 * 13)                                 # fuse, 6 power parts, 6 by the jack: per port
        for p in tab:
            self.assertGreaterEqual(p[3], cut, p[0])
        for p in cs:
            if not p[0].startswith(('P2 ', 'P3 ')):
                self.assertLessEqual(p[4], c['main_len'], p[0])
        links = [p for p in cs if p[0] in V3.LINKS]
        self.assertEqual(len(links), 2)
        one = [p[0] for p in V3.comps(V3.params(1))]
        self.assertFalse([n for n in one if n.startswith(('P2 ', 'P3 ')) or n in V3.LINKS])
        self.assertEqual(len(cs) - len(one), 28)

    def test_one_jack_input_parts_are_by_the_jack(self):
        c = V3.params(3)
        cs = {p[0]: p for p in V3.comps(c)}
        for nm in ('Q4 input switches AO4805', 'Z guard gate 12V', 'U3 TL431 (hold 5.9 V)', 'U4 TL431 (off above 8.3 V)',
                   'Q5 2N3906', 'R hold a', 'R hold b', 'R cut a', 'R cut b', 'R drive a', 'R drive b', 'R gate slow',
                   'R guard gate', 'R pass gate', 'C gate slow 1u'):
            self.assertIn(nm, cs)
            self.assertLess(cs[nm][4], c['esp_by'] + c['esp_l'] + 7.0)     # all by the ESP's far end at most: a short power path
        self.assertAlmostEqual(c['ct_by0'], 15.5)                          # the cell starts right behind the reset button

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
        self.assertEqual(len(V3.outline_pts()), 8)
        c = V3.params(3)
        ys = sorted(y for p, y, xf, xr, s in V3.jacks(c) if s > 0)        # jacks 2 and 3: solid wall between them
        self.assertGreater(ys[1] - ys[0] - c['rj_w'], 6.0)

    def test_four_corner_screws(self):
        """One screw in each corner of the box, whatever its length, each within a pad's reach of a foam pad so the
        pad covers the screw's middle; the posts they screw into are part of the housing's corners."""
        for ports in (1, 3):
            c = V3.params(ports)
            hs = V3.holes(c)
            self.assertEqual(len(hs), 4)
            for hx, hy in hs:
                self.assertLess(min(hx, c['L'] - hx), 6.0)
                self.assertLess(min(hy - c['room_out'], c['out_hi'] - hy), 6.0)
                self.assertLess(min(math.hypot(hx - px, hy - py) for px, py in V3.pads(c)), c['pad_d'] / 2)
        self.assertEqual(len(V3.board_holes(V3.params(1))), 4)
        self.assertEqual(len(V3.board_holes(V3.params(3))), 6)             # the main board's end B holes stay, empty
        # every opening is a notch closed by the floor tray's rim: the board goes in with no slide, so no room is kept for one
        self.assertAlmostEqual(V3.params(1)['end_gap_b'], V3.params(1)['end_gap'])
        self.assertNotIn('pull_r', V3.params(1))                           # no finger notch in the back wall

    def test_tilts_into_the_rail_on_its_pads(self):
        T = _load(os.path.join(_HERE, 'Controller', 'tilt_in.py'))
        pieces = [T.hull(q) for q in V3.tilt_pieces(V3.params(1))]
        self.assertLessEqual(T.min_spread(pieces), 0.2)

NET = _load(os.path.join(_HERE, '..', '..', 'pcb', 'netlist_v3.py'))


class ControllerV3Board(unittest.TestCase):
    """The v3 board's parts list (hardware/pcb/netlist_v3.py): whole, wired as the design says, and placed where the
    fit study has each part."""

    def test_the_list_is_whole(self):
        self.assertEqual(NET.problems(), [])
        self.assertEqual(NET.check(), [])                                  # port and cell pins as the firmware has them

    def test_every_study_part_is_one_board_part(self):
        names = [c[0] for c in V3.comps(V3.params(3))]
        used = [p['study'] for p in NET.PARTS if p['study']]
        self.assertEqual(sorted(names), sorted(used))
        places = NET.study_places()
        for p in NET.PARTS:
            self.assertTrue(p['ref'] in NET.FIXED or p['ref'] in places, p['ref'])

    def test_the_pins_are_the_design_s(self):
        n = NET.ESP_NET
        self.assertEqual([n['GPIO14'], n['GPIO18'], n['GPIO7'], n['GPIO6']], ['P1_IN1_E', 'P1_IN2_E', 'P1_EN_E', 'P1_ADC'])
        self.assertEqual([n['GPIO19'], n['GPIO20'], n['GPIO5'], n['GPIO4']], ['P2_IN1_E', 'P2_IN2_E', 'P2_EN_E', 'P2_ADC'])
        self.assertEqual([n['GPIO16'], n['GPIO17'], n['GPIO1'], n['GPIO2']], ['P3_IN1_E', 'P3_IN2_E', 'P3_EN_E', 'P3_ADC'])
        self.assertEqual([n['GPIO3'], n['GPIO0'], n['GPIO8']], ['VDIV', 'DC_SENSE', 'CHG'])
        self.assertNotIn('5V', n)                                          # the board feeds the 3V3 pin
        nets = NET.nets()                                                  # the two spare pins go to the spare holes and nowhere else
        self.assertEqual(sorted(r for r, _ in nets['IO15']), ['J1', 'J10'])
        self.assertEqual(sorted(r for r, _ in nets['IO9']), ['J1', 'J10'])
        self.assertEqual(NET.BY_REF['J9']['pads'], {'1': 'GND', '2': 'VBAT', '3': '+3V3', '4': 'CHG_IN', '5': 'VPROT'})
        self.assertNotIn('D7', NET.BY_REF)                                 # no surge diode: it has no place by the jack
        self.assertEqual(NET.BY_REF['R12']['value'], '22k')               # the charge light takes 60 uA, not 1.3 mA
        sock = NET.BY_REF['J1']['pads']
        self.assertEqual((sock['1'], sock['2'], sock['3']), ('', 'GND', '+3V3'))

    def test_the_chips_pins_are_their_datasheets(self):
        self.assertEqual(NET.BY_REF['U1']['pads'], {'1': 'TS', '2': 'VBAT', '3': 'CHG', '4': 'ISET', '5': 'GND', '6': 'CHG_IN'})
        self.assertEqual(NET.BY_REF['U2']['pads'], {'1': 'VBAT', '2': 'GND', '3': 'REG_EN', '4': '', '5': '+3V3'})
        # AO4805: 1 S2, 2 G2, 3 S1, 4 G1, 5-6 D1, 7-8 D2
        self.assertEqual(NET.BY_REF['Q4']['pads'], {'1': 'VPROT', '2': 'PASS_G', '3': 'VPROT', '4': 'GUARD_G', '5': 'DCIN',
                                                    '6': 'DCIN', '7': 'CHG_IN', '8': 'CHG_IN'})
        self.assertEqual(NET.BY_REF['U3']['pads'], {'1': 'HOLD', '2': 'GND', '3': 'TL_K'})         # TO-92: ref, anode, cathode
        self.assertEqual(NET.BY_REF['U4']['pads'], {'1': 'CUT', '2': 'GND', '3': 'TL_K'})          # the two share a cathode node
        self.assertEqual(NET.BY_REF['Q5']['pads'], {'1': 'VPROT', '2': 'Q5_B', '3': 'Q5_C'})       # emitter, base, collector
        for k in (1, 2, 3):
            q = NET.BY_REF['Q%d' % k]['pads']
            self.assertEqual((q['1'], q['2'], q['3']), ('P%d_GATE' % k, '+3V3' if k == 1 else '+3V3_T', 'P%d_SW' % k))
            j = NET.BY_REF[NET.PORT[k]['jack']]['pads']                   # RJ12: 1 battery +, 2 IN1, 3 GND, 4 angle, 5 EN, 6 IN2
            self.assertEqual([j[str(i)] for i in range(1, 7)],
                             ['P%d_VBAT' % k, 'P%d_IN1' % k, 'GND', 'P%d_ANG' % k, 'P%d_EN' % k, 'P%d_IN2' % k])

    def test_the_power_paths(self):
        nets = NET.nets()
        # one jack: guard FET, then a pass FET that holds the charger's side at 5.9 V and is off above 8.3 V at the jack
        self.assertEqual(NET.BY_REF['J4']['pads'], {'1': 'DCIN', '2': 'GND', '3': 'GND'})
        self.assertEqual(NET.BY_REF['D1']['pads'], {'1': 'VPROT', '2': 'GUARD_G'})     # zener: cathode to the source
        hold = [float(NET.BY_REF[r]['value'].split('k')[0]) for r in ('R2', 'R3')]
        cut = [float(NET.BY_REF[r]['value'].split('k')[0]) for r in ('R4', 'R5')]
        self.assertAlmostEqual(2.495 * (1 + hold[0] / hold[1]), 5.91, places=2)        # under the charger chip's 6.45 V
        self.assertAlmostEqual(2.495 * (1 + cut[0] / cut[1]), 8.28, places=2)          # over a cold panel's 7.9 V, under a 9 V charger
        self.assertEqual((NET.BY_REF['R2']['pads']['1'], NET.BY_REF['R4']['pads']['1']), ('CHG_IN', 'VPROT'))
        self.assertFalse([p['ref'] for p in NET.PARTS if '1N4001' in p['value']])      # no series diodes left
        # the slow gate: with 24 V at the jack the gate is left under a volt from off
        up, down = 2.2, 100.0
        self.assertLess(24.0 * up / (up + down), 1.0)
        self.assertEqual(NET.BY_REF['C9']['pads'], {'1': 'PASS_G', '2': 'VPROT'})
        self.assertNotIn('VBUS', nets)                                                 # no USB-C on the board
        # the cell's line is fused and guarded; a port's battery + only through its own fuse
        # the cell's line: fuse, then the guard's three FETs (drains to the cell), on only while the cell's terminal is positive
        self.assertEqual(NET.BY_REF['F4']['pads'], {'1': 'CELL_F', '2': 'CELL+'})
        for q in ('Q6', 'Q7', 'Q8'):
            self.assertEqual(NET.BY_REF[q]['pads'], {'1': 'GUARD2_G', '2': 'VBAT', '3': 'CELL_F'})
        self.assertEqual(NET.BY_REF['Q9']['pads'], {'1': 'GND', '2': 'Q9_B', '3': 'GUARD2_G'})
        self.assertEqual(NET.BY_REF['R50']['pads'], {'1': 'VBAT', '2': 'GUARD2_G'})     # off by default
        self.assertEqual(NET.BY_REF['R51']['pads'], {'1': 'CELL_F', '2': 'Q9_B'})        # the cell's side turns it on, never the charger's
        self.assertNotIn(('Q9', '2'), nets['VBAT'])
        self.assertEqual(sorted(nets['CELL+']), [('BT1', '1'), ('F4', '2'), ('J5', '2')])
        # the end section's battery and 3.3 V lines come only through the two wire links: left out, the sawn edge is dead
        self.assertEqual(NET.BY_REF['W1']['pads'], {'1': 'VBAT', '2': 'VBAT_T'})
        self.assertEqual(NET.BY_REF['W2']['pads'], {'1': '+3V3', '2': '+3V3_T'})
        self.assertEqual(sorted(nets['VBAT_T']), [('F2', '1'), ('F3', '1'), ('W1', '2')])
        tab_refs = {r for r, _ in nets['+3V3_T']} - {'W2'}
        self.assertEqual(tab_refs, {'Q2', 'Q3', 'R32', 'R42', 'C20', 'C30'})
        for net in ('VBAT', '+3V3'):
            self.assertFalse([r for r, _ in nets[net] if NET.BY_REF[r]['study'] and NET.BY_REF[r]['study'].startswith(('P2 ', 'P3 '))])
        self.assertEqual((NET.BY_REF['D6']['value'], NET.BY_REF['D6']['pads']), ('BAT43', {'1': 'VBAT', '2': 'GND'}))
        for k in (1, 2, 3):
            self.assertEqual(sorted(nets['P%d_VBAT' % k]), sorted([('F%d' % k, '2'), (NET.PORT[k]['jack'], '1')]))

    def test_small_parts_are_through_hole_footprints(self):
        smd = sorted(p['ref'] for p in NET.PARTS if NET.FP[p['fp']].split(':')[0] in ('Package_TO_SOT_SMD', 'Package_SO'))
        self.assertEqual(smd, ['Q1', 'Q2', 'Q3', 'Q4', 'Q6', 'Q7', 'Q8', 'U1', 'U2'])    # the chips not made with long legs
        for p in NET.PARTS:
            if p['ref'][0] in 'RC':
                self.assertIn('_THT:', NET.FP[p['fp']], p['ref'])

    def test_box_parts_sit_where_the_study_has_them(self):
        c = NET.C
        px = c['pcb_x']
        self.assertAlmostEqual(NET.FIXED['J4'][1], c['sol_in'] - px)       # the DC jack's face
        self.assertAlmostEqual(NET.FIXED['J4'][0], c['sol'][0])
        self.assertAlmostEqual(NET.FIXED['J6'][1] - c['rj_d'], c['rj_recess'] - px)
        for k in (2, 3):
            self.assertAlmostEqual(NET.FIXED['J%d' % (5 + k)][1] + c['rj_d'], c['L'] - c['rj_recess'] - px)
            self.assertAlmostEqual(NET.FIXED['J%d' % (5 + k)][0] + 3.18, c['rj_bx'][k - 1])
        self.assertAlmostEqual(NET.FIXED['SW1'][1] - c['btn_reach'], c['btn_tip'] - px)
        self.assertAlmostEqual(NET.FIXED['BT1'][1] - NET.FIXED['BT2'][1], c['bat_l'] + c['ct_l_extra'])
        self.assertEqual([NET.FIXED['H%d' % k][:2] for k in range(1, 7)], [tuple(h) for h in V3.board_holes(c)])
        self.assertAlmostEqual(NET.FIXED['J1'][1] - 9 * 2.54, c['esp_by'] + (c['esp_l'] - 9 * 2.54) / 2)   # rows centered under the ESP

    def test_the_outline_is_the_study_s(self):
        c = NET.C
        pts = NET.outline_polygon()
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        self.assertAlmostEqual(min(xs), 0.0)
        self.assertAlmostEqual(max(xs), c['pcb_w'])
        self.assertAlmostEqual(min(ys), 0.0)
        self.assertAlmostEqual(max(ys), c['pcb_len'])
        area = abs(sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(pts, pts[1:] + pts[:1]))) / 2
        notch = (c['notch'][1] - c['notch'][0]) * (c['pcb_w'] - c['pcb_body'])
        gap = c['neck'][2] * (c['pcb_w'] - (c['neck'][1] - c['neck'][0]))
        self.assertAlmostEqual(area, c['pcb_w'] * c['pcb_len'] - notch - gap, delta=8.0)     # less the eight rounded corners
        arcs = [s for s in NET.outline() if s[0] == 'arc']
        self.assertEqual(len(arcs), 8)
        self.assertTrue(all(s[2] == c['pcb_r'] for s in arcs))


class ControllerV3Proof(unittest.TestCase):
    """Every part has a named check, the simulations use the netlist's values, and the idle currents stay small
    (hardware/pcb/proof_v3.py)."""

    @classmethod
    def setUpClass(cls):
        import sys
        sys.path.insert(0, os.path.join(_HERE, '..', '..', 'pcb'))
        import proof_v3
        cls.P = proof_v3

    def test_every_part_has_a_check(self):
        self.assertEqual(self.P.unchecked(), [])
        self.assertIsNone(self.P.how('X1'))                                # a new part is caught, not waved through

    def test_simulations_use_the_netlists_values(self):
        for what, sim, net in self.P.sim_values():
            self.assertEqual(sim, net, what)

    def test_idle_currents(self):
        asleep = self.P.idle()
        self.assertLess(sum(asleep.values()), self.P.LIMIT_ASLEEP)
        weak = self.P.idle(charging=True)
        panel = sum(v for k, v in weak.items() if k.startswith('panel'))
        cell = sum(v for k, v in weak.items() if k.startswith('cell'))
        self.assertLess(panel, self.P.LIMIT_PANEL)
        self.assertLess(cell, 100.0)                                       # the light and the rest, while charging
        # the fault that started this: the charge light at 1 k would take 0.7 mA and more
        self.assertLess(weak['cell: charge light R12 + D5'], 80.0)

    def test_fixes_from_the_outside_review(self):
        b = NET.BY_REF
        self.assertEqual(b['C15']['pads'], {'1': 'CHG_IN', '2': 'GND'})     # steady hold with the chip idle
        self.assertEqual(b['R54']['pads'], {'1': '+3V3', '2': 'CHG'})       # the ESP can read the charge line
        self.assertIn('0.6W', b['R7']['value'])                             # 0.21 W with 24 V in the jack
        self.assertEqual((b['R53']['value'], b['D6']['value']), ('47k', 'BAT43'))


class ControllerV3Copper(unittest.TestCase):
    """The v3 board file's copper, read without KiCad (hardware/pcb/copper_v3.py): every pad joined to its net by
    tracks, still so on the main board with the end section sawn off, and no track thinner than asked for."""

    @classmethod
    def setUpClass(cls):
        import sys
        sys.path.insert(0, os.path.join(_HERE, '..', '..', 'pcb'))
        import copper_v3
        cls.K = copper_v3
        cls.c = copper_v3.read()

    @staticmethod
    def pad(ref, x, y, net='A', layers=('F.Cu', 'B.Cu'), r=0.8):
        return dict(ref=ref, num='1', net=net, x=x, y=y, r=r, layers=layers)

    @staticmethod
    def track(x0, y0, x1, y1, net='A', layer='F.Cu', w=0.2):
        return dict(net=net, layer=layer, x0=x0, y0=y0, x1=x1, y1=y1, w=w)

    def test_the_boards_pads_are_the_parts_lists(self):
        on_board = {(q['ref'], q['num'], q['net']) for q in self.c['pads'] if not q['net'].startswith('unconnected-')}
        listed = {(q['ref'], num, net) for q in NET.PARTS for num, net in q['pads'].items() if net}
        self.assertEqual(on_board, listed)
        self.assertEqual(set(self.c['places']), set(NET.BY_REF))

    def test_pads_are_where_the_fit_study_has_the_jacks(self):
        # the pad positions this check works out itself (footprint place, turn, pad offset) against the parts list's
        for ref, (x, y, rot) in NET.FIXED.items():
            self.assertEqual(tuple(round(v, 3) for v in self.c['places'][ref]), (round(x, 3), round(y, 3)), ref)
        j1 = sorted((q['y'], q['x']) for q in self.c['pads'] if q['ref'] == 'J1')
        self.assertEqual(len({round(x, 3) for _, x in j1}), 1)                      # a socket strip runs straight along the board
        self.assertAlmostEqual(j1[1][0] - j1[0][0], 2.54, places=3)

    def test_every_net_is_joined_by_tracks(self):
        self.assertEqual(self.K.broken(self.c), {})
        self.assertEqual(len(self.K.groups(self.c)), len([n for n in NET.nets()]))

    def test_the_main_board_is_whole_with_the_end_section_sawn_off(self):
        end = NET.C['main_len']
        self.assertEqual(self.K.broken(self.c, end), {})
        kept = self.K.groups(self.c, end)
        self.assertNotIn('P2_SW', kept)                                           # a net of the end section alone is gone
        self.assertIn('J6-3', kept['GND'][0])                                      # port 1's ground is with the rest
        self.assertTrue(any(q['y'] > end for q in self.c['pads']))                 # and there is an end section to saw off

    def test_no_track_is_thinner_than_asked(self):
        self.assertEqual(self.K.thin(self.c), [])
        self.assertGreaterEqual(min(t['w'] for t in self.c['tracks']), 0.2)
        for net in ('CELL+', 'CELL_F'):                                            # the cell's own line
            self.assertEqual({t['w'] for t in self.c['tracks'] if t['net'] == net}, {0.8}, net)

    def test_only_dead_lines_cross_the_saw_line(self):
        # ground, the eight signal lines of ports 2 and 3, and the two lines that the wire links feed (links left out
        # for one blind): nothing that is live on a one-blind board reaches the sawn edge
        end = NET.C['main_len']
        cross = self.K.crossing(self.c, end)
        signals = {'P%d_%s' % (k, s) for k in (2, 3) for s in ('ADC', 'EN_E', 'IN1_E', 'IN2_E')}
        self.assertEqual({q[0] for q in cross}, signals | {'GND', 'VBAT_T', '+3V3_T'})
        self.assertEqual(len(cross), 11)                                           # each once
        past = {t['net'] for t in self.c['tracks'] if max(t['y0'], t['y1']) > end} | {v['net'] for v in self.c['vias'] if v['y'] > end}
        self.assertLessEqual(past, {q['net'] for q in self.c['pads'] if q['y'] > end})   # no other net strays onto the end section

    def test_the_saw_meets_lanes_a_millimeter_apart(self):
        # what the saw cuts was laid by hand: each line straight across, 1 mm of bare board to the next copper on its
        # side (track or fill), no via within 1 mm of the line. A burr has nothing near to bridge to
        end = NET.C['main_len']
        for t in self.c['tracks']:
            if min(t['y0'], t['y1']) <= end < max(t['y0'], t['y1']):
                self.assertEqual(t['x0'], t['x1'], t['net'])
                self.assertLessEqual(min(t['y0'], t['y1']), end - 1.0)
                self.assertGreaterEqual(max(t['y0'], t['y1']), end + 1.0)
        self.assertEqual([v for v in self.c['vias'] if abs(v['y'] - end) < v['r'] + 1.0], [])
        fill = self.K.fill_crossings(self.K.fills(), end)
        self.assertEqual({q[0] for q in fill}, {'GND'})                            # only ground's fill crosses, in its strips
        for layer in ('F.Cu', 'B.Cu'):
            spans = sorted([(x - w / 2, x + w / 2, net) for net, ly, x, w in self.K.crossing(self.c, end) if ly == layer]
                           + [(x0, x1, net) for net, ly, x0, x1 in fill if ly == layer])
            self.assertGreaterEqual(len(spans), 2)
            for (a0, a1, na), (b0, b1, nb) in zip(spans, spans[1:]):
                if not na == nb == 'GND':                                          # ground beside ground is one piece
                    self.assertGreaterEqual(round(b0 - a1, 3), 1.0, (layer, na, nb))
        # and both sides carry ground across: the port 2 and 3 motors' way back
        self.assertGreater(sum(x1 - x0 for net, ly, x0, x1 in fill), 12.0)

    def test_no_copper_under_the_cell_contacts_bases(self):
        # each contact's metal base lies flat on the board's top; the + one is the cell's + ahead of the fuse. The
        # third outside review found ground fill and four ground vias under it after a board was made again
        K, c = self.K, V3.params(3)
        fills = K.fills()
        for ref in ('BT1', 'BT2'):
            legs = [q for q in self.c['pads'] if q['ref'] == ref]
            self.assertEqual(len(legs), 2)
            xm, ym = sum(q['x'] for q in legs) / 2, sum(q['y'] for q in legs) / 2
            away = 1 if ref == 'BT1' else -1                       # the base lies on the side away from the cell
            y0, y1 = sorted((ym - away * c['ct_leg_back'], ym + away * (c['ct_base'] - c['ct_leg_back'])))
            rect = (xm - c['ct_w'] / 2, y0, xm + c['ct_w'] / 2, y1)
            found = [q for q in K.under(self.c, fills, rect) if not (q[0] == 'fill' and q[1] == legs[0]['net'] and
                     min(math.hypot(q[2] - g['x'], q[3] - g['y']) for g in legs) < 2.0)]      # the legs' own pads may have their net's fill at them
            self.assertEqual(found, [], ref)
        # the check finds a via, a track and fill
        sq = [('GND', 'F.Cu', [(0, 0), (10, 0), (10, 10), (0, 10)])]
        self.assertEqual(K.under(dict(vias=[dict(net='GND', x=5, y=5, r=0.4)], tracks=[]), [], (4, 4, 6, 6)), [('via', 'GND', 5, 5)])
        self.assertEqual(K.under(dict(vias=[], tracks=[dict(net='A', layer='F.Cu', x0=0, y0=5, x1=9, y1=5, w=0.2)]), [], (4, 4, 6, 6)), [('track', 'A', 0, 5)])
        self.assertEqual(K.under(dict(vias=[], tracks=[dict(net='A', layer='B.Cu', x0=0, y0=5, x1=9, y1=5, w=0.2)]), [], (4, 4, 6, 6)), [])
        self.assertEqual(len(K.under(dict(vias=[], tracks=[]), sq, (4, 4, 6, 6), step=0.5)), 9)
        self.assertEqual(K.under(dict(vias=[], tracks=[]), sq, (14, 4, 16, 6)), [])

    def test_a_power_lines_via_is_a_big_one(self):
        self.assertEqual(self.K.small_vias(self.c), [])
        via = dict(net='VBAT', x=0, y=0, r=0.3)
        self.assertEqual(self.K.small_vias(dict(vias=[via, dict(via, net='GND'), dict(via, net='P1_ADC')])), ['VBAT'])
        self.assertEqual(self.K.small_vias(dict(vias=[dict(via, r=0.5)])), [])
        # a second via beside a full-size one may be the 0.8 mm kind; alone, or smaller, or far off, it may not
        big = dict(via, r=0.5)
        self.assertEqual(self.K.small_vias(dict(vias=[big, dict(via, x=1.5, r=0.4)])), [])
        self.assertEqual(self.K.small_vias(dict(vias=[big, dict(via, x=1.5, r=0.3)])), ['VBAT'])
        self.assertEqual(self.K.small_vias(dict(vias=[big, dict(via, x=5.0, r=0.4)])), ['VBAT'])
        self.assertEqual(self.K.small_vias(dict(vias=[dict(big, net='CELL+'), dict(via, x=1.5, r=0.4)])), ['VBAT'])

    def test_power_lines_are_widened_with_fill(self):
        # every power line has fill of its own on top of its track, and no fill lies loose with a net it has no pad of
        fills = self.K.fills()
        nets = {net for net, layer, pts in fills}
        self.assertLessEqual({'CELL+', 'CELL_F', 'VBAT', 'VBAT_T', 'P1_VBAT', 'P2_VBAT', 'P3_VBAT', 'GND'}, nets)
        self.assertLessEqual(nets, {q['net'] for q in self.c['pads']})
        self.assertEqual(self.K.fill_crossings([('A', 'F.Cu', [(0, 0), (4, 0), (4, 4), (0, 4)])], 2), [('A', 'F.Cu', 0.0, 4.0)])
        self.assertEqual(self.K.fill_crossings([('A', 'F.Cu', [(0, 0), (4, 0), (4, 4), (0, 4)])], 5), [])

    def test_tracks_keep_off_the_boards_edge(self):
        edge = NET.outline_polygon()
        for t in self.c['tracks']:
            for x, y in ((t['x0'], t['y0']), (t['x1'], t['y1'])):
                d = min(self.K.point_to_track(x, y, dict(x0=a[0], y0=a[1], x1=b[0], y1=b[1])) for a, b in zip(edge, edge[1:] + edge[:1]))
                self.assertGreater(d - t['w'] / 2, 0.5, t['net'])

    def test_no_track_under_a_screw(self):
        for ref, (hx, hy) in self.c['places'].items():
            if ref.startswith('H'):
                for t in self.c['tracks']:
                    self.assertGreater(self.K.point_to_track(hx, hy, t) - t['w'] / 2, 2.0, (ref, t['net']))
                for v in self.c['vias']:
                    self.assertGreater(math.hypot(v['x'] - hx, v['y'] - hy) - v['r'], 2.0, ref)

    def test_the_check_finds_a_missing_track(self):
        K, pad, track = self.K, self.pad, self.track
        two = [pad('R1', 0, 0), pad('R2', 5, 0)]
        self.assertEqual(K.broken(dict(pads=two, tracks=[], vias=[])), {'A': [['R1-1'], ['R2-1']]})
        self.assertEqual(K.broken(dict(pads=two, tracks=[track(0, 0, 5, 0)], vias=[])), {})
        self.assertEqual(K.broken(dict(pads=two, tracks=[track(0, 0, 5, 0, net='B')], vias=[])), {'A': [['R1-1'], ['R2-1']]})
        # a track that stops short of the pad's middle does not count
        self.assertEqual(len(K.broken(dict(pads=two, tracks=[track(0, 0, 4.1, 0)], vias=[]))), 1)
        # two tracks: end on end, end on the other's side (a T), and crossing; a gap does not join
        for second, joined in ((track(2, 0, 5, 0), True), (track(2, -3, 2, 0), False), (track(2.05, 0, 5, 0), True), (track(2.3, 0, 5, 0), False)):
            got = K.broken(dict(pads=two, tracks=[track(0, 0, 2, 0), second], vias=[]))
            self.assertEqual(got == {}, joined and second['x1'] == 5, second)
        tee = [track(0, 0, 5, 0), track(2, 0, 2, 4)]
        self.assertEqual(K.broken(dict(pads=two + [pad('R3', 2, 4)], tracks=tee, vias=[])), {})
        cross = [track(0, 0, 5, 0), track(2, -4, 2, 4)]
        self.assertEqual(K.broken(dict(pads=two + [pad('R3', 2, 4)], tracks=cross, vias=[])), {})

    def test_the_check_knows_the_two_sides(self):
        K, pad, track = self.K, self.pad, self.track
        chip = [pad('U1', 0, 0, layers=('F.Cu',), r=0.3), pad('R1', 5, 0)]
        under = track(0, 0, 5, 0, layer='B.Cu')
        self.assertEqual(len(K.broken(dict(pads=chip, tracks=[under], vias=[]))), 1)          # a chip's pad is on top only
        via = dict(net='A', x=1, y=0, r=0.3)
        both = [track(0, 0, 1, 0), track(1, 0, 5, 0, layer='B.Cu')]
        self.assertEqual(K.broken(dict(pads=chip, tracks=both, vias=[via])), {})
        self.assertEqual(len(K.broken(dict(pads=chip, tracks=both, vias=[]))), 1)             # no via, no join
        self.assertEqual(len(K.broken(dict(pads=chip, tracks=both, vias=[dict(via, net='B')]))), 1)
        stacked = [dict(via), dict(via)]                                                       # a via on a via, and a via in a pad
        self.assertEqual(K.broken(dict(pads=chip, tracks=both, vias=stacked)), {})
        in_pad = dict(net='A', x=0.1, y=0, r=0.3)
        self.assertEqual(K.broken(dict(pads=chip, tracks=[track(0.1, 0, 5, 0, layer='B.Cu')], vias=[in_pad])), {})

    def test_the_check_finds_a_track_the_saw_would_cut(self):
        K, pad, track = self.K, self.pad, self.track
        pads = [pad('R1', 0, 90), pad('R2', 5, 90), pad('J7', 5, 110, net='B'), pad('R9', 5, 95, net='B')]
        loop = [track(0, 90, 0, 105), track(0, 105, 5, 105), track(5, 105, 5, 90), track(5, 95, 5, 110, net='B', layer='B.Cu')]
        board = dict(pads=pads, tracks=loop, vias=[])
        self.assertEqual(K.broken(board), {})
        self.assertEqual(K.broken(board, 100.3), {'A': [['R1-1'], ['R2-1']]})                 # net A went out and back
        self.assertEqual(K.groups(board, 100.3)['B'], [['R9-1']])                              # net B just loses its far pad
        self.assertEqual(K.thin(dict(tracks=[track(0, 0, 1, 0, net='VBAT', w=0.5), track(0, 0, 1, 0, w=0.15)])), ['A', 'VBAT'])
        self.assertEqual(K.thin(dict(tracks=[track(0, 0, 1, 0, net='VBAT', w=0.6), track(0, 0, 1, 0)])), [])

    def test_the_order_files_are_this_boards(self):
        import hashlib, json, zipfile
        d = os.path.join(_HERE, '..', '..', 'pcb', 'controller-v3')
        rec = json.load(open(os.path.join(d, 'order.json')))
        # made from the board file as it is now: a board changed after its Gerbers were made fails here
        self.assertEqual(rec['board file sha256'], hashlib.sha256(open(os.path.join(d, 'controller-v3.kicad_pcb'), 'rb').read()).hexdigest())
        need = ['controller-v3-' + n for n in ('F_Cu.gtl', 'B_Cu.gbl', 'F_Mask.gts', 'B_Mask.gbs', 'F_Silkscreen.gto',
                                                'B_Silkscreen.gbo', 'Edge_Cuts.gm1', 'PTH.drl', 'NPTH.drl')]
        with zipfile.ZipFile(os.path.join(d, 'controller-v3-gerbers.zip')) as z:
            names = z.namelist()
            for n in need:
                self.assertIn(n, names)
                self.assertEqual(z.read(n), open(os.path.join(d, 'gerbers', n), 'rb').read(), n)
            drl = z.read('controller-v3-PTH.drl').decode()
        self.assertEqual(rec['size mm'], [47.0, 134.9])
        # every via in the board file is a hole in the plated drill file
        board = self.K.read(os.path.join(d, 'controller-v3.kicad_pcb'))
        hits = sum(1 for ln in drl.splitlines() if ln.startswith('X'))
        plated = sum(n for k, n in rec['holes'].items() if not k.endswith('not plated'))
        self.assertEqual(hits, plated)
        self.assertGreater(plated, len(board['vias']))
        self.assertGreaterEqual(rec['smallest hole mm'], 0.3)
        self.assertGreaterEqual(rec['smallest track mm'], 0.2)

    def test_reading_a_board_file(self):
        import tempfile
        text = ('(kicad_pcb (version 1) (footprint "R" (layer "F.Cu") (at 10 20 90) (property "Reference" "R1")'
                ' (pad "1" thru_hole circle (at 0 0 90) (size 1.6 1.8) (layers "*.Cu" "*.Mask") (net "A"))'
                ' (pad "2" smd rect (at 2.54 0 90) (size 1 0.6) (layers "F.Cu" "F.Mask") (net "B (x)"))'
                ' (pad "" np_thru_hole circle (at 1 1) (size 2 2) (layers "*.Cu")))'
                ' (segment (start 10 20) (end 10 17.46) (width 0.25) (layer "B.Cu") (net "A"))'
                ' (via (at 10 20) (size 0.6) (drill 0.3) (layers "F.Cu" "B.Cu") (net "A")) %s)')
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'b.kicad_pcb')
            with open(path, 'w') as f:
                f.write(text % '')
            c = self.K.read(path)
            self.assertEqual(c['places'], {'R1': (10.0, 20.0)})
            self.assertEqual([(q['num'], q['net'], round(q['x'], 3), round(q['y'], 3), q['r'], q['layers']) for q in c['pads']],
                             [('1', 'A', 10.0, 20.0, 0.8, ('F.Cu', 'B.Cu')), ('2', 'B (x)', 10.0, 17.46, 0.3, ('F.Cu',))])
            self.assertEqual(c['tracks'], [dict(net='A', layer='B.Cu', x0=10.0, y0=20.0, x1=10.0, y1=17.46, w=0.25)])
            self.assertEqual(c['vias'], [dict(net='A', x=10.0, y=20.0, r=0.3)])
            with open(path, 'w') as f:
                f.write(text % '(arc (start 0 0) (mid 1 1) (end 2 0) (width 0.2) (layer "F.Cu") (net "A"))')
            with self.assertRaises(ValueError):
                self.K.read(path)


class ControllerV3Factory(unittest.TestCase):
    """The assembler's files (hardware/pcb/factory_v3.py)."""

    @classmethod
    def setUpClass(cls):
        import sys
        sys.path.insert(0, os.path.join(_HERE, '..', '..', 'pcb'))
        import copper_v3
        import factory_v3
        cls.F, cls.K = factory_v3, copper_v3
        cls.P = factory_v3.footprints()

    @staticmethod
    def text(path, mode='r'):
        with open(path, mode) as f:
            return f.read()

    def test_the_files_in_the_repo_are_this_boards(self):
        import hashlib, json
        made = self.F.files(self.P)
        self.assertEqual(sorted(made), ['bom-1-port.csv', 'bom-3-ports.csv', 'cpl-1-port.csv', 'cpl-3-ports.csv', 'factory.json'])
        for name, text in made.items():
            self.assertEqual(self.text(os.path.join(self.F.OUT, name)), text, name)
        rec = json.loads(made['factory.json'])
        self.assertEqual(rec['board file sha256'], hashlib.sha256(self.text(self.F.PCB, 'rb')).hexdigest())
        # the same board the Gerbers were made from
        order = json.loads(self.text(os.path.join(self.F.OUT, '..', 'order.json')))
        self.assertEqual(rec['board file sha256'], order['board file sha256'])
        self.assertEqual(rec['3 ports']['surface-mount parts'], 9)
        self.assertEqual(rec['1 port']['surface-mount parts'], 7)                 # two sensor switches are on the end section
        self.assertEqual(rec['3 ports']['solder joints'] - rec['3 ports']['through-hole joints'], 6 * 3 + 8 + 5 + 6)

    def test_every_part_is_fitted_by_the_assembler_by_hand_or_is_a_hole(self):
        F = self.F
        fitted = [p['ref'] for p in F.fitted(3, self.P)]
        holes = [p['ref'] for p in NET.PARTS if p['ref'].startswith(F.NOT_PARTS)]
        self.assertEqual(sorted(fitted + list(F.BY_HAND) + holes), sorted(p['ref'] for p in NET.PARTS))
        self.assertEqual(sorted(holes), ['H1', 'H2', 'H3', 'H4', 'H5', 'H6', 'J10', 'J9'])
        for ref in F.BY_HAND:
            self.assertIn(ref, NET.BY_REF)
        # the parts list: each fitted part once, in a row whose footprint is its own
        for ports in (3, 1):
            rows = F.bom_rows(ports, self.P)
            named = [r for row in rows for r in row[1].split(',')]
            self.assertEqual(sorted(named), sorted(p['ref'] for p in F.fitted(ports, self.P)))
            for what, refs, fp, code in rows:
                self.assertRegex(code, r'^C\d+$')
                self.assertTrue(what)
                for r in refs.split(','):
                    self.assertEqual(self.P[r]['fp'], fp)
            self.assertEqual(len({r[3] for r in rows}), len(rows))                # one row for a catalog number

    def test_one_port_leaves_the_end_section_empty(self):
        F, saw = self.F, NET.C['main_len']
        one, three = [p['ref'] for p in F.fitted(1, self.P)], [p['ref'] for p in F.fitted(3, self.P)]
        gone = sorted(set(three) - set(one))
        self.assertTrue(all(self.P[r]['y'] > saw for r in gone))
        self.assertTrue(all(self.P[r]['y'] < saw for r in one))
        self.assertEqual(len(gone), 2 * 14)                                       # ports 2 and 3, 14 parts each
        for n in (2, 3):
            for ref in NET.PORT[n].values():
                self.assertIn(ref, gone)
        for ref in NET.PORT[1].values():
            self.assertIn(ref, one)

    def test_the_placement_file_puts_each_part_on_its_pads(self):
        F = self.F
        board = self.K.read(F.PCB)
        rows = {r[0]: r for r in F.cpl_rows(3, self.P)}
        self.assertEqual(F.CPL_HEAD, ['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
        poly = NET.outline_polygon()
        xs, ys = [q[0] for q in poly], [q[1] for q in poly]
        for ref, (_, x, y, layer, rot) in rows.items():
            self.assertTrue(x.endswith('mm') and y.endswith('mm'))
            x, y = float(x[:-2]), -float(y[:-2])                                  # the Gerbers' y runs up the page
            self.assertEqual(layer, 'Top')
            self.assertTrue(min(xs) < x < max(xs) and min(ys) < y < max(ys), ref)
            pads = [q for q in board['pads'] if q['ref'] == ref]
            if len(pads) == 2 and self.P[ref]['joints'] == 2:                                                    # a two-legged part: midway between its legs
                self.assertAlmostEqual(x, sum(q['x'] for q in pads) / 2, places=3)
                self.assertAlmostEqual(y, sum(q['y'] for q in pads) / 2, places=3)
            self.assertTrue(0 <= float(rot) < 360)
        # a surface-mount part's middle is its footprint's own origin
        for ref in ('U1', 'U2', 'Q1', 'Q4'):
            self.assertAlmostEqual(float(rows[ref][1][:-2]), board['places'][ref][0], places=3)
            self.assertAlmostEqual(-float(rows[ref][2][:-2]), board['places'][ref][1], places=3)
        # the assembler's turn is added to KiCad's angle for the surface-mount packages only
        self.assertEqual(float(rows['Q4'][4]), (self.P['Q4']['rot'] + 270) % 360)
        self.assertEqual(float(rows['U1'][4]), (self.P['U1']['rot'] + 180) % 360)
        self.assertEqual(float(rows['R1'][4]), self.P['R1']['rot'] % 360)

    def test_reading_footprints(self):
        import tempfile
        text = ('(kicad_pcb (footprint "Lib:R_V" (layer "F.Cu") (at 10 20 90) (property "Reference" "R1")'
                ' (pad "1" thru_hole circle (at 0 0 90) (size 1.6 1.8)) (pad "2" thru_hole circle (at 2.54 0 90) (size 1 1))'
                ' (pad "" np_thru_hole circle (at 9 9) (size 2 2)))'
                ' (footprint "SOT-23" (layer "B.Cu") (at 5 6) (property "Reference" "Q1")'
                ' (pad "1" smd rect (at -1 -0.95) (size 1 1)) (pad "2" smd rect (at -1 0.95) (size 1 1)) (pad "3" smd rect (at 1 0) (size 1 1)))'
                ' (footprint "MountingHole:M3" (layer "F.Cu") (at 3 3) (property "Reference" "H1") (pad "" np_thru_hole circle (at 0 0) (size 3 3))))')
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'b.kicad_pcb')
            with open(path, 'w') as f:
                f.write(text)
            p = self.F.footprints(path)
        self.assertEqual(p['R1'], dict(fp='R_V', rot=90.0, layer='F.Cu', joints=2, smd=False, x=10.0, y=p['R1']['y']))
        self.assertAlmostEqual(p['R1']['y'], 20 - 1.27)                           # turned a quarter: the second leg is up the screen
        self.assertEqual(p['Q1'], dict(fp='SOT-23', rot=0.0, layer='B.Cu', joints=3, smd=True, x=5.0, y=6.0))
        self.assertEqual(p['H1'], dict(fp='M3', rot=0.0, layer='F.Cu', joints=0, smd=False, x=3.0, y=3.0))

    def test_the_catalog(self):
        F = self.F
        self.assertEqual(F.catalog('1.0k'), F.catalog('1k'))
        self.assertEqual(F.catalog('RJ12 port 2 (Amphenol 87180-066LF)')[1], 'C599113')
        self.assertEqual(F.catalog('ESP32-C6 SuperMini socket (TX row)')[1], 'C2897373')
        with self.assertRaises(KeyError):
            F.catalog('a part nobody listed')
        codes = [c for _, c, _, _ in F.CATALOG.values()]
        self.assertEqual(len(codes), len(set(codes)))
        for what, code, alt, note in F.CATALOG.values():
            self.assertRegex(code, r'^C\d+$')
            self.assertRegex(alt, r'^(C\d+)?$')
            self.assertNotEqual(code, alt)
            if alt:
                self.assertIn('stand-in', note)
        self.assertEqual(F.as_csv(['a', 'b'], [['1,2', 'x']]), 'a,b\n"1,2",x\n')

    def test_the_stock_check(self):
        F = self.F
        asked = []

        def fetch(code):
            asked.append(code)
            return {'C15127': (3, 0.1), 'C2154032': None, 'C1741681': (0, 0.5), 'C479352': (600, 0.05)}.get(code, (10 ** 6, 0.01))
        rows, cost = F.stock(5, 3, fetch, self.P)
        by = {r[0]: r for r in rows}
        self.assertEqual(len(rows), len(F.bom_rows(3, self.P)))
        self.assertEqual(by['C15127'][2:], (30, 3, 0.1, '', None))                # six a board, five boards; no stand-in
        self.assertEqual(by['C2154032'][2:], (5, None, 0.0, '', None))            # a number the catalog does not know
        self.assertEqual(by['C1741681'][2:], (15, 0, 0.5, 'C479352', 600))        # short: its stand-in is asked too
        self.assertNotIn('C2798198', asked)                                       # in stock: the stand-in is not asked
        self.assertAlmostEqual(cost, round(sum(r[4] * r[2] / 5 for r in rows), 2))
        lines = F.stock_report(rows, cost, 5)
        self.assertEqual(len(lines), 4)
        self.assertTrue(any('need 30, has 3' in ln for ln in lines))
        self.assertTrue(any('no such number' in ln for ln in lines))
        self.assertTrue(any('stand-in C479352 has 600' in ln for ln in lines))
        self.assertIn('%d of %d kinds are in stock for 5 boards' % (len(rows) - 3, len(rows)), lines[-1])

    def test_writing(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            names = self.F.write(os.path.join(d, 'factory'))
            self.assertEqual(names, sorted(os.listdir(os.path.join(d, 'factory'))))
            self.assertEqual(self.text(os.path.join(d, 'factory', 'cpl-1-port.csv')), self.F.files(self.P)['cpl-1-port.csv'])


if __name__ == '__main__':
    unittest.main()
