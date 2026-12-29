// SPDX-License-Identifier: MIT
// Optional read-only live telemetry bridge for the dual-screen companion (0400486024DEC000, main v131072).
// Reads gmd::GameDataMgr safely through plat_mem_read() (never writes guest memory, never faults).
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include "wide_shape.h"
#include "oot_mapsel.h"
#include "bntx_pics.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OOT_COMP_BUILD "e0f3ccfaf50065ae4ea01eb5aeb13b1a"
#define OOT_GDM_PTR_OFF 0x4e842a8ull
#define OOT_GDM_INT_ARR 0xd8ull
#define OOT_INT_STRIDE  0x28ull
#define OOT_INT_VAL_OFF 0x1cull

// Verified MurmurHash3 (seed 0) keys from progress.sav / GameDataList.Product.110.byml
#define HASH_RUPEE     0xa77921d7u   // PlayerStatus.CurrentRupee (Int index 962)
#define HASH_AREA_ERA  0x1d6189dau   // Current area + era (e.g. Graveyard_Adult, Market_Child)
#define HASH_AREA_NAME 0x64e56387u   // Current area short name (e.g. Market, KokiriForest)
#define HASH_POS_MAIN  0xc884818du   // Player/world Vector3 position
#define HASH_POS_ALT   0x960ad56au   // Secondary Vector3 position
#define HASH_YAW       0x1ea93bd8u   // Player yaw (radians, Float table)

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_cached_mgr;
static uint64_t g_str64_ptr;
static uint64_t g_vec3_ptr;
static uint64_t g_area_addr;
static int      g_area_locked_live;
static uint64_t g_pos_addr;
static uint64_t g_dir_addr;
static uint64_t g_yaw_addr;
static uint8_t  g_str64_prev[0x2400];
static int      g_str64_have_prev;
static int      g_str64_dumped;
static uint8_t  g_vec3_prev[0x1000];
static int      g_vec3_have_prev;
static int      g_discover_ticks;
static float    g_last_pos[3];
static int      g_have_last_pos;
static float    g_est_yaw;
static int g_logged;
static int g_first_poll_logged;
static int g_diag_count;
static int g_diag_polls;
static _Atomic uint32_t g_mini_w, g_mini_h;
static _Atomic uint64_t g_cam_seq;
static _Atomic uint32_t g_cam_x_bits, g_cam_y_bits, g_cam_z_bits, g_cam_yaw_bits;
static _Atomic int g_cam_logged;
static _Atomic uint64_t g_uv_frame;
static _Atomic uint32_t g_uv_u_bits, g_uv_v_bits, g_uv_yaw_bits;
static _Atomic int g_uv_logged;
static _Atomic int g_live_sk = -1;

// 2-frame spike/glitch filter + EMA smoothing for live camera coordinates (prevents stray overworld/HUD camera flashes)
static int   g_cam_have_filt;
static float g_cam_fx, g_cam_fy, g_cam_fz, g_cam_fyaw;
static float g_cam_px, g_cam_py, g_cam_pz;
static int   g_cam_pcount;

// Latest RomFS map texture opened by the game (e.g. Mini_LakeHylia_Adult_00.bntx.zs -> "LakeHylia_Adult")
static pthread_mutex_t g_fs_area_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_fs_area[64];
static char g_fs_map_path[128];
static mapsel g_mapsel;   // under g_fs_area_mu
static uint64_t g_fs_area_seq;
static char g_last_str64_area[64];
static uint64_t g_str64_change_seq;
static _Atomic uint64_t g_area_event_seq;

static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

void oot_note_romfs_map(const char *path) {
    if (!path) return;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (!strncmp(base, "Mini_", 5)) base += 5;
    // Strip trailing _00.bntx.zs / _All.bntx.zs / _State00_All.bntx.zs / .bntx.zs
    char clean[64];
    snprintf(clean, sizeof clean, "%s", base);
    char *dot = strstr(clean, ".bntx");
    if (dot) *dot = 0;
    char *st = strstr(clean, "_State");
    if (st) *st = 0;
    size_t len = strlen(clean);
    if (len > 4 && !strcmp(clean + len - 4, "_All")) clean[len - 4] = 0;
    else if (len > 3 && clean[len - 3] == '_' && clean[len - 2] >= '0' && clean[len - 2] <= '9' && clean[len - 1] >= '0' && clean[len - 1] <= '9')
        clean[len - 3] = 0;
    if (strlen(clean) < 3) return;
    // Ignore generic UI icons or minimap mask/frame assets
    if (!strncmp(clean, "Icon", 4) || !strncmp(clean, "Frame", 5) || !strncmp(clean, "Mask", 4) || !strncmp(clean, "Bg", 2)) return;
    // Build full RomFS relative map path (preferring non-Mini high-res twin, e.g. KakarikoVillage_Adult_01.bntx.zs)
    char rel_map[128] = "";
    const char *ui = strstr(path, "UI/CustomTex/Map/");
    if (ui) {
        const char *sl = strrchr(ui, '/');
        if (sl && !strncmp(sl + 1, "Mini_", 5)) {
            int dirlen = (int)(sl - ui + 1);
            snprintf(rel_map, sizeof rel_map, "%.*s%s", dirlen, ui, sl + 6);
        } else {
            snprintf(rel_map, sizeof rel_map, "%s", ui);
        }
    }
    pthread_mutex_lock(&g_fs_area_mu);
    if (rel_map[0]) snprintf(g_fs_map_path, sizeof g_fs_map_path, "%s", rel_map);
    mapsel_open(&g_mapsel, clean, rel_map[0] ? rel_map : g_fs_map_path);
    if (strcmp(g_fs_area, clean) != 0) {
        snprintf(g_fs_area, sizeof g_fs_area, "%s", clean);
        g_fs_area_seq = atomic_fetch_add(&g_area_event_seq, 1) + 1;
        LOG("oot companion: fs map area -> '%s' (from %s)", clean, base);
    }
    pthread_mutex_unlock(&g_fs_area_mu);
}

// The texture the game's minimap pane shows this frame (vka_draw.c): back on one seen before, its area is the current one again, though no file was opened
void oot_note_minimap_tex(uint64_t serial) {
    pthread_mutex_lock(&g_fs_area_mu);
    uint64_t was = g_mapsel.cur;
    const mapsel_ent *e = mapsel_frame(&g_mapsel, serial);
    if (e) {
        int moved = strcmp(g_fs_area, e->area) != 0;
        if (moved || g_fs_area_seq < g_str64_change_seq) {
            snprintf(g_fs_area, sizeof g_fs_area, "%s", e->area); snprintf(g_fs_map_path, sizeof g_fs_map_path, "%s", e->path);
            g_fs_area_seq = atomic_fetch_add(&g_area_event_seq, 1) + 1;
        }
        LOG("oot companion: minimap texture %llu -> '%s'%s", (unsigned long long)serial, e->area, moved ? " (the map kept from before)" : "");
    } else if (g_mapsel.cur != was) LOG("oot companion: minimap texture %llu: its map file was not seen", (unsigned long long)serial);
    pthread_mutex_unlock(&g_fs_area_mu);
}

void oot_set_live_camera(float x, float y, float z, float yaw, uint64_t frame) {
    if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw)) return;
    // Reject static HUD/portrait preview camera at (0, 1.5, 3.0) and extreme out-of-world values
    if (fabsf(x) < 0.15f && fabsf(y - 1.5f) < 0.25f && fabsf(z - 3.0f) < 0.25f) return;
    if (fabsf(x) > 25000.0f || fabsf(y) > 10000.0f || fabsf(z) > 25000.0f) return;

    if (!g_cam_have_filt) {
        g_cam_fx = x; g_cam_fy = y; g_cam_fz = z; g_cam_fyaw = yaw;
        g_cam_have_filt = 1;
        g_cam_pcount = 0;
    } else {
        float dist = hypotf(x - g_cam_fx, z - g_cam_fz);
        if (dist > 45.0f) {
            // Require 3 consecutive agreeing frames before accepting a large jump (warp / area load); blocks 1-frame stray HUD cameras!
            if (g_cam_pcount > 0 && hypotf(x - g_cam_px, z - g_cam_pz) < 15.0f) {
                g_cam_pcount++;
                g_cam_px = x; g_cam_py = y; g_cam_pz = z;
                if (g_cam_pcount >= 3) {
                    g_cam_fx = x; g_cam_fy = y; g_cam_fz = z; g_cam_fyaw = yaw;
                    g_cam_pcount = 0;
                } else {
                    return;
                }
            } else {
                g_cam_px = x; g_cam_py = y; g_cam_pz = z;
                g_cam_pcount = 1;
                return;
            }
        } else {
            g_cam_pcount = 0;
            g_cam_fx += (x - g_cam_fx) * 0.35f;
            g_cam_fy += (y - g_cam_fy) * 0.35f;
            g_cam_fz += (z - g_cam_fz) * 0.35f;
            float dy = yaw - g_cam_fyaw;
            while (dy > 3.14159265f) dy -= 6.2831853f;
            while (dy < -3.14159265f) dy += 6.2831853f;
            g_cam_fyaw += dy * 0.40f;
        }
    }
    atomic_store_explicit(&g_cam_x_bits, f2u(g_cam_fx), memory_order_relaxed);
    atomic_store_explicit(&g_cam_y_bits, f2u(g_cam_fy), memory_order_relaxed);
    atomic_store_explicit(&g_cam_z_bits, f2u(g_cam_fz), memory_order_relaxed);
    atomic_store_explicit(&g_cam_yaw_bits, f2u(g_cam_fyaw), memory_order_relaxed);
    atomic_store_explicit(&g_cam_seq, frame ? frame : 1ull, memory_order_release);
    if (!atomic_exchange(&g_cam_logged, 1)) {
        LOG("oot companion: live 60fps camera lock f=%llu pos=(%.2f, %.2f, %.2f) yaw=%.3f",
            (unsigned long long)frame, g_cam_fx, g_cam_fy, g_cam_fz, g_cam_fyaw);
    }
}

void oot_set_live_uv(float u, float v, float yaw, uint64_t frame) {
    if (!isfinite(u) || !isfinite(v) || !isfinite(yaw)) return;
    if (u < -0.1f || u > 1.1f || v < -0.1f || v > 1.1f) return;
    atomic_store_explicit(&g_uv_u_bits, f2u(u), memory_order_relaxed);
    atomic_store_explicit(&g_uv_v_bits, f2u(v), memory_order_relaxed);
    atomic_store_explicit(&g_uv_yaw_bits, f2u(yaw), memory_order_relaxed);
    atomic_store_explicit(&g_uv_frame, frame ? frame : 1ull, memory_order_release);
    if (!atomic_exchange(&g_uv_logged, 1)) {
        LOG("oot companion: live 1:1 minimap UV lock f=%llu uv=(%.4f, %.4f) yaw=%.3f",
            (unsigned long long)frame, u, v, yaw);
    }
}

void oot_minimap_dims(uint32_t *w, uint32_t *h) {
    if (w) *w = atomic_load(&g_mini_w);
    if (h) *h = atomic_load(&g_mini_h);
}

