#!/usr/bin/env python3
"""Unit tests for the WP1 evaluation scripts (no network).  python3 eval/test_eval.py"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import encounters as enc  # noqa: E402
import score_ra  # noqa: E402


def point(lat, lon, alt, gs, trk, vr=0.0, t=0.0):
    return {"t": t, "ground": False, "lat": lat, "lon": lon, "alt": alt, "gs": gs, "trk": trk, "vr": vr}


class TaThresholds(unittest.TestCase):
    def test_head_on_level_inside_tau(self):
        # 2 nm apart, closing at 400 kt -> 18 s to go, SL3 (1500 ft) tau 25 s
        own = point(38.0, -77.0, 1500, 200, 90)
        other = point(38.0, -77.0 + 2 / (60 * 0.7880108), 1500, 200, 270)
        ta, r, rz, tau = score_ra.ta_test(own, other, 0.0)
        self.assertTrue(ta)
        self.assertAlmostEqual(r, 2.0, delta=0.01)
        self.assertLess(tau, 25)

    def test_head_on_level_outside_tau(self):
        own = point(38.0, -77.0, 1500, 200, 90)
        other = point(38.0, -77.0 + 4 / (60 * 0.7880108), 1500, 200, 270)  # 36 s to go
        self.assertFalse(score_ra.ta_test(own, other, 0.0)[0])

    def test_diverging_outside_dmod(self):
        own = point(38.0, -77.0, 1500, 200, 270)
        other = point(38.0, -77.0 + 1 / (60 * 0.7880108), 1500, 200, 90)
        self.assertFalse(score_ra.ta_test(own, other, 0.0)[0])

    def test_inside_dmod_always_range_ok(self):
        own = point(38.0, -77.0, 800, 100, 0)
        other = point(38.0 + 0.2 / 60, -77.0, 900, 100, 0)  # 0.2 nm, same track, SL2 DMOD 0.30
        self.assertTrue(score_ra.ta_test(own, other, 0.0)[0])

    def test_vertical_separation_blocks(self):
        own = point(38.0, -77.0, 3000, 200, 90)
        other = point(38.0, -77.0 + 1.5 / (60 * 0.7880108), 5000, 200, 270)  # 2000 ft above, level
        self.assertFalse(score_ra.ta_test(own, other, 0.0)[0])

    def test_vertical_closure_within_tau(self):
        # 1000 ft apart closing at 3000 fpm -> 20 s vertical tau, range already within DMOD
        own = point(38.0, -77.0, 3000, 150, 0, vr=1500)
        other = point(38.0 + 0.3 / 60, -77.0, 4000, 150, 0, vr=-1500)
        self.assertTrue(score_ra.ta_test(own, other, 0.0)[0])

    def test_sensitivity_level_table_is_ordered(self):
        bounds = [row[0] for row in score_ra.TA_TABLE]
        self.assertEqual(bounds, sorted(bounds))
        self.assertEqual(score_ra.TA_TABLE[0][2:4], (20, 0.30))  # SL2 per FAA TCAS II v7.1 Table 2


class AlertLogScoring(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.replays = os.path.join(self.dir, "replay")
        self.alerts = os.path.join(self.dir, "alerts")
        os.makedirs(self.replays)
        os.makedirs(self.alerts)
        for eid, ra in (("e1", 1000.0 + 240.0), ("e2", 1000.0 + 240.0), ("e3", 1000.0 + 240.0)):
            with open(os.path.join(self.replays, eid + ".avr"), "w") as f:
                f.write("# wingtip-replay 1\n# t0_unix 1000.000\n# ra_unix %.3f\n@000000000000%s;\n" % (ra, "0" * 28))
        logs = {
            "e1": "noise line\nTA 100.0 aaaaaa bbbbbb 3 0 30\nCLR 110.0 aaaaaa bbbbbb\n"
                  "TA 220.5 aaaaaa bbbbbb 1.2 +300 24.0\nCLR 250.0 aaaaaa bbbbbb\n",
            "e2": "TA 245.0 aaaaaa bbbbbb 0.5 -100 3.0\nTA 100.0 aaaaaa cccccc 3 0 40\n",
        }
        for eid, text in logs.items():
            with open(os.path.join(self.alerts, eid + ".alerts"), "w") as f:
                f.write(text)
        self.pairs = {"encounters": [
            {"id": e, "status": "replayable", "ownship": "aaaaaa", "intruder": "bbbbbb"} for e in ("e1", "e2", "e3")
        ] + [{"id": "x", "status": "ownship_ground"}]}

    def test_lead_times(self):
        summary, rows = score_ra.score(self.pairs, self.alerts, self.replays)
        by = {r["id"]: r for r in rows}
        self.assertEqual(by["e1"]["result"], "ta_before_event")
        self.assertAlmostEqual(by["e1"]["lead_s"], 19.5)  # the episode in force, not the one at 100 s
        self.assertAlmostEqual(by["e1"]["first_ta_lead_s"], 140.0)
        self.assertTrue(by["e1"]["ta_showing_at_event"])
        self.assertEqual(by["e2"]["result"], "ta_after_event")  # the TA for another intruder does not count
        self.assertAlmostEqual(by["e2"]["lead_s"], -5.0)
        self.assertEqual(by["e3"]["result"], "not_run")
        self.assertEqual(summary["encounters_scored"], 2)
        self.assertEqual(summary["ta_before_event"], 1)
        self.assertEqual(summary["lead_s_median"], 19.5)


class AcasGrouping(unittest.TestCase):
    def test_both_way_reports_merge_and_gaps_split(self):
        rows = [
            {"t": 0.0, "own": "aaaaaa", "threat": "bbbbbb"},
            {"t": 5.0, "own": "bbbbbb", "threat": "aaaaaa"},
            {"t": 1000.0, "own": "aaaaaa", "threat": "bbbbbb"},
            {"t": 2.0, "own": "aaaaaa", "threat": "cccccc"},
        ]
        groups = enc.group_encounters(rows)
        self.assertEqual(len(groups), 3)
        self.assertEqual(len(groups[0][1]), 2)  # the two-way pair at t=0..5
        self.assertEqual(groups[-1][1][0]["t"], 1000.0)

    def test_state_at_interpolates_and_respects_gaps(self):
        pts = [{"t": 0.0, "lat": 0.0, "lon": 0.0, "alt": 1000, "source": "adsb_icao"},
               {"t": 10.0, "lat": 1.0, "lon": 2.0, "alt": 2000, "source": "adsb_icao"},
               {"t": 100.0, "lat": 5.0, "lon": 5.0, "alt": "ground", "source": "adsb_icao"}]
        s = enc.state_at(pts, 5.0)
        self.assertAlmostEqual(s["lat"], 0.5)
        self.assertAlmostEqual(s["alt"], 1500)
        self.assertIsNone(enc.state_at(pts, 50.0))
        self.assertTrue(enc.state_at(pts, 99.0)["ground"])


if __name__ == "__main__":
    unittest.main(verbosity=1)
