"""Star Fox's companion without its screen (StarFoxLog.java): its JVM test, compiled and run with the JDK. Skipped without one."""
import shutil, subprocess, tempfile, unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class StarFox(unittest.TestCase):
    def test_log(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-d', d, str(APP / 'main/java/dev/nxnative/android/StarFoxLog.java'),
                            str(APP / 'main/java/dev/nxnative/android/StarFoxGoals.java'),
                            str(APP / 'jvmtest/java/dev/nxnative/android/StarFoxLogJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.StarFoxLogJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    def test_face(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-d', d, str(APP / 'main/java/dev/nxnative/android/FaceModel.java'),
                            str(APP / 'jvmtest/java/dev/nxnative/android/FaceModelJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.FaceModelJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)


if __name__ == '__main__':
    unittest.main()
