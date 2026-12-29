// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * ELDEN RING's second screen: the game's own pause menu, open beside the game. The world map is what lies there (painted in as far as the player's map fragments go, with the player on it, the guidance
 * of grace and the game's stamps); the framed pictures at the foot turn it to the road, the bag, the equipment and the settings. What the player has is read from the save as the game writes it
 * (EldenState), so nothing is typed in here. Every letter and picture comes from the player's own copy (EldenArt); without them plain shapes stand in. The map is one view that stays: a tap never moves it
 */
final class EldenCompanionView extends FrameLayout {
    static final int GOLD = 0xFFC9AF74, LIT = 0xFFEBD9A6, TEXT = 0xFFD9D2C2, SOFT = 0xFF9A917E, DIM = 0xFF5E584B, NIGHT = 0xFF0C0B09, RED = 0xFFB4553F;
    static final int MAP = 0, ROAD = 1, BOOK = 2, BAG = 3, SELF = 4, SYSTEM = 5;
    private static final String[] NAME = {"Map", "Grace", "Records", "Inventory", "Status", "System"};
    private static final String[] FACE = {"MENU_FL_Map.png", "MENU_FL_BonFire.png", "MENU_FL_Magic.png", "MENU_FL_Inventory.png", "MENU_FL_Status.png", "MENU_FL_Sysytem.png"};
    private static final String[] REALMS = {"M00", "M01", "M10"}, REALM_NAMES = {"The Lands Between", "Below the ground", "The Land of Shadow"};
    // The bag's shelves, with the game's own small signs
    private static final String[] SHELF = {"Goods", "Weapons", "Armour", "Talismans", "Ashes of War", "Strengthen"};
    private static final char[] SHELF_KIND = {'g', 'w', 'p', 't', 'a', ' '};
    private static final String[] SHELF_SIGN = {"MENU_Tab_00.png", "MENU_Tab_07.png", "MENU_Tab_10.png", "MENU_Tab_17.png", "MENU_Tab_15.png", "MENU_Tab_38.png"};

