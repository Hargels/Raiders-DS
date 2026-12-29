"""Problem reports: what the app packs (Report.java, android/app/src/jvmtest ReportJvmTest) against the relay that takes it (ci/alpine/report-relay/worker.js, its test.mjs with a stand-in
for GitHub): the relay accepts the app's own report, the log in it is whole and carries none of the words it must not (the players' names, folders, a card's ID, mail and network
addresses, key-like lines); and the picture a game without one gets (ShotScore, SidePicture). Also that no address or token of the relay is in the repository but its public URL."""
import base64
import gzip
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'android/app/src/main/java/dev/nxnative/android'
RELAY = REPO / 'ci/alpine/report-relay'
LOG = ('[nxlaunch] build Alpine test\n[nxlaunch] env DM_USERS=ab12:Zelma\n[nxlaunch] env DM_ROMFS=/storage/emulated/0/My stuff/Games/A game.nup:update/1/romfs\n'
       'header_key = 00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\n[pad] 0A:1B:2C:3D:4E:5F\n[nxlaunch] [mark] 1 at 22:48:17: the player marked this moment\nend\n')


class Report(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not (shutil.which('javac') and shutil.which('java')): raise unittest.SkipTest('no JDK')
        cls.dir = Path(tempfile.mkdtemp(prefix='report_'))
        subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', str(cls.dir / 'classes'), *(str(SRC / f'{c}.java') for c in ('Report', 'LogDigest', 'Words', 'ExitNotice', 'ShotScore', 'SidePicture')),
                        str(REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/ReportJvmTest.java')], check=True, capture_output=True, text=True)

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.dir, ignore_errors=True)

    def java(self, *a):
        r = subprocess.run(['java', '-cp', str(self.dir / 'classes'), 'dev.nxnative.android.ReportJvmTest', *map(str, a)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.strip()

    def test_checks(self): self.assertTrue(self.java('checks', self.dir).startswith('ok '))

    def test_the_relay_takes_what_the_app_packs(self):
        log, out, pic = self.dir / '0400486024DEC000-20261224-224500.log', self.dir / 'r.json', self.dir / 'p.jpg'
        log.write_text(LOG)
        pic.write_bytes(b'\xff\xd8\xff\xe0' + bytes(500))
        number = self.java('pack', log, out, pic)
        self.assertRegex(number, r'^[2-9A-HJKMNP-TV-Z]{4}-[2-9A-HJKMNP-TV-Z]{4}$')
        r = json.loads(out.read_text(encoding='utf-8'))
        self.assertEqual((r['v'], r['id'], r['game'], len(r['pictures'])), (1, number, 'Pok\u00e9mon \U0001f600 "x\\y"', 1))
        self.assertEqual(r['note'], 'mist\nat the gate, mail (mail)')
        text = gzip.decompress(base64.b64decode(r['gz'])).decode()
        self.assertIn('[mark] 1 at 22:48:17', text)
        self.assertEqual(len(text.split('\n')), len(LOG.split('\n')))
        for word in ('Zelma', 'My stuff', '0A:1B', '00112233', 'example.com'): self.assertNotIn(word, out.read_text() + text)
        if shutil.which('node'):
            n = subprocess.run(['node', str(RELAY / 'test.mjs'), str(out)], capture_output=True, text=True)
            self.assertEqual(n.returncode, 0, n.stdout + n.stderr)
            self.assertIn('ok relay', n.stdout)

    def test_the_words_agree(self):
        app = re.search(r'KINDS = \{([^}]*)\}', (SRC / 'Report.java').read_text()).group(1)
        relay = re.search(r'const KINDS = \{([^}]*)\}', (RELAY / 'worker.js').read_text()).group(1)
        self.assertEqual(re.findall(r'"(\w+)"', app), re.findall(r'(\w+):', relay))

    def test_no_secret_in_the_repository(self):
        for f in RELAY.iterdir(): self.assertNotRegex(f.read_text(), r'gh[pousr]_[A-Za-z0-9]{20}|github_pat_[A-Za-z0-9]')
        url = RELAY / 'url.txt'
        if url.is_file(): self.assertRegex(url.read_text().strip(), r'^https://[a-z0-9.-]+/?$')


if __name__ == '__main__': unittest.main()
