// ELDEN RING Tarnished Edition (1.0.1, main ae47a0f4): what the host does for this game alone. The game's own graphics settings (Quality in its PC version; the console has no
// menu for them), the size of the picture and of the 3D scene, and three places where it follows a pointer that can be missing: skipping Melina's cutscene, Continue with
// shadows off, and a worker's resource list. Every change is to the running copy of the code, only where the instructions are the ones read here; the pack stays as made.
// From Elden Native (0xm3trix, MIT)
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char BUILD[] = "ae47a0f46afa8322153bc8541855a908";
static int eld_rd(uint64_t a, void *out, size_t n) { return a > 0xffff && !plat_mem_read(a, out, n); }

// The size of the picture (the launcher's Game resolution, DM_WINDOW_SIZE: 1920x1080, 1600x900, 1280x720) is main's default framebuffer size; the 3D scene's size in it is its dynamic
// resolution's, or one of its steps held (the options World at 75 % and World at full size; DM_ER_SCENE=<50|62.5|75|87.5|100> for the others)
static void elden_resolution(module_t *m) {
    const char *e = getenv("DM_WINDOW_SIZE"), *scene = getenv("DM_ER_SCENE");
    if (!scene || !*scene) scene = getenv("DM_ER_SCENE_100") ? "100" : getenv("DM_ER_SCENE_75") ? "75" : NULL;
    unsigned w = 0, h = 0; char tail;
    if (e && (sscanf(e, "%ux%u%c", &w, &h, &tail) != 2 || w > 1920 || w < 1280 || w % 16 || h % 4 || h * 16 > w * 9 || h * 3 < w)) { if (strcmp(e, "original")) LOG("ER resolution: %s is not a size this game takes here: 1920x1080", e); w = 0; }
    if (w == 1920 && h == 1080) w = 0;   // (its own)
    if (w) {
        uint32_t *size = m->size >= 0x4306808 ? (uint32_t *)(m->base + 0x4306800) : NULL;
        if (size && size[0] == 1920 && size[1] == 1080) {
            size[0] = w;
            size[1] = h;
            LOG("ER resolution: output %ux%u", w, h);
        } else LOG("[RED] ER resolution: unrecognized framebuffer defaults");
    }
    if (!scene || !*scene) return;
    // DRS publishes current and historical scale factors together. Keep them
    // consistent so temporal effects and the viewport use the same resolution.
    static const uint32_t expected[] = {0x1e220983, 0x1e210841, 0x1e200840, 0x1e280844, 0x1e290842};
    static const char *const choices[] = {"50", "62.5", "75", "87.5", "100"};
    for (unsigned k = 0; k < sizeof choices / sizeof choices[0]; k++) {
        if (strcmp(scene, choices[k])) continue;
        uint32_t *scale = m->text_end >= 0x2bcc050 + sizeof expected ? (uint32_t *)(m->base + 0x2bcc050) : NULL;
        if (!scale || memcmp(scale, expected, sizeof expected)) {
            LOG("[RED] ER resolution: unrecognized dynamic scale instructions");
            return;
        }
        for (unsigned i = 0; i < sizeof expected / sizeof expected[0]; i++)
            scale[i] = (0x1e2c1000u + k * 0x8000u) | (expected[i] & 31u); // fmov Sd, #scale
        LOG("ER resolution: scene %s%%", choices[k]);
        return;
    }
}
// Melina cutscene skip, 1.0.1. The object at [x9+0x50] can already be
// gone. Take the same clean exit used for a missing parent, before [x8+8].
static void elden_cutscene_guard(module_t *m) {
    const size_t start = 0x2be5a9c, done = 0x2be84f0;
    static const uint32_t original[] = {
        0x52998609, 0xf9475908, 0x3940402a, 0xaa0103f3, 0xf9400108,
        0x8b090108, 0xf9400115, 0x394042a9, 0x7100013f, 0x7a401944,
        0x54015160, 0xf9403269, 0xb4015129, 0xf943b519, 0xaa0003f4,
        0xf90277ff, 0xf9402928, 0xf90273ff, 0xf942a816, 0xf940067c, 0xf9400509
    };
    // A second pass reads two such objects. Keep x22 and x24 intact for
    // the existing skip path at 2bf2fb8. The four table loads that used
    // their temporary page bases can use x21 (same page) instead.
    static const struct { uint32_t offset, before, after; } pair[] = {
        {0x2bf29f4, 0x37002e28, 0x37002e28}, // original skip
        {0x2bf29f8, 0xa951a708, 0xa951a708}, // ldp x8, x9, [x24, #0x118]
        {0x2bf2a00, 0x9004d6d5, 0xf9402908}, // ldr x8, [x8, #0x50]
        {0x2bf2a04, 0x9004d6d6, 0xf9402934}, // ldr x20, [x9, #0x50]
        {0x2bf2a08, 0x9004d6d7, 0xb4002d88}, // cbz x8, skip
        {0x2bf2a0c, 0x9004d6d8, 0xb4002d74}, // cbz x20, skip
        {0x2bf2a10, 0x9004d6da, 0x9004d6da}, // adrp x26
        {0x2bf2a18, 0xf9402908, 0x9004d6d5}, // adrp x21
        {0x2bf2a1c, 0xf9402934, 0x9004d6d7}, // adrp x23
        {0x2bf2a28, 0xf9400509, 0xf9400509}, // ldr x9, [x8, #8]
        {0x2bf2a70, 0xf94232c5, 0xf94232a5},
        {0x2bf2a78, 0xf9428b07, 0xf9428aa7},
        {0x2bf2a90, 0xf9400688, 0xf9400688}, // ldr x8, [x20, #8]
        {0x2bf2ad8, 0xf94232c5, 0xf94232a5},
        {0x2bf2ae0, 0xf9428b07, 0xf9428aa7},
        {0x2bf2af0, 0xa94adbf8, 0xa94adbf8}, // restore x24 and x22
        {0x2bf2fb8, 0xf9406f08, 0xf9406f08}, // skip: ldr x8, [x24, #0xd8]
    };
    if (strcmp(m->build_id, BUILD) ||
        m->text_end < 0x2bf2fbc || m->file_image_len < 0x2bf2fbc) return;
    for (size_t i = 0; i < sizeof pair / sizeof pair[0]; ++i) {
        if (*(uint32_t *)(m->base + pair[i].offset) != pair[i].before) {
            LOG("ER cutscene: unexpected pair instructions, skipping guards");
            return;
        }
    }
    uint32_t *p = (uint32_t *)(m->base + start);
    if (memcmp(p, original, sizeof original) ||
        *(uint32_t *)(m->base + done) != 0x911c43ff) {
        LOG("ER cutscene: unexpected instructions, skipping guard");
        return;
    }
    // Fold the low 0xc30 of the 0xcc30 table offset into both loads.
    // This frees one instruction without a trampoline. Relocate both exits.
    memcpy(p, original + 1, 16 * sizeof *p);
    p[4]  = 0x91403108; // add x8, x8, #0xc, lsl #12
    p[5]  = 0xf9461915; // ldr x21, [x8, #0xc30]
    p[9]  = original[10] + 0x20; // b.eq done
    p[11] = original[12] + 0x20; // cbz x9, done
    p[12] = 0xf949cd19; // ldr x25, [x8, #0x1398]
    p[16] = 0xb4000008u | (uint32_t)((done - (start + 16 * 4)) / 4 << 5); // cbz x8, done
    for (size_t i = 0; i < sizeof pair / sizeof pair[0]; ++i)
        *(uint32_t *)(m->base + pair[i].offset) = pair[i].after;
    LOG("ER cutscene: single and paired object guards active");
}

