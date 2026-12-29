// SPDX-License-Identifier: GPL-3.0-or-later
// Orbitals (update 327680): what the companion screen shows, read from the running game: each character's objective with its steps, tool, oxygen, health and place, the ship, what is being said, the
// minigame being played and the chapter. Read only, through plat_mem_read, and only while the companion asks. No function of the game is called and nothing of it is written. Where the fields are was
// read from the reflection tables in this build's main (the game's note, "The companion"); how an Unreal game is read is ue_live.h's.
#include "ue_live.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#ifndef ORB_TEST
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <stdatomic.h>
static uint64_t orb_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static int orb_rd(uint64_t a, void *out, size_t n) { return a > 0xffff && !plat_mem_read(a, out, n); }
static int orb_wr(uint64_t a, const void *in, size_t n) { return a > 0xffff && !plat_mem_write(a, in, n); }   // (refused, not a fault, where the page is gone or kept from writing)
#endif

// The game's own fields (offsets in the object named)
enum {
    ACTOR_ROOT = 0x1b8, SCENE_PARENT = 0xd8, SCENE_AT = 0x150, SCENE_TURN = 0x168, OUTER = 0x20,
    VIEW_WORLD = 0x70, VIEW_GAME = 0x78, GAME_PLAYERS = 0x38, CTRL_PLAYER = 0x348, WORLD_STATE = 0x1d8, CTRL_TURN = 0x320, CHAR_MOVE = 0x330, MOVE_SPEED = 0xe0, MOVE_MODE = 0x241,
    GS_SHIP = 0x3f0, GS_COPILOT = 0x3f8, GS_MAKI = 0x400, GS_OMURA = 0x408, GS_TALK = 0x4d0, GS_GOALS = 0x4e8, GS_TOOLS = 0x508,   // OrbCoreGameState
    GOAL_MAKI = 0x388, GOAL_OMURA = 0x3d8,   // OrbObjectiveManager: {number u32, the objective at 8, its steps (a list) at 0x38, whether it shows at 0x48}
    TOOL_MAKI = 0x2a8, TOOL_OMURA = 0x2b8,   // OrbToolsManager: {character, tool}, weak pointers
    CH_CONTROLLER = 0x7e0, SHIP_HEALTH = 0x3c8, HEALTH_MOST = 0x128, HEALTH_NOW = 0x12c, OXY_NOW = 0x108, OXY_MOST = 0x10c, BODY_HEALTH = 0xf0,
    TALK_PLAYERS = 0x2f0, TALK_SHOWN = 0x350, SAYS_NOW = 0x140, DLG_LINES = 0x58, DLG_SCENE = 0x30, WIDGET_TEXT = 0x358, SUB_TEXT = 0x378,
    USE_STATE = 0x250, USE_WHO = 0x258, HAND_BEST = 0x130, HAND_NOW = 0x138, HAND_OF = 0x148, PAIR_ONE = 0x2a8, PAIR_TWO = 0x2b0,   // OBInteractableComponent: {idle, starting, in use, ending}, the hand on it; OBInteractorComponent: what it would take, what it has, its character; OrbInteractionAggregator: the two actors it listens to
    AIM_TAG = 0x250, AIM_ON = 0x299, AIM_DEGREES = 0x29c, AIM_REACH = 0x2a8, AIM_BY = 0x2c8, GS_AIMS = 0x4f0,   // OrbAutoAimTargetComponent: whether it can be aimed at, within how many degrees and how far, and what aims at it (a list); OrbCoreGameState: their manager
    CHIBI_LEFT = 0x454, CHIBI_MOST = 0x458, CHIBI_STATE = 0x4c0, MARK_TAGS = 0x250,   // OrbChibiDrone (the little robot that comes along and runs down): seconds of power left and at most (a beam fills it up), {off, flying, about to blow up, waiting to come back}; OrbObjectiveListenerComponent, a part of an OrbObjectiveMarker: the tags it is for (a set, 16 bytes each)
    GOAL_TAG = 0x20, GOAL_STATE = 0x28,   // an objective: its tag, {done, called off, none, on}
    CP_NAME = 0x60, CP_AREA = 0x108, CHAPTER = 0x30, MG_DATA = 0x3b8, MG_WHO = 0x3e8, MG_HUD = 0x3f8, MGD_TITLE = 0x38, MGD_ABOUT = 0x48,
};
typedef struct { char *p; size_t n, cap; } js_t;
static void js(js_t *j, const char *f, ...) { va_list v; va_start(v, f); int k = j->n < j->cap ? vsnprintf(j->p + j->n, j->cap - j->n, f, v) : 0; va_end(v); if (k > 0) j->n += (size_t)k; }
static void js_s(js_t *j, const char *key, const char *s) {
    js(j, "\"%s\":\"", key);
    for (; *s; s++) { unsigned char c = (unsigned char)*s; if (c == '"' || c == '\\') js(j, "\\%c", c); else if (c == '\n') js(j, "\\n"); else if (c < 0x20) js(j, " "); else js(j, "%c", c); }
    js(j, "\"");
}

// What a look over all objects found (it is taken again only when one of them went)
enum { K_VIEW, K_CHECK, K_GAME, K_OXY, K_BODY, K_CHAP, K_USE, K_HAND, K_GROUP, K_KEYS, K_AIM, K_DRONE, K_MARK, K_LISTEN, K_BEAMED, K_STATS, KINDS, EACH = 900 };
static const char *const KIND[KINDS] = {"GameViewportClient", "OrbCheckpointSubsystem", "OrbMinigameManager", "OrbOxygenComponent", "OrbCharacterHealthComponent", "OrbChapterDataAsset",
    "OBInteractableComponent", "OBInteractorComponent", "OrbInteractionAggregator", "InputMappingContext", "OrbAutoAimTargetComponent", "OrbChibiDrone", "OrbObjectiveMarker", "OrbObjectiveListenerComponent", "OrbBeamCannonCallbackComponent", "AttributeSet"};
static struct { ue_t u; uint64_t players, table, from, to, looked, state; uint64_t at[KINDS][EACH]; int n[KINDS]; int tries; } G;
static struct { uint64_t cls; int8_t kind; } g_cls[4096];   // a class seen, and which of the kinds it is (-1 none)
static int orb_kind(uint64_t c) {
    uint32_t h = (uint32_t)(c >> 4) * 2654435761u >> 20; for (int k = 0; k < 4096 && g_cls[h].cls; k++, h = (h + 1) & 4095) if (g_cls[h].cls == c) return g_cls[h].kind;
    int8_t kind = -1; char s[96]; uint64_t x = c; for (int i = 0; x && i < 24 && kind < 0; i++, x = ue_ptr(&G.u, x + 0x40)) if (ue_oname(&G.u, x, s, sizeof s)) for (int k = 0; k < KINDS; k++) if (!strcmp(s, KIND[k])) kind = (int8_t)k;
    if (!g_cls[h].cls) { g_cls[h].cls = c; g_cls[h].kind = kind; } return kind;
}
/** All of them at once (whole), or a part at a call: the partner's sticks wait for this thread, and a jump does not stand a long look. What was found before stays until the new look is through. 1: through */
static struct { uint64_t at[KINDS][EACH]; int n[KINDS]; int32_t pos; int on; } N;
static int orb_look(int whole) {
    enum { PART = 3072 }; static uint8_t part[1024 * 32]; ue_t *u = &G.u; if (whole || !N.on) { int32_t n[4]; if (u->rd(G.table + 16, n, 16) && n[1] > 0 && n[1] <= n[0]) u->num = n[1]; memset(N.n, 0, sizeof N.n); memset(g_cls, 0, sizeof g_cls); N.pos = 0; N.on = 1; }
    int32_t i = N.pos, end = whole || u->num - i < PART ? u->num : i + PART; N.pos = end;
    for (; i < end; i += 1024) {
        uint64_t c = ue_ptr(u, u->objs + 8ull * (uint32_t)(i >> 16)); int k = u->num - i < 1024 ? u->num - i : 1024; if (!c || !u->rd(c + (uint64_t)(i & 0xffff) * u->stride, part, (size_t)k * u->stride)) continue;
        for (int j = 0; j < k; j++) {
            uint64_t o; struct { uint32_t flags, place; uint64_t cls; } h; memcpy(&o, part + (size_t)j * u->stride + u->off, 8);
            if (!o || (o & 7) || !u->rd(o + 8, &h, sizeof h) || h.place != (uint32_t)(i + j) || (h.flags & 0x10)) continue;   // (0x10: a class's own default object)
            int d = orb_kind(h.cls); if (d >= 0 && N.n[d] < EACH) N.at[d][N.n[d]++] = o;
        }
    }
    if (N.pos < u->num) return 0; N.on = 0; memcpy(G.at, N.at, sizeof G.at); memcpy(G.n, N.n, sizeof G.n); return 1;
}
/** Where a component is in the world. What the game's own table names is its place against what it hangs on: someone in a seat, or a door's handle, is "at 0 0 90". The world's transform {turn (a quaternion),
 *  place, size; 32 bytes each} is not in the table, so its offset is found once, on something that hangs on nothing: there both places are the same, seen at two different places. 0: not known */
