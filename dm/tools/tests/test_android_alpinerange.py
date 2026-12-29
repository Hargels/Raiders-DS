"""Alpine's range background (AlpineRange.java, android/app/src/main; BananaBackgroundView mode 4): each ridge spans its baseline to its peak height, the same on
every run, far ridges above near ones on average, the snow line between a ridge's peak and its baseline, the pines and stars on the screen. Skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'android/app/src/main/java/dev/nxnative/android/AlpineRange.java'
TEST = REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/AlpineRangeJvmTest.java'
BASE, AMP = [0.54, 0.66, 0.80], [0.20, 0.13, 0.07]


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Range(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='alpinerange_'))
        subprocess.run(['javac', '-d', str(cls.tmp / 'classes'), str(SRC), str(TEST)], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def java(self, *args):
        r = subprocess.run(['java', '-cp', str(self.tmp / 'classes'), 'dev.nxnative.android.AlpineRangeJvmTest', *map(str, args)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return [[float(x) for x in line.split()] for line in r.stdout.split('\n') if line.strip()]

    def test_ridges_span_base_to_peak(self):
        for i in range(3):
            h = [v[0] for v in self.java('ridge', i)]
            self.assertEqual(len(h), 65)
            self.assertAlmostEqual(max(h), BASE[i], places=4)
            self.assertAlmostEqual(min(h), BASE[i] - AMP[i], places=4)

    def test_aurora_stays_in_the_upper_sky(self):
        for t in (0, 13.5, 600):
            for j, lo, up in self.java('aurora', t):
                self.assertLess(up, lo)                # the upper edge above the lower
                self.assertGreater(up, 0.0)            # inside the screen
                self.assertLess(lo, 0.56)              # its foot behind the ridges (the far ridge's baseline is 0.54)
                self.assertGreater(up, 0.15)           # its top clear of the header and the first card
                self.assertGreater(lo - up, 0.06)      # a curtain, not a line

    def test_same_every_run(self):
        self.assertEqual(self.java('ridge', 1), self.java('ridge', 1))

    def test_far_ridges_higher(self):
        means = [sum(v[0] for v in self.java('ridge', i)) / 65 for i in range(3)]
        self.assertLess(means[0], means[1])
        self.assertLess(means[1], means[2])

    def test_pines_and_stars_on_screen(self):
        for x, size in self.java('pines', 30):
            self.assertTrue(0 <= x <= 1 and 0.6 <= size <= 1.2)
        for x, y, b in self.java('stars', 70):
            self.assertTrue(0 <= x <= 1 and 0 <= y <= 0.5 and 0.3 <= b <= 1)


    def flake(self, k, t):
        return self.java('flake', k, t)[0]

    def test_flakes_stay_on_screen_and_move_smoothly(self):
        # every flake inside the screen's band at any time, and between two frames (1/30 s) it moves a hair, except when it wraps from the bottom to the top
        for k in (0, 7, 63):
            prev = None
            for step in range(0, 900, 37):
                t = step / 30.0
                x, y, size, alpha = self.flake(k, t)
                self.assertTrue(0 <= x < 1 and -0.04 <= y < 1.04 and 0 <= size <= 1 and 0.55 <= alpha <= 1, (k, t, x, y, size, alpha))
            a, b = self.flake(k, 10.0), self.flake(k, 10.0 + 1 / 30)
            dx = min(abs(a[0] - b[0]), 1 - abs(a[0] - b[0]))
            self.assertLess(dx, 0.01)
            self.assertTrue(0 <= b[1] - a[1] < 0.01 or a[1] > 1.0, (a, b))

    def test_flakes_differ(self):
        self.assertNotEqual(self.flake(1, 0)[:2], self.flake(2, 0)[:2])

    def test_flake_count(self):
        self.assertEqual(self.java('count', 100, 100, 3), [[40]])
        self.assertEqual(self.java('count', 1080, 1920, 2.625), [[max(40, round(1080 / 2.625 * (1920 / 2.625) / 5000))]])
        self.assertEqual(self.java('count', 4000, 4000, 1), [[140]])


if __name__ == '__main__':
    unittest.main()
