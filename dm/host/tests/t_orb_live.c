// The Orbitals companion's reader (dm/host/android/orb_companion.c, ue_live.h) on an Unreal game made here: a name table, an object table and the game's objects at the offsets the reader has
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
static uint8_t A[24 << 20] __attribute__((aligned(4096))); static uint64_t clock_ms = 1000;
static uint64_t orb_now(void) { return clock_ms; }
static int orb_rd(uint64_t a, void *out, size_t n) { uint64_t b = (uint64_t)(uintptr_t)A; if (a < b || a + n > b + sizeof A) return 0; memcpy(out, (void *)(uintptr_t)a, n); return 1; }
static int orb_wr(uint64_t a, const void *in, size_t n) { uint64_t b = (uint64_t)(uintptr_t)A; if (a < b || a + n > b + sizeof A) return 0; memcpy((void *)(uintptr_t)a, in, n); return 1; }
#define ORB_TEST
#include <math.h>
#include "../android/orb_companion.c"
#include <math.h>

static size_t used = 1 << 20; static uint64_t blk; static uint32_t cur;
static uint64_t mem(size_t n) { used = (used + 15) & ~(size_t)15; uint64_t a = (uint64_t)(uintptr_t)A + used; used += n; assert(used < sizeof A); return a; }
#define P64(a, v) (*(uint64_t *)(uintptr_t)(a) = (uint64_t)(v))
#define P32(a, v) (*(uint32_t *)(uintptr_t)(a) = (uint32_t)(v))
#define P8(a, v) (*(uint8_t *)(uintptr_t)(a) = (uint8_t)(v))
#define PF(a, v) (*(float *)(uintptr_t)(a) = (float)(v))
#define PD(a, v) (*(double *)(uintptr_t)(a) = (double)(v))
static uint32_t name(const char *s) {   // its index, made once
    static struct { char s[64]; uint32_t id; } K[300]; static int k; for (int i = 0; i < k; i++) if (!strcmp(K[i].s, s)) return K[i].id;
    uint32_t id = cur / 2, n = (uint32_t)strlen(s); uint8_t *p = (uint8_t *)(uintptr_t)(blk + cur); p[0] = (uint8_t)(n << 6 | 0x14); p[1] = (uint8_t)(n >> 2); memcpy(p + 2, s, n); cur = (cur + 2 + n + 1) & ~1u; strcpy(K[k].s, s); K[k++].id = id; return id;
}
static uint64_t items; static int32_t nobj; static uint64_t cls_cls;
static uint64_t obj(uint64_t cls, const char *n, uint64_t outer, size_t size) { uint64_t o = mem(size); P32(o + 0xc, nobj); P64(o + 0x10, cls); P32(o + 0x18, name(n)); P64(o + 0x20, outer); P64(items + 24ull * (unsigned)nobj, o); P32(items + 24ull * (unsigned)nobj + 16, nobj + 7); nobj++; return o; }
static uint64_t cls(const char *n, uint64_t super) { uint64_t c = obj(cls_cls, n, 0, 0x100); P64(c + 0x40, super); return c; }
static void str(uint64_t a, const char *s) { int n = (int)strlen(s) + 1; uint64_t p = mem(2 * (size_t)n); for (int i = 0; i < n; i++) ((uint16_t *)(uintptr_t)p)[i] = (uint8_t)s[i]; P64(a, p); P32(a + 8, n); P32(a + 12, n + 3); }
static void text(uint64_t a, const char *shown, const char *src) { uint64_t d = mem(0x90); P64(a, d); P64(d, A); P32(d + 8, 1); str(d + 0x30, src); if (shown) { uint64_t f = mem(16); str(f, shown); P64(d + 0x40, f); } }
static void table(uint64_t a, const char *s) { uint64_t d = mem(0x90), e = mem(0x60), f = mem(16); P64(a, d); P64(d, A); P64(d + 0x20, e); P64(e + 0x28, f); str(f, s); }   // (a text of a string table)
static void list(uint64_t a, uint64_t p, int n) { P64(a, p); P32(a + 8, n); P32(a + 12, n + 2); }
static int has(const char *j, const char *s) { if (strstr(j, s)) return 1; printf("missing %s in\n%s\n", s, j); return 0; }

