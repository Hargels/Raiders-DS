"""ELDEN RING's companion lists and sums (EldenLands.java, android/app/src/main): every step of the road names a land and a foe that exist, a land opens with its step, runes for a
level and smithing stones against numbers a player can check in the game. Skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class EldenLands(unittest.TestCase):
    def test_lists_and_sums(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-d', d, *(str(APP / f'main/java/dev/nxnative/android/Elden{n}.java') for n in ('Lands', 'Items', 'Flags', 'Guide', 'World', 'Book', 'State')), str(APP / 'jvmtest/java/dev/nxnative/android/EldenLandsJvmTest.java')], check=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.EldenLandsJvmTest', str(APP / 'main/assets/companion')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_file_forms(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-d', d, str(APP / 'main/java/dev/nxnative/android/EldenFiles.java'), str(APP / 'jvmtest/java/dev/nxnative/android/EldenFilesJvmTest.java')], check=True)
            r = subprocess.run(['java', '-Djava.awt.headless=true', '-cp', d, 'dev.nxnative.android.EldenFilesJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
