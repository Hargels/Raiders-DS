"""vk_android_spv.bare_image_loads: a size query of a texture array whose sampler is apart loads the image as a sampled image, which spirv-val refuses (Yoshi and the Mysterious Book, 3 pixel
shaders); mended it loads the image, and a load with another use, or one of a texture with its sampler, is left alone. The build asks for it only for a module that was refused."""
import struct
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
import vk_android_spv as spv

FLOAT, INT, IMAGE, SAMPLED, PTR, VAR, SPTR, SVAR, FN, FNT, VOID = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11

def module(use):
    i = lambda op, *w: [(len(w) + 1) << 16 | op, *w]
    ins = [i(17, 1), i(14, 0, 1), i(19, VOID), i(33, FNT, VOID), i(22, FLOAT, 32), i(21, INT, 32, 1), i(25, IMAGE, FLOAT, 1, 0, 0, 0, 1, 0), i(27, SAMPLED, IMAGE), i(32, PTR, 0, IMAGE), i(32, SPTR, 0, SAMPLED),
           i(59, PTR, VAR, 0), i(59, SPTR, SVAR, 0), i(54, VOID, FN, 0, FNT), i(248, 20), i(61, SAMPLED, 21, VAR if use != 'sampled' else SVAR), i(100, IMAGE, 22, 21)]
    if use == 'other': ins.append(i(83, SAMPLED, 23, 21))
    ins += [i(253), i(56)]
    return spv.Module(struct.pack(f'<{5 + sum(map(len, ins))}I', 0x07230203, 0x10600, 0, 64, 0, *[w for x in ins for w in x]))

class BareImageLoads(unittest.TestCase):
    def test_the_load_is_of_the_image_and_the_image_is_the_load(self):
        m = module('query'); self.assertEqual(spv.bare_image_loads(m), 1)
        load = next(x for x in m.ins if x[0] & 0xffff == 61); self.assertEqual(load[1:4], [IMAGE, 21, VAR])
        self.assertEqual(next(x for x in m.ins if x[0] & 0xffff == 83)[1:], [IMAGE, 22, 21]); self.assertFalse([x for x in m.ins if x[0] & 0xffff == 100])
        self.assertEqual(spv.bare_image_loads(m), 0)

    def test_others_are_left_alone(self):
        for use in ('sampled', 'other'):
            m = module(use); before = m.data(); self.assertEqual(spv.bare_image_loads(m), 0, use); self.assertEqual(m.data(), before, use)

if __name__ == '__main__': unittest.main()