void oot_get_live_cam(float *x, float *y, float *z) {
    if (x) *x = u2f(atomic_load_explicit(&g_cam_x_bits, memory_order_relaxed));
    if (y) *y = u2f(atomic_load_explicit(&g_cam_y_bits, memory_order_relaxed));
    if (z) *z = u2f(atomic_load_explicit(&g_cam_z_bits, memory_order_relaxed));
}

static void probe_minimap_tex_dims(void) {
    if (atomic_load(&g_mini_w)) return;
    extern uint8_t *dm_romfs_read_decompressed(const char *rel_path, size_t *out_size) __attribute__((weak));
    if (!dm_romfs_read_decompressed) return;
    size_t sz = 0;
    uint8_t *d = dm_romfs_read_decompressed("UI/CustomTex/Map/Field/Mini_HyruleField_Adult_00.bntx.zs", &sz);
    if (!d) return;
    if (sz >= 0x38 && memcmp(d, "BNTX", 4) == 0) {
        uint64_t arr_off = 0, boff = 0;
        memcpy(&arr_off, d + 0x28, 8);
        if (arr_off + 8 <= sz) memcpy(&boff, d + arr_off, 8);
        if (boff + 0x30 <= sz && memcmp(d + boff, "BRTI", 4) == 0) {
            uint32_t w = 0, h = 0;
            memcpy(&w, d + boff + 0x24, 4);
            memcpy(&h, d + boff + 0x28, 4);
            if (w > 0 && h > 0) {
                atomic_store(&g_mini_w, w);
                atomic_store(&g_mini_h, h);
                LOG("oot companion: mini_tex_dim=%ux%u", w, h);
            }
        }
    }
    free(d);
}

static int rd_u32(uint64_t a, uint32_t *v) { return a >= 0x10000ull && !plat_mem_read(a, v, 4); }
static int rd_u64(uint64_t a, uint64_t *v) { return a >= 0x10000ull && !plat_mem_read(a, v, 8); }
static int rd_i32(uint64_t a, int32_t *v)  { return a >= 0x10000ull && !plat_mem_read(a, v, 4); }
static int rd_int_rec(uint64_t arr, uint32_t idx, int32_t *out) {
    return rd_i32(arr + (uint64_t)idx * OOT_INT_STRIDE + OOT_INT_VAL_OFF, out);
}

static int valid_area_str(const char *s, size_t n) {
    size_t len = 0;
    while (len < n && s[len]) {
        unsigned char c = (unsigned char)s[len];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '/' || c == '-'))
            return 0;
        len++;
    }
    return len >= 3 && len < n;
}

static int looks_like_area(const char *s) {
    static const char *const kw[] = {
        "Hyrule", "Market", "Graveyard", "Kokiri", "Kakariko", "Zora", "Goron",
        "Lake", "Gerudo", "DeathMountain", "Temple", "DreamWorld", "LostWoods",
        "Deku", "Dodongo", "Jabu", "Forest", "Fire", "Water", "Shadow", "Spirit",
        "IceCavern", "Well", "Ranch", "Castle", "Colossus", "Wasteland", "_Adult", "_Child", ".bcett"
    };
    for (size_t i = 0; i < sizeof kw / sizeof kw[0]; i++) {
        if (strstr(s, kw[i])) return 1;
    }
    return 0;
}

static int has_era_suffix(const char *s) {
    size_t l = strlen(s);
    return (l > 6 && !strcmp(s + l - 6, "_Adult"))
        || (l > 6 && !strcmp(s + l - 6, "_Child"));
}

static void probe_live_area_and_pos(void) {
    // 1. Scan & diff String64 table (+0x618, 54 entries) for live AREA_ERA or live-changing area string
    if (g_str64_ptr && (g_discover_ticks % 2 == 0) && (!g_area_locked_live || !g_str64_dumped)) {
        uint8_t raw[0x2400];
        if (!plat_mem_read(g_str64_ptr, raw, sizeof raw)) {
            // One-shot dump of non-empty String64 entries ~6s after save load for exact verification
            if (!g_str64_dumped && g_discover_ticks >= 12) {
                g_str64_dumped = 1;
                char list[480] = "";
                int ll = 0;
                for (size_t p = 0; p + 8 < sizeof raw && ll < (int)sizeof list - 48; p += 4) {
                    if (raw[p] >= 'A' && raw[p] <= 'Z' && (p == 0 || raw[p - 1] == 0)
                        && valid_area_str((const char *)(raw + p), 64)) {
                        char tmp[65];
                        memcpy(tmp, raw + p, 64);
                        tmp[64] = 0;
                        if (strlen(tmp) >= 4) {
                            ll += snprintf(list + ll, sizeof list - (size_t)ll, " +%#zx:'%s'", p, tmp);
                            p += (strlen(tmp) + 3) & ~3u;
                        }
                    }
                }
                if (ll > 0) LOG("oot companion: str64 entries:%s", list);
            }

            // Pass A (preferred): exact AREA_ERA suffix (*_Adult / *_Child, no '/')
            if (!g_area_locked_live) {
                for (size_t p = 0; p + 16 < sizeof raw; p += 4) {
                    if (raw[p] >= 'A' && raw[p] <= 'Z' && (p == 0 || raw[p - 1] == 0)
                        && valid_area_str((const char *)(raw + p), 64)) {
                        char tmp[65];
                        memcpy(tmp, raw + p, 64);
                        tmp[64] = 0;
                        if (has_era_suffix(tmp) && !strchr(tmp, '/')) {
                            g_area_addr = g_str64_ptr + p;
                            g_area_locked_live = 1;
                            LOG("oot companion: locked live area @ +0x%zx ('%s')", p, tmp);
                            break;
                        }
                    }
                }
            }

            // Pass B: detect any non-path area string that CHANGED from one valid area to another
            if (!g_area_locked_live && g_str64_have_prev) {
                for (size_t p = 0; p + 16 < sizeof raw; p += 4) {
                    if (raw[p] >= 'A' && raw[p] <= 'Z' && (p == 0 || raw[p - 1] == 0)
                        && valid_area_str((const char *)(raw + p), 64)) {
                        char cur_s[65], prev_s[65];
                        memcpy(cur_s, raw + p, 64); cur_s[64] = 0;
                        memcpy(prev_s, g_str64_prev + p, 64); prev_s[64] = 0;
                        if (prev_s[0] != 0 && strcmp(cur_s, prev_s) != 0
                            && !strchr(cur_s, '/') && !strchr(prev_s, '/')
                            && looks_like_area(cur_s)) {
                            g_area_addr = g_str64_ptr + p;
                            g_area_locked_live = 1;
                            LOG("oot companion: locked live-changing area @ +0x%zx ('%s' -> '%s')", p, prev_s, cur_s);
                            break;
                        }
                    }
                }
            }

            memcpy(g_str64_prev, raw, sizeof raw);
            g_str64_have_prev = 1;
        }
    }

    // 2. Snapshot-diff Vector3 table (+0x3d8, 26 entries) to lock onto Link's true 3D moving (x, y, z)
    if (!g_pos_addr && g_vec3_ptr) {
        uint8_t cur[0x1000];
        if (!plat_mem_read(g_vec3_ptr, cur, sizeof cur)) {
            if (g_vec3_have_prev) {
                for (size_t p = 0; p + 12 <= sizeof cur; p += 4) {
                    float a[3], b[3];
                    memcpy(a, g_vec3_prev + p, 12);
                    memcpy(b, cur + p, 12);
                    if (!isfinite(a[0]) || !isfinite(a[1]) || !isfinite(a[2])) continue;
                    if (!isfinite(b[0]) || !isfinite(b[1]) || !isfinite(b[2])) continue;
                    if (fabsf(b[0]) > 5000.0f || fabsf(b[1]) > 5000.0f || fabsf(b[2]) > 5000.0f) continue;
                    if (fabsf(a[0]) > 5000.0f || fabsf(a[1]) > 5000.0f || fabsf(a[2]) > 5000.0f) continue;
                    // Reject 1D counters/timers and unit direction vectors (len ~= 1.0): require true 3D world position
                    if (fabsf(b[0]) < 0.01f || fabsf(b[2]) < 0.01f) continue;
                    float len = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
                    if (len < 1.5f || fabsf(len - 1.0f) < 0.12f) continue;
                    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
                    float dh = hypotf(dx, dz);
                    if (fabsf(dx) >= 0.02f && fabsf(dz) >= 0.02f && dh >= 0.08f && dh <= 60.0f && fabsf(dy) <= 40.0f) {
                        g_pos_addr = g_vec3_ptr + p;
                        LOG("oot companion: locked live pos @ +0x%zx (%.2f, %.2f, %.2f)", p, b[0], b[1], b[2]);
                        break;
                    }
                }
            }
            memcpy(g_vec3_prev, cur, sizeof cur);
            g_vec3_have_prev = 1;
        }
    }
    g_discover_ticks++;
}

// One-time discovery of String64 (area) / Vector3 (pos) buffers inside GameDataMgr
static void discover_tables(uint64_t mgr, uint64_t int_arr) {
    g_cached_mgr = mgr;
    g_str64_ptr = 0;
    g_vec3_ptr = 0;
    g_area_addr = 0;
    g_area_locked_live = 0;
    g_pos_addr = 0;
    g_dir_addr = 0;
    g_yaw_addr = 0;
    g_str64_have_prev = 0;
    g_str64_dumped = 0;
    g_vec3_have_prev = 0;
    g_discover_ticks = 0;
    g_have_last_pos = 0;

    // Verified GameDataMgr buffer pointers for v131072: +0x3d8 = Vector3(26), +0x618 = String64(54)
    // Verified AREA_ERA live string offset in String64: +0x206c (e.g. HyruleField_Adult, Market_Adult)
    // Verified live player Vector3 position (+0x38) and unit facing vector (+0x664) in Vector3 table
    rd_u64(mgr + 0x3d8ull, &g_vec3_ptr);
    rd_u64(mgr + 0x618ull, &g_str64_ptr);
    if (g_vec3_ptr) {
        g_pos_addr = g_vec3_ptr + 0x38ull;
        g_dir_addr = g_vec3_ptr + 0x664ull;
    }
    if (g_str64_ptr) {
        g_area_addr = g_str64_ptr + 0x206cull;
        g_area_locked_live = 1;
    }
    probe_live_area_and_pos();

    if (!g_logged) {
        g_logged = 1;
        LOG("oot companion: GameDataMgr=%#llx int_arr=%#llx vec3=%#llx str64=%#llx area=%#llx",
            (unsigned long long)mgr, (unsigned long long)int_arr,
            (unsigned long long)g_vec3_ptr, (unsigned long long)g_str64_ptr,
            (unsigned long long)g_area_addr);
        extern void dm_romfs_log_map_assets(void) __attribute__((weak));
        if (dm_romfs_log_map_assets) dm_romfs_log_map_assets();
        probe_minimap_tex_dims();
    }
}

