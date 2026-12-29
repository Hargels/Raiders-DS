"""A Prepare job's own texts stay short (JobText): its JVM test, compiled and run with the JDK. Skipped without one."""
import shutil, subprocess, tempfile, unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'


class JobText(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
    def test_cut(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-encoding', 'UTF-8', '-d', d, str(APP / 'main/java/dev/nxnative/android/JobText.java'), str(APP / 'jvmtest/java/dev/nxnative/android/JobTextJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.JobTextJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)


if __name__ == '__main__':
    unittest.main()
