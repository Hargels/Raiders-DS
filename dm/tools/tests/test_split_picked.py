"""shader_split picked: a profile with a selected set whose shaders lie in an Unreal game's cooked packages has only the packages of the selected ones read, with the profile's own tables
as the result (Yoshi and the Mysterious Book on a phone: 463 packages of 3,818). A shader that is not where the map says, another build or another kind of source leaves it to the other scans.
No game files needed: a synthetic container, whose packages' shaders the test hands out."""
import collections
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(REPO / 'dm/gfx/tools'), str(REPO / 'dm/tools/tests')]
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '01007BB017812000'
import shader_split as ss
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had
import uepak
from test_split_targeted import BUILD, ps, vs
from test_uepak_iostore import chunk_id, container

KIND = next(k for k in range(1, 16) if k == getattr(uepak, 'IO_EXPORT_BUNDLE', 2))

class Picked(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory(); self.addCleanup(t.cleanup); self.tmp = Path(t.name); self.prof = self.tmp / 'prof'; self.prof.mkdir()
        self.ids = [chunk_id(n + 1, KIND) for n in range(4)]; container(self.tmp / 'rom', 'G/Paks/G.utoc', [(i, b'package') for i in self.ids])
        self.main = self.tmp / 'main'; self.main.write_bytes(b'NSO0' + bytes(0x3c) + BUILD + bytes(0x100 - 0x50)); self.read = []
        self.code = {i.hex(): [('vs', *vs(n)), ('ps', *ps(n))] for n, i in enumerate(self.ids)}
        rows = [(f'{st}_x.bin', str(n), {'vs': 'vertex', 'ps': 'pixel'}[st], ss.skey(c, k), f'/G/Paks/G.utoc#{m}#UE{n:x}') for m, l in self.code.items() for n, (st, c, k) in enumerate(l)]
        self.map = rows; (self.prof / 'shader_map.tsv').write_text('# a map\npackage\tindex\tstage\tdm_ctl_sha16\tsource\n' + ''.join('\t'.join(r) + '\n' for r in rows))
        for n in ('shader_facts.tsv', 'shader_pairs.tsv', 'pso_pairs.tsv'): (self.prof / n).write_text('# ' + n + '\n')
        self.keep = {rows[2][3], rows[3][3], rows[7][3]}   # the second package's two and the last one's pixel shader

    def run_it(self, builds=None):
        def packages(path, rel, chunks, out, key=None):
            t = uepak.Toc(path)
            for i in chunks:
                m = t.ids[i].hex(); self.read.append(m)
                for n, (st, c, k) in enumerate(self.code[m]): out.append((f'/{rel}#{m}#UE{n:x}', st, c, k))
        game = mock.Mock(); game.table = lambda n: str(self.prof / n); game.builds = lambda: builds or {'v0': {'main': BUILD.hex()}}
        self.out = self.tmp / 'out'; self.out.mkdir(exist_ok=True); names = ('shader_map.tsv', 'shader_facts.tsv', 'shader_pairs.tsv', 'pso_pairs.tsv'); ss._PAKS.clear()
        with mock.patch.multiple(ss, GAME=game, KEEP=self.keep, ue_io_shaders=packages): return ss.picked([str(self.tmp / 'rom')], [str(self.main)], str(self.out / 'pkg'), *[str(self.out / n) for n in names])

    def test_reads_only_their_packages_and_writes_the_profiles_tables(self):
        self.assertIsNone(self.run_it()); self.assertEqual(self.read, [self.ids[1].hex(), self.ids[3].hex()])
        for n in ('shader_map.tsv', 'shader_facts.tsv', 'shader_pairs.tsv', 'pso_pairs.tsv'): self.assertEqual((self.out / n).read_bytes(), (self.prof / n).read_bytes())
        self.assertEqual(set((self.out / 'pkg/selected.txt').read_text().split()), self.keep)
        want = collections.defaultdict(bytes)
        for (name, _, _, key, src) in self.map: st, c, k = self.code[src.split('#')[1]][int(src.rsplit('#UE', 1)[1], 16)]; want[name] += ss.package_record(c, k) if key in self.keep else ss.EMPTY_RECORD
        for n, b in want.items(): self.assertEqual((self.out / 'pkg' / n).read_bytes(), b, n)

    def test_left_to_the_other_scans(self):
        self.assertIn('build', self.run_it({'v0': {'main': '00' * 16}}))
        gone = self.code[self.ids[3].hex()].pop(); self.assertIn('not where the map names', self.run_it()); self.code[self.ids[3].hex()].append(gone)
        p = self.prof / 'shader_map.tsv'; p.write_text(p.read_text().replace(f'/G/Paks/G.utoc#{self.ids[1].hex()}#UE0', '/Shader/a.bnsh#BNSH@0')); self.assertIn('not in a cooked package', self.run_it())

if __name__ == '__main__': unittest.main()