__attribute__((visibility("default")))
void nxhost_oot_telemetry(char *buf, size_t n) {
    if (!buf || n < 2) return;
    buf[0] = 0;
    if (!g_first_poll_logged) {
        g_first_poll_logged = 1;
        LOG("oot companion: telemetry bridge active (build=%s)", dm_main_build());
    }
    if (strcmp(dm_main_build(), OOT_COMP_BUILD)) return;
    uint8_t *base = ws_main_base();
    if (!base) return;

    uint64_t mgr = 0, int_arr = 0;
    int ok_mgr = rd_u64((uint64_t)(uintptr_t)(base + OOT_GDM_PTR_OFF), &mgr);
    int ok_arr = (ok_mgr && mgr) ? rd_u64(mgr + OOT_GDM_INT_ARR, &int_arr) : 0;

    int32_t rupees = -1, life = -1, max_life = -1, magic = 0, max_magic = 0;
    int32_t arr = 0, bmb = 0, chu = 0, nut = 0, sed = 0, stk = 0, bean = 0, scrub = 0, sk = -1;
    int ok_vals = (ok_arr && int_arr)
        && rd_int_rec(int_arr, 962, &rupees)
        && rd_int_rec(int_arr, 963, &life)
        && rd_int_rec(int_arr, 964, &max_life);

    if (!ok_vals || max_life <= 0 || max_life > 4000 || rupees < 0 || rupees > 999999) {
        g_diag_polls++;
        if (g_diag_count < 4 && (g_diag_polls == 6 || g_diag_polls == 25 || g_diag_polls == 60 || g_diag_polls == 120)) {
            g_diag_count++;
            if (ok_arr && int_arr) rd_int_rec(int_arr, 1065, &sk);
            LOG("oot companion: probe#%d base=%p ok_mgr=%d mgr=%#llx ok_arr=%d int_arr=%#llx ok_vals=%d r=%d l=%d ml=%d sk=%d",
                g_diag_count, (void *)base, ok_mgr, (unsigned long long)mgr,
                ok_arr, (unsigned long long)int_arr, ok_vals, rupees, life, max_life, sk);
        }
        return;
    }
    rd_int_rec(int_arr, 965, &magic);
    rd_int_rec(int_arr, 967, &max_magic);
    rd_int_rec(int_arr, 1006, &arr);
    rd_int_rec(int_arr, 1007, &bmb);
    rd_int_rec(int_arr, 1011, &chu);
    rd_int_rec(int_arr, 1019, &nut);
    rd_int_rec(int_arr, 1020, &sed);
    rd_int_rec(int_arr, 1021, &stk);
    rd_int_rec(int_arr, 1032, &bean);
    rd_int_rec(int_arr, 1057, &scrub);
    rd_int_rec(int_arr, 1065, &sk);
    if (sk >= 0 && sk <= 100) atomic_store_explicit(&g_live_sk, sk, memory_order_relaxed);

    uint64_t area_addr = 0, pos_addr = 0, dir_addr = 0, yaw_addr = 0;
    pthread_mutex_lock(&g_lock);
    if (g_cached_mgr != mgr) {
        discover_tables(mgr, int_arr);
    } else {
        // Retry late-allocated GameDataMgr tables (e.g. when str64=0 on early boot)
        if (!g_vec3_ptr && rd_u64(mgr + 0x3d8ull, &g_vec3_ptr) && g_vec3_ptr) {
            g_pos_addr = g_vec3_ptr + 0x38ull;
            g_dir_addr = g_vec3_ptr + 0x664ull;
            LOG("oot companion: late-locked vec3=%#llx", (unsigned long long)g_vec3_ptr);
        }
        if (!g_str64_ptr && rd_u64(mgr + 0x618ull, &g_str64_ptr) && g_str64_ptr) {
            g_area_addr = g_str64_ptr + 0x206cull;
            g_area_locked_live = 1;
            LOG("oot companion: late-locked str64=%#llx area=%#llx",
                (unsigned long long)g_str64_ptr, (unsigned long long)g_area_addr);
        }
        if (!g_area_locked_live || !g_pos_addr || !g_str64_dumped) probe_live_area_and_pos();
    }
    area_addr = g_area_addr;
    pos_addr = g_pos_addr;
    dir_addr = g_dir_addr;
    yaw_addr = g_yaw_addr;
    pthread_mutex_unlock(&g_lock);

    char area[64] = "";
    if (area_addr && !plat_mem_read(area_addr, area, sizeof area - 1)) {
        area[sizeof area - 1] = 0;
        if (!valid_area_str(area, sizeof area)) area[0] = 0;
    }
    if (area[0] && strcmp(area, g_last_str64_area) != 0) {
        snprintf(g_last_str64_area, sizeof g_last_str64_area, "%s", area);
        g_str64_change_seq = atomic_fetch_add(&g_area_event_seq, 1) + 1;
        LOG("oot companion: area -> '%s'", area);
        extern void vka_tex_seen_area(const char *area) __attribute__((weak));
        if (vka_tex_seen_area) vka_tex_seen_area(area);   // (the textures an arrival makes are remembered by area: vka_tex.c "Seen at an arrival")
    }
    // Prefer the most recent RomFS map texture opened by the game (e.g. Mini_LakeHylia_Adult_00) when
    // it fired more recently than str64 changed, or when str64 stays on a parent zone like HyruleField!
    char fs_map[128] = "";
    pthread_mutex_lock(&g_fs_area_mu);
    if (g_fs_area[0] && (g_fs_area_seq > g_str64_change_seq || !area[0])) {
        snprintf(area, sizeof area, "%s", g_fs_area);
    }
    if (g_fs_map_path[0] && g_fs_area_seq >= g_str64_change_seq) {
        snprintf(fs_map, sizeof fs_map, "%s", g_fs_map_path);
    }
    pthread_mutex_unlock(&g_fs_area_mu);
    int pos_ok = 0;
    float pos[3] = {0, 0, 0}, yaw = g_est_yaw;
    // Prefer real-time 60 FPS camera world position + yaw extracted directly from the live render view matrix (u9).
    if (atomic_load_explicit(&g_cam_seq, memory_order_acquire) != 0) {
        pos[0] = u2f(atomic_load_explicit(&g_cam_x_bits, memory_order_relaxed));
        pos[1] = u2f(atomic_load_explicit(&g_cam_y_bits, memory_order_relaxed));
        pos[2] = u2f(atomic_load_explicit(&g_cam_z_bits, memory_order_relaxed));
        yaw    = u2f(atomic_load_explicit(&g_cam_yaw_bits, memory_order_relaxed));
        if (isfinite(pos[0]) && isfinite(pos[1]) && isfinite(pos[2]) && isfinite(yaw)) {
            pos_ok = 1;
            g_est_yaw = yaw;
        }
    }
    if (!pos_ok) {
        if (dir_addr) {
            float dir[3] = {0, 0, 0};
            if (!plat_mem_read(dir_addr, dir, sizeof dir)
                && isfinite(dir[0]) && isfinite(dir[2])
                && hypotf(dir[0], dir[2]) > 0.1f && hypotf(dir[0], dir[2]) < 1.5f) {
                g_est_yaw = atan2f(dir[0], dir[2]);
                yaw = g_est_yaw;
            }
        }
        if (pos_addr && !plat_mem_read(pos_addr, pos, sizeof pos)
            && isfinite(pos[0]) && isfinite(pos[1]) && isfinite(pos[2])) {
            pos_ok = 1;
            if (g_have_last_pos) {
                float dx = pos[0] - g_last_pos[0], dz = pos[2] - g_last_pos[2];
                if (!dir_addr && hypotf(dx, dz) > 0.05f && hypotf(dx, dz) < 100.0f) {
                    g_est_yaw = atan2f(dx, dz);
                    yaw = g_est_yaw;
                }
            }
            g_last_pos[0] = pos[0]; g_last_pos[1] = pos[1]; g_last_pos[2] = pos[2];
            g_have_last_pos = 1;
        }
        if (yaw_addr && !plat_mem_read(yaw_addr, &yaw, sizeof yaw) && !isfinite(yaw)) {
            yaw = g_est_yaw;
        }
    }

    int uv_ok = 0;
    float uv_u = 0.5f, uv_v = 0.5f, uv_yaw = yaw;
    uint64_t uv_f = atomic_load_explicit(&g_uv_frame, memory_order_acquire);
    uint64_t cam_f = atomic_load_explicit(&g_cam_seq, memory_order_acquire);
    if (uv_f != 0 && (cam_f == 0 || cam_f <= uv_f + 90)) {
        float uu = u2f(atomic_load_explicit(&g_uv_u_bits, memory_order_relaxed));
        float vv = u2f(atomic_load_explicit(&g_uv_v_bits, memory_order_relaxed));
        float yy = u2f(atomic_load_explicit(&g_uv_yaw_bits, memory_order_relaxed));
        if (isfinite(uu) && isfinite(vv) && isfinite(yy) && uu >= -0.05f && uu <= 1.05f && vv >= -0.05f && vv <= 1.05f) {
            uv_ok = 1;
            uv_u = uu;
            uv_v = vv;
            uv_yaw = yy;
        }
    }

    snprintf(buf, n,
        "ok=1 rupees=%d life=%d max_life=%d magic=%d max_magic=%d sk=%d "
        "arr=%d bmb=%d chu=%d nut=%d sed=%d stk=%d bean=%d scrub=%d "
        "pos_ok=%d x=%.2f y=%.2f z=%.2f yaw=%.3f uv_ok=%d u=%.4f v=%.4f uv_yaw=%.3f area=%s map=%s",
        rupees, life, max_life, magic, max_magic, sk,
        arr, bmb, chu, nut, sed, stk, bean, scrub,
        pos_ok, pos[0], pos[1], pos[2], yaw, uv_ok, uv_u, uv_v, uv_yaw, area, fs_map);
}

static uint16_t rd_le16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t rd_le32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd_le64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

// The file named part in a SARC archive (the game's .blarc layouts): its bytes in d, or NULL
static const uint8_t *sarc_file(const uint8_t *d, size_t sz, const char *part, size_t *n) {
    if (sz < 0x40 || memcmp(d, "SARC", 4)) return NULL;
    uint32_t at = rd_le16(d + 4), data = rd_le32(d + 0xc), cnt = rd_le16(d + at + 6); uint64_t names = (uint64_t)at + 0xc + 16ull * cnt + 8;
    if (names >= sz || data >= sz) return NULL;
    for (uint32_t i = 0; i < cnt; i++) {
        const uint8_t *e = d + at + 0xc + 16 * i; uint64_t nm = names + 4ull * (rd_le32(e + 4) & 0xffffff); uint32_t s = rd_le32(e + 8), z = rd_le32(e + 12);
        if (nm + strlen(part) + 1 > sz || strcmp((const char *)d + nm, part)) continue;
        if (z < s || (uint64_t)data + z > sz) return NULL;
        *n = z - s; return d + data + s;
    }
    return NULL;
}

