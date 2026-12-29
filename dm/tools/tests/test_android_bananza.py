"""Donkey Kong Bananza's companion without its screen (BananzaSave.java): its JVM test, compiled and run with the JDK. Skipped without one."""
import shutil, subprocess, tempfile, unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Bananza(unittest.TestCase):
    def test_save(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-d', d, str(APP / 'main/java/dev/nxnative/android/BananzaSave.java'), str(APP / 'main/java/dev/nxnative/android/BananzaHint.java'),
                            str(APP / 'jvmtest/java/dev/nxnative/android/BananzaSaveJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.BananzaSaveJvmTest', str(APP / 'main/assets/companion/bananza.tsv')], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)


if __name__ == '__main__':
    unittest.main()