    private final String titleId; private final SharedPreferences prefs; private final float dp;
    private final Set<String> done = new HashSet<>(), told = new HashSet<>(), checked = new HashSet<>(), visited = new HashSet<>();
    private final List<String> marks = new ArrayList<>(), journal = new ArrayList<>();
    private final World world; private final Leaf leaf; private final Herald herald; private final LinearLayout foot, card; private final Sign[] signs = new Sign[NAME.length];
    private final ExecutorService artExec = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "eld-art"); t.setPriority(Thread.MIN_PRIORITY); return t; });
    private final Map<String, Bitmap> pics = new HashMap<>(); private final Set<String> asked = new HashSet<>();
    private final float[] rate = new float[8]; private TextView fpsText;

    // What the pages after the map know: the guide, the records, what they are turned to, and the place the player follows
    private EldenGuide guide; private EldenBook book; private EldenGuide.Entry story; private char chapter; private int record = -1, sift; private EldenBook.Entry thing; private EldenWorld.Spot goal; private boolean showGraces, showFoes; private final Set<String> names = new HashSet<>();
    private int tab, shelf, chosen = -1, lastLevel, polls; private char chosenKind; private String land = "", realm = "M00", stamp = ""; private long saveTime;
    private Set<String> hadGoods; EldenState live;

    private final Runnable tick = new Runnable() { @Override public void run() {
        if (fpsText != null) fpsText.setText(Native.fps(rate) ? Math.round(rate[3] == 1 ? rate[1] : rate[0]) + " fps" : "");
        if ((polls++ & 1) == 0) pollSave();
        if (polls % 20 == 5) askItems();
        postDelayed(this, 1000);
    } };

    EldenCompanionView(Context c, String titleId) {
        super(c); this.titleId = titleId; prefs = c.getSharedPreferences("elden_companion", Context.MODE_PRIVATE); dp = getResources().getDisplayMetrics().density;
        done.addAll(prefs.getStringSet(key("done"), new HashSet<>())); checked.addAll(prefs.getStringSet(key("checked"), new HashSet<>())); visited.addAll(prefs.getStringSet(key("visited"), new HashSet<>()));
        lastLevel = prefs.getInt(key("logged_lv"), 0);
        for (String m : prefs.getString(key("marks"), "").split("\n")) if (m.split("\t").length >= 2) marks.add(m);
        for (String j : prefs.getString(key("journal"), "").split("\n")) if (j.split("\t").length >= 2) journal.add(j);
        String r = prefs.getString(key("realm"), "M00"); for (String x : REALMS) if (x.equals(r)) realm = r;
        try { guide = EldenGuide.of(EldenArt.asset(c, "companion/elden_guide.txt")); } catch (java.io.IOException e) { guide = EldenGuide.of(""); }
        showGraces = prefs.getBoolean(key("lay_g"), true); showFoes = prefs.getBoolean(key("lay_f"), false); names.addAll(prefs.getStringSet(key("names"), new HashSet<>()));
        String[] go = prefs.getString(key("goal"), "").split("\t"); if (go.length == 4) try { goal = new EldenWorld.Spot(); goal.name = go[0]; goal.realm = go[1]; goal.u = Float.parseFloat(go[2]); goal.v = Float.parseFloat(go[3]); } catch (NumberFormatException e) { goal = null; }
        setBackgroundColor(NIGHT); setMotionEventSplittingEnabled(false);
        world = new World(c); addView(world, new LayoutParams(-1, -1));
        leaf = new Leaf(c); leaf.setVisibility(GONE); addView(leaf, new LayoutParams(-1, -1));
        card = new LinearLayout(c); card.setOrientation(LinearLayout.VERTICAL); card.setVisibility(GONE); LayoutParams p = new LayoutParams(-1, -2, Gravity.BOTTOM); p.bottomMargin = d(FOOT); addView(card, p);
        foot = new LinearLayout(c) {
            private final Paint q = new Paint(); { setWillNotDraw(false); }
            @Override protected void onDraw(Canvas k) { float h = getHeight(); q.setShader(new LinearGradient(0, 0, 0, h, new int[] {0, 0xC00C0B09, 0xF20C0B09}, new float[] {0, 0.35f, 1}, Shader.TileMode.CLAMP)); k.drawRect(0, 0, getWidth(), h, q); }
        };
        foot.setGravity(Gravity.CENTER); foot.setPadding(d(8), d(14), d(8), d(4)); foot.setClickable(true);
        for (int i = 0; i < NAME.length; i++) { final int t = i; signs[i] = new Sign(c, NAME[i], FACE[i]); signs[i].setOnClickListener(v -> open(t)); foot.addView(signs[i], new LinearLayout.LayoutParams(0, -1, 1)); }
        addView(foot, new LayoutParams(-1, d(FOOT + 14), Gravity.BOTTOM));
        herald = new Herald(c); addView(herald, new LayoutParams(-1, -1));
        open(MAP);
    }
    private static final int FOOT = 74;

    private String key(String k) { return "eld_" + k + "@" + titleId; }
    private int d(float x) { return Math.round(x * dp); }
    private boolean all() { return prefs.getInt(key("show"), 0) == 1; }
    /** Turn to a page. The one open tapped again: back to its beginning (the map: back to the player) */
    void open(int t) {
        boolean again = t == tab && leaf.getChildCount() > 0; if (t == MAP && tab == MAP) world.home(true);
        tab = t; land = ""; chapter = 0; story = null; record = -1; thing = null; chosen = -1; if (again) leaf.top = 0; putDown(); show(true);
    }
    void land(String id) { tab = ROAD; land = id; chapter = 0; story = null; putDown(); show(true); }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow(); tick.run(); Context c = getContext();
        artExec.execute(() -> { boolean had = EldenArt.ready != null; EldenArt a = EldenArt.load(c, titleId); if (a == null) return; a.compendium(); if (!had) post(this::dress); else post(world::paint); });
    }
    /** The game's letters and pictures are there: everything again with them */
    void dress() { asked.clear(); for (Sign s : signs) s.invalidate(); world.paint(); world.invalidate(); show(false); }
    @Override protected void onDetachedFromWindow() { removeCallbacks(tick); super.onDetachedFromWindow(); }
    private void askItems() {
        EldenArt a = EldenArt.ready; if (a == null || a.items != null && a.world != null || live == null || itemTries > 20) return; itemTries++;
        artExec.execute(() -> { boolean had = a.items != null; if (a.items(getContext()) != null && !had) post(() -> { if (tab == BAG || tab == SELF) show(false); }); if (a.items != null && a.world == null && a.world(getContext()) != null) post(() -> { if (live != null) apply(live); }); });
    }
    private int itemTries;

    /** A picture of the game's, null until it has come (then `then` runs) or when there is none */
    private Bitmap pic(String name, Runnable then) {
        Bitmap b = pics.get(name); if (b != null) return b;
        EldenArt a = EldenArt.ready; if (a == null || !a.hasSprite(name)) return null;
        if (asked.add(name)) artExec.execute(() -> { Bitmap x = a.sprite(name); if (x == null) post(() -> { none.add(name); waiting.remove(name); }); else post(() -> { if (pics.size() > 420) { pics.clear(); asked.clear(); } pics.put(name, x); then.run(); invalidateAll(name); }); });
        else if (!none.contains(name)) waiting.computeIfAbsent(name, k -> new ArrayList<>()).add(then);
        return null;
    }
    private final Map<String, List<Runnable>> waiting = new HashMap<>(); private final Set<String> none = new HashSet<>();   // (none: named by the game, but not a picture that can be read)
    private void invalidateAll(String name) { List<Runnable> l = waiting.remove(name); if (l != null) for (Runnable r : l) r.run(); }

    // ---- what the save says
    private void pollSave() {
        Context c = getContext();
        String chosen = Prefs.folder(c, "save_" + titleId);
        String saveRoot = chosen == null ? Prefs.folder(c, "save_root") : null;
        File base = chosen != null ? new File(chosen) : saveRoot != null ? new File(saveRoot, titleId) : AppStorage.save(c, titleId);
        File dir = Users.activeSave(c, base); if (dir == null) return;
        artExec.execute(() -> {
            File f = EldenState.activeSlotFile(dir); if (f == null) return; long t = f.lastModified(); if (t == saveTime && live != null) return;
            EldenState s = EldenState.read(dir); if (s != null) { saveTime = t; post(() -> apply(s)); }
        });
    }
    void apply(EldenState s) {
        EldenState was = live; boolean first = was == null, news = false; live = s; stand(s);
        Set<String> have = new HashSet<>(); for (int g : s.goods.keySet()) have.add("g" + g); for (int g : s.weapons) have.add("w" + g / 100 * 100); for (int g : s.ownedTalismans) have.add("t" + g); for (int g : s.ownedArmour) have.add("p" + g); for (int g : s.ownedAshes) have.add("a" + g);
        if (lastLevel != 0 && s.level > lastLevel) { log("Level " + s.level); news = true; }
        if (s.level != lastLevel) { lastLevel = s.level; prefs.edit().putInt(key("logged_lv"), s.level).apply(); }
        if (!s.placeLabel.isEmpty() && !s.landId.isEmpty() && (first || !s.placeLabel.equals(was.placeLabel))) { herald.place(s.placeLabel); if (visited.add(s.placeLabel)) { log(s.placeLabel); news = true; } }
        for (String w : s.whetblades) if (checked.add(w)) news = true;
        for (String b : s.bellBearings) if (checked.add(b)) news = true;
        for (String id : s.autoBosses) if (done.add(id)) {
            EldenLands.Foe f = EldenLands.foe(id); if (f != null) { log(f.name + " felled"); if (!first) herald.felled(f.name); }
            for (EldenLands.Step st : EldenLands.ROAD) if (id.equals(st.foe)) done.add("step." + st.id); news = true;
        }
        if (!first) for (String r : s.greatRunesRestored) if (!was.greatRunesRestored.contains(r)) herald.say("GREAT RUNE RESTORED", GOLD);
        if (hadGoods != null) for (String h : have) if (!hadGoods.contains(h)) herald.found(h.charAt(0), Integer.parseInt(h.substring(1)));
        hadGoods = have;
        if (first || !s.realm.equals(was.realm)) if (s.onMap) realm(s.realm);
        if (s.onMap) prefs.edit().putString(key("at"), s.realm + "\t" + s.mapU + "\t" + s.mapV).apply();
        for (int g : s.goods.keySet()) news |= saw('g', g); for (int g : s.chestGoods) news |= saw('g', g); for (int g : s.ownedWeapons) news |= saw('w', g / 10000 * 10000);
        for (EldenGuide.Entry e : guide.all) for (EldenGuide.Step t : e.steps) if (!done.contains(t.id) && EldenGuide.sees(t, names, done)) { done.add(t.id); news = true; }
        write(); if (news) keep(); world.follow(first); world.paint(); if (tab != MAP) show(false);
    }
    /** Where a cave or a castle is in the world outside, once the game's table for it is there; and the name of what is near */
    private void stand(EldenState s) {
        EldenArt a = EldenArt.ready; EldenWorld w = a == null ? null : a.world; if (w == null || s.placed || !s.hasCoords) return; s.placed = true; EldenWorld.Spot x = new EldenWorld.Spot(); w.put(x, s.area, s.block, s.region, s.x, s.z); if (x.realm.isEmpty() || s.area == 11 && s.block == 10) return;
        s.realm = x.realm; s.mapU = x.u; s.mapV = x.v; s.onMap = true; String n = w.around(x); if (!n.isEmpty()) s.placeLabel = n.startsWith("Near ") ? n.substring(5) : n.startsWith("Around ") ? n.substring(7) : n;
        if (s.lostMap != null) { EldenWorld.Spot l = new EldenWorld.Spot(); w.put(l, s.lostMap[0], s.lostMap[1], s.lostMap[2], s.lostX, s.lostZ); s.lost = l; }
    }
    private boolean saw(char kind, int id) { String n = called(kind, id); return !n.isEmpty() && names.add(n); }
    /** The records written anew: off the main thread, a few thousand things */
    private void write() {
        EldenArt a = EldenArt.ready; EldenArt.Compendium c = a == null ? null : a.compendiumNow(); if (c == null || a.world == null || a.items == null) return; EldenState s = live; Set<String> d = new HashSet<>(done);
        artExec.execute(() -> { Map<Character, Map<Integer, String>> n = new HashMap<>(); EldenBook b = EldenBook.of(a.world, a.items, k -> n.computeIfAbsent(k, x -> { Map<Integer, String> m = new HashMap<>(); for (EldenArt.LoreItem i : c.all(k).values()) m.put(i.id, i.name); return m; }), s, d);
            post(() -> { EldenBook was = book; book = b; if (was != null && live != null) for (EldenBook.Shelf x : b.shelves) for (EldenBook.Shelf y : was.shelves) if (x.name.equals("Sites of Grace") && y.name.equals(x.name) && x.done == y.done + 1) herald.say("LOST GRACE DISCOVERED", 0xFFE5C56A);
                if (goal instanceof EldenWorld.Foe && live != null && live.flag(goal.flag)) goal(null); if (thing != null) for (EldenBook.Shelf x : b.shelves) for (EldenBook.Entry e : x.all) if (e.key.equals(thing.key) && x.name.equals(b.shelves.get(Math.max(0, Math.min(record, b.shelves.size() - 1))).name)) thing = e; if (record >= b.shelves.size()) record = -1; if (listing != null && tab == BOOK && record >= 0) listAt = Math.max(1, listing.getFirstVisiblePosition()); world.invalidate(); if (tab == BOOK && !(record < 0 && thing != null)) show(false); }); });
    }
    private void goal(EldenWorld.Spot x) { goal = x; prefs.edit().putString(key("goal"), x == null ? "" : x.name.replace('\t', ' ') + "\t" + x.realm + "\t" + x.u + "\t" + x.v).apply(); world.invalidate(); }
    /** To the map, to a place, and the light leans there from now on */
    private void lead(EldenWorld.Spot x, String name) { EldenWorld.Spot g = new EldenWorld.Spot(); g.name = name; g.realm = x.realm; g.u = x.u; g.v = x.v; goal(g); open(MAP); realm(x.realm); world.go(x.u, x.v); goalCard(); }
    private void goalCard() { putDown(); LinearLayout l = hold(), r = row(), t = column(); t.addView(text(goal.name, 18, LIT)); t.addView(text(away(goal), 13.5f, SOFT), at(-1, -2, d(3))); r.addView(t, wide(1, 0)); r.addView(word("Let it go", GOLD, () -> { goal(null); putDown(); })); l.addView(r); }
    /** How far, in the game's own lengths, and which way */
    private String away(EldenWorld.Spot x) {
        if (live == null || !live.onMap || !live.realm.equals(x.realm)) return x.realm.equals("M01") ? "Below the ground" : x.realm.equals("M10") ? "In the Land of Shadow" : "The light leans there now"; float a = (x.u - live.mapU) * 45 * 256, b = (x.v - live.mapV) * 45 * 256; int m = Math.round((float) Math.hypot(a, b) / 10) * 10; if (m < 60) return "Right here";
        String[] w = {"east", "southeast", "south", "southwest", "west", "northwest", "north", "northeast"}; return "About " + n(m) + " m " + w[(int) Math.round(Math.atan2(b, a) / (Math.PI / 4)) & 7];
    }
    private EldenWorld.Spot find(EldenGuide.Step s) {
        if (!s.map.isEmpty()) { String[] f = s.map.split(" "); EldenWorld.Spot x = new EldenWorld.Spot(); x.realm = f[0]; x.u = EldenLands.across(Float.parseFloat(f[1])); x.v = EldenLands.down(Float.parseFloat(f[2])); return x; }
        EldenArt a = EldenArt.ready; if (a == null || a.world == null) return null; EldenWorld.Spot x = s.at.isEmpty() ? null : a.world.called(s.at); if (x == null) for (EldenWorld.Foe f : a.world.foes) if (s.foe.contains(f.known) && !f.realm.isEmpty()) return f; return x;
    }

    private void realm(String r) { if (realm.equals(r)) return; realm = r; prefs.edit().putString(key("realm"), r).apply(); world.other(); }
    private void log(String what) { journal.add(0, what + "\t" + System.currentTimeMillis() / 1000); while (journal.size() > 80) journal.remove(journal.size() - 1); }
    private void keep() {
        prefs.edit().putStringSet(key("done"), new HashSet<>(done)).putStringSet(key("checked"), new HashSet<>(checked)).putStringSet(key("visited"), new HashSet<>(visited)).putStringSet(key("names"), new HashSet<>(names)).putString(key("marks"), String.join("\n", marks)).putString(key("journal"), String.join("\n", journal)).apply();
    }
    /** The road's world: the shadow's once the player is there, or has beaten what opens it and nothing is left on the other */
    private boolean shadow() { return live != null && live.realm.equals("M10") && live.onMap || EldenLands.next(done, false) == null; }
    private boolean knows(EldenLands.Land x) { return all() || EldenLands.open(x, done) || told.contains(x.id); }

    // ---- letters and lines
    private static Typeface face() { EldenArt a = EldenArt.ready; return a != null && a.plain != null ? a.plain : Typeface.create(Typeface.SERIF, Typeface.NORMAL); }
    private static Typeface mapFace() { EldenArt a = EldenArt.ready; return a != null && a.map != null ? a.map : face(); }
    private TextView text(String s, float size, int color) {
        TextView t = new TextView(getContext()); t.setText(s); t.setTextSize(size); t.setTextColor(color); t.setTypeface(face()); t.setIncludeFontPadding(false); t.setShadowLayer(d(2), 0, d(1), 0xC0000000); return t;
    }
    private LinearLayout row() { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); return l; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(getContext()); l.setOrientation(LinearLayout.VERTICAL); return l; }
    private static LinearLayout.LayoutParams at(int w, int h, int top) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(w, h); p.topMargin = top; return p; }
    private static LinearLayout.LayoutParams wide(float w, int left) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, -2, w); p.leftMargin = left; return p; }
    private static String n(long v) { return String.format(Locale.US, "%,d", v); }
    private static void diamond(Canvas c, float x, float y, float r, Paint q) { Path p = new Path(); p.moveTo(x, y - r); p.lineTo(x + r, y); p.lineTo(x, y + r); p.lineTo(x - r, y); p.close(); c.drawPath(p, q); }
    /** The bar of light the game lays under what is chosen */
    private void light(Canvas c, float w, float h, Paint q, int much) {
        q.setShader(new LinearGradient(0, 0, w, 0, new int[] {0x00C9AF74, 0xFFC9AF74, 0x00C9AF74}, new float[] {0, 0.3f, 1}, Shader.TileMode.CLAMP)); q.setAlpha(much); c.drawRect(0, 0, w, h, q);
        q.setAlpha(Math.min(255, much * 3)); c.drawRect(0, h - Math.max(1, dp * 0.6f), w, h, q); q.setShader(null); q.setAlpha(255);
    }
    private static void fit(Canvas c, Bitmap b, float x, float y, float w, float h, Paint q) { float s = Math.min(w / b.getWidth(), h / b.getHeight()), bw = b.getWidth() * s, bh = b.getHeight() * s; c.drawBitmap(b, null, new RectF(x + (w - bw) / 2, y + (h - bh) / 2, x + (w + bw) / 2, y + (h + bh) / 2), q); }

    private final class Rule extends View {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); Rule() { super(EldenCompanionView.this.getContext()); }
        @Override protected void onDraw(Canvas c) { float w = getWidth(), y = getHeight() / 2f; q.setShader(new LinearGradient(0, 0, w, 0, new int[] {0xFFC9AF74, 0x90C9AF74, 0}, new float[] {0, 0.45f, 1}, Shader.TileMode.CLAMP)); c.drawRect(0, y - dp * 0.4f, w, y + dp * 0.4f, q); }
    }
    /** One of the menu's framed pictures */
    private final class Sign extends View {
        private final String name, pic; private boolean on; private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        Sign(Context c, String name, String pic) { super(c); this.name = name; this.pic = pic; setContentDescription(name); setClickable(true); }
        void on(boolean x) { on = x; setSelected(x); invalidate(); }
        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), s = d(on ? 50 : 44), x = (w - s) / 2, y = d(on ? 0 : 5); Bitmap b = pic(pic, this::invalidate);
            if (on || isPressed()) { q.setShader(new RadialGradient(w / 2, y + s / 2, s * 0.95f, new int[] {0x70EBC878, 0x26C9AF74, 0}, new float[] {0, 0.6f, 1}, Shader.TileMode.CLAMP)); c.drawCircle(w / 2, y + s / 2, s * 0.95f, q); q.setShader(null); }
            if (b != null) { q.setAlpha(on ? 255 : 150); fit(c, b, x, y, s, s, q); q.setAlpha(255); }
            else { q.setColor(on ? LIT : DIM); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp); c.drawRect(x, y, x + s, y + s, q); q.setStyle(Paint.Style.FILL); diamond(c, w / 2, y + s / 2, s / 5, q); }
            q.setTypeface(face()); q.setTextSize(d(14)); q.setTextAlign(Paint.Align.CENTER); q.setColor(on ? LIT : SOFT); c.drawText(name, w / 2, h - d(5), q);
        }
    }

    // ---- the pages over the map
    /** A page: the menu's dark with its light from below, a heading, and what scrolls. Where it was scrolled to is kept when it is drawn again */
    private final class Leaf extends LinearLayout {
        private final Paint q = new Paint(Paint.FILTER_BITMAP_FLAG); int top; ScrollView scroll;
        Leaf(Context c) { super(c); setOrientation(VERTICAL); setWillNotDraw(false); setClickable(true); setPadding(d(22), d(12), d(22), d(FOOT)); }
        @Override protected void onDraw(Canvas c) {
            int w = getWidth(), h = getHeight(); c.drawColor(0xFF0B0A08); Bitmap b = pic("MENU_BaseMain_01.png", this::invalidate);
            if (b != null) { q.setAlpha(255); c.drawBitmap(b, null, new RectF(0, 0, w, h), q); }
            else { q.setShader(new RadialGradient(w / 2f, h * 1.1f, h, 0x40B08D48, 0, Shader.TileMode.CLAMP)); c.drawRect(0, 0, w, h, q); q.setShader(null); }
        }
        LinearLayout begin(String title, boolean runes) {
            removeAllViews(); LinearLayout r = row(); TextView t = text(title, 23, LIT); t.setLetterSpacing(0.03f); r.addView(t, wide(1, 0));
            if (runes && live != null) { r.addView(new Glyph("MENU_FL_Runes.png", 1), new LinearLayout.LayoutParams(d(24), d(24))); TextView v = text(n(live.runes), 17, TEXT); v.setPadding(d(5), 0, 0, 0); r.addView(v); }
            addView(r, at(-1, d(32), 0)); addView(new Rule(), at(-1, d(8), 0)); LinearLayout l = column(); l.setPadding(0, d(4), 0, d(16)); scroll = new ScrollView(getContext()); scroll.setVerticalScrollBarEnabled(false); scroll.setFillViewport(true);
            scroll.setVerticalFadingEdgeEnabled(true); scroll.setFadingEdgeLength(d(20)); scroll.addView(l, new ScrollView.LayoutParams(-1, -2)); addView(scroll, new LayoutParams(-1, 0, 1)); return l;
        }
    }
    private void show(boolean turned) {
        for (int i = 0; i < signs.length; i++) signs[i].on(i == tab);
        fpsText = null; if (tab == MAP) { leaf.setVisibility(GONE); leaf.removeAllViews(); world.invalidate(); return; }
        int was = turned || leaf.scroll == null ? 0 : leaf.scroll.getScrollY();
        if (tab == ROAD) { if (story != null) story(); else if (chapter != 0) chapter(); else if (land.isEmpty()) road(); else foes(EldenLands.LANDS.get(land)); } else if (tab == BOOK) { if (thing != null) thing(); else if (record >= 0) record(); else records(); } else if (tab == BAG) bag(); else if (tab == SELF) self(); else system();
        ScrollView s = leaf.scroll; if (was > 0 && s.getParent() != null) s.addOnLayoutChangeListener(new OnLayoutChangeListener() { @Override public void onLayoutChange(View v, int a, int b, int c, int e, int f, int g, int h, int i) { v.removeOnLayoutChangeListener(this); v.scrollTo(0, was); } });   // (before it is drawn: the page does not jump)
        boolean hidden = leaf.getVisibility() != VISIBLE; leaf.setVisibility(VISIBLE); if (turned) { leaf.animate().cancel(); leaf.setAlpha(hidden ? 0 : 0.55f); leaf.animate().alpha(1).setDuration(170).start(); }
    }
    /** A picture of the game's as a view */
    private final class Glyph extends View {
        private final String pic; private final float alpha; private final Paint q = new Paint(Paint.FILTER_BITMAP_FLAG); Glyph(String pic, float alpha) { super(EldenCompanionView.this.getContext()); this.pic = pic; this.alpha = alpha; }
        @Override protected void onDraw(Canvas c) { Bitmap b = pic(pic, this::invalidate); if (b != null) { q.setAlpha(Math.round(alpha * 255)); fit(c, b, 0, 0, getWidth(), getHeight(), q); } }
    }
    private class Line extends LinearLayout {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); private final boolean lit;
        Line(String pic, float picAlpha, int picSize, String name, int color, String says, String end, boolean lit) {
            super(EldenCompanionView.this.getContext()); this.lit = lit; setWillNotDraw(false); setGravity(Gravity.CENTER_VERTICAL); setMinimumHeight(d(says.isEmpty() ? 42 : 54)); setPadding(d(6), d(4), d(10), d(4));
            if (pic != null) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(d(picSize), d(picSize * 0.8f)); p.rightMargin = d(12); addView(new Glyph(pic, picAlpha), p); }
            LinearLayout t = column(); t.addView(text(name, 17, color)); if (!says.isEmpty()) { TextView s = text(says, 13.5f, SOFT); s.setLineSpacing(0, 1.1f); t.addView(s, at(-2, -2, d(3))); } addView(t, wide(1, 0));
            if (!end.isEmpty()) { TextView e = text(end, 15, GOLD); e.setPadding(d(10), 0, 0, 0); addView(e); }
        }
        @Override protected void onDraw(Canvas c) { if (lit || isPressed()) light(c, getWidth(), getHeight(), q, isPressed() ? 62 : 38); }
        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
    }
    private void small(LinearLayout l, String s) { TextView t = text(s, 14.5f, GOLD); t.setLetterSpacing(0.05f); l.addView(t, at(-1, -2, d(16))); l.addView(new Rule(), at(-1, d(9), 0)); }
    /** Words to tap, as the game has them: no box, a light under them while a finger is on */
    private TextView word(String s, int color, Runnable r) {
        TextView t = new TextView(getContext()) { private final Paint q = new Paint(); @Override protected void onDraw(Canvas c) { light(c, getWidth(), getHeight(), q, isPressed() ? 80 : 26); super.onDraw(c); } @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); } };
        t.setText(s); t.setTextSize(16); t.setTextColor(color); t.setTypeface(face()); t.setGravity(Gravity.CENTER); t.setMinHeight(d(42)); t.setPadding(d(20), 0, d(20), 0); t.setOnClickListener(v -> r.run()); return t;
    }

    // ---- Grace: the road, the Great Runes, the lands
    private void road() {
        boolean dark = shadow(); LinearLayout l = leaf.begin("Guidance of Grace", false), h = row(); h.addView(new Runes(), new LinearLayout.LayoutParams(d(196), d(196))); LinearLayout r = column(); r.setGravity(Gravity.CENTER);
        EldenLands.Step s = EldenLands.next(done, dark);
        if (s == null) { TextView t = text(dark ? "The gate is reached." : "The road is walked to its end.", 19, LIT); t.setGravity(Gravity.CENTER); r.addView(t); }
        else {
            EldenLands.Land x = EldenLands.LANDS.get(s.land); boolean open = all() || told.contains(s.id);
            TextView t = text(s.hint, 19, LIT); t.setGravity(Gravity.CENTER); t.setLineSpacing(0, 1.15f); r.addView(t, at(-1, -2, 0));
            if (open) { TextView m = text(s.says, 14, TEXT); m.setGravity(Gravity.CENTER); m.setLineSpacing(0, 1.15f); r.addView(m, at(-1, -2, d(8))); }
            LinearLayout b = row(); b.setGravity(Gravity.CENTER); if (!open) b.addView(word("Tell me more", GOLD, () -> { told.add(s.id); show(false); })); b.addView(word("Show me", GOLD, () -> guide(x))); r.addView(b, at(-1, -2, d(10)));
        }
        h.addView(r, wide(1, d(14))); l.addView(h, at(-1, -2, d(2)));
        for (int i = 0; i < CHAPTER.length; i++) { final char k = CHAPTERS.charAt(i); int of = guide.of(k).size(), on = 0; for (EldenGuide.Entry e : guide.of(k)) { int b = EldenGuide.count(EldenGuide.behind(e, done)); if (b > 0 && b < e.steps.size()) on++; } Line n = new Line(CHAPTER_SIGN[i], 1, 44, CHAPTER[i], TEXT, CHAPTER_SAYS[i], on > 0 ? on + " begun" : String.valueOf(of), false); n.setOnClickListener(v -> { chapter = k; show(true); }); l.addView(n, at(-1, -2, i == 0 ? d(10) : 0)); }
        small(l, dark ? "The Land of Shadow" : "The Lands Between"); int hidden = 0;
        for (EldenLands.Land x : EldenLands.lands(dark)) {
            boolean k = knows(x); if (!k && hidden++ > 0) continue; int won = EldenLands.count(x, done), of = x.foes.size(); EldenLands.Pin p = EldenLands.PINS.get(x.id); boolean here = live != null && live.landId.equals(x.id);
            Line n = new Line(p.drawing, k ? 1 : 0.25f, 58, k ? x.name : "A land you have not seen", k ? won == of ? SOFT : TEXT : DIM, here ? "You are here" : x.hint, k ? won + " / " + of : "", here);
            n.setOnClickListener(v -> { if (k) land(x.id); else { told.add(x.id); show(false); } }); l.addView(n);
        }
        if (!journal.isEmpty()) { small(l, "Your journey"); for (int i = 0; i < Math.min(24, journal.size()); i++) { String[] f = journal.get(i).split("\t"); l.addView(new Line(null, 1, 0, f[0], TEXT, "", ago(f[1]), false)); } }
    }
    private static final String CHAPTERS = "PWH!";
    private static final String[] CHAPTER = {"People and their stories", "Ways to places", "How things work", "Before it is too late"}, CHAPTER_SAYS = {"Who to help, and where they wait next", "How to get where the road does not go", "Weapons, flasks, spirits and runes", "What cannot be undone"}, CHAPTER_SIGN = {"MENU_FL_Talk.png", "MENU_FL_Map.png", "MENU_FL_WeaponEnhance.png", "MENU_FL_BonFire.png"};
    private void back(LinearLayout l, String s, Runnable r) { LinearLayout b = row(); b.setGravity(Gravity.CENTER); b.addView(word(s, TEXT, r)); l.addView(b, at(-1, -2, d(12))); }
    private void chapter() {
        LinearLayout l = leaf.begin(CHAPTER[CHAPTERS.indexOf(chapter)], false); List<EldenGuide.Entry> on = new ArrayList<>(), rest = new ArrayList<>(), over = new ArrayList<>();
        for (EldenGuide.Entry e : guide.of(chapter)) { int b = EldenGuide.count(EldenGuide.behind(e, done)); (b == 0 ? rest : b < e.steps.size() ? on : over).add(e); }
        for (List<EldenGuide.Entry> p : java.util.Arrays.asList(on, rest, over)) for (EldenGuide.Entry e : p) {
            EldenLands.Land x = EldenLands.LANDS.get(e.land); boolean k = x == null || knows(x) || p != rest; int b = EldenGuide.count(EldenGuide.behind(e, done)); EldenLands.Pin pin = EldenLands.PINS.get(e.land);
            Line n = new Line(pin == null ? null : pin.drawing, k ? 1 : 0.3f, 48, e.title, p == over ? SOFT : TEXT, e.line + (x == null ? "" : "  \u00B7  " + (k ? x.name : "further on")), p == over ? "Done" : p == on ? b + " / " + e.steps.size() : "", p == on); n.setOnClickListener(v -> { story = e; show(true); }); l.addView(n);
        }
        back(l, "Back", () -> { chapter = 0; show(true); });
    }
    /** A story or a way, step by step: what is behind, the step at hand, and what follows only when it is asked for */
    private void story() {
        EldenGuide.Entry e = story; LinearLayout l = leaf.begin(e.title, false); l.addView(text(e.line, 15, SOFT), at(-1, -2, d(2))); boolean[] b = EldenGuide.behind(e, done); int now = EldenGuide.next(b); boolean whole = all() || e.kind != 'P' || told.contains("s." + e.id);
        for (int i = 0; i < b.length; i++) {
            EldenGuide.Step s = e.steps.get(i); boolean at = i == now, was = b[i]; if (!was && !at && !whole) { int left = b.length - i; back(l, left == 1 ? "One more step. Show it" : left + " more steps. Show them", () -> { told.add("s." + e.id); show(false); }); break; }
            LinearLayout r = row(), t = column(); r.setGravity(Gravity.TOP); r.setPadding(0, d(8), 0, d(4)); r.addView(new Glyph("MENU_FL_BookMark.png", was ? 1 : at ? 0.45f : 0.15f), new LinearLayout.LayoutParams(d(26), d(26))); TextView w = text(s.says, at ? 17 : 15.5f, was ? DIM : at ? LIT : TEXT); w.setLineSpacing(0, 1.15f); t.addView(w);
            EldenWorld.Spot x = was ? null : find(s); if (!was) { LinearLayout o = row(); if (x != null) o.addView(word(s.at.isEmpty() ? "On the map" : s.at, GOLD, () -> lead(x, s.at.isEmpty() ? e.title : s.at))); if (at || whole) o.addView(word("Done", TEXT, () -> { done.add(s.id); keep(); show(false); })); t.addView(o, at(-1, -2, d(6))); } else if (done.contains(s.id) && !EldenGuide.sees(s, names, done)) r.setOnClickListener(v -> { done.remove(s.id); keep(); show(false); });
            r.addView(t, wide(1, d(12))); l.addView(r);
        }
        back(l, "Back", () -> { story = null; show(true); });
    }

    // ---- Records
    private void records() {
        LinearLayout l = leaf.begin("Records", false); if (book == null) { TextView t = text(live == null ? "Your records show here once the game has saved." : "Reading the game's own lists. This takes a minute after it has started.", 16, SOFT); t.setGravity(Gravity.CENTER); l.addView(t, at(-1, -2, d(60))); return; }
        int k = 0; for (EldenBook.Shelf x : book.shelves) {
            final int i = k++; if (x.name.equals("Golden Seeds")) small(l, "To gather"); if (!all() && x.done == 0 && (x.name.startsWith("Scadutree") || x.name.startsWith("Revered")) && !shadow()) continue;
            String pic = x.sign; if (pic == null && !x.all.isEmpty()) { EldenItems.Item t = table('g', x.all.get(0).item); if (t != null) pic = EldenItems.picture(t.icon); } Line n = new Line(pic, 1, 42, x.name, x.done == x.all.size() ? SOFT : TEXT, "", x.done + " / " + x.all.size(), false) { private final Paint q = new Paint(); @Override protected void onDraw(Canvas c) { super.onDraw(c); float y = getHeight() - d(3), a = d(60), w = getWidth() - a; q.setColor(0x30C9AF74); c.drawRect(a, y, a + w, y + dp, q); q.setColor(GOLD); c.drawRect(a, y, a + w * x.done / Math.max(1, x.all.size()), y + dp * 1.4f, q); } };
            n.setOnClickListener(v -> { record = i; listAt = 0; show(true); }); l.addView(n);
        }
    }
    private int listAt; private android.widget.ListView listing; private static final String[] SIFT = {"Left", "Done", "All"}; private boolean nearFirst;
    /** One record: a list that only makes the rows in sight. Lands not reached are one line each until they are asked for */
    private void record() {
        if (listing != null && listing.isAttachedToWindow()) listAt = listAt == 0 ? 0 : listing.getFirstVisiblePosition(); listing = null; EldenBook.Shelf x = book.shelves.get(record); leaf.begin(x.name, false); leaf.removeView(leaf.scroll); boolean owned = x.name.equals("Weapons and shields") || x.name.equals("Armour"); boolean way = live != null && live.onMap;
        LinearLayout bar = row(); for (int i = 0; i < 3; i++) { final int k = i; bar.addView(word(SIFT[i], k == sift ? LIT : SOFT, () -> { sift = k; listAt = 0; show(false); }), wide(1, 0)); } if (way) bar.addView(word("Nearest", nearFirst ? LIT : SOFT, () -> { nearFirst = !nearFirst; listAt = 0; show(false); }), wide(1.2f, 0)); leaf.addView(bar, at(-1, d(42), d(2)));
        List<Object> rows = new ArrayList<>(); List<EldenBook.Entry> l = new ArrayList<>(); for (EldenBook.Entry e : x.all) if (sift == 2 || e.done == (sift == 1)) l.add(e); EldenWorld.Spot me = new EldenWorld.Spot(); if (way) { me.realm = live.realm; me.u = live.mapU; me.v = live.mapV; } boolean near = way && nearFirst, places = record <= EldenBook.FOES || x.sign == null; if (near) { l.removeIf(e -> e.spot == null || !e.spot.realm.equals(me.realm)); l.sort((a, b) -> Float.compare(EldenWorld.far(me, a.spot), EldenWorld.far(me, b.spot))); }
        String g = null; int hidden = 0; if (near || !places) { for (EldenBook.Entry e : l) rows.add(e); } else for (EldenBook.Entry e : l) { boolean seen = all() || book.landsSeen.contains(e.group) || told.contains("l.all") || e.done; if (!seen) { hidden++; continue; } if (!e.group.equals(g)) { g = e.group; rows.add(g.isEmpty() ? "Elsewhere" : g); } rows.add(e); }
        if (hidden > 0) rows.add(new String[] {String.valueOf(hidden)});
        if (rows.isEmpty()) { TextView t = text(sift == 0 ? "Nothing left here." : "Nothing yet.", 16, SOFT); t.setGravity(Gravity.CENTER); leaf.addView(t, at(-1, 0, d(50))); ((LinearLayout.LayoutParams) t.getLayoutParams()).weight = 1; } else {
            android.widget.ListView v = listing = new android.widget.ListView(getContext()); v.setDivider(null); v.setSelector(new android.graphics.drawable.ColorDrawable(0)); v.setVerticalScrollBarEnabled(false); v.setVerticalFadingEdgeEnabled(true); v.setFadingEdgeLength(d(20));
            v.setAdapter(new android.widget.BaseAdapter() {
                @Override public int getCount() { return rows.size(); } @Override public Object getItem(int i) { return rows.get(i); } @Override public long getItemId(int i) { return i; } @Override public int getViewTypeCount() { return 1; }
                @Override public View getView(int i, View old, android.view.ViewGroup p) { View n = row(rows.get(i), x, near); n.setOnClickListener(null); n.setClickable(false); return n; }
            });
            v.setOnItemClickListener((a, b, i, id) -> { Object o = rows.get(i); listAt = v.getFirstVisiblePosition(); if (o instanceof String[]) { told.add("l.all"); show(false); } else if (o instanceof EldenBook.Entry) { thing = (EldenBook.Entry) o; show(true); } }); if (listAt > 0) v.setSelection(listAt); leaf.addView(v, new LinearLayout.LayoutParams(-1, 0, 1));
        }
    }
    private View row(Object o, EldenBook.Shelf x, boolean near) {
        if (o instanceof String) { LinearLayout c = column(); TextView t = text((String) o, 14.5f, GOLD); t.setLetterSpacing(0.05f); c.addView(t, at(-1, -2, d(12))); c.addView(new Rule(), at(-1, d(9), 0)); return c; }
        if (o instanceof String[]) return new Line("MENU_MAP_86.png", 0.7f, 46, ((String[]) o)[0] + " more in lands you have not reached", SOFT, "Tap to show them all the same", "", false);
        EldenBook.Entry e = (EldenBook.Entry) o; String says = near ? away(e.spot) : e.where.equals(e.name) ? "" : e.where; if (near && !e.where.isEmpty() && !e.where.equals(e.name)) says = e.where + "  \u00B7  " + says; return new Line(sign(e), e.done ? 1 : e.kind == ' ' ? 0.4f : 0.55f, 46, title(e), e.done ? SOFT : TEXT, says, e.done ? "\u25C6" : "", false);
    }
    private String sign(EldenBook.Entry e) { if (e.kind == ' ') return e.key.charAt(0) == 'g' ? "MENU_MAP_01_Bonfire.png" : e.done ? "MENU_MAP_memo_20.png" : "MENU_MAP_memo_21.png"; EldenItems.Item t = table(e.kind, e.item); return t == null ? null : EldenItems.picture(t.icon); }
    /** A foe not met keeps its name back until it is asked for */
    private String title(EldenBook.Entry e) { return e.key.charAt(0) != 'f' || e.done || all() || told.contains("n." + e.key) || told.contains(e.known) ? e.name : "A great foe"; }
    private void thing() {
        EldenBook.Entry e = thing; boolean foe = e.key.charAt(0) == 'f'; LinearLayout l = leaf.begin(title(e), false), h = row(); if (sign(e) != null) h.addView(new Glyph(sign(e), e.done ? 1 : 0.8f), new LinearLayout.LayoutParams(d(110), d(104))); LinearLayout t = column();
        if (!e.where.isEmpty()) t.addView(text(e.where, 17, TEXT)); if (!e.group.isEmpty() && !e.group.equals(e.where)) t.addView(text(e.group, 14.5f, SOFT), at(-1, -2, d(4))); if (e.spot != null && !e.spot.realm.isEmpty()) t.addView(text(away(e.spot), 14.5f, GOLD), at(-1, -2, d(4))); t.addView(text(e.done ? e.kind != ' ' ? "You have it" : foe ? "Felled" : "Lit" : e.kind != ' ' ? "Not found yet" : foe ? "Still stands" : "Not found yet", 14.5f, e.done ? LIT : SOFT), at(-1, -2, d(4))); h.addView(t, wide(1, d(16))); l.addView(h, at(-1, -2, d(6)));
        LinearLayout b = row(); b.setGravity(Gravity.CENTER); if (e.spot != null && !e.spot.realm.isEmpty()) b.addView(word("Lead me there", GOLD, () -> lead(e.spot, title(e)))); if (foe && title(e).equals("A great foe") && !e.name.equals("A great foe")) b.addView(word("Who is it?", TEXT, () -> { told.add("n." + e.key); show(false); }));
        if (!e.byGame) b.addView(word(e.done ? "Not after all" : "Tick it off", TEXT, () -> { if (e.done) done.remove("own." + e.key); else done.add("own." + e.key); e.done = !e.done; keep(); write(); show(false); })); l.addView(b, at(-1, -2, d(12)));
        if (e.kind != ' ') { EldenArt.LoreItem i = lore(e.kind, e.item); if (i != null && !i.caption.isEmpty()) { l.addView(new Rule(), at(-1, d(14), 0)); TextView s = text(i.caption, 15, TEXT); s.setLineSpacing(0, 1.18f); l.addView(s); } }
        back(l, "Back", () -> { thing = null; show(true); });
    }
    private void guide(EldenLands.Land x) { EldenLands.Pin p = EldenLands.PINS.get(x.id); open(MAP); realm(p.realm); world.go(p.x, p.y); pick(x); }
    private void foes(EldenLands.Land x) {
        LinearLayout l = leaf.begin(x.name, false); EldenLands.Pin p = EldenLands.PINS.get(x.id); LinearLayout h = row(); h.addView(new Glyph(p.drawing, 1), new LinearLayout.LayoutParams(d(96), d(76))); h.addView(text(x.hint, 15, SOFT), wide(1, d(14))); l.addView(h, at(-1, -2, d(4)));
        for (EldenLands.Foe f : x.foes) {
            boolean won = done.contains(f.id), named = won || all() || told.contains(f.id); String kept = f.keeps == 'g' ? "Great Rune" : f.keeps == 'r' ? "Remembrance" : "";
            Line r = new Line(won ? "MENU_MAP_memo_20.png" : "MENU_MAP_memo_21.png", won ? 1 : 0.4f, 40, named ? f.name : f.keeps == ' ' ? "A foe" : "A great foe", won ? SOFT : named ? TEXT : DIM, f.place, won ? "Felled" : named ? kept : "", false);
            r.setOnClickListener(v -> { if (!named) told.add(f.id); else if (won) { if (live != null && live.autoBosses.contains(f.id)) return; done.remove(f.id); for (EldenLands.Step s : EldenLands.ROAD) if (s.foe.equals(f.id)) done.remove("step." + s.id); keep(); } else { done.add(f.id); log(f.name + " felled"); keep(); } show(false); });
            l.addView(r);
        }
        LinearLayout b = row(); b.setGravity(Gravity.CENTER); b.addView(word("All lands", TEXT, () -> open(ROAD))); b.addView(word("On the map", GOLD, () -> guide(x))); l.addView(b, at(-1, -2, d(10)));
    }
    private static String ago(String at) { try { long m = Math.max(0, (System.currentTimeMillis() / 1000 - Long.parseLong(at)) / 60); return m < 2 ? "just now" : m < 60 ? m + " min ago" : m < 1440 ? m / 60 + " h ago" : m / 1440 == 1 ? "yesterday" : m / 1440 + " days ago"; } catch (NumberFormatException e) { return ""; } }
    /** The Great Runes around the ring they were broken from: lit as they are won */
    private final class Runes extends View {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); Runes() { super(EldenCompanionView.this.getContext()); setContentDescription("Great Runes"); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), m = w / 2, r = w * 0.36f; Bitmap hub = pic("MENU_FL_Hub.png", this::invalidate); if (hub != null) { q.setAlpha(210); fit(c, hub, 0, 0, w, w, q); q.setAlpha(255); }
            int i = 0, won = 0; for (EldenLands.RuneInfo x : EldenLands.GREAT_RUNES) {
                boolean has = done.contains(x.foeId) || live != null && live.greatRunesHeld.contains(x.foeId); if (has) won++; double a = -Math.PI / 2 + i++ * Math.PI / 3; float px = m + (float) Math.cos(a) * r, py = m + (float) Math.sin(a) * r, s = w * 0.235f;
                Bitmap b = pic(has ? x.lit : x.dim, this::invalidate); if (b != null) { q.setAlpha(has ? 255 : 95); fit(c, b, px - s / 2, py - s / 2, s, s, q); q.setAlpha(255); } else { q.setColor(has ? LIT : DIM); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp); c.drawCircle(px, py, s / 3, q); q.setStyle(Paint.Style.FILL); }
            }
            q.setTypeface(face()); q.setTextAlign(Paint.Align.CENTER); q.setColor(LIT); q.setTextSize(w * 0.14f); c.drawText(String.valueOf(won), m, m + w * 0.02f, q); q.setColor(SOFT); q.setTextSize(w * 0.062f); c.drawText(won == 1 ? "Great Rune" : "Great Runes", m, m + w * 0.09f, q);
        }
    }

    // ---- Inventory
    private EldenItems.Item table(char kind, int id) { EldenArt a = EldenArt.ready; return a == null || a.items == null ? null : a.items.get(kind, id); }
    private EldenArt.LoreItem lore(char kind, int id) { EldenArt a = EldenArt.ready; EldenArt.Compendium c = a == null || a.artDir == null ? null : a.compendiumNow(); return c == null ? null : c.get(kind, id); }
    private String called(char kind, int id) { EldenArt.LoreItem i = lore(kind, id); return i == null ? "" : i.name + (kind == 'w' && id % 100 > 0 ? " +" + id % 100 : ""); }
    /** A place in the bag or on the body: the game's slot, the thing in it, how many */
    private final class Slot extends View {
        final char kind; final int id, many; private final boolean lit; private final String empty; private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        Slot(char kind, int id, int many, boolean lit, String empty) { super(EldenCompanionView.this.getContext()); this.kind = kind; this.id = id; this.many = many; this.lit = lit; this.empty = empty; String s = id < 0 ? "" : called(kind, id); setContentDescription(s.isEmpty() ? "Empty" : s); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(); Bitmap base = pic("MENU_FL_SlotBase_Shop.png", this::invalidate); if (base != null) { q.setAlpha(230); c.drawBitmap(base, null, new RectF(0, 0, w, h), q); q.setAlpha(255); }
            q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(Math.max(1, dp * 0.7f)); q.setColor(lit || isPressed() ? 0xFFEBD9A6 : 0x40C9AF74); c.drawRect(dp, dp, w - dp, h - dp, q); q.setStyle(Paint.Style.FILL);
            if (id < 0) { if (empty != null) { Bitmap e = pic(empty, this::invalidate); if (e != null) { q.setAlpha(70); fit(c, e, w * 0.24f, h * 0.24f, w * 0.52f, h * 0.52f, q); q.setAlpha(255); } } return; }
            EldenItems.Item t = table(kind, id); Bitmap b = t == null ? null : pic(EldenItems.picture(t.icon), this::invalidate); q.setColor(0xFF000000); if (b != null) fit(c, b, w * 0.04f, h * 0.04f, w * 0.92f, h * 0.92f, q);
            else { q.setTypeface(face()); q.setColor(TEXT); q.setTextSize(h * 0.17f); q.setTextAlign(Paint.Align.CENTER); String[] s = String.valueOf(getContentDescription()).split(" "); float y = h * 0.34f; for (int i = 0; i < Math.min(3, s.length); i++, y += h * 0.2f) c.drawText(s[i].length() > 9 ? s[i].substring(0, 8) + "." : s[i], w / 2, y, q); }
            String s = kind == 'w' && id % 100 > 0 ? "+" + id % 100 : many > 1 ? String.valueOf(many) : ""; if (!s.isEmpty()) { q.setTypeface(face()); q.setTextSize(d(14)); q.setTextAlign(Paint.Align.RIGHT); q.setColor(0xFF000000); c.drawText(s, w - d(4) + dp, h - d(5) + dp, q); q.setColor(LIT); c.drawText(s, w - d(4), h - d(5), q); }
        }
        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
    }
    private void bag() {
        LinearLayout l = leaf.begin(SHELF[shelf], true); LinearLayout tabs = row(); leaf.addView(tabs, 2, at(-1, d(44), 0));
        for (int i = 0; i < SHELF.length; i++) {
            final int k = i; View t = new View(getContext()) { private final Paint q = new Paint(Paint.FILTER_BITMAP_FLAG); @Override protected void onDraw(Canvas c) { if (k == shelf) light(c, getWidth(), getHeight(), q, 50); Bitmap b = pic(SHELF_SIGN[k], this::invalidate); if (b != null) { q.setAlpha(k == shelf ? 255 : 120); fit(c, b, 0, d(5), getWidth(), getHeight() - d(10), q); q.setAlpha(255); } } };
            t.setContentDescription(SHELF[i]); t.setOnClickListener(v -> { shelf = k; chosen = -1; show(true); }); tabs.addView(t, new LinearLayout.LayoutParams(0, -1, 1));
        }
        if (live == null) { TextView t = text("Your bag shows here once the game has saved.", 16, SOFT); t.setGravity(Gravity.CENTER); l.addView(t, at(-1, -2, d(60))); return; }
        if (shelf == 5) { strengthen(l); return; }
        char kind = SHELF_KIND[shelf]; List<Integer> ids = new ArrayList<>(kind == 'g' ? live.goods.keySet() : kind == 'w' ? live.weapons : kind == 'p' ? live.ownedArmour : kind == 't' ? live.ownedTalismans : live.ownedAshes);
        ids.removeIf(i -> called(kind, i).isEmpty() && table(kind, i) == null);
        ids.sort((a, b) -> { EldenItems.Item x = table(kind, a), y = table(kind, b); if (x == null || y == null) return called(kind, a).compareTo(called(kind, b)); return x.group != y.group ? x.group - y.group : x.sort != y.sort ? Integer.compare(x.sort, y.sort) : a - b; });
        if (ids.isEmpty()) { TextView t = text("Nothing yet", 16, SOFT); t.setGravity(Gravity.CENTER); l.addView(t, at(-1, -2, d(60))); return; }
        if (chosen < 0 || chosenKind != kind || !ids.contains(chosen)) { chosen = ids.get(0); chosenKind = kind; }
        // The game's way: the grid to one side, what is chosen beside it. Only the choice is drawn again on a tap
        leaf.removeView(leaf.scroll); LinearLayout two = row(); two.setGravity(Gravity.TOP); leaf.addView(two, new LinearLayout.LayoutParams(-1, 0, 1)); two.addView(leaf.scroll, new LinearLayout.LayoutParams(0, -1, 1.28f));
        LinearLayout about = column(); ScrollView as = new ScrollView(getContext()); as.setVerticalScrollBarEnabled(false); as.setVerticalFadingEdgeEnabled(true); as.setFadingEdgeLength(d(20)); as.addView(about); LinearLayout.LayoutParams ap = new LinearLayout.LayoutParams(0, -1, 1); ap.leftMargin = d(16); two.addView(as, ap); about(about, kind, chosen);
        int across = 4, side = Math.max(d(60), (Math.max(getWidth(), d(500)) - d(60)) * 128 / 228 / across - d(4)); LinearLayout r = null;
        for (int i = 0; i < ids.size(); i++) {
            if (i % across == 0) l.addView(r = row(), at(-2, -2, i == 0 ? 0 : d(4))); int id = ids.get(i); Slot s = new Slot(kind, id, kind == 'g' ? live.goods.get(id) : 1, id == chosen, null);
            s.setOnClickListener(v -> { chosen = id; show(false); }); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(side, side); p.rightMargin = d(4); r.addView(s, p);
        }
    }
    private void about(LinearLayout l, char kind, int id) {
        l.setPadding(0, d(4), 0, d(16)); EldenArt.LoreItem i = lore(kind, id); EldenItems.Item t = table(kind, id); if (t != null) l.addView(new Glyph(EldenItems.picture(t.icon), 1), new LinearLayout.LayoutParams(-1, d(112)));
        TextView h = text(called(kind, id), 18, LIT); h.setLineSpacing(0, 1.05f); l.addView(h, at(-1, -2, d(4))); if (kind == 'g') l.addView(text("Held  " + live.goods.getOrDefault(id, 0), 14, GOLD), at(-1, -2, d(3))); l.addView(new Rule(), at(-1, d(12), 0));
        if (i != null) { TextView s = text(i.caption, 14.5f, TEXT); s.setLineSpacing(0, 1.18f); l.addView(s); }
    }
    /** What the next step of each weapon in hand asks for, and whether it is there */
    private void strengthen(LinearLayout l) {
        boolean any = false; Set<Integer> seen = new HashSet<>();
        for (int turn = 0; turn < 2; turn++) for (int w : turn == 0 ? hands() : live.weapons) {
            if (w < 0 || !seen.add(w)) continue; EldenItems.Item t = table('w', w); int step = w % 100; boolean somber = t != null && t.more == 2200, plain = t != null && t.more == 0; if (t == null || !somber && !plain) continue;
            int most = somber ? 10 : 25; if (turn == 1 && step == 0) continue; any = true; LinearLayout r = row(); Slot s = new Slot('w', w, 1, turn == 0, null); r.addView(s, new LinearLayout.LayoutParams(d(62), d(62))); LinearLayout c = column(); c.addView(text(called('w', w), 17, TEXT));
            if (step >= most) c.addView(text("As strong as it gets", 14, SOFT), at(-1, -2, d(4)));
            else {
                int[] need = EldenLands.stones(step, step + 1, somber), have = somber ? live.somber : live.smithing;
                for (int i = 0; i < need.length; i++) if (need[i] > 0) { boolean ok = have[i] >= need[i]; c.addView(text("To +" + (step + 1) + ":  " + need[i] + " \u00D7 " + stone(i, somber), 14.5f, ok ? LIT : TEXT), at(-1, -2, d(4))); c.addView(text(ok ? "You have " + have[i] : "You have " + have[i] + " of " + need[i], 13.5f, ok ? GOLD : SOFT), at(-1, -2, d(3))); }
            }
            r.addView(c, wide(1, d(14))); l.addView(r, at(-1, -2, d(8)));
        }
        if (!any) { TextView t = text(EldenArt.ready == null || EldenArt.ready.items == null ? "The game's tables have not been read yet." : "Nothing in hand to strengthen.", 16, SOFT); t.setGravity(Gravity.CENTER); l.addView(t, at(-1, -2, d(40))); }
        small(l, "At a Site of Grace"); l.addView(new Line("MENU_ItemIcon_00252.png", 1, 40, "Golden Seeds", TEXT, "One more use of a flask", String.valueOf(live.goldenSeedsHeld), live.goldenSeedsHeld > 0)); l.addView(new Line("MENU_ItemIcon_00249.png", 1, 40, "Sacred Tears", TEXT, "Flasks restore more", String.valueOf(live.sacredTearsHeld), live.sacredTearsHeld > 0));
        if (live.realm.equals("M10") || live.scaduBlessing > 0 || live.scaduFragsHeld > 0) { l.addView(new Line(null, 1, 0, "Scadutree Blessing " + live.scaduBlessing, TEXT, "Fragments held", String.valueOf(live.scaduFragsHeld), live.scaduFragsHeld > 0)); l.addView(new Line(null, 1, 0, "Revered Spirit Ash Blessing " + live.reveredBlessing, TEXT, "Ashes held", String.valueOf(live.reveredAshesHeld), live.reveredAshesHeld > 0)); }
    }
    private List<Integer> hands() { List<Integer> l = new ArrayList<>(); for (int i = 0; i < 6; i++) l.add(live.hands[(i & 1) == 0 ? i + 1 : i - 1]); return l; }
    private static String stone(int i, boolean somber) { return somber ? i == 9 ? "Somber Ancient Dragon Smithing Stone" : "Somber Smithing Stone [" + (i + 1) + "]" : i == 8 ? "Ancient Dragon Smithing Stone" : "Smithing Stone [" + (i + 1) + "]"; }

    // ---- Status, as the game lays it out: who, what they can do, what they wear
    private void self() {
        LinearLayout l = leaf.begin(live == null || live.name.isEmpty() ? "Status" : live.name, true); if (live == null) { TextView t = text("Who you are shows here once the game has saved.", 16, SOFT); t.setGravity(Gravity.CENTER); l.addView(t, at(-1, -2, d(60))); return; }
        LinearLayout two = row(); two.setGravity(Gravity.TOP); LinearLayout a = column(), b = column(); two.addView(a, wide(1, 0)); two.addView(b, wide(1.35f, d(24))); l.addView(two, at(-1, -2, d(4)));
        pair(a, "Level", String.valueOf(live.level), LIT); long cost = EldenLands.levelCost(live.level); pair(a, "Runes for next level", n(cost), live.runes >= cost ? LIT : TEXT); int reach = EldenLands.reach(live.level, live.runes); if (reach > live.level) pair(a, "Your runes reach", "Level " + reach, LIT); a.addView(new Rule(), at(-1, d(12), 0));
        String[] what = {"Vigor", "Mind", "Endurance", "Strength", "Dexterity", "Intelligence", "Faith", "Arcane"}; int[] v = {live.vig, live.mnd, live.end, live.str, live.dex, live.intel, live.fai, live.arc}; for (int i = 0; i < 8; i++) pair(a, what[i], String.valueOf(v[i]), TEXT);
        a.addView(new Rule(), at(-1, d(12), 0)); pair(a, "Time", live.playTime(), SOFT);
        b.addView(new Gauge(0xFFA5352B, 0xFF5E1A15, live.hp, live.maxHp, 2000, "HP"), at(-1, d(25), 0)); b.addView(new Gauge(0xFF3D6FB0, 0xFF1D3A66, live.fp, live.maxFp, 420, "FP"), at(-1, d(25), 0)); b.addView(new Gauge(0xFF5F8F4C, 0xFF2F4F25, live.sp, live.maxSp, 170, "Stamina"), at(-1, d(25), 0));
        worn(b, 'w', new int[] {live.hands[1], live.hands[3], live.hands[5]}, "MENU_Tab_07.png"); worn(b, 'w', new int[] {live.hands[0], live.hands[2], live.hands[4]}, "MENU_Tab_09.png"); worn(b, 'p', live.armour, "MENU_Tab_10.png"); worn(b, 't', live.talismans, "MENU_Tab_17.png");
        if (chosen >= 0) { TextView t = text(called(chosenKind, chosen), 15.5f, LIT); b.addView(t, at(-1, -2, d(8))); }
    }
    private void pair(LinearLayout l, String a, String b, int color) { LinearLayout r = row(); r.addView(text(a, 15, SOFT), wide(1, 0)); r.addView(text(b, 16, color)); l.addView(r, at(-1, d(23), 0)); }
    private void worn(LinearLayout l, char kind, int[] ids, String empty) {
        LinearLayout r = row(); for (int id : ids) { Slot s = new Slot(kind, id, 1, id >= 0 && id == chosen && kind == chosenKind, empty); if (id >= 0) s.setOnClickListener(v -> { chosen = id; chosenKind = kind; show(false); }); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(d(50), d(50)); p.rightMargin = d(5); r.addView(s, p); } l.addView(r, at(-2, -2, d(5)));
    }
    private final class Gauge extends View {
        private final int a, b, now, most, scale; private final String name; private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG); Gauge(int a, int b, int now, int most, int scale, String name) { super(EldenCompanionView.this.getContext()); this.a = a; this.b = b; this.now = now; this.most = most; this.scale = scale; this.name = name; }
        @Override protected void onDraw(Canvas c) {
            float full = getWidth() * Math.max(0.4f, Math.min(1, (float) Math.sqrt(most / (float) scale))), h = getHeight(), t = h - d(8), e = h - d(2); q.setTypeface(face()); q.setTextSize(d(13.5f)); q.setTextAlign(Paint.Align.LEFT); q.setColor(SOFT); c.drawText(name, 0, t - d(3), q); q.setTextAlign(Paint.Align.RIGHT); q.setColor(TEXT); c.drawText(now + " / " + most, full, t - d(3), q);
            q.setColor(0xFF1A1713); c.drawRect(0, t, full, e, q); q.setShader(new LinearGradient(0, t, 0, e, a, b, Shader.TileMode.CLAMP)); c.drawRect(dp, t + dp, dp + (full - 2 * dp) * Math.max(0, Math.min(1, now / (float) Math.max(1, most))), e - dp, q); q.setShader(null); q.setStyle(Paint.Style.STROKE); q.setStrokeWidth(dp * 0.7f); q.setColor(0x90C9AF74); c.drawRect(0, t, full, e, q); q.setStyle(Paint.Style.FILL);
        }
    }

    // ---- System
    private void system() {
        LinearLayout l = leaf.begin("System", false); small(l, "What is ahead of you"); int now = all() ? 1 : 0; String[] a = {"Found as you go", "Everything shown"}, b = {"The map and its names open up as they do in the game", "The whole map, and every foe and place by its name"};
        for (int i = 0; i < 2; i++) { final int k = i; Line r = new Line("MENU_FL_BookMark.png", i == now ? 1 : 0.15f, 30, a[i], i == now ? LIT : TEXT, b[i], "", i == now); r.setOnClickListener(v -> { prefs.edit().putInt(key("show"), k).apply(); told.clear(); world.paint(); show(false); }); l.addView(r); }
        small(l, "The game"); LinearLayout f = row(); f.setPadding(d(6), 0, d(10), 0); f.addView(text("Frame rate", 17, TEXT), wide(1, 0)); fpsText = text(Native.fps(rate) ? Math.round(rate[3] == 1 ? rate[1] : rate[0]) + " fps" : "", 16, GOLD); f.addView(fpsText); l.addView(f, at(-1, d(42), 0));
        small(l, "This companion"); Line r = new Line(null, 1, 0, sure ? "Tap again to forget everything here" : "Begin a new journey", RED, "Stamps, foes and the journey. Your save is not touched", "", sure);
        r.setOnClickListener(v -> { if (!sure) { sure = true; show(false); postDelayed(() -> { sure = false; if (tab == SYSTEM) show(false); }, 4000); return; } sure = false; done.clear(); checked.clear(); visited.clear(); marks.clear(); journal.clear(); told.clear(); names.clear(); goal(null); saveTime = 0; live = null; hadGoods = null; keep(); open(MAP); }); l.addView(r);
    }
    private boolean sure;

    // ---- what lies at the map's foot while something on it is chosen
    private void putDown() { card.removeAllViews(); card.setVisibility(GONE); stamp = ""; world.sel = ""; world.putting = null; world.invalidate(); }
    private LinearLayout hold() {
        card.removeAllViews(); card.setVisibility(VISIBLE); card.setClickable(true); card.setPadding(d(18), d(10), d(18), d(4));
        card.setBackground(new android.graphics.drawable.GradientDrawable(android.graphics.drawable.GradientDrawable.Orientation.TOP_BOTTOM, new int[] {0xB00C0B09, 0xEE0C0B09})); return card;
    }
    private void pick(EldenLands.Land x) {
        putDown(); world.sel = x.id; boolean k = knows(x); LinearLayout l = hold(), r = row(), t = column(); t.addView(text(k ? x.name : "A land you have not seen", 18, LIT)); t.addView(text(k ? x.hint + "  \u00B7  " + EldenLands.count(x, done) + " of " + x.foes.size() + " foes felled" : x.hint, 13.5f, SOFT), at(-1, -2, d(3))); r.addView(t, wide(1, 0));
        r.addView(word(k ? "Foes" : "Tell me", GOLD, () -> { if (k) land(x.id); else { told.add(x.id); pick(x); } })); l.addView(r); world.invalidate();
    }
    /** A finger held on the map: the game's stamps to put there */
    private void stamps(float u, float v) {
        putDown(); world.putting = new float[] {u, v}; LinearLayout l = hold(), r = row();
        for (int i = 0; i < EldenLands.STAMPS.size(); i++) { final int k = i; Glyph g = new Glyph(EldenLands.STAMPS.get(i), 1); g.setPadding(0, 0, 0, 0); g.setContentDescription(i == 10 ? "Lost runes" : "Stamp " + (i + 1)); g.setOnClickListener(x -> { if (k == 10) marks.removeIf(m -> m.startsWith("#10\t")); marks.add(0, String.format(Locale.US, "#%d\t%s@%.4f,%.4f\t%d", k, realm, u, v, System.currentTimeMillis() / 1000)); keep(); putDown(); }); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, d(42), 1); p.leftMargin = p.rightMargin = d(1); r.addView(g, p); }
        l.addView(r); world.invalidate();
    }
    private void spot(EldenBook.Entry e) {
        putDown(); LinearLayout l = hold(), r = row(), t = column(); t.addView(text(title(e), 18, LIT)); t.addView(text((e.where.isEmpty() || e.where.equals(e.name) ? e.group : e.where) + "  \u00B7  " + (e.done ? e.key.charAt(0) == 'g' ? "Lit" : "Felled" : away(e.spot)), 13.5f, SOFT), at(-1, -2, d(3))); r.addView(t, wide(1, 0));
        r.addView(word("Lead me", GOLD, () -> { EldenWorld.Spot g = new EldenWorld.Spot(); g.name = title(e); g.realm = e.spot.realm; g.u = e.spot.u; g.v = e.spot.v; goal(g); putDown(); })); if (e.key.charAt(0) == 'f') r.addView(word("More", TEXT, () -> { EldenBook.Entry x = e; open(BOOK); record = EldenBook.FOES; thing = x; show(true); })); l.addView(r); world.invalidate();
    }
    private void stamped(String m) {
        putDown(); stamp = m; String[] f = m.split("\t"); LinearLayout l = hold(), r = row(); r.addView(new Glyph(stampOf(f[0]), 1), new LinearLayout.LayoutParams(d(40), d(40))); LinearLayout t = column(); t.addView(text(f[0].startsWith("#") ? f[0].equals("#10") ? "Lost runes" : "Your stamp" : f[0], 17, LIT)); if (f.length > 2) t.addView(text(ago(f[2]), 13.5f, SOFT), at(-1, -2, d(3))); r.addView(t, wide(1, d(12)));
        r.addView(word("Take it off", GOLD, () -> { marks.remove(m); keep(); putDown(); })); l.addView(r); world.invalidate();
    }
    private static String stampOf(String kind) { int i = 0; if (kind.startsWith("#")) try { i = Integer.parseInt(kind.substring(1)); } catch (NumberFormatException ignored) {} else i = EldenLands.MARK_STAMP[Math.max(0, EldenLands.MARKS.indexOf(kind))]; return EldenLands.STAMPS.get(Math.max(0, Math.min(10, i))); }

    /** The world map. It keeps where it was moved to; a finger moves it, two change its size, a tap chooses, a held finger puts a stamp down */
    private final class World extends View {
        private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); private final Matrix mat = new Matrix(); private final ScaleGestureDetector two; private Bitmap map; private String shown = "";
        private float cx = -1, cy, scale, lastX, lastY, downX, downY, fromX, fromY, toX, toY; private long flyAt; private boolean moved, own, flying; String sel = ""; float[] putting; private static final float WIDE = 2304;
        private final Runnable held = () -> { if (!moved && tab == MAP) { moved = true; performHapticFeedback(android.view.HapticFeedbackConstants.LONG_PRESS); stamps(u(downX), v(downY)); } };
        World(Context c) {
            super(c); setContentDescription("World map"); two = new ScaleGestureDetector(c, new ScaleGestureDetector.SimpleOnScaleGestureListener() { @Override public boolean onScale(ScaleGestureDetector g) {
                float x = u(g.getFocusX()), y = v(g.getFocusY()); scale = Math.max(least(), Math.min(dp * 2.2f, scale * g.getScaleFactor())); cx = x - (g.getFocusX() - midX()) / (WIDE * scale); cy = y - (g.getFocusY() - midY()) / (WIDE * scale); own = true; moved = true; flying = false; keepIn(); invalidate(); return true; } });
            String[] at = prefs.getString(key("at"), "").split("\t"); if (at.length == 3 && at[0].equals(realm)) try { cx = Float.parseFloat(at[1]); cy = Float.parseFloat(at[2]); } catch (NumberFormatException ignored) {}
        }
        private float midX() { return getWidth() / 2f; } private float midY() { return (getHeight() - d(FOOT)) / 2f; } private float least() { return Math.max(0.1f, getWidth() / WIDE * 1.15f); }
        private float u(float x) { return cx + (x - midX()) / (WIDE * scale); } private float v(float y) { return cy + (y - midY()) / (WIDE * scale); } private float x(float u) { return midX() + (u - cx) * WIDE * scale; } private float y(float v) { return midY() + (v - cy) * WIDE * scale; }
        private void keepIn() { float w = midX() / (WIDE * scale), h = midY() / (WIDE * scale); cx = Math.max(Math.min(0.5f, w), Math.min(Math.max(0.5f, 0.911f - w), cx)); cy = Math.max(Math.min(0.5f, h), Math.min(Math.max(0.5f, 0.911f - h), cy)); }
        /** Paint it as far as it is found, when that is not what is there */
        void paint() {
            EldenArt a = EldenArt.ready; if (a == null || a.artDir == null) return; String r = realm; int found = all() ? EldenLands.WHOLE : live == null ? 0 : EldenLands.fragments(r, live.goods.keySet()); String k = r + found; if (k.equals(shown)) return; shown = k;
            artExec.execute(() -> { Bitmap b = a.map(r, found); post(() -> { if (k.equals(shown)) { map = b; invalidate(); } }); });
        }
        void other() { map = null; own = false; EldenLands.Pin p = null; for (EldenLands.Pin x : EldenLands.PINS.values()) if (p == null && x.realm.equals(realm)) p = x; if (live != null && live.onMap && live.realm.equals(realm)) { cx = live.mapU; cy = live.mapV; } else if (p != null) { cx = p.x; cy = p.y; } flying = false; paint(); invalidate(); }
        void follow(boolean first) { if (live.onMap && live.realm.equals(realm) && !own) { if (first || cx < 0) { cx = live.mapU; cy = live.mapV; } else go(live.mapU, live.mapV); own = false; } invalidate(); }
        void home(boolean fly) { if (live == null || !live.onMap) return; realm(live.realm); go(live.mapU, live.mapV); own = false; }
        void go(float u, float v) { if (cx < 0 || getWidth() == 0) { cx = u; cy = v; } else { fromX = cx; fromY = cy; toX = u; toY = v; flyAt = android.os.SystemClock.uptimeMillis(); flying = true; } own = true; invalidate(); }

        @Override public boolean onTouchEvent(MotionEvent e) {
            two.onTouchEvent(e); int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { lastX = downX = e.getX(); lastY = downY = e.getY(); moved = false; postDelayed(held, 480); }
            else if (a == MotionEvent.ACTION_POINTER_DOWN || a == MotionEvent.ACTION_POINTER_UP) { moved = true; removeCallbacks(held); int i = a == MotionEvent.ACTION_POINTER_UP && e.getActionIndex() == 0 ? 1 : 0; lastX = e.getX(i); lastY = e.getY(i); }
            else if (a == MotionEvent.ACTION_MOVE) { if (!moved && Math.hypot(e.getX() - downX, e.getY() - downY) > d(9)) { moved = true; removeCallbacks(held); lastX = e.getX(); lastY = e.getY(); } if (moved && !two.isInProgress() && e.getPointerCount() == 1) { cx -= (e.getX() - lastX) / (WIDE * scale); cy -= (e.getY() - lastY) / (WIDE * scale); lastX = e.getX(); lastY = e.getY(); own = true; flying = false; keepIn(); invalidate(); } }
            else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) { removeCallbacks(held); if (a == MotionEvent.ACTION_UP && !moved) tap(e.getX(), e.getY()); }
            return true;
        }
        private void tap(float x, float y) {
            if (x > getWidth() - d(64) && y < d(64) && worlds() > 1) { int i = java.util.Arrays.asList(REALMS).indexOf(realm); do i = (i + 1) % 3; while (!goes(i)); putDown(); realm(REALMS[i]); return; }
            if (book != null && x > getWidth() - d(64) && y > d(84) && y < d(84 + 96)) { if (y < d(84 + 48)) { showGraces = !showGraces; prefs.edit().putBoolean(key("lay_g"), showGraces).apply(); } else { showFoes = !showFoes; prefs.edit().putBoolean(key("lay_f"), showFoes).apply(); } invalidate(); return; }
            if (goal != null && goal.realm.equals(realm) && Math.hypot(x(goal.u) - x, y(goal.v) - d(20) - y) < d(34)) { goalCard(); return; }
            String best = null; float near = d(26); for (String m : marks) { float[] p = place(m); if (p == null) continue; float r = (float) Math.hypot(x(p[0]) - x, y(p[1]) - y); if (r < near) { near = r; best = m; } } if (best != null) { stamped(best); return; }
            EldenBook.Entry hit = null; near = d(24); if (book != null && scale > dp * 0.5f) for (int k = 0; k < 2; k++) if (k == 0 ? showGraces : showFoes) for (EldenBook.Entry e : book.shelves.get(k).all) if (there(e)) { float r = (float) Math.hypot(x(e.spot.u) - x, y(e.spot.v) - y); if (r < near) { near = r; hit = e; } } if (hit != null) { spot(hit); return; }
            EldenLands.Pin pin = null; near = d(34); for (EldenLands.Pin p : EldenLands.PINS.values()) if (drawn(p)) { float r = (float) Math.hypot(x(p.x) - x, y(p.y) - y); if (r < near) { near = r; pin = p; } } if (pin != null) pick(EldenLands.LANDS.get(pin.landId)); else putDown();
        }
        /** Shown on the map: with a place here, and found, or in a land the player has reached */
        private boolean there(EldenBook.Entry e) { return e.spot != null && e.spot.realm.equals(realm) && (all() || e.done || book.landsSeen.contains(e.group)); }
        private float[] place(String m) { String[] f = m.split("\t"); if (f.length < 2 || !f[1].startsWith(realm + "@")) return null; String[] p = f[1].substring(realm.length() + 1).split(","); try { return p.length == 2 ? new float[] {Float.parseFloat(p[0]), Float.parseFloat(p[1])} : null; } catch (NumberFormatException e) { return null; } }
        /** The worlds the player can turn to: the one below and the shadow's once they have been there or hold a piece of their map */
        private boolean goes(int i) { if (i == 0 || all() || realm.equals(REALMS[i])) return true; if (live == null) return false; if (live.realm.equals(REALMS[i]) || EldenLands.fragments(REALMS[i], live.goods.keySet()) != 0) return true; for (EldenLands.Pin p : EldenLands.PINS.values()) if (p.realm.equals(REALMS[i]) && visited.contains(EldenLands.LANDS.get(p.landId).name)) return true; return false; }
        private int worlds() { int n = 0; for (int i = 0; i < 3; i++) if (goes(i)) n++; return n; }
        /** Drawn: what has been seen, and where the road goes */
        private boolean drawn(EldenLands.Pin p) {
            if (!p.realm.equals(realm)) return false; EldenLands.Land l = EldenLands.LANDS.get(p.landId); if (p.landId.equals("ashen") != done.contains("farum.maliketh") && (p.landId.equals("ashen") || p.landId.equals("leyndell"))) return false;
            if (all() || p.landId.equals(sel) || visited.contains(l.name) || told.contains(l.id) || EldenLands.count(l, done) > 0) return true; EldenLands.Step s = EldenLands.next(done, shadow()); return s != null && s.land.equals(l.id);
        }
        private void words(Canvas c, String s, float x, float y, float size, int color) { q.setTypeface(mapFace()); q.setTextSize(size); q.setTextAlign(Paint.Align.CENTER); q.setShadowLayer(d(3), 0, 0, 0xFF000000); q.setColor(color); c.drawText(s, x, y, q); c.drawText(s, x, y, q); q.clearShadowLayer(); }

        @Override protected void onDraw(Canvas c) {
            int w = getWidth(), h = getHeight(); long t = android.os.SystemClock.uptimeMillis(); if (scale == 0) scale = Math.max(least(), dp * 0.62f); if (cx < 0) { cx = EldenLands.across(43); cy = EldenLands.down(37); }
            if (flying) { float a = Math.min(1, (t - flyAt) / 420f), k = a * a * (3 - 2 * a); cx = fromX + (toX - fromX) * k; cy = fromY + (toY - fromY) * k; if (a >= 1) flying = false; else postInvalidateOnAnimation(); } keepIn();
            c.drawColor(realm.equals("M01") ? 0xFF070707 : 0xFF241F18);
            if (map != null) { mat.reset(); float m = WIDE * scale / map.getWidth(); mat.postScale(m, m); mat.postTranslate(x(0), y(0)); c.drawBitmap(map, mat, q); }
            // Guidance: from the player to where the road goes, as the light of a Site of Grace leans
            boolean me = live != null && live.onMap && live.realm.equals(realm); EldenLands.Step s = EldenLands.next(done, shadow()); EldenLands.Pin pin = s == null ? null : EldenLands.PINS.get(s.land); EldenWorld.Spot to = goal; if (to == null && pin != null) { to = new EldenWorld.Spot(); to.realm = pin.realm; to.u = pin.x; to.v = pin.y; }
            if (me && to != null && to.realm.equals(realm)) {
                float x = x(live.mapU), y = y(live.mapV), dx = x(to.u) - x, dy = y(to.v) - y, far = (float) Math.hypot(dx, dy); if (far > d(40)) { dx /= far; dy /= far; float a = d(16), b = Math.min(far - d(20), d(140)); float sw = 0.75f + 0.25f * (float) Math.sin(t / 700.0);
                    for (int i = 0; i < 3; i++) { float g = d(i == 0 ? 11 : i == 1 ? 5 : 1.8f); int col = i == 0 ? 0x58FFC94A : i == 1 ? 0xA0FFD873 : 0xFFFFF6D0; q.setShader(new LinearGradient(x + dx * a, y + dy * a, x + dx * b, y + dy * b, new int[] {col, col, col & 0xFFFFFF}, new float[] {0, 0.25f, 1}, Shader.TileMode.CLAMP)); Path p = new Path(); p.moveTo(x + dx * a, y + dy * a); p.lineTo(x + dx * b * 0.4f - dy * g, y + dy * b * 0.4f + dx * g); p.lineTo(x + dx * b, y + dy * b); p.lineTo(x + dx * b * 0.4f + dy * g, y + dy * b * 0.4f - dx * g); p.close(); q.setAlpha(Math.round(255 * sw)); c.drawPath(p, q); } q.setShader(null); q.setAlpha(255); if (isShown() && tab == MAP) postInvalidateDelayed(50); }
            }
            for (EldenLands.Pin p : EldenLands.PINS.values()) {
                if (!drawn(p)) continue; float x = x(p.x), y = y(p.y); if (x < -d(60) || y < -d(60) || x > w + d(60) || y > h + d(60)) continue; EldenLands.Land l = EldenLands.LANDS.get(p.landId); boolean k = knows(l), on = p.landId.equals(sel); float z = d(on ? 58 : 46); Bitmap b = pic(p.drawing, this::invalidate);
                if (on) { q.setShader(new RadialGradient(x, y, z * 0.9f, 0x90EBC878, 0, Shader.TileMode.CLAMP)); c.drawCircle(x, y, z * 0.9f, q); q.setShader(null); }
                if (b != null) fit(c, b, x - z / 2, y - z / 2, z, z, q); else { q.setColor(NIGHT); diamond(c, x, y, d(9), q); q.setColor(GOLD); diamond(c, x, y, d(6), q); } if (k) words(c, l.name, x, y + z / 2 + d(11), d(13.5f), on ? LIT : TEXT);
            }
            // The graces and the great foes, small from afar; a name for each once there is room
            if (book != null) for (int k = 0; k < 2; k++) if (k == 0 ? showGraces : showFoes) for (EldenBook.Entry e : book.shelves.get(k).all) {
                if (!there(e)) continue; float x = x(e.spot.u), y = y(e.spot.v); if (x < -d(30) || y < -d(30) || x > w + d(30) || y > h + d(30)) continue; float z = Math.min(d(k == 0 ? 30 : 34), Math.max(d(13), scale / dp * d(17))); Bitmap b = pic(k == 0 ? "MENU_MAP_01_Bonfire.png" : e.done ? "MENU_MAP_memo_20.png" : "MENU_MAP_Enemy_01.png", this::invalidate); if (b == null) continue;
                q.setAlpha(k == 0 ? e.done ? 255 : 90 : e.done ? 110 : 255); fit(c, b, x - z / 2, y - z / 2, z, z, q); q.setAlpha(255); if (scale > dp * 1.25f && (k == 1 || e.done || all())) words(c, title(e), x, y + z / 2 + d(10), d(12), e.done ? TEXT : SOFT);
            }
            if (live != null && live.lost != null && live.lost.realm.equals(realm)) { float x = x(live.lost.u), y = y(live.lost.v), z = d(44); q.setShader(new RadialGradient(x, y, z * 0.7f, 0xB0D8E070, 0, Shader.TileMode.CLAMP)); c.drawCircle(x, y, z * 0.7f, q); q.setShader(null); Bitmap b = pic("MENU_MAP_DropSoul.png", this::invalidate); if (b != null) fit(c, b, x - z / 2, y - z / 2, z, z, q); words(c, n(live.lostRunes), x, y + z / 2 + d(8), d(13.5f), LIT); }
            if (goal != null && goal.realm.equals(realm)) { float x = x(goal.u), y = y(goal.v), z = d(46); Bitmap b = pic("MENU_MAP_Marker.png", this::invalidate); if (b != null) fit(c, b, x - d(12), y - d(52), d(24), d(54), q); else { q.setColor(LIT); diamond(c, x, y, d(7), q); } words(c, goal.name, x, y + d(15), d(14), LIT); }
            for (String m : marks) { float[] p = place(m); if (p == null) continue; float x = x(p[0]), y = y(p[1]), z = d(m.equals(stamp) ? 38 : 30); Bitmap b = pic(stampOf(m.split("\t")[0]), this::invalidate); if (b != null) fit(c, b, x - z / 2, y - z / 2, z, z, q); else { q.setColor(0xFF5B8F6B); c.drawCircle(x, y, z / 3, q); } }
            if (putting != null) { Bitmap b = pic("MENU_MAP_Cursor_01.png", this::invalidate); float z = d(44); if (b != null) fit(c, b, x(putting[0]) - z / 2, y(putting[1]) - z / 2, z, z, q); }
            if (me) { float x = x(live.mapU), y = y(live.mapV), z = d(44); q.setShader(new RadialGradient(x, y, d(26), 0x80FFE08A, 0, Shader.TileMode.CLAMP)); c.drawCircle(x, y, d(26), q); q.setShader(null); Bitmap b = pic("MENU_MAP_Host.png", this::invalidate); if (b != null) fit(c, b, x - d(17), y - d(17), d(34), d(34), q); else { q.setColor(LIT); diamond(c, x, y, z / 5, q); } }
            // The place's name on the game's stroke of ink, and the compass, which turns to another world where there is one
            String name = live != null && live.realm.equals(realm) && !live.placeLabel.isEmpty() ? live.placeLabel : REALM_NAMES[java.util.Arrays.asList(REALMS).indexOf(realm)]; q.setShader(new LinearGradient(0, 0, 0, d(70), 0xB0000000, 0, Shader.TileMode.CLAMP)); c.drawRect(0, 0, w, d(70), q); q.setShader(null);
            q.setTypeface(mapFace()); q.setTextSize(d(21)); q.setTextAlign(Paint.Align.LEFT); q.setShadowLayer(d(3), 0, d(1), 0xFF000000); q.setColor(LIT); c.drawText(name, d(20), d(31), q); if (live != null && !live.realm.equals(realm)) { q.setTextSize(d(13.5f)); q.setColor(SOFT); c.drawText("You are elsewhere", d(20), d(49), q); } q.clearShadowLayer();
            Bitmap b = pic("MENU_MAP_Bearing.png", this::invalidate); if (b != null) fit(c, b, w - d(60), d(6), d(48), d(54), q);
            if (book != null) for (int k = 0; k < 2; k++) { Bitmap g = pic(k == 0 ? "MENU_MAP_01_Bonfire.png" : "MENU_MAP_Enemy_01.png", this::invalidate); if (g != null) { boolean on = k == 0 ? showGraces : showFoes; float y = d(88 + 48 * k); q.setColor(on ? 0x90000000 : 0x50000000); c.drawCircle(w - d(36), y + d(19), d(21), q); q.setAlpha(on ? 255 : 90); fit(c, g, w - d(53), y + d(2), d(34), d(34), q); q.setAlpha(255); } }
            if (worlds() > 1) words(c, "Other maps", w - d(38), d(72), d(12.5f), LIT);
        }
    }

    /** What the game calls out itself, here too: where one has come to, a great foe felled, a thing found. One after the other, over everything, and never in a finger's way */
    private final class Herald extends View {
        private final ArrayDeque<Object[]> line = new ArrayDeque<>(); private Object[] now; private long since; private final Paint q = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); Herald(Context c) { super(c); }
        @Override public boolean onTouchEvent(MotionEvent e) { return false; }
        void place(String s) { put(new Object[] {0, s, TEXT}); } void felled(String s) { put(new Object[] {1, "GREAT ENEMY FELLED", 0xFFE5C56A, s}); } void say(String s, int color) { put(new Object[] {1, s, color, ""}); }
        void found(char kind, int id) { String s = called(kind, id); if (!s.isEmpty() && tab != BAG && line.size() < 5) put(new Object[] {2, s, LIT, kind, id}); }
        private void put(Object[] o) { line.add(o); if (now == null) { now = line.poll(); since = 0; } invalidate(); }
        @Override protected void onDraw(Canvas c) {
            if (now == null) return; long t = android.os.SystemClock.uptimeMillis(); if (since == 0) since = t; int kind = (Integer) now[0]; long all = kind == 2 ? 2200 : 3800, at = t - since; if (at >= all) { now = line.poll(); since = 0; invalidate(); return; }
            float a = Math.min(1, Math.min(at / 450f, (all - at) / 700f)); int w = getWidth(), h = getHeight(), al = Math.max(0, Math.round(a * 255)); String s = (String) now[1]; q.setTextAlign(Paint.Align.CENTER);
            if (kind == 2) {
                float y = h - d(FOOT + 58), bh = d(48), bw = w * 0.62f, x = (w - bw) / 2; Bitmap b = pic("MENU_FL_Itemlog_1.png", this::invalidate); q.setAlpha(al); if (b != null) c.drawBitmap(b, null, new RectF(x - d(30), y - d(4), x + bw + d(30), y + bh + d(4)), q); else { q.setColor(0xFF0C0B09); q.setAlpha(al * 4 / 5); c.drawRect(x, y, x + bw, y + bh, q); }
                EldenItems.Item i = table((Character) now[3], (Integer) now[4]); Bitmap p = i == null ? null : pic(EldenItems.picture(i.icon), this::invalidate); q.setAlpha(al); if (p != null) fit(c, p, x + d(46), y + d(3), d(42), d(42), q); q.setTypeface(face()); q.setTextSize(d(16)); q.setColor((Integer) now[2]); q.setAlpha(al); c.drawText(s, w / 2f + d(22), y + bh / 2 + d(6), q);
            } else {
                float y = h * 0.4f, z = d(kind == 0 ? 34 : 32), band = d(kind == 0 ? 44 : 52); q.setShader(new LinearGradient(0, y - band, 0, y + band, new int[] {0, 0xC8000000, 0xC8000000, 0}, new float[] {0, 0.3f, 0.7f, 1}, Shader.TileMode.CLAMP)); q.setAlpha(al); c.drawRect(0, y - band, w, y + band, q); q.setShader(null);
                q.setTypeface(kind == 0 ? mapFace() : face()); q.setTextSize(z * (1 + 0.03f * at / all)); while (q.measureText(s) > w - d(40)) q.setTextSize(q.getTextSize() * 0.94f); q.setColor((Integer) now[2]); q.setAlpha(al); c.drawText(s, w / 2f, y + z * 0.34f, q); String under = kind == 1 ? (String) now[3] : "";
                if (!under.isEmpty()) { q.setTextSize(d(16)); q.setColor(SOFT); q.setAlpha(al); c.drawText(under, w / 2f, y + z * 0.34f + d(24), q); } if (kind == 0) { q.setShader(new LinearGradient(w * 0.2f, 0, w * 0.8f, 0, new int[] {0, 0xFFC9AF74, 0}, null, Shader.TileMode.CLAMP)); q.setAlpha(al); c.drawRect(w * 0.2f, y + d(20), w * 0.8f, y + d(20) + dp, q); q.setShader(null); }
            }
            q.setAlpha(255); postInvalidateOnAnimation();
        }
    }
}