static struct { uint32_t off, maybe; double seen[3]; } g_world;
static int orb_sane(const double *v) { for (int i = 0; i < 3; i++) if (!(v[i] > -1e9 && v[i] < 1e9)) return 0; return 1; }
static void orb_learn(uint64_t r, const double *at) {
    if (g_world.off || !(at[0] > 1 || at[0] < -1) || !(at[1] > 1 || at[1] < -1)) return; if (g_world.maybe && at[0] == g_world.seen[0] && at[1] == g_world.seen[1]) return; enum { FROM = 0x160 }; uint8_t b[0x210]; if (!G.u.rd(r + FROM, b, sizeof b)) return;
    for (uint32_t o = 0x20; o + 24 <= sizeof b; o += 16) {
        double p[3], q[4]; memcpy(p, b + o, 24); memcpy(q, b + o - 0x20, 32); double n = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]; if (memcmp(p, at, 24) || !(n > .99 && n < 1.01)) continue;
        if (g_world.maybe == FROM + o) { g_world.off = g_world.maybe; return; } g_world.maybe = FROM + o; memcpy(g_world.seen, at, 24); return;
    } g_world.maybe = 0;
}
static int orb_world(uint64_t r, double *v, double *turn) {
    const ue_t *u = &G.u; double q[7]; if (!r) return 0; if (!ue_ptr(u, r + SCENE_PARENT)) { if (!u->rd(r + SCENE_AT, q, 48) || !orb_sane(q)) return 0; memcpy(v, q, 24); if (turn) *turn = q[4]; return 1; }
    if (!g_world.off || !u->rd(r + g_world.off - 0x20, q, sizeof q) || !orb_sane(q + 4)) return 0; memcpy(v, q + 4, 24); if (turn) *turn = atan2(2 * (q[3] * q[2] + q[0] * q[1]), 1 - 2 * (q[1] * q[1] + q[2] * q[2])) * 57.29577951308232; return 1;
}
/** The offset this build has, known from the start: someone who sits in the ship when a save is loaded never stood on anything it could be found on, and then no target had a place (2.0.837). Looked at again
 *  the first time someone stands free: another number there, and it is looked for as before */
static void orb_check(uint64_t r, const double *at) { static int seen; double p[3]; if (seen || !g_world.off || !(at[0] > 1 || at[0] < -1)) return; if (G.u.rd(r + g_world.off, p, 24) && !memcmp(p, at, 24)) seen = 1; else if (++g_world.maybe > 40) { g_world.off = g_world.maybe = 0; seen = 1; } }
/** The component of kind d that belongs to the character o */
static uint64_t orb_part(int d, uint64_t o) { for (int i = 0; o && i < G.n[d]; i++) if (ue_alive(&G.u, G.at[d][i]) && ue_ptr(&G.u, G.at[d][i] + OUTER) == o) return G.at[d][i]; return 0; }
static void orb_place(js_t *j, uint64_t o) {
    const ue_t *u = &G.u; uint64_t r = ue_ptr(u, o + ACTOR_ROOT); double v[6]; if (!r || !u->rd(r + SCENE_AT, v, sizeof v)) return; for (int i = 0; i < 6; i++) if (!(v[i] > -1e9 && v[i] < 1e9)) return;
    orb_world(r, v, &v[4]);
    js(j, ",\"at\":[%.0f,%.0f,%.0f],\"turn\":%.0f,\"on\":%d", v[0], v[1], v[2], v[4], ue_ptr(u, r + SCENE_PARENT) != 0);
}
static void orb_goal(js_t *j, uint64_t a) {   // {which of the stack, tally, done of it, the text at 0x10, tag, state at 0x28, ..., order at 0x2c}
    char s[700]; int32_t w[3]; uint8_t st = 2; if (!G.u.rd(a, w, sizeof w)) w[1] = w[2] = 0; G.u.rd(a + 0x28, &st, 1); ue_text(&G.u, a + 0x10, s, sizeof s); js(j, "{"); js_s(j, "text", s); js(j, ",\"of\":%d,\"done\":%d,\"state\":%d}", w[1], w[2], st);
}
static void orb_who(js_t *j, const char *key, uint64_t c, uint64_t goals, uint64_t tools, int omura) {
    const ue_t *u = &G.u; char s[96]; js(j, ",\"%s\":{", key); js(j, "\"here\":%d", c != 0);
    if (c) {
        orb_place(j, c); uint64_t m = ue_ptr(u, c + CHAR_MOVE), k = ue_ptr(u, c + CH_CONTROLLER), x; double v[3]; uint8_t mode = 0;
        if (m && u->rd(m + MOVE_SPEED, v, sizeof v) && v[0] > -1e7 && v[0] < 1e7 && v[1] > -1e7 && v[1] < 1e7 && v[2] > -1e7 && v[2] < 1e7) { u->rd(m + MOVE_MODE, &mode, 1); js(j, ",\"speed\":[%.0f,%.0f,%.0f],\"mode\":%d", v[0], v[1], v[2], mode); }
        if (k && u->rd(k + CTRL_TURN, v, sizeof v) && v[1] > -1e6 && v[1] < 1e6) js(j, ",\"look\":%.1f", v[1]);
        uint64_t lp = ue_ptr(u, k + CTRL_PLAYER), p; int n = lp ? ue_list(u, G.players, 8, &p) : 0; for (int i = 0; i < n; i++) if (ue_ptr(u, p + 8ull * (unsigned)i) == lp) js(j, ",\"pad\":%d", i + 1);   // (the first player's controller, or the second's)
        if ((x = orb_part(K_OXY, c))) js(j, ",\"air\":%.2f,\"airOf\":%.2f", ue_f32(u, x + OXY_NOW), ue_f32(u, x + OXY_MOST));
        if ((x = orb_part(K_BODY, c))) js(j, ",\"health\":%.3f", ue_f32(u, x + BODY_HEALTH));
    }
    if (tools) { uint64_t t = ue_weak(u, tools + (omura ? TOOL_OMURA : TOOL_MAKI) + 8); if (t && ue_oname(u, ue_class(u, t), s, sizeof s)) { js(j, ","); js_s(j, "tool", s); } }
    if (goals) {
        uint64_t g = goals + (omura ? GOAL_OMURA : GOAL_MAKI), p; uint8_t hide = 1; u->rd(g + 0x48, &hide, 1); js(j, ",\"hide\":%d,\"goal\":", hide); orb_goal(j, g + 8);
        int n = ue_list(u, g + 0x38, 24, &p); js(j, ",\"steps\":["); for (int i = 0; i < n; i++) { if (i) js(j, ","); orb_goal(j, p + 0x30ull * (unsigned)i); } js(j, "]");
    }
    js(j, "}");
}
/** What is being said: each speaker's line as the screen has it, and the dialogue it is of */
static void orb_talk(js_t *j, uint64_t t) {
    const ue_t *u = &G.u; uint64_t p, q; char s[1200], both[1200]; int n = ue_list(u, t + TALK_SHOWN, 16, &p), any = 0; js(j, ",\"said\":["); size_t at = 0; both[0] = 0;
    for (int i = 0; i < n; i++) {   // {who u8, the widgets (a list) at 8, the map's own 8 bytes}
        uint64_t e = p + 0x20ull * (unsigned)i; uint8_t who = 0; if (!u->rd(e, &who, 1)) continue; int m = ue_list(u, e + 8, 8, &q);
        for (int k = 0; k < m; k++) { uint64_t w = ue_ptr(u, q + 8ull * (unsigned)k), l = ue_alive(u, w) ? ue_ptr(u, w + WIDGET_TEXT) : 0; if (!ue_alive(u, l) || !ue_text(u, l + SUB_TEXT, s, sizeof s)) continue; if (any && !strcmp(s, both)) { if (at < j->cap && j->n < j->cap) j->p[at] = '3'; break; }   // (the same line on both halves of the screen: once, of both)
            js(j, "%s{\"who\":", any++ ? "," : ""); at = j->n; strcpy(both, s); js(j, "%d,", who); js_s(j, "line", s); js(j, ","); ue_oname(u, ue_class(u, w), s, 96); js_s(j, "by", s); js(j, "}"); break; }   // (by: the speaker's own kind of box)
    }
    js(j, "],\"talks\":["); n = ue_list(u, t + TALK_PLAYERS, 16, &p); any = 0;
    for (int i = 0; i < n; i++) {   // {who u8, its player at 8, the map's own 8 bytes}
        uint64_t e = p + 0x18ull * (unsigned)i, w = ue_ptr(u, e + 8), d = ue_alive(u, w) ? ue_ptr(u, w + SAYS_NOW) : 0, l; uint8_t who = 0; if (!ue_alive(u, d) || !u->rd(e, &who, 1)) continue;
        js(j, "%s{\"who\":%d,", any++ ? "," : "", who); ue_oname(u, d, s, 96); js_s(j, "id", s); int m = ue_list(u, d + DLG_LINES, 200, &l); js(j, ",\"lines\":[");
        for (int k = 0; k < m && k < 24; k++) { ue_str(u, l + 0xa0ull * (unsigned)k + 0x28, s, sizeof s); js(j, "%s", k ? "," : ""); js(j, "{"); js_s(j, "s", s); js(j, "}"); } js(j, "]}");
    }
    js(j, "]");
}
static int orb_read(char *buf, size_t cap) {
    ue_t *u = &G.u; js_t j = {buf, 0, cap}; uint64_t now = orb_now(), v = 0; char s[700];
    if (!u->names || !u->objs) { if (G.looked && now < G.looked + (G.tries > 5 ? 30000 : 4000)) return 0; G.tries++; G.looked = now; u->names = u->objs = 0; if (!ue_find(u, G.from, G.to, &G.table)) return 0; G.looked = 0; }
    for (int i = 0; i < G.n[K_VIEW]; i++) if (ue_alive(u, G.at[K_VIEW][i])) v = G.at[K_VIEW][i];
    uint64_t w = ue_ptr(u, v + VIEW_WORLD), st = w && ue_alive(u, w) ? ue_ptr(u, w + WORLD_STATE) : 0; if (st && !ue_alive(u, st)) st = 0;
    // looked over again when nothing is known yet, when the world's state is another one, and now and then for what a level brings later
    int known = v && st == G.state && G.looked; if (known && (N.on || now >= G.looked + 15000)) { if (orb_look(0)) G.looked = now; }
    else if (!known && (now >= G.looked + 3000 || !G.looked)) { orb_look(1); G.looked = now ? now : 1; G.state = st; for (int i = 0; i < G.n[K_VIEW]; i++) v = G.at[K_VIEW][i]; w = ue_ptr(u, v + VIEW_WORLD); st = w ? ue_ptr(u, w + WORLD_STATE) : 0; G.state = st; }
    G.players = ue_ptr(u, v + VIEW_GAME); if (G.players) G.players += GAME_PLAYERS;
    int play = st && ue_isa(u, st, "OrbCoreGameState"); ue_oname(u, st ? ue_class(u, st) : 0, s, 96); js(&j, "{\"play\":%d,", play); js_s(&j, "state", s);
    uint64_t c = G.n[K_CHECK] && ue_alive(u, G.at[K_CHECK][0]) ? G.at[K_CHECK][0] : 0; uint32_t id = 0; uint8_t area = 0; if (c && u->rd(c + CP_NAME, &id, 4) && u->rd(c + CP_AREA, &area, 1)) { ue_name(u, id, s, 96); js(&j, ","); js_s(&j, "spot", s); js(&j, ",\"area\":%d", area); }
    js(&j, ",\"chapters\":[");
    for (int i = 0, k = 0; i < G.n[K_CHAP]; i++) { uint64_t a = G.at[K_CHAP][i] + CHAPTER; if (!ue_alive(u, G.at[K_CHAP][i]) || !u->rd(a, &id, 4)) continue; js(&j, "%s{", k++ ? "," : ""); ue_name(u, id, s, 96); js_s(&j, "spot", s); ue_text(u, a + 8, s, sizeof s); js(&j, ","); js_s(&j, "title", s); ue_text(u, a + 0x18, s, sizeof s); js(&j, ","); js_s(&j, "sub", s); js(&j, "}"); }
    js(&j, "]");
    if (play) {
        uint64_t goals = ue_ptr(u, st + GS_GOALS), tools = ue_ptr(u, st + GS_TOOLS), talk = ue_ptr(u, st + GS_TALK), ship = ue_ptr(u, st + GS_SHIP), m = ue_ptr(u, st + GS_MAKI), o = ue_ptr(u, st + GS_OMURA);
        if (!ue_alive(u, goals)) goals = 0;
        if (!ue_alive(u, tools)) tools = 0;
        orb_who(&j, "maki", ue_alive(u, m) ? m : 0, goals, tools, 0); orb_who(&j, "omura", ue_alive(u, o) ? o : 0, goals, tools, 1);
        if (ue_alive(u, ship)) { uint64_t h = ue_ptr(u, ship + SHIP_HEALTH); js(&j, ",\"ship\":{\"here\":1"); orb_place(&j, ship); if (ue_alive(u, h) && ue_isa(u, h, "OrbHealthComponent")) js(&j, ",\"health\":%.1f,\"of\":%.1f", ue_f32(u, h + HEALTH_NOW), ue_f32(u, h + HEALTH_MOST)); js(&j, "}"); }
        if (ue_alive(u, talk)) orb_talk(&j, talk);
        for (int i = 0; i < G.n[K_GAME]; i++) {   // the one whose picture is up: its HUDs are made while it is played
            uint64_t g = G.at[K_GAME][i], d, p, q; if (!ue_alive(u, g) || ue_list(u, g + MG_HUD, 8, &q) <= 0) continue; d = ue_ptr(u, g + MG_DATA); int n = ue_list(u, g + MG_WHO, 4, &p); if (n < 1) continue;
            js(&j, ",\"game\":{"); ue_oname(u, ue_class(u, g), s, 96); js_s(&j, "id", s); js(&j, ","); s[0] = 0; if (ue_alive(u, d)) ue_text(u, d + MGD_TITLE, s, sizeof s); js_s(&j, "title", s); js(&j, ",\"score\":[");
            for (int k = 0; k < n; k++) { uint64_t e = p + 0x30ull * (unsigned)k; uint8_t who = 0; u->rd(e, &who, 1); js(&j, "%s{\"who\":%d,\"points\":%.1f,\"lives\":%d}", k ? "," : "", who, ue_f32(u, e + 0x24), ue_i32(u, e + 0x28)); } js(&j, "]}"); break;
        }
    }
    js(&j, "}"); return j.n + 1 < cap ? (int)j.n : 0;
}
/** Both characters as the partner needs them (OrbitalsPartner.java), some 15 times a second: here, held by something, place, speed, how they move, where their camera looks, whose controller; 11 numbers
 *  each and the camera's pitch as a twelfth, Maki first. From what the last orb_read found, so without a look over the objects. 0: nothing to say */