// One file of the player's own copy, unpacked, for a companion's look (its fonts and icons): "<file>" or "<archive>#<file in it>" is written to out_path, whole or not at all.
// Returns its size, below 0 when there is none
__attribute__((visibility("default")))
long nxhost_game_unpack(const char *rel, const char *out_path) {
    extern uint8_t *dm_romfs_read_decompressed(const char *rel_path, size_t *out_size) __attribute__((weak));
    if (!rel || !rel[0] || !out_path || !out_path[0] || !dm_romfs_read_decompressed) return -1;
    char arc[256], tmp[1024]; snprintf(arc, sizeof arc, "%s", rel); char *part = strchr(arc, '#'); if (part) *part++ = 0;
    size_t sz = 0; uint8_t *d = dm_romfs_read_decompressed(arc, &sz); if (!d) return -3;
    size_t n = sz; const uint8_t *in = part ? sarc_file(d, sz, part, &n) : d; if (!in || !n) { free(d); return -14; }
    snprintf(tmp, sizeof tmp, "%s.tmp", out_path); FILE *f = fopen(tmp, "wb"); int ok = f && fwrite(in, 1, n, f) == n; if (f && fclose(f)) ok = 0; free(d);
    if (!ok || rename(tmp, out_path)) { remove(tmp); return -12; }
    LOG("companion: unpacked %s (%zu B)", rel, n);
    return (long)n;
}

static int pics_sink(void *u, const uint8_t *b, size_t n) { return bntx_pics_feed(u, b, n); }

// Several pictures of one large file of the player's own copy (a .bntx, or a layout's archive with one inside), for a companion's look: names one a line, written to out_path as bntx_pics_write says. The file is read through once in
// pieces, never held whole (Ocarina's menu pictures are 244 MB unpacked). Returns how many were found, below 0 when the file could not be read
__attribute__((visibility("default")))
int nxhost_game_pictures(const char *rel, const char *names, const char *out_path) {
    extern int dm_romfs_stream(const char *rel, int (*sink)(void *u, const uint8_t *b, size_t n), void *u) __attribute__((weak));
    if (!rel || !rel[0] || !names || !out_path || !out_path[0] || !dm_romfs_stream) return -1;
    bntx_pics *s = malloc(sizeof *s); if (!s) return -10; if (!bntx_pics_open(s, names)) { bntx_pics_close(s); free(s); return -2; }
    int r = dm_romfs_stream(rel, pics_sink, s);
    extern uint8_t *dm_romfs_read_decompressed(const char *rel_path, size_t *out_size) __attribute__((weak));
    if (r >= 0 && !s->read && s->head_n) bntx_pics_head(s);   // (a file below the head's size)
    if (r >= 0 && s->bad == 1 && s->head_n > 4 && !memcmp(s->head, "SARC", 4) && dm_romfs_read_decompressed) {   // a layout's archive: its pictures are one file inside (Splatoon Raiders)
        size_t sz = 0, n = 0; uint8_t *d = dm_romfs_read_decompressed(rel, &sz); const uint8_t *in = d ? sarc_file(d, sz, "timg/__Combined.bntx", &n) : NULL;
        bntx_pics_close(s); if (in && bntx_pics_open(s, names)) bntx_pics_feed(s, in, n); else r = -14;
        free(d); if (r >= 0 && !s->read && s->head_n) bntx_pics_head(s);
    }
    if (r < 0 || s->bad) { r = r < 0 ? (r == -14 ? r : -3) : -4; LOG("companion: no pictures of %s: %d", rel, r); goto out; }
    char tmp[1024]; snprintf(tmp, sizeof tmp, "%s.tmp", out_path); FILE *f = fopen(tmp, "wb"); r = f ? bntx_pics_write(s, f) : -11; if (f && fclose(f)) r = -12;
    if (r <= 0 || rename(tmp, out_path)) { remove(tmp); r = r < 0 ? r : -13; goto out; }
    LOG("companion: %d of %d pictures of %s", r, s->n, rel);
out:
    bntx_pics_close(s); free(s); return r;
}

// Runtime RomFS BNTX map extractor: reads rel_path (e.g. "UI/CustomTex/Map/Field/HyruleField_Adult_00.bntx.zs"),
// Zstd-decompresses, parses BRTI[0], deswizzles Switch 2 block-linear blocks, and writes an AMAP file to out_path.
// rel_path may go on into the file: "<archive>#<file in it>#<texture>" is that texture (its name without the "^" and what follows) of the BNTX in a SARC archive.
// Returns 0 on success, negative error code on failure.
__attribute__((visibility("default")))
int nxhost_oot_extract_map(const char *rel_path, const char *out_path) {
    if (!rel_path || !rel_path[0] || !out_path || !out_path[0]) return -1;
    extern uint8_t *dm_romfs_read_decompressed(const char *rel_path, size_t *out_size) __attribute__((weak));
    if (!dm_romfs_read_decompressed) return -2;

    size_t sz = 0; char arc[256], *part = NULL, *want = NULL;
    snprintf(arc, sizeof arc, "%s", rel_path);
    if ((part = strchr(arc, '#'))) { *part++ = 0; if ((want = strchr(part, '#'))) *want++ = 0; }
    uint8_t *d = dm_romfs_read_decompressed(arc, &sz);
    if (!d) return -3;
    if (part) {   // the file inside, moved to the front of the buffer
        size_t n = 0; const uint8_t *in = sarc_file(d, sz, part, &n);
        if (!in) { free(d); return -14; }
        memmove(d, in, n); sz = n;
    }
    if (sz < 0x38 || memcmp(d, "BNTX", 4) != 0) { free(d); return -4; }

    uint32_t ntex = rd_le32(d + 0x24);
    uint64_t arr_off = rd_le64(d + 0x28);
    if (ntex < 1 || arr_off + 8 > sz) { free(d); return -5; }

    uint64_t boff = rd_le64(d + arr_off);
    for (uint32_t i = 0; want && i < ntex; i++) {   // the texture of that name
        uint64_t o = arr_off + 8ull * i + 8 <= sz ? rd_le64(d + arr_off + 8ull * i) : sz; if (o > sz || sz - o < 0x78) { free(d); return -6; }
        uint64_t nm = rd_le64(d + o + 0x60); size_t l = strlen(want);
        if (nm + 2 + l < sz && !memcmp(d + nm + 2, want, l) && (!d[nm + 2 + l] || d[nm + 2 + l] == '^')) { boff = o; break; }
        if (i + 1 == ntex) { free(d); return -15; }
    }
    if (boff + 0x78 > sz || memcmp(d + boff, "BRTI", 4) != 0) { free(d); return -6; }

    const uint8_t *b = d + boff;
    uint16_t tile = rd_le16(b + 0x12);
    uint32_t fmt = rd_le32(b + 0x1C);
    uint32_t w = rd_le32(b + 0x24);
    uint32_t h = rd_le32(b + 0x28);
    uint32_t th = rd_le32(b + 0x34);
    uint64_t mip_off = rd_le64(b + 0x70);
    if (mip_off + 8 > sz) { free(d); return -7; }
    uint64_t data_off = rd_le64(d + mip_off);
    if (data_off >= sz || w == 0 || h == 0 || w > 8192 || h > 8192) { free(d); return -8; }

    uint32_t bw = 1, bh_blk = 1, bpb = 4;
    if (!bntx_fmt_info(fmt, &bw, &bh_blk, &bpb)) { free(d); return -9; }

    size_t lin_sz = 0;
    uint8_t *lin = bntx_linear(d + data_off, sz - (size_t)data_off, w, h, bw, bh_blk, bpb, th, tile, &lin_sz);
    free(d);
    if (!lin) return -10;

    char tmp_path[1024];
    snprintf(tmp_path, sizeof tmp_path, "%s.tmp", out_path);
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) { free(lin); return -11; }
    uint32_t hdr[6] = { 0x50414D41u, w, h, fmt, bw, bh_blk }; // "AMAP" LE
    int ok = fwrite(hdr, 1, sizeof hdr, fp) == sizeof hdr && fwrite(lin, 1, lin_sz, fp) == lin_sz;
    fclose(fp);
    free(lin);
    if (!ok) { remove(tmp_path); return -12; }
    if (rename(tmp_path, out_path) != 0) { remove(tmp_path); return -13; }
    LOG("oot companion: extracted %s -> %ux%u fmt=%#x (%zu B)", rel_path, w, h, fmt, lin_sz);
    return 0;
}

// ---- Runtime RomFS BYML v2-v7 reader + MapCaptureInfo / MapParam / GameDataList pin engine ----
// Reads the player's own RomFS at runtime (no game coordinates or assets bundled in the app).

static uint32_t murmur3_32_str(const char *s) {
    if (!s || !s[0]) return 0;
    size_t len = strlen(s);
    const uint8_t *data = (const uint8_t *)s;
    uint32_t h = 0;
    size_t nb = len / 4;
    for (size_t i = 0; i < nb; i++) {
        uint32_t k = rd_le32(data + i * 4);
        k *= 0xcc9e2d51u;
        k = (k << 15) | (k >> 17);
        k *= 0x1b873593u;
        h ^= k;
        h = (h << 13) | (h >> 19);
        h = h * 5u + 0xe6546b64u;
    }
    const uint8_t *tail = data + nb * 4;
    uint32_t k1 = 0;
    switch (len & 3) {
        case 3: k1 ^= (uint32_t)tail[2] << 16; /* fallthrough */
        case 2: k1 ^= (uint32_t)tail[1] << 8;  /* fallthrough */
        case 1: k1 ^= (uint32_t)tail[0];
            k1 *= 0xcc9e2d51u;
            k1 = (k1 << 15) | (k1 >> 17);
            k1 *= 0x1b873593u;
            h ^= k1;
    }
    h ^= (uint32_t)len;
    h ^= h >> 16; h *= 0x85ebca6bu;
    h ^= h >> 13; h *= 0xc2b2ae35u;
    h ^= h >> 16;
    return h;
}

typedef struct {
    const uint8_t *d;
    size_t sz;
    int be;
    uint32_t hash_off, str_off, root_off;
    uint32_t nkeys, nstrs;
} byml_doc;

typedef struct { uint8_t type; uint32_t raw; } byml_val;

static uint32_t byml_u24(const byml_doc *b, const uint8_t *p) {
    return b->be ? (((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2])
                 : ((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16));
}
static uint32_t byml_u32(const byml_doc *b, const uint8_t *p) {
    return b->be ? (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3])
                 : rd_le32(p);
}
static uint64_t byml_u64(const byml_doc *b, const uint8_t *p) {
    if (!b->be) return rd_le64(p);
    return ((uint64_t)byml_u32(b, p) << 32) | (uint64_t)byml_u32(b, p + 4);
}

static int byml_init(byml_doc *b, const uint8_t *d, size_t sz) {
    memset(b, 0, sizeof *b);
    if (!d || sz < 16) return 0;
    if (d[0] == 'Y' && d[1] == 'B') b->be = 0;
    else if (d[0] == 'B' && d[1] == 'Y') b->be = 1;
    else return 0;
    b->d = d; b->sz = sz;
    b->hash_off = byml_u32(b, d + 4);
    b->str_off  = byml_u32(b, d + 8);
    b->root_off = byml_u32(b, d + 12);
    if (b->hash_off && b->hash_off + 4 <= sz && d[b->hash_off] == 0xC2)
        b->nkeys = byml_u24(b, d + b->hash_off + 1);
    if (b->str_off && b->str_off + 4 <= sz && d[b->str_off] == 0xC2)
        b->nstrs = byml_u24(b, d + b->str_off + 1);
    return b->root_off > 0 && b->root_off + 4 <= sz;
}

