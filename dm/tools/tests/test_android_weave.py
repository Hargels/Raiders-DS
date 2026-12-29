"""The companion of Fire Emblem: Fortune's Weave without its screen (WeaveTable, WeaveWords, WeaveState): its JVM test, compiled and run with the JDK. Skipped without one."""
import re, shutil, subprocess, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
APP = ROOT / 'android/app/src'
JAVA = APP / 'main/java/dev/nxnative/android'


class Weave(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_game(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', d, *(str(JAVA / f'Weave{n}.java') for n in ('Table', 'Words', 'State')), str(APP / 'jvmtest/java/dev/nxnative/android/WeaveJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.WeaveJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    def test_reads_only(self):   # the running game is never written, and no other build is read
        c = (ROOT / 'dm/host/android/few_companion.c').read_text()
        self.assertNotRegex(c, r'plat_mem_write|mprotect|pwrite')
        build = re.search(r'BUILD\[\] = "(\w{32})"', c).group(1)
        self.assertIn(f'main={build}', (ROOT / 'dm/games/04007EF01F8AE000/vk_prewarm.tsv').read_text())


if __name__ == '__main__':
    unittest.main()
