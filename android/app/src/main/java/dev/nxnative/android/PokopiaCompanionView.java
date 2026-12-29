// SPDX-License-Identifier: GPL-3.0-or-later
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
import android.os.SystemClock;
import android.text.TextPaint;
import android.text.TextUtils;
import android.util.LruCache;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Pokopia's companion for the second screen: who is around and the way to them, every item you have and where it lies, what your Pokedex and the other lists still miss, and the jobs under way.
 * All of it is read from the running game (pkp_companion.c, PokopiaState) and its own files (PokopiaFiles, PokopiaArt); nothing of the game or its save is changed, and no name or
 * picture of the game is in the app. It looks like the game's own menus: soft white cards with a lilac edge on watercolour, the menus' own signs and letters (PokopiaLook), a cream glow
 * on what is chosen. Without those it draws its own.
 */
final class PokopiaCompanionView extends LinearLayout {
    private static final int PANEL = 0xFFF6F6F8, WELL = 0xFFE8E5F1, LINE = 0x24584A90, TRIM = 0xFFD9CBFC, TEXT = 0xFF333333, SOFT = 0xFF565365, MUTED = 0xFF77748A, FAINT = 0xFFB4AFC8, LEAF = 0xFF7A4FD6, INK = 0xFFFFFFFF, NEW = 0xFFE35A00, SKY = 0xFF2273CC,
            DONE = 0xFF23883F, WARM = 0xFFFF8420, CREAM = 0xFFFFF4C2, GLOW = 0xFFFFD23F, INDIGO = 0xFF4E55C4, LILAC = 0xFFCFC0F8, DEX = 0xFFE5545B;
    private static final String[] TAB = {"Nearby", "Items", "Collection", "Town", "Options"}, LIST = {"Pok\u00E9dex", "Habitats", "Crafting", "Dishes"};
    private static final int NEAR = 0, ITEMS = 1, LISTS = 2, TOWN = 3, OPTIONS = 4; private static final int SECRET = -100000; private static final long NEWS_MS = 8000;

    private final String titleId; private final SharedPreferences prefs;
    // the game: its words and pictures, where everyone is, what the save knows
    private PokopiaFiles words; private PokopiaArt art; static PokopiaArt ready;   /* (ready: the test's) */ private PokopiaState.Live live; private PokopiaState.Save save; private String trouble = "";
    private final ByteBuffer nowBuf = ByteBuffer.allocateDirect(1 << 13), saveBuf = ByteBuffer.allocateDirect(1 << 18); private volatile boolean asking, saving; private long asked, saved, tried;
    private final ExecutorService load = one("pokopia"), draw = one("pokopia-art");
    private final LruCache<Integer, Bitmap> pics = new LruCache<>(400); private final Set<Integer> none = new HashSet<>(), wanted = new HashSet<>(); private int badPics;

    private final LinearLayout body, bar; private TextView fps, fpsNote; private final Tab[] tabs = new Tab[TAB.length]; private volatile PokopiaLook look = PokopiaLook.ready; private final Wash wash = new Wash(); private boolean dressed;
    private int tab, list, sort, only; private boolean everyone, all, hide, allBoxes; private String letter = "", from = "all"; private int openItem = -1, openEntry = -1, openBox = -1;
    private ScrollView scroller; private String shown = ""; private int sign; private Grid grid, card; private int part = PokopiaFiles.MAIN;
    // the radar
    private final float[] me = new float[5]; private List<PokopiaState.Blip> around = new ArrayList<>(); private PokopiaState.Blip aim; private int track = -1; private PokopiaState.Box box; private Scope scope; private long drawn, said, listed;
    private TextView tPlace, tWhat, tName, tFar, tHigh, tDo, tAll, tNobody, tWhy; private View tFace, tCard, tNone, nNear; private final TextView[] nName = new TextView[2], nFar = new TextView[2]; private final View[] nIcon = new View[2];
    private final List<String> news = new ArrayList<>(); private long newsAt; private String newsWhat = ""; private final float[] rate = new float[8]; private boolean generating;
    private final Choreographer.FrameCallback sweep = this::sweep;
    private final Runnable tick = new Runnable() { @Override public void run() { live(); postDelayed(this, 500); } }, calm = () -> { news.clear(); show(); };

    private static ExecutorService one(String n) { return Executors.newSingleThreadExecutor(q -> { Thread t = new Thread(q, n); t.setDaemon(true); t.setPriority(Thread.MIN_PRIORITY); return t; }); }