static int orb_places(double *out, int n) {
    const ue_t *u = &G.u; if (n < 24 || !u->names || !u->objs || !G.state || !ue_alive(u, G.state) || !G.players) return 0; memset(out, 0, 24 * sizeof *out);
    for (int i = 0; i < 2; i++, out += 12) {
        uint64_t c = ue_ptr(u, G.state + (i ? GS_OMURA : GS_MAKI)), r, m, k, lp, p; double at[3], v[3], t[3]; uint8_t mode = 0; if (!ue_alive(u, c)) continue;
        r = ue_ptr(u, c + ACTOR_ROOT); m = ue_ptr(u, c + CHAR_MOVE); k = ue_ptr(u, c + CH_CONTROLLER); if (!r || !m || !k || !u->rd(r + SCENE_AT, at, sizeof at) || !u->rd(m + MOVE_SPEED, v, sizeof v) || !u->rd(m + MOVE_MODE, &mode, 1) || !u->rd(k + CTRL_TURN, t, sizeof t)) continue;
        int ok = t[1] > -1e6 && t[1] < 1e6; for (int a = 0; a < 3; a++) ok = ok && at[a] > -1e9 && at[a] < 1e9 && v[a] > -1e7 && v[a] < 1e7; if (!ok) continue;
        int held = ue_ptr(u, r + SCENE_PARENT) != 0; if (!held) { orb_check(r, at); orb_learn(r, at); } else if (!orb_world(r, at, NULL)) held = 2;   // (2: at an unknown place)
        lp = ue_ptr(u, k + CTRL_PLAYER); int pad = 0, q = lp ? ue_list(u, G.players, 8, &p) : 0; for (int a = 0; a < q; a++) if (ue_ptr(u, p + 8ull * (unsigned)a) == lp) pad = a + 1;
        double w[12] = {1, held, at[0], at[1], at[2], v[0], v[1], v[2], mode, t[1], pad, t[0] > -1e6 && t[0] < 1e6 ? t[0] : 0}; memcpy(out, w, sizeof w);
    }
    return 24;
}
// ---------- What can be used: buttons, levers, seats, and which of them belong together ----------
static int orb_near(uint64_t a, double *v) { return orb_world(a, v, NULL); }
static uint64_t orb_owner(uint64_t c) { return ue_ptr(&G.u, c + OUTER); }
/** The thing an actor is a part of: what its root hangs on (0: nothing) */
static uint64_t orb_whole(uint64_t a) { uint64_t p = ue_ptr(&G.u, ue_ptr(&G.u, a + ACTOR_ROOT) + SCENE_PARENT); return p ? orb_owner(p) : 0; }
static uint64_t orb_hand(uint64_t c); static int orb_state(uint64_t x);
/** One of the places the tools are taken from */
static int orb_rack(uint64_t a) { char s[96]; return ue_oname(&G.u, ue_class(&G.u, a), s, sizeof s) && strstr(s, "ToolRack") != NULL; }
/** A seat of the ship: 1 the pilot's, 2 the gunner's */
static int orb_seat(uint64_t a) { char s[96]; return !ue_oname(&G.u, ue_class(&G.u, a), s, sizeof s) ? 0 : strstr(s, "CoPilotButton") ? 2 : strstr(s, "PilotButton") ? 1 : 0; }
static int orb_double(uint64_t a) { char s[96]; return ue_oname(&G.u, ue_class(&G.u, a), s, sizeof s) && strstr(s, "Double") != NULL; }
/** Whether the game waits for both together: one of its pairs names the two actors (or what they are parts of) */
static int orb_grouped(uint64_t a, uint64_t wa, uint64_t b, uint64_t wb) {
    const ue_t *u = &G.u; for (int i = 0; i < G.n[K_GROUP]; i++) {
        uint64_t g = G.at[K_GROUP][i], p, q; if (!ue_alive(u, g)) continue; p = ue_ptr(u, g + PAIR_ONE); q = ue_ptr(u, g + PAIR_TWO); if (!p || !q) continue;
        if (((p == a || p == wa) && (q == b || q == wb)) || ((q == a || q == wa) && (p == b || p == wb))) return 1;
    } return 0;
}
/** Who is in the ship's two seats: 1 Maki flies and Omura has the gun, 2 the other way round, 0 not both seated. A seat is a thing in use (BP_PilotButton_C, BP_CoPilotButton_C) for as long as they sit there */
static int orb_seats(void) {
    const ue_t *u = &G.u; if (!u->names || !u->objs || !G.state || !ue_alive(u, G.state)) return 0; int at[2] = {0, 0};
    for (int i = 0; i < 2; i++) { uint64_t h = orb_hand(ue_ptr(u, G.state + (i ? GS_OMURA : GS_MAKI))), x = h ? ue_ptr(u, h + HAND_NOW) : 0; if (!x || !ue_alive(u, x) || orb_state(x) != 2) return 0; at[i] = orb_seat(orb_owner(x)); }
    return at[0] == 1 && at[1] == 2 ? 1 : at[0] == 2 && at[1] == 1 ? 2 : 0;
}
/** The list of all targets in their manager, which is not in the reflection tables: found once by its shape, a list of nothing but targets. A target made in play is in it at once, in G.at only after the next
 *  look over all objects. 0: not found (yet) */
