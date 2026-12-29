package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.Supplier;

/**
 * Donkey Kong Bananza's companion for the second screen: a banana tracker. The layer you are on with every banana of it, found and still missing by name; all layers; the fossils,
 * discs, chips and gold. It reads the game's own save (BananzaSave) each time the game writes it, which it does by itself after a banana: nothing to tick off, and nothing of the
 * game or its save is changed. It looks like the game's own menus: black slabs of chipped rock on the layer's colour, a white one for what is chosen, yellow numbers, signs with seven
 * sides. The letters and icons are the game's, read out of the player's own copy while it runs (BananzaArt); nothing of the game is in the app, and without them the companion draws its own.
 */
final class BananzaCompanionView extends LinearLayout {
    private static final int BAR = 0xFF0B0A0C, PANEL = 0xFF0F0E10, WELL = 0xFF2B2829, LINE = 0x2EFFFFFF, TEXT = 0xFFFFFFFF, SOFT = 0xFFDCD7D0, MUTED = 0xFFADA69D, FAINT = 0xFF6A6460, BANANA = 0xFFFFFF00, GOLD = 0xFFE3C22E,
            INK = 0xFF0B0A0C, GOOD = 0xFF00FF83, SKY = 0xFF2FE0FF;
    /** A colour for each layer, in BananzaSave.World's order */
    private static final int[] HUE = {0xFFE0A15A, 0xFFB98A63, 0xFF38C6C2, 0xFF8BD05B, 0xFFF0894A, 0xFFB3A7C9, 0xFF8FD4FF, 0xFF57C07A, 0xFFA9B4C6, 0xFFFF8FB4, 0xFF9C8CFF, 0xFFC2B14E, 0xFFFF6B5E, 0xFFFFC04D, 0xFFE57BFF, 0xFFFF9A6B, 0xFFB08CFF, 0xFFFF7A6B};
    private static final String[] TAB = {"Radar", "Bananas", "Layers", "Stats", "Options"}, FORM = {"Kong", "Zebra", "Ostrich", "Snake", "Elephant"}, RARE = {"Common", "Rare", "Extra rare"};
    private static final int RADAR = 0, HERE = 1, LAYERS = 2, ALL = 3, OPTIONS = 4;
    private static final long NEWS_MS = 9000;

    private final String titleId;
    private final SharedPreferences prefs;
    private final Supplier<File> dir;   // the save folder the running game writes; null before the game has one
    private final BananzaSave.World world; static BananzaSave.World loaded;
    // the save as last read
    private BananzaSave now; private boolean[] got = {}; private boolean[] known = {}; private int where = -1, total; private String file = "";
    private boolean read;   // the folder has been looked at
    private long stamp = Long.MIN_VALUE; private boolean busy;   // on the reader's thread; a read is under way
    private final ExecutorService load = Executors.newSingleThreadExecutor(q -> { Thread t = new Thread(q, "bananza-save"); t.setDaemon(true); t.setPriority(Thread.MIN_PRIORITY); return t; });

    private final LinearLayout body, bar; private TextView count, fps, fpsNote; private final TextView[] tabs = new TextView[TAB.length]; private BananzaArt art = BananzaArt.ready; private boolean fetching; private int misses; private final Rock rock = new Rock();
    // the radar: the player's place and the way they look, as the game last said and as drawn (eased from one to the next), the stage, what is missing in it, the one shown (track: the one
    // the player picked, -1: the closest), those they skipped
    private final float[] cam = new float[6], me = new float[6]; private boolean seen; private String stage = "", scene = ""; private long scened; private float[] left, began; private List<BananzaHint.Blip> around = new ArrayList<>(); private BananzaHint.Blip aim;
    private int track = -1, opened = -1; private final Set<Integer> skip = new HashSet<>(); private Scope scope; private TextView tWhat, tName, tFar, tHigh, tHow, tDo; private final TextView[] nName = new TextView[2], nFar = new TextView[2]; private final View[] nIcon = new View[2]; private View tCard, tNone; private long drawn, said;
    private final android.view.Choreographer.FrameCallback sweep = this::sweep;
    private int tab, picked = 0, floor; private boolean follow = true, found, spoil;
    private final List<String> news = new ArrayList<>(); private long newsAt;
    private ScrollView scroller; private String shown = "";
    private final float[] rate = new float[8]; private boolean generating;
    private final Runnable tick = new Runnable() { @Override public void run() { live(); postDelayed(this, 500); } }, calm = () -> { news.clear(); show(); };

