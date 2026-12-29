"""The companion of Splatoon Raiders without its screen (RaidersTable, RaidersWords): its JVM test on made-up files, compiled and run with the JDK. Skipped without one."""
import re, shutil, subprocess, tempfile, unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'
JAVA = APP / 'main/java/dev/nxnative/android'


class Raiders(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_files(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', d, *(str(JAVA / f'{n}.java') for n in ('RaidersTable', 'RaidersWords', 'RaidersState', 'WeaveTable', 'WeaveWords')), str(APP / 'jvmtest/java/dev/nxnative/android/RaidersJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.RaidersJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    def test_reads_only(self):   # the running game is never written, and no other build is read
        c = (APP.parents[2] / 'dm/host/android/spl_companion.c').read_text()
        self.assertNotRegex(c, r'plat_mem_write|mprotect|pwrite')
        build = re.search(r'BUILD\[\] = "(\w{32})"', c).group(1)
        self.assertIn(build[:16], (APP.parents[2] / 'dm/games/0400380020056000/README.md').read_text())


if __name__ == '__main__':
    unittest.main()