static struct { uint32_t off, step; } g_aims;
static int orb_aim_list(uint64_t *at, uint32_t *step) {
    const ue_t *u = &G.u; uint64_t m = ue_ptr(u, G.state + GS_AIMS), p; if (!m || !ue_alive(u, m)) return 0;
    for (uint32_t o = g_aims.off ? g_aims.off : 0x288; o < (g_aims.off ? g_aims.off + 1 : 0x500); o += 8) {
        int n = ue_list(u, m + o, 4000, &p); if (n < 1) continue; if (g_aims.off) { *at = p; *step = g_aims.step; return n; }
        for (uint32_t s = 8; s <= 24; s += 8) { int k = 0, all = n < 4 ? n : 4; for (; k < all; k++) { uint64_t x = ue_ptr(u, p + (uint64_t)s * (unsigned)k); if (!ue_alive(u, x) || !ue_isa(u, x, "OrbAutoAimTargetComponent")) break; } if (k == all && n >= 2) { g_aims.off = o; g_aims.step = s; *at = p; *step = s; return n; } }
    } return 0;
}
/** Whose tool a target is for, from its tag (AutoAim…OnlyBeamCannon and the like), or by how far that tool goes: 1 scrap hook, 2 beam cannon, 3 liquid launcher, 4 the ship's guns, 5 none for them, 0 not said; + 10 for a window's flap, which falls shut again, + 20 for a mine */
static int orb_tool(uint64_t x, uint64_t a, float reach) {
    static struct { uint64_t cls; uint32_t tag; int tool; } seen[64]; const ue_t *u = &G.u; uint32_t id = 0; uint64_t c = ue_class(u, a); u->rd(x + AIM_TAG, &id, 4); unsigned h = ((unsigned)(c >> 4) * 31 + id) & 63; if (c && seen[h].cls == c && seen[h].tag == id && seen[h].tool < 1000) return seen[h].tool;
    char s[128] = "", k[96] = ""; int t = 0; if (id) ue_name(u, id, s, sizeof s); ue_oname(u, c, k, sizeof k); for (char *q = s; *q; q++) if (*q >= 'A' && *q <= 'Z') *q += 32; if (strstr(k, "SlapStick")) t = 5; else if (strstr(s, "hook")) t = 1; else if (strstr(s, "beam")) t = 2; else if (strstr(s, "liquid")) t = 3; else if (strstr(s, "lightcannon") || strstr(s, "pushcannon") || strstr(s, "missile")) t = 4; else if (reach == 3750) t = 1; else if (reach == 5000) t = 2; if (strstr(k, "Window")) t += 10; if (strstr(k, "Mine")) t += 20;
#ifndef ORB_TEST
    static int told; if (told < 60) { told++; LOG("orb companion: a target of %s, tag %s, reach %.0f: tool %d", k, s[0] ? s : "none", reach, t); }
#endif
    seen[h].cls = c; seen[h].tag = id; seen[h].tool = t; return t;
}
/** The game's own help with aiming, made stronger when the player wants that: each target says within how many degrees it is taken, within how many it is kept, from how far round it and how far off
 *  (OrbAutoAimTargetSettings: four floats from AIM_DEGREES). The first two and the last are made larger there, for both characters; what they were is kept, so it can be put back and what is said of a target
 *  stays the game's. Not the ones on the characters and the ship. level: 0 as the game has it, 1 strong, 2 strongest */