static const char *byml_table_str(const byml_doc *b, uint32_t toff, uint32_t n, uint32_t idx) {
    if (!toff || idx >= n) return NULL;
    size_t pos = (size_t)toff + 4 + (size_t)idx * 4;
    if (pos + 4 > b->sz) return NULL;
    uint32_t rel = byml_u32(b, b->d + pos);
    size_t so = (size_t)toff + rel;
    if (so >= b->sz) return NULL;
    const void *nul = memchr(b->d + so, 0, b->sz - so);
    return nul ? (const char *)(b->d + so) : NULL;
}

static const char *byml_key(const byml_doc *b, uint32_t ki) { return byml_table_str(b, b->hash_off, b->nkeys, ki); }
static const char *byml_str(const byml_doc *b, byml_val v)  { return v.type == 0xA0 ? byml_table_str(b, b->str_off, b->nstrs, v.raw) : NULL; }

static int byml_dict_len(const byml_doc *b, uint32_t off) {
    if (!off || (size_t)off + 4 > b->sz || b->d[off] != 0xC1) return 0;
    uint32_t cnt = byml_u24(b, b->d + off + 1);
    if ((size_t)off + 4 + (size_t)cnt * 8 > b->sz) return 0;
    return (int)cnt;
}

static int byml_dict_entry(const byml_doc *b, uint32_t off, int idx, const char **out_key, byml_val *out_val) {
    int cnt = byml_dict_len(b, off);
    if (idx < 0 || idx >= cnt) return 0;
    size_t p = (size_t)off + 4 + (size_t)idx * 8;
    uint32_t ki = byml_u24(b, b->d + p);
    const char *k = byml_key(b, ki);
    if (!k) return 0;
    if (out_key) *out_key = k;
    if (out_val) { out_val->type = b->d[p + 3]; out_val->raw = byml_u32(b, b->d + p + 4); }
    return 1;
}