    PokopiaCompanionView(Context c, String titleId) {
        super(c); StarFoxCompanionView.fonts(c); this.titleId = titleId; prefs = Prefs.of(c);
        hide = prefs.getBoolean(key("hide"), false); tab = Math.max(NEAR, Math.min(TOWN, prefs.getInt(key("tab"), NEAR))); list = Math.max(0, Math.min(3, prefs.getInt(key("list"), 0))); only = Math.max(0, Math.min(2, prefs.getInt(key("only"), 0)));
        setOrientation(VERTICAL); setBackground(wash);
        bar = row(); bar.setBackgroundColor(PANEL); bar.setPadding(dp(4), 0, dp(12), 0); addView(bar, new LayoutParams(LayoutParams.MATCH_PARENT, dp(52))); head();
        View wave = new View(c); wave.setBackground(new Wave()); addView(wave, new LayoutParams(LayoutParams.MATCH_PARENT, dp(9)));
        body = column(); body.setPadding(dp(10), dp(2), dp(10), 0); addView(body, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); show();
    }
    /** The bar along the top: made again once the game's letters and signs are there */
    private void head() {
        if (look == null && !dressed) { dressed = true; java.io.File d = getContext().getCacheDir(); load.execute(() -> { PokopiaLook l = PokopiaLook.kept(d); if (l != null) post(() -> { if (look != null) return; look = l; head(); shown = ""; show(); }); }); }
        bar.removeAllViews();
        for (int i = 0; i < tabs.length; i++) {
            final int t = i; tabs[i] = new Tab(getContext(), i); tabs[i].setText(TAB[i]); tabs[i].setTextSize(12); tabs[i].setTypeface(num()); tabs[i].setIncludeFontPadding(false); tabs[i].setGravity(Gravity.CENTER_HORIZONTAL); tabs[i].setPadding(0, dp(35), 0, 0); tabs[i].setMaxLines(1); tabs[i].setContentDescription(TAB[i]);
            tap(tabs[i], v -> { if (t == tab) { everyone = false; openItem = openEntry = openBox = -1; allBoxes = false; letter = ""; } open(t); }, dp(14)); bar.addView(tabs[i], new LayoutParams(0, LayoutParams.MATCH_PARENT, 1));
        }
        LinearLayout f = column(); f.setGravity(Gravity.END | Gravity.CENTER_VERTICAL); f.setMinimumWidth(dp(38));
        fps = text("", 18, TEXT, caps()); fpsNote = text("", 10.5f, MUTED, num()); for (TextView t : new TextView[] {fps, fpsNote}) { t.setIncludeFontPadding(false); t.setGravity(Gravity.END); f.addView(t); }
        bar.addView(f, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT));
    }
    private void open(int t) { tab = t; if (t != OPTIONS) prefs.edit().putInt(key("tab"), t).apply(); shown = ""; show(); }
    private String key(String k) { return "pkp_" + k + "@" + titleId; }
    private boolean own() { return look != null && look.bold != null; }
    private Typeface caps() { return own() ? look.bold : StarFoxCompanionView.CAPS; }
    private Typeface num() { return own() ? look.bold : StarFoxCompanionView.NUM; }
    private Typeface body() { return own() ? look.plain : StarFoxCompanionView.BODY; }
    private Bitmap piece(String k) { PokopiaLook l = look; return l == null ? null : l.pic.get(k); }

    // ---------- The game ----------
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); removeCallbacks(tick); post(tick); if (scope != null) spin(); }
    @Override protected void onDetachedFromWindow() { removeCallbacks(tick); removeCallbacks(calm); stop(); super.onDetachedFromWindow(); }
    private void live() {
        boolean ok = Native.fps(rate), gen = ok && rate[3] == 1; fps.setText(!ok ? "" : String.valueOf(Math.round(gen ? rate[1] : rate[0]))); fpsNote.setText(!ok ? "" : gen ? "from " + Math.round(rate[0]) : "FPS");
        if (gen != generating) { generating = gen; if (tab == OPTIONS) show(); }
        if (scope == null) ask(400); long t = SystemClock.uptimeMillis();
        if (!saving && live != null && (save == null || t - saved > 2400)) {
            saving = true; saved = t; load.execute(() -> { PokopiaState.Save s = null; try { int n = Native.pkpRead(true, saveBuf); s = n > 0 ? PokopiaState.Save.of(saveBuf, n) : null; } catch (RuntimeException e) { say("the save's picture: " + e); } PokopiaState.Save k = s; post(() -> { saving = false; if (k != null) take(k); }); });
        }
        if (everyone && tab == NEAR && t - listed > 900) crowd();
        if (tab == TOWN && save != null && !save.jobs.isEmpty()) show();
    }
    /** Where everyone is, and once the game's words, on the reader's thread */
    private void ask(int every) {
        long t = SystemClock.uptimeMillis(); if (asking || t - asked < every) return; asking = true; asked = t; PokopiaFiles w = words;
        load.execute(() -> {
            PokopiaState.Live l = null; PokopiaFiles f = w; String bad = "";
            try {
                int n = Native.pkpRead(false, nowBuf); l = n > 0 ? PokopiaState.Live.of(nowBuf, n) : null;
                if (l != null && (f == null || f.language != l.language) && (tried == 0 || SystemClock.uptimeMillis() - tried > 15000)) { tried = SystemClock.uptimeMillis(); f = words(l.language); }
            } catch (IOException | RuntimeException e) { bad = String.valueOf(e.getMessage()); say("the game's lists: " + e); }
            PokopiaState.Live k = l; PokopiaFiles g = f; String b = bad;
            post(() -> { asking = false; boolean first = live == null || g != words; if (g != null && g != words) { words = g; head(); } if (!b.isEmpty()) trouble = b; if (k == null) return; PokopiaState.Live was = live; live = k; place(); stirs(was); if (first) { shown = ""; show(); } });
        });
    }
    /** Someone hides at a habitat since the last look: that is news */
    private boolean met;
    private void stirs(PokopiaState.Live was) {
        if (words == null) return; boolean here = was != null && was.area == live.area && met; List<String> a = new ArrayList<>(); met = true;   /* (those that hide already when it first looks are only noted in the log) */
        for (PokopiaState.Hiding h : live.hiding) { boolean known = false; if (here) for (PokopiaState.Hiding o : was.hiding) known |= o.who == h.who && o.spot == h.spot; if (known || h.who >= words.chara.length || words.chara[h.who].isEmpty()) continue; say("hiding: Pokemon " + h.who + " at habitat " + h.habitat + (PokopiaState.comes(h, words) ? "" : ", which is not one it comes to,") + " (the area's " + h.spot + ") at " + Math.round(h.x) + " " + Math.round(h.y) + " " + Math.round(h.z)); if (here) a.add(name(h.who)); }
        if (a.isEmpty()) return; tell("Hiding in a habitat", a); show();
    }
    private void tell(String what, List<String> a) { news.clear(); news.addAll(a); newsWhat = what; newsAt = SystemClock.elapsedRealtime(); removeCallbacks(calm); postDelayed(calm, NEWS_MS); sign = 0; if (tab == NEAR && !everyone) shown = ""; }
    private PokopiaFiles words(int language) throws IOException {
        long t = SystemClock.uptimeMillis(); PokopiaFiles f = new PokopiaFiles(Native::gameFile, language); if (art == null) art = ready; if (art == null) try (InputStreamReader r = new InputStreamReader(getContext().getAssets().open("companion/pokopia.tsv"), StandardCharsets.UTF_8)) { art = new PokopiaArt(Native::gameFile, r); } if (art != null) art.alias(f.model);
        if (look == null || look.language != language) try { PokopiaLook.ready = look = PokopiaLook.load(getContext().getCacheDir(), art, language, f.size()); } catch (Throwable e) { say("the game's look: " + e); }
        int it = 0, ch = 0, hb = 0, dx = 0; for (String s : f.item) if (!s.isEmpty()) it++; for (String s : f.chara) if (!s.isEmpty()) ch++; for (String s : f.habitat) if (!s.isEmpty()) hb++; for (int k = 1; k < 1024; k++) if (f.first[k] == k && !f.dex(k).isEmpty()) dx++;
        say("the game's words in language " + language + ": " + it + " items, " + ch + " Pokemon, " + dx + " Pokedex places, " + hb + " habitats, " + f.comes.size() + " ways to meet someone in " + (SystemClock.uptimeMillis() - t) + " ms" + (f.lacks.isEmpty() ? "" : "; without the numbers and habitats: " + f.lacks)); return f;
    }
    private static void say(String s) { Native.note("[nxlaunch] companion: " + s); }
    /** What the save knows now: what is new in it is news */
    void take(PokopiaState.Save s) {
        PokopiaState.Save was = save; save = s;
        if (was != null && words != null && s.played >= was.played && s.played - was.played < 120) {
            List<String> a = new ArrayList<>(); String what = "";
            for (int k = 1; k < 1024; k++) if (words.first[k] == k && s.dex(k, words) == PokopiaState.DONE && was.dex(k, words) != PokopiaState.DONE && !words.dex(k).isEmpty()) { a.add(words.dex(k)); what = "New in your Pok\u00E9dex"; }
            if (a.isEmpty()) for (int k = 1; k < 512; k++) if (s.habitat(k) == PokopiaState.DONE && was.habitat(k) != PokopiaState.DONE && !words.habitat[k].isEmpty()) { a.add(words.habitat[k]); what = "New habitat"; }
            if (a.isEmpty()) for (int k = 1; k < 1500; k++) if (s.recipe(k) != 0 && was.recipe(k) == 0 && words.makes[k] > 0) { a.add(words.item[words.makes[k]]); what = "New recipe"; }
            if (!a.isEmpty() && a.size() < 12) { tell(what, a); say(what + ": " + a); }
        }
        int g = tab == ITEMS ? 31 * (31 * (31 * Arrays.hashCode(s.bag) + Arrays.hashCode(s.many)) + sum(s.boxes)) + 1 : tab == LISTS ? 31 * (31 * (31 * Arrays.hashCode(s.dex) + Arrays.hashCode(s.habitat)) + Arrays.hashCode(s.recipe)) + Arrays.hashCode(s.dish) : tab == TOWN ? (int) SystemClock.uptimeMillis() | 1 : 7;
        if (was == null || g != sign) { sign = g; show(); }
    }
    private static int sum(List<PokopiaState.Box> l) { int h = l.size(); for (PokopiaState.Box b : l) h = 31 * h + 31 * Arrays.hashCode(b.item) + Arrays.hashCode(b.count) + b.number * 7 + b.type; return h; }

    // ---------- Pictures ----------
    /** An item's (above 0) or a Pokemon's (below 0) picture from the game's files: null while it is fetched, or when there is none */
    private Bitmap pic(int k) {
        Bitmap b = pics.get(k); if (b != null || k == 0 || k == SECRET || art == null || none.contains(k) || badPics > 12) return b;
        if (!(k > 0 ? art.mayHaveItem(k) : art.hasFace(-k))) { none.add(k); return null; } if (!wanted.add(k)) return null;
        draw.execute(() -> {
            Bitmap r = null; String bad = null; try { PokopiaArt.Pic p = k > 0 ? art.item(k) : art.face(-k); if (p != null) { r = Bitmap.createBitmap(p.px, p.w, p.h, Bitmap.Config.ARGB_8888); if (k < 0) r = LookCache.trim(r); } } catch (IOException | RuntimeException e) { bad = String.valueOf(e.getMessage()); }
            Bitmap q = r; String x = bad; post(() -> { wanted.remove(k); if (q == null) { none.add(k); if (x != null && badPics++ < 12) say("picture " + k + ": " + x); return; } if (pics.size() == 0) say("the first picture, " + k + ": " + q.getWidth() + " x " + q.getHeight()); pics.put(k, q); if (grid != null) grid.invalidate(); if (card != null) card.invalidate(); if (scope != null) scope.fresh(); redraw(body); });
        }); return null;
    }
    private static void redraw(View v) { if (v.getBackground() instanceof Face || v instanceof Strip) v.invalidate(); if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) redraw(((ViewGroup) v).getChildAt(i)); }
    private final RectF spot = new RectF();
    /** The picture in a square of side s about x, y; its first letter where the game's is not there */
    private void picture(Canvas c, Paint q, int k, String name, float x, float y, float s, int dim) {
        Bitmap b = pic(k); spot.set(x - s / 2, y - s / 2, x + s / 2, y + s / 2); q.setStyle(Paint.Style.FILL);
        if (b == null) { q.setColor(WELL); c.drawRoundRect(spot, s * .28f, s * .28f, q); q.setTypeface(num()); q.setTextAlign(Paint.Align.CENTER); q.setTextSize(s * .5f); q.setColor(k == SECRET ? NEW : dim < 255 ? MUTED : SOFT); c.drawText(k == SECRET ? "?" : PokopiaState.initial(name), x, y + s * .18f, q); return; }
        float w = b.getWidth(), h = b.getHeight(), f = s / Math.max(w, h); spot.set(x - w * f / 2, y - h * f / 2, x + w * f / 2, y + h * f / 2); q.setFilterBitmap(true); q.setColor(0xFFFFFFFF); q.setAlpha(dim); c.drawBitmap(b, null, spot, q); q.setAlpha(255);
    }

    // ---------- Screens ----------
    private void show() {
        String s = tab + "/" + list + "/" + part + "/" + from + "/" + letter + "/" + everyone + "/" + only; int y = s.equals(shown) && scroller != null ? scroller.getScrollY() : 0; boolean same = s.equals(shown); shown = s;
        for (int i = 0; i < tabs.length; i++) { boolean on = i == tab; tabs[i].setTextColor(on ? TEXT : MUTED); tabs[i].setSelected(on); }
        wash.of(tab == NEAR ? "green" : tab == ITEMS ? "orange" : tab == LISTS ? "pink" : "blue");
        if (same && tab == NEAR && scope != null && news.isEmpty() && body.findViewWithTag("news") == null) return;   // the radar keeps itself
        body.removeAllViews(); scroller = null; scope = null; grid = card = null; stop();
        if (tab == OPTIONS) { options(); return; } if (live == null || words == null) { waiting(); return; }
        if (!news.isEmpty() && (tab != NEAR || everyone)) body.addView(news(), below(8));
        if (tab == NEAR) { if (everyone) { people(); } else radar(); } else if (save == null) waiting(); else if (tab == ITEMS) items(); else if (tab == LISTS) collection(); else town();
        if (y > 0 && scroller != null) { ScrollView v = scroller; v.getViewTreeObserver().addOnPreDrawListener(new android.view.ViewTreeObserver.OnPreDrawListener() { @Override public boolean onPreDraw() { v.getViewTreeObserver().removeOnPreDrawListener(this); v.scrollTo(0, y); return true; } }); }
    }
    private void waiting() {
        boolean lost = live != null && words == null && !trouble.isEmpty(); LinearLayout c = column(); c.setGravity(Gravity.CENTER); View b = new View(getContext()); b.setBackground(new Sign("ball", "\u25CF")); c.addView(b, new LayoutParams(dp(76), dp(76)));
        TextView t = text(lost ? "Can't read this version" : live == null ? "Waiting for your town" : "Getting things ready", 21, TEXT, caps()); t.setGravity(Gravity.CENTER); c.addView(t, top(8));
        TextView n = text(lost ? "The companion knows Pokopia 2.0.1 and 3.0.0. Your game's files look different." : live == null ? "Load your save and this fills in by itself." : "Just a moment.", 15.5f, SOFT, body()); n.setGravity(Gravity.CENTER); c.addView(n, top(4)); body.addView(c, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
    }

    // ---------- Nearby ----------
    /** The newest places taken over: the ones shown move there smoothly */
    private void place() {
        if (words == null || live == null) return; List<PokopiaState.Blip> l = PokopiaState.around(live, save, words); if (box != null && (save == null || save.area == live.area)) { PokopiaState.Blip b = new PokopiaState.Blip(-1, box); b.x = b.tx = box.at[0]; b.y = b.ty = box.at[1]; b.z = b.tz = box.at[2]; l.add(b); }
        for (PokopiaState.Blip b : l) for (PokopiaState.Blip o : around) if (o.is(b)) { if (Math.abs(o.x - b.tx) + Math.abs(o.z - b.tz) < 4000) { b.x = o.x; b.y = o.y; b.z = o.z; } if (o == aim) aim = b; break; }
        around = l; if (me[3] == 0 && me[4] == 0) { me[0] = live.x; me[1] = live.y; me[2] = live.z; me[3] = live.wayX; me[4] = live.wayZ; }
    }
    private void radar() {
        LinearLayout r = row(); r.setGravity(Gravity.TOP); scope = new Scope(getContext()); r.addView(scope, new LayoutParams(0, LayoutParams.MATCH_PARENT, 1.3f)); LinearLayout side = column(); LayoutParams sp = new LayoutParams(0, LayoutParams.MATCH_PARENT, 1.12f); sp.leftMargin = dp(8); r.addView(side, sp);
        tPlace = text("", 13.5f, INK, num()); tPlace.setGravity(Gravity.CENTER); tPlace.setIncludeFontPadding(false); tPlace.setPadding(dp(12), dp(6), dp(12), dp(6)); tPlace.setBackground(new Plate(INDIGO, 0, dp(14))); tPlace.setMaxLines(1); tPlace.setEllipsize(TextUtils.TruncateAt.END); side.addView(tPlace);
        LinearLayout t = column(); tCard = t; t.setBackground(new Plate(PANEL, TRIM, dp(18))); t.setPadding(dp(12), dp(8), dp(12), dp(6)); LinearLayout h = row(); tFace = new View(getContext()); h.addView(tFace, new LayoutParams(dp(52), dp(52))); LinearLayout w = column(); tWhat = text("", 13.5f, MUTED, num()); tWhat.setMaxLines(1); w.addView(tWhat); tName = text("", 18.5f, TEXT, caps()); tName.setMaxLines(2); tName.setEllipsize(TextUtils.TruncateAt.END); tName.setIncludeFontPadding(false); w.addView(tName); LayoutParams wl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); wl.leftMargin = dp(9); h.addView(w, wl); t.addView(h);
        tFar = text("", 28, LEAF, caps()); tFar.setIncludeFontPadding(false); tFar.setMaxLines(1); LinearLayout fr = row(); fr.addView(tFar, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); t.addView(fr, top(3)); tHigh = text("", 15.5f, SKY, num()); tHigh.setMaxLines(1); t.addView(tHigh);
        tDo = button("Stop", false, () -> { track = -1; box = null; place(); said = 0; }); tDo.setContentDescription("Stop following"); fr.addView(tDo, new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); LayoutParams tl = new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1); tl.topMargin = dp(6); side.addView(t, tl);
        LinearLayout n = column(); tNone = n; n.setBackground(new Plate(PANEL, TRIM, dp(18))); n.setPadding(dp(14), dp(12), dp(12), dp(12)); tNobody = text(only == PokopiaState.WILD ? "Nobody's hiding" : only == PokopiaState.NEW ? "Nobody new" : "Nobody around", 20, TEXT, caps()); n.addView(tNobody); tWhy = text(only == PokopiaState.WILD ? "When the grass or anything else at a habitat shakes, you'll see who it is and where." : only == PokopiaState.NEW ? "Everyone around is in your Pok\u00E9dex already." : "Pok\u00E9mon show up here as soon as they're in the area.", 15, SOFT, body()); n.addView(tWhy, top(4)); side.addView(n, top(8)); body.addView(r, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout more = column(), near = column(); more.setPadding(0, dp(6), 0, dp(8)); if (!news.isEmpty()) more.addView(news()); near.setBackground(new Plate(PANEL, TRIM, dp(18))); more.addView(near); nNear = near;
        for (int i = 0; i < nName.length; i++) {
            LinearLayout o = row(); o.setMinimumHeight(dp(38)); o.setPadding(dp(10), 0, dp(12), 0); if (i > 0) o.setBackground(new Over()); nIcon[i] = new View(getContext()); o.addView(nIcon[i], new LayoutParams(dp(30), dp(30))); nName[i] = text("", 15.5f, TEXT, body()); nName[i].setMaxLines(1); nName[i].setEllipsize(TextUtils.TruncateAt.END); LayoutParams ml = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); ml.leftMargin = dp(9); o.addView(nName[i], ml);
            nFar[i] = text("", 14.5f, MUTED, num()); o.addView(nFar[i]); nName[i].setTag(o); tap(o, v -> { if (v.getTag() instanceof Integer) follow((Integer) v.getTag()); }, dp(14)); near.addView(o);
        }
        tAll = button("Everyone here", true, () -> { everyone = true; letter = ""; shown = ""; }); tAll.setMinHeight(0); LinearLayout low = row(); low.addView(chips(new String[] {"0", "1", "2"}, new String[] {"All", "Hiding", "New"}, String.valueOf(only), k -> { only = Integer.parseInt(k); prefs.edit().putInt(key("only"), only).apply(); track = -1; box = null; aim = null; place(); shown = ""; }), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.5f)); LayoutParams al = new LayoutParams(0, dp(40), 1); al.leftMargin = dp(8); low.addView(tAll, al); more.addView(low, top(5)); body.addView(more); said = 0; look(); spin();
    }
    private void follow(int who) { track = who; box = null; said = 0; everyone = false; if (tab != NEAR || scope == null) { tab = NEAR; shown = ""; show(); } }
    private void follow(PokopiaState.Box b) { box = b; track = -1; everyone = false; place(); open(NEAR); }
    private void spin() { stop(); Choreographer.getInstance().postFrameCallback(sweep); }
    private void stop() { Choreographer.getInstance().removeFrameCallback(sweep); }
    private void sweep(long ns) { if (scope == null || !isAttachedToWindow()) return; look(); Choreographer.getInstance().postFrameCallback(sweep); }
    private void look() {
        long t = SystemClock.uptimeMillis(); if (t - drawn < 13 && said != 0) return; ask(60); if (live == null) return; float k = (float) (1 - Math.exp(-Math.min(200, t - drawn) / 90.0)); drawn = t; float[] to = {live.x, live.y, live.z, live.wayX, live.wayZ}; if (Math.abs(to[0] - me[0]) + Math.abs(to[2] - me[2]) > 4000) k = 1;
        float moved = 0; for (int i = 0; i < 5; i++) { float s = (to[i] - me[i]) * k; me[i] += s; moved += Math.abs(s) * (i < 3 ? .01f : 30); } for (PokopiaState.Blip b : around) { float x = (b.tx - b.x) * k, y = (b.ty - b.y) * k, z = (b.tz - b.z) * k; b.x += x; b.y += y; b.z += z; moved += (Math.abs(x) + Math.abs(y) + Math.abs(z)) * .01f; }
        if (moved < .02f && t - said < 250 && said != 0 && scope.still()) return;
        float n = (float) Math.hypot(me[3], me[4]); if (n < .01f) n = 1; PokopiaState.turn(around, me[0], me[1], me[2], me[3] / n, me[4] / n, live.turned);
        PokopiaState.Blip b = null; for (PokopiaState.Blip o : around) if (o.box != null || track >= 0 && o.who == track) { b = o; break; } List<PokopiaState.Blip> in = PokopiaState.only(around, only); if (b != null && !in.contains(b)) { in = new ArrayList<>(in); in.add(b); }
        if (b == null) { for (PokopiaState.Blip o : in) if (o.fresh) { b = o; break; } if (b == null && !in.isEmpty()) b = in.get(0); if (b != null && aim != null && aim != b && aim.fresh == b.fresh && aim.box == null && in.contains(aim) && aim.far() < b.far() * 1.2f + 2) b = aim; }
        boolean other = aim == null || !aim.is(b); aim = b; scope.show(in, b); if (other || said == 0 || t - said > 250) { said = t; words(b, in); }
    }
    private static void set(TextView t, String s) { if (!s.contentEquals(t.getText())) t.setText(s); }
    private static void vis(View v, boolean on) { int k = on ? VISIBLE : GONE; if (v.getVisibility() != k) v.setVisibility(k); }
    private static void says(View v, String s) { if (v.getContentDescription() == null || !s.contentEquals(v.getContentDescription())) v.setContentDescription(s); }
    /** One the player asked not to be told the name of */
    private boolean secret(int who) { return hide && save != null && words.place[who] > 0 && save.dex(words.place[who], words) == 0; }
    private String name(int who) { return secret(who) ? "Someone new" : words.chara[who]; }
    private int look(int who) { return secret(who) ? SECRET : -who; }
    private String area() { return live.area < words.area.length && !words.area[live.area].isEmpty() ? words.area[live.area] : "Pokopia"; }
    private static String time(float day) { if (day < 0) return ""; int m = (int) (day / 60) % 1440, h = m / 60; return (h % 12 == 0 ? 12 : h % 12) + String.format(Locale.US, ":%02d ", m % 60) + (h < 12 ? "AM" : "PM"); }
    private void words(PokopiaState.Blip b, List<PokopiaState.Blip> in) {
        String c = time(live.day); set(tPlace, c.isEmpty() ? area() : area() + " \u00B7 " + c); vis(tCard, b != null); vis(tNone, b == null); int people = 0; for (PokopiaState.Blip o : in) if (o.box == null) people++; boolean wild = only == PokopiaState.WILD; int spots = save == null || save.area != live.area ? 0 : save.spots.size();
        int any = wild ? spots : people; if (tAll.getVisibility() != (any > 0 ? VISIBLE : INVISIBLE)) tAll.setVisibility(any > 0 ? VISIBLE : INVISIBLE); set(tAll, wild ? spots == 1 ? "1 habitat" : spots + " habitats" : only == PokopiaState.NEW ? "See " + people + " new" : "See all " + people); int k = 0;
        if (b != null) {
            boolean mine = b.box != null || track == b.who; String n = b.box != null ? b.box.slots >= 20 ? "Storage box" : "Container" : name(b.who);
            set(tWhat, b.habitat > 0 ? b.fresh ? "Hiding \u00B7 new" : "Hiding" : b.fresh ? "New to you" : mine ? "Following" : "Closest"); tWhat.setTextColor(b.fresh ? NEW : MUTED); set(tName, n); face(tFace, b); float d = b.far(); set(tFar, d < 2.5f ? "Right here" : PokopiaState.blocks(d));
            set(tHigh, b.up > 2.5f ? "\u25B2 " + PokopiaState.blocks(b.up) + " up" : b.up < -2.5f ? "\u25BC " + PokopiaState.blocks(-b.up) + " down" : b.habitat > 0 && b.habitat < words.habitat.length ? words.habitat[b.habitat] : ""); vis(tHigh, tHigh.length() > 0); vis(tDo, mine);
            for (PokopiaState.Blip o : in) { if (k == nName.length || !news.isEmpty()) break; if (o == b || o.box != null) continue; View r = (View) nName[k].getTag(); r.setTag(o.who); face(nIcon[k], o); set(nName[k], secret(o.who) ? "Someone new" : words.chara[o.who] + (o.habitat > 0 ? "  \u00B7  hiding" : o.fresh ? "  \u00B7  new" : "")); nName[k].setTextColor(o.fresh ? NEW : TEXT); set(nFar[k], PokopiaState.blocks(o.far())); says(r, "Follow " + name(o.who)); vis(r, true); k++; }
        }
        vis(nNear, k > 0); for (; k < nName.length; k++) vis((View) nName[k].getTag(), false);
    }
    private void face(View v, PokopiaState.Blip b) { int k = b.box != null ? 0 : look(b.who); if (!(v.getBackground() instanceof Face) || ((Face) v.getBackground()).k != k || ((Face) v.getBackground()).ring != b.fresh) v.setBackground(new Face(k, b.box != null ? "" : name(b.who), b.fresh)); }
    private void people() { LinearLayout l = column(); l.addView(head(only == PokopiaState.WILD ? "Habitats here" : only == PokopiaState.NEW ? "New to you here" : "Everyone here", "Back to the radar", () -> { everyone = false; shown = ""; })); if (live.online) l.addView(note("You're in Link Play, so some Pok\u00E9mon may only show up close by."), top(4)); grid = new Grid(getContext(), false); l.addView(grid, top(6)); scroll(l); crowd(); }
    private void crowd() {
        listed = SystemClock.uptimeMillis(); if (grid == null || live == null) return; float n = Math.max(.01f, (float) Math.hypot(live.wayX, live.wayZ)); List<PokopiaState.Blip> a = new ArrayList<>(around); PokopiaState.turn(a, live.x, live.y, live.z, live.wayX / n, live.wayZ / n, live.turned); List<Cell> c = new ArrayList<>(); if (only == PokopiaState.WILD) { homes(c, a); grid.set(c); return; }
        for (int k = 0; k < 2; k++) for (PokopiaState.Blip b : a) if (b.box == null && b.fresh == (k == 0) && (only == PokopiaState.ALL || b.fresh)) { Cell e = new Cell(look(b.who), name(b.who), (b.habitat > 0 ? "Hiding \u00B7 " : b.fresh ? "New \u00B7 " : "") + PokopiaState.blocks(b.far()), b.fresh ? NEW : MUTED); int w = b.who; e.run = () -> follow(w); c.add(e); } grid.set(c);
    }

    /** The habitats that stand here: those with someone hiding first, then the free ones and who may still come, then the homes */
    private void homes(List<Cell> c, List<PokopiaState.Blip> a) {
        if (save == null || save.area != live.area) return;
        for (int k = 0; k < 3; k++) for (PokopiaState.Spot s : save.spots) {
            int who = 0; for (PokopiaState.Hiding h : live.hiding) if (h.spot == s.number) who = h.who; if ((who > 0 ? 0 : s.lives == 0 ? 1 : 2) != k) continue; int more = k == 1 ? PokopiaState.could(s.habitat, save, words).size() : 0;
            String n = s.habitat < words.habitat.length ? words.habitat[s.habitat] : ""; Cell e = new Cell(0, n, k == 0 ? name(who) + " is hiding" : k == 1 ? more > 0 ? "Free \u00B7 " + more + " new may come" : "Free" : name(s.lives) + "'s home", k == 0 ? NEW : k == 1 ? DONE : MUTED); e.leaf = true; int w = who, h = s.habitat; e.run = w > 0 ? () -> follow(w) : () -> { everyone = false; tab = LISTS; prefs.edit().putInt(key("list"), 1).apply(); open(1, h); }; c.add(e);
        }
    }

    // ---------- Items ----------
    private void items() {
        List<PokopiaState.Pile> all = PokopiaState.piles(save); all.removeIf(p -> p.item >= words.item.length || words.item[p.item].isEmpty()); LinearLayout l = column(); int things = 0; boolean inBag = from.equals("bag"); for (PokopiaState.Pile p : all) things += inBag ? p.bag : p.all();
        l.addView(chips(new String[] {"all", "bag", "boxes"}, new String[] {"Everything", "Bag", "Boxes"}, from, k -> { from = k; letter = ""; openItem = openBox = -1; allBoxes = false; })); boolean boxes = from.equals("boxes");
        if (boxes) { boxes(l); scroll(l); return; }
        List<PokopiaState.Pile> s = new ArrayList<>(); List<String> names = new ArrayList<>(); for (PokopiaState.Pile p : all) if (!from.equals("bag") || p.bag > 0) { s.add(p); names.add(words.item[p.item]); }
        if (s.isEmpty()) { l.addView(note(from.equals("bag") ? "Your bag is empty." : "Nothing here yet."), top(14)); scroll(l); return; }
        l.addView(letters(PokopiaState.initials(names)), top(7)); java.text.Collator abc = java.text.Collator.getInstance(); if (sort == 0) s.sort((a, b) -> abc.compare(words.item[a.item], words.item[b.item])); else s.sort((a, b) -> Integer.compare(inBag ? b.bag : b.all(), inBag ? a.bag : a.all()));
        for (PokopiaState.Pile p : all) if (p.item == openItem) l.addView(pile(p), top(7));
        LinearLayout t = row(); int shownNow = 0; for (PokopiaState.Pile p : s) if (letter.isEmpty() || letter.equals(PokopiaState.initial(words.item[p.item]))) shownNow++; t.addView(title(!letter.isEmpty() ? shownNow + " starting with " + letter : inBag ? save.used() + (save.used() == 1 ? " slot used" : " slots used") : s.size() + " kinds, " + String.format(Locale.US, "%,d", things) + " in all"), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); t.addView(button(sort == 0 ? "A to Z" : "Most first", false, () -> { sort = 1 - sort; shown = ""; }), new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); l.addView(t, top(6));
        List<Cell> c = new ArrayList<>(); for (PokopiaState.Pile p : s) { String n = words.item[p.item]; if (!letter.isEmpty() && !letter.equals(PokopiaState.initial(n))) continue; Cell e = new Cell(p.item, n, inBag || p.boxed == 0 ? "Bag" : p.bag == 0 ? p.in.size() == 1 ? "In a box" : "In " + p.in.size() + " boxes" : "Bag and boxes", MUTED); e.count = inBag ? p.bag : p.all(); e.on = p.item == openItem; e.run = () -> { openItem = openItem == p.item ? -1 : p.item; allBoxes = false; if (openItem >= 0 && scroller != null) scroller.smoothScrollTo(0, 0); show(); }; c.add(e); }
        grid = new Grid(getContext(), false); grid.set(c); l.addView(grid, top(4)); scroll(l);
    }
    private static float away(PokopiaState.Box b, PokopiaState.Live l) { float x = b.at[0] - l.x, y = b.at[1] - l.y, z = b.at[2] - l.z; return (float) Math.sqrt(x * x + y * y + z * z) / PokopiaState.BLOCK; }
    /** One item: how many, and the way to each box that holds it */
    private View pile(PokopiaState.Pile p) {
        LinearLayout c = column(); c.setBackground(new Plate(PANEL, GLOW, dp(18))); c.setPadding(dp(12), dp(9), dp(10), dp(9)); LinearLayout h = row(); View v = new View(getContext()); v.setBackground(new Face(p.item, words.item[p.item], false)); h.addView(v, new LayoutParams(dp(46), dp(46))); LinearLayout w = column(); w.addView(text(words.item[p.item], 18, TEXT, caps()));
        w.addView(text(p.bag > 0 ? p.bag + " in your bag" + (p.stacks > 1 ? ", " + p.stacks + " stacks" : "") : "None in your bag", 14.5f, SOFT, num())); LayoutParams wl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); wl.leftMargin = dp(10); h.addView(w, wl); h.addView(text(String.format(Locale.US, "%,d", p.all()), 24, LEAF, caps())); c.addView(h);
        List<Integer> o = new ArrayList<>(); for (int i = 0; i < p.in.size(); i++) o.add(i); o.sort((a, b) -> Float.compare(away(p.in.get(a), live), away(p.in.get(b), live)));
        int limit = allBoxes ? o.size() : Math.min(o.size(), 4);
        for (int k = 0; k < limit; k++) { PokopiaState.Box b = p.in.get(o.get(k)); LinearLayout r = row(); r.setMinimumHeight(dp(42)); r.addView(text(p.each.get(o.get(k)) + " in a box", 15.5f, TEXT, body()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); TextView f = text(PokopiaState.blocks(away(b, live)), 14.5f, MUTED, num()); r.addView(f); TextView g = button("Show me", true, () -> follow(b)); LayoutParams gl = new LayoutParams(LayoutParams.WRAP_CONTENT, dp(34)); gl.leftMargin = dp(10); r.addView(g, gl); c.addView(r, top(k == 0 ? 5 : 1)); }
        if (o.size() > 4) { TextView more = button(allBoxes ? "Show fewer" : "Show all " + o.size() + " boxes", false, () -> { allBoxes = !allBoxes; show(); }); c.addView(more, top(4)); } return c;
    }
    private void boxes(LinearLayout l) {
        List<PokopiaState.Box> s = new ArrayList<>(save.boxes); if (s.isEmpty()) { l.addView(note("No boxes with anything in them in this area."), top(14)); return; } s.sort((a, b) -> Float.compare(away(a, live), away(b, live))); l.addView(title("Closest first"), top(9));
        for (PokopiaState.Box b : s) {
            boolean open = openBox == b.number;
            LinearLayout c = column(); c.setBackground(new Plate(PANEL, open ? GLOW : TRIM, dp(18))); c.setPadding(dp(12), dp(8), dp(12), dp(9)); LinearLayout h = row(); LinearLayout w = column(); w.addView(text(PokopiaState.blocks(away(b, live)) + " away", 16.5f, TEXT, num())); boolean full = b.item.length >= b.slots; w.addView(text(full ? "Full" : b.item.length + " of " + b.slots + " slots used", 14, full ? NEW : MUTED, num())); h.addView(w, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
            TextView exp = button(open ? "Hide" : "Show all", false, () -> { openBox = open ? -1 : b.number; show(); }); LayoutParams el = new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36)); el.rightMargin = dp(7); h.addView(exp, el);
            h.addView(button("Show me", true, () -> follow(b)), new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); c.addView(h);
            if (!open) {
                Strip st = new Strip(getContext(), b); tap(st, v -> { openBox = b.number; show(); }, dp(10)); c.addView(st, top(6));
            } else {
                java.util.Map<Integer, int[]> m = new java.util.LinkedHashMap<>();
                for (int i = 0; i < b.item.length; i++) { int[] o = m.get(b.item[i]); if (o == null) m.put(b.item[i], new int[] {b.item[i], b.count[i], 1}); else { o[1] += b.count[i]; o[2]++; } }
                List<Cell> cells = new ArrayList<>();
                for (int[] o : m.values()) {
                    int id = o[0]; String nm = id < words.item.length && !words.item[id].isEmpty() ? words.item[id] : "Item #" + id;
                    Cell e = new Cell(id, nm, o[2] == 1 ? "1 stack" : o[2] + " stacks", MUTED); e.count = o[1];
                    e.run = () -> { from = "all"; openItem = id; openBox = -1; allBoxes = false; letter = ""; if (scroller != null) scroller.smoothScrollTo(0, 0); show(); };
                    cells.add(e);
                }
                Grid g = new Grid(getContext(), true); g.set(cells); card = g; c.addView(g, top(6));
            }
            l.addView(c, top(7));
        }
    }

    // ---------- Collection ----------
    private int size(int k) { return k == 0 ? 1024 : k == 1 ? 512 : k == 2 ? 1500 : 101; }
    private String name(int k, int i) { return k == 0 ? words.dex(i) : k == 1 ? words.habitat[i] : words.item[k == 2 ? words.makes[i] : words.dish[i]]; }
    private int state(int k, int i) { return k == 0 ? save.dex(i, words) : k == 1 ? save.habitat(i) : k == 2 ? save.recipe(i) : (save.dish[i] & 1) != 0 ? PokopiaState.DONE : 0; }
    private int look(int k, int i) { return k == 0 ? -words.who[i] : k == 1 ? 0 : k == 2 ? words.makes[i] : words.dish[i]; }
    private static String word(int k, int st) { return k == 0 ? st == 2 ? "Registered" : st == 1 ? "Seen" : "Not met yet" : k == 1 ? st == 2 ? "Built" : st == 1 ? "Found, not built" : "Not found yet" : st == 2 ? k == 2 ? "Learned" : "Cooked" : k == 2 ? "Not learned yet" : "Not cooked yet"; }
    /** Whether the game's own list shows it: it has a number there, or the player has it already */
    private boolean listed(int k, int i, int st) { return k == 0 ? words.first[i] == i && (words.kind[i] == part || st > 0 && part == PokopiaFiles.EVENT && (words.kind[i] < 1 || words.kind[i] > 3)) : k != 1 || words.comes.isEmpty() || words.order[i] > 0 || st > 0; }
    /** A list's entries, each thing once (a dish has a recipe for each way to make it), in the game's order */
    private List<int[]> entries(int k) {
        List<int[]> r = new ArrayList<>(); java.util.Map<Integer, int[]> once = new java.util.HashMap<>();
        for (int i = 1; i < size(k); i++) { if (name(k, i).isEmpty()) continue; int st = state(k, i); if (!listed(k, i, st)) continue; if (k >= 2) { int[] o = once.get(look(k, i)); if (o != null) { o[1] = Math.max(o[1], st); continue; } } int[] e = {i, st}; r.add(e); if (k >= 2) once.put(look(k, i), e); }
        if (k == 0) r.sort(java.util.Comparator.comparingInt(x -> words.number[x[0]])); else if (k == 1) r.sort(java.util.Comparator.comparingInt(x -> words.order[x[0]] == 0 ? 9999 : words.order[x[0]])); return r;
    }
    /** Who a habitat brings that the Pokedex does not have yet */
    private int fresh(int h) { Set<Integer> f = new HashSet<>(); for (int[] c : words.comes) if (c[1] == h && save.dex(c[0], words) != 2) f.add(words.first[c[0]]); return f.size(); }
    private static final String[] PART = {"", "Main list", "Events", "Bubbly Basin"};
    private void collection() {
        LinearLayout l = column(); String[] id = {"0", "1", "2", "3"}; l.addView(chips(id, LIST, String.valueOf(list), k -> { list = Integer.parseInt(k); prefs.edit().putInt(key("list"), list).apply(); letter = ""; openEntry = -1; part = PokopiaFiles.MAIN; }));
        List<int[]> e = entries(list); int done = 0, seen = 0; for (int[] x : e) { if (x[1] == 2) done++; else if (x[1] == 1) seen++; }
        for (int[] x : e) if (x[0] == openEntry) l.addView(entry(x[0], x[1]), top(7));
        LinearLayout p = column(); p.setBackground(new Plate(PANEL, list == 0 ? 0 : TRIM, dp(list == 0 ? 12 : 18))); p.setPadding(dp(14), dp(7), dp(14), dp(11)); LinearLayout h = row(); h.setBaselineAligned(true); h.addView(text(String.valueOf(done), 28, list == 0 ? DEX : LEAF, caps())); TextView of = text(" of " + e.size() + " " + new String[] {"registered", "built", "learned", "cooked"}[list], 16, SOFT, num()); h.addView(of, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); if (seen > 0) h.addView(text(seen + (list == 0 ? " seen" : " found"), 15, SKY, num())); p.addView(h);
        View bar = new View(getContext()); bar.setBackground(new Meter(done, seen, e.size())); LayoutParams bl = top(4); bl.height = dp(9); p.addView(bar, bl);
        if (list == 0) { LinearLayout red = column(); red.setBackground(new Cover()); red.setPadding(dp(9), dp(35), dp(9), dp(9)); red.addView(p); l.addView(red, top(7)); }
        else { LinearLayout o = row(); o.setBackground(new Plate(PANEL, TRIM, dp(18))); o.setPadding(dp(12), 0, 0, 0); View v = new View(getContext()); v.setBackground(new Sign(new String[] {"dex", "habitat", "craft", "dish"}[list], "")); o.addView(v, new LayoutParams(dp(42), dp(42))); p.setBackground(null); p.setPadding(dp(11), dp(7), dp(14), dp(11)); o.addView(p, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); l.addView(o, top(7)); }
        LinearLayout t = row(); int left = e.size() - done; t.addView(title(all ? "All of them" : left == 0 ? "All done!" : left + " to go"), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        if (list == 0 && !words.comes.isEmpty()) { TextView w = button(PART[part] + " \u25B8", false, () -> { part = part == PokopiaFiles.MAIN ? PokopiaFiles.BASIN : part == PokopiaFiles.BASIN ? PokopiaFiles.EVENT : PokopiaFiles.MAIN; letter = ""; openEntry = -1; shown = ""; }); w.setContentDescription(PART[part] + ". Tap for the next list"); LayoutParams wl = new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36)); wl.rightMargin = dp(7); t.addView(w, wl); }
        t.addView(button(all ? "Only missing" : "Show all", false, () -> { all = !all; letter = ""; openEntry = -1; shown = ""; }), new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); l.addView(t, top(7));
        List<int[]> s = new ArrayList<>(); List<String> names = new ArrayList<>(); for (int[] x : e) if (all || x[1] != 2) { s.add(x); if (!(hide && x[1] == 0)) names.add(name(list, x[0])); } if (names.size() > 24) l.addView(letters(PokopiaState.initials(names)), top(6)); Set<Integer> here = new HashSet<>(); for (PokopiaState.Blip b : around) if (b.box == null) here.add(words.first[words.place[b.who]]);
        java.util.Map<Integer, Integer> brings = new java.util.HashMap<>(); if (list == 1) for (int[] x : s) brings.put(x[0], fresh(x[0]));
        if (list == 0) s.sort((a, b) -> Boolean.compare(b[1] != 2 && here.contains(b[0]), a[1] != 2 && here.contains(a[0]))); else if (list == 1 && !all) s.sort((a, b) -> b[1] != a[1] ? b[1] - a[1] : brings.get(b[0]) - brings.get(a[0]));   // what is found already first, then what brings the most new ones
        List<Cell> c = new ArrayList<>(); for (int[] x : s) { boolean dark = hide && x[1] == 0; String n = dark ? "???" : name(list, x[0]); if (!letter.isEmpty() && (dark || !letter.equals(PokopiaState.initial(n)))) continue; boolean near = list == 0 && here.contains(x[0]) && x[1] != 2; int b = list == 1 ? brings.get(x[0]) : 0; String no = list == 0 && !words.comes.isEmpty() ? String.format(Locale.US, "%03d \u00B7 ", words.number[x[0]]) : "";
            Cell o = new Cell(dark ? 0 : look(list, x[0]), n, near ? "Here right now" : b > 0 ? "Brings " + b + " new" + (x[1] == 1 ? " \u00B7 found" : x[1] == 2 ? " \u00B7 built" : "") : no + word(list, x[1]), near || b > 0 ? NEW : x[1] == 2 ? DONE : x[1] == 1 ? SKY : MUTED); o.dim = x[1] == 2 ? 255 : x[1] == 1 ? 190 : 105; o.leaf = list == 1; o.on = x[0] == openEntry; int k = x[0]; if (!dark) o.run = () -> open(list, openEntry == k ? -1 : k); c.add(o); }
        grid = new Grid(getContext(), false); grid.set(c); l.addView(grid, top(5)); scroll(l);
    }
    /** An entry of a list opened, whichever list is shown */
    private void open(int k, int i) { list = k; openEntry = i; if (k == 0 && i > 0) { openEntry = words.first[i]; int d = words.kind[openEntry]; part = d == PokopiaFiles.MAIN || d == PokopiaFiles.BASIN ? d : PokopiaFiles.EVENT; } if (i > 0 && scroller != null) scroller.scrollTo(0, 0); show(); }
    private View entry(int i, int st) {
        String n = name(list, i); LinearLayout o = column(), c = row(); o.setBackground(new Plate(PANEL, GLOW, dp(18))); o.setPadding(dp(12), dp(9), dp(10), dp(9)); o.addView(c); View v = new View(getContext()); v.setBackground(list == 1 ? new Tuft(st) : new Face(look(list, i), n, false)); c.addView(v, new LayoutParams(dp(54), dp(54))); LinearLayout w = column(); LayoutParams wl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); wl.leftMargin = dp(11); c.addView(w, wl); w.addView(text(n, 18.5f, TEXT, caps())); w.addView(text((list == 0 && !words.comes.isEmpty() ? String.format(Locale.US, "No. %03d \u00B7 ", words.number[i]) : "") + word(list, st), 14.5f, st == 2 ? DONE : st == 1 ? SKY : MUTED, num()));
        TextView close = button("Close", false, () -> openEntry = -1); List<Cell> cells = new ArrayList<>();
        if (list == 0) {
            PokopiaState.Blip b = null; for (PokopiaState.Blip x : around) if (x.box == null && words.first[words.place[x.who]] == i) { b = x; break; }
            String at = ""; for (int f : words.forms[i]) { int who = words.who[f], home = save.home[who]; if (who > 0 && save.kind[who] > 0 && home > 0 && home < words.area.length) at = words.area[home]; }
            if (b != null) w.addView(text((b.habitat > 0 ? "Hiding here, " : "Here now, ") + PokopiaState.blocks(Math.sqrt(Math.pow(b.tx - live.x, 2) + Math.pow(b.ty - live.y, 2) + Math.pow(b.tz - live.z, 2)) / PokopiaState.BLOCK) + " away", 14.5f, NEW, body())); else if (!at.isEmpty()) w.addView(text("Lives in " + at, 14.5f, SOFT, body()));
            if (b != null) { int f = b.who; c.addView(button("Show me", true, () -> follow(f)), new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); } else c.addView(close, new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36)));
            java.util.Map<Integer, Integer> h = new java.util.LinkedHashMap<>(); for (int[] x : words.comes) if (words.first[x[0]] == i) h.merge(x[1], x[2], Math::max); List<Integer> k = new ArrayList<>(h.keySet()); k.sort((x, y) -> h.get(y) - h.get(x));
            if (!words.comes.isEmpty()) o.addView(text(k.isEmpty() ? "Doesn't come to a habitat. You meet this one another way." : k.size() == 1 ? "Build this habitat to meet it:" : "Build one of these habitats to meet it:", 14.5f, SOFT, body()), top(6));
            for (int x : k) { int s = save.habitat(x); boolean dark = hide && s == 0; Cell e = new Cell(0, dark ? "Not found yet" : words.habitat[x], PokopiaFiles.often(h.get(x)) + (s == 2 ? " \u00B7 built" : s == 1 ? " \u00B7 found" : ""), s == 2 ? DONE : s == 1 ? SKY : MUTED); e.leaf = true; e.dim = s == 2 ? 255 : s == 1 ? 190 : 105; if (!dark) e.run = () -> open(1, x); cells.add(e); }
        } else if (list == 1) {
            c.addView(close, new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); if (!words.says[i].isEmpty()) o.addView(text(words.says[i], 14.5f, SOFT, body()), top(6)); java.util.Map<Integer, Integer> h = new java.util.LinkedHashMap<>(); for (int[] x : words.comes) if (x[1] == i) h.merge(words.first[x[0]], x[2], Math::max); List<Integer> k = new ArrayList<>(h.keySet()); k.sort((x, y) -> h.get(y) - h.get(x));
            for (int x : k) { int s = save.dex(x, words); boolean dark = hide && s == 0; Cell e = new Cell(dark ? 0 : -words.who[x], dark ? "???" : words.dex(x), PokopiaFiles.often(h.get(x)) + (s == 2 ? " \u00B7 registered" : " \u00B7 new"), s == 2 ? DONE : NEW); if (!dark) e.run = () -> open(0, x); cells.add(e); }
        } else { c.addView(close, new LayoutParams(LayoutParams.WRAP_CONTENT, dp(36))); int it = look(list, i), have = 0; for (PokopiaState.Pile p : PokopiaState.piles(save)) if (p.item == it) have = p.all(); w.addView(text(have > 0 ? "You have " + have : "You don't have any", 14.5f, SOFT, body())); }
        card = null; if (!cells.isEmpty()) { card = new Grid(getContext(), true); card.set(cells); o.addView(card, top(6)); } return o;
    }

    // ---------- Town ----------
    private void town() {
        List<PokopiaState.Job> jobs = new ArrayList<>(save.jobs); jobs.removeIf(j -> words.makes[j.recipe] == 0); LinearLayout l = column(), a = row(); a.setBackground(new Plate(PANEL, TRIM, dp(18))); a.setPadding(dp(14), dp(8), dp(14), dp(9)); a.addView(figure("coin", "Life Coins", String.format(Locale.US, "%,d", save.coins), LEAF), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); int people = 0; for (PokopiaState.Blip b : around) if (b.box == null && b.habitat == 0) people++; a.addView(figure("ball", "Pok\u00E9mon here", String.valueOf(people), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); int known = 0; for (int k = 1; k < 1024; k++) if (words.first[k] == k && !words.dex(k).isEmpty() && save.dex(k, words) == 2) known++; a.addView(figure("dex", "Registered", String.valueOf(known), TEXT), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); l.addView(a);
        if (save.claim > 0) { LinearLayout g = column(); g.setBackground(new Plate(WARM, 0, dp(18))); g.setPadding(dp(14), dp(8), dp(14), dp(9)); g.addView(text(save.claim == 1 ? "A reward is waiting" : save.claim + " rewards are waiting", 18, INK, caps())); g.addView(text("Pick " + (save.claim == 1 ? "it" : "them") + " up at the PC.", 14.5f, INK, num())); l.addView(g, top(8)); }
        l.addView(title(jobs.isEmpty() ? "Jobs" : jobs.size() == 1 ? "1 job" : jobs.size() + " jobs"), top(11)); if (jobs.isEmpty()) l.addView(note("Nobody is making anything right now. When a Pok\u00E9mon works on something for you, you can see here when it's done."), top(6)); long since = SystemClock.uptimeMillis() - saved;
        LinearLayout p = column(); p.setBackground(new Plate(PANEL, TRIM, dp(18))); boolean first = true;
        for (PokopiaState.Job j : jobs) {
            int it = words.makes[j.recipe]; LinearLayout r = row(); r.setPadding(dp(12), dp(6), dp(12), dp(6)); if (!first) r.setBackground(new Over()); first = false; View v = new View(getContext()); v.setBackground(new Face(it, words.item[it], false)); r.addView(v, new LayoutParams(dp(42), dp(42))); LinearLayout w = column(); LayoutParams wl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); wl.leftMargin = dp(10); r.addView(w, wl); w.addView(text(words.item[it] + " \u00D7" + j.wanted, 16, TEXT, num())); String who = words.chara[j.who]; w.addView(text((who.isEmpty() ? "" : who + " \u00B7 ") + (j.done ? "all done" : j.made + " of " + j.wanted + " made"), 14, SOFT, body()));
            int k = j.ready(); r.addView(text(j.done ? "Pick up" : k > 0 ? k + " ready" : j.left > 0 ? PokopiaState.clock(Math.max(0, j.left - since / 1000.0)) : "", 16, j.done || k > 0 ? DONE : SKY, num())); p.addView(r);
        }
        if (!first) l.addView(p, top(6)); scroll(l);
    }

    private void options() {
        LinearLayout l = column(); l.addView(flip("Hide what I haven't found", hide ? "Names and pictures of things you haven't met stay hidden." : "Everything is shown by name. Turn this on to keep surprises.", hide, () -> { hide = !hide; prefs.edit().putBoolean(key("hide"), hide).apply(); }));
        if (BuildConfig.NX_LSFG) { boolean on = Lsfg.on(getContext(), titleId); l.addView(flip("Frame generation", !on ? "Adds in-between frames for smoother motion. Controls feel a touch slower." : generating ? "On, and adding frames now." : "On. It steps back when the game needs all of the GPU.", on, () -> { prefs.edit().putBoolean(OwnSetting.key("lsfg", titleId), !Lsfg.on(getContext(), titleId)).commit(); Lsfg.push(getContext(), titleId); }), top(8)); }
        LinearLayout a = column(); a.setBackground(new Plate(PANEL, TRIM, dp(18))); a.setPadding(dp(14), dp(10), dp(14), dp(12)); a.addView(text("How this screen works", 16.5f, TEXT, num()));
        a.addView(text("Nearby points to Pok\u00E9mon you don't have yet, then to the closest one. Up is the way you're looking. Tap anyone to follow them. Hiding shows who is behind the shaking grass, and which habitats still have room. In Items, tap something to see which box it's in and get the way there. In Collection, tap a Pok\u00E9mon to see which habitats bring it, or a habitat to see who comes. Everything updates while you play, and nothing in your game is changed.", 15, SOFT, body()), top(2)); l.addView(a, top(8)); scroll(l);
    }

    // ---------- Pieces ----------
    private interface Pick { void of(String k); }
    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private float sp(float v) { return android.util.TypedValue.applyDimension(android.util.TypedValue.COMPLEX_UNIT_SP, v, getResources().getDisplayMetrics()); }
    private LinearLayout row() { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); l.setBaselineAligned(false); return l; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(getContext()); l.setOrientation(VERTICAL); return l; }
    private void scroll(LinearLayout l) {
        ScrollView v = new ScrollView(getContext()); v.setVerticalFadingEdgeEnabled(true); v.setFadingEdgeLength(dp(16)); v.setVerticalScrollBarEnabled(false); l.setPadding(0, 0, 0, dp(12)); v.addView(l); body.addView(v, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); scroller = v; Grid g = grid; if (g != null) v.setOnScrollChangeListener((a, x, y, ox, oy) -> g.invalidate());
    }
    private LayoutParams top(int m) { LayoutParams p = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); p.topMargin = dp(m); return p; }
    private LayoutParams below(int m) { LayoutParams p = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); p.bottomMargin = dp(m); return p; }
    private TextView text(CharSequence s, float sp, int color, Typeface f) { TextView t = new TextView(getContext()); t.setText(s); t.setTextSize(sp); t.setTextColor(color); t.setTypeface(f); return t; }
    private TextView title(String s) { TextView t = text(s, 15.5f, TEXT, num()); t.setIncludeFontPadding(false); t.setPadding(dp(4), 0, 0, 0); return t; }
    private TextView note(String s) { TextView t = text(s, 15.5f, SOFT, body()); t.setGravity(Gravity.CENTER); t.setPadding(dp(18), dp(8), dp(18), dp(8)); return t; }
    private void tap(View v, OnClickListener l, int round) { v.setOnClickListener(l); v.setForeground(new RippleDrawable(ColorStateList.valueOf(0x2A6A50C0), null, new Plate(0xFFFFFFFF, 0, round))); }
    private TextView button(String s, boolean loud, Runnable run) { TextView t = text(s, 14.5f, loud ? INK : TEXT, num()); t.setGravity(Gravity.CENTER); t.setMaxLines(1); t.setPadding(dp(13), 0, dp(13), 0); t.setMinHeight(dp(34)); t.setBackground(new Pill(loud ? WARM : 0xFFFAFAFB, loud ? 0xFFF56E0A : 0xFFECEBF2)); tap(t, v -> { run.run(); show(); }, dp(20)); return t; }
    private View head(String s, String back, Runnable run) { LinearLayout r = row(); r.addView(text(s, 20, TEXT, caps()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(button(back, false, run), new LayoutParams(LayoutParams.WRAP_CONTENT, dp(38))); return r; }
    private View figure(String sign, String name, String value, int color) { LinearLayout r = row(); if (piece(sign) != null) { View v = new View(getContext()); v.setBackground(new Sign(sign, "")); LayoutParams vl = new LayoutParams(dp(34), dp(34)); vl.rightMargin = dp(7); r.addView(v, vl); } LinearLayout c = column(); TextView a = text(name, 13, MUTED, num()), b = text(value, 21, color, caps()); a.setIncludeFontPadding(false); b.setIncludeFontPadding(false); b.setMaxLines(1); a.setMaxLines(1); c.addView(a); c.addView(b, top(3)); r.addView(c); return r; }
    private View chips(String[] id, String[] name, String on, Pick p) {
        LinearLayout r = row(); r.setBackground(new Plate(LILAC, 0, dp(21))); r.setPadding(dp(3), dp(3), dp(3), dp(3));
        for (int i = 0; i < id.length; i++) { String k = id[i]; boolean y = k.equals(on); TextView t = text(name[i], 15.5f, y ? TEXT : 0xFF4A3F78, num()); t.setGravity(Gravity.CENTER); t.setMaxLines(1); t.setSelected(y); if (y) t.setBackground(new Pill(CREAM, 0xFFFFFDF3)); tap(t, v -> { p.of(k); show(); }, dp(19)); r.addView(t, new LayoutParams(0, dp(38), 1)); } return r;
    }
    /** The first letters to jump by, a tap on the chosen one shows all again */
    private View letters(List<String> l) {
        HorizontalScrollView h = new HorizontalScrollView(getContext()); h.setHorizontalScrollBarEnabled(false); h.setHorizontalFadingEdgeEnabled(true); h.setFadingEdgeLength(dp(20)); LinearLayout r = row(); View[] at = new View[1];
        for (String s : l) { boolean y = s.equals(letter); TextView t = text(s, 16.5f, TEXT, num()); t.setGravity(Gravity.CENTER); t.setBackground(new Plate(y ? CREAM : PANEL, y ? GLOW : TRIM, dp(12))); t.setContentDescription("Letter " + s + (y ? ", chosen" : "")); tap(t, v -> { letter = y ? "" : s; openItem = openEntry = -1; show(); }, dp(12)); LayoutParams p = new LayoutParams(dp(38), dp(38)); p.rightMargin = dp(5); r.addView(t, p); if (y) at[0] = t; }
        h.addView(r); if (at[0] != null) h.post(() -> h.scrollTo(Math.max(0, at[0].getLeft() - h.getWidth() / 2), 0)); return h;
    }
    private View news() {
        LinearLayout r = row(); r.setTag("news"); r.setBackground(new Plate(0xFFFFF0A8, WARM, dp(18))); r.setPadding(dp(12), dp(7), dp(14), dp(7)); View b = new View(getContext()); b.setBackground(new Sign(newsWhat.startsWith("Hiding") ? "grass" : newsWhat.contains("habitat") ? "habitat" : newsWhat.contains("recipe") ? "craft" : "ball", "!")); r.addView(b, new LayoutParams(dp(36), dp(36))); LinearLayout c = column(); TextView a = text(newsWhat, 13.5f, NEW, num()); a.setIncludeFontPadding(false); c.addView(a); TextView t = text(TextUtils.join(", ", news), 18.5f, TEXT, caps()); t.setIncludeFontPadding(false); t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); c.addView(t, top(2)); LayoutParams cl = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cl.leftMargin = dp(10); r.addView(c, cl);
        if (SystemClock.elapsedRealtime() - newsAt < 200) { r.setScaleX(.94f); r.setScaleY(.94f); r.animate().scaleX(1).scaleY(1).setDuration(260).setInterpolator(new android.view.animation.OvershootInterpolator(2.5f)).start(); } return r;
    }
    private View flip(String name, String says, boolean on, Runnable run) {
        LinearLayout r = row(); r.setBackground(new Plate(PANEL, TRIM, dp(18))); r.setPadding(dp(14), dp(10), dp(14), dp(12)); LinearLayout c = column(); c.addView(text(name, 16.5f, TEXT, num())); c.addView(text(says, 14.5f, SOFT, body()), top(2)); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        View s = new View(getContext()); s.setBackground(new Lever(on)); LayoutParams lp = new LayoutParams(dp(48), dp(28)); lp.leftMargin = dp(12); r.addView(s, lp); r.setContentDescription(name + ", " + (on ? "on" : "off")); tap(r, v -> { run.run(); show(); }, dp(14)); return r;
    }

    private abstract static class Draw extends Drawable { final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); final Path path = new Path(); final RectF r = new RectF(); @Override public void setAlpha(int a) { } @Override public void setColorFilter(ColorFilter f) { } @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; } }
    /** A card: soft, on a faint shadow; line: its edge */
    private final class Plate extends Draw {
        private final int fill, line; private final float round; Plate(int fill, int line, float round) { this.fill = fill; this.line = line; this.round = round; }
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); r.set(b); float q = Math.min(round, Math.min(r.width(), r.height()) / 2); p.setStyle(Paint.Style.FILL); if (fill == PANEL) { p.setColor(0x1E4A3A80); r.offset(0, dp(1.6f)); g.drawRoundRect(r, q, q, p); r.set(b); } p.setColor(fill); g.drawRoundRect(r, q, q, p);
            if (line != 0) { float o = dp(1.6f); r.inset(o / 2, o / 2); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(o); p.setColor(line); g.drawRoundRect(r, q - o / 2, q - o / 2, p); }
        }
    }
    /** A button of the game's: a pill with a light rim, a little lighter above */
    private final class Pill extends Draw {
        private final int up, down; Pill(int up, int down) { this.up = up; this.down = down; }
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); r.set(b.left, b.top, b.right, b.bottom - dp(1.5f)); float q = Math.min(r.height() / 2, dp(19)); p.setStyle(Paint.Style.FILL); p.setShader(null); p.setColor(0x334A3A80); r.offset(0, dp(1.5f)); g.drawRoundRect(r, q, q, p); r.offset(0, -dp(1.5f)); p.setColor(0xFFFFFFFF); g.drawRoundRect(r, q, q, p); float o = dp(1.6f); r.inset(o, o);
            p.setShader(new android.graphics.LinearGradient(0, r.top, 0, r.bottom, up, down, android.graphics.Shader.TileMode.CLAMP)); g.drawRoundRect(r, q - o, q - o, p); p.setShader(null);
        }
    }
    /** The watercolour behind the menus, a colour for each tab; flat without the game's */
    private final class Wash extends Draw {
        private String of = "green"; void of(String k) { if (!k.equals(of)) { of = k; invalidateSelf(); } else if (piece(k) != null) invalidateSelf(); }
        @Override public void draw(Canvas g) { Rect b = getBounds(); p.setColor(of.equals("green") ? 0xFFCDEBA6 : of.equals("orange") ? 0xFFF2D09C : of.equals("pink") ? 0xFFF1B3BE : 0xFFB5DDF0); g.drawRect(b, p); Bitmap k = piece(of); if (k == null) return; p.setFilterBitmap(true); p.setColor(0xFFFFFFFF); g.drawBitmap(k, null, b, p); }
    }
    /** The bar's lower edge: a slow wave */
    private final class Wave extends Draw {
        @Override public void draw(Canvas g) { Rect b = getBounds(); float w = b.width(), h = b.height(); for (int k = 0; k < 2; k++) { float o = k == 0 ? dp(2) : 0; path.reset(); path.moveTo(b.left, b.top - 1); path.lineTo(b.left, b.top + h * .5f + o); path.cubicTo(b.left + w * .18f, b.top + h * 1.05f + o, b.left + w * .3f, b.top + h * .0f + o, b.left + w * .52f, b.top + h * .35f + o); path.cubicTo(b.left + w * .7f, b.top + h * .65f + o, b.left + w * .82f, b.top + h * 1.0f + o, b.right, b.top + h * .3f + o); path.lineTo(b.right, b.top - 1); path.close(); p.setStyle(Paint.Style.FILL); p.setColor(k == 0 ? 0x224A3A80 : PANEL); g.save(); g.clipRect(b.left, b.top - 1, b.right, b.bottom); g.drawPath(path, p); g.restore(); } }
    }
    /** The Pokedex itself: its red case with the game's own lens and lights along the top */
    private final class Cover extends Draw {
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); r.set(b); float q = dp(16); p.setStyle(Paint.Style.FILL); p.setColor(0x334A3A80); r.offset(0, dp(1.6f)); g.drawRoundRect(r, q, q, p); r.set(b); p.setColor(DEX); g.drawRoundRect(r, q, q, p); Bitmap k = piece("cover"); if (k == null) return;
            path.reset(); path.addRoundRect(r, q, q, Path.Direction.CW); g.save(); g.clipPath(path); float f = dp(44) / (float) k.getHeight(), w = k.getWidth() * f; Rect from = new Rect(12, 14, Math.round(k.getWidth() * .63f), k.getHeight()); r.set(b.left + dp(7), b.top + dp(1), b.left + dp(7) + from.width() * f, b.top + dp(1) + from.height() * f); p.setFilterBitmap(true); p.setColor(0xFFFFFFFF); g.drawBitmap(k, from, r, p); g.restore();
        }
    }
    /** A sign of the menus; without the game's, a word in its place */
    private final class Sign extends Draw { private final String k, or; Sign(String k, String or) { this.k = k; this.or = or; }
        @Override public void draw(Canvas g) { Rect b = getBounds(); sign(g, p, r, k, or, b.exactCenterX(), b.exactCenterY(), Math.min(b.width(), b.height()), 255, 0); } }
    private void sign(Canvas g, Paint p, RectF r, String k, String or, float x, float y, float s, int dim, int tint) {
        Bitmap b = piece(k); p.setStyle(Paint.Style.FILL); if (b == null) { if (or.isEmpty()) return; p.setTypeface(caps()); p.setTextAlign(Paint.Align.CENTER); p.setTextSize(s * .7f); p.setColor(tint == 0 ? LEAF : tint); g.drawText(or, x, y + s * .25f, p); return; }
        float w = b.getWidth(), h = b.getHeight(), f = s / Math.max(w, h) / 2; r.set(x - w * f, y - h * f, x + w * f, y + h * f); p.setFilterBitmap(true); p.setColor(0xFFFFFFFF); p.setAlpha(dim); if (tint != 0) p.setColorFilter(new android.graphics.PorterDuffColorFilter(tint, android.graphics.PorterDuff.Mode.SRC_IN)); g.drawBitmap(b, null, r, p); p.setColorFilter(null); p.setAlpha(255);
    }
    /** A tab: its sign over its name, in colour on a cream glow when it is the chosen one */
    private final class Tab extends TextView {
        private final int at; private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); private final RectF r = new RectF(); Tab(Context c, int at) { super(c); this.at = at; }
        @Override protected void onDraw(Canvas c) {
            boolean on = isSelected(); float x = getWidth() / 2f, y = dp(19); if (on) { q.setStyle(Paint.Style.FILL); r.set(x - dp(27), dp(2), x + dp(27), getHeight() + dp(1)); q.setColor(TRIM); c.drawRoundRect(r, dp(15), dp(15), q); r.inset(dp(1.8f), dp(1.8f)); q.setColor(CREAM); c.drawRoundRect(r, dp(13), dp(13), q); }
            sign(c, q, r, new String[] {"near", "items", "dex", "town", "gear"}[at] + (on ? "" : "0"), new String[] {"\u25CE", "\u25A3", "\u2261", "\u2302", "\u2699"}[at], x, y, dp(on ? 31 : 27), 255, on ? 0 : 0xFFA79FC6); super.onDraw(c);
        }
    }
    private final class Over extends Draw { @Override public void draw(Canvas g) { Rect b = getBounds(); p.setColor(LINE); g.drawRect(b.left + dp(12), b.top, b.right - dp(12), b.top + Math.max(1, dp(.8f)), p); } }
    /** What is done, then what is seen, of all */
    private final class Meter extends Draw {
        private final int n, seen, all; Meter(int n, int seen, int all) { this.n = n; this.seen = seen; this.all = Math.max(1, all); }
        @Override public void draw(Canvas g) { Rect b = getBounds(); float q = b.height() / 2f; r.set(b); p.setColor(0xFFDAD5E8); g.drawRoundRect(r, q, q, p); for (int k = 0; k < 2; k++) { int v = k == 0 ? n + seen : n; if (v <= 0) continue; r.right = b.left + Math.max(b.height(), b.width() * v / (float) all); p.setColor(k == 0 ? 0xFF9CCBF5 : 0xFFFFC21F); g.drawRoundRect(r, q, q, p); } }
    }
    private final class Lever extends Draw { private final boolean on; Lever(boolean on) { this.on = on; } @Override public void draw(Canvas g) { r.set(getBounds()); float q = r.height() / 2; p.setColor(on ? WARM : 0xFFC9C4DA); g.drawRoundRect(r, q, q, p); p.setColor(0xFFFFFFFF); g.drawCircle(on ? r.right - q : r.left + q, r.centerY(), q - dp(3), p); } }
    /** A picture of the game's, an item or a Pokemon (0: a box) */
    private final class Face extends Draw { final int k; private final String name; private final boolean ring; Face(int k, String name, boolean ring) { this.k = k; this.name = name; this.ring = ring; }
        @Override public void draw(Canvas g) { Rect b = getBounds(); float s = Math.min(b.width(), b.height()), x = b.exactCenterX(), y = b.exactCenterY(); if (k == 0) { crate(g, p, x, y, s * .9f, SOFT); return; } if (k < 0) { p.setStyle(Paint.Style.FILL); p.setColor(WELL); g.drawCircle(x, y, s / 2, p); } picture(g, p, k, name, x, y, k < 0 ? s * .74f : s, 255); if (ring) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(dp(2.4f)); p.setColor(WARM); g.drawCircle(x, y, s / 2 - dp(1), p); } } }
    private void crate(Canvas g, Paint p, float x, float y, float s, int color) { if (piece("chest") != null) { sign(g, p, spot, "chest", "", x, y, s, 255, 0); return; } p.setStyle(Paint.Style.FILL); p.setColor(color); spot.set(x - s * .44f, y - s * .34f, x + s * .44f, y - s * .08f); g.drawRoundRect(spot, s * .07f, s * .07f, p); spot.set(x - s * .38f, y - s * .02f, x + s * .38f, y + s * .38f); g.drawRoundRect(spot, s * .07f, s * .07f, p); p.setColor(INK); spot.set(x - s * .1f, y + s * .05f, x + s * .1f, y + s * .13f); g.drawRoundRect(spot, s * .04f, s * .04f, p); }
    /** A tuft of tall grass: a habitat */
    private static void tuft(Canvas g, Paint p, Path q, float x, float y, float s, int color) { p.setStyle(Paint.Style.FILL); p.setColor(color); float[][] b = {{-.34f, -.12f, -.16f}, {.02f, -.44f, 0}, {.36f, -.14f, .16f}, {-.12f, -.32f, -.08f}, {.18f, -.3f, .08f}}; for (float[] k : b) { float w = s * .1f, f = x + k[2] * s, t = x + k[0] * s, u = y + k[1] * s, d = y + s * .38f; q.reset(); q.moveTo(f - w, d); q.quadTo(f - w * .6f, (u + d) / 2, t, u); q.quadTo(f + w * 1.1f, (u + d) / 2, f + w, d); q.close(); g.drawPath(q, p); } }
    private final class Tuft extends Draw { private final int st; Tuft(int st) { this.st = st; } @Override public void draw(Canvas g) { Rect b = getBounds(); grass(g, p, path, r, b.exactCenterX(), b.exactCenterY(), Math.min(b.width(), b.height()) * .86f, st); } }
    /** A habitat as the game's own sign: in colour once it is built (st 2), pale when only found (1), a shadow before that */
    private void grass(Canvas g, Paint p, Path q, RectF r, float x, float y, float s, int st) { if (piece("grass") == null) { tuft(g, p, q, x, y, s, st == 2 ? DONE : st == 1 ? SKY : FAINT); return; } if (st == 0) sign(g, p, r, "grass0", "", x, y, s, 255, FAINT); else sign(g, p, r, "grass", "", x, y, s, st == 2 ? 255 : 130, 0); }
    private static String fit(String s, Paint q, float w) { if (q.measureText(s) <= w) return s; int n = q.breakText(s, true, Math.max(0, w - q.measureText("\u2026")), null); return s.substring(0, n).trim() + "\u2026"; }
    /** One of a list: its picture, name, a word under it, how many */
    private static final class Cell { final int art, tint; final String name, sub; int count = -1, dim = 255; boolean on, leaf; Runnable run; Cell(int art, String name, String sub, int tint) { this.art = art; this.name = name; this.sub = sub; this.tint = tint; } }
    /** Two side by side, as many rows as it takes; only those in sight are drawn */
    private final class Grid extends View {
        private List<Cell> l = new ArrayList<>(); private final TextPaint q = new TextPaint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); private final RectF r = new RectF(), box = new RectF(); private final float high = dp(55); private float dx, dy; private int down = -1;
        private final boolean inner;   /* (on a card: drawn whole, a shade darker) */ Grid(Context c, boolean inner) { super(c); this.inner = inner; setClickable(true); }
        void set(List<Cell> n) { boolean size = (n.size() + 1) / 2 != (l.size() + 1) / 2; l = n; if (size) requestLayout(); invalidate(); setContentDescription(n.size() + " entries"); }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), Math.round((l.size() + 1) / 2 * high)); }
        private int at(float x, float y) { int i = (int) (y / high) * 2 + (x > getWidth() / 2f ? 1 : 0); return y >= 0 && i < l.size() ? i : -1; }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked(); if (a == MotionEvent.ACTION_DOWN) { dx = e.getX(); dy = e.getY(); down = at(dx, dy); postDelayed(this::invalidate, 60); } else if (a == MotionEvent.ACTION_UP) { int i = down; down = -1; invalidate(); if (i >= 0 && i == at(e.getX(), e.getY()) && l.get(i).run != null) { playSoundEffect(android.view.SoundEffectConstants.CLICK); l.get(i).run.run(); } } else if (a == MotionEvent.ACTION_CANCEL) { down = -1; invalidate(); } return true;
        }
        boolean press(String n) { for (Cell c : l) if (c.name.equals(n) && c.run != null) { c.run.run(); return true; } return false; }
        @Override protected void onDraw(Canvas g) {
            int y0 = 0, y1 = getHeight(); if (!inner && scroller != null && scroller.getHeight() > 0) { int o = 0; for (View v = this; v != scroller && v.getParent() instanceof View; v = (View) v.getParent()) o += v.getTop(); y0 = scroller.getScrollY() - o; y1 = y0 + scroller.getHeight(); } float w = getWidth() / 2f, gap = dp(3);
            for (int i = Math.max(0, (int) (y0 / high)) * 2; i < l.size() && i / 2 * high < y1; i++) {
                Cell c = l.get(i); float x = i % 2 * w, y = i / 2 * high; r.set(x + (i % 2 == 0 ? 0 : gap), y + gap / 2, x + w - (i % 2 == 0 ? gap : 0), y + high - gap); q.setStyle(Paint.Style.FILL); if (!inner) { q.setColor(0x1E4A3A80); r.offset(0, dp(1.6f)); g.drawRoundRect(r, dp(15), dp(15), q); r.offset(0, -dp(1.6f)); } boolean lit = c.on || i == down && c.run != null; q.setColor(lit ? CREAM : inner ? WELL : PANEL); g.drawRoundRect(r, dp(15), dp(15), q); if (!inner || lit) { q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp(1.6f)); q.setColor(lit ? GLOW : TRIM); g.drawRoundRect(r, dp(15), dp(15), q); q.setStyle(Paint.Style.FILL); }
                float s = dp(38), m = r.centerY(), p = r.left + dp(6) + s / 2; if (!c.leaf) { q.setColor(inner ? PANEL : WELL); box.set(p - s / 2 - dp(1), m - s / 2 - dp(1), p + s / 2 + dp(1), m + s / 2 + dp(1)); g.drawRoundRect(box, dp(12), dp(12), q); } if (c.leaf) grass(g, q, path, box, p, m, dp(36), c.dim == 255 ? 2 : c.dim > 150 ? 1 : 0); else if (c.art == 0) { q.setColor(FAINT); q.setTypeface(caps()); q.setTextAlign(Paint.Align.CENTER); q.setTextSize(sp(20)); g.drawText("?", p, m + dp(7), q); } else picture(g, q, c.art, c.name, p, m, s - dp(2), c.dim);
                float t = p + s / 2 + dp(8), e = r.right - dp(9); q.setStyle(Paint.Style.FILL); if (c.count >= 0) { q.setTypeface(caps()); q.setTextAlign(Paint.Align.RIGHT); q.setTextSize(sp(15)); String n = String.format(Locale.US, "%,d", c.count); float w1 = Math.max(dp(26), q.measureText(n) + dp(14)); q.setColor(INDIGO); box.set(e - w1, m - dp(11), e, m + dp(11)); g.drawRoundRect(box, dp(11), dp(11), q); q.setColor(INK); q.setTextAlign(Paint.Align.CENTER); g.drawText(n, e - w1 / 2, m + dp(5.2f), q); e -= w1 + dp(5); }
                q.setTextAlign(Paint.Align.LEFT); q.setTypeface(num()); q.setTextSize(sp(15.5f)); q.setColor(c.dim < 150 ? SOFT : TEXT); if (q.measureText(c.name) > e - t) q.setTextSize(sp(14)); g.drawText(fit(c.name, q, e - t), t, m - dp(2), q); q.setTypeface(body()); q.setTextSize(sp(13)); q.setColor(c.tint); g.drawText(fit(c.sub, q, e - t), t, m + dp(14), q);
            }
        }
    }
    /** What a box holds, the first of each */
    private final class Strip extends View { private final RectF box = new RectF(); private final List<int[]> l = new ArrayList<>(); private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG);
        Strip(Context c, PokopiaState.Box b) { super(c); java.util.Map<Integer, int[]> m = new java.util.LinkedHashMap<>(); for (int i = 0; i < b.item.length; i++) { int[] o = m.get(b.item[i]); if (o == null) m.put(b.item[i], new int[] {b.item[i], b.count[i]}); else o[1] += b.count[i]; } l.addAll(m.values()); StringBuilder s = new StringBuilder("Holds"); for (int[] o : l) if (o[0] < words.item.length) s.append(' ').append(o[1]).append(' ').append(words.item[o[0]]).append(','); setContentDescription(s); }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), dp(44)); }
        @Override protected void onDraw(Canvas g) { float c = dp(42); int n = (int) (getWidth() / c); for (int i = 0; i < l.size() && i < n; i++) { float x = c * (i + .5f); if (i == n - 1 && l.size() > n) { q.setTypeface(num()); q.setTextAlign(Paint.Align.CENTER); q.setTextSize(sp(14)); q.setColor(SOFT); g.drawText("+" + (l.size() - i), x, dp(26), q); break; } int[] o = l.get(i); q.setStyle(Paint.Style.FILL); q.setColor(WELL); box.set(x - dp(19.5f), dp(1), x + dp(19.5f), dp(40)); g.drawRoundRect(box, dp(11), dp(11), q); picture(g, q, o[0], o[0] < words.item.length ? words.item[o[0]] : "", x, dp(20), dp(34), 255); q.setTypeface(caps()); q.setTextAlign(Paint.Align.RIGHT); q.setTextSize(sp(12.5f)); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp(3)); q.setColor(PANEL); g.drawText(String.valueOf(o[1]), x + dp(19), dp(41), q); q.setStyle(Paint.Style.FILL); q.setColor(TEXT); g.drawText(String.valueOf(o[1]), x + dp(19), dp(41), q); } }
    }

    /** The radar: the way you look is up. A Pokemon is its own picture, ringed when it is new; a small arrow says well above or below you. A tap follows one */
    private final class Scope extends View {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); private final RectF arc = new RectF(); private List<PokopiaState.Blip> l = new ArrayList<>(); private PokopiaState.Blip to; private float reach = 40, want = 40, x, y, R; private long at; private Bitmap base; private final LruCache<Integer, Bitmap> icons = new LruCache<>(80);
        Scope(Context c) { super(c); setContentDescription("Radar"); setClickable(true); }
        boolean still() { return reach == want; } void fresh() { icons.evictAll(); invalidate(); }
        void show(List<PokopiaState.Blip> l, PokopiaState.Blip to) {
            this.l = l; this.to = to; float f = to == null ? 15 : (float) Math.hypot(to.right, to.ahead), room = f / want; if (room > .95f || room < .25f) want = f < 17 ? 20 : f < 36 ? 40 : f < 75 ? 80 : f < 150 ? 160 : 320; long t = SystemClock.uptimeMillis(); reach += (want - reach) * (float) (1 - Math.exp(-Math.min(200, t - at) / 160.0)); if (Math.abs(want - reach) < .4f) reach = want; at = t; invalidate();
        }
        private float px(PokopiaState.Blip b) { return x + b.right * R / reach; } private float py(PokopiaState.Blip b) { return y - b.ahead * R / reach; }
        private boolean in(PokopiaState.Blip b) { return Math.hypot(b.right, b.ahead) * R / reach <= R - dp(18); }
        @Override public boolean onTouchEvent(MotionEvent e) { if (e.getActionMasked() == MotionEvent.ACTION_UP) { PokopiaState.Blip b = null; double d = dp(28); for (PokopiaState.Blip o : l) { double k = Math.hypot(px(o) - e.getX(), py(o) - e.getY()); if (o.box == null && in(o) && k < d) { d = k; b = o; } } if (b != null) { playSoundEffect(android.view.SoundEffectConstants.CLICK); follow(b.who); } } return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(); if (w < 1 || h < 1) return; R = Math.min(w, h - dp(3)) / 2 - dp(1); x = w / 2; y = R + dp(1);
            if (base == null || base.getWidth() != (int) w || base.getHeight() != (int) h) { base = Bitmap.createBitmap((int) w, (int) h, Bitmap.Config.ARGB_8888); ground(new Canvas(base)); } q.setAlpha(255); c.drawBitmap(base, 0, 0, null);
            if (reach == want) { q.setStyle(Paint.Style.FILL); q.setTypeface(num()); q.setTextAlign(Paint.Align.CENTER); q.setTextSize(dp(11.5f)); q.setColor(0xFF4F7A2E); c.drawText(String.valueOf(Math.round(reach / 2)), x, y + R / 2 - dp(4), q); c.drawText(String.valueOf(Math.round(reach)), x, y + R - dp(11), q); }
            for (int k = 0; k < 2; k++) for (int i = l.size() - 1; i >= 0; i--) { PokopiaState.Blip b = l.get(i); if (b != to && b.box == null && b.fresh == (k == 1) && in(b)) mark(c, b, px(b), py(b), dp(k == 1 ? 31 : 28)); }
            if (to != null) { float d = (float) Math.hypot(to.right, to.ahead) * R / reach, s = d > R - dp(26) ? (R - dp(26)) / d : 1, a = x + (px(to) - x) * s, b = y + (py(to) - y) * s; q.setStrokeWidth(dp(3)); q.setColor(to.fresh ? 0xAAFF8420 : 0xAA7A4FD6); c.drawLine(x, y, a, b, q); mark(c, to, a, b, dp(40)); }
            path.reset(); path.moveTo(x, y - dp(11)); path.lineTo(x + dp(9), y + dp(9)); path.lineTo(x, y + dp(4.5f)); path.lineTo(x - dp(9), y + dp(9)); path.close(); q.setStrokeJoin(Paint.Join.ROUND); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp(4)); q.setColor(0xFFFFFFFF); c.drawPath(path, q); q.setStyle(Paint.Style.FILL); q.setColor(LEAF); c.drawPath(path, q);
        }
        private void ground(Canvas c) {
            q.setStyle(Paint.Style.FILL); q.setColor(0x334A3A80); c.drawCircle(x, y + dp(1), R, q); q.setColor(TRIM); c.drawCircle(x, y, R, q); q.setColor(PANEL); c.drawCircle(x, y, R - dp(1.6f), q); float in = R - dp(6); q.setColor(0xFFBFE58E); c.drawCircle(x, y, in, q);
            path.reset(); path.addCircle(x, y, in, Path.Direction.CW); c.save(); c.clipPath(path); Bitmap k = piece("green"); if (k != null) { arc.set(x - in, y - in, x + in, y + in); q.setFilterBitmap(true); q.setColor(0xFFFFFFFF); c.drawBitmap(k, null, arc, q); q.setColor(0x2E7FC040); c.drawCircle(x, y, in, q); }
            q.setColor(0x7AFFF7B8); path.reset(); path.moveTo(x, y); arc.set(x - R, y - R, x + R, y + R); path.arcTo(arc, -120, 60); path.close(); c.drawPath(path, q); c.restore(); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp(1.6f)); q.setColor(0xB3FFFFFF); c.drawCircle(x, y, R / 2, q); q.setStyle(Paint.Style.FILL);
        }
        private void mark(Canvas c, PokopiaState.Blip b, float a, float e, float s) {
            int col = b.fresh ? WARM : b == to ? LEAF : 0xFFC9BBF2, n = (int) s + 4, key = (b.who + 2) * 16 + (b.habitat > 0 ? 8 : 0) + (b == to ? 1 : 0) + (b.fresh ? 2 : 0) + (b.box == null && secret(b.who) ? 4 : 0); Bitmap m = icons.get(key);
            if (m == null || m.getWidth() != n) { m = Bitmap.createBitmap(n, n, Bitmap.Config.ARGB_8888); Canvas o = new Canvas(m); float k = n / 2f; q.setStyle(Paint.Style.FILL); q.setColor(0xFFFBFBFD); o.drawCircle(k, k, s / 2, q); if (b.box != null) crate(o, q, k, k, s * .74f, TEXT); else picture(o, q, look(b.who), name(b.who), k, k, s * .72f, 255); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp(b == to || b.fresh ? 2.6f : 1.6f)); q.setColor(col); o.drawCircle(k, k, s / 2 - dp(1), q); q.setStyle(Paint.Style.FILL); if (b.habitat > 0) grass(o, q, path, arc, k, k + s * .32f, s * .46f, 2); icons.put(key, m); }
            q.setAlpha(255); q.setFilterBitmap(true); c.drawBitmap(m, a - n / 2f, e - n / 2f, q); if (Math.abs(b.up) >= 6) { float u = b.up > 0 ? -1 : 1, k = dp(4.5f), g = e + u * (s / 2 + dp(2)); q.setColor(SKY); path.reset(); path.moveTo(a - k, g); path.lineTo(a + k, g); path.lineTo(a, g + u * k * 1.3f); path.close(); c.drawPath(path, q); }
        }
    }

    /** For the test: the piece that says so is tapped */
    boolean press(String says) { return card != null && card.press(says) || grid != null && grid.press(says) || press(this, says); }
    private static boolean press(View v, String says) { if (v.hasOnClickListeners() && (says.contentEquals(v.getContentDescription() == null ? "" : v.getContentDescription()) || v instanceof TextView && says.contentEquals(((TextView) v).getText()))) return v.performClick(); if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) if (press(((ViewGroup) v).getChildAt(i), says)) return true; return false; }
}