int main(void) {
    static char out[65536]; uint64_t base = (uint64_t)(uintptr_t)A;
    blk = (mem(1 << 17 | 4096) + 4095) & ~4095ull; blk += 16;   // (as the host's heap gives it out: not at a page's begin)
    assert(!name("None")); name("ByteProperty"); P64(base + 0x5008, blk); P64(base + 0x4000, 0x12340);
    items = mem(24 * 65536); uint64_t chunks = mem(8 * 64), t = base + 0x9110; P64(chunks, items); P64(t, chunks);
    G.u.rd = orb_rd; G.from = base; G.to = base + (1 << 20); assert(!orb_read(out, sizeof out)); clock_ms += 5000;   // (no objects yet)
    cls_cls = obj(0, "Class", 0, 0x100); P64(cls_cls + 0x10, cls_cls);
    uint64_t any = cls("Object", 0), actor = cls("Actor", any), gs = cls("OrbCoreGameState", actor), bgs = cls("BP_OrbGameState_C", gs), front = cls("OrbFrontEndGameState", actor), view = cls("GameViewportClient", any), obv = cls("OBGameViewportClient", view), world = cls("World", any);
    uint64_t chr = cls("BP_Maki_C", actor), man = cls("OrbObjectiveManager", actor), tman = cls("OrbToolsManager", actor), talkc = cls("OrbDialogueManager", actor), gun = cls("BP_BeamCannon_C", actor), scene = cls("SceneComponent", any), oxy = cls("OrbOxygenComponent", any), hp = cls("OrbHealthComponent", any), shipc = cls("BP_Ship_C", actor), wid = cls("WBP_Dialogue_C", any), sub = cls("OrbSubtitleTextWidget", any), cps = cls("OrbCheckpointSubsystem", any), chap = cls("OrbChapterDataAsset", any), mg = cls("OrbMinigameManager", actor), capy = cls("BP_CapyCatch_C", mg), ctl = cls("PlayerController", actor);
    while (nobj < 1200) obj(any, "Filler", 0, 0x40);
    P32(obj(obv, "Default__View", 0, 0x100) + 8, 0x10); uint64_t v = obj(obv, "View", 0, 0x100), w = obj(world, "Map", 0, 0x400), f = obj(front, "FrontState", w, 0x800), s = obj(bgs, "State", w, 0x800), m = obj(chr, "Maki", w, 0x900), root = obj(scene, "Root", m, 0x300), mgr = obj(man, "Goals", w, 0x500), tm = obj(tman, "Tools", w, 0x400), g = obj(gun, "Gun", w, 0x100), ox = obj(oxy, "Air", m, 0x200), sh = obj(shipc, "Ship", w, 0x500), sr = obj(scene, "SRoot", sh, 0x300), shp = obj(hp, "Hull", sh, 0x200), tk = obj(talkc, "Talk", w, 0x500), wd = obj(wid, "Line", 0, 0x500), st = obj(sub, "Sub", 0, 0x500), cp = obj(cps, "Spots", 0, 0x200), ch = obj(chap, "DA_Chapter3", 0, 0x100), cg = obj(capy, "Catch", w, 0x500), c = obj(ctl, "PC", w, 0x400);
    P32(t + 16, 2 << 20); P32(t + 20, nobj); P32(t + 24, 32); P32(t + 28, 1);
    P64(v + 0x70, w); P64(w + 0x1d8, f); P32(cp + 0x60, name("CP_MusicHulk_02")); P8(cp + 0x108, 2); P32(ch + 0x30, name("CP_MusicHulk_01")); text(ch + 0x38, "Kapitel \"3\"", "Chapter 3"); text(ch + 0x48, 0, "Music\nHulk");
    int n = orb_read(out, sizeof out); assert(n > 0 && n == (int)strlen(out)); assert(has(out, "\"play\":0,\"state\":\"OrbFrontEndGameState\"") && has(out, "\"spot\":\"CP_MusicHulk_02\",\"area\":2") && has(out, "\"title\":\"Kapitel \\\"3\\\"\",\"sub\":\"Music\\nHulk\"") && !strstr(out, "maki"));
    // in play
    P64(w + 0x1d8, s); P64(s + 0x400, m); P64(s + 0x4e8, mgr); P64(s + 0x508, tm); P64(s + 0x3f0, sh); P64(s + 0x4d0, tk); P64(m + 0x1b8, root); PD(root + 0x150, 1200.4); PD(root + 0x158, -50); PD(root + 0x160, 3); PD(root + 0x170, 90); P64(m + 0x7e0, c); PD(c + 0x328, 45.5); uint64_t gi_ = mem(0x100), lps = mem(16), lp = mem(64); P64(v + 0x78, gi_); list(gi_ + 0x38, lps, 2); P64(lps, mem(64)); P64(lps + 8, lp); P64(c + 0x348, lp);
    PF(ox + 0x108, 40); PF(ox + 0x10c, 100); P64(sh + 0x1b8, sr); P64(sh + 0x3c8, shp); PF(shp + 0x128, 300); PF(shp + 0x12c, 120); int32_t gi; memcpy(&gi, (void *)(uintptr_t)(g + 0xc), 4); P32(tm + 0x2b0, gi); P32(tm + 0x2b4, gi + 7);
    text(mgr + 0x388 + 0x18, "Find the pump", "x"); P8(mgr + 0x388 + 0x30, 3); P8(mgr + 0x388 + 0x48, 0); uint64_t steps = mem(0x60); list(mgr + 0x388 + 0x38, steps, 2); table(steps + 0x10, "Turn valves"); P32(steps + 4, 3); P32(steps + 8, 1); P8(steps + 0x28, 3); text(steps + 0x40, 0, "Leave"); P8(steps + 0x58, 0);
    uint64_t e = mem(0x40), ws = mem(16); list(tk + 0x350, e, 2); P8(e, 2); P8(e + 0x20, 1); P64(ws, wd); list(e + 8, ws, 1); list(e + 0x28, ws, 1); P64(wd + 0x358, st); text(st + 0x378, "Careful!", "Careful!");
    uint64_t who = mem(0x60), hud = mem(0x40); list(cg + 0x3e8, who, 2); P8(who, 1); PF(who + 0x24, 7); P32(who + 0x28, 2); P8(who + 0x30, 2); PF(who + 0x54, 5); list(cg + 0x3f8, hud, 2);
    clock_ms += 4000; n = orb_read(out, sizeof out); assert(n > 0);
    {   // both characters for the partner (their speed, how they move and their camera are made here only for this): Maki whole, Omura not there, and nothing without room
        double pl[24]; uint64_t mv = mem(0x300); assert(!orb_places(pl, 23)); assert(orb_places(pl, 24) == 24 && pl[0] == 0 && pl[12] == 0); P64(m + 0x330, mv); PD(mv + 0xe0, 300); PD(mv + 0xe8, -20); P8(mv + 0x241, 3); PD(c + 0x320, -12);
        assert(orb_places(pl, 24) == 24); assert(pl[0] == 1 && pl[1] == 0 && fabs(pl[2] - 1200.4) < .01 && pl[3] == -50 && pl[4] == 3 && pl[5] == 300 && pl[6] == -20 && pl[8] == 3 && pl[9] == 45.5 && pl[10] == 2 && pl[11] == -12 && pl[12] == 0);
        // in a seat: its own numbers are the seat's until the world's place was found (two places of something that hangs on nothing), then it is that one
        uint64_t seat = mem(0x400); PD(root + 0x1e0 + 0x18, 1); PD(root + 0x200, 1200.4); PD(root + 0x208, -50); PD(root + 0x210, 3); assert(orb_places(pl, 24) == 24 && pl[1] == 0); P64(root + 0xd8, seat); assert(orb_places(pl, 24) == 24 && pl[1] == 2); P64(root + 0xd8, 0);
        PD(root + 0x150, 1300); PD(root + 0x200, 1300); assert(orb_places(pl, 24) == 24 && g_world.off == 0x200); P64(root + 0xd8, seat); PD(root + 0x150, -54); PD(root + 0x158, 0); PD(root + 0x160, 90); PD(root + 0x200, 7000); PD(root + 0x1e0 + 0x10, .70710678); PD(root + 0x1e0 + 0x18, .70710678);
        double at[3], turn; assert(orb_places(pl, 24) == 24 && pl[1] == 1 && pl[2] == 7000 && pl[3] == -50 && orb_world(root, at, &turn) && fabs(turn - 90) < .01); P64(root + 0xd8, 0); PD(root + 0x150, 1200.4); PD(root + 0x158, -50); PD(root + 0x160, 3); P64(m + 0x330, 0);
    }
    assert(has(out, "\"play\":1,\"state\":\"BP_OrbGameState_C\"") && has(out, "\"maki\":{\"here\":1,\"at\":[1200,-50,3],\"turn\":90,\"on\":0") && has(out, "\"look\":45.5,\"pad\":2") && has(out, "\"air\":40.00,\"airOf\":100.00") && has(out, "\"tool\":\"BP_BeamCannon_C\"") && has(out, "\"goal\":{\"text\":\"Find the pump\",\"of\":0,\"done\":0,\"state\":3}") && has(out, "{\"text\":\"Turn valves\",\"of\":3,\"done\":1,\"state\":3},{\"text\":\"Leave\",\"of\":0,\"done\":0,\"state\":0}"));
    assert(has(out, "\"omura\":{\"here\":0") && has(out, "\"health\":120.0,\"of\":300.0") && has(out, "\"said\":[{\"who\":3,\"line\":\"Careful!\",\"by\":") && has(out, "\"id\":\"BP_CapyCatch_C\"") && has(out, "{\"who\":1,\"points\":7.0,\"lives\":2},{\"who\":2,\"points\":5.0,\"lives\":0}"));
    {   // things to use: two buttons the game waits for together, the parts of one door, a lever alone; and the game's table of buttons
        uint64_t cu = cls("OBInteractableComponent", 0), ch = cls("OBInteractorComponent", 0), cg2 = cls("OrbInteractionAggregator", 0), cb = cls("BP_SingleInteractButton_C", 0), cd = cls("BP_CircularDoor_C", 0), ck = cls("InputMappingContext", 0), ca = cls("InputAction", 0), who2 = cls("BPC_ORBInteractor_C", ch);
        uint64_t b1 = obj(cb, "One", 0, 0x300), b2 = obj(cb, "Two", 0, 0x300), dr = obj(cd, "Door", 0, 0x300), lv = obj(cb, "Lever", 0, 0x300), g2 = obj(cg2, "Pair", 0, 0x300), om = obj(cb, "Omura", 0, 0x900), hm = obj(who2, "H1", m, 0x300), ho = obj(who2, "H2", om, 0x300);
        uint64_t u1 = obj(cu, "U", b1, 0x600), u2 = obj(cu, "U", b2, 0x600), d1 = obj(cu, "U", dr, 0x600), d2 = obj(cu, "V", dr, 0x600), ul = obj(cu, "U", lv, 0x600); PD(u1 + 0x150, 100); PD(u2 + 0x150, 900); PD(d1 + 0x150, 200); PD(d2 + 0x150, 500); PD(ul + 0x150, 120);
        P64(g2 + 0x2a8, b2); P64(g2 + 0x2b0, b1); P64(hm + 0x148, m); P64(ho + 0x148, om); P64(s + 0x408, om); double sp[11];
        uint64_t kc = obj(ck, "IMC_Default", 0, 0x200), jump = obj(ca, "IA_Jump", 0, 0x100), use = obj(ca, "IA_InteractPress", 0, 0x100), km = mem(0x400); list(kc + 0x40, km, 2); P64(km + 0x28, jump); P32(km + 0x30, name("Gamepad_FaceButton_Bottom")); P64(km + 0x28 + 0x58, use); P32(km + 0x30 + 0x58, name("Gamepad_FaceButton_Left"));
        P32(t + 20, nobj); clock_ms += 30000; assert(orb_read(out, sizeof out) > 0); assert(G.n[K_USE] == 5 && G.n[K_HAND] == 2 && G.n[K_GROUP] == 1); assert(!orb_spots(sp, 10, 0, 0)); assert(orb_spots(sp, 11, 0, 0) == 11 && sp[0] == 0 && sp[4] == 0);
        P64(hm + 0x130, u1); assert(orb_spots(sp, 11, 0, 0)); assert(sp[0] == (double)u1 && sp[1] == 0 && sp[3] == (double)u2 && sp[4] == 1 && sp[5] == 900 && sp[9] == 0); P64(hm + 0x138, u1); P8(u1 + 0x250, 2); P64(u1 + 0x258, hm); P64(ho + 0x130, u2); assert(orb_spots(sp, 11, 0, 0)); assert(sp[1] == 2 && sp[2] == 1 && sp[9] == 1 && sp[10] == 0);
        P8(u2 + 0x250, 2); P64(u2 + 0x258, ho); assert(orb_spots(sp, 11, (uint64_t)u2, 0)); assert(sp[8] == 2 && sp[10] == 1); P64(hm + 0x138, d2); assert(orb_spots(sp, 11, 0, 0)); assert(sp[3] == (double)d1); P64(hm + 0x138, ul); assert(orb_spots(sp, 11, 0, 0)); assert(sp[0] == (double)ul && sp[3] == 0 && sp[4] == 0);
        {   // what can be aimed at: from the look over all, then from the manager's own list, which has one made since; what is off or the ship's own is not there
            uint64_t ct = cls("OrbAutoAimTargetComponent", 0), am = obj(cls("OrbAutoAimManager", 0), "M", 0, 0x500), rock = obj(cls("BP_Rock_C", 0), "R", 0, 0x300), t1 = obj(ct, "T", rock, 0x300), t2 = obj(ct, "T", rock, 0x300), t3 = obj(ct, "T", rock, 0x300), t4 = obj(ct, "T", sh, 0x300), li = mem(64), tk2 = mem(16); double ai[5 + 7 * 4];
            P32(t + 20, nobj); G.u.num = (int32_t)nobj; uint64_t all[4] = {t1, t2, t3, t4}; for (int i = 0; i < 4; i++) { G.at[K_AIM][i] = all[i]; P8(all[i] + 0x299, i != 2); PD(all[i] + 0x150, 3000 - 1000 * i); PF(all[i] + 0x2a8, 5000); } G.n[K_AIM] = 4; PD(sr + 0x150, 100); PD(sr + 0x158, 0); PD(sr + 0x160, 0); PD(sr + 0x170, 33);
            int k = orb_aims(ai, 5 + 7 * 4, 0); assert(k == 19 && ai[0] == 2 && ai[1] == 100 && ai[4] == 33 && ai[5] == (double)t2 && ai[6] == 2000 && ai[9] == 5000 && fmod(ai[10], 128) == 0 && ai[12] == (double)t1); P8(t3 + 0x299, 1); list(t3 + 0x2c8, tk2, 1); P64(s + 0x4f0, am); for (int i = 0; i < 4; i++) P64(li + 8ull * (unsigned)i, all[i]); list(am + 0x2a0, li, 4); G.n[K_AIM] = 0;
            {   // the help with aiming made stronger: wider, held longer, further; what is said stays the game's; and all of it put back
                float *f = (float *)(uintptr_t)(t2 + 0x29c), old[4]; f[0] = 15; f[1] = 20; f[2] = 180; memcpy(old, f, 16); assert(orb_strong(0) == 0 && orb_strong(2) >= 1 && fabsf(f[0] - 36) < .01f && fabsf(f[1] - 48) < .01f && f[2] == 180 && fabsf(f[3] - old[3] * 1.3f) < 1 && orb_strong(2) == 0);
                assert(orb_was(t2, 0) == 15 && orb_was(t2, 3) == old[3]); assert(orb_strong(1) >= 1 && fabsf(f[0] - 24) < .01f); f[0] = 10; assert(orb_strong(1) >= 1 && f[0] == 16); assert(orb_strong(0) >= 1 && f[0] == 10 && f[1] == 20 && f[3] == old[3]); f[0] = 0; assert(orb_strong(0) == 0);
            }
            assert(orb_aims(ai, 5 + 7 * 4, 0) == 26 && ai[0] == 3 && ai[5] == (double)t3 && fmod(ai[10], 128) == 1 && g_aims.off == 0x2a0); assert(orb_aims(ai, 12, 0) == 12 && ai[0] == 1 && ai[5] == (double)t3); assert(orb_aims(ai, 11, 0) == 0);
        }
        {   // what the other one could do: the robot and who beams it, the marker of their own objective (its tag, or a list of tags), the thing there, a tool
            uint64_t dr = obj(cls("OrbChibiDrone", 0), "Bot", 0, 0x600), mk1 = obj(cls("OrbObjectiveMarker", 0), "K1", 0, 0x500), mk2 = obj(cls("OrbObjectiveMarker", 0), "K2", 0, 0x500), li1 = obj(cls("OrbObjectiveListenerComponent", 0), "L1", mk1, 0x400), scn = cls("SceneComponent", 0), r1 = obj(scn, "R", 0, 0x300), r2 = obj(scn, "R", 0, 0x300), r3 = obj(scn, "R", 0, 0x300), tg = mem(32), gl; double jo[20];
            P32(t + 20, nobj); G.u.num = (int32_t)nobj; P64(dr + 0x1b8, r1); PD(r1 + 0x150, 500); P64(mk1 + 0x1b8, r2); PD(r2 + 0x150, 900); P64(mk2 + 0x1b8, r3); PD(r3 + 0x150, 300); G.at[K_DRONE][0] = dr; G.at[K_MARK][0] = mk1; G.at[K_MARK][1] = mk2; G.n[K_DRONE] = 1; G.n[K_MARK] = 2;
            gl = ue_ptr(&G.u, G.state + GS_GOALS); uint64_t st0; assert(ue_list(&G.u, gl + 0x388 + 0x38, 24, &st0) == 2); P64(st0 + 0x20, 0x0000000700001234ull); P64(li1 + 0x250, tg); P32(li1 + 0x258, 2); P32(li1 + 0x25c, 2); G.at[K_LISTEN][0] = li1; G.n[K_LISTEN] = 1; P64(tg + 16, 0x0000000700001234ull); P8(dr + 0x4c0, 1); PF(dr + 0x454, 4.5f); PF(dr + 0x458, 12);
            {   // the camera: the manager by its kind, the view in it by what it holds; not one that is turned another way, or far off
                uint64_t mk = ue_ptr(&G.u, G.state + GS_MAKI), kc = ue_ptr(&G.u, mk + CH_CONTROLLER), pm = obj(cls("OBCameraManager", cls("PlayerCameraManager", 0)), "Cam", kc, 0x3000); double cv[6], at[3], tn[3]; P32(t + 20, nobj); G.u.num = (int32_t)nobj; assert(orb_world(ue_ptr(&G.u, mk + ACTOR_ROOT), at, NULL) && G.u.rd(kc + CTRL_TURN, tn, 24)); assert(orb_camera(cv, 6, 0) == 0); clock_ms += 500; P64(kc + 0x360, pm);
                uint64_t w = pm + 0x1230; for (int i = 0; i < 3; i++) { PD(w - 0x100 + 8 * i, at[i]); PD(w + 8 * i, at[i] + 200); PD(w - 0x100 + 24 + 8 * i, tn[i] + 90); PD(w + 24 + 8 * i, tn[i]); } PF(w - 0x100 + 48, 70); PF(w + 48, 82); assert(orb_camera(cv, 6, 0) == 6 && cv[0] == at[0] + 200 && cv[5] == 82); PD(w, 1e6); assert(orb_camera(cv, 6, 0) == 0); PD(w, at[0]); assert(orb_camera(cv, 6, 0) == 6 && orb_camera(cv, 5, 0) == 0); P64(kc + 0x360, 0);
            }
            {   // the players' parts of the screen: side by side, found by both; then whatever it is
                uint64_t ps = mem(16), l1 = mem(0x500), l2 = mem(0x500), was = G.players; double pr[4]; G.players = mem(16); P64(ps, l1); P64(ps + 8, l2); list(G.players, ps, 2); clock_ms += 2000; assert(!orb_screen(l1, pr)); clock_ms += 2000; PD(l1 + 0xb0, .5); PD(l1 + 0xb8, 1); PD(l2 + 0xa0, .5); PD(l2 + 0xb0, .5); PD(l2 + 0xb8, 1);
                assert(orb_screen(l2, pr) && g_part.off == 0xa0 && pr[0] == .5 && pr[1] == 0 && pr[2] == .5 && pr[3] == 1); PD(l1 + 0xb0, 1); assert(orb_screen(l1, pr) && pr[0] == 0 && pr[2] == 1); PD(l1 + 0xb0, 7); assert(!orb_screen(l1, pr) && pr[2] == 0); G.players = was;
            }
            {   // the boost's number: in the set that hangs on the character's player state, not in another's
                uint64_t mk = ue_ptr(&G.u, G.state + GS_MAKI), ac = cls("AttributeSet", 0), sc = cls("OrbNumbers", ac), ps = obj(cls("BP_OrbPlayerState_C", 0), "PS", 0, 0x500), o1 = obj(sc, "S1", dr, 0x300), o2 = obj(sc, "S2", ps, 0x300); P32(t + 20, nobj); G.u.num = (int32_t)nobj; PF(o1 + 0x1fc, 9); PF(o1 + 0x20c, 9); PF(o2 + 0x1fc, 25); PF(o2 + 0x20c, 100);
                assert(orb_kind(sc) == K_STATS); G.at[K_STATS][0] = o1; G.at[K_STATS][1] = o2; G.n[K_STATS] = 2; G.looked++; assert(orb_boost(mk, 0) == 0); P64(ps + 0x2f0, mk); G.looked++; assert(orb_boost(mk, 0) == 1.25); assert(orb_task(jo, 20, 0) == 20 && jo[19] == 1.25); PF(o2 + 0x1fc, 0); assert(orb_boost(mk, 0) == 1); G.n[K_STATS] = 0; G.looked++; assert(orb_boost(mk, 0) == 0); clock_ms += 1000;
            }
            clock_ms += 1000; assert(orb_task(jo, 20, 0) == 20 && jo[0] == 1 && jo[4] == (double)dr && jo[1] == 500 && jo[5] == 1 && jo[16] == 4.5 && jo[17] == 12 && jo[18] == 0 && jo[6] == 1 && jo[7] == 900 && jo[10] == 1); P8(st0 + 0x28, 0); assert(orb_task(jo, 20, 0) == 20 && jo[6] == 1); clock_ms += 1000; assert(orb_task(jo, 20, 0) == 20 && jo[6] == 0); P8(st0 + 0x28, 3); P8(dr + 0x4c0, 0); assert(orb_task(jo, 20, 0) == 20 && jo[4] == 0); assert(!orb_task(jo, 19, 0));
        }
        {   // on foot: what the beam breaks by its name, after the targets and never in their place
            uint64_t cb = cls("OrbBeamCannonCallbackComponent", 0), scn = cls("SceneComponent", 0), cr = obj(cls("BP_CrystalDoor_C", 0), "C", 0, 0x300), mo = obj(cls("BP_FlashingMonitor_C", 0), "M", 0, 0x300), r1 = obj(scn, "R", 0, 0x300), r2 = obj(scn, "R", 0, 0x300), c1 = obj(cb, "B", cr, 0x200), c2 = obj(cb, "B", mo, 0x200); static double ai[5 + 7 * 8]; P32(t + 20, nobj); G.u.num = (int32_t)nobj;
            double me[3]; uint64_t w = ue_ptr(&G.u, G.state + GS_MAKI); assert(orb_world(ue_ptr(&G.u, w + ACTOR_ROOT), me, NULL)); P64(cr + 0x1b8, r1); P64(mo + 0x1b8, r2); for (int a = 0; a < 3; a++) { PD(r1 + 0x150 + 8 * a, me[a] + 300); PD(r2 + 0x150 + 8 * a, me[a] + 200); } G.at[K_BEAMED][0] = c1; G.at[K_BEAMED][1] = c2; G.n[K_BEAMED] = 2; G.looked++;
            int uses = G.n[K_USE]; G.n[K_USE] = 0; int k = orb_aims(ai, 5 + 7 * 8, 1), n = (int)ai[0], hit = 0; assert(k == 5 + 7 * n && n > 0); for (int i = 0; i < n; i++) { hit += ai[5 + 7 * i] == (double)c1; assert(ai[5 + 7 * i] != (double)c2); } assert(hit == 1 && ai[5 + 7 * (n - 1)] == (double)c1 && ai[5 + 7 * (n - 1) + 6] == 32000); if (n > 1) { orb_aims(ai, 5 + 7 * (n - 1), 1); for (int i = 0; i < n - 1; i++) assert(ai[5 + 7 * i] != (double)c1); } G.n[K_BEAMED] = 0;
            {   // what can be used, idle and near: after the targets; not what is in use
                uint64_t us = obj(cls("OBInteractableComponent", 0), "Lever", cr, 0x300), was = G.at[K_USE][0]; P32(t + 20, nobj); G.u.num = (int32_t)nobj; for (int a = 0; a < 3; a++) { PD(us + 0x150 + 8 * a, me[a] + 100); PD(us + g_world.off + 8 * a, me[a] + 100); } G.at[K_USE][0] = us; G.n[K_USE] = 1; orb_aims(ai, 5 + 7 * 8, 1); int m = (int)ai[0]; assert(m > 0 && ai[5 + 7 * (m - 1)] == (double)us && ai[5 + 7 * (m - 1) + 6] == 40000); P8(us + USE_STATE, 2); orb_aims(ai, 5 + 7 * 8, 1); for (int i = 0; i < (int)ai[0]; i++) assert(ai[5 + 7 * i] != (double)us); G.at[K_USE][0] = was; G.n[K_USE] = uses;
            }
        }
        {   // the ship's seats: both in use, by both
            uint64_t sa = obj(cls("BP_PilotButton_C", 0), "P", 0, 0x300), sb = obj(cls("BP_CoPilotButton_C", 0), "C", 0, 0x300), ua = obj(cu, "U", sa, 0x600), ub = obj(cu, "U", sb, 0x600); P32(t + 20, nobj); G.u.num = (int32_t)nobj; assert(orb_seats() == 0); G.at[K_USE][G.n[K_USE]++] = ua; G.at[K_USE][G.n[K_USE]++] = ub; assert(orb_pair(ua) == ub && orb_pair(ub) == ua); P64(hm + 0x138, ub); P64(ho + 0x138, ua); P8(ua + 0x250, 2); assert(orb_seats() == 0); P8(ub + 0x250, 2); assert(orb_seats() == 2);
            P64(hm + 0x138, ua); P64(ho + 0x138, ub); assert(orb_seats() == 1); P64(ho + 0x138, 0); assert(orb_seats() == 0); P64(hm + 0x138, ul);
        }
        assert(orb_keys(out, sizeof out) > 0); assert(!strcmp(out, "IMC_Default IA_Jump Gamepad_FaceButton_Bottom\nIMC_Default IA_InteractPress Gamepad_FaceButton_Left\n")); P64(s + 0x408, 0); clock_ms += 30000; assert(orb_read(out, sizeof out) > 0);
    }
    // a tool that went: its place is another's, and an object let go of is not read
    P32(tm + 0x2b4, gi + 8); P64(items + 24ull * (unsigned)gi, 0); int32_t mi; memcpy(&mi, (void *)(uintptr_t)(m + 0xc), 4); P64(items + 24ull * (unsigned)mi, 0); assert(orb_read(out, sizeof out) > 0); assert(!strstr(out, "BeamCannon") && has(out, "\"maki\":{\"here\":0"));
    // a text of a string table through its reference: data, reference, entry, whose source string lies in the entry, or whose shown one it points at
    { char x[64]; uint64_t at = mem(16), d = mem(0x90), r = mem(0x60), en = mem(0x60), sh2 = mem(16); P64(at, d); P64(d, A); P64(d + 0x28, r); P64(r + 0x30, en); str(en + 0x10, "Leave Settlement"); assert(ue_text(&G.u, at, x, sizeof x) && !strcmp(x, "Leave Settlement")); str(sh2, "Verlasst die Siedlung"); P64(en + 0x20, sh2); assert(ue_text(&G.u, at, x, sizeof x) && !strcmp(x, "Verlasst die Siedlung")); }
    assert(!orb_read(out, 60));   // (no room: nothing, never a cut answer)
    puts("t_orb_live: ok"); return 0;
}