    BananzaCompanionView(Context c, String titleId, Supplier<File> dir) {
        super(c);
        StarFoxCompanionView.fonts(c);
        this.titleId = titleId; this.dir = dir;
        prefs = Prefs.of(c);
        spoil = prefs.getBoolean(key("spoil"), false); found = prefs.getBoolean(key("found"), false);
        tab = Math.max(RADAR, Math.min(OPTIONS, prefs.getInt(key("tab"), RADAR)));
        if (loaded == null) try (InputStreamReader r = new InputStreamReader(c.getAssets().open("companion/bananza.tsv"), StandardCharsets.UTF_8)) { loaded = BananzaSave.world(r); }
        catch (IOException e) { android.util.Log.w("nxnative", "bananza.tsv: " + e); }
        world = loaded != null ? loaded : new BananzaSave.World();
        got = new boolean[world.gems.size()]; known = new boolean[world.layers.size()];
        setOrientation(VERTICAL); setBackground(rock); setClipChildren(false);
        bar = row(); bar.setBackgroundColor(BAR); bar.setPadding(dp(9), 0, dp(11), 0); addView(bar, new LayoutParams(LayoutParams.MATCH_PARENT, dp(46))); head();
        View torn = new View(c); torn.setBackground(new Torn()); addView(torn, new LayoutParams(LayoutParams.MATCH_PARENT, dp(8)));
        body = column(); body.setPadding(dp(9), dp(4), dp(9), 0);
        addView(body, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        show();
    }
    /** The bar along the top: made again once the game's letters are there */
    private void head() {
        Context c = getContext(); bar.removeAllViews();
        View b = new View(c); b.setBackground(new Fruit(BANANA, true)); bar.addView(b, new LayoutParams(dp(27), dp(27)));
        count = text("", 20, BANANA, caps()); count.setIncludeFontPadding(false); count.setMinWidth(dp(42));
        LayoutParams cl = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); cl.leftMargin = dp(5); cl.rightMargin = dp(6); bar.addView(count, cl);
        for (int i = 0; i < tabs.length; i++) {
            final int t = i; tabs[i] = i == OPTIONS ? new Gear(c) : text(TAB[i], 14.5f, SOFT, num()); tabs[i].setGravity(Gravity.CENTER); tabs[i].setMaxLines(1); tabs[i].setContentDescription(TAB[i]);
            tap(tabs[i], v -> { if (t == HERE && tab == HERE) back(); open(t, true); }, 0); bar.addView(tabs[i], new LayoutParams(0, dp(36), i == HERE ? 1.35f : i == OPTIONS ? .62f : 1));
        }
        LinearLayout f = column(); f.setGravity(Gravity.END | Gravity.CENTER_VERTICAL); f.setMinimumWidth(dp(40));
        fps = text("", 17, TEXT, caps()); fpsNote = text("", 9.5f, MUTED, num()); for (TextView t : new TextView[] {fps, fpsNote}) { t.setIncludeFontPadding(false); t.setGravity(Gravity.END); f.addView(t); }
        bar.addView(f, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT));
    }
    /** The game's own letters and icons, on the reader's thread; asked for again while the game has not opened its files yet */
    private void dress() {
        if (art != null || fetching || misses > 40) return; fetching = true; Context c = getContext().getApplicationContext();
        load.execute(() -> { BananzaArt a = null; try { a = BananzaArt.load(c); } catch (Throwable e) { android.util.Log.w("nxnative", "Bananza's look: " + e); } BananzaArt g = a; post(() -> { fetching = false; if (g == null) { misses++; return; } BananzaArt.ready = art = g; head(); shown = ""; show(); }); });
    }
    private void open(int t, boolean keep) { tab = t; if (keep && t != OPTIONS) prefs.edit().putInt(key("tab"), t).apply(); shown = ""; show(); }
    private String key(String k) { return "dkb_" + k + "@" + titleId; }
    private Typeface caps() { return own() ? art.font : StarFoxCompanionView.CAPS; }
    private Typeface num() { return own() ? art.font : StarFoxCompanionView.NUM; }
    private Typeface body() { return own() ? art.font : StarFoxCompanionView.BODY; }
    private boolean own() { return art != null && art.font != null; }
    /** The game's letters are wide: at nine tenths they take the room of the ones they stand in for */
    private float fit(float size) { return own() ? size * .88f : size; }

    // ---------- The game ----------
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); removeCallbacks(tick); post(tick); if (scope != null) spin(); }
    @Override protected void onDetachedFromWindow() { removeCallbacks(tick); removeCallbacks(calm); stop(); super.onDetachedFromWindow(); }
    private void live() {
        dress(); boolean ok = Native.fps(rate), gen = ok && rate[3] == 1;
        fps.setText(!ok ? "" : String.valueOf(Math.round(gen ? rate[1] : rate[0]))); fpsNote.setText(!ok ? "" : gen ? "from " + Math.round(rate[0]) : "FPS");
        if (gen != generating) { generating = gen; if (tab == OPTIONS) show(); }
        if (tab != RADAR) ask();
        File d = dir.get(); if (d == null || busy) return;
        busy = true;
        load.execute(() -> {
            BananzaSave.Found f = null; boolean looked = false;
            try { long s = BananzaSave.stamp(d); if (s != stamp) { looked = true; f = BananzaSave.find(d, world); if (f.now != null || stamp == Long.MIN_VALUE) stamp = s; } }
            catch (RuntimeException e) { android.util.Log.w("nxnative", "Bananza's save: " + e); }
            BananzaSave.Found g = f; boolean l = looked; post(() -> { busy = false; if (l) take(g); });
        });
    }
    /** The save as it is now: what is new since the last one is news, unless another of the game's files is being played */
    void take(BananzaSave.Found f) {
        boolean first = now == null || f != null && !f.file.equals(file); read = true;
        if (f == null || f.now == null) { if (now == null) show(); return; }
        now = f.now; boolean[] was = got; got = new boolean[was.length]; total = 0; int at = -1; List<String> add = new ArrayList<>();
        for (int i = 0; i < got.length; i++) if (got[i] = now.got(world.gems.get(i))) { total++; if (!first && !was[i]) { add.add(world.gems.get(i).name); at = world.gems.get(i).layer; int[] p = world.gems.get(i).at; if (seen && p != null) Native.note(String.format(Locale.US, "[nxlaunch] companion: found %s at %d %d %d; the radar has you at %.1f %.1f %.1f in %s", world.gems.get(i).name, p[0], p[1], p[2], cam[0], cam[1], cam[2], stage)); } }
        if (f.layer >= 0) at = f.layer;   // the file select's own word for it, before the last banana's
        if (first) Native.note("[nxlaunch] companion: " + f.file + ", " + total + " bananas, " + f.says + " -> " + (at < 0 ? "no layer" : world.layers.get(at).name));
        file = f.file; reach(at); if (track >= 0 && got[track]) track = -1; around = null;
        if (at < 0 && where < 0) at = deepest();
        if (at >= 0 && at != where) { where = at; if (follow) { picked = at; floor = 0; } }
        if (!add.isEmpty()) { news.clear(); news.addAll(add); newsAt = android.os.SystemClock.elapsedRealtime(); removeCallbacks(calm); postDelayed(calm, NEWS_MS); if (tab == HERE && follow) { picked = where; if (scroller != null) scroller.scrollTo(0, 0); } }
        show();
    }
    /** The layers the player has been to: with a banana, a checkpoint or a mark on the map, and every one above such a one */
    private void reach(int here) {
        int deep = here;
        for (int i = 0; i < got.length; i++) { BananzaSave.Gem g = world.gems.get(i); if (got[i] || g.hint != 0 && now.on(g.hint)) deep = Math.max(deep, g.layer); }
        for (BananzaSave.Flag c : world.checkpoints) if (now.on(c.flag)) deep = Math.max(deep, c.layer);
        for (int i = 0; i < known.length; i++) known[i] = i <= deep;
    }
    private int deepest() { for (int i = known.length - 1; i > 0; i--) if (known[i]) return i; return 0; }
    private boolean open(int layer) { return spoil || known[layer]; }
    private int have(int layer) { int n = 0; for (int i : world.layers.get(layer).gems) if (got[i]) n++; return n; }
    private int count(List<BananzaSave.Flag> l, int layer, int kind, boolean only) { int n = 0; for (BananzaSave.Flag f : l) if ((layer < 0 || f.layer == layer) && (kind < 0 || f.kind == kind) && (!only || now != null && now.on(f.flag))) n++; return n; }
    private void back() { follow = true; if (where >= 0) { picked = where; floor = 0; } }
    private void go(int layer) { picked = layer; floor = 0; follow = layer == where; open(HERE, false); }

    // ---------- Screens ----------
    private void show() {
        String s = tab + "/" + picked + "/" + floor; int y = s.equals(shown) && scroller != null ? scroller.getScrollY() : 0; shown = s;
        for (int i = 0; i < tabs.length; i++) { boolean on = i == tab; tabs[i].setTextColor(on ? INK : SOFT); tabs[i].setSelected(on); tabs[i].setBackground(on ? new Plate(TEXT, 0, dp(6)) : null); }
        rock.hue(HUE[Math.max(0, where) % HUE.length]);
        count.setText(now == null ? "\u2013" : String.valueOf(total)); count.setContentDescription(total + " of " + world.gems.size() + " bananas");
        body.removeAllViews(); scroller = null; scope = null; stop();
        if (world.layers.isEmpty()) return;
        if (tab == OPTIONS) options(); else if (now == null) waiting(); else if (tab == RADAR) radar(); else if (tab == LAYERS) layers(); else if (tab == ALL) collection(); else here();
        if (y > 0 && scroller != null) { ScrollView v = scroller; v.getViewTreeObserver().addOnPreDrawListener(new android.view.ViewTreeObserver.OnPreDrawListener() { @Override public boolean onPreDraw() { v.getViewTreeObserver().removeOnPreDrawListener(this); v.scrollTo(0, y); return true; } }); }
    }
    private void waiting() {
        LinearLayout c = column(); c.setGravity(Gravity.CENTER);
        View b = new View(getContext()); b.setBackground(new Fruit(TEXT, false)); c.addView(b, new LayoutParams(dp(76), dp(76)));
        TextView t = text(read ? "No bananas yet" : "Opening your save", 21, TEXT, caps()); t.setGravity(Gravity.CENTER); c.addView(t, top(8));
        TextView n = text("Your tracker fills in the first time the game autosaves.", 15, SOFT, body()); n.setGravity(Gravity.CENTER); c.addView(n, top(4));
        body.addView(c, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
    }

    private void here() {
        int L = Math.max(0, Math.min(picked, world.layers.size() - 1)); BananzaSave.Layer y = world.layers.get(L); int hue = HUE[L % HUE.length], have = have(L), all = y.gems.size(); boolean open = open(L);
        if (!news.isEmpty()) body.addView(news(), below(8));
        LinearLayout card = column(); card.setBackground(new Plate(PANEL, 0, dp(9))); card.setPadding(dp(4), dp(4), dp(4), dp(10));
        LinearLayout head = row();
        head.addView(step(-1, L > 0 ? L - 1 : -1), new LayoutParams(dp(42), dp(48)));
        LinearLayout mid = column(); mid.setGravity(Gravity.CENTER_VERTICAL);
        TextView name = text(open ? y.name : "Not reached yet", 22, open ? TEXT : MUTED, caps()); name.setIncludeFontPadding(false); name.setMaxLines(1); name.setEllipsize(TextUtils.TruncateAt.END); mid.addView(name);
        String sub = L == where ? "You are here" : where >= 0 ? "Go to " + world.layers.get(where).name : ""; TextView s = text(sub, 13, L == where ? BANANA : SKY, num()); s.setIncludeFontPadding(false);
        if (!sub.isEmpty()) mid.addView(s, top(2)); if (L != where && where >= 0) tap(mid, v -> { back(); shown = ""; show(); }, dp(8));
        head.addView(mid, new LayoutParams(0, dp(48), 1));
        TextView n = text(String.valueOf(have), 30, have == all ? GOOD : BANANA, caps()), of = text("/" + all, 16, MUTED, caps()); n.setIncludeFontPadding(false); of.setIncludeFontPadding(false);
        LinearLayout nn = row(); nn.setBaselineAligned(true); nn.addView(n); nn.addView(of); nn.setContentDescription(have + " of " + all + " bananas on this layer"); head.addView(nn);
        head.addView(step(1, L < world.layers.size() - 1 ? L + 1 : -1), new LayoutParams(dp(42), dp(48)));
        card.addView(head);
        LayoutParams fl = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); fl.setMargins(dp(10), dp(4), dp(10), 0); card.addView(new Field(L, hue), fl);
        int fo = count(world.fossils, L, -1, false), cp = count(world.checkpoints, L, -1, false), gw = count(world.getaways, L, -1, false);
        if (open && fo + cp + gw > 0) {
            LinearLayout r = row(); if (fo > 0) r.addView(small(BananzaArt.FOSSIL, "Fossils", count(world.fossils, L, -1, true), fo), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
            if (cp > 0) r.addView(small(BananzaArt.CHECKPOINT, "Checkpoints", count(world.checkpoints, L, -1, true), cp), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.38f)); if (gw > 0) r.addView(small(BananzaArt.GETAWAY, "Getaways", count(world.getaways, L, -1, true), gw), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.12f));
            LayoutParams rl = top(9); rl.leftMargin = dp(10); rl.rightMargin = dp(10); card.addView(r, rl);
        }
        LinearLayout l = column(); l.addView(card);
        if (!open) l.addView(note("This layer's bananas show up here once you get there. Options can show every layer now."), top(12));
        else list(l, L, y, have, all);
        scroll(l);
    }
    private void list(LinearLayout l, int L, BananzaSave.Layer y, int have, int all) {
        if (y.floors > 1) {
            LinearLayout r = row(); r.setBackground(new Plate(PANEL, 0, dp(7))); r.setPadding(dp(3), dp(3), dp(3), dp(3));
            for (int f = 0; f <= y.floors; f++) {
                final int k = f; int left = 0, any = 0; for (int i : y.gems) if (world.gems.get(i).floor == f) { any++; if (!got[i]) left++; } if (f > 0 && any == 0) continue;
                TextView t = text(f == 0 ? "All" : y.floors > 5 ? String.valueOf(f) : "Floor " + f, 14, f == floor ? INK : f > 0 && left == 0 ? GOOD : SOFT, num()); t.setGravity(Gravity.CENTER); t.setMaxLines(1); if (f == floor) t.setBackground(new Plate(TEXT, 0, dp(5)));
                t.setContentDescription(f == 0 ? "All floors" : "Floor " + f + ", " + left + " left"); t.setSelected(f == floor); tap(t, v -> { floor = k; shown = tab + "/" + picked + "/" + floor; show(); }, dp(8)); r.addView(t, new LayoutParams(0, dp(38), 1));
            }
            l.addView(r, top(8));
        }
        List<Integer> miss = new ArrayList<>(), done = new ArrayList<>(); boolean near = seen && BananzaHint.layer(world, stage) == L, after = BananzaHint.after(world, got); double[] far = new double[got.length];
        for (int i : y.gems) {   // the followed one first, the ones after the story and the shop's last; where you are, the closest first
            BananzaSave.Gem g = world.gems.get(i); if (floor > 0 && g.floor != floor) continue; if (got[i]) { done.add(i); continue; } miss.add(i);
            int[] p = BananzaHint.place(g); double d = p == null || g.late && !after ? 1e6 : near ? Math.sqrt(Math.pow(p[0] - cam[0], 2) + Math.pow(p[1] - cam[1], 2) + Math.pow(p[2] - cam[2], 2)) : 0; far[i] = i == track ? -1 : d;
        }
        miss.sort(java.util.Comparator.comparingDouble(i -> far[i])); dist = near ? far : null;
        if (miss.isEmpty()) l.addView(note(have == all ? "Every banana on this layer is yours." : "Nothing left on this floor."), top(12));
        else { l.addView(title(miss.size() + " still to find" + (near ? ", closest first" : "")), top(10)); LinearLayout p = column(); p.setBackground(new Plate(PANEL, 0, dp(9))); for (int k = 0; k < miss.size(); k++) p.addView(gem(miss.get(k), y, k > 0)); l.addView(p, top(6)); }
        if (!done.isEmpty()) {
            TextView t = text(found ? "Hide the " + done.size() + " found" : "Show the " + done.size() + " found", 14.5f, SOFT, num()); t.setGravity(Gravity.CENTER); t.setBackground(new Plate(PANEL, 0, dp(7)));
            tap(t, v -> { found = !found; prefs.edit().putBoolean(key("found"), found).apply(); show(); }, dp(11)); LayoutParams lp = top(8); lp.height = dp(42); l.addView(t, lp);
            if (found) { LinearLayout p = column(); p.setBackground(new Plate(PANEL, 0, dp(9))); for (int k = 0; k < done.size(); k++) p.addView(gem(done.get(k), y, k > 0)); l.addView(p, top(8)); }
        }
    }
    private double[] dist;   // how far each lies, for the list being made; null: another layer's
    private boolean mapped(BananzaSave.Gem g) { return g.hint != 0 && now != null && now.on(g.hint); }
    private View gem(int i, BananzaSave.Layer y, boolean rule) {
        BananzaSave.Gem g = world.gems.get(i); boolean have = got[i], on = track == i, late = g.late && !BananzaHint.after(world, got);
        LinearLayout r = row(); r.setPadding(dp(12), dp(4), dp(12), dp(4)); r.setMinimumHeight(dp(44)); if (rule) r.setBackground(new Over());
        View b = new View(getContext()); b.setBackground(new Fruit(have || on ? BANANA : late ? FAINT : SOFT, have || on)); r.addView(b, new LayoutParams(dp(26), dp(26)));
        LinearLayout c = column(); c.addView(text(g.name, 15.5f, have || late ? SOFT : TEXT, body())); LayoutParams cl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cl.leftMargin = dp(10); r.addView(c, cl);
        String say = have ? "" : on ? "Following" : late ? "After the story" : g.chip >= 0 ? "Chip shop" : dist != null && dist[i] < 1e6 ? BananzaHint.round(dist[i]) + " m" : y.floors > 1 && floor == 0 ? "Floor " + g.floor : "";
        if (!say.isEmpty()) { TextView t = text(say, 13, on ? BANANA : MUTED, num()); LayoutParams tl = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); tl.leftMargin = dp(8); r.addView(t, tl); }
        if (have) return r;
        boolean open = opened == i; r.setContentDescription(g.name + (say.isEmpty() ? "" : ", " + say) + (open ? ". Tap to close" : ". Tap for a hint")); tap(r, v -> { opened = open ? -1 : i; show(); }, 0);
        if (!open) return r;
        LinearLayout o = column(); if (rule) { r.setBackground(null); o.setBackground(new Over()); } o.addView(r); o.addView(hint(i, late)); return o;
    }
    /** What the opened banana's row says: how it is got, where, and the way to it on the radar */
    private View hint(int i, boolean late) {
        BananzaSave.Gem g = world.gems.get(i); LinearLayout c = column(); c.setPadding(dp(48), 0, dp(12), dp(11));
        c.addView(text(BananzaHint.how(g), 15, TEXT, body())); String w = BananzaHint.where(world, g); if (mapped(g)) w = w.isEmpty() ? "Marked on your map in the game" : w + ". It's marked on your map in the game."; if (!w.isEmpty()) c.addView(text(w, 14, SKY, num()), top(3));
        if (BananzaHint.place(g) != null && !late) { boolean on = track == i; LayoutParams lp = new LayoutParams(LayoutParams.WRAP_CONTENT, dp(38)); lp.topMargin = dp(8); c.addView(button(on ? "Stop following" : "Follow on radar", !on, () -> { track = on ? -1 : i; skip.remove(i); around = null; if (!on) { tab = RADAR; shown = ""; } }), lp); }
        return c;
    }
    private TextView button(String s, boolean loud, Runnable run) {
        TextView t = text(s, 14.5f, loud ? INK : TEXT, num()); t.setGravity(Gravity.CENTER); t.setPadding(dp(14), 0, dp(14), 0); t.setMinHeight(dp(36)); t.setBackground(new Plate(loud ? BANANA : WELL, 0, dp(7))); tap(t, v -> { run.run(); show(); }, dp(7)); return t;
    }

    // ---------- The radar ----------
    private String at() { return stage.isEmpty() && where >= 0 ? world.layers.get(where).id + "LevelStage" : stage; }
    /** Where the player is, from the running game */
    private void ask() {
        seen = Native.dkbCam(cam); if (!seen) return;
        String c = Native.dkbStage(); if (c == null || c.isEmpty()) return;
        long t = android.os.SystemClock.uptimeMillis(); if (!c.equals(scene)) { scene = c; scened = t; } else { if (BananzaHint.layer(world, stage) >= 0) left = cam.clone(); if (t - scened > 3000) return; }   // (the camera may not be with the player yet at first)
        String s = BananzaHint.stage(world, c, cam, left, began); if (s.isEmpty() || s.equals(stage)) return;
        if (BananzaHint.layer(world, s) < 0) began = cam.clone(); else left = began = null;
        stage = s; around = null; Native.note("[nxlaunch] companion: the radar is in " + s + " (" + c + ")");   // a room's door, either way
    }
    private void radar() {
        if (!news.isEmpty()) body.addView(news(), below(8));
        LinearLayout r = row(); r.setGravity(Gravity.TOP); scope = new Scope(getContext()); r.addView(scope, new LayoutParams(0, LayoutParams.MATCH_PARENT, 1.12f));
        LinearLayout side = column(); side.setBackground(new Plate(PANEL, 0, dp(10))); side.setPadding(dp(12), dp(7), dp(9), dp(8)); LayoutParams sp = new LayoutParams(0, LayoutParams.MATCH_PARENT, 1.05f); sp.leftMargin = dp(8); r.addView(side, sp);
        LinearLayout t = column(); tCard = t; tWhat = text("", 13.5f, GOLD, num()); LinearLayout top = row(); top.addView(tWhat, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); t.addView(top); tName = text("", 16.2f, TEXT, caps()); tName.setIncludeFontPadding(false); tName.setMaxLines(2); tName.setEllipsize(TextUtils.TruncateAt.END); t.addView(tName);
        tFar = text("", 30, BANANA, caps()); tFar.setIncludeFontPadding(false); tFar.setMaxLines(1); t.addView(tFar, top(4)); tHigh = text("", 15, SKY, num()); tHigh.setIncludeFontPadding(false); tHigh.setMaxLines(1); t.addView(tHigh, top(2));
        tHow = new Lines(getContext()); tHow.setTextSize(fit(13.4f)); tHow.setTextColor(SOFT); tHow.setTypeface(body()); tHow.setEllipsize(TextUtils.TruncateAt.END); LayoutParams hl = new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1); hl.topMargin = dp(5); t.addView(tHow, hl);
        tDo = button("Skip", false, () -> { if (track >= 0) track = -1; else if (aim != null) out(aim); around = null; }); tDo.setMinHeight(0); top.addView(tDo, new LayoutParams(LayoutParams.WRAP_CONTENT, dp(32)));
        side.addView(t, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT)); LinearLayout n = column(); tNone = n; n.addView(text("", 21, TEXT, caps())); n.addView(text("", 15, SOFT, body()), top(4)); n.addView(button("Bring back the skipped ones", false, () -> { skip.clear(); around = null; }), top(10)); side.addView(n);
        body.addView(r, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout more = column(); more.setBackground(new Plate(PANEL, 0, dp(9)));   // the next closest, under both
        for (int i = 0; i < nName.length; i++) {
            LinearLayout o = row(); o.setMinimumHeight(dp(36)); o.setPadding(dp(10), 0, dp(6), 0); if (i > 0) o.setBackground(new Over()); nIcon[i] = new View(getContext()); o.addView(nIcon[i], new LayoutParams(dp(24), dp(24)));
            nName[i] = text("", 15, TEXT, body()); nName[i].setMaxLines(1); nName[i].setEllipsize(TextUtils.TruncateAt.END); LayoutParams ml = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); ml.leftMargin = dp(9); o.addView(nName[i], ml);
            nFar[i] = text("", 14.5f, MUTED, num()); LayoutParams fl = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); fl.leftMargin = dp(8); o.addView(nFar[i], fl); o.setTag(-1); nName[i].setTag(o);
            tap(o, v -> { int g = (Integer) v.getTag(); if (g >= 0) { track = g; said = 0; } }, dp(8)); more.addView(o);
        }
        LayoutParams mp = top(6); mp.bottomMargin = dp(8); body.addView(more, mp); said = 0; look(); spin();
    }
    /** Every banana of a blip is left out until the companion is opened again */
    private void out(BananzaHint.Blip b) { for (int i = 0; i < got.length; i++) if (i == b.gem || b.door && java.util.Arrays.equals(world.gems.get(i).door, b.p) && world.gems.get(i).layer == world.gems.get(b.gem).layer) skip.add(i); }
    private void spin() { stop(); android.view.Choreographer.getInstance().postFrameCallback(sweep); }
    private void stop() { android.view.Choreographer.getInstance().removeFrameCallback(sweep); }
    private void sweep(long ns) { if (scope == null || !isAttachedToWindow()) return; look(); android.view.Choreographer.getInstance().postFrameCallback(sweep); }
    /** A picture of the radar: the player eased from where they were drawn to where the game says (its frames and this screen's do not fall together) */
    private void look() {
        long t = android.os.SystemClock.uptimeMillis(); if (t - drawn < 13 && said != 0) return;   // (60 a second are enough on a faster screen)
        boolean was = seen; ask(); double k = was ? 1 - Math.exp(-Math.min(200, t - drawn) / 80.0) : 1; drawn = t; double jump = 0; for (int i = 0; i < 3; i++) jump += Math.abs(cam[i] - me[i]); if (jump > 60) k = 1;
        float moved = 0; for (int i = 0; i < 6; i++) { float s = (float) ((cam[i] - me[i]) * k); me[i] += s; moved += Math.abs(s) * (i < 3 ? 1 : 30); }
        if (moved < .02f && around != null && t - said < 200 && scope.still()) return;   // standing still: the picture there is is right
        if (around == null) { around = seen && now != null ? BananzaHint.here(world, got, at(), BananzaHint.after(world, got), skip) : null; said = 0; }
        List<BananzaHint.Blip> l = around == null ? new ArrayList<>() : around; BananzaHint.turn(l, me);
        BananzaHint.Blip b = l.isEmpty() ? null : l.get(0); if (b != null && aim != null && l.contains(aim) && aim.far() < b.far() * 1.15f + 2) b = aim;   // (two as far away do not take turns)
        if (track >= 0) for (BananzaHint.Blip o : l) if (holds(o, track)) b = o;
        boolean other = b != aim; aim = b; scope.show(l, b); if (other || t - said > 200) { said = t; say(l, b); }
    }
    private boolean holds(BananzaHint.Blip b, int i) { BananzaSave.Gem g = world.gems.get(i); return b.gem == i || b.door && g.layer == world.gems.get(b.gem).layer && java.util.Arrays.equals(g.door, b.p); }
    private static void set(TextView t, String s) { if (!s.contentEquals(t.getText())) t.setText(s); }
    private static void vis(View v, boolean on) { int k = on ? VISIBLE : GONE; if (v.getVisibility() != k) v.setVisibility(k); }
    /** The words beside it. Only what changed is touched, so nothing jumps */
    private void say(List<BananzaHint.Blip> l, BananzaHint.Blip b) {
        vis(tCard, b != null); vis(tNone, b == null);
        if (b == null) {
            boolean bare = !BananzaHint.holds(world, at()); LinearLayout n = (LinearLayout) tNone; set((TextView) n.getChildAt(0), !seen ? "Finding you" : bare ? "Nothing in here" : "All clear"); set((TextView) n.getChildAt(1), !seen ? "The radar starts once you're in a layer and moving." : bare ? "This room has no bananas. The radar picks up again when you're back outside." : "Nothing left to find right here."); vis(n.getChildAt(2), !bare && !skip.isEmpty()); for (TextView t : nName) vis((View) t.getTag(), false); return;
        }
        boolean mine = track >= 0 && holds(b, track); BananzaSave.Gem g = world.gems.get(mine ? track : b.gem);
        set(tWhat, mine ? "Following" : "Closest"); set(tName, open(g.layer) ? g.name : "A banana"); set(tFar, b.far() < 7 ? "Right here" : BananzaHint.round(b.far()) + " m");
        String h = BananzaHint.high(b); set(tHigh, h.isEmpty() ? "Level with you" : (b.up > 0 ? "\u25B2 " : "\u25BC ") + h); set(tHow, BananzaHint.how(g, !b.door) + (b.rest > 0 ? " " + b.rest + " more in there too." : "")); set(tDo, mine ? "Stop" : "Skip"); String d0 = mine ? "Stop following" : "Skip this one"; if (!d0.contentEquals(tDo.getContentDescription() == null ? "" : tDo.getContentDescription())) tDo.setContentDescription(d0);
        int k = 0; for (BananzaHint.Blip o : l) { if (k == nName.length) break; if (o == b) continue; BananzaSave.Gem q = world.gems.get(o.gem); View r = (View) nName[k].getTag(); if (nIcon[k].getBackground() == null || !((Integer) o.gem).equals(r.getTag())) nIcon[k].setBackground(o.door ? new Icon(BananzaArt.DOOR, new Door(SOFT)) : new Fruit(GOLD, true)); r.setTag(o.gem); set(nName[k], q.name); set(nFar[k], BananzaHint.round(o.far()) + " m" + (o.up > 12 ? " \u25B2" : o.up < -12 ? " \u25BC" : "")); String d = "Follow " + q.name; if (!d.contentEquals(r.getContentDescription() == null ? "" : r.getContentDescription())) r.setContentDescription(d); vis(r, true); k++; }
        for (; k < nName.length; k++) vis((View) nName[k].getTag(), false);
    }
    /** The scope: the way you look is up. A banana is a banana, a door the way into a room that holds some; the small arrow says well above or below you. A tap follows one */
    private final class Scope extends View {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); private final RectF box = new RectF(); private List<BananzaHint.Blip> l = new ArrayList<>(); private BananzaHint.Blip to; private float reach = 120, want = 120, x, y, R; private long at; private Bitmap base;   // what does not change, drawn once
        boolean still() { return reach == want; }
        Scope(Context c) { super(c); setContentDescription("Radar"); setClickable(true); }
        void show(List<BananzaHint.Blip> l, BananzaHint.Blip to) {
            this.l = l; this.to = to; float f = to == null ? 60 : to.flat(), room = f / want;
            if (room > .95f || room < .3f) want = f < 50 ? 60 : f < 105 ? 120 : f < 215 ? 240 : 480;   // (it changes its reach only when the shown one needs it)
            long t = android.os.SystemClock.uptimeMillis(); reach += (want - reach) * (float) (1 - Math.exp(-Math.min(200, t - at) / 160.0)); if (Math.abs(want - reach) < 1) reach = want; at = t; invalidate();
        }
        @Override public boolean onTouchEvent(android.view.MotionEvent e) {
            if (e.getActionMasked() == android.view.MotionEvent.ACTION_UP) { BananzaHint.Blip b = null; double d = dp(30); for (BananzaHint.Blip o : l) { double k = Math.hypot(px(o) - e.getX(), py(o) - e.getY()); if (in(o) && k < d) { d = k; b = o; } } if (b != null) { track = b.gem; said = 0; playSoundEffect(android.view.SoundEffectConstants.CLICK); } }
            return true;
        }
        private float px(BananzaHint.Blip b) { return x + b.right * R / reach; }
        private float py(BananzaHint.Blip b) { return y - b.ahead * R / reach; }
        private boolean in(BananzaHint.Blip b) { return b.flat() * R / reach <= R * .9f - dp(13); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(); R = Math.min(w, h) / 2 / .985f; x = w / 2; y = R;
            if (w < 1 || h < 1) return;
            if (base == null || base.getWidth() != (int) w || base.getHeight() != (int) h) { base = Bitmap.createBitmap((int) w, (int) h, Bitmap.Config.ARGB_8888); ground(new Canvas(base)); }
            c.drawBitmap(base, 0, 0, null);
            q.setStyle(Paint.Style.FILL); if (reach == want) { q.setTypeface(num()); q.setTextAlign(Paint.Align.CENTER); q.setTextSize(dp(10.5f)); q.setColor(GOLD); for (int i = 1; i <= 2; i++) c.drawText(Math.round(reach * i / 3) + " m", x, y + R * i / 3 - dp(5), q); }
            for (int i = l.size() - 1; i >= 0; i--) if (l.get(i) != to && in(l.get(i))) mark(c, l.get(i), px(l.get(i)), py(l.get(i)), dp(22), GOLD);
            if (to != null) {
                float d = to.flat(), m = R * .9f - dp(19), s = Math.min(1, d <= 0 ? 1 : m / (d * R / reach)), a = x + (px(to) - x) * s, b = y + (py(to) - y) * s;
                q.setStrokeWidth(dp(3)); q.setColor(0x88FFFF00); c.drawLine(x, y, a, b, q); q.setStyle(Paint.Style.FILL); q.setColor(BANANA); seven(path, a, b, dp(20)); c.drawPath(path, q); q.setColor(INK); seven(path, a, b, dp(17)); c.drawPath(path, q); mark(c, to, a, b, dp(25), BANANA);
            }
            // you: the arrow is the way you look
            q.setStyle(Paint.Style.FILL); Bitmap k = art == null ? null : art.icon(BananzaArt.KONG); float o = k == null ? 0 : dp(7); q.setColor(TEXT); path.reset(); path.moveTo(x, y - dp(12) - o); path.lineTo(x + dp(9), y + dp(8) - o); path.lineTo(x, y + dp(4) - o); path.lineTo(x - dp(9), y + dp(8) - o); path.close(); c.drawPath(path, q); if (k != null) stamp(c, q, box, k, x, y + dp(5), dp(24));
        }
        private void ground(Canvas c) {
            q.setStyle(Paint.Style.FILL); q.setColor(PANEL); seven(path, x, y, R); c.drawPath(path, q); c.save(); c.clipPath(path); q.setColor(0x26FFFF00); path.reset(); path.moveTo(x, y); path.lineTo(x - R * .52f, y - R * 1.1f); path.lineTo(x + R * .52f, y - R * 1.1f); path.close(); c.drawPath(path, q); c.restore();
            q.setStyle(Paint.Style.STROKE); for (int i = 1; i <= 3; i++) { q.setStrokeWidth(dp(i == 3 ? 2.5f : 1.2f)); q.setColor(i == 3 ? GOLD : 0x66E3C22E); seven(path, x, y, i == 3 ? R - dp(6) : R * i / 3 * 1.05f); c.drawPath(path, q); } q.setStyle(Paint.Style.FILL);
        }
        private void mark(Canvas c, BananzaHint.Blip b, float a, float e, float s, int col) {
            Bitmap k = art == null ? null : art.icon(b.door ? BananzaArt.DOOR : BananzaArt.BANANA); q.setStyle(Paint.Style.FILL);
            if (k != null) stamp(c, q, box, k, a, e, s); else if (b.door) door(c, q, path, box, a, e, s, col); else banana(c, q, path, a, e, s, col, true, 0);
            if (Math.abs(b.up) >= 12) { float u = b.up > 0 ? -1 : 1, w = dp(5), g = e + u * (b == to ? dp(22) : s * .58f); q.setColor(SKY); path.reset(); path.moveTo(a - w, g); path.lineTo(a + w, g); path.lineTo(a, g + u * w * 1.3f); path.close(); c.drawPath(path, q); }
        }
    }
    /** A picture in a square of side s about x, y */
    private static void stamp(Canvas c, Paint q, RectF r, Bitmap b, float x, float y, float s) { float w = b.getWidth(), h = b.getHeight(), f = s / Math.max(w, h) / 2; r.set(x - w * f, y - h * f, x + w * f, y + h * f); q.setFilterBitmap(true); q.setColor(0xFFFFFFFF); c.drawBitmap(b, null, r, q); }
    /** The sign with seven sides that the game sets its icons on, a point up and a little askew */
    private static void seven(Path p, float x, float y, float r) { p.reset(); for (int i = 0; i < 7; i++) { double a = Math.PI * (2 * i / 7. - .5) + .06; float u = x + (float) Math.cos(a) * r, v = y + (float) Math.sin(a) * r; if (i == 0) p.moveTo(u, v); else p.lineTo(u, v); } p.close(); }
    private static void door(Canvas c, Paint q, Path path, RectF box, float a, float e, float s, int col) {
        q.setStyle(Paint.Style.FILL); q.setColor(col); float w = s * .34f, h = s * .46f; path.reset(); box.set(a - w, e - h, a + w, e - h + 2 * w); path.moveTo(a - w, e + h); path.lineTo(a - w, e - h + w); path.arcTo(box, 180, 180); path.lineTo(a + w, e + h); path.close(); c.drawPath(path, q); q.setColor(INK); c.drawCircle(a + w * .45f, e + h * .2f, s * .07f, q);
    }
    private final class Door extends Draw { private final int color; private final RectF box = new RectF(); Door(int color) { this.color = color; } @Override public void draw(Canvas g) { Rect b = getBounds(); door(g, p, path, box, b.exactCenterX(), b.exactCenterY(), Math.min(b.width(), b.height()), color); } }
    /** Words in the room there is: as many whole lines as go in */
    private static final class Lines extends TextView { private boolean quiet; Lines(Context c) { super(c); setIncludeFontPadding(false); } @Override public void requestLayout() { if (!quiet) super.requestLayout(); } @Override protected void onMeasure(int w, int h) { if (MeasureSpec.getMode(h) == MeasureSpec.EXACTLY) { int n = Math.max(1, MeasureSpec.getSize(h) / Math.max(1, getLineHeight())); if (n != getMaxLines()) { quiet = true; setMaxLines(n); quiet = false; } } super.onMeasure(w, h); } }
    /** The last tab: a gear */
    private final class Gear extends TextView {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); Gear(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            float x = getWidth() / 2f, y = getHeight() / 2f, r = dp(6.5f); q.setColor(getCurrentTextColor()); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp(3)); c.drawCircle(x, y, r - dp(.5f), q); q.setStrokeWidth(dp(3.2f));
            for (int i = 0; i < 8; i++) { double a = Math.PI * i / 4; c.drawLine(x + (float) Math.cos(a) * (r + dp(.5f)), y + (float) Math.sin(a) * (r + dp(.5f)), x + (float) Math.cos(a) * (r + dp(3.2f)), y + (float) Math.sin(a) * (r + dp(3.2f)), q); }
        }
    }

    private View news() {
        LinearLayout r = row(); r.setBackground(new Plate(BANANA, 0, dp(9))); r.setPadding(dp(12), dp(7), dp(14), dp(7));
        View b = new View(getContext()); b.setBackground(new Sign(BananzaArt.BANANA)); r.addView(b, new LayoutParams(dp(36), dp(36)));
        LinearLayout c = column(); int n = news.size(); TextView a = text(n == 1 ? news.get(0) : n + " new bananas", 18, INK, caps()); a.setIncludeFontPadding(false); a.setMaxLines(1); a.setEllipsize(TextUtils.TruncateAt.END); c.addView(a);
        TextView t = text(n == 1 ? "Banana " + total + " of " + world.gems.size() : TextUtils.join(", ", news), 13, INK, num()); t.setIncludeFontPadding(false); t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); c.addView(t, top(2));
        LayoutParams cl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cl.leftMargin = dp(10); r.addView(c, cl);
        if (android.os.SystemClock.elapsedRealtime() - newsAt < 200) { r.setScaleX(.94f); r.setScaleY(.94f); r.animate().scaleX(1).scaleY(1).setDuration(260).setInterpolator(new android.view.animation.OvershootInterpolator(2.5f)).start(); }
        return r;
    }

    private void layers() {
        LinearLayout l = column();
        for (int i = 0; i < world.layers.size(); i++) {
            final int k = i; BananzaSave.Layer y = world.layers.get(i); boolean open = open(i), here = i == where; int have = have(i), all = y.gems.size();
            LinearLayout r = row(); r.setPadding(dp(9), dp(4), dp(13), dp(4)); r.setMinimumHeight(dp(52)); r.setBackground(new Plate(here ? TEXT : PANEL, 0, dp(8)));
            View b = new View(getContext()); b.setBackground(new Slab(open ? here ? BANANA : HUE[i % HUE.length] : 0xFF4A4648)); r.addView(b, new LayoutParams(dp(54), dp(30)));
            LinearLayout c = column(); LinearLayout h = row(); TextView n = text(open ? y.name : "Not reached yet", 16.5f, here ? INK : open ? TEXT : FAINT, num()); n.setIncludeFontPadding(false); n.setMaxLines(1); h.addView(n);
            if (here) { TextView t = text("You are here", 12, 0xFF6B6200, num()); t.setIncludeFontPadding(false); LayoutParams tl = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); tl.leftMargin = dp(8); h.addView(t, tl); }
            c.addView(h); View bar = new View(getContext()); bar.setBackground(new Meter(have, all, have == all ? GOOD : here ? 0xFFF2C200 : BANANA, here ? 0xFFCFCAC2 : WELL)); LayoutParams bl = top(6); bl.height = dp(7); if (open) c.addView(bar, bl);
            LayoutParams cl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cl.leftMargin = dp(9); r.addView(c, cl);
            TextView v = text(open ? have + "/" + all : "", 18, here ? INK : have == all ? GOOD : BANANA, caps()); v.setGravity(Gravity.END); v.setMinWidth(dp(66)); r.addView(v);
            r.setContentDescription(open ? y.name + ", " + have + " of " + all : "A layer you have not reached"); tap(r, x -> go(k), dp(8)); l.addView(r, top(i > 0 ? 5 : 0));
        }
        scroll(l);
    }

    private void collection() {
        LinearLayout l = column();
        LinearLayout a = row(); a.setBackground(new Plate(PANEL, 0, dp(9))); a.setPadding(dp(14), dp(9), dp(14), dp(10));
        long gold = now.big(BananzaSave.GOLD);
        a.addView(figure(BananzaArt.GOLD, "Gold", gold < 0 ? "\u2013" : String.format(Locale.US, "%,d", gold / 1000), BANANA), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.5f));   // (the save counts it in thousandths)
        a.addView(figure(BananzaArt.CHIP, "Chips", many(BananzaSave.CHIPS), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.5f)); a.addView(figure('s', "Skill points", many(BananzaSave.SKILL), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.2f));
        l.addView(a);
        LinearLayout m = row(); m.setBackground(new Plate(PANEL, 0, dp(9))); m.setPadding(dp(14), dp(9), dp(14), dp(10));
        m.addView(figure(BananzaArt.BALLOON, "Balloons", many(BananzaSave.BALLOONS), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); m.addView(figure(BananzaArt.APPLE, "Apple juice", many(BananzaSave.APPLE), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); m.addView(figure(BananzaArt.MELON, "Melon juice", many(BananzaSave.MELON), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        l.addView(m, top(8));
        LinearLayout p = column(); p.setBackground(new Plate(PANEL, 0, dp(9))); p.setPadding(dp(14), dp(10), dp(14), dp(12));
        int discs = 0; for (int i = 0; i < world.discs.size(); i++) if (now.bit(BananzaSave.DISCS, i)) discs++;
        meter(p, BananzaArt.BANANA, "Bananas", total, world.gems.size(), false); meter(p, BananzaArt.DISC, "Music discs", discs, world.discs.size(), true);
        for (int k = 0; k < 3; k++) meter(p, new char[] {BananzaArt.FOSSIL, BananzaArt.RARE, BananzaArt.RAREST}[k], RARE[k] + " fossils", count(world.fossils, -1, k, true), count(world.fossils, -1, k, false), true);
        meter(p, BananzaArt.GETAWAY, "Getaways", count(world.getaways, -1, -1, true), count(world.getaways, -1, -1, false), true);
        l.addView(p, top(8));
        LinearLayout z = column(); z.setBackground(new Plate(PANEL, 0, dp(9))); z.setPadding(dp(14), dp(9), dp(14), dp(12)); z.addView(text("Bananza forms", 13, MUTED, num()));
        LinearLayout r = row(); for (int i = 0; i < FORM.length; i++) {
            boolean on = now.bit(BananzaSave.FORMS, i), told = on || spoil; LinearLayout f = column(); f.setGravity(Gravity.CENTER_HORIZONTAL); f.setPadding(0, dp(6), 0, dp(5)); f.setBackground(new Plate(on ? TEXT : WELL, 0, dp(6)));
            if (art != null && art.pic.get("form" + i) != null) { View v = new View(getContext()); v.setBackground(told ? new Icon("form" + i) : new Icon(BananzaArt.NOTICE, null)); f.addView(v, new LayoutParams(dp(38), dp(38))); }
            TextView t = text(told ? FORM[i] : "?", 13.5f, on ? INK : MUTED, num()); t.setIncludeFontPadding(false); t.setMaxLines(1); t.setGravity(Gravity.CENTER); f.addView(t, top(3)); LayoutParams tl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (i > 0) tl.leftMargin = dp(6); r.addView(f, tl);
        }
        z.addView(r, top(6)); l.addView(z, top(8));
        scroll(l);
    }
    private String many(int hash) { int n = now.number(hash); return n < 0 ? "\u2013" : String.format(Locale.US, "%,d", n); }

    private void options() {
        LinearLayout l = column();
        l.addView(flip("Show every layer", spoil ? "Names and bananas of all layers are shown." : "Layers you haven't reached stay hidden, so nothing is spoiled.", spoil, () -> { spoil = !spoil; prefs.edit().putBoolean(key("spoil"), spoil).apply(); }));
        if (BuildConfig.NX_LSFG) {
            boolean on = Lsfg.on(getContext(), titleId);
            l.addView(flip("Frame generation", !on ? "Adds in-between frames for smoother motion. Controls feel a touch slower." : generating ? "On, and adding frames now." : "On. It steps back when the game needs all of the GPU.", on,
                    () -> { prefs.edit().putBoolean(OwnSetting.key("lsfg", titleId), !Lsfg.on(getContext(), titleId)).commit(); Lsfg.push(getContext(), titleId); }), top(8));
        }
        LinearLayout a = column(); a.setBackground(new Plate(PANEL, 0, dp(9))); a.setPadding(dp(14), dp(10), dp(14), dp(12));
        a.addView(text("How this screen works", 16.5f, TEXT, num()));
        a.addView(text("The radar points to the closest banana you're missing. Tap another one to follow it, or skip one you don't want now. A door means the banana is inside a room. Found bananas disappear after the game autosaves, so give it a moment.", 14.5f, SOFT, body()), top(2));
        l.addView(a, top(8));
        scroll(l);
    }

    // ---------- Pieces ----------
    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private LinearLayout row() { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); l.setBaselineAligned(false); return l; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(getContext()); l.setOrientation(VERTICAL); return l; }
    private void scroll(LinearLayout l) {
        ScrollView v = new ScrollView(getContext()); v.setVerticalFadingEdgeEnabled(true); v.setFadingEdgeLength(dp(18)); v.setVerticalScrollBarEnabled(false); l.setPadding(0, 0, 0, dp(12));
        v.addView(l); body.addView(v, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); scroller = v;
    }
    private LayoutParams top(int margin) { LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); lp.topMargin = dp(margin); return lp; }
    private LayoutParams below(int margin) { LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); lp.bottomMargin = dp(margin); return lp; }
    private TextView text(CharSequence s, float sp, int color, Typeface f) { TextView t = new TextView(getContext()); t.setText(s); t.setTextSize(fit(sp)); t.setTextColor(color); t.setTypeface(f); return t; }
    private TextView title(String s) { TextView t = text(s, 15, SOFT, num()); t.setIncludeFontPadding(false); t.setPadding(dp(4), 0, 0, 0); return t; }
    private TextView note(String s) { TextView t = text(s, 15.5f, SOFT, body()); t.setGravity(Gravity.CENTER); t.setPadding(dp(18), dp(8), dp(18), dp(8)); return t; }
    private void tap(View v, OnClickListener l, int round) { v.setOnClickListener(l); v.setForeground(new RippleDrawable(ColorStateList.valueOf(0x40FFFFFF), null, new Plate(0xFFFFFFFF, 0, round))); }
    private View small(char icon, String name, int n, int all) {
        LinearLayout r = row(); if (art != null) { View v = new View(getContext()); v.setBackground(new Icon(icon, null)); LayoutParams vl = new LayoutParams(dp(19), dp(19)); vl.rightMargin = dp(4); r.addView(v, vl); } TextView a = text(name, 11.8f, MUTED, num()), b = text(n + "/" + all, 13.2f, n == all ? GOOD : TEXT, num()); a.setIncludeFontPadding(false); b.setIncludeFontPadding(false); a.setMaxLines(1); b.setMaxLines(1);
        r.addView(a); LayoutParams lp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); lp.leftMargin = dp(4); r.addView(b, lp); return r;
    }
    private View figure(char icon, String name, String value, int color) {
        LinearLayout r = row(); if (art != null) { View v = new View(getContext()); v.setBackground(icon == 's' ? new Icon("skill") : new Icon(icon, null)); LayoutParams vl = new LayoutParams(dp(30), dp(30)); vl.rightMargin = dp(7); r.addView(v, vl); }
        LinearLayout c = column(); TextView a = text(name, 12.5f, MUTED, num()), b = text(value, 21, color, caps()); for (TextView t : new TextView[] {a, b}) { t.setIncludeFontPadding(false); t.setMaxLines(1); } c.addView(a); c.addView(b, top(3)); r.addView(c); return r;
    }
    private void meter(LinearLayout to, char icon, String name, int n, int all, boolean gap) {
        LinearLayout o = row(); if (art != null) { View v = new View(getContext()); v.setBackground(new Icon(icon, null)); LayoutParams vl = new LayoutParams(dp(28), dp(28)); vl.rightMargin = dp(9); o.addView(v, vl); } LinearLayout c = column(); o.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); to.addView(o, top(gap ? 8 : 0));
        LinearLayout r = row(); r.addView(text(name, 15, TEXT, num()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(text(n + "/" + all, 16, n == all ? GOOD : BANANA, caps())); c.addView(r);
        View b = new View(getContext()); b.setBackground(new Meter(n, all, n == all ? GOOD : BANANA, WELL)); LayoutParams lp = top(3); lp.height = dp(7); c.addView(b, lp);
    }
    private View flip(String name, String says, boolean on, Runnable run) {
        LinearLayout r = row(); r.setBackground(new Plate(PANEL, 0, dp(9))); r.setPadding(dp(14), dp(10), dp(14), dp(12));
        LinearLayout c = column(); c.addView(text(name, 16.5f, TEXT, num())); c.addView(text(says, 14.5f, SOFT, body()), top(2)); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        View s = new View(getContext()); s.setBackground(new Lever(on)); LayoutParams lp = new LayoutParams(dp(48), dp(28)); lp.leftMargin = dp(12); r.addView(s, lp);
        r.setContentDescription(name + ", " + (on ? "on" : "off")); tap(r, v -> { run.run(); show(); }, dp(14)); return r;
    }
    private View step(int way, int to) {
        View v = new View(getContext()); v.setBackground(new Arrow(way, to < 0 ? FAINT : TEXT)); if (to < 0) return v;
        v.setContentDescription(way < 0 ? "The layer above" : "The layer below"); tap(v, x -> go(to), dp(10)); return v;
    }

    private abstract static class Draw extends Drawable {
        final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); final Path path = new Path(); final RectF r = new RectF();
        @Override public void setAlpha(int a) { } @Override public void setColorFilter(ColorFilter f) { } @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
    /** A slab of rock with its corners broken off, no two the same: chip is how much */
    private final class Plate extends Draw {
        private final int fill; private final float chip; private int w, h; Plate(int fill, int line, float chip) { this.fill = fill; this.chip = Math.max(1, chip); }
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); if (w != b.width() || h != b.height()) { w = b.width(); h = b.height(); cut(); } p.setStyle(Paint.Style.FILL); p.setColor(fill); g.save(); g.translate(b.left, b.top); g.drawPath(path, p); g.restore();
        }
        private void cut() {
            long[] n = {w * 31L + h * 7L + Math.round(chip) * 131L}; float c = Math.min(chip, Math.min(w, h) / 3f); path.reset();
            path.moveTo(0, c * r(n, .5f, 1.1f)); path.lineTo(c * r(n, .6f, 1.4f), c * r(n, 0, .16f)); if (w > chip * 14) { float x = w * r(n, .3f, .7f); path.lineTo(x, c * r(n, 0, .12f)); path.lineTo(x + c * .35f, c * .42f); path.lineTo(x + c * .9f, c * .05f); }
            path.lineTo(w - c * r(n, .8f, 1.7f), 0); path.lineTo(w, c * r(n, .5f, 1.1f)); path.lineTo(w - c * r(n, 0, .18f), h * r(n, .4f, .65f)); path.lineTo(w, h - c * r(n, .5f, 1.1f)); path.lineTo(w - c * r(n, .7f, 1.4f), h - c * r(n, 0, .14f));
            if (w > chip * 14) { float x = w * r(n, .25f, .75f); path.lineTo(x + c * .8f, h - c * r(n, 0, .1f)); path.lineTo(x + c * .3f, h - c * .38f); path.lineTo(x, h); } path.lineTo(c * r(n, .7f, 1.5f), h); path.lineTo(0, h - c * r(n, .5f, 1.1f)); path.lineTo(c * r(n, 0, .18f), h * r(n, .35f, .6f)); path.close();
        }
        private float r(long[] n, float a, float b) { n[0] = n[0] * 6364136223846793005L + 1442695040888963407L; return a + (b - a) * ((n[0] >>> 40 & 1023) / 1023f); }
    }
    /** What is behind it all: the layer's colour as broken rock */
    private static final class Rock extends Draw {
        private int hue = 0xFFE0A15A; private Bitmap b; void hue(int h) { if (h != hue) { hue = h; b = null; invalidateSelf(); } }
        private static int mix(int a, int b, float t) { int o = 0xFF; for (int s = 16; s >= 0; s -= 8) o = o << 8 | Math.round((a >> s & 255) * (1 - t) + (b >> s & 255) * t); return o; }
        @Override public void draw(Canvas g) {
            Rect q = getBounds(); if (q.isEmpty()) return; if (b == null || b.getWidth() != q.width() / 2 || b.getHeight() != q.height() / 2) { b = Bitmap.createBitmap(Math.max(1, q.width() / 2), Math.max(1, q.height() / 2), Bitmap.Config.ARGB_8888); paint(new Canvas(b), b.getWidth(), b.getHeight()); } p.setFilterBitmap(true); p.setColor(0xFFFFFFFF); g.drawBitmap(b, null, q, p);
        }
        private void paint(Canvas g, int w, int h) {
            int nx = 9, ny = 8; float[][] x = new float[ny + 1][nx + 1], y = new float[ny + 1][nx + 1]; java.util.Random n = new java.util.Random(7); for (int j = 0; j <= ny; j++) for (int i = 0; i <= nx; i++) { x[j][i] = (i + (i == 0 || i == nx ? 0 : (n.nextFloat() - .5f) * .8f)) * w / nx; y[j][i] = (j + (j == 0 || j == ny ? 0 : (n.nextFloat() - .5f) * .8f)) * h / ny; } p.setStyle(Paint.Style.FILL);
            for (int j = 0; j < ny; j++) for (int i = 0; i < nx; i++) for (int k = 0; k < 2; k++) { float d = .42f + .22f * j / ny + (n.nextFloat() - .5f) * .16f; p.setColor(mix(hue, 0xFF120C14, d)); path.reset(); path.moveTo(x[j][i], y[j][i]); if (k == 0) path.lineTo(x[j][i + 1] + 1, y[j][i + 1]); path.lineTo(x[j + 1][i + 1] + 1, y[j + 1][i + 1] + 1); if (k == 1) path.lineTo(x[j + 1][i], y[j + 1][i] + 1); path.close(); p.setAntiAlias(false); g.drawPath(path, p); }
        }
    }
    /** The bar's lower edge, broken off */
    private final class Torn extends Draw {
        @Override public void draw(Canvas g) { Rect b = getBounds(); java.util.Random n = new java.util.Random(3); path.reset(); path.moveTo(b.left, b.top - 1); path.lineTo(b.left, b.top + b.height() * .5f); float x = b.left; while (x < b.right) { x += dp(6 + n.nextInt(24)); path.lineTo(x, b.top + b.height() * (.15f + .75f * n.nextFloat())); } path.lineTo(b.right, b.top - 1); path.close(); p.setStyle(Paint.Style.FILL); p.setColor(BAR); g.drawPath(path, p); }
    }
    private final class Over extends Draw { @Override public void draw(Canvas g) { Rect b = getBounds(); p.setColor(LINE); g.drawRect(b.left + dp(12), b.top, b.right - dp(12), b.top + Math.max(1, dp(.8f)), p); } }
    /** One of the game's icons as large as it fits; without the game's, what stands in for it */
    private final class Icon extends Draw { private final String name; private final Drawable or; Icon(char c, Drawable or) { name = "i" + c; this.or = or; } Icon(String name) { this.name = name; or = null; }
        @Override public void draw(Canvas g) { Rect b = getBounds(); Bitmap k = art == null ? null : art.pic.get(name); if (k != null) stamp(g, p, r, k, b.exactCenterX(), b.exactCenterY(), Math.min(b.width(), b.height())); else if (or != null) { or.setBounds(b); or.draw(g); } } }
    /** An icon on the sign with seven sides */
    private final class Sign extends Draw { private final char icon; Sign(char icon) { this.icon = icon; }
        @Override public void draw(Canvas g) { Rect b = getBounds(); float s = Math.min(b.width(), b.height()); p.setStyle(Paint.Style.FILL); p.setColor(INK); seven(path, b.exactCenterX(), b.exactCenterY(), s / 2); g.drawPath(path, p); Bitmap k = art == null ? null : art.icon(icon); if (k != null) stamp(g, p, r, k, b.exactCenterX(), b.exactCenterY(), s * .62f); else banana(g, p, path, b.exactCenterX(), b.exactCenterY(), s * .6f, BANANA, true, 0); } }
    /** A layer seen from above its corner, as on the game's map, in a colour */
    private final class Slab extends Draw { private final int color; Slab(int color) { this.color = color; }
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); Bitmap k = art == null ? null : art.pic.get("slab"); float w = Math.min(b.width(), b.height() * 2.4f), h = w * .42f, x = b.exactCenterX(), y = b.exactCenterY();
            if (k != null) { p.setColorFilter(new android.graphics.ColorMatrixColorFilter(new float[] {(color >> 16 & 255) / 255f, 0, 0, 0, 0, (color >> 8 & 255) / 255f, 0, 0, 0, 0, (color & 255) / 255f, 0, 0, 0, 0, 0, 0, 0, 1, 0})); stamp(g, p, r, k, x, y, w); p.setColorFilter(null); return; }
            p.setStyle(Paint.Style.FILL); for (int i = 0; i < 2; i++) { float o = i == 0 ? h * .16f : -h * .12f; p.setColor(i == 0 ? Rock.mix(color, 0xFF000000, .35f) : color); path.reset(); path.moveTo(x - w / 2, y + o); path.lineTo(x, y + o - h * .38f); path.lineTo(x + w / 2, y + o); path.lineTo(x, y + o + h * .38f); path.close(); g.drawPath(path, p); }
        }
    }
    private final class Meter extends Draw {
        private final int n, all, color, under; Meter(int n, int all, int color, int under) { this.n = n; this.all = all; this.color = color; this.under = under; }
        private void bar(Canvas g, float x0, float x1, float y0, float y1, int c) { float k = Math.min((y1 - y0) * .6f, x1 - x0); path.reset(); path.moveTo(x0, y0); path.lineTo(x1 - k * .3f, y0); path.lineTo(x1, y0 + k * .5f); path.lineTo(x1 - k, y1); path.lineTo(x0 + k * .5f, y1); path.close(); p.setStyle(Paint.Style.FILL); p.setColor(c); g.drawPath(path, p); }
        @Override public void draw(Canvas g) { Rect b = getBounds(); bar(g, b.left, b.right, b.top, b.bottom, under); if (n > 0) bar(g, b.left, b.left + Math.max(b.height() * 1.5f, b.width() * n / (float) Math.max(1, all)), b.top, b.bottom, color); }
    }
    private final class Lever extends Draw {
        private final boolean on; private final Plate track; Lever(boolean on) { this.on = on; track = new Plate(on ? BANANA : WELL, 0, dp(6)); }
        @Override public void draw(Canvas g) { Rect b = getBounds(); track.setBounds(b); track.draw(g); float q = b.height() / 2f; p.setStyle(Paint.Style.FILL); p.setColor(on ? INK : MUTED); seven(path, on ? b.right - q - dp(1) : b.left + q + dp(1), b.exactCenterY(), q - dp(4)); g.drawPath(path, p); }
    }
    private final class Arrow extends Draw {
        private final int way, color; Arrow(int way, int color) { this.way = way; this.color = color; }
        @Override public void draw(Canvas g) { Rect b = getBounds(); float x = b.exactCenterX(), y = b.exactCenterY(), s = dp(10); p.setStyle(Paint.Style.FILL); p.setColor(color); path.reset(); path.moveTo(x - way * s * .55f, y - s); path.lineTo(x + way * s * .75f, y); path.lineTo(x - way * s * .55f, y + s); path.close(); g.drawPath(path, p); }
    }
    private final class Fruit extends Draw {
        private final int color; private final boolean full; Fruit(int color, boolean full) { this.color = color; this.full = full; }
        @Override public void draw(Canvas g) { Rect b = getBounds(); fruit(g, p, path, r, b.exactCenterX(), b.exactCenterY(), Math.min(b.width(), b.height()), color, full, dp(1.5f)); }
    }
    /** A banana: the game's own, its dotted one where it is still missing */
    private void fruit(Canvas g, Paint p, Path q, RectF r, float x, float y, float s, int color, boolean full, float line) {
        Bitmap k = art == null ? null : art.icon(full ? BananzaArt.BANANA : BananzaArt.MISSING); if (k == null) { banana(g, p, q, x, y, s, color, full, line); return; } p.setAlpha(255); if (!full) p.setColorFilter(new android.graphics.PorterDuffColorFilter(color, android.graphics.PorterDuff.Mode.MULTIPLY)); stamp(g, p, r, k, x, y, s); p.setColorFilter(null);
    }
    /** A banana in a square of side s: a crescent with its stem at the top right; hollow: its outline */
    private static void banana(Canvas g, Paint p, Path q, float x, float y, float s, int color, boolean full, float line) {
        float k = s / 24, l = x - s / 2, t = y - s / 2; q.reset();
        q.moveTo(l + 17.2f * k, t + 2.2f * k); q.lineTo(l + 20 * k, t + 1.8f * k); q.lineTo(l + 19.8f * k, t + 5.6f * k);
        q.cubicTo(l + 23.4f * k, t + 12.6f * k, l + 17.6f * k, t + 21.8f * k, l + 7 * k, t + 21.8f * k); q.cubicTo(l + 4.4f * k, t + 21.8f * k, l + 2.4f * k, t + 21 * k, l + 2 * k, t + 19.6f * k);
        q.cubicTo(l + 1.8f * k, t + 18.6f * k, l + 2.6f * k, t + 18 * k, l + 3.8f * k, t + 17.8f * k); q.cubicTo(l + 11.6f * k, t + 16.6f * k, l + 16.4f * k, t + 12 * k, l + 17.2f * k, t + 5.8f * k); q.close();
        p.setColor(color); p.setStrokeJoin(Paint.Join.ROUND); p.setStyle(full ? Paint.Style.FILL : Paint.Style.STROKE); p.setStrokeWidth(line); g.drawPath(q, p); p.setStyle(Paint.Style.FILL);
    }
    /** Every banana of a layer side by side, floor after floor: the ones you have are full */
    private final class Field extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path q = new Path(); private final RectF r = new RectF(); private final int layer, hue; private int across; private float cell;
        Field(int layer, int hue) { super(BananzaCompanionView.this.getContext()); this.layer = layer; this.hue = hue; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onMeasure(int ws, int hs) {
            int w = MeasureSpec.getSize(ws), n = world.layers.get(layer).gems.size(); across = Math.max(1, Math.min(n, (int) (w / dp(n > 60 ? 16.4f : n > 30 ? 19 : 24)))); if (n > across) across = (n + (n + across - 1) / across - 1) / ((n + across - 1) / across);
            cell = Math.min(w / (float) across, dp(26)); setMeasuredDimension(w, Math.round(cell * ((n + across - 1) / across)));
        }
        @Override protected void onDraw(Canvas g) {
            List<Integer> l = world.layers.get(layer).gems; boolean open = open(layer);
            for (int i = 0; i < l.size(); i++) { int k = l.get(i); BananzaSave.Gem m = world.gems.get(k); boolean have = got[k]; fruit(g, p, q, r, cell * (i % across + .5f), cell * (i / across + .5f), cell * .9f, have || open && track == k ? BANANA : MUTED, have, dp(1.2f)); }
        }
    }

    /** For the test: the piece that says so is tapped */
    boolean press(String says) { return press(this, says); }
    private static boolean press(View v, String says) {
        if (v.hasOnClickListeners() && (says.contentEquals(v.getContentDescription() == null ? "" : v.getContentDescription()) || v instanceof TextView && says.contentEquals(((TextView) v).getText()))) return v.performClick();
        if (v instanceof android.view.ViewGroup) for (int i = 0; i < ((android.view.ViewGroup) v).getChildCount(); i++) if (press(((android.view.ViewGroup) v).getChildAt(i), says)) return true;
        return false;
    }
}
