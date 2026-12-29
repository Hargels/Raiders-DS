"""vka_spv_quad_swap (dm/gfx/vk_android/vka_spv_quadswap.c): a pixel shader's shuffles to lane ^ 1 to 3 of its quad become quad swaps. Checked on hand-made modules of the
translator's shape: the distance a constant or a parameter. Left alone: a distance of 4, a parameter that is no constant in one call, a compute shader, another lane."""
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path
import unittest

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'dm/gfx/vk_android/vka_spv_quadswap.c'
MAIN = r'''
#include "vka_spvpatch.h"
#include <stdio.h>
#include <stdlib.h>
int main(int c, char **v) {
    if (c < 3) return 2;
    FILE *f = fopen(v[1], "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    uint32_t *w = malloc(n); if (fread(w, 1, n, f) != (size_t)n) return 2; fclose(f);
    size_t on = 0; int sites = 0, left = 0; char err[256]; uint32_t *o = vka_spv_quad_swap(w, n / 4, &on, &sites, &left, err, sizeof err);
    printf("%d %d %s\n", sites, left, err); if (!o) return 3;
    f = fopen(v[2], "wb"); fwrite(o, 4, on, f); fclose(f); return 0;
}
'''
VOID, FN, U32, F32, PIN, LANE, H, C1, C2, C3, C4, C31, C96, FUN, OUT, POUT, FID = range(2, 19)


def ins(op, *a): return [(len(a) + 1) << 16 | op, *a]


def module(case):
    cs = case == 'compute'
    w = [0x07230203, 0x10300, 0, 200, 0] + ins(17, 1) + ins(17, 61) + ins(17, 65) + ins(14, 0, 1)
    w += ins(15, 5 if cs else 4, 1, *struct.unpack('<2I', b'main\0\0\0\0'), LANE, *([] if cs else [OUT])) + (ins(16, 1, 17, 64, 1, 1) if cs else ins(16, 1, 7))
    w += ins(71, LANE, 11, 41) + ([] if cs else ins(71, LANE, 14) + ins(71, OUT, 30, 0))
    w += ins(19, VOID) + ins(33, FN, VOID) + ins(21, U32, 32, 0) + ins(22, F32, 32) + ins(32, PIN, 1, U32) + ins(32, POUT, 3, F32) + ins(33, H, F32, F32, U32)
    for i, v in ((C1, 1), (C2, 2), (C3, 3), (C4, 4), (C31, 31), (C96, 96)): w += ins(43, U32, i, v)
    w += ins(59, PIN, LANE, 1) + ([] if cs else ins(59, POUT, OUT, 3))
    k2 = {'far': C4, 'unknown': 103, 'three': C3}.get(case, C2)
    w += ins(54, VOID, 1, 0, FN) + ins(248, 100) + ins(61, U32, 103, LANE) + ins(112, F32, 104, 103)
    w += ins(57, F32, 105, FUN, 104, C1) + ins(57, F32, 106, FUN, 104, k2) + ins(129, F32, 107, 105, 106)
    w += ([] if cs else ins(62, OUT, 107)) + ins(253) + ins(56)
    w += ins(54, F32, FUN, 0, H) + ins(55, F32, 120) + ins(55, U32, 121) + ins(248, 122) + ins(61, U32, 123, LANE)
    k = C1 if case == 'constant' else 121
    w += ins(199, U32, 124, 123, C31) + (ins(198, U32, 125, 124, k) if case != 'other lane' else ins(128, U32, 125, 124, k)) + ins(199, U32, 126, 123, C96) + ins(197, U32, 127, 126, 125)
    w += ins(345, F32, 128, C3, 120, 127) + ins(254, 128) + ins(56)
    return w


class QuadSwap(unittest.TestCase):
    def test_modules(self):
        cc = shutil.which('cc') or shutil.which('gcc') or shutil.which('clang')
        if not cc: self.skipTest('no C compiler')
        val = shutil.which('spirv-val')
        with tempfile.TemporaryDirectory() as t:
            t = Path(t); (t / 'm.c').write_text(MAIN)
            subprocess.run([cc, '-O1', '-Wall', '-Werror', '-I', str(SRC.parent), '-o', str(t / 'm'), str(t / 'm.c'), str(SRC)], check=True)
            for case, want, swaps in (('parameter', 1, {0, 1}), ('three', 1, {0, 2}), ('constant', 1, {0}), ('far', 0, set()), ('unknown', 0, set()), ('compute', 0, set()), ('other lane', 0, set())):
                with self.subTest(case=case):
                    w = module(case); (t / 'i').write_bytes(struct.pack('<%dI' % len(w), *w))
                    if val: subprocess.run([val, '--target-env', 'vulkan1.1', str(t / 'i')], check=True)
                    r = subprocess.run([str(t / 'm'), str(t / 'i'), str(t / 'o')], capture_output=True, text=True)
                    self.assertEqual(int(r.stdout.split()[0]), want, r.stdout)
                    self.assertEqual(r.returncode, 0 if want else 3)
                    if not want: continue
                    if val: subprocess.run([val, '--target-env', 'vulkan1.1', str(t / 'o')], check=True)
                    d = (t / 'o').read_bytes(); o = struct.unpack('<%dI' % (len(d) // 4), d); i, seen, c = 5, [], {}
                    while i < len(o):
                        op, n = o[i] & 0xffff, o[i] >> 16
                        if op == 43: c[o[i + 2]] = o[i + 3]
                        if op == 366: seen.append(c[o[i + 5]])
                        self.assertNotEqual(op, 345); i += n
                    self.assertEqual(set(seen), swaps)


if __name__ == '__main__': unittest.main()
