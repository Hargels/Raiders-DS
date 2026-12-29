"""Nup.blank on the JVM: the check that names a .nup copy with a blank stretch before its game starts (NupHealth). A small .nup of .zs files made here with nup.py's writer:
whole, with one blank file (a dump's own flaw: fine), and with a run of blank files (a cut copy: named)."""
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_nup as fx   # its fixture dump and writer; first, it sets the path of nup
import nup
import test_android_gamelist as gl   # its stub BuildConfig

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'android/app/src/main/java/dev/nxnative/android'
MAIN = '''package dev.nxnative.android;
public class Blank { public static void main(String[] a) throws Exception { for (String p : a) System.out.println(Nup.open(new java.io.File(p)).blank(() -> false)); } }
'''


@unittest.skipUnless(shutil.which('javac') and shutil.which('java') and fx.have_zstd(), 'no JDK or zstd')
class NupBlank(unittest.TestCase):
    def test_blank_stretch(self):
        with tempfile.TemporaryDirectory(prefix='blank_') as td:
            td = Path(td)
            fx.dump(td / 'src')
            rom = next(p for p in sorted((td / 'src').rglob('romfs')) if p.is_dir())
            (rom / 'Tex').mkdir()
            for i in range(40):
                (rom / 'Tex' / f'T{i:02}.bntx.zs').write_bytes(b'\x28\xb5\x2f\xfd' + random.Random(i).randbytes(60000))
            for i in range(6):   # large ones: two neighbours are enough
                (rom / 'Tex' / f'U{i}.bntx.zs').write_bytes(b'\x28\xb5\x2f\xfd' + random.Random(99 + i).randbytes(700000))
            fx.write_nup(td / 'src', td / 'whole.nup')
            good, n = (td / 'whole.nup').read_bytes(), nup.open_nup(td / 'whole.nup')
            sel = None
            for s in ('base/romfs', f'update/{fx.VER}/romfs'):
                try: n.node(s + '/Tex/T00.bntx.zs'); sel = s
                except Exception: pass
            self.assertIsNotNone(sel)
            at = [n.record(n.node(f'{sel}/Tex/T{i:02}.bntx.zs'))[1:3] for i in range(40)]
            at += [n.record(n.node(f'{sel}/Tex/U{i}.bntx.zs'))[1:3] for i in range(6)]
            for name, which in (('one', [20]), ('run', range(10, 30)), ('onebig', [42]), ('big', [42, 43])):
                d = bytearray(good)
                for i in which: d[at[i][0]:at[i][0] + at[i][1]] = bytes(at[i][1])
                (td / f'{name}.nup').write_bytes(d)
            (td / 'Blank.java').write_text(MAIN)
            (td / 'BuildConfig.java').write_text(gl.STUB)
            r = subprocess.run(['javac', '-Xlint:all,-try', '-Werror', '-d', str(td / 'c'), str(td / 'Blank.java'), str(td / 'BuildConfig.java'),
                                *(str(SRC / f'{c}.java') for c in ('BuildCheck', 'DumpLayout', 'RomfsCheck', 'GameList', 'Frontend', 'Nup', 'Nsp', 'Nacp', 'Zstd', 'Pack', 'Profile', 'ShaderLibs', 'Words'))],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = subprocess.run(['java', '-cp', str(td / 'c'), 'dev.nxnative.android.Blank', *(str(td / f'{x}.nup') for x in ('whole', 'one', 'run', 'onebig', 'big'))], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            whole, one, run, onebig, big = r.stdout.split('\n')[:5]
            self.assertEqual((whole, one, onebig), ('null',) * 3)
            self.assertRegex(big, r'^2 files around byte \d+$')
            self.assertRegex(run, r'^20 files around byte \d+$')


if __name__ == '__main__':
    unittest.main()
