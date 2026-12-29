// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The companion of Yoshi and the Mysterious Book for the second screen: the book itself, open beside the game (YoshiArt reads its paper, letters, drawings and words out of the player's copy). One part is the
 * habitat the player is in, page after page as the book sets it: what was discovered drawn and written down, what is still to be found as a mark beside the book's own unreadable script until Mr. E is
 * asked for the game's hint, and the Smiley Flowers. The other is the contents: every chapter with its stars and each creature's progress. How much it gives away is the player's choice, on the page itself
 */
final class YoshiCompanionView extends FrameLayout {
    static final int INK = 0xFF4A2B14, FAINT = 0xFF8D6C45, SEPIA = 0xFFC7A872, RED = 0xFFB4371A, PAPER = 0xFFF3E3BE; static final String[] HINTS = {"Hints off", "Hints on tap", "Show it all"};
    private final String titleId; private final SharedPreferences prefs; private final LinearLayout page, tabs; private final FrameLayout note, sheets; private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG); private final float dp;
    private final ExecutorService work = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "yos-book"); t.setPriority(Thread.MIN_PRIORITY); return t; });
    private boolean here, busy, lacks; private int tab, looks, leaf, small = 58; private String at; /* the habitat being played, or the last one that was: its button always leads back */ private final java.util.Map<String, Integer> read = new java.util.HashMap<>(); /* the page each habitat was left at */ private String fresh; private long freshAt; private final java.util.Set<String> asked = new java.util.HashSet<>(); private String shown, sign = "", picked; private YoshiLive live = YoshiLive.NONE; private final Runnable tick = this::tick;

    YoshiCompanionView(Context c, String titleId) {
        super(c); this.titleId = titleId; dp = getResources().getDisplayMetrics().density; prefs = c.getSharedPreferences("yoshi_companion", Context.MODE_PRIVATE); asked.addAll(prefs.getStringSet("asked", java.util.Collections.emptySet())); at = prefs.getString("at", null); setWillNotDraw(false); setBackgroundColor(0xFF4A2A17);
        // the leather, the tabs that stand out of the book, and the open page before them
        tabs = new LinearLayout(c); tabs.setPadding(d(16), 0, d(16), 0); addView(tabs, new LayoutParams(-1, d(54))); sheets = new Paper(c); LayoutParams p = new LayoutParams(-1, -1); p.topMargin = d(HEAD); addView(sheets, p);
        page = new LinearLayout(c); page.setOrientation(LinearLayout.VERTICAL); page.setPadding(d(16), d(12), d(16), d(2)); sheets.addView(page, new LayoutParams(-1, -1));
        note = new FrameLayout(c); note.setVisibility(GONE); sheets.addView(note, new LayoutParams(-1, -2, Gravity.BOTTOM)); build();
    }
    private static final int HEAD = 46, DARK = 0xFF43301F, GOLD = 0xFFEDB62B;
    private int d(float x) { return Math.round(x * dp); }
    private int hints() { return prefs.getInt("hints", 1); }

    // ---- the paper
    @Override protected void onDraw(Canvas c) {   // the leather behind the page's edge, with its stitches
        super.onDraw(c); paint.setColorFilter(null); paint.setShader(new android.graphics.LinearGradient(0, 0, 0, d(HEAD), 0xFF6E4527, 0xFF3A2011, android.graphics.Shader.TileMode.CLAMP)); c.drawRect(0, 0, getWidth(), d(HEAD), paint); paint.setShader(null);
        paint.setColor(0x73D8B07A); for (float x = d(6), y = d(5); x < getWidth(); x += d(12)) c.drawRoundRect(x, y, x + d(7), y + d(1.6f), d(1), d(1), paint); paint.setColor(0xFF000000);
    }
    /** An open page: the paper, the book's line at its head and the ornaments in its corners */
    private final class Paper extends FrameLayout {
        Paper(Context c) { super(c); setWillNotDraw(false); }
        @Override protected void onDraw(Canvas c) {
            int w = getWidth(), h = getHeight(); Bitmap b = pic("TU_MainBase00"); paint.setColorFilter(null); paint.setColor(PAPER); c.drawRect(0, 0, w, h, paint); paint.setColor(0xFF000000); if (b != null) c.drawBitmap(b, null, new RectF(0, 0, w, h), paint);
            paint.setColorFilter(new PorterDuffColorFilter(DARK, PorterDuff.Mode.SRC_IN)); paint.setAlpha(205); Bitmap o = pic("TU_PageDecoration12"), u = pic("TU_PageDecoration00"), l = pic("TU_PageDecoration28");
            for (int i = 0; i < 2; i++) { c.save(); c.scale(i == 0 ? 1 : -1, 1, w / 2f, h / 2f); if (o != null) c.drawBitmap(o, null, new RectF(d(5), d(5), d(65), d(65)), paint); if (u != null) c.drawBitmap(u, null, new RectF(d(2), h - d(44), d(44), h - d(2)), paint); c.restore(); }
            if (l != null) c.drawBitmap(l, null, new RectF(w / 2f - d(170), d(7), w / 2f + d(170), d(7) + d(340) * (float) l.getHeight() / l.getWidth()), paint); paint.setAlpha(255); paint.setColorFilter(null);
        }
    }
    static Bitmap pic(String k) { YoshiArt a = YoshiArt.ready; return a == null ? null : a.pic.get(k); }
    private TextView text(String s, int face, float size, int ink) { TextView t = new TextView(getContext()); t.setText(s); t.setTextSize(size); t.setTextColor(ink); t.setIncludeFontPadding(false); YoshiArt a = YoshiArt.ready; Typeface f = a == null ? null : a.face[face]; if (f != null) t.setTypeface(f); return t; }
    private ImageView image(Bitmap b, int ink) { ImageView i = new ImageView(getContext()); i.setImageBitmap(b); if (ink != 0) i.setColorFilter(ink, PorterDuff.Mode.SRC_IN); return i; }
    private View rule() { ImageView r = image(pic("TU_PageDecoration09"), FAINT); r.setScaleType(ImageView.ScaleType.FIT_CENTER); return r; }

    // ---- what is read, once a second
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); here = true; for (int i = getChildCount() - 1; i >= 0; i--) if (getChildAt(i) instanceof Sheet) removeViewAt(i); Context c = getContext(); work.execute(() -> { YoshiArt.load(c, titleId); post(() -> { sign = ""; build(); invalidate(); }); }); post(tick); }
    @Override protected void onDetachedFromWindow() { here = false; removeCallbacks(tick); Sheet q = sheet; sheet = null; drag = false; if (q != null && q.go != null) q.go.cancel(); over = under = out = null; shot = null; super.onDetachedFromWindow(); }
    private void tick() {
        if (!here) return; postDelayed(tick, 1500); if (YoshiArt.ready == null) { build(); return; } if (getVisibility() != VISIBLE) return; int n = ++looks;
        work.execute(() -> { if (n % 60 == 40 && n < 60 * 16) { java.io.File at = new java.io.File(getContext().getExternalFilesDir(null), "temp/" + titleId + "/art"); if (at.isDirectory()) Native.yosDump(new java.io.File(at, "live-" + n / 60 + ".bin").getPath()); }   // (for the work on this companion: while that folder is there, what the game holds goes into it)
             String s; try { byte[] b = Native.yosLive(); s = b == null ? null : new String(b, java.nio.charset.StandardCharsets.UTF_8); } catch (LinkageError e) { s = null; } if (s != null && !s.isEmpty()) { YoshiLive l = YoshiLive.of(s); String g = s; post(() -> { if (!g.equals(sign)) { sign = g; take(l); } }); } });
    }
    /** What the game says now: a new habitat turns the page by itself, a new discovery is shown */
    void take(YoshiLive l) {
        YoshiArt a = YoshiArt.ready; if (a == null) return; YoshiLive was = live; live = l; boolean turns = false; a.book.called = l.called; if (l.place != null && !l.place.equals(at) && a.book.places.containsKey(l.place)) { at = l.place; prefs.edit().putString("at", at).apply(); } if (l.place != null && !l.place.equals(was.place) && a.book.places.containsKey(l.place)) { Runnable to = () -> { shown = l.place; tab = 0; leaf = 0; picked = null; close(); build(); }; if (was == YoshiLive.NONE || shown == null) to.run(); else if (turned(1, to)) turns = true; }
        if (was != YoshiLive.NONE) for (String f : l.found) if (!was.found.contains(f)) { YoshiBook.Find x = a.book.finds.get(f); if (x != null && (x.creature.equals(shown) || x.creature.equals(l.place))) { boolean same = x.creature.equals(shown); picked = fresh = f; freshAt = android.os.SystemClock.uptimeMillis(); int to = leafOf(a.book.places.get(x.creature), f); boolean k = (to != leaf || tab != 0 || !same) && turned(tab != 0 || !same || to > leaf ? 1 : -1, () -> { shown = x.creature; tab = 0; leaf = to; build(); }); if (!k) { shown = x.creature; tab = 0; leaf = to; build(); } if (a.waits(x)) freshAt += 600; if (k) { freshAt += 640; postDelayed(() -> { if (here && f.equals(fresh) && tab == 0 && x.creature.equals(shown)) say(x); }, 660); } else say(x); return; } }
        if (!turns) build();
    }

    // ---- the pages
    void open(int t) { if (t != tab) turned(t == 0 ? 1 : -1, () -> { tab = t; close(); build(); }); else { close(); build(); } }
    void show(String creature) { turned(1, () -> { if (!creature.equals(shown)) leaf = 0; shown = creature; tab = 0; close(); build(); }); }
    private void close() { note.setVisibility(GONE); note.removeAllViews(); note.setLayoutParams(new LayoutParams(-1, -2, Gravity.BOTTOM)); }
    void build() {
        YoshiArt a = YoshiArt.ready; page.removeAllViews(); tabs.removeAllViews(); if (a == null) { cover(); return; } if (shown == null || !a.book.places.containsKey(shown)) { shown = null; tab = 1; }
        if (tab == 0) habitat(a, a.book.places.get(shown)); else contents(a);
        if (tab == 0) read.put(shown, leaf); tabs(a);
    }
    /** The tabs above the page, as the book's: the contents, then the creatures of the open chapter. A red ribbon hangs from the one whose habitat is being played (it has a tab in every chapter) */
    private void tabs(YoshiArt a) {
        tab(null, "Contents", pic("TU_ContentsMark00"), DARK, tab == 1, false, () -> open(1)); YoshiBook.Place home = at == null ? null : a.book.places.get(at), here = tab == 0 ? a.book.places.get(shown) : home; YoshiBook.Chapter in = here == null ? null : here.in; java.util.List<YoshiBook.Place> l = new java.util.ArrayList<>();
        if (home != null && home.in != in) l.add(home); if (in != null) l.addAll(in.places); else if (here != null && here != home) l.add(here);
        small = Math.min(58, Math.max(34, (int) ((getWidth() > 0 ? getWidth() / dp : 620) - 32 - 61 - 205) / Math.max(1, l.size() - (tab == 0 ? 1 : 0)) - 3));
        for (YoshiBook.Place p : l) { String n = name(p); boolean on = tab == 0 && p.creature.equals(shown); tab(p, n.equals("?") ? "Not met yet" : n, pic(p.icon), n.equals("?") ? SEPIA : 0, on, p == home, on || p == home ? () -> { if (p == home) home(); else first(); } : () -> show(p.creature)); }
    }
    private void first() { if (note.getVisibility() == VISIBLE || leaf == 0) { close(); build(); } else turned(-1, () -> { leaf = 0; picked = null; close(); build(); }); }
    /** Back to the habitat being played (or played last), at the page it was left at; from any of its pages to its title page */
    void home() {
        YoshiArt a = YoshiArt.ready; if (a == null || at == null || !a.book.places.containsKey(at)) return; boolean here = tab == 0 && at.equals(shown); if (here && (leaf == 0 || note.getVisibility() == VISIBLE)) { close(); build(); return; }
        java.util.List<String> o = new java.util.ArrayList<>(a.book.places.keySet()); int by = here || tab == 0 && o.indexOf(at) < o.indexOf(shown) ? -1 : 1; turned(by, () -> { leaf = here ? 0 : read.getOrDefault(at, 0); shown = at; tab = 0; picked = null; close(); build(); });
    }
    /** A tab: its picture on a piece of paper, higher and with its name when it is the open one */
    private void tab(YoshiBook.Place p, String s, Bitmap icon, int ink, boolean on, boolean home, Runnable to) {
        FrameLayout f = new FrameLayout(getContext()); Bitmap b = pic("TU_TabBase01"); if (b != null) { android.graphics.drawable.BitmapDrawable g = new android.graphics.drawable.BitmapDrawable(getResources(), b); if (!on) g.setColorFilter(new PorterDuffColorFilter(0xFFC7AE8A, PorterDuff.Mode.MULTIPLY)); f.setBackground(g); } else f.setBackgroundColor(on ? PAPER : SEPIA); f.setPadding(0, 0, 0, 0);
        LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER); l.setPadding(d(on ? 8 : 2), 0, d(on ? 8 : 2), d(8)); f.addView(l, new LayoutParams(-1, -1)); if (icon != null) l.addView(image(icon, ink), new LinearLayout.LayoutParams(d(on ? 36 : p == null ? 32 : Math.min(32, small - 8)), d(on ? 36 : 32)));
        if (on) { LinearLayout w = new LinearLayout(getContext()); w.setOrientation(LinearLayout.VERTICAL); w.setPadding(d(6), 0, d(home ? 20 : 8), 0); if (home && at.equals(live.place)) w.addView(text("You\u2019re here", 0, 11, RED)); TextView x = text(s, 1, 17, INK); x.setMaxLines(1); x.setEllipsize(TextUtils.TruncateAt.END); w.addView(x); l.addView(w, new LinearLayout.LayoutParams(-2, -2)); }
        if (home) f.addView(new Ribbon(getContext()), at(Gravity.TOP | Gravity.END, 13, 28, 9)); f.setContentDescription(home ? s + ", the habitat you are in" : s); f.setOnClickListener(v -> to.run());
        LinearLayout.LayoutParams q = new LinearLayout.LayoutParams(on ? -2 : d(p == null ? 58 : small), -1); q.topMargin = d(on ? 2 : 9); q.rightMargin = d(3); if (on) f.setMinimumWidth(d(120)); tabs.addView(f, q);
    }
    private LayoutParams at(int g, int w, int h, int side) { LayoutParams p = new LayoutParams(d(w), d(h), g); p.rightMargin = d(side); return p; }
    /** A bookmark of red cloth */
    private final class Ribbon extends View {
        Ribbon(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) { float w = getWidth(), h = getHeight(); android.graphics.Path q = new android.graphics.Path(); q.lineTo(w, 0); q.lineTo(w, h); q.lineTo(w / 2, h - w * .55f); q.lineTo(0, h); q.close(); paint.setColorFilter(null); paint.setColor(RED); c.drawPath(q, paint); paint.setColor(0x40FFFFFF); c.drawRect(w * .16f, 0, w * .27f, h - w * .5f, paint); paint.setColor(0xFF000000); }
    }
    private void cover() { page.setGravity(Gravity.CENTER); TextView t = text(YoshiArt.doing.isEmpty() ? "Mr. E is looking for his first page\u2026" : YoshiArt.doing, 0, 20, INK); t.setGravity(Gravity.CENTER); page.addView(t); }
    /** A creature's name, or a question mark for one the player has not met (with everything shown, always its name) */
    private String name(YoshiBook.Place p) { return hints() == 2 || live.met(p) || p.in != null && p.in.no > 10 ? YoshiArt.ready.book.creature(p.creature) : "?"; }

    // ---- a habitat's pages: its title page, then its discoveries as the book sets them, the large ones with room to themselves
    /** What stands on the pages after the title page: rows of one or two discoveries, two rows a page, or a single one of size 3 */
    static java.util.List<java.util.List<java.util.List<YoshiBook.Find>>> leaves(YoshiBook.Place p) {
        java.util.List<java.util.List<java.util.List<YoshiBook.Find>>> o = new java.util.ArrayList<>(); java.util.List<java.util.List<YoshiBook.Find>> rows = new java.util.ArrayList<>(); java.util.List<YoshiBook.Find> pair = null;
        java.util.List<YoshiBook.Find> two = null; java.util.List<java.util.List<YoshiBook.Find>> group = new java.util.ArrayList<>(); for (YoshiBook.Find f : p.finds) if (f.group) { if (two == null || two.size() == 2) group.add(two = new java.util.ArrayList<>()); two.add(f); }
        for (YoshiBook.Find f : p.finds) {
            if (f.group) continue;
            if (f.size >= 3) { o.add(java.util.Collections.singletonList(java.util.Collections.singletonList(f))); continue; }
            if (f.size == 2) rows.add(java.util.Collections.singletonList(f)); else if (pair == null) { pair = new java.util.ArrayList<>(); pair.add(f); rows.add(pair); } else { pair.add(f); pair = null; }
        }
        java.util.List<java.util.List<java.util.List<YoshiBook.Find>>> q = new java.util.ArrayList<>(); for (int i = 0; i < group.size(); i += 2) q.add(new java.util.ArrayList<>(group.subList(i, Math.min(group.size(), i + 2)))); for (int i = 0; i < rows.size(); i += 2) q.add(new java.util.ArrayList<>(rows.subList(i, Math.min(rows.size(), i + 2)))); q.addAll(o); return q;
    }
    private static int leafOf(YoshiBook.Place p, String id) { int n = 1; for (java.util.List<java.util.List<YoshiBook.Find>> l : leaves(p)) { for (java.util.List<YoshiBook.Find> r : l) for (YoshiBook.Find f : r) if (f.id.equals(id)) return n; n++; } return 0; }

    private void habitat(YoshiArt a, YoshiBook.Place p) {
        page.setGravity(Gravity.TOP); FrameLayout h = new FrameLayout(getContext()); page.addView(h, new LinearLayout.LayoutParams(-1, 0, 1)); java.util.List<java.util.List<java.util.List<YoshiBook.Find>>> all = leaves(p); leaf = Math.max(0, Math.min(all.size(), leaf)); int n = all.size() + 1;
        h.addView(leaf == 0 ? title(a, p) : leaf(a, all.get(leaf - 1), leaf), new LayoutParams(-1, -1)); page.addView(foot(n), new LinearLayout.LayoutParams(-1, d(42)));
        fetch(a, p, all);
    }
    /** Under a page: the way back and on, how much Mr. E gives away, the page's number, and the way to the title page, where every discovery stands */
    private View foot(int n) {
        LinearLayout f = new LinearLayout(getContext()); f.setGravity(Gravity.CENTER_VERTICAL); f.addView(new Arrow(getContext(), -1, tab == 0), new LinearLayout.LayoutParams(d(66), -1)); LinearLayout l = new LinearLayout(getContext()), r = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); r.setGravity(Gravity.CENTER_VERTICAL | Gravity.END); l.addView(hintsButton()); f.addView(l, new LinearLayout.LayoutParams(0, -1, 1));
        TextView m = text(leaf + 1 + " / " + n, 1, 17, FAINT); f.addView(m); if (leaf > 0) { View g = label("Collection", "TU_CompleteMarkIcon00", 0); g.setOnClickListener(v -> first()); r.addView(g, new LinearLayout.LayoutParams(-2, d(34))); } f.addView(r, new LinearLayout.LayoutParams(0, -1, 1)); f.addView(new Arrow(getContext(), 1, leaf + 1 < n), new LinearLayout.LayoutParams(d(66), -1)); return f;
    }
    private View foot() { LinearLayout f = new LinearLayout(getContext()); f.setGravity(Gravity.CENTER_VERTICAL); f.setPadding(d(40), 0, d(40), 0); f.addView(hintsButton()); return f; }
    private View hintsButton() { View h = label(HINTS[hints()], "TU_ZukanTalkFace_Neutral00", 1); h.setContentDescription(HINTS[hints()] + ", tap to change"); h.setOnClickListener(v -> { prefs.edit().putInt("hints", (hints() + 1) % 3).apply(); close(); build(); }); return h; }
    private View label(String s, String icon, int face) {
        LinearLayout g = new LinearLayout(getContext()); g.setGravity(Gravity.CENTER); g.setPadding(d(10), 0, d(13), 0); android.graphics.drawable.GradientDrawable e = new android.graphics.drawable.GradientDrawable(); e.setColor(0x38FFF8E4); e.setCornerRadius(d(17)); e.setStroke(d(1.3f), 0x998D6C45); g.setBackground(e);
        LinearLayout.LayoutParams ip = new LinearLayout.LayoutParams(d(face == 1 ? 28 : 21), d(face == 1 ? 28 : 21)); ip.rightMargin = d(5); g.addView(image(pic(icon), 0), ip); g.addView(text(s, face == 1 ? 0 : 1, 15.5f, INK)); g.setMinimumHeight(d(34)); return g;
    }
    /** The book's red arrow at a page's edge */
    private final class Arrow extends View {
        final int by; final boolean can;
        Arrow(Context c, int by, boolean can) { super(c); this.by = by; this.can = can; setContentDescription(by < 0 ? "Page back" : "Next page"); if (can) setOnClickListener(v -> turn(by)); }
        @Override protected void onDraw(Canvas c) { float x = getWidth() / 2f, y = getHeight() / 2f, r = d(12); android.graphics.Path q = new android.graphics.Path(); q.moveTo(x + by * r * .85f, y); q.lineTo(x - by * r * .7f, y - r); q.lineTo(x - by * r * .7f, y + r); q.close(); paint.setColorFilter(null); paint.setColor(can ? 0xFF6B1F14 : 0x2E6B1F14); paint.setStyle(Paint.Style.FILL_AND_STROKE); paint.setStrokeJoin(Paint.Join.ROUND); paint.setStrokeWidth(d(3)); c.drawPath(q, paint); paint.setStyle(Paint.Style.FILL); paint.setStrokeWidth(0); paint.setColor(0xFF000000); }
    }
    /** The open page's drawings first, then those of the next two */
    private void fetch(YoshiArt a, YoshiBook.Place p, java.util.List<java.util.List<java.util.List<YoshiBook.Find>>> all) {
        java.util.List<YoshiBook.Find> now = new java.util.ArrayList<>(), then = new java.util.ArrayList<>(); YoshiBook.Find one = leaf == 0 ? best(p) : null; if (one != null && a.waits(one)) now.add(one); for (int i = leaf; i <= leaf + 2; i++) if (i > 0 && i <= all.size()) for (java.util.List<YoshiBook.Find> r : all.get(i - 1)) for (YoshiBook.Find f : r) if (seen(f) && a.waits(f)) (i == leaf ? now : then).add(f);
        lacks = !now.isEmpty(); java.util.List<YoshiBook.Find> l = lacks ? now : then; if (l.isEmpty() || busy) return; busy = true;
        work.execute(() -> { boolean more = a.draw(l); a.rest(p.creature); post(() -> { busy = false; if (!more || !here || tab != 0 || !p.creature.equals(shown)) return; if (lacks) build(); else fetch(a, p, all); }); });
    }
    /** Whether anything of f's drawing is shown: made, or with hints on, then as a shadow of it alone */
    private boolean seen(YoshiBook.Find f) { return live.found.contains(f.id) || hints() > 0; }
    /** The discovery that stands on a habitat's title page: the last one made in the book's order */
    private YoshiBook.Find best(YoshiBook.Place p) { YoshiBook.Find b = null; for (YoshiBook.Find f : p.finds) if (f.art != null && live.found.contains(f.id) && (b == null || f.size >= b.size)) b = f; return b; }

    // ---- turning a page: a sheet of paper that bends (page_turn.h), under the finger while it is held, else by itself
    private Sheet sheet; private int[] over, under, out; private Bitmap shot;
    /** Whether there is a page that way: the contents lie before a habitat's title page */
    private boolean can(int by) { YoshiArt a = YoshiArt.ready; if (a == null || shown == null || !a.book.places.containsKey(shown)) return false; if (tab == 1) return by > 0; int n = leaf + by; return n >= -1 && n <= leaves(a.book.places.get(shown)).size(); }
    private void go(int by) { if (tab == 1) tab = 0; else if (leaf + by < 0) tab = 1; else leaf += by; picked = null; close(); build(); }
    private void turn(int by) { if (by != 0 && can(by)) turned(Integer.signum(by), () -> go(by)); }
    /** Makes `change` as a page turned forward (1) or back (-1). False: no turn to be seen (not on the screen yet), the change is made all the same */
    private boolean turned(int by, Runnable change) { boolean k = lift(by, change); if (k) sheet.settle(true, 640); return k; }
    /** The sheet lifted, not moving yet */
    private boolean lift(int by, Runnable change) {
        if (sheet != null) sheet.end(); drag = false; int w = sheets.getWidth(), h = sheets.getHeight(); close(); if (w < 2 || h < 2 || !isShown() || YoshiArt.ready == null) { change.run(); return false; }
        try { if (out == null || out.length != w * h) { over = new int[w * h]; under = new int[w * h]; out = new int[w * h]; shot = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888); Native.pageTurn(over, under, out, w, h, 0, 0, 0); } } catch (LinkageError | OutOfMemoryError e) { out = null; change.run(); return false; }
        int t = tab, f = leaf; snap(by > 0 ? over : under); change.run(); snap(by > 0 ? under : over); sheet = new Sheet(getContext(), by, () -> { tab = t; leaf = f; build(); }); LayoutParams p = new LayoutParams(-1, -1); p.topMargin = d(HEAD); addView(sheet, p); return true;
    }
    private void snap(int[] to) {
        int w = getWidth(), h = getHeight(); measure(MeasureSpec.makeMeasureSpec(w, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(h, MeasureSpec.EXACTLY)); layout(getLeft(), getTop(), getLeft() + w, getTop() + h); w = sheets.getWidth(); h = sheets.getHeight(); if (w != shot.getWidth() || h != shot.getHeight()) return; sheets.draw(new Canvas(shot)); shot.getPixels(to, 0, w, 0, 0, w, h);
    }
    private final class Sheet extends View {
        final int by; final Runnable undo; float at, tilt = .13f; private android.animation.ValueAnimator go; private boolean stays = true;
        Sheet(Context c, int by, Runnable undo) { super(c); this.by = by; this.undo = undo; at = by > 0 ? 0 : 1; }
        @Override protected void onDraw(Canvas c) { if (sheet != this || shot == null) return; int w = shot.getWidth(), h = shot.getHeight(); Native.pageTurn(over, under, out, w, h, at, tilt, 0xFFF1E0B9); shot.setPixels(out, 0, w, 0, 0, w, h); c.drawBitmap(shot, 0, 0, null); }
        /** Under the finger: dx from where it began, the sheet's edge about as far as the finger */
        void drag(float dx, float y0, float y) { float w = getWidth() > 0 ? getWidth() : shot.getWidth(), h = shot.getHeight(), p = Math.max(0, Math.min(1, by * -dx / (w * (by > 0 ? 1.75f : 1.2f)))); at = by > 0 ? p : 1 - p; tilt = Math.max(-.2f, Math.min(.2f, (y0 / h - .5f) * .34f + (y - y0) / h * .3f)); invalidate(); }
        /** The rest of the way, or back again */
        void settle(boolean on, long ms) {
            stays = on; float to = on == by > 0 ? 1 : 0; go = android.animation.ValueAnimator.ofFloat(at, to); go.setDuration(ms > 0 ? ms : 170 + Math.round(430 * Math.abs(to - at))); go.setInterpolator(ms > 0 ? new android.view.animation.PathInterpolator(.42f, 0, .3f, 1) : new android.view.animation.DecelerateInterpolator(1.5f));
            go.addUpdateListener(x -> { at = (float) x.getAnimatedValue(); invalidate(); }); go.addListener(new android.animation.AnimatorListenerAdapter() { @Override public void onAnimationEnd(android.animation.Animator x) { gone(); } }); go.start();
        }
        void end() { if (go != null) go.end(); else gone(); }
        private void gone() { if (sheet != this) return; sheet = null; if (!stays) undo.run(); removeView(this); }
    }
    private float downX, downY, fromX, lastX, speed; private long lastAt; private boolean drag;
    @Override public boolean onInterceptTouchEvent(android.view.MotionEvent e) {
        if (e.getActionMasked() == android.view.MotionEvent.ACTION_DOWN) { downX = e.getX(); downY = e.getY(); drag = false; return false; }
        float dx = e.getX() - downX; if (e.getActionMasked() != android.view.MotionEvent.ACTION_MOVE || note.getVisibility() == VISIBLE && note.getHeight() > getHeight() / 2 || Math.abs(dx) < d(16) || Math.abs(dx) < 1.6f * Math.abs(e.getY() - downY)) return false;
        int by = dx < 0 ? 1 : -1; if (!can(by) || !lift(by, () -> go(by))) return false; fromX = lastX = e.getX(); lastAt = e.getEventTime(); speed = 0; return drag = true;
    }
    @Override public boolean onTouchEvent(android.view.MotionEvent e) {
        if (!drag || sheet == null) { drag = false; return super.onTouchEvent(e) || e.getActionMasked() == android.view.MotionEvent.ACTION_DOWN; } int k = e.getActionMasked(); float x = e.getX();
        if (k == android.view.MotionEvent.ACTION_MOVE) { long t = e.getEventTime(); if (t > lastAt) { speed = .4f * speed + .6f * (x - lastX) / (t - lastAt); lastX = x; lastAt = t; } sheet.drag(x - fromX, downY - d(HEAD), e.getY() - d(HEAD)); }
        else if (k == android.view.MotionEvent.ACTION_UP || k == android.view.MotionEvent.ACTION_CANCEL) { drag = false; float v = e.getEventTime() - lastAt > 90 ? 0 : -sheet.by * speed / dp, far = -sheet.by * (x - fromX) / getWidth(); sheet.settle(k == android.view.MotionEvent.ACTION_UP && (v > .35f || far > .3f && v > -.2f), 0); }   // (dp a millisecond: a flick is enough)
        return true;
    }

    /** The title page: who lives here, the finest drawing so far taped in, and every discovery as a mark: the red star of a made one or a question mark. A mark turns to its page */
    private View title(YoshiArt a, YoshiBook.Place p) {
        LinearLayout o = new LinearLayout(getContext()); o.setOrientation(LinearLayout.VERTICAL); o.setPadding(d(10), d(8), d(10), 0); boolean met = !name(p).equals("?"); int have = live.stars(p.finds), of = p.stars(), left = p.finds.size() - live.finds(p);
        TextView n = text(met ? name(p) : "Not met yet", 1, 32, INK); n.setGravity(Gravity.CENTER); n.setMaxLines(1); n.setEllipsize(TextUtils.TruncateAt.END); o.addView(n, new LinearLayout.LayoutParams(-1, -2)); TextView u = text(p.in == null ? "" : "Chapter " + p.in.no + ": " + a.book.chapter(p.in), 0, 15, FAINT); u.setGravity(Gravity.CENTER); u.setPadding(0, d(3), 0, d(4)); o.addView(u);
        LinearLayout l = new LinearLayout(getContext()); l.setPadding(0, d(6), 0, 0); o.addView(l, new LinearLayout.LayoutParams(-1, 0, 1)); YoshiBook.Find one = best(p); LinearLayout e = new LinearLayout(getContext()); e.setOrientation(LinearLayout.VERTICAL); e.setPadding(d(20), d(26), d(20), d(20)); e.setGravity(Gravity.CENTER);
        if (one != null) { Drawing v = drawing(a, one); v.wash = false; e.addView(v, new LinearLayout.LayoutParams(-1, 0, 1)); TextView t = text(a.book.caption(one), 0, 15.5f, INK); t.setGravity(Gravity.CENTER); t.setMaxLines(3); t.setPadding(0, d(6), 0, 0); e.addView(t); } else { e.addView(image(pic(p.icon), met ? 0 : SEPIA), new LinearLayout.LayoutParams(-1, 0, 1)); TextView t = text(met ? "Nothing written down yet" : "Who might live here?", 0, 15.5f, FAINT); t.setGravity(Gravity.CENTER); e.addView(t); }
        Memo m = new Memo(getContext(), -1.6f); m.addView(e, new LayoutParams(-1, -1)); LinearLayout.LayoutParams mp = new LinearLayout.LayoutParams(d(222), -1); mp.bottomMargin = d(10); l.addView(m, mp);
        LinearLayout g = new LinearLayout(getContext()); g.setOrientation(LinearLayout.VERTICAL); g.setPadding(d(20), d(4), d(4), 0); l.addView(g, new LinearLayout.LayoutParams(0, -1, 1)); LinearLayout r = new LinearLayout(getContext()); r.setGravity(Gravity.CENTER_VERTICAL); g.addView(r); r.addView(stars(have + " / " + of, 24, have >= of ? RED : INK));
        if (p.flowers > 0) { LinearLayout f = new LinearLayout(getContext()); f.setGravity(Gravity.END); String got = live.flowers.get(p.creature); for (int i = 0; i < p.flowers; i++) { ImageView v = image(pic("TU_FlowerIcon00"), 0); boolean in = got != null && i < got.length() && got.charAt(i) == '1'; if (!in) { v.setColorFilter(SEPIA, PorterDuff.Mode.SRC_IN); v.setAlpha(.7f); } v.setContentDescription(in ? "A Smiley Flower" : "A Smiley Flower still to be found"); f.addView(v, new LinearLayout.LayoutParams(d(26), d(26))); } r.addView(f, new LinearLayout.LayoutParams(0, -2, 1)); }
        TextView t = text(left == 0 ? "Every discovery is in the book!" : live.finds(p) + " of " + p.finds.size() + " discoveries", 0, 18, left == 0 ? RED : INK); t.setPadding(d(2), d(7), 0, d(3)); g.addView(t); View q = rule(); g.addView(q, new LinearLayout.LayoutParams(-1, d(12)));
        java.util.List<YoshiBook.Find> all = new java.util.ArrayList<>(); for (java.util.List<java.util.List<YoshiBook.Find>> x : leaves(p)) for (java.util.List<YoshiBook.Find> y : x) all.addAll(y); int per = all.size() > 48 ? 10 : 8;
        for (int i = 0; i < all.size(); i += per) { LinearLayout k = new LinearLayout(getContext()); for (int c = i; c < i + per; c++) { if (c >= all.size()) { k.addView(new View(getContext()), new LinearLayout.LayoutParams(0, 1, 1)); continue; } YoshiBook.Find f = all.get(c); boolean in = live.found.contains(f.id); ImageView v = image(pic(in ? "TU_CompleteMarkIcon00" : "TU_SecretIcon00"), in ? 0 : SEPIA); int z = d(in ? 3 : 7); v.setPadding(z, z, z, z); v.setContentDescription(in ? a.book.caption(f) : "Page of a discovery still to be made"); v.setOnClickListener(w -> { picked = f.id; turn(leafOf(p, f.id)); }); k.addView(v, new LinearLayout.LayoutParams(0, d(38), 1)); } boolean tight = all.size() > per * 6; g.addView(k, new LinearLayout.LayoutParams(-1, tight ? 0 : d(all.size() > per * 4 ? 52 : 41), tight ? 1 : 0)); }
        if (all.size() <= per * 4 && one != null && reads()) { String x = a.book.note(one, 1); if (!x.isEmpty()) g.addView(noted(x, 1.2f), new LinearLayout.LayoutParams(-1, 0, 1)); } return o;
    }
    /** Lines of the book's own script, which nobody can read */
    private ImageView script(String k, int ink) { ImageView i = image(pic(k), ink); i.setScaleType(ImageView.ScaleType.FIT_CENTER); i.setAlpha(.62f); return i; }

    /** A page as the book sets one: two rows, the drawings on a wash of colour with a star and a caption, the small ones side by side and not quite level, a larger one with a note beside it */
    private View leaf(YoshiArt a, java.util.List<java.util.List<YoshiBook.Find>> rows, int no) {
        YoshiBook.Find one = rows.get(0).get(0); if (one.group) return group(a, rows); if (rows.size() == 1 && one.size >= 3) return whole(a, one); LinearLayout o = new LinearLayout(getContext()); o.setOrientation(LinearLayout.VERTICAL); o.setPadding(d(8), d(10), d(8), 0); int n = 0;
        for (java.util.List<YoshiBook.Find> r : rows) {
            LinearLayout l = new LinearLayout(getContext()); o.addView(l, new LinearLayout.LayoutParams(-1, 0, 1)); boolean flip = (no + n++) % 2 == 1; YoshiBook.Find f = r.get(0);
            if (f.size == 2) { View b = beside(a, f, flip), k = entry(a, f); LinearLayout.LayoutParams kp = new LinearLayout.LayoutParams(d(272), -1), bp = new LinearLayout.LayoutParams(0, -1, 1); l.addView(flip ? b : k, flip ? bp : kp); l.addView(flip ? k : b, flip ? kp : bp); continue; }
            for (int i = 0; i < r.size(); i++) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, -1, 1); if (i == 1 == flip) p.bottomMargin = d(14); else p.topMargin = d(10); l.addView(entry(a, r.get(i)), p); } if (r.size() == 1) { View s = margin(f.no); l.addView(s, new LinearLayout.LayoutParams(0, -1, 1)); }
        }
        if (rows.size() == 1) o.addView(margin(no), new LinearLayout.LayoutParams(-1, 0, 1)); return o;
    }
    /** Discoveries that belong together, under the title the book gives them, with its note */
    private View group(YoshiArt a, java.util.List<java.util.List<YoshiBook.Find>> rows) {
        LinearLayout o = new LinearLayout(getContext()); o.setOrientation(LinearLayout.VERTICAL); o.setPadding(d(8), d(12), d(8), 0); YoshiBook.Place p = a.book.places.get(shown); boolean any = false; for (java.util.List<YoshiBook.Find> r : rows) for (YoshiBook.Find f : r) any |= live.found.contains(f.id); String s = a.book.groupTitle(p), w = a.book.groupNote(p);
        TextView t = text(any || hints() == 2 ? s.isEmpty() ? name(p) : s : "What belongs together?", 1, 25, any ? INK : FAINT); t.setGravity(Gravity.CENTER); t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); t.setPadding(d(54), 0, d(54), d(4)); o.addView(t); ImageView u = script("TU_WidgetParts_Text01", FAINT); u.setAlpha(.45f); o.addView(u, new LinearLayout.LayoutParams(-1, d(12)));
        for (java.util.List<YoshiBook.Find> r : rows) { LinearLayout l = new LinearLayout(getContext()); o.addView(l, new LinearLayout.LayoutParams(-1, 0, 1)); for (int i = 0; i < r.size(); i++) { LinearLayout.LayoutParams q = new LinearLayout.LayoutParams(0, -1, 1); if (i == 1) q.topMargin = d(12); else q.bottomMargin = d(8); l.addView(entry(a, r.get(i)), q); } if (r.size() == 1) l.addView(any && !w.isEmpty() && reads() ? noted(w, 1.4f) : margin(3), new LinearLayout.LayoutParams(0, -1, 1)); }
        if (rows.size() == 1) { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER); View m = any && !w.isEmpty() && reads() ? noted(w, -1.2f) : margin(2); l.addView(m, new LinearLayout.LayoutParams(d(330), -1)); LinearLayout.LayoutParams q = new LinearLayout.LayoutParams(-1, d(128)); o.addView(l, q); } return o;
    }
    private Drawing drawing(YoshiArt a, YoshiBook.Find f) { Drawing v = new Drawing(getContext(), a, f); v.setOnClickListener(x -> tap(f)); return v; }
    /** A discovery: its drawing, the star, and what it is */
    private View entry(YoshiArt a, YoshiBook.Find f) {
        LinearLayout l = new LinearLayout(getContext()); l.setOrientation(LinearLayout.VERTICAL); l.setGravity(Gravity.CENTER_HORIZONTAL); l.setPadding(d(4), 0, d(4), 0); l.addView(drawing(a, f), new LinearLayout.LayoutParams(-1, 0, 1)); l.addView(new Flourish(getContext(), f), new LinearLayout.LayoutParams(d(170), d(24)));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.topMargin = d(1); l.addView(written(a, f, f.size == 2 ? 18.5f : 17), p); return l;
    }
    /** Whether the book's script can be read by now: not with hints off */
    private boolean reads() { return hints() > 0; }
    /** Beside a larger drawing: the note on it, or the script nobody can read */
    private View beside(YoshiArt a, YoshiBook.Find f, boolean flip) { String s = live.found.contains(f.id) || hints() == 2 ? a.book.note(f, 1) : ""; return s.isEmpty() || !reads() ? margin(f.no) : noted(s, flip ? -1.5f : 1.3f); }
    /** A note on a piece of paper, held by tape */
    private View noted(String s, float lean) {
        FrameLayout o = new FrameLayout(getContext()); Memo m = new Memo(getContext(), lean); TextView t = text(s, 0, 17.5f, INK); t.setGravity(Gravity.CENTER); t.setLineSpacing(d(3), 1); t.setMaxLines(6); t.setEllipsize(TextUtils.TruncateAt.END); t.setPadding(d(26), d(38), d(26), d(24)); m.addView(t, new LayoutParams(-1, -2, Gravity.CENTER)); m.setMinimumHeight(d(118)); LayoutParams p = new LayoutParams(-1, -2, Gravity.CENTER); p.leftMargin = p.rightMargin = d(8); o.addView(m, p); return o;
    }
    /** A stretch of the page with nothing but the book's script, now and then a butterfly */
    private View margin(int no) {
        LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER); l.setPadding(d(18), d(12), d(18), d(12)); ImageView s = script(new String[] {"TU_Widget_02_LUText00", "TU_Widget_2_LUText00", "TU_Widget_2_RTText00", "TU_Widget_2_RUText00"}[no & 3], SEPIA); l.addView(s, new LinearLayout.LayoutParams(0, d(96), 1)); if (no % 3 == 2) { ImageView b = image(pic("TU_StaffRoll_Character_Butterfly00"), 0); b.setAlpha(.55f); b.setRotation(no % 2 == 0 ? 8 : -10); l.addView(b, new LinearLayout.LayoutParams(d(54), d(54))); } return l;
    }
    /** What stands under a drawing: its caption once it is made, the game's hint once Mr. E was asked for it, else the book's script */
    private View written(YoshiArt a, YoshiBook.Find f, float size) {
        boolean in = live.found.contains(f.id), told = !in && hints() > 0 && asked.contains(f.id); if (in || hints() == 2 || told) { boolean hint = told && hints() != 2; TextView t = text(hint ? a.book.hint(f) : a.book.caption(f), hint ? 0 : 1, hint ? 14.5f : size, in ? INK : FAINT); t.setGravity(Gravity.CENTER); t.setMaxLines(hint ? 3 : 2); t.setEllipsize(TextUtils.TruncateAt.END); t.setMinHeight(d(40)); t.setOnClickListener(v -> tap(f)); return t; }
        LinearLayout l = new LinearLayout(getContext()); l.setOrientation(LinearLayout.VERTICAL); l.setMinimumHeight(d(40)); l.setPadding(d(34), d(4), d(34), 0); for (int i = 0; i < 2; i++) { ImageView s = script("TU_WidgetParts_Text0" + (f.no + i & 3), FAINT); l.addView(s, new LinearLayout.LayoutParams(-1, d(13))); } return l;
    }
    /** A great discovery has a page to itself, the book's script bending round it; so has any that is looked at closely, there with all its notes */
    private View whole(YoshiArt a, YoshiBook.Find f) {
        boolean in = live.found.contains(f.id), seen = in || hints() == 2; FrameLayout o = new FrameLayout(getContext()); for (int i = 0; i < 2; i++) { ImageView e = script(i == 0 ? "TU_Widget_3_LText00" : "TU_Widget_3_RText00", SEPIA); e.setScaleType(i == 0 ? ImageView.ScaleType.FIT_START : ImageView.ScaleType.FIT_END); LayoutParams p = new LayoutParams(d(176), d(310), Gravity.TOP | (i == 0 ? Gravity.START : Gravity.END)); p.topMargin = d(44); p.leftMargin = p.rightMargin = d(8); o.addView(e, p); }
        LinearLayout l = new LinearLayout(getContext()); l.setOrientation(LinearLayout.VERTICAL); l.setGravity(Gravity.CENTER_HORIZONTAL); l.setPadding(d(8), d(12), d(8), 0); o.addView(l, new LayoutParams(-1, -1)); TextView t = text(seen ? a.book.caption(f) : "?", 1, 25, in ? INK : FAINT); t.setGravity(Gravity.CENTER); t.setMaxLines(2); t.setEllipsize(TextUtils.TruncateAt.END); t.setPadding(d(54), 0, d(54), 0); l.addView(t);
        String s = seen ? a.book.note(f, 1) : "", u = seen ? a.book.note(f, 2) : ""; Drawing v = drawing(a, f); l.addView(v, new LinearLayout.LayoutParams(-1, 0, 1)); l.addView(new Flourish(getContext(), f), new LinearLayout.LayoutParams(d(210), d(30)));
        if (!seen) { View w = written(a, f, 18); l.addView(w, new LinearLayout.LayoutParams(d(420), -2)); } else if (reads() && !s.isEmpty()) { LinearLayout w = new LinearLayout(getContext()); w.setGravity(Gravity.CENTER); w.addView(noted(s, -1.3f), new LinearLayout.LayoutParams(0, -2, 1)); if (!u.isEmpty()) w.addView(noted(u, 1.5f), new LinearLayout.LayoutParams(0, -2, 1)); l.addView(w, new LinearLayout.LayoutParams(d(u.isEmpty() ? 330 : 540), -2)); }
        return o;
    }
    /** The star under a drawing, as many as the discovery is worth, between the book's two leaves; an outline before it is made */
    private final class Flourish extends View {
        final YoshiBook.Find f; final boolean in; Flourish(Context c, YoshiBook.Find f) { super(c); this.f = f; in = live.found.contains(f.id); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), y = h / 2, z = h * .98f, all = z * (.82f * f.stars + .1f); Bitmap b = pic("TU_Rank01Ribbon00"), s = pic("TU_Starmark00"); paint.setColorFilter(new PorterDuffColorFilter(in ? DARK : SEPIA, PorterDuff.Mode.SRC_IN)); paint.setAlpha(in ? 225 : 190);
            if (b != null) { int m = Math.round(b.getWidth() * .37f); float e = h * .78f, k = m * e / b.getHeight(); c.drawBitmap(b, new android.graphics.Rect(0, 0, m, b.getHeight()), new RectF(w / 2 - all / 2 - k, y - e / 2, w / 2 - all / 2, y + e / 2), paint); c.drawBitmap(b, new android.graphics.Rect(b.getWidth() - m, 0, b.getWidth(), b.getHeight()), new RectF(w / 2 + all / 2, y - e / 2, w / 2 + all / 2 + k, y + e / 2), paint); }
            if (s != null) for (int i = 0; i < f.stars; i++) { float x = w / 2 + (i - (f.stars - 1) / 2f) * z * .82f; star(c, s, x, y, z, in ? 0xFFB07A1C : SEPIA); star(c, s, x, y, z * .82f, in ? GOLD : PAPER); if (in) star(c, s, x - z * .05f, y - z * .06f, z * .46f, 0xFFFFE08A); } paint.setAlpha(255); paint.setColorFilter(null);
        }
        private void star(Canvas c, Bitmap s, float x, float y, float z, int ink) { paint.setColorFilter(new PorterDuffColorFilter(ink, PorterDuff.Mode.SRC_IN)); paint.setAlpha(255); c.drawBitmap(s, null, new RectF(x - z / 2, y - z / 2, x + z / 2, y + z / 2), paint); }
    }
    /** A torn piece of paper, a little askew, with a strip of tape over its upper edge */
    private final class Memo extends FrameLayout {
        boolean tape = true;
        Memo(Context c, float lean) { super(c); setWillNotDraw(false); setRotation(lean); setClipToPadding(false); }
        @Override protected void onDraw(Canvas c) { float w = getWidth(), h = getHeight(); Bitmap b = pic("TU_SensorCustomize_Memo00"); if (b == null) return; RectF r = new RectF(d(3), d(9), w - d(3), h - d(2)); paint.setColorFilter(new PorterDuffColorFilter(0xFF3A2414, PorterDuff.Mode.SRC_IN)); paint.setAlpha(46); r.offset(d(2), d(3)); c.drawBitmap(b, null, r, paint); r.offset(-d(2), -d(3)); paint.setColorFilter(null); paint.setAlpha(255); c.drawBitmap(b, null, r, paint); }
        @Override protected void dispatchDraw(Canvas c) { super.dispatchDraw(c); Bitmap t = pic("TU_SensorCustomize_Tape00"); if (t == null || !tape) return; float w = getWidth(), k = Math.min(d(92), w * .42f), h = k * t.getHeight() / t.getWidth(); paint.setColorFilter(null); paint.setAlpha(235); c.drawBitmap(t, null, new RectF(w / 2 - k / 2, -h * .12f, w / 2 + k / 2, h * .88f), paint); paint.setAlpha(255); }
    }
    private void tap(YoshiBook.Find f) {
        boolean in = live.found.contains(f.id); if (!in && hints() == 0) return; picked = f.id; if (!in) { asked.add(f.id); prefs.edit().putStringSet("asked", new java.util.HashSet<>(asked)).apply(); build(); say(f); return; }
        close(); FrameLayout o = new FrameLayout(getContext()); Bitmap b = pic("TU_MainBase00"); if (b != null) o.setBackground(new android.graphics.drawable.BitmapDrawable(getResources(), b)); else o.setBackgroundColor(PAPER); LayoutParams wp = new LayoutParams(-1, -1); wp.bottomMargin = d(24); o.addView(whole(YoshiArt.ready, f), wp); String k = kin(f); { TextView t = text((k != null ? "Goes with: " + k + "   \u00b7   " : "") + "Tap to go back", 0, 15, FAINT); t.setGravity(Gravity.CENTER); t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); t.setPadding(d(20), 0, d(20), d(4)); o.addView(t, new LayoutParams(-1, -2, Gravity.BOTTOM)); }
        o.setOnClickListener(v -> close()); quiet(o); LayoutParams p = new LayoutParams(-1, -1); p.bottomMargin = d(44); note.addView(o, p); note.setLayoutParams(new LayoutParams(-1, -1)); note.setVisibility(VISIBLE); o.setAlpha(0); o.animate().alpha(1).setDuration(160).start();
    }
    private static void quiet(ViewGroup g) { for (int i = 0; i < g.getChildCount(); i++) { View v = g.getChildAt(i); v.setOnClickListener(null); v.setClickable(false); if (v instanceof ViewGroup) quiet((ViewGroup) v); } }
    private String kin(YoshiBook.Find f) { YoshiArt a = YoshiArt.ready; for (String k : f.kin) if (live.found.contains(k) && a.book.finds.get(k) != null && !k.equals(f.id)) return a.book.caption(a.book.finds.get(k)); return null; }

    /** A number and the book's star */
    private View stars(String s, float size, int ink) { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); l.addView(text(s, 1, size, ink)); l.addView(image(pic("TU_StarSmallIcon00"), ink), new LinearLayout.LayoutParams(d(size * 1.25f), d(size * 1.25f))); return l; }

    /** One discovery's drawing. A new one is drawn before the player's eyes: its lines first, from the left, then its colours. One still to be made is a ring with a question mark, its shadow with hints on, or a faded sketch when everything is shown */
    private final class Drawing extends View {
        final YoshiArt.Art b; final YoshiBook.Find f; final boolean in; boolean wash = true;
        Drawing(Context c, YoshiArt a, YoshiBook.Find f) { super(c); this.f = f; in = live.found.contains(f.id); b = seen(f) ? a.art(f) : null; setContentDescription(in ? a.book.caption(f) : "A discovery still to be made"); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), s = Math.min(w, h), x = (w - s) / 2, y = (h - s) / 2; RectF r = new RectF(x, y, x + s, y + s); Bitmap g = wash ? pic("TU_MissionSilhouetteBase02") : null; if (g != null) { float z = s * .5f; c.save(); c.rotate(f.no * 77 % 360, w / 2, h / 2); paint.setColorFilter(new PorterDuffColorFilter(SEPIA, PorterDuff.Mode.SRC_IN)); paint.setAlpha(in ? 120 : 75); c.drawBitmap(g, null, new RectF(w / 2 - z, h / 2 - z, w / 2 + z, h / 2 + z), paint); c.restore(); } paint.setAlpha(255); paint.setColorFilter(null);
            if (b != null && in) {
                float t = f.id.equals(fresh) ? (android.os.SystemClock.uptimeMillis() - freshAt) / 1000f : 9; if (t < 3) {
                    if (b.ink != null) { c.save(); android.graphics.Path q = new android.graphics.Path(); float to = x + s * 1.35f * Math.min(1, t / 1.5f); q.moveTo(x, y); q.lineTo(to, y); q.lineTo(to - s * .35f, y + s); q.lineTo(x, y + s); q.close(); c.clipPath(q); paint.setColor(INK); c.drawBitmap(b.ink, null, r, paint); paint.setColor(0xFF000000); c.restore(); }
                    paint.setAlpha(Math.round(255 * Math.max(0, Math.min(1, (t - 1.3f) / 1.3f)))); postInvalidateOnAnimation(); }
                c.drawBitmap(b.whole, null, r, paint); paint.setAlpha(255);
            } else if (b != null && hints() == 1) {   // its shadow, and the mark
                Bitmap q = pic("TU_SecretIcon00"); boolean on = f.id.equals(picked); paint.setColorFilter(new PorterDuffColorFilter(SEPIA, PorterDuff.Mode.SRC_IN)); paint.setAlpha(on ? 190 : 125); c.drawBitmap(b.whole, null, r, paint); paint.setColorFilter(null); paint.setAlpha(on ? 235 : 170); float z = d(34), cx = w / 2, cy = h / 2; if (q != null) c.drawBitmap(q, null, new RectF(cx - z / 2, cy - z / 2, cx + z / 2, cy + z / 2), paint); paint.setAlpha(255);
            } else if (b != null) {
                android.graphics.ColorMatrix m = new android.graphics.ColorMatrix(); m.setSaturation(0); android.graphics.ColorMatrix k = new android.graphics.ColorMatrix(new float[] {.55f, 0, 0, 0, 100, 0, .48f, 0, 0, 72, 0, 0, .36f, 0, 40, 0, 0, 0, 1, 0}); k.preConcat(m); paint.setColorFilter(new android.graphics.ColorMatrixColorFilter(k)); paint.setAlpha(120); c.drawBitmap(b.whole, null, r, paint); paint.setColorFilter(null); paint.setAlpha(255);
            } else {
                Bitmap k = pic("TU_AchievementTypeImage00"), q = pic(in ? "TU_CheckMarkIcon00" : "TU_SecretIcon00"); float z = Math.min(s, d(108)), cx = w / 2, cy = h / 2; paint.setAlpha(in ? 255 : f.id.equals(picked) ? 235 : 150); if (k != null) c.drawBitmap(k, null, new RectF(cx - z / 2, cy - z / 2, cx + z / 2, cy + z / 2), paint); z *= .4f; if (q != null) c.drawBitmap(q, null, new RectF(cx - z / 2, cy - z / 2, cx + z / 2, cy + z / 2), paint); paint.setAlpha(255);
            }
        }
    }
    private static void redraw(View v) { v.invalidate(); if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) redraw(((ViewGroup) v).getChildAt(i)); }
    /** Mr. E speaks: the game's own hint for what is still to be found, or the caption of what was */
    private void say(YoshiBook.Find f) {
        YoshiArt a = YoshiArt.ready; close(); boolean in = live.found.contains(f.id); LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); l.setPadding(d(26), d(16), d(30), d(18));
        Memo g = new Memo(getContext(), 0); g.tape = false; g.addView(l, new LayoutParams(-1, -2, Gravity.CENTER_VERTICAL)); l.addView(image(pic(in ? "TU_ZukanTalkFace_Smile00" : "TU_ZukanTalkFace_Neutral00"), 0), new LinearLayout.LayoutParams(d(92), d(92)));
        LinearLayout w = new LinearLayout(getContext()); w.setOrientation(LinearLayout.VERTICAL); w.setPadding(d(12), 0, 0, 0); l.addView(w, new LinearLayout.LayoutParams(0, -2, 1)); String s = in ? a.book.caption(f) : a.book.hint(f); TextView t = text(s.isEmpty() ? "Hmm\u2026 my pages say nothing about this one." : s, 0, 20, INK); t.setLineSpacing(d(3), 1); w.addView(t);
        if (!in && hints() == 2) { TextView u = text(a.book.caption(f), 0, 16, FAINT); u.setPadding(0, d(6), 0, 0); w.addView(u); }
        if (!in) for (String k : f.kin) if (live.found.contains(k) && a.book.finds.get(k) != null) { TextView u = text("Goes with: " + a.book.caption(a.book.finds.get(k)), 0, 15, FAINT); u.setPadding(0, d(6), 0, 0); w.addView(u); break; }
        l.setOnClickListener(v -> { picked = null; close(); redraw(page); }); LayoutParams p = new LayoutParams(-1, -2); p.setMargins(d(8), d(6), d(8), d(44)); note.addView(g, p);
        for (java.util.List<java.util.List<YoshiBook.Find>> x : leaves(a.book.places.get(f.creature))) if (x.size() == 2 && x.get(1).contains(f)) note.setLayoutParams(new LayoutParams(-1, -2, Gravity.TOP)); note.setVisibility(VISIBLE);   // (never over the discovery it is about)
        if (in) postDelayed(() -> { if (g.getParent() == note) close(); }, 9000);
    }

    private void contents(YoshiArt a) {
        page.setGravity(Gravity.TOP); int have = live.stars(a.book.finds.values()); YoshiBook.Chapter next = null; for (YoshiBook.Chapter c : a.book.chapters) if (c.no > 1 && c.need > have && next == null) next = c;
        LinearLayout h = new LinearLayout(getContext()); h.setGravity(Gravity.CENTER_VERTICAL); h.setPadding(d(28), 0, d(28), 0); page.addView(h, new LinearLayout.LayoutParams(-1, d(58))); h.addView(stars("" + have, 29, INK)); int flowers = 0, of = 0; for (YoshiBook.Place p : a.book.places.values()) { flowers += live.flowers(p); of += p.flowers; }
        ImageView f = image(pic("TU_FlowerIcon00"), 0); LinearLayout.LayoutParams fp = new LinearLayout.LayoutParams(d(30), d(30)); fp.leftMargin = d(18); fp.rightMargin = d(6); h.addView(f, fp); h.addView(text(flowers + " / " + of, 1, 20, INK));
        TextView n = text(next == null ? "The whole book is open" : "Chapter " + next.no + " opens in " + (next.need - have) + " more", 0, 17, FAINT); n.setGravity(Gravity.END); h.addView(n, new LinearLayout.LayoutParams(0, -2, 1)); page.addView(rule(), new LinearLayout.LayoutParams(-1, d(14)));
        ScrollView s = new ScrollView(getContext()); s.setVerticalScrollBarEnabled(false); LinearLayout g = new LinearLayout(getContext()); g.setOrientation(LinearLayout.VERTICAL); g.setPadding(0, d(4), 0, d(10)); s.addView(g); page.addView(s, new LinearLayout.LayoutParams(-1, 0, 1)); View now = null;
        for (YoshiBook.Chapter c : a.book.chapters) { boolean open = have >= c.need || c.no == 1 || c.id.equals(live.chapter); View v = chapter(a, c, open); g.addView(v); if (c.id.equals(live.chapter)) now = v; } page.addView(foot(), new LinearLayout.LayoutParams(-1, d(42))); if (now != null) { View v = now; s.addOnLayoutChangeListener(new View.OnLayoutChangeListener() { @Override public void onLayoutChange(View q, int x0, int y0, int x1, int y1, int a0, int b0, int a1, int b1) { s.removeOnLayoutChangeListener(this); s.scrollTo(0, Math.max(0, v.getTop() - d(8))); } }); }
    }
    /** Round corners by a path: an outline's clip is the GPU's alone, and the CPU draws this screen (CoverActivity.byGpu) */
    private static final class Rounded extends FrameLayout {
        private final android.graphics.Path way = new android.graphics.Path(); private final float r;
        Rounded(Context c, float r) { super(c); this.r = r; }
        @Override protected void onSizeChanged(int w, int h, int ow, int oh) { super.onSizeChanged(w, h, ow, oh); way.reset(); way.addRoundRect(0, 0, w, h, r, r, android.graphics.Path.Direction.CW); }
        @Override protected void dispatchDraw(Canvas c) { int s = c.save(); c.clipPath(way); super.dispatchDraw(c); c.restoreToCount(s); }
    }
    private View chapter(YoshiArt a, YoshiBook.Chapter c, boolean open) {
        LinearLayout v = new LinearLayout(getContext()); v.setOrientation(LinearLayout.VERTICAL); v.setPadding(d(6), d(6), d(6), d(8)); FrameLayout t = new Rounded(getContext(), d(12)); v.addView(t, new LinearLayout.LayoutParams(-1, d(open ? 62 : 46))); ImageView b = image(pic(open ? c.open : c.closed), 0); b.setScaleType(ImageView.ScaleType.CENTER_CROP); b.setAlpha(open ? 1 : .8f);
        t.addView(b, new LayoutParams(-1, -1));
        TextView n = text("Chapter " + c.no + (open || hints() == 2 ? ": " + a.book.chapter(c) : ""), 1, open ? 23 : 18, open ? 0xFFFFF8E4 : INK); if (open) n.setShadowLayer(d(4), 0, d(1), 0xFF2A1606); t.addView(n, at(Gravity.CENTER_VERTICAL | Gravity.START)); int have = 0, of = 0; for (YoshiBook.Place p : c.places) { have += live.stars(p.finds); of += p.stars(); }
        LinearLayout st = (LinearLayout) stars(open ? have + " / " + of : "opens at " + c.need, open ? 19 : 16, open ? 0xFFFFF8E4 : INK); if (open) ((TextView) st.getChildAt(0)).setShadowLayer(d(4), 0, d(1), 0xFF2A1606); t.addView(st, at(Gravity.CENTER_VERTICAL | Gravity.END)); if (!open && hints() != 2) return v;
        LinearLayout r = new LinearLayout(getContext()); r.setPadding(0, d(6), 0, 0); v.addView(r);
        for (YoshiBook.Place p : c.places) {
            LinearLayout k = new LinearLayout(getContext()); k.setOrientation(LinearLayout.VERTICAL); k.setGravity(Gravity.CENTER_HORIZONTAL); String w = name(p); ImageView i = image(pic(p.icon), w.equals("?") ? SEPIA : 0); k.addView(i, new LinearLayout.LayoutParams(d(56), d(56))); TextView q = text(w, 0, 13.5f, INK); q.setMaxLines(1); q.setEllipsize(TextUtils.TruncateAt.END); q.setGravity(Gravity.CENTER); k.addView(q);
            k.addView(new Bar(getContext(), live.finds(p) / (float) Math.max(1, p.finds.size())), new LinearLayout.LayoutParams(d(62), d(12))); if (p.creature.equals(at)) { android.graphics.drawable.GradientDrawable g = new android.graphics.drawable.GradientDrawable(); g.setColor(0x1CB4371A); g.setCornerRadius(d(14)); g.setStroke(d(1.5f), RED); k.setBackground(g); k.setPadding(0, d(3), 0, d(4)); } k.setOnClickListener(x -> show(p.creature)); k.setContentDescription(w); r.addView(k, new LinearLayout.LayoutParams(0, -2, 1));
        }
        return v;
    }
    private LayoutParams at(int g) { LayoutParams p = new LayoutParams(-2, -2, g); p.leftMargin = p.rightMargin = d(14); return p; }
    private final class Bar extends View {
        final float of; Bar(Context c, float of) { super(c); this.of = of; }
        @Override protected void onDraw(Canvas c) { float h = d(6), y = d(4), w = getWidth(); paint.setColorFilter(null); paint.setColor(0x558D6C45); c.drawRoundRect(0, y, w, y + h, h / 2, h / 2, paint); if (of > 0) { paint.setColor(of >= 1 ? RED : 0xFF6E9A34); c.drawRoundRect(0, y, Math.max(h, w * of), y + h, h / 2, h / 2, paint); } paint.setColor(0xFF000000); }
    }
}
