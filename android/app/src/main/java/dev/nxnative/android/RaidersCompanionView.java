// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The companion of Splatoon Raiders for the second screen. It answers what a player asks between and during raids: where to go next and what for, how to beat who waits there, what the ship and the
 * gadgets cost, where each material comes from, and where relics, scrolls and compasses turn up. All of it is read from the player's own copy while it runs (RaidersWords), and it is put together from
 * the game's own pictures (RaidersArt) on paint of our own (InkLook): no name or picture of the game is in the app, and nothing of the game or its save is changed. Where the player is, what they have done and what they
 * carry comes from the running game (RaidersState), read and never written; what lies further on stays hidden until then. Only a version of the game it cannot read asks the player instead.
 */
final class RaidersCompanionView extends LinearLayout {
    // two inks on a dark ground (InkLook), the player's choice: LIME the first ink, HEAD the second, BRIGHT the first as words, TEAL a quiet button, the rest between them and the ground
    private static int CREAM, SOFT, TEAL, DEEP, ROW, LIME, SLATE, PAPER, SHEET, ORANGE, RUST, CORAL, BRIGHT, NIGHT, HEAD, EDGE;
    private static void inks(int i) {
        int a = InkLook.ink(i, 0), b = InkLook.ink(i, 1), g = InkLook.ink(i, 2), w = 0xFFFFFFFF; CREAM = 0xFFFAF8FF; SOFT = InkLook.mix(g, w, .70f); TEAL = InkLook.mix(g, b, .42f); SLATE = InkLook.mix(g, w, .26f); DEEP = InkLook.mix(g, w, .085f) & 0xF4FFFFFF; ROW = InkLook.mix(g, w, .07f) & 0xEEFFFFFF;
        LIME = ORANGE = a; HEAD = b; BRIGHT = InkLook.words(a); RUST = InkLook.mix(g, a, .5f); PAPER = InkLook.mix(b, w, .80f); SHEET = 0xFFF6F3FF; CORAL = 0xFFFF7A6B; NIGHT = InkLook.on(a); EDGE = InkLook.mix(b, w, .12f);
    }
    private static final String[] TAB = {"Next", "Raids", "Salmonids", "Build", "Find", ""}, SIGN = {"ExplorationBot_10", "WorldMapIcon_00", "CampBtn_18", "WorldMapIcon_17", "Compass_00", "Screw_00"}; private static final int NEXT = 0, RAIDS = 1, FOES = 2, BUILD = 3, FIND = 4, OPTIONS = 5;
    private static final String[] KIND = {"Island raid", "Crystal mine", "Ruins", "Den", "Boss", "Challenge"}, PART = {"First islands", "Part 1", "Part 2", "Part 3", "Final raid", "After the story"};

    private final String titleId; private final SharedPreferences prefs; private final RaidersArt art; private final boolean given; private RaidersWords words; private String trouble = ""; private boolean reading, waiting; private final float[] rate = new float[8]; private final RectF r = new RectF(); private final Rect cut = new Rect();
    private final ExecutorService load = Executors.newSingleThreadExecutor(q -> { Thread t = new Thread(q, "raiders"); t.setDaemon(true); t.setPriority(Thread.MIN_PRIORITY); return t; });
    private final LinearLayout body; private final LinearLayout[] tabs = new LinearLayout[TAB.length]; private final TextView[] names = new TextView[TAB.length]; private final TextView fps; private ScrollView scroller; private String shown = "";
    /** How much help: nothing but what the player has and has done; a nudge, with the rest a tap away; or all of it at once. opened: what was tapped open since the app started */
    private static final int NONE = 0, LIGHT = 1, FULL = 2; private int guide; private final Set<String> opened = new HashSet<>();
    private int tab, reach, seek; private boolean all; private String pin; private final Set<String> done = new TreeSet<>(); private final ArrayDeque<String> pages = new ArrayDeque<>();   // pages: what was opened over the tab, "place/<id>", "foe/<id>", "build/<id>" or "drop/<material>", the last on top
    private int ink, warm = -1, beat; private Bitmap ground; private final RaidersCool.Heat heat = new RaidersCool.Heat(new File("/sys/class/thermal"));
    /** The chip's temperature every third second, beside the frame rate */
    private void warmth() { if (given || beat++ % 3 != 0) return; load.execute(() -> { int t = heat.read(); post(() -> warm = t); }); }
    private String gauge(boolean ok) { String f = ok ? Math.round(rate[3] == 1 ? rate[1] : rate[0]) + " fps" : ""; return warm < 0 ? f : warm + "\u00B0C" + (f.isEmpty() ? "" : "\n" + f); }
    private final Runnable tick = new Runnable() { @Override public void run() { boolean ok = Native.fps(rate); warmth(); String now = gauge(ok); if (!now.contentEquals(fps.getText())) fps.setText(now); if (words == null && !reading) read(); else if (words != null) ask(); postDelayed(this, words == null ? 3000 : 1000); } };
    /** The player's progress by the running game, null before the first; auto: the game says it, so nothing is ticked off by hand */
    private RaidersState live; private boolean auto, asking, touching, late; private int silent; private final ByteBuffer buf = ByteBuffer.allocateDirect(32768); private String said = "", went, raid = "";   // raid: the page that opened by itself when the player set out