enum { AIMS = 1024 }; static struct { uint64_t x; float was[4], set[4]; } g_aim[AIMS];
static int orb_aimed(uint64_t x) { unsigned h = (unsigned)(x >> 4) * 2654435761u >> 22; for (unsigned i = 0; i < 16; i++) if (g_aim[(h + i) % AIMS].x == x) return (int)((h + i) % AIMS); return -1; }
static float orb_was(uint64_t x, int i) { float f = ue_f32(&G.u, x + AIM_DEGREES + 4 * (unsigned)i); int k = orb_aimed(x); return k >= 0 && f == g_aim[k].set[i] ? g_aim[k].was[i] : f; }
static int orb_strong(int level) {
    static const float WIDE[3] = {1, 1.6f, 2.4f}, FAR[3] = {1, 1.15f, 1.3f}; const ue_t *u = &G.u; if (level < 0 || level > 2 || !u->names || !u->objs || !G.state || !ue_alive(u, G.state)) return 0; static int used; if (!level && !used) return 0; used = 1;
    uint64_t own[3] = {ue_ptr(u, G.state + GS_MAKI), ue_ptr(u, G.state + GS_OMURA), ue_ptr(u, G.state + GS_SHIP)}, at = 0; uint32_t step = 8; int list = orb_aim_list(&at, &step), all = list ? list : G.n[K_AIM], n = 0;
    for (int i = 0; i < all; i++) {
        uint64_t x = list ? ue_ptr(u, at + (uint64_t)step * (unsigned)i) : G.at[K_AIM][i]; float now[4], was[4], want[4]; if (!ue_alive(u, x) || !ue_isa(u, x, "OrbAutoAimTargetComponent") || !u->rd(x + AIM_DEGREES, now, sizeof now)) continue;
        int k = orb_aimed(x); if (!level && k < 0) continue; if (!(now[0] > .5f && now[0] <= 90 && now[1] >= 0 && now[1] <= 180 && now[3] >= 100 && now[3] < 1e7f)) continue;
        for (int q = 0; q < 4; q++) was[q] = k >= 0 && now[q] == g_aim[k].set[q] ? g_aim[k].was[q] : now[q]; uint64_t a = orb_owner(x); if (!a || a == own[0] || a == own[1] || a == own[2] || orb_tool(x, a, was[3]) % 10 == 5) continue;
        memcpy(want, was, sizeof want); if (level) { float w = was[0] * WIDE[level], h = was[1] * WIDE[level]; want[0] = fmaxf(was[0], fminf(w, 40)); want[1] = fmaxf(was[1], fminf(h, 60)); want[3] = was[3] * FAR[level]; } if (!memcmp(want, now, sizeof now)) continue;
        if (k < 0) { unsigned h = (unsigned)(x >> 4) * 2654435761u >> 22; for (unsigned q = 0; q < 16 && k < 0; q++) { unsigned s = (h + q) % AIMS; if (!g_aim[s].x || !ue_alive(u, g_aim[s].x)) k = (int)s; } if (k < 0) continue; }
        if (!orb_wr(x + AIM_DEGREES, want, sizeof want)) continue; g_aim[k].x = x; memcpy(g_aim[k].was, was, sizeof was); memcpy(g_aim[k].set, want, sizeof want); n++;
#ifndef ORB_TEST
        static int told; if (told < 24) { told++; char s[96] = ""; ue_oname(u, ue_class(u, a), s, sizeof s); LOG("orb companion: aiming at %s: within %.0f degrees (the game's %.0f), kept to %.0f (%.0f), from %.0f round it, %.0f off (%.0f)", s, want[0], was[0], want[1], was[1], was[2], want[3], was[3]); }
#endif
    } return n;
}
static int orb_state(uint64_t x);
static int orb_breaks(const char *s) { static const char *const W[] = {"Crystal", "Icicle", "IceSpike", "Breakable", "Glass"}; for (unsigned i = 0; i < sizeof W / sizeof *W; i++) if (strstr(s, W[i])) return 1; return 0; }
/** What can be aimed at, the nearest first: {how many, the ship's x, y, z and turn}, then 7 each: which, x, y, z, how far it can be aimed at, how many aim at it + 128 for each 16 bytes of the address of what it is a part of, within how many degrees + 1000 for each number of its tool (orb_tool). from: 0 the ship, 1 Maki, 2 Omura */
static int orb_aims(double *out, int n, int from) {
    const ue_t *u = &G.u; if (n < 12 || !u->names || !u->objs || !G.state || !ue_alive(u, G.state)) return 0; memset(out, 0, 5 * sizeof *out); double o[3], v[3], turn = 0, far[64]; int most = (n - 5) / 7, k = 0; if (most > 64) most = 64;
    uint64_t ship = ue_ptr(u, G.state + GS_SHIP), who = from ? ue_ptr(u, G.state + (from == 2 ? GS_OMURA : GS_MAKI)) : ship; if (orb_world(ue_alive(u, ship) ? ue_ptr(u, ship + ACTOR_ROOT) : 0, v, &turn)) { memcpy(out + 1, v, 24); out[4] = turn; } if (!who || !orb_world(ue_ptr(u, who + ACTOR_ROOT), o, NULL)) return 0;
    uint64_t at = 0; uint32_t step = 8; int list = orb_aim_list(&at, &step), all = list ? list : G.n[K_AIM];
    for (int i = 0; i < all; i++) {
        uint64_t x = list ? ue_ptr(u, at + (uint64_t)step * (unsigned)i) : G.at[K_AIM][i], by; uint8_t on = 0; if (!ue_alive(u, x) || !u->rd(x + AIM_ON, &on, 1) || !on || !orb_world(x, v, NULL)) continue; uint64_t a = orb_owner(x); if (a == who || a == ship) continue; if (from) { int t = orb_tool(x, a, orb_was(x, 3)) % 10; if (t > 3) continue; }   // (the ship's guns' are nothing to someone on foot)
        double d = (v[0] - o[0]) * (v[0] - o[0]) + (v[1] - o[1]) * (v[1] - o[1]) + (v[2] - o[2]) * (v[2] - o[2]); if (d > 1e11 || (k == most && d >= far[k - 1])) continue; int q = k < most ? k++ : k - 1; for (; q > 0 && far[q - 1] > d; q--) { far[q] = far[q - 1]; memcpy(out + 5 + 7 * q, out + 5 + 7 * (q - 1), 56); }
        int held = ue_list(u, x + AIM_BY, 100, &by); double e[7] = {(double)x, v[0], v[1], v[2], orb_was(x, 3), (held > 0 ? held < 100 ? held : 100 : 0) + 128. * (double)(a >> 4), orb_was(x, 0) + 1000 * orb_tool(x, a, orb_was(x, 3))}; far[q] = d; memcpy(out + 5 + 7 * q, e, 56);
    }
    // what the beam breaks though the game's aiming does not help with it (the crystals in a way): by its name alone, and only in the room the targets leave. Whatever answers to the beam is no measure: monitors, plants,
    // every creature and the other character do, and in 2.0.844 they took the places of the bars
    if (from) {
        static int8_t bare[EACH]; static uint64_t looked; if (looked != G.looked) { looked = G.looked; for (int i = 0; i < G.n[K_BEAMED]; i++) {
            uint64_t a = orb_owner(G.at[K_BEAMED][i]); char s[96]; bare[i] = 0; if (!a || !ue_oname(u, ue_class(u, a), s, sizeof s)) continue; int own = 0; for (int j = 0; j < G.n[K_AIM] && !own; j++) own = orb_owner(G.at[K_AIM][j]) == a; bare[i] = !own && orb_breaks(s);
#ifndef ORB_TEST
            { static uint64_t seen[90]; static int told; uint64_t c = ue_class(u, a); int q = 0; while (q < told && seen[q] != c) q++; if (q == told && told < 90) { seen[told++] = c; LOG("orb companion: the beam does something to %s%s", s, bare[i] ? ": tried" : ""); } }
#endif
        } }
        for (int i = 0, more = 0; i < G.n[K_BEAMED] && k < most && more < 4; i++) {
            uint64_t x = G.at[K_BEAMED][i], a; if (!bare[i] || !ue_alive(u, x) || !(a = orb_owner(x)) || !ue_alive(u, a) || !orb_world(ue_ptr(u, a + ACTOR_ROOT), v, NULL)) continue; double d = (v[0] - o[0]) * (v[0] - o[0]) + (v[1] - o[1]) * (v[1] - o[1]) + (v[2] - o[2]) * (v[2] - o[2]); if (d > 3000. * 3000) continue;
            double e[7] = {(double)x, v[0], v[1], v[2], 4500, 128. * (double)(a >> 4), 32000}; far[k] = d; memcpy(out + 5 + 7 * k++, e, 56); more++;
        }
        // what can be used, near by and idle, for the player to point at: kind 4
        for (int i = 0, first = k; i < G.n[K_USE] && k < most; i++) {
            uint64_t x = G.at[K_USE][i], a; if (!ue_alive(u, x) || orb_state(x) != 0 || !(a = orb_owner(x)) || !orb_world(x, v, NULL)) continue; double d = (v[0] - o[0]) * (v[0] - o[0]) + (v[1] - o[1]) * (v[1] - o[1]) + (v[2] - o[2]) * (v[2] - o[2]); if (d > 4500. * 4500 || k - first >= 16) continue;
            double e[7] = {(double)x, v[0], v[1], v[2], 0, 128. * (double)(a >> 4), 40000}; far[k] = d; memcpy(out + 5 + 7 * k++, e, 56);
        }
    } out[0] = k; return 5 + 7 * k;
}
/** What the one the player does not move could be doing, omura 1 when that is Omura: {1, | the robot: x, y, z, which (0 none), who beams it (1 Maki, 2 Omura, 3 someone else) | the place of an objective of theirs:
 *  here, x, y, z, theirs alone, the thing to use there | a tool to take: which, x, y, z | the robot's seconds left, and at most | whether their hand is on something}; 20 numbers, the last one how full their boost is (orb_boost). The robot's
 *  fifth number is its state */
