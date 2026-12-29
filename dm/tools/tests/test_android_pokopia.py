"""Pokemon Pokopia's companion without its screen (PokopiaFiles, PokopiaArt, PokopiaState): its JVM test, compiled and run with the JDK. Skipped without one."""
import shutil, subprocess, tempfile, unittest
from pathlib import Path

APP = Path(__file__).resolve().parents[3] / 'android/app/src'
JAVA = APP / 'main/java/dev/nxnative/android'


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Pokopia(unittest.TestCase):
    def test_game(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(['javac', '-nowarn', '-d', d, *(str(JAVA / f'Pokopia{n}.java') for n in ('Files', 'Art', 'State')), str(APP / 'jvmtest/java/dev/nxnative/android/PokopiaJvmTest.java')], check=True, capture_output=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.PokopiaJvmTest'], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    def test_list(self):   # the list of pictures holds numbers and sprite names, nothing else of the game's
        pals = looks = 0
        for line in (APP / 'main/assets/companion/pokopia.tsv').read_text().splitlines():
            if line.startswith('#'):
                continue
            f = line.split('\t')
            if f[0] == 'p':
                pals += len(f) - 1
                continue
            if f[0] in 'ug':   # a piece of its menus, a letter file
                self.assertRegex('\t'.join(f[1:]), r'^\w+\t[0-9A-F]{6,8}\t[0-9A-F]{8}\t\w+$' if f[0] == 'u' else r'^\w+\t[0-9A-F]{8}$')
                looks += 1
                continue
            self.assertIn(f[0], 'if')
            self.assertRegex('\t'.join(f[1:]), r'^\d+\t[0-9A-F]{8}\t[0-9A-F]{8}(\t(item|icon)_\w+)?$')
        self.assertEqual((pals, looks), (1050, 27))


if __name__ == '__main__':
    unittest.main()
