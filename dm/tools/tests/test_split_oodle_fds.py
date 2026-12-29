"""The split's own requests to the game's decoder on the phone (shader_split.oodle_ask through DM_OODLE_FDS): cooked packages with their shaders inside (Yoshi and the Mysterious Book) are unpacked one
block at a time, where a shader archive goes through uepak.decode_here. A block refused is no error, a decoder that ended is"""
import os, struct, sys, threading, unittest
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / 'gfx/tools'), str(Path(__file__).resolve().parents[1])]
os.environ.setdefault('DM_GAME', '0400245021D2C000')   # (the split reads a profile when it is loaded)
import shader_split as S


class Fds(unittest.TestCase):
    def test_answers(self):
        ask, ans = os.pipe(), os.pipe()
        def serve():
            r, w = os.fdopen(ask[0], 'rb'), os.fdopen(ans[1], 'wb')
            while (h := r.read(16)):
                k, n = struct.unpack('<QQ', h); c = r.read(k)
                if c == b'end': break
                if c == b'no': w.write(struct.pack('<Q', 0))
                else: w.write(struct.pack('<Q', n) + (c * n)[:n])
                w.flush()
            w.close(); r.close()
        t = threading.Thread(target=serve); t.start()
        old = {k: os.environ.pop(k, None) for k in ('DM_OODLE_HOST', 'DM_OODLE_MODULES', 'DM_OODLE_FDS')}
        try:
            os.environ['DM_OODLE_FDS'] = f'{ask[1]}:{ans[0]}'
            self.assertEqual(S.oodle(b'ab', 5), b'ababa')
            self.assertEqual(S.oodle_ask(b'no', 4), (None, False))
            self.assertEqual(S.oodle(b'c', 3), b'ccc')
            self.assertEqual(S.oodle_ask(b'end', 4), (None, True))
        finally:
            for k, v in old.items(): os.environ.pop(k, None) if v is None else os.environ.__setitem__(k, v)
            S._OODLE_FDS.close(); S._OODLE_FDS = None; os.close(ask[1]); os.close(ans[0]); t.join()


if __name__ == '__main__':
    unittest.main()
