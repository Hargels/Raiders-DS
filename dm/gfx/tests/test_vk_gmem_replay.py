"""The Vulkan library's replay_raw_loads (vk_android_spv.py): a straight-line vertex shader's raw loads read through kept pool entries, main's body run again on a miss.

The shader is a vertex shader with the translator's raw load helpers (test_vk_gmem_helpers.py), after promote_locals, loop_pool_search and cache_raw_loads as
vk_android_build.py runs them: a run of four words at one base (one cache_raw_loads call), the translator's 128-bit helper at another base (a uvec4 physical
pointer, word 0 returned and words 1-3 stored to a Private array, as the translator emits it; GLSL's buffer_reference needs a block, so the test rewrites its
access to the translator's form), single words at a third base and after the run, and the 128-bit helper again at the run's base. Every value goes to an output.

The interpreter of test_vk_gmem_cache.py runs main before and after over a table of 300 pools, for bases at a pool's start, middle and end, runs that leave
their pool after 1, 2 or 3 words (the rest in no pool, or in the next pool when two pools touch), addresses in no pool (0, the sink, past every pool), a chunk
a pool covers only partly (no hint: the search), and the three bases in one, two or three pools: every output is the same whenever a vertex reads at most
GMEM_REPLAY_SLOTS pools and GMEM_REPLAY_GAPS stretches in no pool (the bound the pass keeps exact). Shaders the pass must leave alone (a branch in main, a
Private variable read before main writes it, a compute shader) come back unchanged. With a seed buffer (build 425) a vertex run again starts with the pools its
first run wrote to its row and runs the body once, and rows of garbage entries change no output."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[0] / 'tools'))
sys.path.insert(0, str(HERE))
import vk_android_spv as spv  # noqa: E402
from test_vk_gmem_helpers import ADDR, FIND_NEW, pool_table  # noqa: E402
from test_vk_gmem_cache import SHADER as COMPUTE_SHADER, run  # noqa: E402

SHADER = '''#version 450
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
layout(set = 0, binding = 0, std430) readonly buffer Map { uint w[]; } map;
layout(set = 0, binding = 2, std430) readonly buffer Io { uint w[]; } io;
layout(buffer_reference, std430, buffer_reference_align = 4) buffer Word { uint v; };
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Quad { uvec4 v; };
layout(location = 0) flat out uvec4 o0;
layout(location = 1) flat out uvec4 o1;
layout(location = 2) flat out uvec4 o2;
layout(location = 3) flat out uvec4 o3;
uint g_last = 0u;
uint g_w[3];
@DECL@

uint gload(uint lo, uint hi)
{
@LOAD@
@ADDR@
        return Word(packUint2x32(uvec2(hl, hh))).v;
}

uint gload4(uint lo, uint hi)
{
@LOAD4@
@ADDR@
        uvec4 q = Quad(packUint2x32(uvec2(hl, hh))).v;
        g_w[0] = q.y; g_w[1] = q.z; g_w[2] = q.w;
        return q.x;
}

void main()
{
    uint lo = io.w[0], hi = io.w[1];
    uint lo1 = lo + 4u, hi1 = hi + uint(lo1 < lo);
    uint lo2 = lo + 8u, hi2 = hi + uint(lo2 < lo);
    uint lo3 = lo + 12u, hi3 = hi + uint(lo3 < lo);
    uint a0 = gload(lo, hi), a1 = gload(lo1, hi1), a2 = gload(lo2, hi2), a3 = gload(lo3, hi3);
    uint blo = io.w[2], bhi = io.w[3];
    uint b0 = gload4(blo, bhi);
    uvec3 bw = uvec3(g_w[0], g_w[1], g_w[2]);
    uint clo = io.w[4], chi = io.w[5];
    uint c0 = gload(clo, chi);
    uint lo4 = lo + 16u, hi4 = hi + uint(lo4 < lo);
    uint a4 = gload(lo4, hi4);
    uint d0 = gload4(lo, hi);
    o0 = uvec4(a0, a1, a2, a3);
    o1 = uvec4(b0, bw);
    o2 = uvec4(c0, a4, d0, g_w[0]);
    o3 = uvec4(g_w[1], g_w[2], 0u, 0u);
@MAIN@
}
'''


def source(decl='', main=''):
    return (SHADER.replace('@LOAD4@', FIND_NEW.replace('@RET@', ' (g_w[0] = 0u, g_w[1] = 0u, g_w[2] = 0u, 0u)')).replace('@LOAD@', FIND_NEW.replace('@RET@', ' 0u'))
            .replace('@ADDR@', ADDR).replace('@DECL@', decl).replace('@MAIN@', main))


def translator_wide(m):
    """the 128-bit helper as the translator emits it: OpConvertUToPtr straight to a uvec4 pointer (GLSL goes through the block's member), and the words taken
    from the loaded vector (glslang reads them back from the local q)"""
    cvt = {x[2]: x for x in m.ins if x[0] & 0xffff == spv.OP_CONVERT_U_TO_PTR}
    k, x = next((k, x) for k, x in enumerate(m.ins) if x[0] & 0xffff == spv.OP_ACCESS_CHAIN and x[3] in cvt and m.op(m.pointee(x[1])[1]) == spv.OP_TYPE_VECTOR)
    cvt[x[3]][1] = x[1]
    del m.ins[k]
    for y in m.ins:
        if y[0] & 0xffff == spv.OP_LOAD and y[3] == x[2]: y[3] = x[3]
    q = next(i for i, n in m.names.items() if n == 'q')
    v = next(y[2] for y in m.ins if y[0] & 0xffff == spv.OP_STORE and y[1] == q)
    chains = {y[2]: m.consts[y[4]][1][0] for y in m.ins if y[0] & 0xffff == spv.OP_ACCESS_CHAIN and y[3] == q}
    out = []
    for y in m.ins:
        if y[0] & 0xffff == spv.OP_ACCESS_CHAIN and y[3] == q: continue
        if y[0] & 0xffff == spv.OP_LOAD and y[3] in chains: y = [5 << 16 | spv.OP_COMPOSITE_EXTRACT, y[1], y[2], v, chains[y[3]]]
        out.append(y)
    m.ins = out
    m.index()


def build(src, stage='vert', fast=False):
    """(the module as replay_raw_loads gets it, the module after it, its count, spirv-val's result); SPIR-V 1.3, as the translator's modules. fast: with the
    fast copy of the body (GMEM_FAST_READS, build 484); without it the replay is the whole of main, as these tests were written for"""
    with tempfile.TemporaryDirectory() as t:
        d = Path(t)
        (d / f's.{stage}').write_text(src)
        r = subprocess.run(['glslangValidator', '-V', '--target-env', 'vulkan1.1', str(d / f's.{stage}'), '-o', str(d / 's.spv')], capture_output=True, text=True)
        assert r.returncode == 0, r.stdout + r.stderr
        m = spv.Module((d / 's.spv').read_bytes())
        if stage == 'vert': translator_wide(m)
        spv.promote_locals(m)
        spv.loop_pool_search(m)
        table_id = next(v['id'] for v in m.resources() if v['binding'] == 0)
        spv.cache_raw_loads(m, {table_id})
        before = spv.Module(m.data())
        keep = spv.GMEM_FAST_READS; spv.GMEM_FAST_READS = fast
        try: n = spv.replay_raw_loads(m, {table_id})
        finally: spv.GMEM_FAST_READS = keep
        (d / 'r.spv').write_bytes(m.data())
        val = subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(d / 'r.spv')], capture_output=True, text=True)
        return before, spv.Module(m.data()), n, val


def loops(m, f):
    a, e = m.function_range(f)
    return sum(1 for x in m.ins[a:e + 1] if x[0] & 0xffff == spv.OP_LOOP_MERGE)


@unittest.skipUnless(shutil.which('glslangValidator') and shutil.which('spirv-val'), 'needs glslang and SPIRV-Tools')
class GmemReplay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.before, cls.after, cls.n, cls.val = build(source())

    def test_valid(self):
        self.assertEqual(self.val.returncode, 0, self.val.stdout + self.val.stderr)

    def test_sites(self):
        """the run, the two single words and the two 128-bit calls rewritten; no function but main and its old body is left, and the only searches are main's
        lookup after a run that missed and the body's lookup of its first address (one loop each), none at the call sites"""
        self.assertEqual(self.n, 5)
        fns = [x[2] for x in self.after.ins if x[0] & 0xffff == spv.OP_FUNCTION]
        ent = self.after.entry_function()
        self.assertEqual(len(fns), 2, 'main and its body')
        body = next(f for f in fns if f != ent)
        self.assertEqual(loops(self.after, ent), 2, "main's runs and its lookup")
        self.assertEqual(loops(self.after, body), 1, 'the first address looked up once')
        a, e = self.after.function_range(body)
        self.assertNotIn(spv.OP_FUNCTION_CALL, [x[0] & 0xffff for x in self.after.ins[a:e + 1]])

    def test_reads_in_no_slot_read_zeros(self):
        """build 520: the body's loads take no select on their hit (a read in no slot reads the sink's zero half, which the host keeps zero), and the zero half's
        offset is the host's (vka_gmem.h VKA_GMEM_SINK_ZERO) and the interpreter's"""
        fns = [x[2] for x in self.after.ins if x[0] & 0xffff == spv.OP_FUNCTION]
        body = next(f for f in fns if f != self.after.entry_function())
        a, e = self.after.function_range(body)
        ins = self.after.ins[a:e + 1]
        phys = {x[2] for x in ins if x[0] & 0xffff == spv.OP_CONVERT_U_TO_PTR}
        loaded = {x[2] for x in ins if x[0] & 0xffff == spv.OP_LOAD and x[3] in phys}
        self.assertTrue(loaded)
        sel = [x for x in ins if x[0] & 0xffff == spv.OP_SELECT and (x[4] in loaded or x[5] in loaded)]
        self.assertEqual(sel, [], 'no select on a loaded value')
        import re
        h = (HERE.parent / 'vk_android' / 'vka_gmem.h').read_text()
        self.assertEqual(int(re.search(r'#define VKA_GMEM_SINK_ZERO (\d+)u', h)[1]), spv.GMEM_SINK_ZERO)
        from test_vk_gmem_helpers import SINK_ZERO
        self.assertEqual(SINK_ZERO, spv.GMEM_SINK_ZERO)

    def test_same_outputs(self):
        table, pools, sink = pool_table(300)
        hinted = lambda a: table[((a >> 21) & 8191) * 8 + 6] >> 13 == (a >> 21) & 0x7ffff and table[((a >> 21) & 8191) * 8 + 6] & 8191
        s151, e151, d151 = pools[150]; s152 = pools[151][0]   # pool 151 ends where pool 152 starts (a run that leaves one pool goes on in the next)
        table[151 * 8 + 2:151 * 8 + 4] = [s152 & 0xffffffff, s152 >> 32]; pools[150] = (s151, s152, d151)
        starts = sorted(s for s, _, _ in pools)
        bases = [0, sink, 0x0f_ffff_fff0]
        for p in (1, 2, 63, 64, 65, 100, 151, 200, 299, 300):
            s_, e_, _ = pools[p - 1]
            bases += [s_, s_ + 4, (s_ + e_) // 2 & ~3, e_ - 16, e_ - 12, e_ - 8, e_ - 4, e_, s_ - 4]
        part = next(a for a in range(pools[199][0], pools[199][1], 0x10000) if not hinted(a))
        bases.append(part)
        self.assertTrue(any(hinted(a) for a in bases) and not hinted(part), 'some addresses by the hint, one by the search')

        def region(a):   # ('pool', j), ('gap', the last pool start at or below), or None below 64 KiB
            if a < 0x10000: return None
            j = next((j for j, (s_, e_, _) in enumerate(pools) if s_ <= a < e_), None)
            return ('pool', j) if j is not None else ('gap', max((s for s in starts if s <= a), default=-1))
        n = exact = 0
        kinds = set()
        for i, A in enumerate(bases):
            for B, C in ((bases[(i * 7 + 3) % len(bases)], bases[(i * 11 + 5) % len(bases)]), (A, A), (A + 32, bases[(i * 5 + 1) % len(bases)])):
                io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                want = run(self.before, table, io)
                got = run(self.after, table, io)
                rs = {r for r in map(region, [A, A + 4, A + 8, A + 12, A + 16, B, C]) if r}
                within = sum(r[0] == 'pool' for r in rs) <= spv.GMEM_REPLAY_SLOTS and sum(r[0] == 'gap' for r in rs) <= spv.GMEM_REPLAY_GAPS
                n += 1
                if within:
                    self.assertEqual(got, want, f'bases {A:#x}, {B:#x}, {C:#x}')
                    exact += 1
                where = [region(A + 4 * k) for k in range(4)]
                kinds.add('in' if len(set(where)) == 1 and where[0] and where[0][0] == 'pool' else 'none' if all(not w or w[0] == 'gap' for w in where)
                          else 'two pools' if all(w and w[0] == 'pool' for w in where) else 'leaves')
        self.assertGreater(exact, 250)
        self.assertGreater(exact, n * 9 // 10, 'nearly every vertex within the kept pools and stretches')
        self.assertEqual(kinds, {'in', 'none', 'two pools', 'leaves'}, 'runs inside a pool, in none, across two touching pools, leaving a pool')

    def test_seeds(self):
        """with a seed buffer (entry 0's words 4 and 5): a vertex run twice gives the outputs of the module before both times, the second run's body runs once
        (its first address names the row the first run wrote), rows full of garbage entries under the right tag change no output, and without a seed buffer
        nothing is written to it"""
        table, pools, sink = pool_table(300)
        seed = 0x6_0000_0000
        table[4], table[5] = seed & 0xffffffff, seed >> 32
        body = next(x[2] for x in self.after.ins if x[0] & 0xffff == spv.OP_FUNCTION and x[2] != self.after.entry_function())
        starts = sorted(s_ for s_, _, _ in pools)
        def region(a):
            if a < 0x10000: return None
            j = next((j for j, (s_, e_, _) in enumerate(pools) if s_ <= a < e_), None)
            return ('pool', j) if j is not None else ('gap', max((s_ for s_ in starts if s_ <= a), default=-1))
        def row(lo, hi):
            h = ((lo >> 4) * 0x9e3779b1 & 0xffffffff) ^ (hi * 0x85ebca77 & 0xffffffff)
            return seed + (h >> (32 - spv.GMEM_SEED_ROWS_LOG)) * 32
        bases = [0, sink]
        for p in (1, 2, 64, 151, 200, 300):
            s_, e_, _ = pools[p - 1]
            bases += [s_, (s_ + e_) // 2 & ~3, e_ - 8, e_, s_ - 4]
        phys, once, garbage = {}, 0, 0
        rnd = 12345
        for i, A in enumerate(bases):
            for B, C in ((bases[(i * 7 + 3) % len(bases)], bases[(i * 11 + 5) % len(bases)]), (A, A), (A + 32, bases[(i * 5 + 1) % len(bases)])):
                io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                rs = {r for r in map(region, [A, A + 4, A + 8, A + 12, A + 16, B, C]) if r}
                if sum(r[0] == 'pool' for r in rs) > spv.GMEM_REPLAY_SLOTS or sum(r[0] == 'gap' for r in rs) > spv.GMEM_REPLAY_GAPS: continue
                want = run(self.before, table, io)[0]
                for k in range(2):
                    calls = {}
                    got = run(self.after, table, io, phys, calls)[0]
                    self.assertEqual(got, want, f'run {k + 1}, bases {A:#x}, {B:#x}, {C:#x}')
                if A >= 0x10000:
                    self.assertEqual(calls[body], 1, f'the second run of bases {A:#x}, {B:#x}, {C:#x} runs the body once')
                    once += 1
                r = row(A & 0xffffffff, A >> 32)
                for w in range(6):
                    rnd = (rnd * 1103515245 + 12345) & 0x7fffffff
                    phys[r + 4 * w] = (rnd % 9000) if w % 3 else rnd
                phys[r + 24], phys[r + 28] = A & 0xffffffff, A >> 32
                self.assertEqual(run(self.after, table, io, phys)[0], want, f'a garbage row, bases {A:#x}, {B:#x}, {C:#x}')
                garbage += 1
        self.assertGreater(once, 50)
        self.assertGreater(garbage, 50)
        table[4] = table[5] = 0
        io = {0: pools[10][0] & 0xffffffff, 1: pools[10][0] >> 32, 2: pools[20][0] & 0xffffffff, 3: pools[20][0] >> 32, 4: 0, 5: 0}
        stores = run(self.after, table, io)[1]
        self.assertFalse([a for a in stores if seed <= a < seed + (32 << spv.GMEM_SEED_ROWS_LOG)])

    def test_pool_across_a_4gib_window(self):
        """a pool across a 4 GiB boundary (its slots are a window's part, build 427) reads as before on both sides, with and without seeds, also when a load's run
        of words crosses the boundary"""
        edge = 0x10_0000_0000
        table, pools, _ = pool_table(64, first=(edge - 0x3000, edge + 0x3000))
        seed = 0x6_0000_0000
        for with_seed in (False, True):
            table[4], table[5] = (seed & 0xffffffff, seed >> 32) if with_seed else (0, 0)
            phys = {}
            for A, B, C in ((edge - 0x10, edge + 0x20, edge - 0x2ff0), (edge + 0x100, edge - 0x100, pools[5][0]), (edge - 8, edge - 4, edge + 0x2ff8),
                            (edge - 0x3000, edge + 0x2ffc, pools[1][0] + 4), (edge + 0x3000, edge - 0x3004, edge)):
                io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                want = run(self.before, table, io)[0]
                for k in range(2):
                    self.assertEqual(run(self.after, table, io, phys)[0], want, f'seeds {with_seed}, run {k + 1}, bases {A:#x}, {B:#x}, {C:#x}')

    def test_seed_rows_match_host(self):
        """the host's seed buffer (vka_gmem.h VKA_GMEM_SEED_ROWS) holds every row a shader hashes to"""
        import re
        h = (HERE.parents[0] / 'vk_android' / 'vka_gmem.h').read_text()
        self.assertEqual(int(re.search(r'#define VKA_GMEM_SEED_ROWS (\d+)u', h).group(1)), 1 << spv.GMEM_SEED_ROWS_LOG)

    def test_wave_ops_kept_by_the_one_lane_rewrite(self):
        """the replay's subgroup operations are named dm_wave, the host's one-lane rewrite (vka_spvpatch.c vka_spv_subgroup_single) leaves them while
        vka_spv_keep_wave is set (nothing else to rewrite: no module back) and with it 0 rewrites them into a valid module that reads as the one before"""
        import ctypes, re
        names = [x for x in self.after.ins if x[0] & 0xffff == spv.OP_NAME and spv.lit_string(spv.GMEM_WAVE_NAME) == x[2:]]
        ops = [x for x in self.after.ins if (x[0] & 0xffff) in (333, 335, 338, 353)]
        self.assertTrue(ops)
        self.assertEqual({x[2] for x in ops}, {x[1] for x in names})
        cc = shutil.which('clang') or shutil.which('cc')
        if not cc: self.skipTest('needs a C compiler')
        with tempfile.TemporaryDirectory() as t:
            so = Path(t) / 'spvpatch.so'
            r = subprocess.run([cc, '-shared', '-fPIC', '-O1', '-o', str(so), str(HERE.parent / 'vk_android' / 'vka_spvpatch.c')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            lib = ctypes.CDLL(str(so))
            f = lib.vka_spv_subgroup_single
            f.restype = ctypes.POINTER(ctypes.c_uint32)
            f.argtypes = [ctypes.POINTER(ctypes.c_uint32), ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_size_t]
            data = self.after.data(); nw = len(data) // 4
            w = (ctypes.c_uint32 * nw).from_buffer_copy(data)
            on, ch, err = ctypes.c_size_t(0), ctypes.c_int(0), ctypes.create_string_buffer(256)
            self.assertFalse(f(w, nw, ctypes.byref(on), ctypes.byref(ch), err, 256), err.value)   # kept: nothing to do
            ctypes.c_int.in_dll(lib, 'vka_spv_keep_wave').value = 0
            o = f(w, nw, ctypes.byref(on), ctypes.byref(ch), err, 256)
            self.assertTrue(o, err.value)
            out = bytes(ctypes.string_at(o, on.value * 4))
            p = Path(t) / 'o.spv'; p.write_bytes(out)
            v = subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(p)], capture_output=True, text=True)
            self.assertEqual(v.returncode, 0, v.stdout + v.stderr)
        one = spv.Module(out)
        self.assertFalse([x for x in one.ins if (x[0] & 0xffff) in (333, 335, 338, 353)])
        table, pools, _ = pool_table(64)
        for A, B, C in ((pools[0][0], pools[5][0], pools[9][0]), (pools[3][0] + 8, 0, pools[3][1] - 4)):
            io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
            self.assertEqual(run(one, table, io)[0], run(self.before, table, io)[0])

    def test_fewer_slots(self):
        """the host's rewrite of the slots and stretches in use (vka_spvpatch.c vka_spv_replay_slots) to 2 and 1 gives a valid module that reads as the one before for
        every vertex reading at most 2 pools and 1 stretch, with and without seeds; 0 keeps the module as built"""
        import ctypes
        cc = shutil.which('clang') or shutil.which('cc')
        if not cc: self.skipTest('needs a C compiler')
        with tempfile.TemporaryDirectory() as t:
            so = Path(t) / 'spvpatch.so'
            r = subprocess.run([cc, '-shared', '-fPIC', '-O1', '-o', str(so), str(HERE.parent / 'vk_android' / 'vka_spvpatch.c')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            f = ctypes.CDLL(str(so)).vka_spv_replay_slots
            f.argtypes = [ctypes.POINTER(ctypes.c_uint32), ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32]
            data = self.after.data(); nw = len(data) // 4
            w = (ctypes.c_uint32 * nw).from_buffer_copy(data)
            self.assertEqual(f(w, nw, 0, 0), 0)
            self.assertEqual(bytes(w), data)
            self.assertEqual(f(w, nw, 2, 1), 2)
            out = bytes(w); self.assertNotEqual(out, data)
            p = Path(t) / 'o.spv'; p.write_bytes(out)
            v = subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(p)], capture_output=True, text=True)
            self.assertEqual(v.returncode, 0, v.stdout + v.stderr)
        two = spv.Module(out)
        table, pools, sink = pool_table(64)
        starts = sorted(s_ for s_, _, _ in pools)
        def region(a):
            if a < 0x10000: return None
            j = next((j for j, (s_, e_, _) in enumerate(pools) if s_ <= a < e_), None)
            return ('pool', j) if j is not None else ('gap', max((s_ for s_ in starts if s_ <= a), default=-1))
        bases = [0, sink]
        for q in (1, 2, 30, 64):
            s_, e_, _ = pools[q - 1]
            bases += [s_, (s_ + e_) // 2 & ~3, e_ - 8, e_, s_ - 4]
        seed = 0x6_0000_0000
        n = 0
        for with_seed in (False, True):
            table[4], table[5] = (seed & 0xffffffff, seed >> 32) if with_seed else (0, 0)
            phys = {}
            for i, A in enumerate(bases):
                for B, C in ((bases[(i * 7 + 3) % len(bases)], bases[(i * 11 + 5) % len(bases)]), (A, A), (A + 32, bases[(i * 5 + 1) % len(bases)])):
                    rs = {r for r in map(region, [A, A + 4, A + 8, A + 12, A + 16, B, C]) if r}
                    if sum(r[0] == 'pool' for r in rs) > 2 or sum(r[0] == 'gap' for r in rs) > 1: continue
                    io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                    want = run(self.before, table, io)[0]
                    for k in range(2): self.assertEqual(run(two, table, io, phys)[0], want, f'seeds {with_seed}, bases {A:#x}, {B:#x}, {C:#x}')
                    n += 1
        self.assertGreater(n, 40)

    def test_flat_one_delta(self):
        """the flat window with one delta (build 475): the host's rewrite of dm_gmem_flat (vka_spvpatch.c vka_spv_replay_flat) to 1, over a table whose entry 1 is the
        whole guest block with one delta, gives a valid module that reads as the module before does for every address (in the block: at address + the delta; outside
        it, or below it, the sink's 0), runs the body once and writes no seed row; 0 keeps the module as built"""
        import ctypes
        cc = shutil.which('clang') or shutil.which('cc')
        if not cc: self.skipTest('needs a C compiler')
        with tempfile.TemporaryDirectory() as t:
            so = Path(t) / 'spvpatch.so'
            r = subprocess.run([cc, '-shared', '-fPIC', '-O1', '-o', str(so), str(HERE.parent / 'vk_android' / 'vka_spvpatch.c')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            f = ctypes.CDLL(str(so)).vka_spv_replay_flat
            f.argtypes = [ctypes.POINTER(ctypes.c_uint32), ctypes.c_size_t, ctypes.c_uint32]
            data = self.after.data(); nw = len(data) // 4
            w = (ctypes.c_uint32 * nw).from_buffer_copy(data)
            self.assertEqual(f(w, nw, 0), 1)
            self.assertEqual(bytes(w), data)
            self.assertEqual(f(w, nw, 1), 1)
            out = bytes(w); self.assertNotEqual(out, data)
            p = Path(t) / 'o.spv'; p.write_bytes(out)
            v = subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(p)], capture_output=True, text=True)
            self.assertEqual(v.returncode, 0, v.stdout + v.stderr)
        flat = spv.Module(out)
        base, end, delta = 0x30_0000_0000, 0x34_6800_0000, 0x10_01a2_f000 - 0x30_0000_0000 & 0xffffffffffffffff
        table, _, sink = pool_table(0)
        table[8:14] = [base & 0xffffffff, base >> 32, end & 0xffffffff, end >> 32, delta & 0xffffffff, delta >> 32]
        seed = 0x6_0000_0000
        n = 0
        for with_seed in (False, True):
            table[4], table[5] = (seed & 0xffffffff, seed >> 32) if with_seed else (0, 0)
            bases = [0, 0x8000, sink, base - 4, base, base + 0x1234_5670, 0x31_0000_0000 - 8, 0x31_0000_0000 - 4, 0x33_ffff_fff0, end - 8, end - 4, end, end + 0x100]
            for i, A in enumerate(bases):
                for B, C in ((bases[(i * 7 + 3) % len(bases)], bases[(i * 11 + 5) % len(bases)]), (A, A)):
                    io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                    want = run(self.before, table, io)[0]
                    calls = {}
                    got, stores = run(flat, table, io, {}, calls)
                    self.assertEqual(got, want, f'seeds {with_seed}, bases {A:#x}, {B:#x}, {C:#x}')
                    self.assertEqual(stores, {}, 'no seed row written')
                    self.assertEqual(max(calls.values(), default=0), 1, 'the body once')
                    n += 1
        self.assertGreater(n, 20)
        # by window (2): entries 1..5 the block's 4 GiB windows, each a whole 4 GiB with its own delta (the driver's addresses, not consecutive)
        with tempfile.TemporaryDirectory() as t:
            so = Path(t) / 'spvpatch.so'
            subprocess.run([cc, '-shared', '-fPIC', '-O1', '-o', str(so), str(HERE.parent / 'vk_android' / 'vka_spvpatch.c')], check=True)
            f = ctypes.CDLL(str(so)).vka_spv_replay_flat
            f.argtypes = [ctypes.POINTER(ctypes.c_uint32), ctypes.c_size_t, ctypes.c_uint32]
            w = (ctypes.c_uint32 * nw).from_buffer_copy(data)
            self.assertEqual(f(w, nw, 2), 1)
            out2 = bytes(w); p = Path(t) / 'o2.spv'; p.write_bytes(out2)
            v = subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(p)], capture_output=True, text=True)
            self.assertEqual(v.returncode, 0, v.stdout + v.stderr)
        bywin = spv.Module(out2)
        table, _, sink = pool_table(0)
        bdas = [0x40_0192_f000, 0x44_bf69_7000, 0x41_0000_1000, 0x52_3456_7000, 0x47_7000_0000]
        for i, b in enumerate(bdas):
            lo = base + (i << 32); hi = lo + (1 << 32); d = (b - lo) & 0xffffffffffffffff
            table[(i + 1) * 8:(i + 1) * 8 + 6] = [lo & 0xffffffff, lo >> 32, hi & 0xffffffff, hi >> 32, d & 0xffffffff, d >> 32]
        for with_seed in (False, True):
            table[4], table[5] = (seed & 0xffffffff, seed >> 32) if with_seed else (0, 0)
            bases = [0, 0x8000, sink, base - 4, base, base + 0x1234_5670, 0x31_0000_0000 - 8, 0x31_0000_0000 - 4, 0x33_ffff_fff0, 0x34_8000_0000, 0x34_ffff_fffc,
                     0x35_0000_0000, 0x38_0000_0000, 0xffff_ffff_0000_0000]
            for i, A in enumerate(bases):
                for B, C in ((bases[(i * 7 + 3) % len(bases)], bases[(i * 11 + 5) % len(bases)]), (A, A)):
                    io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                    want = run(self.before, table, io)[0]
                    calls = {}
                    got, stores = run(bywin, table, io, {}, calls)
                    self.assertEqual(got, want, f'by window, seeds {with_seed}, bases {A:#x}, {B:#x}, {C:#x}')
                    self.assertEqual(stores, {}, 'no seed row written')
                    self.assertEqual(max(calls.values(), default=0), 1, 'the body once')

    def test_left_alone(self):
        """a branch in main, a Private variable read before main writes it (a rerun would see the last run's value) and a compute shader: no change"""
        for name, src, stage in (('branch', source(main='    if (io.w[6] != 0u) o3.z = 1u;'), 'vert'),
                                 ('private read first', source(decl='uint g_n;', main='    o3.w = g_n; g_n = 1u;'), 'vert'),
                                 ('compute shader', COMPUTE_SHADER, 'comp')):
            with self.subTest(name):
                before, after, n, _ = build(src, stage)
                self.assertEqual(n, 0)
                self.assertEqual(after.data(), before.data())


if __name__ == '__main__':
    unittest.main()


B_MAIN = '''
void main()
{
    uint lo = io.w[0], hi = io.w[1];
    uint off = vin * 16u;
    uint l0 = lo + off, h0 = hi + uint(l0 < lo);
    uint l1 = l0 + 4u, h1 = h0 + uint(l1 < l0);
    uint l2 = l0 + 8u, h2 = h0 + uint(l2 < l0);
    uint l3 = l0 + 12u, h3 = h0 + uint(l3 < l0);
    uint a0 = gload(l0, h0), a1 = gload(l1, h1), a2 = gload(l2, h2), a3 = gload(l3, h3);
    uint l4 = l0 + 32u, h4 = h0 + uint(l4 < l0);
    uint b0 = gload4(l4, h4);
    uvec3 bw = uvec3(g_w[0], g_w[1], g_w[2]);
    uint c0 = gload(io.w[4], io.w[5]);
    o0 = uvec4(a0, a1, a2, a3);
    o1 = uvec4(b0, bw);
    o2 = uvec4(c0, max(a0, b0), min(a1, c0), clamp(a2, a3, b0));   // (GLSL.std.450 instructions: the fast copy takes their operands too)
    o3 = uvec4(0u);
}
'''


def b_source():
    """the shader's helpers with a main whose reads are a draw-uniform base (io words 0 and 1) plus a per-vertex offset (the input vin times 16), and one read at a
    draw-uniform address (io words 4 and 5)"""
    s = source(decl='layout(location = 0) in uint vin;')
    return s[:s.index('void main()')] + B_MAIN


@unittest.skipUnless(shutil.which('glslangValidator') and shutil.which('spirv-val'), 'needs glslang and SPIRV-Tools')
class GmemFastReads(unittest.TestCase):
    """build 484: the fast copy of the body. With every read at a draw-uniform address ('u': the first shader) it reads every value as the helper does, so the
    outputs are the module's before for any address; with reads at a draw-uniform base plus a per-vertex offset ('b': the second shader) the replay runs only
    for a vertex whose read left its base's pool, and the outputs are the module's before whenever the replay's bound holds"""
    @classmethod
    def setUpClass(cls):
        cls.u = build(source(), fast=True)
        cls.b = build(b_source(), fast=True)

    def test_valid(self):
        for _, _, _, val in (self.u, self.b): self.assertEqual(val.returncode, 0, val.stdout + val.stderr)

    def parts(self, after):   # (main, the replay's body, the fast copy)
        ent = after.entry_function()
        fns = [x[2] for x in after.ins if x[0] & 0xffff == spv.OP_FUNCTION and x[2] != ent]
        self.assertEqual(len(fns), 2, 'the replay body and the fast copy')
        body = next(f for f in fns if loops(after, f) == 1)
        return ent, body, next(f for f in fns if f != body)

    def test_structure(self):
        for _, after, n, _ in (self.u, self.b):
            ent, body, fb = self.parts(after)
            self.assertEqual(loops(after, fb), 0, 'the fast copy: straight-line, its searches unrolled')
            a, e = after.function_range(fb)
            self.assertNotIn(spv.OP_FUNCTION_CALL, [x[0] & 0xffff for x in after.ins[a:e + 1]])
            self.assertEqual(loops(after, ent), 2, "main's runs and its lookup, as before")
        nw = [x for x in self.b[1].ins if x[0] & 0xffff == spv.OP_DECORATE and x[2] == 24]
        self.assertTrue(nw, 'the table and the read-only buffers NonWritable')

    def test_search_only_on_a_hint_miss(self):
        """build 517: each lookup of the fast copy runs its 13-step search in a branch taken only when the hints missed (the outputs: test_u_any_address and
        test_b_offsets, whose tables hint some pools and leave addresses in no hinted chunk); straight-line with GMEM_FAST_SEARCH_BRANCH off"""
        for _, after, _, _ in (self.u, self.b):
            _, _, fb = self.parts(after)
            a, e = after.function_range(fb)
            self.assertTrue(any(x[0] & 0xffff == spv.OP_SELECTION_MERGE for x in after.ins[a:e + 1]), 'a branch around the search')
        keep = spv.GMEM_FAST_SEARCH_BRANCH; spv.GMEM_FAST_SEARCH_BRANCH = False
        try: _, flat, _, val = build(b_source(), fast=True)
        finally: spv.GMEM_FAST_SEARCH_BRANCH = keep
        self.assertEqual(val.returncode, 0, val.stdout + val.stderr)
        _, _, fb = self.parts(flat)
        a, e = flat.function_range(fb)
        self.assertFalse(any(x[0] & 0xffff == spv.OP_SELECTION_MERGE for x in flat.ins[a:e + 1]), 'straight-line')

    def bases(self, pools, sink):
        out = [0, sink, 0x0f_ffff_fff0]
        for p in (1, 2, 63, 64, 65, 100, 151, 200, 299, 300):
            s_, e_, _ = pools[p - 1]
            out += [s_, s_ + 4, (s_ + e_) // 2 & ~3, e_ - 16, e_ - 12, e_ - 8, e_ - 4, e_, s_ - 4]
        return out

    def test_u_any_address(self):
        """every read at a draw-uniform address: the module's outputs before for every address, in a pool, across two, in none, the sink"""
        before, after = self.u[0], self.u[1]
        table, pools, sink = pool_table(300)
        s151 = pools[151][0]; s150, _, d150 = pools[150]
        table[151 * 8 + 2:151 * 8 + 4] = [s151 & 0xffffffff, s151 >> 32]; pools[150] = (s150, s151, d150)   # (an older index's pool 151 ends where 152 starts)
        bs = self.bases(pools, sink)
        _, body, fb = self.parts(after)
        n = 0
        for i, A in enumerate(bs):
            for B, C in ((bs[(i * 7 + 3) % len(bs)], bs[(i * 11 + 5) % len(bs)]), (A, A), (A + 32, bs[(i * 5 + 1) % len(bs)])):
                io = {0: A & 0xffffffff, 1: A >> 32, 2: B & 0xffffffff, 3: B >> 32, 4: C & 0xffffffff, 5: C >> 32}
                calls = {}
                self.assertEqual(run(after, table, io, None, calls)[0], run(before, table, io)[0], f'bases {A:#x}, {B:#x}, {C:#x}')
                self.assertEqual(calls.get(body, 0), 0, 'no replay')
                n += 1
        self.assertGreater(n, 250)

    def test_b_offsets(self):
        """reads at a base plus a per-vertex offset: the replay's body runs only for a vertex that leaves its base's pool, and the outputs are the module's before
        whenever the vertex reads at most the replay's pools and stretches"""
        before, after = self.b[0], self.b[1]
        table, pools, sink = pool_table(300)
        starts = sorted(s_ for s_, _, _ in pools)
        def region(a):
            if a < 0x10000: return None
            j = next((j for j, (s_, e_, _) in enumerate(pools) if s_ <= a < e_), None)
            return ('pool', j) if j is not None else ('gap', max((s_ for s_ in starts if s_ <= a), default=-1))
        _, body, fb = self.parts(after)
        bs = self.bases(pools, sink)
        n = fastn = slown = 0
        for i, A in enumerate(bs):
            C = bs[(i * 7 + 3) % len(bs)]
            for vin in (0, 1, 2, 7, 100, 4096, 0x10000):
                io = {0: A & 0xffffffff, 1: A >> 32, 4: C & 0xffffffff, 5: C >> 32, ('in', 'vin'): vin}
                l0 = A + vin * 16
                reads = [l0, l0 + 4, l0 + 8, l0 + 12, l0 + 32, C]
                rs = {r for r in map(region, reads) if r}
                calls = {}
                got = run(after, table, io, None, calls)[0]
                if sum(r[0] == 'pool' for r in rs) <= spv.GMEM_REPLAY_SLOTS and sum(r[0] == 'gap' for r in rs) <= spv.GMEM_REPLAY_GAPS:
                    self.assertEqual(got, run(before, table, io)[0], f'base {A:#x}, vin {vin}, C {C:#x}')
                    n += 1
                inbase = region(A) and region(A)[0] == 'pool' and all(region(a) == region(A) for a in reads[:5])
                if inbase: self.assertEqual(calls.get(body, 0), 0, f'base {A:#x}, vin {vin}: no replay'); fastn += 1
                else: slown += calls.get(body, 0) > 0
        self.assertGreater(n, 200); self.assertGreater(fastn, 50); self.assertGreater(slown, 20)