// Tarnished Edition 1.0.1. With shadows disabled both candidate objects
// can be absent on Continue. Use the existing empty-resource path in that
// case, preserving the primary/fallback order and all non-null checks.
static void elden_shadow_guard(module_t *m) {
    const size_t start = 0x2c5e84c, empty = 0x2c5e8b0;
    static const uint32_t original[] = {
        0xf94c32e8, 0xf94c2ae9, 0xf100011f, 0x9a880139, 0xf9403728, 0xb40002a8
    };
    if (strcmp(m->build_id, BUILD) ||
        m->text_end < empty + 8 || m->file_image_len < empty + 8) return;
    uint32_t *p = (uint32_t *)(m->base + start);
    if (memcmp(p, original, sizeof original) ||
        *(uint32_t *)(m->base + empty) != 0xaa1f03e8 ||
        *(uint32_t *)(m->base + empty + 4) != 0x5282fc09) {
        LOG("ER shadows: unexpected instructions, skipping guard");
        return;
    }
    p[0] = 0xf94c32f9; // ldr x25, [x23, #0x1860]
    p[1] = 0xb5000059; // cbnz x25, skip fallback load and check x25 at start + 12
    p[2] = 0xf94c2af9; // ldr x25, [x23, #0x1850]
    p[3] = 0xb4000019u | (uint32_t)((empty - (start + 12)) / 4 << 5); // cbz x25, empty
    LOG("ER shadows: missing resource guard active");
}

