"""The release notes Settings › About › What's new shows (res/raw/release_notes.txt, Markdown, styled by ReleaseNotes and Updater.styled; Alpine's in
src/variant-alpine): the main set's file is empty (no row), and Alpine's first heading is the version the next build makes (2.0.<APK_CODE>,
.github/workflows/thor-build.yml), so a build never ships the last build's notes as its own."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
APP = REPO / 'android/app/src'
ALPINE = APP / 'variant-alpine/res/raw/release_notes.txt'
WORKFLOW = REPO / '.github/workflows/thor-build.yml'


class Notes(unittest.TestCase):
    def test_main_set_has_none(self):
        self.assertEqual((APP / 'main/res/raw/release_notes.txt').read_text(encoding='utf-8').strip(), '')

    def test_alpine_newest_is_this_build(self):
        code = re.search(r'^\s*APK_CODE:\s*"(\d+)"', WORKFLOW.read_text(encoding='utf-8'), re.M).group(1)
        lines = [line for line in ALPINE.read_text(encoding='utf-8').split('\n') if line.strip()]
        self.assertEqual(lines[0], '## 2.0.' + code, 'add the notes of build ' + code + ' at the top of ' + str(ALPINE.relative_to(REPO)))
        self.assertTrue(lines[1].startswith('- '))

    def test_public_copy_names_no_game(self):
        # The notes ship in every public APK and TESTERS.md in every public tester bundle: they say "the game" and describe places
        # generically (the town, the open field), never a title, its publisher or its place and character names. Switch names in
        # backticks (DM_OOT_*) are code and stay.
        names = re.compile(r"Ocarina|Zelda|Nintendo|Switch 2|\bOoT\b|Castle Town|Hyrule|Kakariko|Kokiri|Zora|Gerudo|Lon Lon|Ganon|Epona|Link's|\bLink\b")
        for f in (ALPINE, REPO / 'ci/alpine/TESTERS.md'):
            text = re.sub(r'`[^`\n]*`', '', f.read_text(encoding='utf-8'))
            found = sorted({m.group(0) for m in names.finditer(text)})
            self.assertEqual(found, [], str(f.relative_to(REPO)) + ' names ' + ', '.join(found) + ': describe it generically')


if __name__ == '__main__':
    unittest.main()
