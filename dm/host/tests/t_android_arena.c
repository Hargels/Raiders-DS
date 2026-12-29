// SPDX-License-Identifier: GPL-3.0-or-later
// The mesh-draw arenas' sizes (vka_arena.h): room above the most asked for, all arenas following it, and given back once it is long past; one arena shared by the submissions in flight
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_arena.h"
#define CK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define MB(x) ((uint32_t)((x) * 262144.0))
int main(void) {
    const uint32_t mx = MB(128), st = MB(48); const uint64_t s = 1000000000ull;
    vkar_need n = {0};
    CK(vkar_target(0, st, mx) == st && vkar_size(st, MB(30), st, mx) == st);
    CK(vkar_target(MB(120), st, mx) == mx && vkar_size(mx, MB(200), st, mx) == mx);
    // the run of 2.0.730: 17.0, 25.9, 34.0 MiB in three frames, three arenas taken in turn. From 48 MiB none overflows; from 16 MiB only the first does
    uint32_t ask[] = {MB(8), MB(17), MB(25.9), MB(34), MB(34), MB(36)};
    for (int from = 0; from < 2; from++) { uint32_t start = from ? MB(16) : st, a[3] = {start, start, start}, last[3] = {0}; int over = 0; n = (vkar_need){0};
        for (int i = 0; i < 6; i++) { int k = i % 3; a[k] = vkar_size(a[k], vkar_ask(&n, last[k], (uint64_t)(i + 1) * s / 30), start, mx); last[k] = ask[i]; over += ask[i] > a[k]; }
        CK(from || !over); }
    // grown before it is full: 40 MiB of 48 leaves less than a quarter of room
    CK(vkar_size(st, MB(40), st, mx) == MB(64) && vkar_size(st, MB(38), st, mx) == st);
    // one heavy moment is forgotten after 30 to 60 s, then 16 MiB and more come back; less stays
    n = (vkar_need){0}; CK(vkar_ask(&n, MB(60), s) == MB(60)); CK(vkar_ask(&n, MB(10), 32 * s) == MB(60)); CK(vkar_ask(&n, MB(10), 63 * s) == MB(10));
    CK(vkar_size(MB(96), MB(10), st, mx) == st && vkar_size(MB(56), MB(10), st, mx) == MB(56));
    // one arena for all submissions: three in flight, each reported done three submissions later. No buffer goes while a submission that uses it is in flight, no batch meets one smaller
    // than it was told, and what is held settles at one buffer. Asked for: a climb past the limit (a player's log: 49.3, 81.4, 129.4 MiB), then calm for two minutes
    { vkar_share sh = {.cur = -1}; n = (vkar_need){0}; uint32_t held = 0, peak = 0, lag[3] = {0}, use[3] = {0}; int freed = 0, made = 0;   // use: the buffer of submission f % 3, + 1
      for (uint64_t f = 1; f < 5400; f++) { uint64_t done = f > 3 ? f - 3 : 0;
          for (int d; (d = vkar_share_dead(&sh, done)) >= 0; freed++) { for (int q = 1; q <= 2 && (uint64_t)q < f; q++) CK(use[(f - q) % 3] != (uint32_t)d + 1); held -= sh.b[d].words; sh.b[d].words = 0; sh.b[d].fence = 0; }
          uint32_t want, need = vkar_ask(&n, lag[f % 3], f * s / 30), was = sh.cur >= 0 ? sh.b[sh.cur].words : 0; int i = vkar_share_need(&sh, need, st, mx, &want);
          CK(sh.cur >= 0 || i >= 0);
          if (i >= 0) { CK(!sh.b[i].words && want != was && want <= mx); sh.b[i].words = want; sh.cur = i; held += want; made++; }
          if (held > peak) peak = held;
          sh.b[sh.cur].fence = f; use[f % 3] = (uint32_t)sh.cur + 1;
          lag[f % 3] = f < 60 ? MB(20) : f < 90 ? MB(49.3) : f < 120 ? MB(81.4) : f < 900 ? MB(129.4) : MB(10);
          if (f == 800) CK(held == mx);        // 128 MiB where three arenas held 384
          if (f == 5399) CK(held == st); }
      CK(peak <= MB(80) + mx && made == freed + 1 && made <= 5);
      // every index in use: the current one stays, whatever is asked for
      vkar_share full = {{{MB(48), 9}, {MB(64), 9}, {MB(80), 9}, {MB(96), 9}}, 3}; uint32_t want; CK(vkar_share_need(&full, MB(120), st, mx, &want) == -1 && want == mx && vkar_share_dead(&full, 8) == -1);
      CK(vkar_share_dead(&full, 9) == 0); }
    printf("t_android_arena: ok\n"); return 0;
}