// GXWorker 1.0.1. POCO binding 32 contained 0xbe974f0000000000 and,
// on a later run, 1. Subtract 64 KiB so null and small integers underflow
// into the rejected high bits. Ignore Android top-byte tags. This screens
// malformed values, not stale pointers inside the accepted address window.
static void elden_binding_guard(module_t *m) {
    const size_t start = 0x2ee7724, tail = 0x2ee7798;
    static const uint32_t original[] = {
        0xf9431108, 0xb4fffea8, 0xf940174a, 0x8b09054c, 0xb940450b,
        0x3940818c, 0x71000d9f, 0x54000140, 0x7100199f, 0x540002c1,
        0x8b090549, 0x39408522, 0xf9400309, 0x7100057f, 0x54fffc60,
        0xf9401103, 0x17ffffe2
    };
    if (strcmp(m->build_id, BUILD) ||
        m->text_end < tail + 8 || m->file_image_len < tail + 8) return;
    uint32_t *p = (uint32_t *)(m->base + start);
    uint32_t *pad = (uint32_t *)(m->base + tail);
    if (memcmp(p, original, sizeof original) || pad[-1] != 0x17ffffd9 ||
        pad[0] != 0xd503201f || pad[1] != 0xd503201f) {
        LOG("ER bindings: unexpected instructions, skipping guard");
        return;
    }
    // Fold the null check into the range check. Reuse the descriptor address in
    // x2 for type 6 and move its alternate load into two alignment NOPs.
    p[1] = 0xd140410b; // sub x11, x8, #0x10, lsl #12
    p[2] = 0xf2501d7f; // tst x11, #0x00ff000000000000
    p[3] = 0x54fffe61; // b.ne next slot
    p[4] = original[2];
    p[5] = 0x8b090542; // add x2, x10, x9, lsl #1
    p[6] = original[4];
    p[7] = 0x3940804c; // ldrb w12, [x2, #0x20]
    p[8] = original[6];
    p[9] = 0x54000100; // b.eq type 3
    p[10] = original[8];
    p[11] = 0x54000281; // b.ne other types
    p[12] = 0x39408442; // ldrb w2, [x2, #0x21]
    p[13] = original[12];
    p[14] = original[13];
    p[15] = 0x54fffc40; // b.eq load +0x28
    p[16] = 0x1400000d; // b alternate load
    pad[0] = original[15];
    pad[1] = 0x17ffffd4; // b common bind
    LOG("ER bindings: resource address range guard active");
}


