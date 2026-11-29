#!/usr/bin/env python3
"""tools/mock_server.py:n ADC-piikkien testi (S5, katselmus 29.11.2026).

Mock ei ole bittitarkka engine_sim.h:n kanssa (pariteetti kuuluu S4:n
työkalulle), mutta mekanismi on sama: piikit omasta virrastaan, joten
piikkiajo eroaa piikittömästä vain piikkikohdissa ja tasan ±spike mV:n
verran, ja kohina- ja jitterivirta (self.rng) pysyy koskemattomana.
Rajat ovat mekanismia (amplitudi = spike), eivät uusia arvovalintoja.

Ajo:  python -m unittest discover -s tools -p "test_mock_spikes.py"
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import mock_server  # noqa: E402

SENSOR = {"v_zero_mv": 2700.0, "mv_per_kpa": 25.0}


def run(spike, rate, n=20000, seed=3, **extra):
    e = mock_server.Engine(seed, sensor_err=False)
    p = mock_server.default_sim()
    p.update({"noise": 4.0, "spike": spike, "spike_rate": rate})
    p.update(extra)
    e.configure(p)
    return [e.next(SENSOR, 0)[0] for _ in range(n)]


class MockSpikes(unittest.TestCase):
    def test_spikes_only_at_spike_samples(self):
        ref = run(0.0, 0.0)
        # 50/s: reilusti mitattua (1/s) tiheämpi, jotta molemmat etumerkit näkyvät.
        sp = run(90.0, 50.0)
        up = down = 0
        for a, b in zip(ref, sp):
            for c in range(mock_server.KCH):
                d = b[c] - a[c]
                if d == 0:
                    continue
                self.assertIn(d, (90, -90), "piikki ei ollut ±90 mV")
                if d > 0:
                    up += 1
                else:
                    down += 1
        # Odotus 50/s · 20 s · 3 kanavaa / 2 = 1500 kumpaankin suuntaan; > 0 todistaa reitin.
        self.assertGreater(up, 0)
        self.assertGreater(down, 0)

    def test_spikes_off_keep_stream(self):
        # spike = 0 millä tahansa taajuudella = sama virta kuin oletus.
        self.assertEqual(run(0.0, 0.0, n=5000), run(0.0, 1000.0, n=5000))
        self.assertEqual(run(0.0, 0.0, n=5000), run(1000.0, 0.0, n=5000))

    def test_spikes_on_fault_channels(self):
        # Kaikissa tiloissa (S5): SensorLow, HoseOff, SensorHigh.
        faults = {"fault1": 2, "fault2": 1, "fault3": 3}
        ref = run(0.0, 0.0, **faults)
        sp = run(90.0, 50.0, **faults)
        seen = [0] * mock_server.KCH
        for a, b in zip(ref, sp):
            for c in range(mock_server.KCH):
                if b[c] != a[c]:
                    seen[c] += 1
        for c in range(mock_server.KCH):
            self.assertGreater(seen[c], 0, "kanavalla %d ei piikkejä" % (c + 1))


if __name__ == "__main__":
    unittest.main()
