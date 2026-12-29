"""The Vulkan library's fine_hint_helpers (vk_android_spv.py): the translator's raw load helper takes the pool table's fine hints (word 7 of entry (128 KiB chunk &
8191), vka_gmem.h vka_gmem_fine_hints) before its 2 MiB chunk's hint and its 13-step search.

The helper is the translator's shape (test_vk_gmem_helpers.FIND_NEW: the entry chosen last, the 2 MiB hint on its tag alone, the search, the end check, the access
through a physical pointer), after promote_locals and loop_pool_search as vk_android_build.py runs them. A small SPIR-V interpreter (test_vk_gmem_helpers.run_helper)
runs it before and after the pass over a table of 300 pools for addresses at a pool's start, middle and end, past its end, in no pool, in a 2 MiB chunk a pool covers
only partly (no 2 MiB hint), and with the fine hints right, absent, colliding (another pool's entry) and garbage: every word read is the same, and an address whose
fine hint is right takes fewer table reads than the search."""
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[0] / 'tools'))
sys.path.insert(0, str(HERE))
import vk_android_spv as spv  # noqa: E402
from test_vk_gmem_helpers import ADDR, FIND_NEW, HEAD, pool_table, run_helper, word_at  # noqa: E402

SHADER = HEAD.replace('uint g_last = 0u;\n', '') + f'''
uint gload(uint lo, uint hi)
{{
    uint g_last = 0u;   // (a local: the interpreter reads only the table and physical memory)
{FIND_NEW.replace('@RET@', ' 0u')}
{ADDR}
        return Word(packUint2x32(uvec2(hl, hh))).v;
}}

void main()
{{
    uint i = gl_GlobalInvocationID.x;
    io.w[i] = gload(io.w[i * 2], io.w[i * 2 + 1]);
}}
'''.replace('#version 450\n', '#version 450\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require\n', 1)


class Counted(list):
    def __init__(self, w): super().__init__(w); self.n = 0
    def __getitem__(self, i): self.n += 1; return list.__getitem__(self, i)


class GmemFine(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            (d / 's.comp').write_text(SHADER)
            r = subprocess.run(['glslangValidator', '-V', '--target-env', 'vulkan1.2', str(d / 's.comp'), '-o', str(d / 's.spv')], capture_output=True, text=True)
            assert r.returncode == 0, r.stdout + r.stderr
            m = spv.Module((d / 's.spv').read_bytes())
            spv.promote_locals(m); spv.loop_pool_search(m)
            cls.before = spv.Module(m.data())
            tables = {v['id'] for v in m.resources() if v['binding'] == 0}
            cls.n = spv.fine_hint_helpers(m, tables)
            cls.again = spv.fine_hint_helpers(spv.Module(m.data()), tables)
            (d / 'r.spv').write_bytes(m.data())
            cls.val = subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(d / 'r.spv')], capture_output=True, text=True)
            cls.after = spv.Module(m.data())

    def test_found_and_valid(self):
        self.assertEqual(self.n, 1, 'the helper\'s one hint load')
        self.assertEqual(self.again, 0, 'a helper that reads the fine hints is left alone')
        self.assertEqual(self.val.returncode, 0, self.val.stdout + self.val.stderr)

    def addrs(self, pools):
        a = [0, 0x0f_ffff_fff0, pools[-1][1] + 0x100, 0x7_0000_0000]
        for p in (1, 2, 63, 64, 65, 128, 200, 255, 299, 300):
            s_, e_, _ = pools[p - 1]
            a += [s_, s_ + 4, (s_ + e_) // 2 & ~3, e_ - 4, e_, e_ + 0x1000, s_ + 0x1_0000, e_ - 0x2_0000]
        return a

    def check(self, table, pools, sink, why):
        fewer = 0
        for a in self.addrs(pools):
            want = next((word_at(a + dl) for s_, e_, dl in pools if s_ <= a < e_), None)
            t0, t1 = Counted(table), Counted(table)
            got = run_helper(self.before, t0, a & 0xffffffff, a >> 32), run_helper(self.after, t1, a & 0xffffffff, a >> 32)
            self.assertEqual(got[1], got[0], f'{why}: address {a:#x}, the helper as before')
            if want is not None: self.assertEqual(got[1], want, f'{why}: address {a:#x}')
            if t1.n < t0.n: fewer += 1
        return fewer

    def test_right_hints(self):
        table, pools, sink = pool_table(300)
        self.assertGreater(self.check(table, pools, sink, 'fine hints'), 20, 'addresses found through the fine hint take fewer table reads')

    def test_second_way(self):
        """the right entry in bits 13-25 behind another pool's in bits 0-12 (small pools sharing a 128 KiB chunk, or a collision)"""
        table, pools, sink = pool_table(300)
        for e in range(1, 8192):
            a = table[e * 8 + 7] & 8191
            if a: table[e * 8 + 7] = (a % 299 + 1) | a << 13
        self.assertGreater(self.check(table, pools, sink, 'the right entry second'), 20, 'found through the second entry too')

    def test_no_hints(self):
        table, pools, sink = pool_table(300, fine=False)
        self.assertEqual(self.check(table, pools, sink, 'no fine hints'), 0)

    def test_wrong_hints(self):
        table, pools, sink = pool_table(300)
        rnd = random.Random(7)
        for e in range(1, 8192):
            r = rnd.random()
            if r < 0.15: table[e * 8 + 7] = rnd.randrange(1, 300)          # another pool's entry (a collision)
            elif r < 0.3: table[e * 8 + 7] = rnd.randrange(1, 300) | rnd.randrange(1, 300) << 13   # two other pools
            elif r < 0.4: table[e * 8 + 7] = rnd.getrandbits(32)          # garbage (stale): the entry index is its low 13 bits
        table[7] = sink >> 32
        self.check(table, pools, sink, 'colliding and garbage fine hints')


if __name__ == '__main__':
    unittest.main()
