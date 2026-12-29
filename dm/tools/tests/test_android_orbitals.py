"""Orbitals' companion without its screen (OrbitalsStory): its JVM test, compiled and run with the JDK. Skipped without one."""
import shutil, subprocess, tempfile, unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'


class Orbitals(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_story(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', d, str(APP / 'main/java/dev/nxnative/android/OrbitalsStory.java'), str(APP / 'jvmtest/java/dev/nxnative/android/OrbitalsJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.OrbitalsJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_one_controller(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', d, str(APP / 'main/java/dev/nxnative/android/SoloPads.java'), str(APP / 'jvmtest/java/dev/nxnative/android/SoloPadsJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.SoloPadsJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_partner(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', d, str(APP / 'main/java/dev/nxnative/android/SoloPads.java'), str(APP / 'main/java/dev/nxnative/android/OrbitalsPartner.java'), str(APP / 'main/java/dev/nxnative/android/OrbitalsWays.java'), str(APP / 'main/java/dev/nxnative/android/OrbitalsSky.java'), str(APP / 'main/java/dev/nxnative/android/OrbitalsGunner.java'), str(APP / 'jvmtest/java/dev/nxnative/android/OrbitalsPartnerJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.OrbitalsPartnerJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)


if __name__ == '__main__':
    unittest.main()
