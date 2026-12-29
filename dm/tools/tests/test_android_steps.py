"""Settings changed on their own row (Steps.java, SeasonDays.java, android/app/src/jvmtest StepsJvmTest), and that the rows meant to have arrows do (Ui.Setting.steps): a choice whose list is
only reached through a dialog is the exception and named here."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'android/app/src/main/java/dev/nxnative/android'


class Steps(unittest.TestCase):
    def test_jvm(self):
        if not (shutil.which('javac') and shutil.which('java')): self.skipTest('no JDK')
        with tempfile.TemporaryDirectory(prefix='steps_') as d:
            subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(SRC / 'Steps.java'), str(SRC / 'SeasonDays.java'), str(REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/StepsJvmTest.java')], check=True, capture_output=True, text=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.StepsJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertTrue(r.stdout.startswith('ok '))

    def test_choices_are_on_their_rows(self):
        s = (SRC / 'GameSettings.java').read_text(encoding='utf-8')
        for call in ('look', 'presets', 'upscaler', 'dlssMode', 'display', 'cap', 'drs', 'aspect', 'xbox', 'motionSens'):
            row = s[s.index(f'v -> {call}(a, g, again)'):]
            self.assertLess(row.index('.steps(a)'), row.find('.chevron(a)') if '.chevron(a)' in row else len(row), call)
        m = (SRC / 'MainActivity.java').read_text(encoding='utf-8')
        self.assertGreaterEqual(len(re.findall(r'\.steps\(this\)', m)), 15)
        # an action that is only asked for its choices must not show or change anything: every list goes through PadFocus.Builder, StepSlider or DrsSlider
        self.assertNotIn('new AlertDialog.Builder', s)


if __name__ == '__main__': unittest.main()