    RaidersCompanionView(Context c, String titleId) { this(c, titleId, null); }
    /** pictures: where the game's come from; null for the running game */
    RaidersCompanionView(Context c, String titleId, RaidersArt.Pictures pictures) {
        super(c); StarFoxCompanionView.fonts(c); this.titleId = titleId; given = pictures != null; auto = !given; prefs = Prefs.of(c); ink = Math.max(0, Math.min(InkLook.count() - 1, prefs.getInt(key("ink"), 0))); inks(ink); tab = Math.max(0, Math.min(FIND, prefs.getInt(key("page"), NEXT))); reach = Math.max(0, Math.min(RaidersWords.AFTER, prefs.getInt(key("reach"), 0))); all = prefs.getBoolean(key("all"), false); guide = Math.max(NONE, Math.min(FULL, prefs.getInt(key("guide"), FULL))); pin = prefs.getString(key("pin"), ""); done.addAll(prefs.getStringSet(key("done"), new HashSet<>()));
        Runnable came = () -> { if (!waiting) { waiting = true; postDelayed(() -> { waiting = false; redraw(this); }, 60); } }; art = given ? new RaidersArt(pictures, came) : RaidersArt.of(c, came);
        setOrientation(VERTICAL); setBackground(new Workshop()); LinearLayout bar = row(); bar.setBackground(new Drips()); bar.setPadding(dp(5), dp(5), dp(4), dp(15));
        for (int i = 0; i < tabs.length; i++) {
            final int t = i; LinearLayout b = column(); b.setGravity(Gravity.CENTER); b.addView(piece(SIGN[i], i == OPTIONS ? 25 : 27)); names[i] = text(TAB[i], 14, CREAM, plain()); names[i].setMaxLines(1); names[i].setGravity(Gravity.CENTER); if (i != OPTIONS) b.addView(names[i]); b.setContentDescription(i == OPTIONS ? "Options" : TAB[i]);
            tap(b, v -> { pages.clear(); open(t); }); tabs[i] = b; LayoutParams p = new LayoutParams(0, dp(52), new float[] {.85f, .85f, 1.15f, .85f, .85f, .55f}[i]); if (i > 0) p.leftMargin = dp(3); bar.addView(b, p);
        }
        fps = text("", 13.5f, NIGHT, plain()); fps.setGravity(Gravity.CENTER); bar.addView(fps, new LayoutParams(dp(50), LayoutParams.WRAP_CONTENT)); addView(bar, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        body = column(); body.setPadding(dp(8), dp(1), dp(8), 0); addView(body, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); show();
    }
    private String key(String k) { return "spl_" + k + "@" + titleId; }
    private void open(int t) { tab = t; if (t != OPTIONS) prefs.edit().putInt(key("page"), t).apply(); shown = ""; show(); }
    private void go(String page) { if (!page.equals(pages.peek())) pages.push(page); show(); }
    private void back() { pages.poll(); show(); }
    private Typeface plain() { Typeface t = art == null ? null : art.body; return t != null ? t : StarFoxCompanionView.BODY; }
    /** The game's large letters have Latin only: another writing keeps the text's own */
    private Typeface big(String s) { Typeface t = art == null ? null : art.big; if (t == null) return plain(); for (int i = 0; i < s.length(); i++) if (s.charAt(i) > 0x17F && s.charAt(i) != 0x2019) return plain(); return t; }
    private static void redraw(View v) { v.invalidate(); if (v instanceof android.view.ViewGroup) { android.view.ViewGroup g = (android.view.ViewGroup) v; for (int i = 0; i < g.getChildCount(); i++) redraw(g.getChildAt(i)); } }

    // ---------- The game's files ----------
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); removeCallbacks(tick); post(tick); }
    @Override protected void onDetachedFromWindow() { removeCallbacks(tick); super.onDetachedFromWindow(); }
    private void read() {
        if (given) return; reading = true; String e = GameLanguage.env(Prefs.gameLang(getContext(), titleId), GameSettings.phoneTag()), language = e == null ? "en-US" : e.substring(e.indexOf('=') + 1); File cache = getContext().getCacheDir();
        load.execute(() -> {
            long t = System.nanoTime(); File tmp = new File(cache, "spl.tmp"); RaidersWords w = null; String bad = "";
            try { if (Native.gameUnpack("RSDB/HuntDungeonInfo.Product.110.rstbl.byml.zs", tmp.getPath()) > 0) w = new RaidersWords(p -> { if (Native.gameUnpack(p, tmp.getPath()) <= 0) throw new IOException("no " + p); return Files.readAllBytes(tmp.toPath()); }, language); } catch (IOException | RuntimeException x) { bad = String.valueOf(x.getMessage()); } finally { tmp.delete(); }
            if (w != null) Native.note("[nxlaunch] companion: the game's words in " + language + ": " + w.places.size() + " places, " + w.foes.size() + " Salmonids, " + w.relics.size() + " relics, " + w.scrolls.size() + " scrolls, " + w.builds.size() + " things to build in " + (System.nanoTime() - t) / 1000000 + " ms" + (w.lacks.isEmpty() ? "" : "; without " + w.lacks)); else if (!bad.isEmpty()) Native.note("[nxlaunch] companion: the game's tables: " + bad);
            RaidersWords k = w; String b = bad; if (w != null) art.letters(cache); post(() -> { reading = false; if (k != null) take(k); else if (!b.equals(trouble)) { trouble = b; show(); } });
            if (w != null) try { art.pieces(cache); post(this::dress); } catch (RuntimeException | Error x) { Native.note("[nxlaunch] companion: the game's look: " + x); }
        });
    }
    /** Asks the running game for the player's progress, every other second; a version it cannot read leaves it to the player after a while */
    private void ask() {
        if (given || asking || !auto) return; asking = true; RaidersWords w = words;
        load.execute(() -> { RaidersState s = null; int n = 0; try { n = Native.splRead(buf); if (n > 0) s = RaidersState.of(buf, n, w); } catch (IOException | RuntimeException e) { say("the progress: " + e.getMessage()); } RaidersState k = s; boolean other = n < 0; postDelayed(() -> asking = false, 1500); post(() -> { if (k != null) { silent = 0; take(k); } else if (live == null && (other || ++silent == 300)) { auto = false; say("this version of the game does not tell the progress"); show(); } }); });
    }
    private void say(String s) { if (!s.equals(said)) { said = s; Native.note("[nxlaunch] companion: " + s); } }
    /** What the game says replaces what was kept from the last time; a record without any place is one the save is not loaded into yet */
    void take(RaidersState s) {
        if (s.same(live)) return; auto = true; if (!given) { say("the player's progress: " + s); if (live != null && s.last != null && !s.last.equals(went)) Native.note("[nxlaunch] companion: went to " + s.last + (s.done.contains(s.last) ? ", cleared before" : "")); } boolean out = live != null && s.last != null && !s.last.equals(went), back = !raid.isEmpty() && s.done.contains(raid) && !live.done.contains(raid); went = s.last; if (s.done.isEmpty() && s.ready.isEmpty() && s.reach == 0 && !done.isEmpty() && live == null) return;
        live = s; done.clear(); done.addAll(s.done); reach = s.reach; if (built(pin)) pin = ""; prefs.edit().putStringSet(key("done"), new HashSet<>(done)).putInt(key("reach"), reach).putString(key("pin"), pin).apply(); 
        if (back && pages.size() == 1 && ("place/" + raid).equals(pages.peek())) pages.clear(); if (back) raid = "";
        if (out && tab == NEXT && pages.isEmpty() && guide != NONE && !done.contains(s.last)) { raid = s.last; pages.push("place/" + raid); }   // who waits there, at a glance
        if (touching) late = true; else show();
    }
    private boolean built(String id) { return done.contains("build_" + id); }
    /** The screen is not made again under a finger */
    @Override public boolean dispatchTouchEvent(android.view.MotionEvent e) { int a = e.getActionMasked(); touching = a != android.view.MotionEvent.ACTION_UP && a != android.view.MotionEvent.ACTION_CANCEL; boolean b = super.dispatchTouchEvent(e); if (!touching && late) { late = false; postDelayed(() -> { if (touching) late = true; else show(); }, 700); } return b; }
    void take(RaidersWords w) { words = w; trouble = ""; dress(); }
    private void dress() { for (TextView t : names) t.setTypeface(plain()); fps.setTypeface(plain()); shown = ""; show(); redraw(this); }

    // ---------- What may be shown ----------
    private boolean open(RaidersWords.Place p) { return p != null && (all || p.part <= reach); }
    /** A Salmonid is shown from the first place it waits at; the lesser ones, met everywhere, from the start */
    private boolean open(RaidersWords.Foe f) { if (all) return true; if (f.at.isEmpty()) return f.rank == RaidersWords.LESSER; for (RaidersWords.Place p : f.at) if (open(p)) return true; return false; }
    private boolean open(RaidersWords.Relic x) { if (all) return true; for (RaidersWords.Place p : x.at) if (open(p)) return true; return false; }
    private boolean open(String material) { return all || !here(words.sources(material)).isEmpty(); }
    /** Those the player can go to: the first islands close once they are cleared, so they come last, and only when nowhere else has it */
    private List<RaidersWords.Place> here(List<RaidersWords.Place> l) { List<RaidersWords.Place> a = new ArrayList<>(), first = new ArrayList<>(); for (RaidersWords.Place p : l) if (open(p)) (p.part == 0 ? first : a).add(p); return a.isEmpty() ? first : a; }
    /** The level of the ship by what was built, 1 at first */
    private int ship() { int n = 1; for (RaidersWords.Build b : words.builds.values()) if (b.kind == RaidersWords.SHIP && done.contains("build_" + b.id)) n = Math.max(n, b.ship + 1); return n; }
    private boolean built(RaidersWords.Build b) { return done.contains("build_" + b.id); }
    private boolean told(String id) { return guide == FULL || guide == LIGHT && opened.contains(id); }
    /** What a tap shows, with light hints */
    private View more(String id, String s) { LinearLayout r = strip(); r.addView(text(s, 15.5f, BRIGHT, plain()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(tag("Show")); r.setContentDescription(s + ". Show"); tap(r, v -> { opened.add(id); show(); }); return r; }
    /** "2 scrolls and a compass" of what still lies hidden */
    private String left(RaidersWords.Place p) { int a = 0, c = 0; for (String k : hidden(p)) if (!done.contains(k)) if (k.startsWith("map_")) c++; else a++; String x = a == 0 ? "" : a == 1 ? "A scroll" : a + " scrolls", y = c == 0 ? "" : c == 1 ? "a compass" : c + " compasses"; return x.isEmpty() ? y.isEmpty() ? "" : Character.toUpperCase(y.charAt(0)) + y.substring(1) : y.isEmpty() ? x : x + " and " + y; }
    private void mark(String k) { if (auto) return; if (!done.remove(k)) done.add(k); prefs.edit().putStringSet(key("done"), new HashSet<>(done)).apply(); show(); }
    private void reach(int n) { if (auto) return; reach = Math.max(0, Math.min(RaidersWords.AFTER, n)); prefs.edit().putInt(key("reach"), reach).apply(); show(); }
    /** How many of a material the player has, below 0 while that is not known */
    private int has(String material) { return live == null ? -1 : live.has(material); }
    private boolean enough(RaidersWords.Build b) { return live != null && live.enough(b); }
    private void pin(String id) { pin = id; prefs.edit().putString(key("pin"), id).apply(); show(); }

    // ---------- Screens ----------
    private void show() {
        String page = pages.peek(), s = tab + "/" + seek + "/" + page; int y = s.equals(shown) && scroller != null ? scroller.getScrollY() : 0; shown = s; body.removeAllViews(); scroller = null;
        for (int i = 0; i < tabs.length; i++) { boolean on = i == tab; tabs[i].setBackground(on ? new Piece("TabCmn_00", HEAD, true) : null); tabs[i].setSelected(on); names[i].setTextColor(on ? InkLook.on(HEAD) : NIGHT); }
        LinearLayout l = column(); View side = null;
        if (tab == OPTIONS) options(l); else if (words == null) { waiting(); return; }
        else if (page != null) { String id = page.substring(page.indexOf('/') + 1); if (page.startsWith("foe/")) side = foe(l, words.foes.get(id)); else if (page.startsWith("place/")) place(l, words.places.get(id)); else if (page.startsWith("build/")) build(l, words.builds.get(id)); else drop(l, id); }
        else if (tab == NEXT) next(l); else if (tab == RAIDS) raids(l); else if (tab == FOES) foes(l); else if (tab == BUILD) builds(l); else find(l);
        ScrollView v = new ScrollView(getContext()); v.setVerticalScrollBarEnabled(false); v.setVerticalFadingEdgeEnabled(true); v.setFadingEdgeLength(dp(12)); l.setPadding(0, 0, 0, dp(14)); v.addView(l); scroller = v;
        if (side == null) body.addView(v, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); else { LinearLayout h = row(); h.setGravity(Gravity.TOP); h.addView(side, new LayoutParams(dp(190), LayoutParams.MATCH_PARENT)); LayoutParams p = new LayoutParams(0, LayoutParams.MATCH_PARENT, 1); p.leftMargin = dp(10); h.addView(v, p); body.addView(h, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); }
        if (y > 0) v.post(() -> v.scrollTo(0, y));
    }
    private void waiting() {
        LinearLayout c = column(); c.setGravity(Gravity.CENTER); boolean lost = !trouble.isEmpty(); TextView t = text(lost ? "Couldn't open the game's files" : "Getting things ready", 21, CREAM, plain()); t.setGravity(Gravity.CENTER); c.addView(t); TextView n = text(lost ? "Your game is fine. Send us the log and we'll sort it out." : "This fills in by itself once the game has started.", 15.5f, SOFT, plain()); n.setGravity(Gravity.CENTER); n.setPadding(dp(20), dp(6), dp(20), 0); c.addView(n); body.addView(c, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
    }

    // ---------- Next: where to go now, and what is still missing for the thing the player saves up for ----------
    /** The player at a glance, on splats: level, shards and the ship */
    private void hud(LinearLayout l) {
        if (live == null || live.done.isEmpty() && live.shards == 0) return; LinearLayout h = row(); String[][] v = {{String.valueOf(live.level), "Level"}, {count(live.shards), "Shards"}, {String.valueOf(ship()), "Ship level"}}; int[] c = {HEAD, LIME, HEAD};
        for (int i = 0; i < 3; i++) { LinearLayout b = column(); b.setGravity(Gravity.CENTER); b.setBackground(new Blob(c[i], 30 + i)); TextView n = line(v[i][0], 25, InkLook.on(c[i]), big(v[i][0])); n.setGravity(Gravity.CENTER); b.addView(n); TextView t = line(v[i][1], 14, InkLook.on(c[i]), plain()); t.setGravity(Gravity.CENTER); b.addView(t); b.setContentDescription(v[i][1] + " " + v[i][0]); LayoutParams p = new LayoutParams(0, dp(66), i == 1 ? 1.25f : 1); if (i > 0) p.leftMargin = dp(8); h.addView(b, p); } l.addView(h, top(2)); l.addView(new View(getContext()), new LayoutParams(1, dp(5)));
    }
    private void next(LinearLayout l) {
        hud(l);
        RaidersWords.Place p = null; for (RaidersWords.Place q : words.places.values()) if (p == null && open(q) && q.kind != RaidersWords.CHALLENGE && !done.contains(q.id) && (all || q.part == reach) && (live == null || live.ready.contains(q.id))) p = q; for (RaidersWords.Place q : words.places.values()) if (p == null && open(q) && q.kind != RaidersWords.CHALLENGE && !done.contains(q.id) && (all || q.part == reach)) p = q; for (RaidersWords.Place q : words.places.values()) if (p == null && open(q) && q.kind != RaidersWords.CHALLENGE && !done.contains(q.id)) p = q;
        if (p != null && guide == NONE) { l.addView(head("Open raids", ""), top(2)); int n = 0; for (RaidersWords.Place q : words.places.values()) if (n < 4 && open(q) && q.kind != RaidersWords.CHALLENGE && !done.contains(q.id) && q.part == p.part && (live == null || live.ready.isEmpty() || live.ready.contains(q.id) || q == p)) { l.addView(raid(q), top(4)); n++; } }
        else if (p != null) {   // the place, then who waits there: nothing to tap before setting out
            l.addView(head("Go here next", ""), top(2)); l.addView(card(p, true), top(5)); final String id = p.id; if (!auto) l.addView(button("Cleared it", LIME, () -> mark(id)), top(5));
            int n = 0; for (RaidersWords.Foe f : p.foes) if (n < 2 && !f.beat.isEmpty()) { l.addView(tip(f), top(5)); n++; }
        }
        else { l.addView(head("All cleared here!", ""), top(2)); if (reach < RaidersWords.AFTER && !all && !auto) l.addView(button(onward(), LIME, () -> reach(reach + 1)), top(6)); harder(l); }
        RaidersWords.Build w = words.builds.get(pin); if (w != null && !built(w)) { l.addView(head("Saving up for", ""), top(10)); l.addView(wish(w), top(5)); }
        else { List<RaidersWords.Build> a = good(); if (!a.isEmpty() && (guide != NONE || enough(a.get(0)))) { l.addView(head(enough(a.get(0)) ? "Ready to build" : "Worth building", ""), top(10)); for (RaidersWords.Build b : a) l.addView(cost(b), top(4)); } }
        int n = 0; for (RaidersWords.Place q : words.places.values()) if (done.contains(q.id) && q.kind != RaidersWords.CHALLENGE) for (String k : hidden(q)) if (!done.contains(k)) n++;
        if (n > 0 && guide != NONE) { LinearLayout r = strip(); r.addView(piece("Scrap_00", 34), gap(9)); r.addView(text(n == 1 ? "Something's left to find where you've been" : n + " things left to find where you've been", 15.5f, CREAM, plain()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); tap(r, v -> { seek = 2; open(FIND); }); l.addView(r, top(10)); }
    }
    /** Every place done once: those whose harder raids still give something */
    private void harder(LinearLayout l) {
        if (live == null || reach < RaidersWords.AFTER) return; for (int h = 1; h < 3; h++) { List<RaidersWords.Place> a = new ArrayList<>(); for (RaidersWords.Place p : words.places.values()) if (p.level[h] > 0 && done.contains(p.id) && !live.harder.contains(h + "/" + p.id)) for (RaidersWords.Reward x : p.rewards) if (x.how == h && a.size() < 3 && !a.contains(p)) a.add(p); if (a.isEmpty()) continue; l.addView(head(words.harder[h], ""), top(8)); for (RaidersWords.Place p : a) l.addView(raid(p, h), top(4)); return; }
    }
    private String onward() { return reach + 1 == RaidersWords.LAST ? "I've reached the final raid" : reach + 1 == RaidersWords.AFTER ? "I finished the story" : "I've reached the next islands"; }
    /** What to build next: what the ship is ready for and whose materials can be had already, the ship's own first */
    private List<RaidersWords.Build> good() {
        List<RaidersWords.Build> a = new ArrayList<>(); int s = ship(); if (reach == 0 && !all) return a;
        for (RaidersWords.Build b : words.builds.values()) { if (a.size() == 3 || built(b) || b.ship > s || b.shards == 0 && b.needs.isEmpty() || !enough(b)) continue; a.add(b); } if (!a.isEmpty()) return a;   // what can be built right now comes first
        for (RaidersWords.Build b : words.builds.values()) { if (a.size() == 3 || built(b) || b.ship > s || b.shards == 0 && b.needs.isEmpty()) continue; boolean ok = true; for (RaidersWords.Need n : b.needs) ok &= open(n.key); if (ok) a.add(b); } return a;
    }
    /** The thing saved up for: each material and the best place for it */
    private View wish(RaidersWords.Build b) {
        LinearLayout c = panel(); LinearLayout h = row(); h.addView(sign(b, 44), gap(10)); LinearLayout t = column(); t.addView(line(b.name, 17, CREAM, big(b.name))); if (b.shards > 0) { LinearLayout k = row(); k.addView(piece("Coin_00", 20), gap(4)); k.addView(text(shards(b), 15, live != null && live.shards >= b.shards ? BRIGHT : CREAM, plain())); t.addView(k); } h.addView(t, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); if (enough(b)) h.addView(tag("Ready")); else if (!auto) h.addView(button("Built it", LIME, () -> mark("build_" + b.id)), new LayoutParams(dp(96), LayoutParams.WRAP_CONTENT)); c.addView(h); for (RaidersWords.Need n : b.needs) c.addView(need(n), top(5)); tap(c, v -> go("build/" + b.id)); return c;
    }
    /** What something costs in shards, and what of it is there */
    private String shards(RaidersWords.Build b) { return live == null ? count(b.shards) : count(Math.min(live.shards, b.shards)) + " / " + count(b.shards); }
    private View need(RaidersWords.Need n) {
        int has = has(n.key); boolean ok = has >= n.many;
        LinearLayout r = row(); r.addView(tile(RaidersArt.drop(n.key), 40), gap(10)); LinearLayout c = column(); c.addView(line(n.name + (has < 0 ? "  \u00D7" + n.many : "   " + Math.min(has, n.many) + " / " + n.many), 15.5f, ok ? BRIGHT : CREAM, plain())); List<RaidersWords.Place> p = here(words.sources(n.key)); List<RaidersWords.Foe> f = words.drops(n.key); String from = f.isEmpty() ? "" : f.get(0).name;
        if (guide == NONE) p = new ArrayList<>(); if (ok || guide != NONE) c.addView(line(ok ? "You have enough" : guide == LIGHT ? from.isEmpty() ? "Tap for where to look" : from + " drops it" : p.isEmpty() ? "Turns up further on" : (from.isEmpty() ? "First clear of " : from + " at ") + p.get(0).name + ", Lv " + p.get(0).level[0], 14, ok ? SOFT : BRIGHT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.setContentDescription((has < 0 ? "" : Math.min(has, n.many) + " of ") + n.many + " " + n.name); if (!p.isEmpty()) { r.addView(text("\u203A", 22, SOFT, StarFoxCompanionView.BODY)); tap(r, v -> go("drop/" + n.key)); } return r;
    }

    // ---------- Raids ----------
    private void raids(LinearLayout l) {
        for (int part = all ? RaidersWords.AFTER : reach; part >= 0; part--) {   // where the player is comes first
            List<RaidersWords.Place> in = new ArrayList<>(); int left = 0; for (RaidersWords.Place p : words.places.values()) if (p.part == part && p.kind != RaidersWords.CHALLENGE) { in.add(p); if (!done.contains(p.id)) left++; }
            if (in.isEmpty()) continue; l.addView(head(PART[part], (in.size() - left) + " / " + in.size()), top(l.getChildCount() > 0 ? 12 : 2)); for (RaidersWords.Place p : in) l.addView(raid(p), top(4));
            if (part == reach && reach < RaidersWords.AFTER && !all && !auto) l.addView(button(onward(), LIME, () -> reach(reach + 1)), top(8));
        }
    }
    /** A place as the game's own list has it: a torn strip with its picture, its name and the paper with the Salmonids' level */
    private View raid(RaidersWords.Place p) { return raid(p, 0); }
    /** how: 0, or one of the two harder settings */
    private View raid(RaidersWords.Place p, int how) {
        LinearLayout q = row(); q.setBackground(new Piece("WdmListBase_00", ROW, false)); q.setPadding(dp(6), dp(4), dp(6), dp(4)); boolean ok = how == 0 && done.contains(p.id); View v = new View(getContext()); v.setBackground(new Photo(p.id, "WdmListBase_01")); q.addView(v, new LayoutParams(dp(112), dp(54)));
        LinearLayout a = column(); a.setPadding(dp(10), 0, dp(6), 0); a.addView(line(p.name, 16.5f, ok ? SOFT : CREAM, big(p.name))); LinearLayout k = row(); k.addView(text(KIND[p.kind], 14, SOFT, plain()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); int n = 0, s = 0; if (guide != NONE) for (RaidersWords.Foe f : p.foes) if (n++ < 4) k.addView(picture(RaidersArt.foe(f.id), 160, 27)); if (guide != NONE) for (String x : hidden(p)) if (!done.contains(x)) { if (s++ == 0) k.addView(space(5)); k.addView(piece(x.startsWith("map_") ? "Compass_00" : "Scrap_00", 22)); } a.addView(k); q.addView(a, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        q.addView(ok ? piece("IconComplete_00", 44) : level(p.level[how])); q.setContentDescription(p.name + ", " + KIND[p.kind] + ", level " + p.level[how] + (ok ? ", cleared" : "")); tap(q, x -> go("place/" + p.id)); return q;
    }
    private View level(int n) { LinearLayout c = column(); c.setGravity(Gravity.CENTER); c.setBackground(new Piece("WdmListBase_02", PAPER, false)); TextView a = text("Lv", 12, NIGHT, plain()), b = text(String.valueOf(n), 20, NIGHT, big("1")); a.setGravity(Gravity.CENTER); b.setGravity(Gravity.CENTER); b.setIncludeFontPadding(false); c.addView(a); c.addView(b); c.setMinimumWidth(dp(44)); c.setMinimumHeight(dp(52)); return c; }
    /** What lies hidden at a place: its scrolls, and the compasses to challenges */
    private static List<String> hidden(RaidersWords.Place p) { List<String> a = new ArrayList<>(p.scrolls); for (RaidersWords.Place c : p.compass) a.add("map_" + c.id); return a; }

    /** A place as the game's map shows it: the picture on an orange card, its name on a plate screwed to it; full: with what the first clear gives */
    private View card(RaidersWords.Place p, boolean full) {
        FrameLayout f = new FrameLayout(getContext()); f.setBackground(new MapCard(p.id)); LinearLayout h = row(); h.setBackground(new Piece("TabCmn_00", HEAD, true)); h.setPadding(dp(14), dp(1), dp(16), dp(2)); TextView n = line(p.name, 21, InkLook.on(HEAD), big(p.name)); h.addView(n); h.setRotation(-1.2f); FrameLayout.LayoutParams q = new FrameLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.START); q.leftMargin = dp(8); q.topMargin = dp(5); f.addView(h, q);
        View lv = level(p.level[0]); FrameLayout.LayoutParams e = new FrameLayout.LayoutParams(dp(46), dp(52), Gravity.TOP | Gravity.END); e.topMargin = dp(10); e.rightMargin = dp(16); f.addView(lv, e);
        LinearLayout b = row(); b.setBackground(new Piece("WdmListBase_00", ROW, false)); b.setPadding(dp(10), dp(3), dp(10), dp(3)); if (guide != NONE) for (RaidersWords.Foe x : p.foes) b.addView(picture(RaidersArt.foe(x.id), 160, 38)); else b.addView(text(KIND[p.kind], 15.5f, CREAM, plain())); b.addView(new View(getContext()), new LayoutParams(0, 1, 1)); int k = 0; if (guide != NONE) for (RaidersWords.Reward x : p.rewards) if (x.how == 0 && RaidersArt.reward(x) != null && k++ < 4) b.addView(gift(x, 34), gap(4)); if (guide != NONE) for (String x : hidden(p)) if (!done.contains(x)) b.addView(piece(x.startsWith("map_") ? "Compass_00" : "Scrap_00", 32), gap(4));
        FrameLayout.LayoutParams g = new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(46), Gravity.BOTTOM); g.leftMargin = g.rightMargin = dp(12); g.bottomMargin = dp(12); f.addView(b, g); f.setMinimumHeight(dp(full ? 168 : 150)); f.setContentDescription(p.name + ", level " + p.level[0]); if (full) tap(f, v -> go("place/" + p.id)); return f;
    }
    private void place(LinearLayout l, RaidersWords.Place p) {
        l.addView(card(p, false), top(1)); boolean ok = done.contains(p.id); l.addView(pair(auto ? ok ? done("Cleared \u2713") : null : button(ok ? "Cleared \u2713" : "Mark as cleared", ok ? BRIGHT : LIME, () -> mark(p.id))), top(4));
        if (p.kind == RaidersWords.CHALLENGE) { LinearLayout c = panel(); c.addView(text("The game hands you a set weapon and gadgets here, so it doesn't matter what you've built.", 15.5f, CREAM, plain())); if (p.from != null && guide != NONE) c.addView(text("Its compass turns up at " + p.from.name + ".", 15.5f, BRIGHT, plain()), top(4)); l.addView(c, top(6)); return; }
        if (!p.foes.isEmpty() && guide != NONE) { l.addView(head("Who's waiting", ""), top(10)); for (RaidersWords.Foe f : p.foes) l.addView(tip(f), top(5)); }
        for (int how = 0; how < 3; how++) { List<RaidersWords.Reward> w = new ArrayList<>(); for (RaidersWords.Reward x : p.rewards) if (x.how == how) w.add(x); if (w.isEmpty() || how > 0 && !all && reach < RaidersWords.AFTER) continue; boolean got = how == 0 ? ok : live != null && live.harder.contains(how + "/" + p.id); if (guide == NONE && !got) continue; l.addView(head(how == 0 ? "First clear" : words.harder[how], got && auto ? "Yours already" : how == 0 ? "" : "Lv " + p.level[how]), top(10)); LinearLayout c = panel(); for (RaidersWords.Reward x : w) c.addView(reward(x), top(c.getChildCount() > 0 ? 5 : 0)); l.addView(c, top(5)); }
        List<String> h = hidden(p); boolean told = told("look/" + p.id); String rest = left(p); if (!told) h.removeIf(k -> !done.contains(k)); if (guide == NONE) rest = ""; if (h.isEmpty() && (told || rest.isEmpty())) return;
        l.addView(head(told || !rest.isEmpty() ? "Look for" : "Found here", ""), top(10)); if (!told && !rest.isEmpty()) l.addView(more("look/" + p.id, rest + " still hidden here"), top(4)); for (String k : h) l.addView(look(k, ""), top(4));
    }
    /** Who waits, on paper: the picture and the first things that help */
    private View tip(RaidersWords.Foe f) { LinearLayout r = row(); r.setBackground(new Sheet("WindowCorner_0", DEEP, 26)); r.setPadding(dp(9), dp(8), dp(12), dp(9)); r.addView(tile(RaidersArt.foe(f.id), 66), gap(11)); LinearLayout c = column(); c.addView(line(f.name, 17, CREAM, big(f.name))); TextView t = text(guide == FULL ? f.beat.replace('\n', ' ') : f.beat.split("\n|(?<=[.!?]) ", 2)[0], 15, CREAM, plain()); t.setMaxLines(4); t.setEllipsize(TextUtils.TruncateAt.END); c.addView(t); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.setContentDescription(f.name + ". " + f.beat); tap(r, v -> go("foe/" + f.id)); return r; }
    private View reward(RaidersWords.Reward x) {
        LinearLayout r = row(); r.addView(RaidersArt.reward(x) != null ? gift(x, 36) : piece(x.what.equals("shards") ? "Coin_00" : "WorldMapIcon_17", 34), gap(10)); LinearLayout c = column(); RaidersWords.Relic k = x.what.equals("relic") ? words.relics.get(x.key) : null; c.addView(line((k != null ? k.power : x.name) + (x.many > 1 ? "  \u00D7" + count(x.many) : ""), 15.5f, CREAM, plain())); String s = k != null ? k.says : x.what.equals("part") ? "Gadget part" : x.what.equals("gadget") ? "Gadget" : x.what.equals("weapon") ? "Weapon" : ""; if (!s.isEmpty()) c.addView(text(s, 14, SOFT, plain())); if (!x.tank.isEmpty()) c.addView(line("Only with the " + x.tank, 14, BRIGHT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); return r;
    }
    private View gift(RaidersWords.Reward x, int s) { return x.what.equals("relic") ? relic(x.key, s) : picture(RaidersArt.reward(x), 160, s); }

    // ---------- Salmonids ----------
    private void foes(LinearLayout l) {
        int more = 0; for (int rank : new int[] {RaidersWords.BOSSES, RaidersWords.ELITE, RaidersWords.MYTHIC, RaidersWords.LESSER}) {
            List<RaidersWords.Foe> a = new ArrayList<>(); for (RaidersWords.Foe f : words.foes.values()) if (f.rank == rank) if (open(f)) a.add(f); else more++; if (a.isEmpty()) continue; l.addView(head(words.ranks[rank], ""), top(l.getChildCount() > 0 ? 11 : 2));
            for (int i = 0; i < a.size(); i += 5) { LinearLayout r = row(); r.setGravity(Gravity.TOP); for (int k = i; k < i + 5; k++) { LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (k > i) p.leftMargin = dp(5); if (k >= a.size()) { r.addView(new View(getContext()), p); continue; } RaidersWords.Foe f = a.get(k); LinearLayout c = column(); c.setGravity(Gravity.CENTER_HORIZONTAL); c.addView(tile(RaidersArt.tile(f.id), 82)); TextView t = text(f.name, 14, CREAM, plain()); t.setGravity(Gravity.CENTER); t.setMaxLines(2); c.addView(t); c.setContentDescription(f.name); tap(c, v -> go("foe/" + f.id)); r.addView(c, p); } l.addView(r, top(5)); }
        }
        if (more > 0) l.addView(note(more + " more show up as you get further."), top(6));
    }
    /** As its research page: the picture on a sheet of paper at the left, the notes at the right, how to beat it first */
    private View foe(LinearLayout l, RaidersWords.Foe f) {
        LinearLayout s = column(); FrameLayout p = new FrameLayout(getContext()); p.setBackground(new Sheet("EnemyWindow_0", SHEET, 60)); View v = new View(getContext()); v.setBackground(new Pic(RaidersArt.sheet(f.id), 480, true)); FrameLayout.LayoutParams q = new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT); q.setMargins(dp(10), dp(10), dp(10), dp(10)); p.addView(v, q); s.addView(p, new LayoutParams(LayoutParams.MATCH_PARENT, dp(190)));
        if (!f.dropName.isEmpty()) { LinearLayout d = strip(); d.setPadding(dp(8), dp(5), dp(8), dp(6)); d.addView(picture(RaidersArt.drop(f.drop), 160, 34), gap(7)); TextView t = text(f.dropName, 14.5f, CREAM, plain()); t.setMaxLines(2); d.addView(t, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); d.setContentDescription("Drops " + f.dropName); tap(d, x -> go("drop/" + f.drop)); s.addView(d, top(6)); }
        s.addView(button("\u2039 Back", TEAL, this::back), top(6)); TextView n = text(f.name, 23, CREAM, big(f.name)); l.addView(n); l.addView(line(words.ranks[f.rank], 14.5f, BRIGHT, plain())); if (guide == NONE) { l.addView(note("Hints are off. You can turn them on under the last tab at the top."), top(10)); return s; } if (told("foe/" + f.id)) notes(l, words.notes[1], "How to beat it", f.beat); else if (!f.beat.isEmpty()) l.addView(more("foe/" + f.id, "How to beat it"), top(9)); notes(l, words.notes[0], "What it does", f.does); List<RaidersWords.Place> at = here(f.at); if (!at.isEmpty()) { l.addView(head("Where it waits", ""), top(10)); for (RaidersWords.Place x : at) l.addView(spot(x), top(4)); } notes(l, words.notes[2], "Fun facts", f.notes); return s;
    }
    private void notes(LinearLayout l, String name, String other, String s) { if (s.isEmpty()) return; l.addView(head(name.isEmpty() ? other : name, ""), top(9)); for (String t : s.split("\n")) { LinearLayout r = row(); r.setGravity(Gravity.TOP); r.addView(text("\u2022", 15.5f, BRIGHT, StarFoxCompanionView.BODY), new LayoutParams(dp(13), LayoutParams.WRAP_CONTENT)); r.addView(text(t, 15.5f, CREAM, plain()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); l.addView(r, top(4)); } }
    /** A place in a few words, for a narrow column */
    private View spot(RaidersWords.Place p) { LinearLayout r = strip(); LinearLayout c = column(); c.addView(line(p.name, 15.5f, CREAM, plain())); c.addView(line(KIND[p.kind] + ", Lv " + p.level[0], 14, SOFT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(text("\u203A", 22, SOFT, StarFoxCompanionView.BODY)); tap(r, v -> go("place/" + p.id)); return r; }

    // ---------- Build: the ship and the gadgets, and what they cost ----------
    private void builds(LinearLayout l) {
        int s = ship(); l.addView(head("Your ship", "Level " + s), top(2)); int later = 0; for (RaidersWords.Build b : words.builds.values()) if (b.kind != RaidersWords.GADGET) if (b.ship <= s || built(b) || all) l.addView(cost(b), top(4)); else later++; if (later > 0) l.addView(note("More opens up when you upgrade the ship."), top(4));
        for (String t : RaidersWords.TANKS) { boolean first = true; for (RaidersWords.Build b : words.builds.values()) if (b.kind == RaidersWords.GADGET && b.tank.equals(t)) { if (first) l.addView(head(words.tanks.get(t), ""), top(11)); first = false; l.addView(cost(b), top(4)); } }
    }
    private View sign(RaidersWords.Build b, int s) { return b.kind == RaidersWords.GADGET ? tile(RaidersArt.gadget(b.id), s) : piece(b.kind == RaidersWords.SHIP ? "ExplorationBot_10" : "WorldMapIcon_17", s); }
    /** One thing to build in a row: its picture, its name and the materials it takes */
    private View cost(RaidersWords.Build b) {
        LinearLayout r = strip(); boolean ok = built(b), later = b.ship > ship(); r.addView(sign(b, 46), gap(10)); LinearLayout c = column(); c.addView(line(b.name, 16.5f, ok ? SOFT : CREAM, big(b.name))); LinearLayout k = row(); if (later && !ok) k.addView(text("Ship level " + b.ship + "   ", 14, CORAL, plain())); if (b.shards > 0) { k.addView(piece("Coin_00", 20), gap(2)); k.addView(text(count(b.shards), 14, !ok && live != null && live.shards >= b.shards ? BRIGHT : CREAM, plain()), gap(9)); } for (RaidersWords.Need n : b.needs) { k.addView(picture(RaidersArt.drop(n.key), 160, 24), gap(1)); int has = has(n.key); k.addView(text(ok || has < 0 ? String.valueOf(n.many) : Math.min(has, n.many) + "/" + n.many, 14, !ok && has >= n.many ? BRIGHT : CREAM, plain()), gap(8)); } if (b.shards == 0 && b.needs.isEmpty()) k.addView(text("Found in the first raids", 14, SOFT, plain())); c.addView(k); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); View v = ok ? piece("IconComplete_00", 36) : enough(b) && !later && (b.shards > 0 || !b.needs.isEmpty()) ? tag("Ready") : b.id.equals(pin) ? tag("Saving") : text("\u203A", 22, SOFT, StarFoxCompanionView.BODY); r.addView(v); r.setContentDescription(b.name + (ok ? ", built" : "")); tap(r, x -> go("build/" + b.id)); return r;
    }
    private View tag(String s) { TextView t = text(s, 14, NIGHT, plain()); t.setPadding(dp(8), dp(3), dp(8), dp(4)); t.setBackground(new Piece("TabCmn_00", LIME, false)); return t; }
    private void build(LinearLayout l, RaidersWords.Build b) {
        LinearLayout c = panel(); LinearLayout h = row(); h.addView(sign(b, 72), gap(12)); LinearLayout t = column(); t.addView(text(b.name, 21, CREAM, big(b.name))); String q = b.kind == RaidersWords.GADGET ? words.tanks.get(b.tank) : ""; if (b.ship > 1) q += (q.isEmpty() ? "" : "  \u2022  ") + "Ship level " + b.ship; if (!q.isEmpty()) t.addView(line(q, 14.5f, BRIGHT, plain())); h.addView(t, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); c.addView(h); if (!b.says.isEmpty()) c.addView(text(b.says, 15.5f, CREAM, plain()), top(5)); l.addView(c, top(2));
        boolean ok = built(b), on = b.id.equals(pin); LinearLayout r = row(); if (!ok && (b.shards > 0 || !b.needs.isEmpty())) { LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.2f); p.rightMargin = dp(6); r.addView(button(on ? "Stop saving" : "Save up for this", on ? SLATE : LIME, () -> pin(on ? "" : b.id)), p); } if (auto) { if (r.getChildCount() > 0) ((LayoutParams) r.getChildAt(0).getLayoutParams()).rightMargin = 0; else if (ok) r.addView(done("Built \u2713"), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); } else r.addView(button(ok ? "Built \u2713" : "Built it", ok ? BRIGHT : ORANGE, () -> mark("build_" + b.id)), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); l.addView(pair(r.getChildCount() > 0 ? r : null), top(5));
        if (b.shards == 0 && b.needs.isEmpty() || ok && auto) return; l.addView(head("What it takes", !ok && enough(b) && b.ship <= ship() ? "Ready to build" : ""), top(10)); LinearLayout n = panel(); if (b.shards > 0) { LinearLayout k = row(); k.addView(piece("Coin_00", 36), gap(12)); k.addView(text(shards(b) + " shards", 15.5f, live != null && live.shards >= b.shards ? BRIGHT : CREAM, plain())); n.addView(k); } for (RaidersWords.Need x : b.needs) n.addView(need(x), top(6)); l.addView(n, top(5));
    }

    // ---------- Find: materials, relics, scrolls ----------
    private void find(LinearLayout l) {
        LinearLayout t = row(); String[] s = {"Materials", "Relics", "Scrolls"}; for (int i = 0; i < 3; i++) { final int k = i; LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (i > 0) p.leftMargin = dp(5); t.addView(button(s[i], seek == i ? ORANGE : TEAL, () -> { seek = k; show(); }), p); } l.addView(t, top(2));
        if (seek == 0) materials(l); else if (seek == 1) relics(l); else scrolls(l);
    }
    private void materials(LinearLayout l) { int more = 0; for (java.util.Map.Entry<String, String> e : words.materials.entrySet()) { if (!open(e.getKey())) { more++; continue; } RaidersWords.Need n = new RaidersWords.Need(); n.key = e.getKey(); n.name = e.getValue(); l.addView(material(n), top(4)); } if (more > 0) l.addView(note(more + " more show up as you get further."), top(6)); }
    private View material(RaidersWords.Need n) { LinearLayout r = strip(); r.addView(tile(RaidersArt.drop(n.key), 44), gap(11)); LinearLayout c = column(); c.addView(line(n.name, 16, CREAM, plain())); List<RaidersWords.Place> p = here(words.sources(n.key)); List<RaidersWords.Foe> f = words.drops(n.key); if (guide == LIGHT) c.addView(line(f.isEmpty() ? "Tap for where to look" : f.get(0).name + " drops it", 14, BRIGHT, plain())); else if (guide == FULL && !p.isEmpty()) c.addView(line((f.isEmpty() ? "First clear of " : f.get(0).name + " at ") + p.get(0).name + ", Lv " + p.get(0).level[0], 14, BRIGHT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); int has = has(n.key); if (has >= 0) { r.addView(text("\u00D7" + count(has), 17, has > 0 ? CREAM : SOFT, plain()), gap(10)); r.setContentDescription(n.name + ", you have " + has); } r.addView(text("\u203A", 22, SOFT, StarFoxCompanionView.BODY)); tap(r, v -> go("drop/" + n.key)); return r; }
    /** A material: who drops it, the places for it with the best first, and what it is for */
    private void drop(LinearLayout l, String k) {
        LinearLayout c = panel(); LinearLayout h = row(); h.addView(tile(RaidersArt.drop(k), 66), gap(12)); LinearLayout t = column(); String n = words.materials.get(k); t.addView(text(n == null ? "" : n, 20, CREAM, big(n == null ? "" : n))); if (has(k) >= 0) t.addView(text("You have " + count(has(k)), 15.5f, BRIGHT, plain())); LinearLayout w = row(); if (guide != NONE) for (RaidersWords.Foe f : words.drops(k)) if (open(f)) { View v = picture(RaidersArt.foe(f.id), 160, 40); v.setContentDescription(f.name); tap(v, x -> go("foe/" + f.id)); w.addView(v, gap(6)); } if (w.getChildCount() > 0) { w.addView(text("Tap for how to beat it", 14, SOFT, plain())); t.addView(w); } h.addView(t, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); c.addView(h); l.addView(c, top(2)); l.addView(pair(null), top(5));
        List<RaidersWords.Place> p = here(words.sources(k)); if (!p.isEmpty() && guide == LIGHT && !told("drop/" + k)) l.addView(more("drop/" + k, "The best places for it"), top(9)); else if (!p.isEmpty() && guide != NONE) { l.addView(head("Best places", ""), top(9)); int i = 0; for (RaidersWords.Place x : p) if (i++ < 6) l.addView(raid(x), top(4)); } List<RaidersWords.Build> b = new ArrayList<>(); for (RaidersWords.Build x : words.builds.values()) if (!built(x)) for (RaidersWords.Need y : x.needs) if (y.key.equals(k)) b.add(x); if (!b.isEmpty()) { l.addView(head("What it's for", ""), top(10)); for (RaidersWords.Build x : b) if (x.ship <= ship() + 1 || all) l.addView(cost(x), top(4)); }
    }
    private void relics(LinearLayout l) {
        int more = 0; for (int turn = 0; turn < 2; turn++) for (RaidersWords.Relic x : words.relics.values()) {   // those still to find first
            String k = "relic_" + x.id; boolean ok = done.contains(k); if (ok != (turn == 1) || !ok && guide == NONE) continue; if (!ok && !open(x)) { more++; continue; } LinearLayout r = strip(); r.addView(relic(x.id, 50), gap(11)); LinearLayout c = column(); c.addView(text(x.power, 16, ok ? SOFT : CREAM, plain())); c.addView(text(x.says, 14.5f, SOFT, plain())); List<RaidersWords.Place> p = here(x.at); boolean told = ok || told(k); if (!p.isEmpty() && guide != NONE) c.addView(text(!told ? "Somewhere in " + (p.get(0).part == 0 ? "the first islands" : p.get(0).part < RaidersWords.LAST ? PART[p.get(0).part] : "the last ones") + ". Tap for the place" : p.get(0).name + ", Lv " + p.get(0).level[0] + (p.size() > 1 ? "  +" + (p.size() - 1) : ""), 14, BRIGHT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); if (ok || !auto) r.addView(box(ok)); r.setContentDescription(x.power + (ok ? ", found" : ", not found yet")); if (!told && !p.isEmpty()) tap(r, v -> { opened.add(k); show(); }); else if (!auto) tap(r, v -> mark(k)); else if (!p.isEmpty()) tap(r, v -> go("place/" + p.get(0).id)); l.addView(r, top(4));
        }
        if (guide == NONE) { if (l.getChildCount() == 1) l.addView(note("Relics you find show up here."), top(16)); return; }
        if (more > 0) l.addView(note(more + " more show up as you get further."), top(6));
    }
    private void scrolls(LinearLayout l) {
        if (guide != FULL) {   // by place: how many are left there, not which; or only what was found
            List<View> had = new ArrayList<>(); for (RaidersWords.Place p : words.places.values()) if (p.kind != RaidersWords.CHALLENGE) { for (String k : hidden(p)) if (done.contains(k)) had.add(look(k, p.name)); String s = left(p); if (guide == NONE || s.isEmpty() || !open(p)) continue; LinearLayout r = strip(); r.addView(piece("Scrap_00", 38), gap(11)); LinearLayout c = column(); c.addView(text(p.name, 15.5f, CREAM, plain())); c.addView(line(s, 14, BRIGHT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(text("\u203A", 22, SOFT, StarFoxCompanionView.BODY)); tap(r, v -> go("place/" + p.id)); l.addView(r, top(4)); }
            if (!had.isEmpty()) { l.addView(head("Found", String.valueOf(had.size())), top(11)); for (View v : had) l.addView(v, top(4)); } else if (l.getChildCount() == 1) l.addView(note(guide == NONE ? "Scrolls and compasses you find show up here." : "Scrolls and compasses start turning up in Part 1."), top(16)); return;
        }
        List<View> found = new ArrayList<>(); int n = 0; for (RaidersWords.Place p : words.places.values()) if (open(p) && p.kind != RaidersWords.CHALLENGE) for (String k : hidden(p)) { n++; View v = look(k, p.name + ", Lv " + p.level[0]); if (done.contains(k)) found.add(v); else l.addView(v, top(4)); }
        if (n == 0) { l.addView(note("Scrolls and compasses start turning up in Part 1."), top(16)); return; } if (found.size() == n) l.addView(note("That's everything so far!"), top(8)); if (!found.isEmpty()) { l.addView(head("Found", String.valueOf(found.size())), top(11)); for (View v : found) l.addView(v, top(4)); }
    }
    /** Something hidden to tick off: a scroll, or a compass and the challenge it leads to */
    private View look(String k, String where) { boolean ok = done.contains(k), map = k.startsWith("map_"); String name = map ? words.places.get(k.substring(4)).name : words.scrolls.get(k); LinearLayout r = strip(); r.addView(piece(map ? "Compass_00" : "Scrap_00", 38), gap(11)); LinearLayout c = column(); c.addView(text(name, 15.5f, ok ? SOFT : CREAM, plain())); c.addView(line(where.isEmpty() ? map ? "Compass to a challenge" : "Briny Scroll" : where, 14, where.isEmpty() ? SOFT : BRIGHT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); if (ok || !auto) r.addView(box(ok)); r.setContentDescription(name + (ok ? ", found" : ", not found yet")); if (!auto) tap(r, v -> mark(k)); else { String to = map ? k.substring(4) : ""; if (map && (ok || where.isEmpty())) tap(r, v -> go("place/" + to)); else for (RaidersWords.Place p : words.places.values()) if (!where.isEmpty() && hidden(p).contains(k)) { tap(r, v -> go("place/" + p.id)); break; } } return r; }

    private void options(LinearLayout l) {
        int cool = RaidersCool.level(getContext()); l.addView(head("Run cooler", warm < 0 ? "" : warm + "\u00B0C now"), top(2)); LinearLayout o = row(); for (int i = 0; i < 3; i++) { final int k = i; LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (i > 0) p.leftMargin = dp(5); o.addView(button(RaidersCool.NAME[i], cool == i ? LIME : TEAL, () -> { RaidersCool.set(getContext(), k); show(); }), p); } l.addView(o, top(5)); l.addView(note(RaidersCool.SAYS[cool]), top(4));
        l.addView(head("Ink", ""), top(10)); for (int i = 0; i < InkLook.count(); i += 2) { LinearLayout r = row(); for (int k = i; k < Math.min(InkLook.count(), i + 2); k++) { final int n = k; LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (k > i) p.leftMargin = dp(6); TextView b = button(InkLook.name(k) + (ink == k ? "  \u2713" : ""), InkLook.ink(k, 0), () -> { ink = n; prefs.edit().putInt(key("ink"), n).apply(); inks(n); ground = null; fps.setTextColor(NIGHT); show(); redraw(this); }); r.addView(b, p); } l.addView(r, top(5)); }
        l.addView(head("How much help?", ""), top(12)); LinearLayout g = row(); String[] n3 = {"No hints", "Light hints", "Full guide"}; for (int i = 0; i < 3; i++) { final int k = i; LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (i > 0) p.leftMargin = dp(5); g.addView(button(n3[i], guide == i ? LIME : TEAL, () -> { guide = k; opened.clear(); prefs.edit().putInt(key("guide"), k).apply(); show(); }), p); } l.addView(g, top(5));
        l.addView(note(new String[] {"Only your progress, what you carry and what things cost.", "A nudge in the right direction. Tap when you want to know more.", "Where to go, how to beat them and where everything is."}[guide]), top(4));
        if (auto) { l.addView(head("Your progress", live == null ? "" : PART[reach]), top(10)); LinearLayout c = panel(); c.addView(text(live == null ? "Fills in by itself once your save is loaded." : "Comes straight from your game, so there's nothing to tick off.", 15.5f, CREAM, plain())); l.addView(c, top(5)); l.addView(note("Anything later stays hidden, so there are no spoilers."), top(3)); }
        else { l.addView(head("How far are you?", ""), top(10)); for (int i = 0; i <= RaidersWords.AFTER; i += 2) { LinearLayout r = row(); for (int k = i; k < i + 2; k++) { final int n = k; TextView b = button(PART[k], reach == k ? LIME : TEAL, () -> reach(n)); LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (k > i) p.leftMargin = dp(6); r.addView(b, p); } l.addView(r, top(5)); } l.addView(note("Anything later stays hidden, so there are no spoilers."), top(3)); }
        l.addView(flip("Show later islands too", all ? "Spoilers included." : "Off, so there are no spoilers.", all, () -> { all = !all; prefs.edit().putBoolean(key("all"), all).apply(); }), top(8));
        if (BuildConfig.NX_LSFG) { boolean on = Lsfg.on(getContext(), titleId); l.addView(flip("Frame generation", "Smoother motion, but controls feel a touch slower.", on, () -> { prefs.edit().putBoolean(OwnSetting.key("lsfg", titleId), !Lsfg.on(getContext(), titleId)).commit(); Lsfg.push(getContext(), titleId); }), top(5)); }
    }

    // ---------- Pieces ----------
    private static String count(int n) { return String.format(Locale.US, "%,d", n); }
    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private LinearLayout row() { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); l.setBaselineAligned(false); return l; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(getContext()); l.setOrientation(VERTICAL); return l; }
    private LinearLayout strip() { LinearLayout l = row(); l.setBackground(new Piece("WdmListBase_00", ROW, false)); l.setPadding(dp(11), dp(6), dp(12), dp(7)); return l; }
    private LinearLayout panel() { LinearLayout l = column(); l.setBackground(new Sheet("WindowCorner_0", DEEP, 26)); l.setPadding(dp(12), dp(10), dp(12), dp(11)); return l; }
    private LayoutParams top(int m) { LayoutParams p = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); p.topMargin = dp(m); return p; }
    /** For a view that brings its own size: only the gap after it */
    private Gap gap(int m) { return new Gap(dp(m)); }
    private static final class Gap extends LayoutParams { Gap(int m) { super(WRAP_CONTENT, WRAP_CONTENT); rightMargin = m; } }
    private View space(int w) { return new Fixed(getContext(), dp(w)); }
    /** The game's text has tall lines, and its large letters hang below theirs */
    private TextView text(CharSequence s, float sp, int color, Typeface f) { TextView t = new TextView(getContext()); t.setText(s); t.setTextSize(sp); t.setTextColor(color); t.setTypeface(f); t.setIncludeFontPadding(art != null && f == art.big); if (art != null && f == art.body) t.setLineSpacing(0, .84f); return t; }
    private TextView line(String s, float sp, int color, Typeface f) { TextView t = text(s, sp, color, f); t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); return t; }
    private TextView note(String s) { TextView t = text(s, 15, SOFT, plain()); t.setGravity(Gravity.CENTER); t.setPadding(dp(16), dp(5), dp(16), dp(5)); return t; }
    /** A heading on the game's own torn strip */
    private View head(String s, String n) { LinearLayout r = row(); r.setBackground(new Piece("CmnHeaderTab_00", HEAD, false)); r.setPadding(dp(12), 0, dp(14), 0); r.setPadding(dp(16), 0, dp(36), 0); r.setMinimumHeight(dp(33)); r.addView(line(s, 18, InkLook.on(HEAD), big(s)), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); if (!n.isEmpty()) r.addView(text(n, 15, InkLook.on(HEAD), plain())); return r; }
    private void tap(View v, OnClickListener l) { v.setOnClickListener(l); v.setStateListAnimator(null); v.setOnTouchListener((x, e) -> { int a = e.getActionMasked(); if (a == android.view.MotionEvent.ACTION_DOWN) x.setAlpha(.7f); else if (a == android.view.MotionEvent.ACTION_UP || a == android.view.MotionEvent.ACTION_CANCEL) x.setAlpha(1); return false; }); }
    private TextView button(String s, int color, Runnable run) { TextView t = text(s, 16, InkLook.on(color), plain()); t.setGravity(Gravity.CENTER); t.setMinHeight(dp(44)); t.setPadding(dp(10), dp(4), dp(10), dp(5)); t.setBackground(new Piece("TabCmn_00", color, true)); tap(t, v -> run.run()); return t; }
    /** Back, and what else can be done here */
    /** Says that something is done, where a button would be */
    private View done(String s) { TextView t = text(s, 16, BRIGHT, plain()); t.setGravity(Gravity.CENTER); t.setMinHeight(dp(44)); return t; }
    private View pair(View other) { LinearLayout r = row(); r.addView(button("\u2039 Back", TEAL, this::back), new LayoutParams(0, LayoutParams.WRAP_CONTENT, other == null ? 1 : .5f)); if (other != null) { LayoutParams p = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); p.leftMargin = dp(6); r.addView(other, p); } return r; }
    private View sized(Drawable d, int s) { View v = new Fixed(getContext(), dp(s)); v.setBackground(d); return v; }
    /** A square of its own size wherever it is put */
    private static final class Fixed extends View { private final int size; Fixed(Context c, int size) { super(c); this.size = size; } @Override protected void onMeasure(int w, int h) { setMeasuredDimension(size, size); } }
    private View picture(String path, int wide, int size) { return sized(new Pic(path, wide), size); }
    private View piece(String name, int size) { return sized(new Sign(name), size); }
    /** A picture on a cut of paper, as the game's lists have them */
    private View tile(String path, int size) { return sized(new Tile(path), size); }
    private View relic(String id, int size) { return sized(new Plate(id), size); }
    private View box(boolean on) { return sized(new Tick(on), 30); }
    private View flip(String name, String says, boolean on, Runnable run) { LinearLayout r = strip(); LinearLayout c = column(); c.addView(text(name, 16.5f, CREAM, plain())); c.addView(text(says, 14.5f, SOFT, plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(box(on)); r.setContentDescription(name + ", " + (on ? "on" : "off")); tap(r, v -> { run.run(); show(); }); return r; }

    private static final PorterDuffXfermode ONLY = new PorterDuffXfermode(PorterDuff.Mode.SRC_IN), INKED = new PorterDuffXfermode(PorterDuff.Mode.MULTIPLY);   // INKED: a drawing on white, printed on what is under it
    private Bitmap part(String n) { return art == null ? null : art.piece.get(n); }
    private abstract static class Draw extends Drawable { final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); @Override public void setAlpha(int a) { } @Override public void setColorFilter(ColorFilter f) { } @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; } }
    /** A strip of paint over its whole bounds: a brush stroke for a heading, a fat slab with its lip for what can be tapped, a dark row with an inked edge for a list */
    private final class Piece extends Draw {
        private final String of; private final int color; private final boolean shade; private Path shape; private int w, h; Piece(String of, int color, boolean shade) { this.of = of; this.color = color; this.shade = shade; }
        @Override public void draw(Canvas g) {
            Rect q = getBounds(); if (q.width() <= 0 || q.height() <= 0) return; int s = g.save(); g.translate(q.left, q.top); boolean row = of.equals("WdmListBase_00"), head = of.equals("CmnHeaderTab_00"); float lip = shade ? dp(3) : 0;
            if (shape == null || w != q.width() || h != q.height()) { w = q.width(); h = q.height(); r.set(0, 0, w, h - lip); shape = head ? InkLook.stroke(w, h) : InkLook.slab(r, dp(row ? 12 : 15)); }
            if (shade) { p.setColor(InkLook.mix(color, 0xFF000000, .42f)); g.translate(0, lip); g.drawPath(shape, p); g.translate(0, -lip); } p.setColor(color); g.drawPath(shape, p);
            if (row) { g.clipPath(shape); p.setColor(EDGE); g.drawRect(0, 0, dp(4), h, p); g.drawCircle(dp(3), h * .30f, dp(4.5f), p); g.drawCircle(dp(2), h * .62f, dp(6), p); }
            else if (shade) { p.setColor(0x38FFFFFF); r.set(dp(9), dp(4), Math.min(w - dp(9), dp(9) + w * .34f), dp(6.5f)); g.drawRoundRect(r, dp(2), dp(2), p); }
            g.restoreToCount(s);
        }
    }
    /** A sheet for more than a line: the same slab, with a splat over one corner */
    private final class Sheet extends Draw {
        private final int color; private Path shape; private int w, h; Sheet(String of, int color, int corner) { this.color = color; }
        @Override public void draw(Canvas g) {
            Rect q = getBounds(); if (q.width() <= 0 || q.height() <= 0) return; int s = g.save(); g.translate(q.left, q.top); if (shape == null || w != q.width() || h != q.height()) { w = q.width(); h = q.height(); r.set(0, 0, w, h); shape = InkLook.slab(r, dp(16)); }
            p.setColor(color); g.drawPath(shape, p); g.clipPath(shape); boolean paper = color == SHEET; p.setColor(paper ? InkLook.mix(HEAD, 0xFFFFFFFF, .45f) : InkLook.mix(InkLook.ink(ink, 2), HEAD, .5f)); InkLook.splat(g, p, w - dp(8), h - dp(4), dp(paper ? 66 : 40), w % 7, false); g.restoreToCount(s);
        }
    }
    /** The bar of the tabs: the first ink, running down */
    private final class Drips extends Draw { @Override public void draw(Canvas g) { Rect q = getBounds(); if (q.height() <= dp(16)) return; float run = dp(13); Path d = InkLook.drips(q.width(), q.height() - run, run); g.save(); g.translate(0, dp(2)); p.setColor(0x66000000); g.drawPath(d, p); g.restore(); p.setColor(LIME); g.drawPath(d, p); } }
    /** One of the player's own numbers on a puddle, with drops beside it */
    private final class Blob extends Draw { private final int color, seed; Blob(int color, int seed) { this.color = color; this.seed = seed; } @Override public void draw(Canvas g) { Rect q = getBounds(); if (q.width() <= 0 || q.height() <= 0) return; float w = q.width() - dp(5), h = q.height() - dp(6); g.save(); g.translate(q.left, q.top + dp(3)); p.setColor(InkLook.mix(color, 0xFF000000, .42f)); g.translate(0, dp(2.5f)); g.drawPath(InkLook.puddle(w, h, seed), p); g.translate(0, -dp(2.5f)); p.setColor(color); g.drawPath(InkLook.puddle(w, h, seed), p); g.drawCircle(w + dp(1), h * .16f, dp(3.5f), p); g.drawCircle(w - dp(6), dp(1), dp(2), p); p.setColor(0x38FFFFFF); r.set(h * .32f, h * .13f, h * .32f + w * .22f, h * .13f + dp(2.5f)); g.drawRoundRect(r, dp(1.3f), dp(1.3f), p); g.restore(); } }
    private void whole(Canvas g, Bitmap b, Rect q, float in, Paint p) { float w = q.width() * (1 - 2 * in), h = q.height() * (1 - 2 * in), k = Math.min(w / b.getWidth(), h / b.getHeight()); w = b.getWidth() * k / 2; h = b.getHeight() * k / 2; r.set(q.exactCenterX() - w, q.exactCenterY() - h, q.exactCenterX() + w, q.exactCenterY() + h); g.drawBitmap(b, null, r, p); }
    /** A sign of the menus as it is */
    private final class Sign extends Draw { private final String of; Sign(String of) { this.of = of; } @Override public void draw(Canvas g) { Bitmap b = part(of); if (b == null) { Rect q = getBounds(); p.setColor(of.equals("Coin_00") ? LIME : EDGE); InkLook.splat(g, p, q.exactCenterX(), q.exactCenterY(), q.width() * .46f, of.hashCode() & 7, false); return; } whole(g, b, getBounds(), 0, p); if (of.equals("Compass_00") && (b = part("Compass_01")) != null) whole(g, b, getBounds(), 0, p); } }
    /** A picture of the game's, whole, in the middle; nothing until it is there */
    private final class Pic extends Draw { private final String of; private final int wide; private final boolean inked; Pic(String of, int wide) { this(of, wide, false); } Pic(String of, int wide, boolean inked) { this.of = of; this.wide = wide; this.inked = inked; } @Override public void draw(Canvas g) { Bitmap b = art.pic(of, wide); if (b == null) return; if (inked) p.setXfermode(INKED); whole(g, b, getBounds(), 0, p); p.setXfermode(null); } }
    private final class Tile extends Draw { private final String of; Tile(String of) { this.of = of; } @Override public void draw(Canvas g) { r.set(getBounds()); p.setColor(PAPER); InkLook.splat(g, p, r.centerX(), r.centerY(), Math.min(r.width(), r.height()) / 2 * 1.04f, (of == null ? 0 : of.hashCode() & 7) + 20, true); Bitmap b = art.pic(of, 160); if (b == null) return; if (of.contains("Collection")) p.setXfermode(INKED); whole(g, b, getBounds(), .12f, p); p.setXfermode(null); } }
    /** A relic on its eight-sided plate, by the tank it is for */
    private final class Plate extends Draw { private final String of; Plate(String of) { this.of = of; } @Override public void draw(Canvas g) { String k = of.endsWith("Master") && !of.contains("Ink") ? "LastRelic" : of.startsWith("Agi") ? "AgilityRelic" : of.startsWith("Str") ? "StrengthRelic" : of.startsWith("Tec") ? "TechniqueRelic" : "CommonRelic"; Bitmap b = part("AffixRelicBase_" + k + "_00"); if (b != null) whole(g, b, getBounds(), 0, p); if ((b = art.pic(RaidersArt.relic(of), 160)) != null) whole(g, b, getBounds(), .17f, p); } }
    /** Found or on: a splat with a tick; else an empty ring */
    private final class Tick extends Draw {
        private final boolean on; Tick(boolean on) { this.on = on; }
        @Override public void draw(Canvas g) {
            r.set(getBounds()); float x = r.centerX(), y = r.centerY(), k = r.width() / 2; if (on) { p.setColor(LIME); InkLook.splat(g, p, x, y, k * 1.12f, 4, false); } p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(k * (on ? .22f : .16f)); p.setStrokeCap(Paint.Cap.ROUND); p.setColor(on ? NIGHT : SLATE);
            if (on) { g.drawLine(x - k * .32f, y + k * .02f, x - k * .06f, y + k * .28f, p); g.drawLine(x - k * .06f, y + k * .28f, x + k * .36f, y - k * .26f, p); } else g.drawCircle(x, y, k * .72f, p); p.setStyle(Paint.Style.FILL);
        }
    }
    /** A place's picture in the shape of a piece */
    private final class Photo extends Draw {
        private final String of, shape; Photo(String of, String shape) { this.of = of; this.shape = shape; }
        @Override public void draw(Canvas g) { Rect q = getBounds(); photo(g, q, of, shape, p); }
    }
    private void photo(Canvas g, Rect q, String of, String shape, Paint p) {
        Bitmap b = art.pic(RaidersArt.place(of), 640); r.set(q); int s = g.saveLayer(r, null); p.setColor(TEAL); g.drawPath(InkLook.slab(r, dp(12)), p); if (b == null) { g.clipPath(InkLook.slab(r, dp(12))); p.setColor(HEAD); InkLook.splat(g, p, r.right - r.height() * .5f, r.centerY(), r.height() * .55f, of.hashCode() & 7, false); }
        if (b != null) { float k = Math.max(q.width() / (float) b.getWidth(), q.height() / (float) b.getHeight()); int w = Math.round(q.width() / k), h = Math.round(q.height() / k); cut.set((b.getWidth() - w) / 2, (b.getHeight() - h) / 2, (b.getWidth() + w) / 2, (b.getHeight() + h) / 2); p.setXfermode(ONLY); g.drawBitmap(b, cut, r, p); p.setXfermode(null); } g.restoreToCount(s);
    }
    /** Where to go: the picture in a frame of the first ink, with the second thrown over a corner */
    private final class MapCard extends Draw {
        private final String of; private final Rect in = new Rect(); MapCard(String of) { this.of = of; }
        @Override public void draw(Canvas g) {
            Rect q = getBounds(); r.set(q.left, q.top + dp(3), q.right, q.bottom); p.setColor(RUST); g.drawPath(InkLook.slab(r, dp(20)), p); r.set(q.left, q.top, q.right, q.bottom - dp(3)); p.setColor(LIME); g.drawPath(InkLook.slab(r, dp(20)), p); in.set(q.left + dp(6), q.top + dp(6), q.right - dp(6), q.bottom - dp(9)); photo(g, in, of, "", p);
            g.save(); g.clipRect(q); p.setColor(LIME); InkLook.splat(g, p, q.right - dp(38), q.top + dp(34), dp(50), 6, false); p.setColor(HEAD); InkLook.splat(g, p, q.right - dp(92), q.top + dp(72), dp(17), 2, false); p.setColor(LIME); InkLook.splat(g, p, q.left + dp(14), q.bottom - dp(62), dp(24), 9, false); g.restore();
        }
    }
    /** The ground of it all, made once */
    private final class Workshop extends Draw { @Override public void draw(Canvas g) { Rect q = getBounds(); if (q.width() <= 0 || q.height() <= 0) return; if (ground == null || ground.getWidth() != q.width() || ground.getHeight() != q.height()) ground = InkLook.ground(q.width(), q.height(), ink, getResources().getDisplayMetrics().density); g.drawBitmap(ground, q.left, q.top, null); } }
}