static int byml_dict_get(const byml_doc *b, uint32_t off, const char *key, byml_val *out) {
    int cnt = byml_dict_len(b, off);
    int lo = 0, hi = cnt - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        const char *mk = NULL;
        byml_val mv;
        if (!byml_dict_entry(b, off, mid, &mk, &mv)) return 0;
        int cmp = strcmp(mk, key);
        if (cmp == 0) { *out = mv; return 1; }
        if (cmp < 0) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

static int byml_arr_len(const byml_doc *b, uint32_t off) {
    if (!off || (size_t)off + 4 > b->sz || b->d[off] != 0xC0) return 0;
    uint32_t cnt = byml_u24(b, b->d + off + 1);
    size_t voff = ((size_t)off + 4 + cnt + 3) & ~(size_t)3;
    if (voff + (size_t)cnt * 4 > b->sz) return 0;
    return (int)cnt;
}

static int byml_arr_get(const byml_doc *b, uint32_t off, int idx, byml_val *out) {
    int cnt = byml_arr_len(b, off);
    if (idx < 0 || idx >= cnt) return 0;
    size_t voff = ((size_t)off + 4 + (size_t)cnt + 3) & ~(size_t)3;
    out->type = b->d[off + 4 + idx];
    out->raw = byml_u32(b, b->d + voff + (size_t)idx * 4);
    return 1;
}

static float byml_as_f32(const byml_doc *b, byml_val v, float def) {
    if (v.type == 0xD2) { float f; memcpy(&f, &v.raw, 4); return f; }
    if (v.type == 0xD1) return (float)(int32_t)v.raw;
    if (v.type == 0xD3) return (float)v.raw;
    if (v.type == 0xD6 && (size_t)v.raw + 8 <= b->sz) {
        uint64_t u = byml_u64(b, b->d + v.raw);
        double d; memcpy(&d, &u, 8); return (float)d;
    }
    return def;
}

static uint64_t byml_as_u64(const byml_doc *b, byml_val v) {
    if (v.type == 0xD5 || v.type == 0xD4) return ((size_t)v.raw + 8 <= b->sz) ? byml_u64(b, b->d + v.raw) : 0;
    if (v.type == 0xD3 || v.type == 0xD1) return (uint64_t)v.raw;
    return 0;
}

static int32_t byml_as_i32(byml_val v, int32_t def) {
    if (v.type == 0xD1 || v.type == 0xD3) return (int32_t)v.raw;
    if (v.type == 0xD0) return v.raw ? 1 : 0;
    return def;
}

typedef struct {
    char banc[48];
    float cx, cz, height;
    int8_t base_floor;
    int8_t floor_cnt;
    float floor_y[8];
} romfs_area_proj;

typedef struct {
    uint8_t area_i;
    int8_t  floor_i;
    char    kind;       // 'S'=Skulltula, 'H'=Heart, 'F'=Great Fairy, 'U'=Upgrade/Minigame, 'T'=Dungeon Chest
    int16_t icon_type;
    float   x, y, z;
    uint64_t id64;
    uint32_t hash32;
    int32_t  b32_idx;
    int32_t  b64_idx;
} romfs_pin;

#define MAX_ROMFS_AREAS 72
#define MAX_ROMFS_PINS  1024

static pthread_mutex_t g_rmap_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_rmap_loaded;
static romfs_area_proj g_rareas[MAX_ROMFS_AREAS];
static int g_rarea_cnt;
static romfs_pin g_rpins[MAX_ROMFS_PINS];
static int g_rpin_cnt;

// GameDataList Bool / Bool64bitKey live RAM flag resolution
static int32_t  g_b32_cnt, g_b64_cnt;
static uint32_t g_b32_sample_idx[8], g_b32_sample_hash[8];
static uint8_t  g_b32_sample_def[8];
static int      g_b32_nsamples;
static uint32_t g_b32_hash0, g_b32_hash1;
static uint64_t g_b64_hash0, g_b64_hash1;

static int      g_bool_probed;
static int      g_b64_diag_logged;
static uint64_t g_b32_ptr, g_b64_ptr;
static uint32_t g_b32_stride, g_b32_val_off;
static uint32_t g_b64_stride, g_b64_val_off;
static uint64_t g_b32_bits_ptr, g_b64_bits_ptr;   // packed 1-bit bitset
static uint64_t g_b32_bytes_ptr, g_b64_bytes_ptr; // 1-byte bool array
static uint64_t g_b64_u32_ptr;                    // 4-byte bool/int array
static size_t   g_b64_mgr_off;

static int find_or_add_rarea(const char *banc) {
    for (int i = 0; i < g_rarea_cnt; i++) {
        if (strcmp(g_rareas[i].banc, banc) == 0) return i;
    }
    if (g_rarea_cnt >= MAX_ROMFS_AREAS) return -1;
    int idx = g_rarea_cnt++;
    snprintf(g_rareas[idx].banc, sizeof g_rareas[idx].banc, "%s", banc);
    g_rareas[idx].cx = 0; g_rareas[idx].cz = 0; g_rareas[idx].height = 0;
    g_rareas[idx].base_floor = 0; g_rareas[idx].floor_cnt = 0;
    for (int k = 0; k < 8; k++) g_rareas[idx].floor_y[k] = 0.0f;
    return idx;
}

static void add_romfs_pin(int area_i, int floor_i, char kind, int icon_type,
                          float x, float y, float z, uint64_t id64, uint32_t hash32) {
    if (area_i < 0 || g_rpin_cnt >= MAX_ROMFS_PINS) return;
    romfs_pin *p = &g_rpins[g_rpin_cnt++];
    p->area_i = (uint8_t)area_i;
    p->floor_i = (int8_t)floor_i;
    p->kind = kind;
    p->icon_type = (int16_t)icon_type;
    p->x = x; p->y = y; p->z = z;
    p->id64 = id64;
    p->hash32 = hash32;
    p->b32_idx = -1;
    p->b64_idx = -1;
}

static int read_vec3_arr(const byml_doc *b, uint32_t dict_off, const char *key, float out[3]) {
    byml_val v;
    if (!byml_dict_get(b, dict_off, key, &v) || v.type != 0xC0) return 0;
    if (byml_arr_len(b, v.raw) < 3) return 0;
    byml_val c0, c1, c2;
    if (!byml_arr_get(b, v.raw, 0, &c0) || !byml_arr_get(b, v.raw, 1, &c1) || !byml_arr_get(b, v.raw, 2, &c2)) return 0;
    out[0] = byml_as_f32(b, c0, 0);
    out[1] = byml_as_f32(b, c1, 0);
    out[2] = byml_as_f32(b, c2, 0);
    return 1;
}

static void parse_map_scope(const byml_doc *b, uint32_t scope_off, int area_i, int floor_i, int is_dungeon) {
    byml_val arr;
    // 1. CollectSign (Golden Skulltulas)
    if (byml_dict_get(b, scope_off, "CollectSign", &arr) && arr.type == 0xC0) {
        int n = byml_arr_len(b, arr.raw);
        for (int i = 0; i < n; i++) {
            byml_val item, idv;
            float tr[3];
            if (!byml_arr_get(b, arr.raw, i, &item) || item.type != 0xC1) continue;
            if (!read_vec3_arr(b, item.raw, "Trans", tr)) continue;
            uint64_t id64 = byml_dict_get(b, item.raw, "InstanceID", &idv) ? byml_as_u64(b, idv) : 0;
            add_romfs_pin(area_i, floor_i, 'S', 0, tr[0], tr[1], tr[2], id64, 0);
        }
    }
    // 2. CollectHeart (Heart Pieces)
    if (byml_dict_get(b, scope_off, "CollectHeart", &arr) && arr.type == 0xC0) {
        int n = byml_arr_len(b, arr.raw);
        for (int i = 0; i < n; i++) {
            byml_val item, v;
            float tr[3];
            if (!byml_arr_get(b, arr.raw, i, &item) || item.type != 0xC1) continue;
            if (!read_vec3_arr(b, item.raw, "Trans", tr)) continue;
            uint64_t ah = byml_dict_get(b, item.raw, "ActorHash", &v) ? byml_as_u64(b, v) : 0;
            uint64_t iid = byml_dict_get(b, item.raw, "InstanceID", &v) ? byml_as_u64(b, v) : 0;
            const char *gn = (byml_dict_get(b, item.raw, "GameDataHashName", &v)) ? byml_str(b, v) : NULL;
            uint32_t h32 = gn ? murmur3_32_str(gn) : 0;
            uint64_t id64 = ah ? ah : (h32 ? 0 : iid);
            add_romfs_pin(area_i, floor_i, 'H', 0, tr[0], tr[1], tr[2], id64, h32);
        }
    }
    // 3. Facility (Great Fairies & Upgrade/Minigame locations)
    if (byml_dict_get(b, scope_off, "Facility", &arr) && arr.type == 0xC0) {
        int n = byml_arr_len(b, arr.raw);
        for (int i = 0; i < n; i++) {
            byml_val item, v;
            float tr[3];
            if (!byml_arr_get(b, arr.raw, i, &item) || item.type != 0xC1) continue;
            if (!read_vec3_arr(b, item.raw, "Trans", tr)) continue;
            int icon = byml_dict_get(b, item.raw, "IconType", &v) ? byml_as_i32(v, -1) : -1;
            char kind = 0;
            if (icon == 11) kind = 'F';
            else if (icon == 3 || icon == 5 || icon == 6 || icon == 7 || icon == 8 || icon == 9
                  || (icon >= 20 && icon <= 28) || (icon >= 30 && icon <= 34))
                kind = 'U';
            if (!kind) continue;
            const char *gn = (byml_dict_get(b, item.raw, "GameDataHashName", &v)) ? byml_str(b, v) : NULL;
            uint32_t h32 = gn ? murmur3_32_str(gn) : 0;
            add_romfs_pin(area_i, floor_i, kind, icon, tr[0], tr[1], tr[2], 0, h32);
        }
    }
    // 4. Dungeon Treasure Chests (TBox)
    if (is_dungeon && byml_dict_get(b, scope_off, "TBox", &arr) && arr.type == 0xC0) {
        int n = byml_arr_len(b, arr.raw);
        for (int i = 0; i < n; i++) {
            byml_val item, idv;
            float tr[3];
            if (!byml_arr_get(b, arr.raw, i, &item) || item.type != 0xC1) continue;
            if (!read_vec3_arr(b, item.raw, "Trans", tr)) continue;
            uint64_t id64 = byml_dict_get(b, item.raw, "InstanceID", &idv) ? byml_as_u64(b, idv) : 0;
            add_romfs_pin(area_i, floor_i, 'T', 0, tr[0], tr[1], tr[2], id64, 0);
        }
    }
}

static void load_romfs_map_data_locked(void) {
    if (g_rmap_loaded) return;
    g_rmap_loaded = 1;
    extern uint8_t *dm_romfs_read_decompressed(const char *rel_path, size_t *out_size) __attribute__((weak));
    if (!dm_romfs_read_decompressed) return;

    // 1. Load MapMenuInfo + MapCaptureInfo for exact orthographic camera projection per BancName
    size_t msz = 0, csz = 0;
    uint8_t *mbuf = dm_romfs_read_decompressed("Game/MapMenuInfo/MapMenuInfo.game__ui__MapMenuInfo.bgyml", &msz);
    uint8_t *cbuf = dm_romfs_read_decompressed("Game/MapCaptureInfo/MapCaptureInfo.game__MapCaptureInfo.bgyml", &csz);
    if (mbuf && cbuf) {
        byml_doc md, cd;
        if (byml_init(&md, mbuf, msz) && byml_init(&cd, cbuf, csz)) {
            byml_val marr, carr;
            if (byml_dict_get(&md, md.root_off, "MapMenuParamArray", &marr) && marr.type == 0xC0
                && byml_dict_get(&cd, cd.root_off, "MapCaptureParamArray", &carr) && carr.type == 0xC0) {
                int mn = byml_arr_len(&md, marr.raw);
                int cn = byml_arr_len(&cd, carr.raw);
                int lim = mn < cn ? mn : cn;
                for (int i = 0; i < lim; i++) {
                    byml_val me, ce, posd, xv, zv, hv, barr, cba;
                    if (!byml_arr_get(&md, marr.raw, i, &me) || me.type != 0xC1) continue;
                    if (!byml_arr_get(&cd, carr.raw, i, &ce) || ce.type != 0xC1) continue;
                    float cx = 0, cz = 0, H = 0;
                    if (byml_dict_get(&cd, ce.raw, "CameraPos", &posd) && posd.type == 0xC1) {
                        if (byml_dict_get(&cd, posd.raw, "X", &xv)) cx = byml_as_f32(&cd, xv, 0);
                        if (byml_dict_get(&cd, posd.raw, "Z", &zv)) cz = byml_as_f32(&cd, zv, 0);
                    }
                    if (byml_dict_get(&cd, ce.raw, "Height", &hv)) H = byml_as_f32(&cd, hv, 0);
                    if (H <= 1.0f) continue;
                    if (byml_dict_get(&md, me.raw, "BancName", &barr) && barr.type == 0xC0) {
                        int bn = byml_arr_len(&md, barr.raw);
                        for (int j = 0; j < bn; j++) {
                            byml_val bv;
                            if (!byml_arr_get(&md, barr.raw, j, &bv)) continue;
                            const char *bname = byml_str(&md, bv);
                            if (!bname || !bname[0]) continue;
                            int ai = find_or_add_rarea(bname);
                            if (ai >= 0) { g_rareas[ai].cx = cx; g_rareas[ai].cz = cz; g_rareas[ai].height = H; }
                        }
                    }
                    if (byml_dict_get(&md, me.raw, "ChangeBancInfo", &cba) && cba.type == 0xC0) {
                        int cbn = byml_arr_len(&md, cba.raw);
                        for (int j = 0; j < cbn; j++) {
                            byml_val cbe, bv;
                            if (!byml_arr_get(&md, cba.raw, j, &cbe) || cbe.type != 0xC1) continue;
                            if (!byml_dict_get(&md, cbe.raw, "BancName", &bv)) continue;
                            const char *bname = byml_str(&md, bv);
                            if (!bname || !bname[0]) continue;
                            int ai = find_or_add_rarea(bname);
                            if (ai >= 0) { g_rareas[ai].cx = cx; g_rareas[ai].cz = cz; g_rareas[ai].height = H; }
                        }
                    }
                }
                // Extra dungeon capture entries [31] GerudoTrainingGround, [32] InsideGanonCastle
                static const struct { int idx; const char *name; } extras[2] = {
                    {31, "GerudoTrainingGround"}, {32, "InsideGanonCastle"}
                };
                for (int e = 0; e < 2; e++) {
                    if (extras[e].idx >= cn) continue;
                    byml_val ce, posd, xv, zv, hv;
                    if (!byml_arr_get(&cd, carr.raw, extras[e].idx, &ce) || ce.type != 0xC1) continue;
                    float cx = 0, cz = 0, H = 0;
                    if (byml_dict_get(&cd, ce.raw, "CameraPos", &posd) && posd.type == 0xC1) {
                        if (byml_dict_get(&cd, posd.raw, "X", &xv)) cx = byml_as_f32(&cd, xv, 0);
                        if (byml_dict_get(&cd, posd.raw, "Z", &zv)) cz = byml_as_f32(&cd, zv, 0);
                    }
                    if (byml_dict_get(&cd, ce.raw, "Height", &hv)) H = byml_as_f32(&cd, hv, 0);
                    if (H > 1.0f) {
                        int ai = find_or_add_rarea(extras[e].name);
                        if (ai >= 0) { g_rareas[ai].cx = cx; g_rareas[ai].cz = cz; g_rareas[ai].height = H; }
                    }
                }
            }
        }
    }
    free(mbuf);
    free(cbuf);

    // 2. Load Banc/BancBasedResource/MapParam.byml.zs for exact Skulltula, Heart Piece, Fairy, Upgrade, and Chest coords
    size_t psz = 0;
    uint8_t *pbuf = dm_romfs_read_decompressed("Banc/BancBasedResource/MapParam.byml.zs", &psz);
    if (pbuf) {
        byml_doc pd;
        if (byml_init(&pd, pbuf, psz)) {
            int nareas = byml_dict_len(&pd, pd.root_off);
            for (int i = 0; i < nareas; i++) {
                const char *aname = NULL;
                byml_val aval;
                if (!byml_dict_entry(&pd, pd.root_off, i, &aname, &aval) || aval.type != 0xC1) continue;
                int ai = find_or_add_rarea(aname);
                if (ai < 0) continue;
                byml_val flarr;
                if (byml_dict_get(&pd, aval.raw, "Floor", &flarr) && flarr.type == 0xC0) {
                    int nf = byml_arr_len(&pd, flarr.raw);
                    g_rareas[ai].floor_cnt = (int8_t)(nf > 8 ? 8 : nf);
                    g_rareas[ai].base_floor = 0;
                    int found_ent = 0;
                    for (int fi = 0; fi < nf; fi++) {
                        byml_val fl, tyv, eav;
                        if (byml_arr_get(&pd, flarr.raw, fi, &fl) && fl.type == 0xC1) {
                            if (fi < 8 && byml_dict_get(&pd, fl.raw, "TransY", &tyv))
                                g_rareas[ai].floor_y[fi] = byml_as_f32(&pd, tyv, 0.0f);
                            if (!found_ent && byml_dict_get(&pd, fl.raw, "EntranceAnchor", &eav)
                                && eav.type == 0xC0 && byml_arr_len(&pd, eav.raw) > 0) {
                                g_rareas[ai].base_floor = (int8_t)fi;
                                found_ent = 1;
                            }
                            parse_map_scope(&pd, fl.raw, ai, fi, 1);
                        }
                    }
                } else {
                    parse_map_scope(&pd, aval.raw, ai, -1, 0);
                }
            }
        }
        free(pbuf);
    }

    // 3. Load GameDataList.Product.110.byml.zs once to resolve Bool & Bool64bitKey indices for live collected flags
    size_t gsz = 0;
    uint8_t *gbuf = dm_romfs_read_decompressed("GameData/GameDataList.Product.110.byml.zs", &gsz);
    int m32 = 0, m64 = 0;
    if (gbuf) {
        byml_doc gd;
        byml_val data_v, b32_v, b64_v;
        if (byml_init(&gd, gbuf, gsz) && byml_dict_get(&gd, gd.root_off, "Data", &data_v) && data_v.type == 0xC1) {
            if (byml_dict_get(&gd, data_v.raw, "Bool", &b32_v) && b32_v.type == 0xC0) {
                int n = byml_arr_len(&gd, b32_v.raw);
                g_b32_cnt = n;
                int ntrue = 0, nfalse = 0;
                for (int i = 0; i < n; i++) {
                    byml_val ent, hv, dv;
                    if (!byml_arr_get(&gd, b32_v.raw, i, &ent) || ent.type != 0xC1) continue;
                    if (!byml_dict_get(&gd, ent.raw, "Hash", &hv)) continue;
                    uint32_t h = hv.raw;
                    if (i == 0) g_b32_hash0 = h;
                    else if (i == 1) g_b32_hash1 = h;
                    if (g_b32_nsamples < 8 && byml_dict_get(&gd, ent.raw, "DefaultValue", &dv)) {
                        uint8_t defv = (dv.type == 0xD0 && dv.raw) ? 1 : 0;
                        if ((defv && ntrue < 4) || (!defv && nfalse < 4)) {
                            g_b32_sample_idx[g_b32_nsamples] = (uint32_t)i;
                            g_b32_sample_hash[g_b32_nsamples] = h;
                            g_b32_sample_def[g_b32_nsamples] = defv;
                            g_b32_nsamples++;
                            if (defv) ntrue++; else nfalse++;
                        }
                    }
                    for (int pi = 0; pi < g_rpin_cnt; pi++) {
                        if (g_rpins[pi].hash32 && g_rpins[pi].hash32 == h && g_rpins[pi].b32_idx < 0) {
                            g_rpins[pi].b32_idx = i;
                            m32++;
                        }
                    }
                }
            }
            if (byml_dict_get(&gd, data_v.raw, "Bool64bitKey", &b64_v) && b64_v.type == 0xC0) {
                int n = byml_arr_len(&gd, b64_v.raw);
                g_b64_cnt = n;
                for (int i = 0; i < n; i++) {
                    byml_val ent, hv;
                    if (!byml_arr_get(&gd, b64_v.raw, i, &ent) || ent.type != 0xC1) continue;
                    if (!byml_dict_get(&gd, ent.raw, "Hash", &hv)) continue;
                    uint64_t h = byml_as_u64(&gd, hv);
                    if (i == 0) g_b64_hash0 = h;
                    else if (i == 1) g_b64_hash1 = h;
                    for (int pi = 0; pi < g_rpin_cnt; pi++) {
                        if (g_rpins[pi].id64 && g_rpins[pi].id64 == h && g_rpins[pi].b64_idx < 0) {
                            g_rpins[pi].b64_idx = i;
                            m64++;
                        }
                    }
                }
            }
        }
        free(gbuf);
    }
    LOG("oot companion: RomFS map data loaded: %d areas, %d pins (b32=%d/%d, b64=%d/%d)",
        g_rarea_cnt, g_rpin_cnt, m32, g_b32_cnt, m64, g_b64_cnt);
}

static int test_b64_val_buf_locked(uint64_t ptr, const int32_t *sk_idx, int nsk, int live_sk,
                                   uint8_t *scratch, size_t scratch_sz, const char *tag) {
    if (ptr < 0x1000000ull || (ptr & 7) || ptr == g_b64_ptr || ptr == g_b32_ptr) return 0;
    size_t bit_bytes = (size_t)((g_b64_cnt + 7) / 8);
    if (bit_bytes <= scratch_sz && !plat_mem_read(ptr, scratch, bit_bytes)) {
        int tot = 0;
        for (size_t i = 0; i < bit_bytes; i++) tot += __builtin_popcount((unsigned)scratch[i]);
        if (tot >= live_sk && tot < (g_b64_cnt * 9) / 10) {
            int sk_ones = 0;
            for (int k = 0; k < nsk; k++) {
                int idx = sk_idx[k];
                if ((scratch[idx >> 3] >> (idx & 7)) & 1) sk_ones++;
            }
            if (sk_ones == live_sk) {
                g_b64_bits_ptr = ptr;
                LOG("oot companion: Bool64 bitset locked (%s) ptr=%#llx sk=%d/%d tot=%d",
                    tag, (unsigned long long)ptr, sk_ones, nsk, tot);
                return 1;
            }
        }
    }
    if ((size_t)g_b64_cnt <= scratch_sz && !plat_mem_read(ptr, scratch, (size_t)g_b64_cnt)) {
        int bad = 0, tot = 0;
        for (int i = 0; i < g_b64_cnt; i++) {
            if (scratch[i] > 1) { bad = 1; break; }
            tot += scratch[i];
        }
        if (!bad && tot >= live_sk && tot < (g_b64_cnt * 9) / 10) {
            int sk_ones = 0;
            for (int k = 0; k < nsk; k++) {
                if (scratch[sk_idx[k]]) sk_ones++;
            }
            if (sk_ones == live_sk) {
                g_b64_bytes_ptr = ptr;
                LOG("oot companion: Bool64 byte-arr locked (%s) ptr=%#llx sk=%d/%d tot=%d",
                    tag, (unsigned long long)ptr, sk_ones, nsk, tot);
                return 1;
            }
        }
    }
    // Check 4-byte bool/int array (quick 64-entry precheck before full read)
    uint32_t head64[64];
    if ((size_t)g_b64_cnt * 4 <= scratch_sz && !plat_mem_read(ptr, head64, sizeof head64)) {
        int ok64 = 1;
        for (int i = 0; i < 64; i++) { if (head64[i] > 1u) { ok64 = 0; break; } }
        if (ok64 && !plat_mem_read(ptr, scratch, (size_t)g_b64_cnt * 4)) {
            int bad = 0, tot = 0;
            for (int i = 0; i < g_b64_cnt; i++) {
                uint32_t v = rd_le32(scratch + (size_t)i * 4);
                if (v > 1u) { bad = 1; break; }
                tot += (int)v;
            }
            if (!bad && tot >= live_sk && tot < (g_b64_cnt * 9) / 10) {
                int sk_ones = 0;
                for (int k = 0; k < nsk; k++) {
                    if (rd_le32(scratch + (size_t)sk_idx[k] * 4)) sk_ones++;
                }
                if (sk_ones == live_sk) {
                    g_b64_u32_ptr = ptr;
                    LOG("oot companion: Bool64 u32-arr locked (%s) ptr=%#llx sk=%d/%d tot=%d",
                        tag, (unsigned long long)ptr, sk_ones, nsk, tot);
                    return 1;
                }
            }
        }
    }
    return 0;
}

static void probe_bool_ram_tables_locked(void) {
    if (!g_cached_mgr || !g_b32_cnt || !g_b64_cnt) return;
    int b32_ready = (g_b32_ptr && g_b32_stride && g_b32_val_off) || g_b32_bits_ptr || g_b32_bytes_ptr;
    int b64_ready = (g_b64_ptr && g_b64_stride && g_b64_val_off) || g_b64_bits_ptr || g_b64_bytes_ptr || g_b64_u32_ptr;
    int live_sk = atomic_load_explicit(&g_live_sk, memory_order_relaxed);
    if (b32_ready && b64_ready) return;
    // Allow re-probing Bool64 once live_sk >= 1 if first attempt ran before any Skulltulas were counted
    if (g_bool_probed && (b64_ready || live_sk < 1)) return;
    if (g_bool_probed >= 3) return;
    g_bool_probed++;

    uint8_t hdr[0x1000];
    if (plat_mem_read(g_cached_mgr, hdr, sizeof hdr)) return;

    // 1. Probe Bool32 table (mgr+0x10: gmd::GameDataBool[] with 64-bit vtable at +0, no inline hash)
    if (!b32_ready) {
        for (size_t off = 0; off + 16 <= sizeof hdr; off += 8) {
            int32_t cnt = 0;
            uint64_t ptr = 0;
            memcpy(&cnt, hdr + off, 4);
            memcpy(&ptr, hdr + off + 8, 8);
            if (cnt != g_b32_cnt || ptr < 0x1000000ull || (ptr & 7)) continue;
            uint8_t raw[256];
            if (plat_mem_read(ptr, raw, sizeof raw)) continue;
            uint32_t stride = 0;
            int hash_off = -1;
            // Method A: inline 32-bit hash stride
            for (int k = 0; k + 4 <= 64; k += 4) {
                if (rd_le32(raw + k) == g_b32_hash0) { hash_off = k; break; }
            }
            if (hash_off >= 0) {
                for (int st = 8; st <= 64; st += 4) {
                    if (hash_off + st + 4 <= 256 && rd_le32(raw + hash_off + st) == g_b32_hash1) { stride = (uint32_t)st; break; }
                }
            }
            // Method B: matching 64-bit vtable pointer across elements [0], [1], [2]
            if (!stride) {
                uint64_t vtab = rd_le64(raw);
                if (vtab > 0x1000000ull && (vtab & 7) == 0) {
                    for (uint32_t st = 16; st <= 96; st += 8) {
                        if (st + 8 <= sizeof raw && rd_le64(raw + st) == vtab
                            && (st * 2 + 8 > sizeof raw || rd_le64(raw + st * 2) == vtab)) {
                            stride = st;
                            break;
                        }
                    }
                }
            }
            if (stride >= 16) {
                g_b32_ptr = ptr;
                g_b32_stride = stride;
                uint32_t best_vo = 0;
                int best_score = -1;
                for (uint32_t vo = 8; vo < stride; vo++) {
                    if (hash_off >= 0 && vo >= (uint32_t)hash_off && vo < (uint32_t)hash_off + 4) continue;
                    int score = 0, bad = 0;
                    for (int s = 0; s < g_b32_nsamples; s++) {
                        uint8_t v = 0xFF;
                        if (plat_mem_read(ptr + (uint64_t)g_b32_sample_idx[s] * stride + vo, &v, 1) || v > 1) {
                            bad = 1; break;
                        }
                        if (v == g_b32_sample_def[s]) score++;
                    }
                    if (!bad && g_b32_nsamples >= 4 && score >= g_b32_nsamples - 1) {
                        if (score > best_score || (score == best_score && vo == 0x1c)) {
                            best_score = score;
                            best_vo = vo;
                        }
                    }
                }
                g_b32_val_off = best_vo;
                LOG("oot companion: Bool32 locked @ mgr+0x%zx ptr=%#llx cnt=%d stride=0x%x val_off=0x%x (match %d/%d)",
                    off, (unsigned long long)ptr, cnt, g_b32_stride, g_b32_val_off, best_score, g_b32_nsamples);
                b32_ready = (g_b32_val_off != 0);
                if (b32_ready) break;
            }
        }
    }

    // 2. Locate Bool64 key table (mgr+0xc58, stride=0x10)
    if (!g_b64_ptr) {
        for (size_t off = 0; off + 16 <= sizeof hdr; off += 8) {
            int32_t cnt = 0;
            uint64_t ptr = 0;
            memcpy(&cnt, hdr + off, 4);
            memcpy(&ptr, hdr + off + 8, 8);
            if (cnt != g_b64_cnt || ptr < 0x1000000ull || (ptr & 7)) continue;
            uint8_t raw[256];
            if (plat_mem_read(ptr, raw, sizeof raw)) continue;
            int o0 = -1, o1 = -1;
            for (int k = 0; k + 8 <= 64; k += 4) {
                if (rd_le64(raw + k) == g_b64_hash0) { o0 = k; break; }
            }
            if (o0 >= 0) {
                for (int st = 12; st <= 64; st += 4) {
                    if (o0 + st + 8 <= 256 && rd_le64(raw + o0 + st) == g_b64_hash1) { o1 = st; break; }
                }
            }
            if (o0 >= 0 && o1 > 0) {
                g_b64_ptr = ptr;
                g_b64_stride = (uint32_t)o1;
                g_b64_mgr_off = off;
                LOG("oot companion: Bool64 key-tbl @ mgr+0x%zx ptr=%#llx cnt=%d stride=0x%x",
                    off, (unsigned long long)ptr, cnt, g_b64_stride);
                break;
            }
        }
    }

    // 3. Auto-lock Bool64 live values verified against our 100 unique Skulltula b64 indices vs live_sk (Int[1065])
    if (!b64_ready && live_sk >= 1) {
        int32_t sk_idx[128];
        int nsk = 0;
        for (int i = 0; i < g_rpin_cnt && nsk < 128; i++) {
            if (g_rpins[i].kind != 'S' || g_rpins[i].b64_idx < 0 || g_rpins[i].b64_idx >= g_b64_cnt) continue;
            int dup = 0;
            for (int j = 0; j < nsk; j++) { if (sk_idx[j] == g_rpins[i].b64_idx) { dup = 1; break; } }
            if (!dup) sk_idx[nsk++] = g_rpins[i].b64_idx;
        }
        if (nsk >= 50) {
            // 3a. Check if Bool64 value byte lives directly inside g_b64_ptr[idx * stride + vo]
            if (g_b64_ptr && g_b64_stride >= 12) {
                for (uint32_t vo = 8; vo < g_b64_stride; vo++) {
                    int bad = 0, sk_ones = 0;
                    for (int k = 0; k < nsk; k++) {
                        uint8_t v = 0xFF;
                        if (plat_mem_read(g_b64_ptr + (uint64_t)sk_idx[k] * g_b64_stride + vo, &v, 1) || v > 1) {
                            bad = 1; break;
                        }
                        sk_ones += v;
                    }
                    if (!bad && sk_ones == live_sk) {
                        // Sanity check 256 general entries aren't all 1 or non-boolean
                        int g_bad = 0, g_ones = 0;
                        for (int i = 0; i < 256 && i < g_b64_cnt; i++) {
                            uint8_t v = 0xFF;
                            if (plat_mem_read(g_b64_ptr + (uint64_t)i * g_b64_stride + vo, &v, 1) || v > 1) { g_bad = 1; break; }
                            g_ones += v;
                        }
                        if (!g_bad && g_ones < 230) {
                            g_b64_val_off = vo;
                            b64_ready = 1;
                            LOG("oot companion: Bool64 inline val_off=0x%x locked (sk=%d/%d)", vo, sk_ones, nsk);
                            break;
                        }
                    }
                }
            }
            // 3b. Scan all candidate buffers pointed to from GameDataMgr (first near mgr+0xc58, then full hdr + 1-level sub-objects)
            size_t scratch_sz = (size_t)g_b64_cnt * 4;
            if (scratch_sz < 4096) scratch_sz = 4096;
            uint8_t *scratch = !b64_ready ? (uint8_t *)malloc(scratch_sz) : NULL;
            if (scratch) {
                size_t lo = g_b64_mgr_off >= 0x100 ? g_b64_mgr_off - 0x100 : 0;
                size_t hi = g_b64_mgr_off + 0x140 <= sizeof hdr ? g_b64_mgr_off + 0x140 : sizeof hdr;
                for (size_t off = lo; off + 8 <= hi && !b64_ready; off += 8) {
                    uint64_t p = rd_le64(hdr + off);
                    char tag[32];
                    snprintf(tag, sizeof tag, "mgr+0x%zx", off);
                    if (test_b64_val_buf_locked(p, sk_idx, nsk, live_sk, scratch, scratch_sz, tag)) b64_ready = 1;
                }
                for (size_t off = 0; off + 8 <= sizeof hdr && !b64_ready; off += 8) {
                    if (off >= lo && off < hi) continue;
                    uint64_t p = rd_le64(hdr + off);
                    char tag[32];
                    snprintf(tag, sizeof tag, "mgr+0x%zx", off);
                    if (test_b64_val_buf_locked(p, sk_idx, nsk, live_sk, scratch, scratch_sz, tag)) b64_ready = 1;
                }
                // 3c. Check 1-level indirect pointers inside objects referenced around mgr+0xc58
                for (size_t off = lo; off + 8 <= hi && !b64_ready; off += 8) {
                    uint64_t sub = rd_le64(hdr + off);
                    if (sub < 0x1000000ull || (sub & 7) || sub == g_b64_ptr || sub == g_b32_ptr) continue;
                    uint8_t sbuf[0x100];
                    if (plat_mem_read(sub, sbuf, sizeof sbuf)) continue;
                    for (size_t so = 0; so + 8 <= sizeof sbuf && !b64_ready; so += 8) {
                        uint64_t p2 = rd_le64(sbuf + so);
                        char tag[40];
                        snprintf(tag, sizeof tag, "mgr+0x%zx->+0x%zx", off, so);
                        if (test_b64_val_buf_locked(p2, sk_idx, nsk, live_sk, scratch, scratch_sz, tag)) b64_ready = 1;
                    }
                }
                free(scratch);
            }
        }
    }

    // Fallback: check explicit packed bitset counts (words == (cnt+31)/32 or (cnt+63)/64)
    for (size_t off = 0; off + 16 <= sizeof hdr; off += 8) {
        int32_t cnt = 0;
        uint64_t ptr = 0;
        memcpy(&cnt, hdr + off, 4);
        memcpy(&ptr, hdr + off + 8, 8);
        if (ptr < 0x1000000ull || (ptr & 7)) continue;
        if (!b32_ready && !g_b32_bits_ptr && (cnt == (g_b32_cnt + 31) / 32 || cnt == (g_b32_cnt + 63) / 64)) {
            g_b32_bits_ptr = ptr;
            LOG("oot companion: Bool32 bitset @ mgr+0x%zx ptr=%#llx words=%d", off, (unsigned long long)ptr, cnt);
        }
        if (!b64_ready && !g_b64_bits_ptr && (cnt == (g_b64_cnt + 31) / 32 || cnt == (g_b64_cnt + 63) / 64)) {
            g_b64_bits_ptr = ptr;
            LOG("oot companion: Bool64 bitset @ mgr+0x%zx ptr=%#llx words=%d", off, (unsigned long long)ptr, cnt);
        }
    }
    if (!b64_ready && !g_b64_diag_logged && g_b64_mgr_off) {
        g_b64_diag_logged = 1;
        size_t s = g_b64_mgr_off >= 0x40 ? g_b64_mgr_off - 0x40 : 0;
        char dline[384] = "";
        int dl = 0;
        for (size_t o = s; o + 8 <= sizeof hdr && o < g_b64_mgr_off + 0x80 && dl < (int)sizeof dline - 32; o += 8) {
            dl += snprintf(dline + dl, sizeof dline - (size_t)dl, " +%zx=%llx", o, (unsigned long long)rd_le64(hdr + o));
        }
        LOG("oot companion: Bool64 unresolved (sk=%d) near mgr+0x%zx:%s", live_sk, g_b64_mgr_off, dline);
    }
}

static int read_pin_done_locked(const romfs_pin *p) {
    if (p->b64_idx >= 0) {
        if (g_b64_ptr && g_b64_stride && g_b64_val_off) {
            uint8_t v = 0;
            if (!plat_mem_read(g_b64_ptr + (uint64_t)p->b64_idx * g_b64_stride + g_b64_val_off, &v, 1))
                return v != 0 ? 1 : 0;
        } else if (g_b64_bits_ptr) {
            uint32_t w = 0;
            if (!plat_mem_read(g_b64_bits_ptr + (uint64_t)(p->b64_idx >> 5) * 4ull, &w, 4))
                return ((w >> (p->b64_idx & 31)) & 1u) ? 1 : 0;
        } else if (g_b64_bytes_ptr) {
            uint8_t v = 0;
            if (!plat_mem_read(g_b64_bytes_ptr + (uint64_t)p->b64_idx, &v, 1))
                return v != 0 ? 1 : 0;
        } else if (g_b64_u32_ptr) {
            uint32_t v = 0;
            if (!plat_mem_read(g_b64_u32_ptr + (uint64_t)p->b64_idx * 4ull, &v, 4))
                return v != 0 ? 1 : 0;
        }
    }
    if (p->b32_idx >= 0) {
        if (g_b32_ptr && g_b32_stride && g_b32_val_off) {
            uint8_t v = 0;
            if (!plat_mem_read(g_b32_ptr + (uint64_t)p->b32_idx * g_b32_stride + g_b32_val_off, &v, 1))
                return v != 0 ? 1 : 0;
        } else if (g_b32_bits_ptr) {
            uint32_t w = 0;
            if (!plat_mem_read(g_b32_bits_ptr + (uint64_t)(p->b32_idx >> 5) * 4ull, &w, 4))
                return ((w >> (p->b32_idx & 31)) & 1u) ? 1 : 0;
        } else if (g_b32_bytes_ptr) {
            uint8_t v = 0;
            if (!plat_mem_read(g_b32_bytes_ptr + (uint64_t)p->b32_idx, &v, 1))
                return v != 0 ? 1 : 0;
        }
    }
    return -1;
}

__attribute__((visibility("default")))
void nxhost_oot_map_pins(const char *banc_name, int tex_w, int tex_h, char *buf, size_t n) {
    if (!buf || n < 2) return;
    buf[0] = 0;
    if (!banc_name || !banc_name[0]) return;
    if (tex_w <= 0) tex_w = 1067;
    if (tex_h <= 0) tex_h = 1067;

    pthread_mutex_lock(&g_rmap_mu);
    load_romfs_map_data_locked();
    probe_bool_ram_tables_locked();

    int ai = -1;
    for (int i = 0; i < g_rarea_cnt; i++) {
        if (strcmp(g_rareas[i].banc, banc_name) == 0) { ai = i; break; }
    }
    if (ai < 0 || g_rareas[ai].height <= 1.0f) {
        pthread_mutex_unlock(&g_rmap_mu);
        return;
    }

    // Verified against ASTC dungeon & overworld map pixel bounds:
    // MapCaptureInfo.Height is the horizontal world width across tex_w (2000px on full maps, 1067px on square Mini_*),
    // so pixels_per_meter = tex_w / Height -> world_w = Height, world_h = Height * (tex_h / tex_w).
    float cx = g_rareas[ai].cx;
    float cz = g_rareas[ai].cz;
    float W  = g_rareas[ai].height;
    float H  = g_rareas[ai].height * ((float)tex_h / (float)tex_w);

    size_t pos = 0;
    int nw = snprintf(buf + pos, n - pos, "MAP %.2f %.2f %.2f %.2f %d %d\n",
                      cx, cz, W, H, (int)g_rareas[ai].base_floor, (int)g_rareas[ai].floor_cnt);
    if (nw > 0 && (size_t)nw < n - pos) pos += (size_t)nw;
    for (int fi = 0; fi < g_rareas[ai].floor_cnt && fi < 8; fi++) {
        nw = snprintf(buf + pos, n - pos, "FL %d %.1f\n", fi, g_rareas[ai].floor_y[fi]);
        if (nw > 0 && (size_t)nw < n - pos) pos += (size_t)nw;
    }

    for (int i = 0; i < g_rpin_cnt; i++) {
        const romfs_pin *p = &g_rpins[i];
        if (p->area_i != ai) continue;
        float u = 0.5f + (p->x - cx) / W;
        float v = 0.5f + (p->z - cz) / H;
        if (u < -0.05f || u > 1.05f || v < -0.05f || v > 1.05f) continue;
        int done = read_pin_done_locked(p);
        unsigned long long pid = p->id64 ? (unsigned long long)p->id64 : (unsigned long long)p->hash32;
        nw = snprintf(buf + pos, n - pos, "P %c %.4f %.4f %d %d %d %.1f %llx\n",
                      p->kind, u, v, (int)p->floor_i, (int)p->icon_type, done, p->y, pid);
        if (nw <= 0 || (size_t)nw >= n - pos) break;
        pos += (size_t)nw;
    }
    pthread_mutex_unlock(&g_rmap_mu);
}