// The game's quality settings: 13 rows of its own table (0 low to 4 highest), which it copies into the record it draws by when the numbers it asks for change. This asks for other
// numbers, as its PC menu does, and holds them (the game would put its own back each frame). Ray tracing, the 14th, is never touched. current: what is in use now; set NULL: only
// look; reset: the game's own back. 0: not now (another build, or the game is between two settings), 1: ours, 2: the game's own
static int quality(uint8_t current[13], const uint8_t *set, int reset) {
    // Gconfig source offset, record size and applied offset, in selector order.
    static const struct { unsigned src, size, dst; } fields[13] = {
        {0,8,0}, {0x28,2,8}, {0x32,7,0xa}, {0x58,12,0x14}, {0x94,20,0x20},
        {0xf8,28,0x34}, {0x184,12,0x50}, {0x1c0,40,0x5c}, {0x288,1,0x84},
        {0x290,28,0x88}, {0x31c,1,0xa4}, {0x321,3,0xa5}, {0x330,36,0xa8}
    };
    uint64_t base = 0, obj, vt;
    for (int i = 0; i < g_nmod; ++i)
        if (!strcmp(g_mod[i].name, "main") && !strcmp(g_mod[i].build_id, BUILD))
            base = (uint64_t)(uintptr_t)g_mod[i].base;
    if (!base || !eld_rd(base + 0xc6bfab0, &obj, 8) || (obj & 15) ||
        !eld_rd(obj, &vt, 8) || vt != base + 0x3f3a6c0) return 0;
    // Keep the engine layout intact. The final selector (ray tracing) is never written.
    struct { uint32_t last[14], requested[14]; uint64_t flags, table, applied; } h;
    uint8_t rows[0x470], active[0xe8];
    if (!eld_rd(obj+0x13970, &h, sizeof h) || !eld_rd(h.table, rows, sizeof rows) ||
        !eld_rd(h.applied, active, sizeof active)) return 0;
    // The startup copy initializes the last record from row 3. Only
    // after the first engine refresh does it match the requested row 0.
    // Observe this marker without changing the hidden selector.
    if (!reset && (h.requested[13] || h.last[13] || memcmp(active+0xcc, rows+0x3e4, 28))) return 0;
    // main+1834a58 skips the per-frame copy of saved selectors when this
    // byte is set. Only release a hold that this session acquired.
    static uint64_t held;
    if ((held && held != obj) || (uint8_t)h.flags != (held != 0)) return 0;
    static uint8_t defaults[13];
    uint8_t *hold = (uint8_t *)(uintptr_t)(obj + 0x139e0);
    if (reset && held) set = defaults;
    for (int k = 0; k < 13; ++k) {
        unsigned v = h.requested[k];
        if (v > 4 || (set && set[k] > 4)) return 0;
        if (!reset && (h.last[k] != v ||
            memcmp(active + fields[k].dst, rows + fields[k].src + fields[k].size*v, fields[k].size))) return 0;
        current[k] = (uint8_t)v;
    }
    if (!set) return held ? 1 : 2; // distinguish overrides from original settings
    if (!held) {
        if (!memcmp(current, set, 13)) return 1;
        memcpy(defaults, current, 13);
        uint8_t zero = 0;
        dm_guest_write_prepare(hold, 1);
        if (!__atomic_compare_exchange_n(hold, &zero, 1, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return 0;
        held = obj;
    }
    for (int k = 0; k < 13; ++k) {
        if (current[k] == set[k]) continue;
        uint32_t *p = (uint32_t *)(uintptr_t)(obj + 0x139a8 + 4*k);
        dm_guest_write_prepare(p, 4);
        __atomic_store_n(p, set[k], __ATOMIC_RELEASE);
    }
    if (!memcmp(set, defaults, 13)) {
        dm_guest_write_prepare(hold, 1);
        __atomic_store_n(hold, 0, __ATOMIC_RELEASE);
        held = 0;
    }
    return 1;
}

// The options Lighter graphics and Balanced graphics, or DM_ER_GRAPHICS=<13 digits, 0 lowest to 4> in the game's own order: texture filter, antialiasing, ambient occlusion, depth of field, motion blur,
// shadows, lighting, effects, decals, reflections, water, shaders, volumetrics. Asked for once the game has read its own, and again until it has taken them
void eld_frame(uint64_t frame) {   // the replay thread, as a frame begins
    static int state; static const char *e; static uint8_t want[13]; uint8_t cur[13];
    if (state < 0) return;
    if (!state) {
        const char *id = dm_main_build(); if (!*id) return;
        e = getenv("DM_ER_GRAPHICS"); if (!e || !*e) e = getenv("DM_ER_LIGHT") ? "2000000000000" : getenv("DM_ER_PERF") ? "2110012221122" : getenv("DM_ER_BALANCED") ? "2222222222222" : NULL;
        if (strcmp(id, BUILD) || !e || strlen(e) != 13 || strspn(e, "01234") != 13) { state = -1; return; }
        for (int k = 0; k < 13; k++) want[k] = (uint8_t)(e[k] - '0');
        state = 1;
    }
    if (frame % 15) return;
    int r = quality(cur, NULL, 0);
    if (!r) return;
    if (!memcmp(cur, want, 13)) { LOG("ELDEN RING graphics: %.13s in use at frame %llu", e, (unsigned long long)frame); state = -1; return; }
    if (state++ > 40) { LOG("[RED] ELDEN RING graphics: the game did not take %.13s: its own settings stay", e); quality(cur, NULL, 1); state = -1; return; }
    quality(cur, want, 0);
}

// CSFlipper's ten frame times in seconds (its 40 fps cap docked, 30 handheld), which hle_fpslock.c sets by fps_target. Banana Native looks for the table as a pack is made (fps_target.py
// fromsoft_flipper_table, GPL); here it is this build's place, checked, because a change of the rewriter's files has every pack of every game made again
static void elden_flipper(module_t *m) {
    const uint64_t at = 0x344aa70; if (m->fromsoft_flipper_table || at + 40 > m->data_off) return;
    uint32_t t[10]; memcpy(t, m->base + at, sizeof t);
    if (t[0] != 0x3d088889 || t[1] != 0x3c888889 || t[8] != 0x3c088889 || t[9] != 0x3ccccccd) { LOG("[RED] ELDEN RING: no frame times at main+%#llx: its own frame rate caps stay", (unsigned long long)at); return; }
    m->fromsoft_flipper_table = at; m->fromsoft_flipper_count = 10;
}

int eld_apply(module_t *m) {   // loader.c, main's code before the game starts
    if (strcmp(m->name, "main") || m->nro || strcmp(m->build_id, BUILD)) return 0;
    elden_resolution(m);
    elden_cutscene_guard(m);
    elden_shadow_guard(m);
    elden_binding_guard(m);
    elden_flipper(m);
    return 1;
}
