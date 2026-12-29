"""dm/tools/vk_prewarm.py: prewarm lists (dm/gfx/vk_android/vka_pwlist.h) merged into a profile's seed, each record once in first-seen order, lists of another key
layout refused; and dm/games/game.py seed, which compiles a profile's seed into the Android host's vk_prewarm_seed.h byte for byte."""
import re
import hashlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools')); sys.path.insert(0, str(REPO / 'dm/games'))
import vk_prewarm  # noqa: E402

GSZ, LAYOUT = 1048, 0x1234abcd


def rec(kind, keys, klen=0, fill=0):
    keys = (list(keys) + [0] * 5)[:5]
    body = bytes([fill]) * klen + b'\0' * (((klen + 7) & ~7) - klen)
    return vk_prewarm.REC.pack(kind, 0, 0, 0, klen, *keys) + body


def lst(recs, layout=LAYOUT, gsz=GSZ, magic=vk_prewarm.MAGIC2):
    if magic == vk_prewarm.MAGIC1:
        return vk_prewarm.HDR1.pack(magic, gsz, len(recs)) + b''.join(recs)
    return vk_prewarm.HDR2.pack(magic, gsz, len(recs), layout, 0) + b''.join(recs)


class Formats(unittest.TestCase):
    def test_c_sizes(self):
        """The record and header as vka_pwlist.h lays them out (pwrec 48 bytes, pwhdr2 24)"""
        self.assertEqual(vk_prewarm.REC.size, 48)
        self.assertEqual(vk_prewarm.HDR2.size, 24)
        h = (REPO / 'dm/gfx/vk_android/vka_pwlist.h').read_text()
        self.assertIn('typedef struct { uint8_t kind, bad, inst[2]; uint32_t klen; uint64_t key[5]; } pwrec;', h)
        self.assertIn('typedef struct { char magic[8]; uint32_t gkey_size, n, layout, pad; } pwhdr2;', h)
        kinds = dict((int(v), k) for k, v in re.findall(r'VKA_PW_(GFX|CS|MESH) = (\d)', h))
        self.assertEqual(kinds, {0: 'GFX', 1: 'CS', 2: 'MESH'})

    def test_merge_order_and_dedupe(self):
        a, b, c, m = rec(0, [1, 2], 152, 7), rec(1, [3]), rec(0, [4, 5], 152, 9), rec(2, [6, 7, 8], 152, 1)
        out = vk_prewarm.merge([('one', lst([a, b])), ('two', lst([b, c, a, m]))])
        gsz, layout, recs = vk_prewarm.parse(out)
        self.assertEqual((gsz, layout), (GSZ, LAYOUT))
        self.assertEqual([r for r, _ in recs], [a, b, c, m])
        self.assertEqual([k for _, k in recs], [0, 1, 0, 2])
        self.assertIn('4 keys (1 compute, 1 mesh, 2 vertex)', vk_prewarm.show('x', out))

    def test_bad_flag_not_identity(self):
        a = rec(0, [1, 2], 16, 3); bad = bytearray(a); bad[1] = 1
        _, _, recs = vk_prewarm.parse(lst([a]))
        self.assertEqual(len(recs), 1)
        _, _, recs = vk_prewarm.parse(lst([bytes(bad)]))
        self.assertEqual(recs, [], 'a record marked bad is left out')

    def test_record_count_includes_bad_records(self):
        # stop at the declared count and require every declared record header.
        bad = bytearray(rec(1, [1])); bad[1] = 1
        good = rec(1, [2])
        for magic in (vk_prewarm.MAGIC1, vk_prewarm.MAGIC2):
            self.assertEqual(vk_prewarm.parse(lst([bad], magic=magic) + good)[2], [])
            for missing in (1, len(good)):
                with self.subTest(magic=magic, missing=missing), self.assertRaisesRegex(vk_prewarm.Error, 'header for record 2 of 2'):
                    vk_prewarm.parse(lst([bad, good], magic=magic)[:-missing])

    def test_refusals(self):
        a = rec(0, [1], 16)
        with self.assertRaisesRegex(vk_prewarm.Error, 'key layout'):
            vk_prewarm.merge([('one', lst([a])), ('two', lst([a], layout=LAYOUT + 1))])
        with self.assertRaisesRegex(vk_prewarm.Error, 'NXVKPW1'):
            vk_prewarm.merge([('old', lst([a], magic=vk_prewarm.MAGIC1))])
        with self.assertRaisesRegex(vk_prewarm.Error, 'not a prewarm list'):
            vk_prewarm.parse(b'garbage garbage garbage garbage')
        with self.assertRaisesRegex(vk_prewarm.Error, 'runs past'):
            vk_prewarm.parse(lst([a])[:-8])

    def test_cli_merge(self):
        with tempfile.TemporaryDirectory() as d:
            p1, p2, out = Path(d, 'a.keys'), Path(d, 'b.keys'), Path(d, 'out.keys')
            p1.write_bytes(lst([rec(1, [5])])); p2.write_bytes(lst([rec(1, [5]), rec(1, [6])]))
            r = subprocess.run([sys.executable, str(REPO / 'dm/tools/vk_prewarm.py'), 'merge', '-o', str(out), str(p1), str(p2)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(len(vk_prewarm.parse(out.read_bytes())[2]), 2)
            p2.write_bytes(lst([rec(1, [6])], layout=1))
            r = subprocess.run([sys.executable, str(REPO / 'dm/tools/vk_prewarm.py'), 'merge', '-o', str(out), str(p1), str(p2)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)


class BuildRecipes(unittest.TestCase):
    def test_build_and_stage_checks(self):
        import game
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build = 'build\tv1\tmain=' + 'a' * 32
            (root / 'game.tsv').write_text(build.replace('v1', 'v1\t1.0') + '\n')
            (root / 'shader_map.tsv').write_text('shader\t0\tcompute\t1122334455667788\tsource\n')
            path = root / 'vk_prewarm.tsv'
            profile = game.Game(root)
            record = 'compute\t1122334455667788\n'
            path.write_text(build + '\n' + record * 2)
            modules, data = vk_prewarm.recipe_list(profile, path)
            self.assertEqual(modules, {'main': 'a' * 32})
            self.assertEqual(len(vk_prewarm.parse(data)[2]), 1)
            path.write_text(build[:-1] + 'b\n' + record)
            with self.assertRaisesRegex(ValueError, 'registered modules'):
                vk_prewarm.recipe_list(profile, path)
            path.write_text(build + '\nstate\t1\tsamples=1\ndraw\t1\t1122334455667788\t1122334455667788\n')
            with self.assertRaisesRegex(ValueError, 'stage mismatch'):
                vk_prewarm.recipe_list(profile, path)

    def test_starter(self):
        import game
        body = vk_prewarm.recipe_state(['samples=1', 'topo=3'])
        rec = lambda kind, *k: vk_prewarm.REC.pack(kind, 0, 0, 0, 0 if kind else 212, *k, *[0] * (5 - len(k))) + (b'' if kind else body + bytes(4))
        lst = lambda *r: vk_prewarm.HDR2.pack(vk_prewarm.MAGIC2, 992, len(r), 0x3710792d, 0) + b''.join(r)
        old, new, cs, unknown = rec(0, 1, 2), rec(0, 3, 2), rec(1, 4), rec(0, 9, 2)
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'game.tsv').write_text('build\tv1\t1.0\tmain=' + 'a' * 32 + '\n')
            (root / 'shader_map.tsv').write_text(''.join(f'shader\t0\t{s}\t{k:016x}\tx\n' for k, s in ((1, 'vertex'), (3, 'vertex'), (2, 'pixel'), (4, 'compute'))))
            profile = game.Game(root)
            text = vk_prewarm.starter_table(profile, 'v1', [('a', lst(old, new, unknown)), ('b', lst(cs, old))], root / 'none.tsv')
            (root / 'vk_starter.tsv').write_text(text)
            modules, data = vk_prewarm.recipe_list(profile, root / 'vk_starter.tsv')
            self.assertEqual([r for r, _ in vk_prewarm.parse(data)[2]], [old, new, cs])   # in both first, then the newest; the unknown shader left out
            out = vk_prewarm.starter_bytes(modules, data)
            self.assertEqual(len(out), 24 + 216 + 3 * 32)
            self.assertEqual(vk_prewarm.STARTER.unpack_from(out), (b'NXSTART1', 1, 3, 212, 0x3710792d))

    def test_compiled_recipes(self):
        import game
        # Digests cover the ordered, accepted capture records before factoring out repeated state.
        expected = {
            '0400486024DEC000': (2060, '07636c0c7e8370b66342569cd68cb8c25b927aac0e127eab707c6bbaa4c04aac'),
        }
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for title, (count, digest) in expected.items():
                profile = game.load(title)
                text = game.seed_header(profile)
                body = text.split('dm_vk_recipes[]', 1)[1].split('= {', 1)[1].split('};', 1)[0]
                data = bytes(map(int, re.findall(r'\d+', body)))
                self.assertEqual(hashlib.sha256(data[vk_prewarm.HDR2.size:]).hexdigest(), digest)
                self.assertEqual(len(vk_prewarm.parse(data)[2]), count)
                original = profile.dir / game.SEED
                if original.exists():
                    old = original.read_bytes()
                    merged = vk_prewarm.merge([('original', old), ('recipes', data)])
                    self.assertEqual(len(vk_prewarm.parse(merged)[2]), count + len(vk_prewarm.parse(old)[2]))
                (root / title).mkdir()
                (root / title / game.SEED).write_bytes(data)
            if shutil.which('clang'):
                checker = root / 'check'
                subprocess.run(['clang', '-O1', f'-DGAMES_DIR="{root}"', str(REPO / 'dm/host/tests/t_android_pwlist.c'),
                                '-o', str(checker)], check=True)
                subprocess.run([str(checker)], check=True)


class SeedHeader(unittest.TestCase):
    def test_header_bytes(self):
        """game.py seed: the profile's vk_prewarm.bin byte for byte, or an empty seed for a profile without one"""
        import game
        for g in game.all_games():
            text = game.seed_header(g)
            n = int(re.search(r'dm_vk_prewarm_seed_len = (\d+);', text).group(1))
            body = text.split('= {', 1)[1].split('};', 1)[0]
            vals = [int(x) for x in re.findall(r'\d+', body)]
            p = g.dir / game.SEED
            if p.is_file():
                self.assertEqual(bytes(vals[:n]), p.read_bytes(), g.id)
                vk_prewarm.parse(p.read_bytes(), str(p))   # readable (the C test t_android_pwlist checks its key layout against the host's)
            else:
                self.assertEqual(n, 0, g.id)


class Recipes(unittest.TestCase):
    def test_fields_cover_the_state_once(self):
        """STATE_FIELDS name every byte of vka_gkey's first 212 but the padding (60-63), none twice, so no record of a list is lost for its state"""
        import struct
        seen = [0] * 212
        for name, (o, f) in vk_prewarm.STATE_FIELDS.items():
            if o < 212 - 4 or name == 'vin_static':
                for i in range(o, min(212, o + struct.calcsize('<' + f))): seen[i] += 1
        self.assertEqual([i for i, n in enumerate(seen) if n != 1], [60, 61, 62, 63])

    def test_profile_tables(self):
        """Every profile's recipe table compiles against its shader map and build"""
        sys.path.insert(0, str(Path(vk_prewarm.REPO) / 'dm/games')); import game
        n = 0
        for g in game.all_games():
            if g.table('vk_prewarm.tsv').is_file():
                vk_prewarm.recipe_list(g, g.table('vk_prewarm.tsv')); n += 1
        self.assertGreaterEqual(n, 4)


if __name__ == '__main__':
    unittest.main()
