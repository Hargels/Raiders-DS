"""Ocarina's companion with the game's own look (OotArt.java, OotMaps.java): where a dungeon's floors are looked for (android/app/src/jvmtest OotMapsJvmTest), that every picture the companion
asks for by name is one that is read out, and that none of them is in the app."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'android/app/src/main/java/dev/nxnative/android'


class OotLook(unittest.TestCase):
    def test_jvm(self):
        if not (shutil.which('javac') and shutil.which('java')): self.skipTest('no JDK')
        with tempfile.TemporaryDirectory(prefix='oot_') as d:
            subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', d, str(SRC / 'OotMaps.java'), str(REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/OotMapsJvmTest.java')], check=True, capture_output=True, text=True)
            r = subprocess.run(['java', '-cp', d, 'dev.nxnative.android.OotMapsJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertTrue(r.stdout.startswith('ok '))

    def test_names(self):
        art = (SRC / 'OotArt.java').read_text(encoding='utf-8')
        want = set(re.findall(r'\{"([A-Za-z0-9_]+)", \d+\}', art[art.index('WANT = {'):art.index('PAPER = {')]))
        self.assertLessEqual(len(want) + 4, 128)   # bntx_pics.h BNTX_PICS
        used = set(re.findall(r'return (?:done \? )?"(MapIcon\w+)"', art)) | set(re.findall(r': "(MapIcon\w+)"', art))
        view = (SRC / 'CompanionView.java').read_text(encoding='utf-8')
        used |= {n for n in re.findall(r'"([A-Za-z]+(?:_[A-Za-z0-9]+)*_(?:\d\d|05)(?:_ASTC4x4)?)"', view) if not n.startswith('sk_')}
        used |= {f'OcarinaMelodyIcon_{i:02d}' for i in range(13)} | {f'OcarinaButton{k}_00' for k in 'ALRXY'} | {f'CollectHeartPiece_0{i}' for i in range(4)}
        used = {n for n in used if re.match(r'(MapIcon|Btn|Num|Menu|Message|System|Ocarina|Heart|Collect|Nt_|Mp|HUD|LocalMap|Location|MapFovy)', n)}
        self.assertEqual(used - want, set())
        self.assertIn('MapIconCollectSkullSignCheck_00', used)

    def test_nothing_of_the_game_in_the_app(self):
        for f in (REPO / 'android/app/src').rglob('*'):
            if f.suffix.lower() in ('.png', '.webp', '.jpg', '.otf', '.ttf', '.bntx', '.astc'):
                self.assertIsNone(re.search(r'zelda|ocarina|hyrule|clarimo|mapicon|heart', f.name, re.I), f)


if __name__ == '__main__': unittest.main()