static int orb_marks(uint64_t m, uint64_t tag) {   // whether that marker is of the objective with this tag
    const ue_t *u = &G.u; uint64_t p, t; if (!tag) return 0;
    for (int k = 0; k < G.n[K_LISTEN]; k++) { uint64_t c = G.at[K_LISTEN][k]; if (orb_owner(c) != m || !ue_alive(u, c)) continue; int n = ue_list(u, c + MARK_TAGS, 64, &p); for (int i = 0; i < n; i++) if (u->rd(p + 16ull * (unsigned)i, &t, 8) && t == tag) return 1; } return 0;
}
static int orb_tags(uint64_t g, uint64_t *out, int most) {   // the tags of the objectives that are on: the steps first, then what they belong to
    const ue_t *u = &G.u; uint64_t p; int k = 0, n = ue_list(u, g + 0x38, 24, &p); for (int i = 0; i <= n && k < most; i++) { uint64_t a = i < n ? p + 0x30ull * (unsigned)i : g + 8, t; uint8_t st = 0; if (u->rd(a + GOAL_TAG, &t, 8) && u->rd(a + GOAL_STATE, &st, 1) && (uint32_t)t && st == 3) out[k++] = t; }
    return k;
}
static double orb_far(const double *a, const double *b) { return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
/** How full a character's boost in space is, 0 to 1, + 1; 0 when it is not found. In the numbers of its ability system (an AttributeSet: SpaceBoost 0x1f0, MaxSpaceBoost 0x200; what counts now is 0xc into
 *  each), which hang on the character or on its player's state */
static double orb_boost(uint64_t c, int omura) {
    enum { NOW = 0x1fc, MOST = 0x20c }; static uint64_t looked[2], set[2]; const ue_t *u = &G.u; if (looked[omura] != G.looked) {
        looked[omura] = G.looked; set[omura] = 0; for (int i = 0; i < G.n[K_STATS] && !set[omura]; i++) {
            uint64_t x = G.at[K_STATS][i], a = orb_owner(x); float m = ue_f32(u, x + MOST), v = ue_f32(u, x + NOW); if (!ue_alive(u, x) || !(m > .01f && m < 1e6f && v >= 0 && v <= m * 1.01f)) continue; int his = a == c; char s[96];
            if (!his && a && ue_oname(u, ue_class(u, a), s, sizeof s) && strstr(s, "PlayerState")) { uint64_t w[128]; if (u->rd(a, w, sizeof w)) for (int k = 5; k < 128 && !his; k++) his = w[k] == c; } if (his) set[omura] = x;
        }
#ifndef ORB_TEST
        static int told; if (told < 6) { told++; uint64_t x = set[omura]; LOG("orb companion: the boost of %s: %s, %.1f of %.1f (%d sets of numbers)", omura ? "Omura" : "Maki", x ? "found" : "not found", x ? ue_f32(u, x + NOW) : 0, x ? ue_f32(u, x + MOST) : 0, G.n[K_STATS]); }
#endif
    }
    uint64_t x = set[omura]; if (!x || !ue_alive(u, x)) return 0; float m = ue_f32(u, x + MOST), v = ue_f32(u, x + NOW); return m > .01f && v >= 0 ? 1 + fminf(1, v / m) : 0;
}
/** A character's camera: {x, y, z, pitch, yaw, how wide it sees (degrees from side to side)}. It is behind the character, so what is in the middle of the picture is found from there. The controller's
 *  PlayerCameraManager and the view in it (place, turn, width: 24, 24 and 4 bytes) are not in the tables' names: found by their kind and by what they hold, near the character and turned as the controller is. With room for ten: + the part of the
 *  screen that is this character's (left, top, width, height; 0 to 1), all 0 when it is not known */
static double orb_turned(double d) { d = fmod(d, 360); return fabs(d > 180 ? d - 360 : d < -180 ? d + 360 : d); }
static int orb_view(const uint8_t *b, const double *at, const double *turn, double most, double *out) {
    float w; memcpy(out, b, 48); memcpy(&w, b + 48, 4); if (!(w > 20 && w < 140)) return 0; for (int i = 0; i < 3; i++) if (!(fabs(out[i] - at[i]) < 2500)) return 0;
    if (!(fabs(out[3]) < 361 && fabs(out[4]) < 361) || orb_turned(out[3] - turn[0]) > most || orb_turned(out[4] - turn[1]) > most) return 0; out[5] = w; return 1;
}
/** The part of the screen a player has, in the engine's LocalPlayer (Origin and Size, four doubles that no table names): found once by two players who share the screen side by side, or one above the other */
static struct { uint32_t off; } g_part;
static int orb_half(const double *a, const double *b) {
    for (int q = 0; q < 2; q++) if (a[q] == 0 && b[q] == .5 && a[1 - q] == 0 && b[1 - q] == 0 && a[2 + q] == .5 && b[2 + q] == .5 && a[3 - q] == 1 && b[3 - q] == 1) return 1; return 0;
}
static int orb_screen(uint64_t lp, double *out) {
    const ue_t *u = &G.u; uint64_t p; memset(out, 0, 32); if (!g_part.off) {
        static uint64_t next; uint64_t t = orb_now(); if (t < next) return 0; next = t + 1000; if (ue_list(u, G.players, 8, &p) < 2) return 0; uint64_t one = ue_ptr(u, p), two = ue_ptr(u, p + 8); double a[128], b[128]; if (!u->rd(one, a, sizeof a) || !u->rd(two, b, sizeof b)) return 0;
        for (uint32_t i = 5; i + 4 <= 128 && !g_part.off; i++) if (orb_half(a + i, b + i) || orb_half(b + i, a + i)) g_part.off = i * 8;
#ifndef ORB_TEST
        if (g_part.off) LOG("orb companion: the players' parts of the screen at 0x%x: %.2f %.2f %.2f %.2f and %.2f %.2f %.2f %.2f", g_part.off, a[g_part.off / 8], a[g_part.off / 8 + 1], a[g_part.off / 8 + 2], a[g_part.off / 8 + 3], b[g_part.off / 8], b[g_part.off / 8 + 1], b[g_part.off / 8 + 2], b[g_part.off / 8 + 3]);
#endif
        if (!g_part.off) return 0;
    }
    if (!lp || !u->rd(lp + g_part.off, out, 32)) return 0; for (int i = 0; i < 4; i++) if (!(out[i] >= 0 && out[i] <= 1)) { memset(out, 0, 32); return 0; } return out[2] > 0 && out[3] > 0;
}
static int orb_camera(double *out, int n, int omura) {
    enum { FROM = 0x280, SPAN = 0x2800 }; static struct { uint32_t man, view; } g; static uint64_t next; const ue_t *u = &G.u; if (n < 6 || !u->names || !u->objs || !G.state || !ue_alive(u, G.state)) return 0;
    uint64_t c = ue_ptr(u, G.state + (omura ? GS_OMURA : GS_MAKI)), k, m; double at[3], turn[3]; if (!ue_alive(u, c) || !orb_world(ue_ptr(u, c + ACTOR_ROOT), at, NULL) || !(k = ue_ptr(u, c + CH_CONTROLLER)) || !u->rd(k + CTRL_TURN, turn, sizeof turn)) return 0;
    if (g.view) { uint8_t b[56]; if ((m = ue_ptr(u, k + g.man)) && ue_alive(u, m) && u->rd(m + g.view, b, sizeof b) && orb_view(b, at, turn, 40, out)) { if (n < 10) return 6; orb_screen(ue_ptr(u, k + CTRL_PLAYER), out + 6); return 10; } }
    uint64_t t = orb_now(); if (t < next) return 0; next = t + 400;
    for (uint32_t o = 0x328; o < 0x480; o += 8) {
        if (!(m = ue_ptr(u, k + o)) || !ue_alive(u, m) || !ue_isa(u, m, "PlayerCameraManager")) continue; static uint8_t b[SPAN]; uint32_t got = 0; while (got < SPAN && u->rd(m + FROM + got, b + got, 256)) got += 256;
        for (uint32_t i = 0; i + 56 <= got; i += 8) if (orb_view(b + i, at, turn, 3, out)) {
            g.man = o; g.view = FROM + i;
#ifndef ORB_TEST
            static int told; if (told < 4) { told++; LOG("orb companion: the camera of %s: at 0x%x of its manager (0x%x), %.0f from the character, sees %.0f degrees", omura ? "Omura" : "Maki", g.view, o, sqrt((out[0] - at[0]) * (out[0] - at[0]) + (out[1] - at[1]) * (out[1] - at[1]) + (out[2] - at[2]) * (out[2] - at[2])), out[5]); }
#endif
            if (n < 10) return 6; orb_screen(ue_ptr(u, k + CTRL_PLAYER), out + 6); return 10;
        }
        break;
    } return 0;
}
static int orb_task(double *out, int n, int omura) {
    const ue_t *u = &G.u; if (n < 20 || !u->names || !u->objs || !G.state || !ue_alive(u, G.state)) return 0; memset(out, 0, 20 * sizeof *out);
    uint64_t c[2] = {ue_ptr(u, G.state + GS_MAKI), ue_ptr(u, G.state + GS_OMURA)}, me = c[omura]; double at[3], v[3], best = 1e18; if (!ue_alive(u, me) || !orb_world(ue_ptr(u, me + ACTOR_ROOT), at, NULL)) return 0; out[0] = 1;
    for (int i = 0; i < G.n[K_DRONE]; i++) {
        uint64_t x = G.at[K_DRONE][i]; uint8_t st = 0; if (!ue_alive(u, x) || !u->rd(x + CHIBI_STATE, &st, 1) || (st != 1 && st != 2) || !orb_world(ue_ptr(u, x + ACTOR_ROOT), v, NULL)) continue; double d = orb_far(at, v); if (d >= best) continue; best = d; memcpy(out + 1, v, 24); out[4] = (double)x; out[5] = st;
        float l = ue_f32(u, x + CHIBI_LEFT), m = ue_f32(u, x + CHIBI_MOST); if (m > .1f && m < 3600 && l > -60 && l <= m * 1.5f) { out[16] = l > 0 ? l : 0; out[17] = m; }
    }
    out[19] = orb_boost(me, omura);
    { uint64_t h = orb_hand(me), x = h ? ue_ptr(u, h + HAND_NOW) : 0; out[18] = x && ue_alive(u, x) && orb_state(x) != 0; }
    static struct { uint64_t at; double v[10]; } kept[2]; uint64_t now = orb_now(); if (kept[omura].at && now < kept[omura].at + 400) { memcpy(out + 6, kept[omura].v, sizeof kept[omura].v); return 20; }   // (the rest seldom: it goes over all of them)
    uint64_t goals = ue_ptr(u, G.state + GS_GOALS), t[12], o[12]; best = 1e18; if (goals && ue_alive(u, goals)) {
        int k = orb_tags(goals + (omura ? GOAL_OMURA : GOAL_MAKI), t, 12), l = orb_tags(goals + (omura ? GOAL_MAKI : GOAL_OMURA), o, 12);
        for (int a = 0; a < k && best > 1e17; a++) for (int i = 0; i < G.n[K_MARK]; i++) {
            uint64_t x = G.at[K_MARK][i]; if (!ue_alive(u, x) || !orb_marks(x, t[a]) || !orb_world(ue_ptr(u, x + ACTOR_ROOT), v, NULL)) continue; double d = orb_far(at, v); if (d >= best) continue; best = d; out[6] = 1; memcpy(out + 7, v, 24); out[10] = 1; for (int b = 0; b < l; b++) if (o[b] == t[a]) out[10] = 0;
        }
    }
    double by = 350, tool = 6000; for (int i = 0; i < G.n[K_USE]; i++) {
        uint64_t x = G.at[K_USE][i]; if (!ue_alive(u, x) || orb_state(x) != 0 || !orb_near(x, v)) continue; double d = orb_far(at, v); if (out[6] != 0 && orb_far(out + 7, v) < by) { by = orb_far(out + 7, v); out[11] = (double)x; } if (d < tool && orb_rack(orb_owner(x))) { tool = d; out[12] = (double)x; memcpy(out + 13, v, 24); }
    } kept[omura].at = now; memcpy(kept[omura].v, out + 6, sizeof kept[omura].v); return 20;
}
/** The other place of a thing for two: of one group, of one actor, of parts of one whole, or the nearest of the doubles close by. 0: none */
static uint64_t orb_pair(uint64_t x) {
    static uint64_t last, found; static int32_t many; const ue_t *u = &G.u; if (x == last && many == G.n[K_USE] && (!found || ue_alive(u, found))) return found; last = x; many = G.n[K_USE]; found = 0;
    double a[3], b[3], best = 1e18; int top = 0; uint64_t ox = orb_owner(x), wx = orb_whole(ox); int dx = orb_double(ox), seat = orb_seat(ox), rack = orb_rack(ox); if (!orb_near(x, a)) return 0;
    for (int i = 0; i < G.n[K_USE]; i++) {
        uint64_t y = G.at[K_USE][i], oy, wy; if (y == x || !ue_alive(u, y) || !orb_near(y, b)) continue; double d = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); if (d > 3000. * 3000) continue;
        oy = orb_owner(y); wy = orb_whole(oy); int k = seat && orb_seat(oy) == 3 - seat ? 5 : orb_grouped(ox, wx, oy, wy) ? 4 : oy == ox ? 3 : (wx && wx == wy) || wy == ox || (wx && wx == oy) ? 2 : (dx && d < 1500. * 1500 && orb_double(oy)) || (rack && d < 1500. * 1500 && orb_state(y) == 0 && orb_rack(oy)) ? 1 : 0; if (!k || k < top || (k == top && d >= best)) continue; top = k; best = d; found = y;
    } return found;
}
static uint64_t orb_hand(uint64_t c) { const ue_t *u = &G.u; for (int i = 0; c && i < G.n[K_HAND]; i++) if (ue_alive(u, G.at[K_HAND][i]) && (ue_ptr(u, G.at[K_HAND][i] + HAND_OF) == c || orb_owner(G.at[K_HAND][i]) == c)) return G.at[K_HAND][i]; return 0; }
static int orb_state(uint64_t x) { uint8_t s = 0; return x && G.u.rd(x + USE_STATE, &s, 1) && s < 4 ? s : 0; }
/** Whether that hand (or its character) is on it */
static int orb_by(uint64_t x, uint64_t hand) { uint64_t w = ue_ptr(&G.u, x + USE_WHO); return w && (w == hand || w == ue_ptr(&G.u, hand + HAND_OF)); }
/** For the partner, omura 0 or 1 the one the player moves: {what they are at (its address), its state, theirs, the other place of it, | the place looked at: here, x, y, z, state, in the partner's reach, in the
 *  partner's hand}. The place looked at is pin when that is not 0, else the other place */
static int orb_spots(double *out, int n, uint64_t pin, int omura) {
    const ue_t *u = &G.u; if (n < 11 || !u->names || !u->objs || !G.state || !ue_alive(u, G.state)) return 0; memset(out, 0, 11 * sizeof *out);
    uint64_t me = orb_hand(ue_ptr(u, G.state + (omura ? GS_OMURA : GS_MAKI))), it = orb_hand(ue_ptr(u, G.state + (omura ? GS_MAKI : GS_OMURA))), x = me ? ue_ptr(u, me + HAND_NOW) : 0, p; double v[3]; if (!x && me) x = ue_ptr(u, me + HAND_BEST); if (x && !ue_alive(u, x)) x = 0;
    if (x) { p = orb_pair(x); out[0] = (double)x; out[1] = orb_state(x); out[2] = out[1] != 0 && orb_by(x, me); out[3] = (double)p; if (n > 11) out[11] = orb_rack(orb_owner(x)); } else { p = 0; if (n > 11) out[11] = 0; }
    if (pin) p = ue_alive(u, pin) ? pin : 0;
    if (p && orb_near(p, v)) { out[4] = 1; memcpy(out + 5, v, 24); out[8] = orb_state(p); out[9] = it && (ue_ptr(u, it + HAND_BEST) == p || ue_ptr(u, it + HAND_NOW) == p); out[10] = it && out[8] != 0 && orb_by(p, it); }
    return 11;
}
/** The game's own table of buttons, "<context> <action> <key>" a line, from its mapping contexts in memory. The list in a context and the entries' size are found by their shape: evenly spaced pointers at
 *  input actions, each with a key's name close behind (or before) */
static int orb_keys(char *buf, size_t cap) {
    const ue_t *u = &G.u; js_t j = {buf, 0, cap}; static uint64_t w[0x3000 / 8]; char c[96], a[96], k[96]; if (!u->names || !u->objs || !cap) return 0; buf[0] = 0;
    for (int i = 0; i < G.n[K_KEYS]; i++) {
        uint64_t o = G.at[K_KEYS][i], p; if (!ue_alive(u, o) || !ue_oname(u, o, c, sizeof c)) continue;
        for (uint64_t at = 0x28; at < 0x130; at += 8) {
            int n = ue_list(u, o + at, 200, &p); if (n < 1) continue; size_t len = (size_t)n * 0x100; if (len > sizeof w) len = sizeof w; while (len >= 0x40 && !u->rd(p, w, len)) len /= 2; if (len < 0x40) continue;
            int hits[200], h = 0; for (size_t q = 0; q < len / 8 && h < n && h < 200; q++) { if (w[q] <= 0xffff || (w[q] & 7) || !ue_alive(u, w[q]) || !ue_isa(u, w[q], "InputAction")) continue; if (h >= 2 && (int)q - hits[h - 1] != hits[1] - hits[0]) continue; hits[h++] = (int)q; }
            int any = 0; for (int e = 0; e < h; e++) for (int q = hits[e] - 4; q < hits[e] + 6; q++) {
                if (q < 0 || q == hits[e] || (size_t)q >= len / 8 || !ue_name(u, (uint32_t)w[q], k, sizeof k) || strncmp(k, "Gamepad_", 8) || !ue_oname(u, w[hits[e]], a, sizeof a)) continue;
                js(&j, "%s %s %s\n", c, a, k); any = 1; break;
            }
            if (any) break;
        }
    }
    return j.n < cap ? (int)j.n : 0;
}
#ifndef ORB_TEST
/** The same reader thread as nxhost_orb_live's */
__attribute__((visibility("default"))) int nxhost_orb_places(double *out, int n) { return G.u.rd ? orb_places(out, n) : 0; }
__attribute__((visibility("default"))) int nxhost_orb_spots(double *out, int n, double pin, int omura) {
    if (!G.u.rd) return 0; static uint64_t seen; int k = orb_spots(out, n, (uint64_t)pin, omura);
    if (k && out[1] != 0 && (uint64_t)out[0] != seen) {   // the log says what is used and what goes with it, so it tells whether these fields are right
        static int told; char a[96], b[96] = "nothing"; seen = (uint64_t)out[0]; ue_oname(&G.u, ue_class(&G.u, orb_owner(seen)), a, sizeof a); if (out[3] != 0) ue_oname(&G.u, ue_class(&G.u, orb_owner((uint64_t)out[3])), b, sizeof b);
        if (told++ < 60) LOG("orb companion: %s uses %s (state %.0f), with it goes %s; %d things to use, %d hands, %d groups", omura ? "Omura" : "Maki", a, out[1], b, G.n[K_USE], G.n[K_HAND], G.n[K_GROUP]);
    } return k;
}
__attribute__((visibility("default"))) int nxhost_orb_seats(void) { return G.u.rd ? orb_seats() : 0; }
__attribute__((visibility("default"))) int nxhost_orb_aims(double *out, int n, int from) {
    if (!G.u.rd) return 0;
    if (from >= 10) return orb_strong(from - 10);   // 10 to 12: how strong the game's help with aiming is to be
    if (from == 5 || from == 6) return orb_camera(out, n, from == 6);   // the camera of Maki, or Omura
    if (from > 2) {   // 3 and 4: what Maki, or Omura, could be doing
        int k = orb_task(out, n, from == 4); static int said; static double old[4]; double key[4] = {out[4], out[5], out[7], out[12]}; if (k && said < 80 && memcmp(key, old, sizeof key)) { said++; memcpy(old, key, sizeof key); char a[96] = "nothing"; if (out[11] != 0) ue_oname(&G.u, ue_class(&G.u, orb_owner((uint64_t)out[11])), a, sizeof a);
            LOG("orb companion: %s could: robot %s at %.0f %.0f %.0f, state %.0f, %.1f of %.1f s left; objective %s at %.0f %.0f %.0f%s, to use there %s; a tool %s; %d robots, %d markers, %d racks and things", from == 4 ? "Omura" : "Maki", out[4] != 0 ? "here" : "none", out[1], out[2], out[3], out[5], out[16], out[17], out[6] != 0 ? "marked" : "not marked", out[7], out[8], out[9], out[10] != 0 ? ", theirs alone" : "", a, out[12] != 0 ? "near" : "none", G.n[K_DRONE], G.n[K_MARK], G.n[K_USE]); }
        static uint64_t next; static int more; uint64_t t = orb_now(); if (k && more < 14 && t >= next && out[6] == 0) {   // the objectives' tags and the markers', by name: they are to meet
            next = t + 45000; more++; char s[900] = "", b[96]; size_t j = 0; uint64_t g = ue_ptr(&G.u, G.state + GS_GOALS), on[12], p; int m = g ? orb_tags(g + (from == 4 ? GOAL_OMURA : GOAL_MAKI), on, 12) : 0; for (int i = 0; i < m && j < sizeof s - 100; i++) if (ue_name(&G.u, (uint32_t)on[i], b, sizeof b)) j += (size_t)snprintf(s + j, sizeof s - j, "%s ", b); j += (size_t)snprintf(s + j, sizeof s - j, "| markers: ");
            for (int i = 0; i < G.n[K_MARK] && j < sizeof s - 130; i++) { int c = -2; for (int q = 0; q < G.n[K_LISTEN]; q++) if (orb_owner(G.at[K_LISTEN][q]) == G.at[K_MARK][i]) c = ue_list(&G.u, G.at[K_LISTEN][q] + MARK_TAGS, 64, &p); uint32_t id = 0; b[0] = 0; if (c > 0 && G.u.rd(p, &id, 4)) ue_name(&G.u, id, b, sizeof b); j += (size_t)snprintf(s + j, sizeof s - j, "%d %s; ", c, b); }
            LOG("orb companion: objectives on: %s(%d listeners, %d things for the beam)", s, G.n[K_LISTEN], G.n[K_BEAMED]);
        }
        return k;
    }
    int k = orb_aims(out, n, from); static int told, was = -1; if (k > 0 && out[0] == 0) { static int none; static uint64_t next; uint64_t t = orb_now(); if (none < 12 && t >= next) { next = t + 20000; none++; uint64_t p; uint32_t st; LOG("orb companion: nothing to aim at from %s: %d targets in the look over all, %d in the manager's list", from == 0 ? "the ship" : from == 1 ? "Maki" : "Omura", G.n[K_AIM], orb_aim_list(&p, &st)); } } static uint64_t last; if (k > 0 && told < 60 && ((int)out[0] != was || (uint64_t)out[5] != last) && out[0] > 0) {   // what the targets are, so the log tells what there is to shoot
        static uint64_t next; uint64_t t = orb_now(); if (t < next) return k; next = t + 1500; was = (int)out[0]; last = (uint64_t)out[5]; told++; char s[600] = "", a[96]; size_t j = 0; double o[3] = {out[1], out[2], out[3]};
        for (int i = 0; i < was && i < 4; i++) { const double *e = out + 5 + 7 * i; ue_oname(&G.u, ue_class(&G.u, orb_owner((uint64_t)e[0])), a, sizeof a); j += (size_t)snprintf(s + j, sizeof s - j, "%s%s %.0f from the ship, reach %.0f, %.0f degrees%s", i ? "; " : "", a, sqrt((e[1] - o[0]) * (e[1] - o[0]) + (e[2] - o[1]) * (e[2] - o[1]) + (e[3] - o[2]) * (e[3] - o[2])), e[4], fmod(e[6], 1000), fmod(e[5], 128) > 0 ? ", aimed at" : ""); if (j >= sizeof s) break; }
        LOG("orb companion: %d to aim at (%s): %s", was, g_aims.off ? "the manager's list" : "from the look over all", s);
    } return k;
}
__attribute__((visibility("default"))) int nxhost_orb_keys(char *out, size_t cap) {
    int n = G.u.rd ? orb_keys(out, cap) : 0; static int told; if (n > 0 && !told) { told = 1; LOG("orb companion: the game's buttons:");   // (all of them, in pieces the log takes whole; the game's own test buttons left out)
        char part[3600]; size_t k = 0; for (const char *l = out, *e; *l; l = e) { e = strchr(l, '\n'); e = e ? e + 1 : l + strlen(l); size_t m = (size_t)(e - l); if (!strncmp(l, "IMC_Debug", 9) || m > 400) continue; if (k + m + 1 > sizeof part) { LOG("%.*s", (int)k, part); k = 0; } memcpy(part + k, l, m); k += m; } if (k) LOG("%.*s", (int)k, part); } return n;
}
static const char BUILD[] = "d6efcc0a51c1c792e1a83d986077ce97";
/** DM_ORB_DUMP=1 (live): every class of the game's with how many objects it has, and where those of its managers are, once into DM_TEMP/orb_objects.txt */
static void orb_dump(void) {
    static _Atomic int done; const char *e = getenv("DM_ORB_DUMP"), *t = getenv("DM_TEMP"); if (!e || atoi(e) < 1 || !t || atomic_exchange(&done, atoi(e)) == atoi(e)) return;
    char path[600], s[96], c[96], o[96]; snprintf(path, sizeof path, "%s/orb_objects.txt", t); FILE *f = fopen(path, "w"); if (!f) return; int n = 0;
    for (int32_t i = 0; i < G.u.num; i++) { uint64_t x = ue_obj(&G.u, i); uint32_t fl = 0; if (!x || !G.u.rd(x + 8, &fl, 4) || (fl & 0x10) || !ue_oname(&G.u, ue_class(&G.u, x), c, sizeof c)) continue; if (strncmp(c, "Orb", 3) && strncmp(c, "OB", 2) && strncmp(c, "BP_", 3) && strncmp(c, "WBP_", 4) && strncmp(c, "DA_", 3)) continue; ue_oname(&G.u, x, s, sizeof s); ue_oname(&G.u, ue_ptr(&G.u, x + OUTER), o, sizeof o); fprintf(f, "%llx\t%s\t%s\t%s\n", (unsigned long long)x, c, s, o); n++; }
    fclose(f); LOG("orb companion: %d of the game's %d objects listed in %s (DM_ORB_DUMP)", n, G.u.num, path);
}
// What is known now as JSON (UTF-8). 0: nothing yet; -1: another build, which is not read. One caller at a time (the companion's reader thread)
__attribute__((visibility("default"))) int nxhost_orb_live(uint8_t *buf, size_t cap) {
    static _Atomic int looked; if (!atomic_load(&looked)) {
        const char *id = dm_main_build(); if (!id) return 0; int ok = -1;
        if (!strcmp(id, BUILD)) for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) { G.u.rd = orb_rd; G.from = (uint64_t)(uintptr_t)g_mod[i].base + g_mod[i].data_off; G.to = (uint64_t)(uintptr_t)g_mod[i].base + (g_mod[i].image_size > g_mod[i].size ? g_mod[i].image_size : g_mod[i].size); g_world.off = 0x210; ok = 1; }
        atomic_store(&looked, ok);
    }
    if (atomic_load(&looked) < 0) return -1;
    int had = G.u.names && G.u.objs; uint64_t t0 = orb_now(); int n = orb_read((char *)buf, cap); uint64_t ms = orb_now() - t0;
    static int told_world; if (g_world.off && !told_world) { told_world = 1; LOG("orb companion: places in the world at %#x of a component", g_world.off); }
    static int told_none; if (!had && G.tries > told_none && !(G.u.names && G.u.objs)) { if (!told_none || G.tries == 6) LOG("orb companion: look %d: the name table %s, the object table %s", G.tries, G.u.names ? "found" : "not found", G.u.objs ? "found" : "not found"); told_none = G.tries; }
    if (!had && G.u.names && G.u.objs) LOG("orb companion: names at data+%#llx, %d objects at data+%#llx (entries of %u, the pointer at %u), %llu ms", (unsigned long long)(G.u.names - G.from), G.u.num, (unsigned long long)(G.table - G.from), G.u.stride, G.u.off, (unsigned long long)ms);
    if (n > 0) {   // the log says what was read when the place or an objective changes, so it tells whether these fields are right
        static char last[160]; static int told; char key[160]; const char *a = strstr((char *)buf, "\"spot\""), *b = strstr((char *)buf, "\"goal\""); snprintf(key, sizeof key, "%.60s|%.90s", a ? a : (char *)buf, b ? b : "");
        if (strcmp(key, last) && told < 60) { told++; strcpy(last, key); LOG("orb companion: %d bytes in %llu ms, found %d %d %d %d %d %d: %.1500s", n, (unsigned long long)ms, G.n[0], G.n[1], G.n[2], G.n[3], G.n[4], G.n[5], (char *)buf); }
        orb_dump();
    }
    return n;
}
#endif
