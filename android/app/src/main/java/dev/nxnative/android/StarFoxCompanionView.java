package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * Star Fox's companion for the second screen, after what Star Fox 64 3D had on its lower one: the mission's briefing while a stage runs, the Lylat map with the run's route by
 * difficulty (blue, yellow, red), each mission's hits and who came back, the run's total and the record. It follows the game by itself (Native.gameArea: what the game's own log
 * says of its levels): a stage opens its briefing, its results screen asks for the report, and the way to the next one draws itself on the map. Hits, wingmates and Challenge Mode's
 * goals are the player's to enter: nothing of the game's memory is read.
 */
final class StarFoxCompanionView extends LinearLayout {
    private static final int INK = 0xFF061022, TEXT = 0xFFF4F8FF, SOFT = 0xFFB4C4DE, MUTED = 0xFF7F93B4, ACCENT = 0xFF46A6FF, GOLD = 0xFFFFC94A, GREEN = 0xFF4FE39A, RED = 0xFFFF5D62, BLUE = 0xFF4C9BFF,
            YELLOW = 0xFFFFD23F, LINE = 0x2EA9CBFF;
    private static final int[] LANE = {BLUE, YELLOW, RED};
    private static final String[] LANE_NAME = {"Easy route", "Medium route", "Hard route"}, WING = {"Falco", "Peppy", "Slippy"};
    private static final String[] MODE = {"Normal", "Expert", "Easy"};   // by StarFoxLog's mode
    private static final int MISSION = 0, MAP = 1, LOG = 2, FACE = 3, OPTIONS = 4, TABS = 5;
    private static final String[] TAB = {"Mission", "Map", "Records", "Face", "Options"};
    /** Exo 2 for names and numbers, Barlow Semi Condensed for the rest (assets/companion, SIL OFL 1.1); a sign they lack comes from the phone's own fonts */
    static Typeface CAPS, BODY, NUM;
    static void fonts(Context c) {   // (KartCompanionView too)
        if (CAPS != null) return;
        try { BODY = Typeface.createFromAsset(c.getAssets(), "companion/body.ttf"); NUM = Typeface.createFromAsset(c.getAssets(), "companion/bold.ttf"); CAPS = Typeface.createFromAsset(c.getAssets(), "companion/display.ttf"); }
        catch (RuntimeException e) { BODY = Typeface.create("sans-serif-condensed", Typeface.NORMAL); NUM = Typeface.create("sans-serif-condensed", Typeface.BOLD); CAPS = Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC); }
    }

    private final String titleId;
    private final SharedPreferences prefs;
    private final StarFoxLog log;
    private final Tab[] tabs = new Tab[TABS];
    private final TextView fps, fpsNote;
    private final LinearLayout body;
    private TextView timer;
    private int tab = MAP;
    private StarFoxLog.Stage picked = StarFoxLog.STAGES[0];
    // What the game said, for as long as its process lives (the view can be made again meanwhile): the last event taken, where it is (StarFoxLog.areaOf) and since when
    private static int seen; private static String area = "", clocked = ""; private static long since;   // clocked: the stage the mission clock runs for
    private StarFoxLog.Result report;   // the mission whose report is open
    private int hits;
    private final boolean[] back = {true, true, true};
    private int mode;   // StarFoxLog.NORMAL, EXPERT, EASY_MODE
    private boolean goals;   // a stage's Challenge Mode goals in place of its routes
    private boolean drawn = true;   // false: the run's newest leg (and medal) has yet to draw itself on the map
    private boolean generating;
    private final float[] rate = new float[8];
    private final Runnable tick = new Runnable() { @Override public void run() { live(); postDelayed(this, 500); } };

    StarFoxCompanionView(Context c, String titleId) {
        super(c);
        fonts(c);
        this.titleId = titleId;
        prefs = Prefs.of(c);
        mode = Math.max(0, Math.min(2, prefs.getInt(key("mode"), prefs.getBoolean(key("expert"), false) ? StarFoxLog.EXPERT : StarFoxLog.NORMAL)));
        log = StarFoxLog.load(prefs.getString(key("runs"), ""));
        StarFoxLog.Run r = log.now();
        if (r != null && r.last() != null) picked = StarFoxLog.stage(r.last().next.isEmpty() ? r.last().stage : r.last().next);
        setOrientation(VERTICAL);
        setBackground(new Space());

        LinearLayout bar = row(); bar.setBackground(new Bar()); bar.setPadding(dp(4), 0, dp(12), 0);
        for (int i = 0; i < TABS; i++) {
            final int t = i;
            tabs[i] = new Tab(c, i);
            tabs[i].setOnClickListener(v -> { if (t == MISSION && tab == MISSION) report = null; open(t); });
            if (i == FACE && !FaceView.there(c)) tabs[i].setVisibility(GONE);   // only with a model of the player's own
            bar.addView(tabs[i], new LayoutParams(0, dp(50), 1));
        }
        LinearLayout f = column(); f.setGravity(Gravity.END | Gravity.CENTER_VERTICAL); f.setMinimumWidth(dp(56));
        fps = text("", 20, TEXT, CAPS); fps.setIncludeFontPadding(false); fps.setGravity(Gravity.END);
        fpsNote = text("", 11, MUTED, NUM); fpsNote.setIncludeFontPadding(false); fpsNote.setGravity(Gravity.END);
        f.addView(fps); f.addView(fpsNote);
        bar.addView(f, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT));
        addView(bar, new LayoutParams(LayoutParams.MATCH_PARENT, dp(50)));
        body = new LinearLayout(c);
        body.setOrientation(VERTICAL); body.setPadding(dp(12), dp(10), dp(12), dp(10));
        addView(body, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        show();
    }

    private String key(String k) { return "sf_" + k + "@" + titleId; }
    private String medalKey(StarFoxLog.Stage s) { return key((mode == StarFoxLog.EXPERT ? "medal_x_" : "medal_") + s.name.replace(' ', '_')); }
    private boolean medal(StarFoxLog.Stage s) { return mode != StarFoxLog.EASY_MODE && prefs.getBoolean(medalKey(s), false); }
    private String goalKey(StarFoxLog.Stage s) { return key("goals_" + s.name.replace(' ', '_')); }   // a bit for each of StarFoxGoals' twelve
    private int goalsMet(StarFoxLog.Stage s) { return Integer.bitCount(prefs.getInt(goalKey(s), 0)); }
    private int medals() { int n = 0; for (StarFoxLog.Stage s : StarFoxLog.STAGES) if (medal(s)) n++; return n; }
    private void save() { prefs.edit().putString(key("runs"), log.save()).apply(); }

    // ---------- Following the game ----------
    static void forget() { seen = 0; area = clocked = ""; since = 0; }
    /** The game's events (Native.gameArea's text), those not taken yet */
    void follow(String raw) {
        if (raw == null || raw.isEmpty()) return;
        String[] lines = raw.trim().split("\n");
        int top = number(lines[lines.length - 1]);
        if (top == seen) return;
        if (top < seen) forget();   // a new game in the same process
        for (String l : lines) { int n = number(l); if (n > seen) { seen = n; String[] w = l.split(" ", 3); event(w.length > 1 ? w[1] : "", w.length > 2 ? w[2] : ""); } }
        show();
    }
    private static int number(String l) { try { return Integer.parseInt(l.substring(0, Math.max(0, l.indexOf(' ')))); } catch (NumberFormatException e) { return 0; } }
    private void event(String kind, String what) {
        StarFoxLog.Run r = log.now(); StarFoxLog.Result l = r == null ? null : r.last();
        if (kind.equals("left")) { area = ""; return; }
        if (kind.equals("level")) {
            area = StarFoxLog.areaOf(what, l == null ? "" : l.stage.startsWith("Venom") && r.missions.size() > 1 ? r.missions.get(r.missions.size() - 2).stage : l.stage);
            if (area.isEmpty() && l != null && StarFoxLog.finalBoss(what) && l.stage.startsWith("Venom")) { area = l.stage; return; }   // its own level, of the same mission
            StarFoxLog.Stage s = StarFoxLog.stage(area); if (s == null) { clocked = ""; return; }
            log.enter(s.name, System.currentTimeMillis(), mode); save();
            report = null; picked = s; tab = MISSION; if (!clocked.equals(s.name)) { clocked = s.name; since = SystemClock.elapsedRealtime(); } goals = false;   // (a report not given: its stage's page still has the button)
        } else if (kind.equals("result")) {   // the game shows the hits now: the moment to copy them
            StarFoxLog.Stage s = StarFoxLog.stage(area); if (s == null) s = StarFoxLog.named(what, "");
            if (s != null && l != null && l.stage.equals(s.name)) ask(l);
        } else if (kind.equals("next")) {
            StarFoxLog.Stage s = log.next(what, System.currentTimeMillis(), mode); if (s == null) return;
            save(); drawn = false; picked = s;
            if (report == null) tab = MAP;
        }
    }
    private void ask(StarFoxLog.Result m) { report = m; hits = Math.max(0, m.hits); System.arraycopy(m.back, 0, back, 0, 3); tab = MISSION; }
    private void live() {
        follow(Native.gameArea());
        boolean ok = Native.fps(rate);
        fps(ok, rate[0], rate[1], ok && rate[3] == 1);
        clock();
    }
    void fps(boolean ok, float game, float shown, boolean gen) {
        fps.setText(!ok ? "" : String.valueOf(Math.round(gen ? shown : game)));
        fpsNote.setText(!ok ? "" : gen ? "FPS from " + Math.round(game) : "FPS");
        if (gen != generating) { generating = gen; if (tab == OPTIONS) show(); }
    }
    private void clock() {
        if (timer == null || StarFoxLog.stage(area) == null || picked != StarFoxLog.stage(area)) return;
        long s = (SystemClock.elapsedRealtime() - since) / 1000;
        timer.setText(String.format(java.util.Locale.ROOT, "%d:%02d", s / 60, s % 60));
    }

    // ---------- Screens ----------
    void open(int t) { tab = t; show(); body.setAlpha(.25f); body.setTranslationY(dp(5)); body.animate().alpha(1).translationY(0).setDuration(150).start(); }
    private void show() {
        for (int i = 0; i < TABS; i++) tabs[i].on(i == tab, i == MISSION && (report != null && tab != MISSION));
        body.removeAllViews(); timer = null;
        if (tab == FACE) face(); else if (tab == MAP) map(); else if (tab == LOG) records(); else if (tab == OPTIONS) options(); else if (report != null) debrief(); else briefing();
    }

    private void briefing() {
        StarFoxLog.Stage s = picked;
        boolean here = s.name.equals(area);
        LinearLayout top = row();
        top.addView(new Planet(getContext(), s), new LayoutParams(dp(68), dp(62)));
        LinearLayout c = column();
        c.addView(head(s.col == 0 ? "Mission 1" : (s.col == 6 ? "Final mission" : "Mission " + (s.col + 1)) + "  \u2022  " + LANE_NAME[s.lane], 14, s.col == 0 ? SOFT : LANE[s.lane], NUM));
        TextView name = text(s.name, 29, TEXT, CAPS); name.setIncludeFontPadding(false); c.addView(name);
        int best = log.best(s.name, mode);
        c.addView(text((mode == StarFoxLog.EASY_MODE ? "No medals on Easy" : "Medal: " + s.hits + " hits, all wingmates safe") + (best >= 0 ? "  \u2022  Best " + best : ""), 14, SOFT, BODY), top(2, LayoutParams.WRAP_CONTENT, 0));
        LayoutParams cp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cp.leftMargin = dp(6);
        top.addView(c, cp);
        LinearLayout side = column(); side.setGravity(Gravity.CENTER_HORIZONTAL); side.setPadding(dp(4), 0, 0, 0);
        if (mode != StarFoxLog.EASY_MODE) {
            Medal m = new Medal(getContext(), medal(s)); m.setContentDescription(medal(s) ? "Medal won. Tap to take it off" : "No medal yet. Tap if you have it");
            m.setOnClickListener(v -> { prefs.edit().putBoolean(medalKey(s), !medal(s)).apply(); show(); });
            side.addView(m, new LayoutParams(dp(44), dp(40)));
        }
        timer = text(here ? "0:00" : "", 16, TEXT, NUM); timer.setIncludeFontPadding(false);
        if (here) side.addView(timer);
        top.addView(side);
        body.addView(top);
        clock();

        StarFoxLog.Run run = log.now(); StarFoxLog.Result flown = run == null ? null : run.of(s.name);
        LinearLayout pick = segments(new String[] {s.exits.length == 0 ? "Briefing" : "Routes", "Challenges " + goalsMet(s) + "/12"}, goals ? 1 : 0, i -> { goals = i == 1; show(); });
        LinearLayout line = row(); line.addView(pick, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        if (flown != null) {
            TextView t = button(flown.hits < 0 ? "Enter hits" : flown.hits + " hits", v -> { ask(flown); open(MISSION); }, flown.hits < 0 && !here);
            line.addView(t, wrap(8));
        }
        body.addView(line, top(8, LayoutParams.WRAP_CONTENT, 0));
        if (goals) { checklist(s); return; }

        ScrollView sv = scroll(); sv.setFillViewport(true);
        LinearLayout in = column();
        in.addView(new Comms(getContext(), s.tip, here));
        LinearLayout ex = row(); ex.setGravity(Gravity.FILL_VERTICAL);
        for (int i = 0; i < s.exits.length; i++) {
            StarFoxLog.Exit e = s.exits[i]; StarFoxLog.Stage to = StarFoxLog.stage(e.to);
            boolean taken = flown != null && flown.next.equals(e.to);
            LinearLayout q = panel(taken); tap(q, v -> { picked = to; open(MISSION); });
            boolean few = s.exits.length < 3; q.setPadding(dp(few ? 10 : 9), dp(7), dp(8), dp(7));
            LinearLayout h = row(); if (few) h.addView(new Planet(getContext(), to), new LayoutParams(dp(34), dp(32)));
            LinearLayout nc = column(); TextView n = head(e.to, 17, TEXT, CAPS); n.setSingleLine(); nc.addView(n);
            String way = new String[] {"Easy", "Medium", "Hard"}[to.lane];
            nc.addView(head(taken ? "Your route" : e.end == StarFoxLog.ACCOMPLISHED ? way + (few ? "  \u2022  Special goal" : "  \u2022  Special") : e.end == StarFoxLog.WARP ? way + "  \u2022  Warp" : few ? LANE_NAME[to.lane] : way, 12, taken ? GREEN : LANE[to.lane], NUM), top(1, LayoutParams.WRAP_CONTENT, 0));
            h.addView(nc, few ? wrap(6) : wrap(0));
            q.addView(h);
            q.addView(text(e.how, 13.5f, SOFT, BODY), top(3, LayoutParams.WRAP_CONTENT, 0));
            q.setContentDescription("To " + e.to + ": " + e.how);
            LayoutParams lp = new LayoutParams(0, s.exits.length > 1 ? LayoutParams.MATCH_PARENT : LayoutParams.WRAP_CONTENT, s.exits.length == 2 && e.how.length() > 70 ? 1.5f : 1); if (i > 0) lp.leftMargin = dp(8);
            ex.addView(q, lp);
        }
        in.addView(ex, s.exits.length > 1 ? top(8, 0, 1) : top(8, LayoutParams.WRAP_CONTENT, 0));
        sv.addView(in);
        body.addView(sv, top(8, 0, 1));
    }

    /** Challenge Mode's goals of a stage: six on Normal, six on Expert, ticked by a tap */
    private void checklist(StarFoxLog.Stage s) {
        ScrollView sv = scroll();
        LinearLayout two = row(); two.setGravity(Gravity.TOP);
        String[] g = StarFoxGoals.of(s.name); int have = prefs.getInt(goalKey(s), 0);
        for (int side = 0; side < 2; side++) {
            LinearLayout c = column(); int first = side * StarFoxGoals.EACH;
            c.addView(text((side == 0 ? "Normal " : "Expert ") + Integer.bitCount(have >> first & 63) + "/6", 13, MUTED, NUM));
            for (int i = first; i < first + StarFoxGoals.EACH && i < g.length; i++) {
                final int bit = 1 << i; boolean met = (have & bit) != 0;
                LinearLayout q = panel(met); q.setOrientation(HORIZONTAL); q.setGravity(Gravity.CENTER_VERTICAL); q.setPadding(dp(8), dp(6), dp(8), dp(6)); q.setMinimumHeight(dp(48));
                q.addView(new Check(getContext(), met), new LayoutParams(dp(20), dp(20)));
                LayoutParams wp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); wp.leftMargin = dp(8);
                q.addView(text(g[i], 14, met ? SOFT : TEXT, BODY), wp);
                q.setContentDescription(g[i] + (met ? ", done" : ", not done"));
                tap(q, v -> { int at = sv.getScrollY(); prefs.edit().putInt(goalKey(s), prefs.getInt(goalKey(s), 0) ^ bit).apply(); show(); View b = body.getChildAt(body.getChildCount() - 1); if (b instanceof ScrollView) b.post(() -> b.scrollTo(0, at)); });
                c.addView(q, top(5, LayoutParams.WRAP_CONTENT, 0));
            }
            LayoutParams lp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (side > 0) lp.leftMargin = dp(8);
            two.addView(c, lp);
        }
        sv.addView(two);
        body.addView(sv, top(8, 0, 1));
    }

    private void debrief() {
        StarFoxLog.Result m = report;
        StarFoxLog.Stage s = StarFoxLog.stage(m.stage); boolean easy = mode == StarFoxLog.EASY_MODE;
        LinearLayout h = row();
        h.addView(new Planet(getContext(), s), new LayoutParams(dp(48), dp(46)));
        LinearLayout c = column();
        TextView name = text(s.name + " report", 24, TEXT, CAPS); name.setIncludeFontPadding(false); c.addView(name);
        TextView verdict = text("", 14, SOFT, BODY); c.addView(verdict);
        LayoutParams cp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cp.leftMargin = dp(6); h.addView(c, cp);
        Medal star = new Medal(getContext(), false); if (!easy) h.addView(star, new LayoutParams(dp(46), dp(46)));
        body.addView(h);

        LinearLayout p = panel(false);
        LinearLayout n = row(); n.setGravity(Gravity.CENTER);
        TextView count = text("", 46, TEXT, CAPS); count.setGravity(Gravity.CENTER); count.setIncludeFontPadding(false);
        Dial dial = new Dial(getContext(), s.hits); boolean[] won = {true};
        Runnable fresh = () -> {
            count.setText(String.valueOf(hits)); dial.invalidate();
            boolean all = back[0] && back[1] && back[2], medal = !easy && hits >= s.hits && all;
            verdict.setText(hits == 0 ? "Copy the hits the game shows" : easy ? "No medals on Easy" : medal ? "Medal earned" : hits < s.hits ? (s.hits - hits) + " more for the medal" : "No medal: a wingmate went down");
            verdict.setTextColor(medal ? GOLD : SOFT); count.setTextColor(medal ? GOLD : TEXT); star.won = medal; star.invalidate();
            if (medal && !won[0]) { star.setScaleX(1.7f); star.setScaleY(1.7f); star.setRotation(-40); star.animate().scaleX(1).scaleY(1).rotation(0).setDuration(380).setInterpolator(new android.view.animation.OvershootInterpolator()).start(); }   // it lights up
            won[0] = medal;
        };
        dial.set = v -> { hits = v; fresh.run(); };
        int[] step = {-10, -1, 1, 10};
        for (int i = 0; i < 4; i++) {
            if (i == 2) n.addView(count, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
            final int d = step[i];
            TextView b = button(d > 0 ? "+" + d : "\u2212" + -d, v -> { hits = Math.max(0, Math.min(999, hits + d)); fresh.run(); }, false);
            b.setTextSize(18); b.setPadding(0, dp(10), 0, dp(10)); b.setContentDescription((d > 0 ? "Add " : "Take off ") + Math.abs(d));
            LayoutParams bp = new LayoutParams(dp(54), LayoutParams.WRAP_CONTENT); if (i % 2 == 1) bp.leftMargin = dp(6);
            n.addView(b, bp);
        }
        p.addView(n);
        p.addView(dial, top(2, dp(36), 0));
        body.addView(p, top(8, LayoutParams.WRAP_CONTENT, 0));

        body.addView(text("Who made it back? Tap anyone who went down", 13, MUTED, NUM), top(8, LayoutParams.WRAP_CONTENT, 0));
        LinearLayout w = row();
        for (int i = 0; i < 3; i++) {
            final int k = i;
            LinearLayout q = panel(false); q.setOrientation(HORIZONTAL); q.setGravity(Gravity.CENTER_VERTICAL); q.setPadding(dp(10), dp(7), dp(8), dp(7));
            Check tick = new Check(getContext(), back[k]); tick.cross = true; q.addView(tick, new LayoutParams(dp(20), dp(20)));
            TextView t = text(WING[i], 16, TEXT, NUM); q.addView(t, wrap(8));
            Runnable look = () -> { tick.on = back[k]; tick.invalidate(); t.setTextColor(back[k] ? TEXT : RED); q.setContentDescription(WING[k] + (back[k] ? " made it back" : " went down")); };
            look.run();
            tap(q, v -> { back[k] = !back[k]; look.run(); fresh.run(); });
            LayoutParams lp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (i > 0) lp.leftMargin = dp(8);
            w.addView(q, lp);
        }
        body.addView(w, top(4, LayoutParams.WRAP_CONTENT, 0));
        body.addView(new View(getContext()), top(0, 0, 1));
        LinearLayout e = row();
        TextView no = button("Don't count it", v -> { StarFoxLog.Run r = log.now(); if (r != null && r.last() == m) log.drop(); else m.hits = -1; save(); report = null; open(MAP); }, false);
        TextView ok = button("Save report", v -> {
            m.hits = hits; System.arraycopy(back, 0, m.back, 0, 3);
            if (m.medal() && !easy) prefs.edit().putBoolean(medalKey(s), true).apply();
            save(); report = null; drawn = false; open(MAP);
        }, true);
        for (TextView t : new TextView[] {no, ok}) { t.setTextSize(16); t.setPadding(dp(8), dp(11), dp(8), dp(11)); }
        e.addView(no, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        LayoutParams op = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.5f); op.leftMargin = dp(8);
        e.addView(ok, op);
        body.addView(e);
        fresh.run();
    }

    private void map() {
        StarFoxLog.Run r = log.now();
        LinearLayout st = row();
        st.addView(figure("This run", String.valueOf(r == null ? 0 : r.total()), TEXT));
        st.addView(figure("Record", String.valueOf(log.record()), TEXT), wrap(20));
        if (mode != StarFoxLog.EASY_MODE) st.addView(figure("Medals", medals() + "/" + StarFoxLog.STAGES.length, GOLD), wrap(20));
        st.addView(new View(getContext()), new LayoutParams(0, 1, 1));
        LinearLayout key = column();
        for (int i = 2; i >= 0; i--) { LinearLayout k = row(); View d = new View(getContext()); d.setBackgroundColor(LANE[i]); k.addView(d, new LayoutParams(dp(14), dp(2))); TextView t = text(new String[] {"Easy", "Medium", "Hard"}[i], 11, SOFT, BODY); t.setIncludeFontPadding(false); k.addView(t, wrap(5)); key.addView(k, top(i == 2 ? 0 : 1, LayoutParams.WRAP_CONTENT, 0)); }
        st.addView(key, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        body.addView(st);
        body.addView(new MapView(getContext()), new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout q = panel(false); q.setOrientation(HORIZONTAL); q.setGravity(Gravity.CENTER_VERTICAL); q.setPadding(dp(8), dp(6), dp(8), dp(6));
        q.addView(new Planet(getContext(), picked), new LayoutParams(dp(40), dp(40)));
        LinearLayout c = column(); TextView name = text(picked.name, 18, TEXT, CAPS); name.setIncludeFontPadding(false); c.addView(name);
        int best = log.best(picked.name, mode);
        c.addView(text((mode == StarFoxLog.EASY_MODE ? LANE_NAME[picked.lane] : "Medal at " + picked.hits + " hits") + (best >= 0 ? "  \u2022  Best " + best : medal(picked) ? "" : "  \u2022  Not flown yet"), 13, SOFT, BODY));
        LayoutParams cp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cp.leftMargin = dp(6); q.addView(c, cp);
        q.addView(button("Open mission", v -> { goals = false; open(MISSION); }, true));
        body.addView(q, top(4, LayoutParams.WRAP_CONTENT, 0));
    }

    private boolean keep;   // the face stays as it is pulled
    private void face() {
        FaceView f = new FaceView(getContext(), keep);
        body.addView(f, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout b = row();
        TextView hint = text("Grab any part of the face and pull", 14, SOFT, BODY); b.addView(hint, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        b.addView(text("Hold shape", 14, TEXT, NUM));
        Switch w = new Switch(getContext(), keep); w.setContentDescription("Hold shape"); w.setOnClickListener(v -> { keep = !keep; f.hold(keep); w.set(keep); }); b.addView(w, wrap(4));
        b.addView(button("Reset", v -> f.reset(), false), wrap(10));
        body.addView(b, top(6, LayoutParams.WRAP_CONTENT, 0));
    }

    private void options() {
        ScrollView sv = scroll(); LinearLayout l = column();
        LinearLayout d = panel(false);
        d.addView(text("Difficulty", 17, TEXT, NUM));
        d.addView(text("Match what you play on. Medals and best hits are kept apart for each.", 14, SOFT, BODY));
        int[] order = {StarFoxLog.EASY_MODE, StarFoxLog.NORMAL, StarFoxLog.EXPERT}; int at = mode == StarFoxLog.EASY_MODE ? 0 : mode == StarFoxLog.NORMAL ? 1 : 2;
        d.addView(segments(new String[] {"Easy", "Normal", "Expert"}, at, i -> {
            mode = order[i]; prefs.edit().putInt(key("mode"), mode).apply();
            StarFoxLog.Run r = log.now(); if (r != null && r.total() == 0) { r.mode = mode; save(); }   // a run just begun takes it too
            show();
        }), top(8, LayoutParams.WRAP_CONTENT, 0));
        l.addView(d);
        if (BuildConfig.NX_LSFG) {
            boolean on = Lsfg.on(getContext(), titleId);
            LinearLayout g = panel(false); g.setOrientation(HORIZONTAL); g.setGravity(Gravity.CENTER_VERTICAL);
            LinearLayout c = column(); c.addView(text("Frame generation", 17, TEXT, NUM));
            c.addView(text(!on ? "Adds in-between frames for smoother motion. Controls feel a touch slower." : generating ? "On, and adding frames now." : "On. It steps back when the game needs all of the GPU.", 14, SOFT, BODY));
            g.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
            Switch w = new Switch(getContext(), on);
            g.addView(w, wrap(10));
            g.setContentDescription("Frame generation, " + (on ? "on" : "off"));
            View.OnClickListener flip = v -> { prefs.edit().putBoolean(OwnSetting.key("lsfg", titleId), !Lsfg.on(getContext(), titleId)).commit(); Lsfg.push(getContext(), titleId); show(); };
            w.setOnClickListener(flip); tap(g, flip);
            l.addView(g, top(8, LayoutParams.WRAP_CONTENT, 0));
        }
        LinearLayout a = panel(false);
        a.addView(text("How this screen works", 17, TEXT, NUM));
        a.addView(text("It follows the game by itself: a mission opens its briefing, its results screen asks for your hits, and your route draws itself on the map.", 14, SOFT, BODY));
        l.addView(a, top(8, LayoutParams.WRAP_CONTENT, 0));
        sv.addView(l); body.addView(sv, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
    }

    private void records() {
        ScrollView sv = scroll();
        LinearLayout l = column();
        int met = 0; for (StarFoxLog.Stage s : StarFoxLog.STAGES) met += goalsMet(s);
        LinearLayout st = row();
        st.addView(figure("Best run", String.valueOf(log.record()), TEXT));
        if (mode != StarFoxLog.EASY_MODE) st.addView(figure("Medals", medals() + "/" + StarFoxLog.STAGES.length, GOLD), wrap(22));
        st.addView(figure("Challenges", met + "/192", GREEN), wrap(22));
        st.addView(new View(getContext()), new LayoutParams(0, 1, 1));
        st.addView(button(MODE[mode], v -> open(OPTIONS), false));
        l.addView(st);
        LinearLayout grid = column();
        for (int i = 0; i < StarFoxLog.STAGES.length; i += 4) {
            LinearLayout w = row();
            for (int k = i; k < i + 4; k++) {
                StarFoxLog.Stage s = StarFoxLog.STAGES[k];
                LinearLayout q = panel(false); q.setOrientation(HORIZONTAL); q.setGravity(Gravity.CENTER_VERTICAL); q.setPadding(dp(4), dp(5), dp(4), dp(5));
                q.addView(new Planet(getContext(), s, medal(s)), new LayoutParams(dp(32), dp(34)));
                LinearLayout c = column();
                TextView n = text(s.name, 14, TEXT, NUM); n.setIncludeFontPadding(false); n.setSingleLine(); c.addView(n);
                int b = log.best(s.name, mode);   // (-1: none)
                TextView h = text((b < 0 ? "\u2013" : String.valueOf(b)) + " / " + s.hits, 13, b >= s.hits ? GOLD : MUTED, BODY); h.setIncludeFontPadding(false); c.addView(h, top(2, LayoutParams.WRAP_CONTENT, 0));
                LayoutParams cp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); cp.leftMargin = dp(3); q.addView(c, cp);
                q.setContentDescription(s.name + (medal(s) ? ", medal" : "") + (b >= 0 ? ", best " + b : ", not flown") + " of " + s.hits);
                tap(q, v -> { picked = s; goals = false; open(MISSION); });
                LayoutParams lp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); if (k > i) lp.leftMargin = dp(6);
                w.addView(q, lp);
            }
            grid.addView(w, top(i > 0 ? 6 : 0, LayoutParams.WRAP_CONTENT, 0));
        }
        l.addView(grid, top(8, LayoutParams.WRAP_CONTENT, 0));
        l.addView(text("Past runs", 17, TEXT, NUM), top(12, LayoutParams.WRAP_CONTENT, 0));
        if (log.runs.isEmpty()) l.addView(text("None yet. Fly a mission and your run shows up here by itself.", 14, SOFT, BODY));
        java.text.DateFormat day = java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM);
        for (int i = log.runs.size() - 1; i >= 0; i--) {
            StarFoxLog.Run r = log.runs.get(i);
            LinearLayout q = panel(false);
            LinearLayout h = row(); h.addView(text(r.total() + " hits", 17, r.total() > 0 && r.total() == log.record() ? GOLD : TEXT, CAPS)); h.addView(new View(getContext()), new LayoutParams(0, 1, 1)); h.addView(text(MODE[r.mode] + "  \u2022  " + day.format(new java.util.Date(r.at)), 13, MUTED, BODY));
            q.addView(h);
            q.addView(new Trail(getContext(), r), top(4, dp(48), 0));
            StringBuilder b = new StringBuilder(); for (StarFoxLog.Result m : r.missions) b.append(m.stage).append(m.hits >= 0 ? " " + m.hits + " hits. " : ". "); q.setContentDescription(b);
            l.addView(q, top(6, LayoutParams.WRAP_CONTENT, 0));
        }
        sv.addView(l);
        body.addView(sv, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
    }

    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); removeCallbacks(tick); post(tick); }
    @Override protected void onDetachedFromWindow() { removeCallbacks(tick); super.onDetachedFromWindow(); }

    // ---------- Pieces ----------
    private interface Number { void at(int n); }
    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private LinearLayout row() { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); l.setBaselineAligned(false); return l; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(getContext()); l.setOrientation(VERTICAL); return l; }
    private LinearLayout panel(boolean lit) { LinearLayout l = column(); l.setBackground(new Plate(lit ? 0xF0143A48 : 0xF0112240, lit ? 0x804FE39A : LINE, false)); l.setPadding(dp(12), dp(9), dp(12), dp(9)); return l; }
    private ScrollView scroll() { ScrollView v = new ScrollView(getContext()); v.setVerticalFadingEdgeEnabled(true); v.setFadingEdgeLength(dp(18)); v.setVerticalScrollBarEnabled(false); return v; }
    private LayoutParams wrap(int left) { LayoutParams lp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); lp.leftMargin = dp(left); return lp; }
    private LayoutParams top(int margin, int h, float w) { LayoutParams lp = new LayoutParams(LayoutParams.MATCH_PARENT, h, w); lp.topMargin = dp(margin); return lp; }
    private TextView text(CharSequence s, float sp, int color, Typeface f) {
        TextView t = new TextView(getContext());
        t.setText(s); t.setTextSize(sp); t.setTextColor(color); t.setTypeface(f);
        return t;
    }
    /** Pressed, it lights: over its own background */
    private void tap(View v, View.OnClickListener l) { v.setOnClickListener(l); Plate m = new Plate(0xFFFFFFFF, 0, false); v.setForeground(new RippleDrawable(android.content.res.ColorStateList.valueOf(0x50A9D4FF), null, m)); }
    private TextView button(String s, View.OnClickListener l, boolean main) {
        TextView t = text(s, 15, main ? INK : TEXT, NUM); t.setGravity(Gravity.CENTER); t.setIncludeFontPadding(false);
        t.setPadding(dp(16), dp(10), dp(16), dp(10)); t.setMinHeight(dp(38));
        t.setBackground(main ? new Plate(ACCENT, 0, true) : new Plate(0xFF22375C, 0x40A9CBFF, true));
        t.setOnClickListener(l); t.setForeground(new RippleDrawable(android.content.res.ColorStateList.valueOf(0x60FFFFFF), null, new Plate(0xFFFFFFFF, 0, true)));
        return t;
    }
    /** One of a few, side by side */
    private LinearLayout segments(String[] names, int at, Number set) {
        LinearLayout l = row(); l.setBackground(new Plate(0xF0060E1E, LINE, true)); l.setPadding(dp(3), dp(3), dp(3), dp(3));
        for (int i = 0; i < names.length; i++) {
            final int k = i; TextView t = text(names[i], 15, i == at ? INK : SOFT, NUM); t.setGravity(Gravity.CENTER); t.setIncludeFontPadding(false); t.setMinHeight(dp(34)); t.setPadding(dp(8), 0, dp(8), 0);
            if (i == at) t.setBackground(new Plate(TEXT, 0, true)); t.setSelected(i == at);
            t.setOnClickListener(v -> set.at(k)); l.addView(t, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        }
        return l;
    }
    private TextView head(String s, float sp, int color, Typeface f) { TextView t = text(s, sp, color, f); t.setIncludeFontPadding(false); return t; }
    private LinearLayout figure(String name, String value, int color) {
        LinearLayout c = column();
        TextView n = text(name, 12, MUTED, NUM), v = text(value, 21, color, CAPS); n.setIncludeFontPadding(false); v.setIncludeFontPadding(false);
        c.addView(n); c.addView(v);
        return c;
    }

    /** Every surface: a plate leaning like the letters do (lean: a button), or a quiet panel with small round corners */
    private final class Plate extends Drawable {
        private final int fill, line; private final boolean lean; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path();
        Plate(int fill, int line, boolean lean) { this.fill = fill; this.line = line; this.lean = lean; }
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); float o = line == 0 ? 0 : dp(.5f), l = b.left + o, t = b.top + o, r = b.right - o, m = b.bottom - o;
            path.reset();
            if (lean) { float k = Math.min(dp(9), b.height() * .24f); path.moveTo(l + k, t); path.lineTo(r, t); path.lineTo(r - k, m); path.lineTo(l, m); path.close(); p.setPathEffect(new android.graphics.CornerPathEffect(dp(3))); }
            else { path.addRoundRect(l, t, r, m, dp(7), dp(7), Path.Direction.CW); p.setPathEffect(null); }
            p.setStyle(Paint.Style.FILL); p.setColor(fill); g.drawPath(path, p);
            if (line != 0) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(dp(1)); p.setColor(line); g.drawPath(path, p); }
        }
        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
    private final class Bar extends Drawable {
        private final Paint p = new Paint();
        @Override public void draw(Canvas g) { Rect b = getBounds(); p.setColor(0xCC050B19); g.drawRect(b, p); p.setColor(LINE); g.drawRect(b.left, b.bottom - dp(1), b.right, b.bottom, p); }
        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
    /** A tab: its sign over its name; dot: something waits there */
    private final class Tab extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); private final int kind; private boolean on, dot;
        Tab(Context c, int kind) { super(c); this.kind = kind; setClickable(true); setContentDescription(TAB[kind]); setForeground(new RippleDrawable(android.content.res.ColorStateList.valueOf(0x40A9D4FF), null, new Plate(0xFFFFFFFF, 0, false))); }
        void on(boolean on, boolean dot) { this.on = on; this.dot = dot; setSelected(on); invalidate(); }
        @Override protected void onDraw(Canvas g) {
            float w = getWidth(), h = getHeight(), x = w / 2, y = h * .37f, r = dp(9); int c = on ? TEXT : MUTED;
            if (on) {
                p.setStyle(Paint.Style.FILL); p.setColor(0xFF000000); p.setShader(new LinearGradient(0, 0, 0, h, 0x0046A6FF, 0x5546A6FF, Shader.TileMode.CLAMP)); g.drawRect(dp(3), 0, w - dp(3), h, p); p.setShader(null);
                p.setColor(ACCENT); g.drawRect(dp(3), h - dp(3), w - dp(3), h, p);
            }
            p.setColor(c); p.setStrokeWidth(dp(2)); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND); p.setStyle(Paint.Style.STROKE);
            if (kind == MISSION) { for (int i = 0; i < 4; i++) { int a = i % 2 == 0 ? -1 : 1, b = i < 2 ? -1 : 1; path.reset(); path.moveTo(x + a * r, y + b * r * .4f); path.lineTo(x + a * r, y + b * r); path.lineTo(x + a * r * .4f, y + b * r); g.drawPath(path, p); } p.setStyle(Paint.Style.FILL); g.drawCircle(x, y, dp(2.6f), p); }
            else if (kind == MAP) { path.reset(); path.moveTo(x - r, y + r * .5f); path.lineTo(x, y - r * .6f); path.lineTo(x + r, y + r * .5f); g.drawPath(path, p); p.setStyle(Paint.Style.FILL); g.drawCircle(x - r, y + r * .5f, dp(3.4f), p); g.drawCircle(x, y - r * .6f, dp(3.4f), p); g.drawCircle(x + r, y + r * .5f, dp(3.4f), p); }
            else if (kind == LOG) { star(path, x, y + dp(1), r * 1.15f); g.drawPath(path, p); }
            else if (kind == FACE) { g.drawCircle(x, y, r, p); g.drawArc(x - r * .5f, y - r * .45f, x + r * .5f, y + r * .55f, 20, 140, false, p); p.setStyle(Paint.Style.FILL); g.drawCircle(x - r * .38f, y - r * .25f, dp(1.5f), p); g.drawCircle(x + r * .38f, y - r * .25f, dp(1.5f), p); }
            else for (int i = -1; i < 2; i++) { float yy = y + i * r * .75f, k = x + (i == 0 ? -.35f : .35f) * r; p.setStyle(Paint.Style.STROKE); g.drawLine(x - r, yy, x + r, yy, p); p.setStyle(Paint.Style.FILL); g.drawCircle(k, yy, dp(3), p); }
            if (dot) { p.setStyle(Paint.Style.FILL); p.setColor(GOLD); g.drawCircle(x + r + dp(5), y - r + dp(1), dp(4), p); }
            p.setStyle(Paint.Style.FILL); p.setColor(c); p.setTypeface(NUM); p.setTextSize(dp(12.5f)); p.setTextAlign(Paint.Align.CENTER); g.drawText(TAB[kind], x, h - dp(9), p);
        }
    }
    private static void star(Path path, float x, float y, float r) { path.reset(); for (int i = 0; i < 10; i++) { double a = -Math.PI / 2 + i * Math.PI / 5; float q = i % 2 == 0 ? r : r * .46f, X = x + q * (float) Math.cos(a), Y = y + q * (float) Math.sin(a); if (i == 0) path.moveTo(X, Y); else path.lineTo(X, Y); } path.close(); }
    /** The medal: gold when won, else its outline */
    private final class Medal extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); boolean won;
        Medal(Context c, boolean won) { super(c); this.won = won; }
        @Override protected void onDraw(Canvas g) {
            float x = getWidth() / 2f, y = getHeight() / 2f, r = Math.min(x, y) * .82f;
            if (won) { p.setStyle(Paint.Style.FILL); p.setColor(0xFF000000); p.setShader(new RadialGradient(x, y, r * 1.2f, 0x66FFC94A, 0x00FFC94A, Shader.TileMode.CLAMP)); g.drawCircle(x, y, r * 1.2f, p); p.setShader(null); }
            star(path, x, y + r * .06f, r * .86f); p.setStrokeJoin(Paint.Join.ROUND); p.setStrokeWidth(dp(2));
            if (won) { p.setStyle(Paint.Style.FILL_AND_STROKE); p.setColor(0xFF000000); p.setShader(new LinearGradient(0, y - r, 0, y + r, 0xFFFFE9A3, 0xFFE89A1C, Shader.TileMode.CLAMP)); g.drawPath(path, p); p.setShader(null); }
            else { p.setStyle(Paint.Style.STROKE); p.setColor(0x88A9CBFF); g.drawPath(path, p); }
        }
    }
    private final class Check extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); boolean on, cross;
        Check(Context c, boolean on) { super(c); this.on = on; }
        @Override protected void onDraw(Canvas g) {
            float w = getWidth(), u = w / 20f; p.setStyle(Paint.Style.FILL); p.setColor(on ? GREEN : cross ? RED : 0); if (on || cross) g.drawRoundRect(u, u, w - u, w - u, 5 * u, 5 * u, p);
            p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND); p.setStrokeWidth((on || cross ? 2.4f : 1.6f) * u);
            if (on) { p.setColor(INK); path.reset(); path.moveTo(5.5f * u, 10.5f * u); path.lineTo(8.8f * u, 13.8f * u); path.lineTo(14.6f * u, 6.8f * u); g.drawPath(path, p); }
            else if (cross) { p.setColor(INK); g.drawLine(6.5f * u, 6.5f * u, 13.5f * u, 13.5f * u, p); g.drawLine(13.5f * u, 6.5f * u, 6.5f * u, 13.5f * u, p); }
            else { p.setColor(MUTED); g.drawRoundRect(2 * u, 2 * u, w - 2 * u, w - 2 * u, 4.5f * u, 4.5f * u, p); }
        }
    }
    private final class Switch extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private boolean on;
        Switch(Context c, boolean on) { super(c); this.on = on; }
        void set(boolean v) { on = v; invalidate(); }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(dp(52), dp(40)); }
        @Override protected void onDraw(Canvas g) { float y = getHeight() / 2f, h = dp(13), l = dp(2), r = getWidth() - dp(2); p.setColor(on ? ACCENT : 0xFF33466A); g.drawRoundRect(l, y - h, r, y + h, h, h, p); p.setColor(on ? 0xFFFFFFFF : SOFT); g.drawCircle(on ? r - h : l + h, y, h - dp(3), p); }
    }
    /** A run as a string of stages */
    private final class Trail extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final StarFoxLog.Run r;
        Trail(Context c, StarFoxLog.Run r) { super(c); this.r = r; }
        @Override protected void onDraw(Canvas g) {
            float s = getWidth() / 7f, y = dp(14);
            for (int i = 0; i + 1 < r.missions.size(); i++) { p.setStrokeWidth(dp(2)); p.setColor(LANE[StarFoxLog.stage(r.missions.get(i + 1).stage).lane]); g.drawLine(s * (i + .5f), y, s * (i + 1.5f), y, p); }
            for (int i = 0; i < r.missions.size(); i++) {
                StarFoxLog.Result m = r.missions.get(i); float x = s * (i + .5f); mark(g, StarFoxLog.stage(m.stage), x, y, dp(10));
                p.setTextAlign(Paint.Align.CENTER); p.setTypeface(BODY); p.setTextSize(dp(11.5f)); p.setColor(SOFT); g.drawText(m.stage, x, y + dp(21), p);
                p.setTypeface(NUM); p.setColor(m.medal() && r.mode != StarFoxLog.EASY_MODE ? GOLD : TEXT); g.drawText(m.hits < 0 ? "\u2013" : String.valueOf(m.hits), x, y + dp(33), p);
            }
        }
    }
    private static int light(int c, float k) { return Color.rgb(Math.min(255, (int) (Color.red(c) * k)), Math.min(255, (int) (Color.green(c) * k)), Math.min(255, (int) (Color.blue(c) * k))); }

    /** Behind everything: deep space, a far star field, and the edge of a world below with its air lit */
    private final class Space extends Drawable {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        @Override public void draw(Canvas g) {
            Rect b = getBounds(); float w = b.width(), h = b.height();
            p.setColor(0xFF000000); p.setShader(new LinearGradient(0, 0, 0, h, 0xFF050A18, 0xFF0C1C3C, Shader.TileMode.CLAMP)); g.drawRect(b, p);
            p.setShader(new RadialGradient(w * .82f, h * .2f, w * .55f, 0x333E6BD6, 0x003E6BD6, Shader.TileMode.CLAMP)); g.drawRect(b, p);
            p.setShader(null);
            java.util.Random r = new java.util.Random(7);
            for (int i = 0; i < 90; i++) { p.setColor((30 + r.nextInt(120)) << 24 | 0xDCE9FF); g.drawCircle(r.nextFloat() * w, r.nextFloat() * h, dp(.35f) + r.nextFloat() * r.nextFloat() * dp(1.1f), p); }
            float R = w * 1.5f, cx = w * .3f, cy = h * .955f + R;
            p.setColor(0xFF000000); p.setShader(new RadialGradient(cx, cy, R * 1.06f, new int[] {0x003B7DFF, 0x003B7DFF, 0x3A3B7DFF, 0x003B7DFF}, new float[] {0, .9f, .944f, 1}, Shader.TileMode.CLAMP)); g.drawRect(b, p);
            p.setShader(new LinearGradient(0, cy - R, 0, h * 1.05f, 0xFF102A56, 0xFF060D1E, Shader.TileMode.CLAMP)); g.drawCircle(cx, cy, R, p); p.setShader(null);
        }
        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.OPAQUE; }
    }

    /** The radio: a line of advice that types itself in while its signal bars move; still once it is all there. A tap shows it whole */
    private final class Comms extends LinearLayout {
        private final String line; private final TextView words; private final View bars; private final long from = SystemClock.uptimeMillis(); private boolean done;
        private final Runnable type = this::step;
        Comms(Context c, String line, boolean typed) {
            super(c);
            this.line = line; done = !typed;
            setGravity(Gravity.CENTER_VERTICAL); setBackground(new Plate(0xF0112240, LINE, false)); setPadding(dp(12), dp(5), dp(12), dp(5));
            bars = new View(c) {
                private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
                @Override protected void onDraw(Canvas g) {
                    float w = getWidth() / 9f; double t = (SystemClock.uptimeMillis() - from) / 130.0; p.setColor(ACCENT);
                    for (int i = 0; i < 5; i++) { float h = getHeight() * (done ? new float[] {.3f, .6f, .9f, .55f, .35f}[i] : .25f + .7f * (float) Math.abs(Math.sin(t + i * 1.7) * Math.cos(t * .6 + i))); g.drawRoundRect(i * 2 * w, (getHeight() - h) / 2, (i * 2 + 1) * w, (getHeight() + h) / 2, w / 2, w / 2, p); }
                }
            };
            addView(bars, new LayoutParams(dp(28), dp(24)));
            words = text(done ? line : "", 15, TEXT, BODY); words.setMinLines(2); words.setGravity(Gravity.CENTER_VERTICAL); words.setContentDescription(line);
            LayoutParams lp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); lp.leftMargin = dp(12);
            addView(words, lp);
            setOnClickListener(v -> { done = true; words.setText(line); bars.invalidate(); });
        }
        private void step() {
            if (done) return;
            int n = (int) ((SystemClock.uptimeMillis() - from) / 22);
            if (n >= line.length()) done = true;
            words.setText(done ? line : line.substring(0, n)); bars.invalidate();
            if (!done) postDelayed(type, 33);
        }
        @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); if (!done) post(type); }
        @Override protected void onDetachedFromWindow() { removeCallbacks(type); super.onDetachedFromWindow(); }
    }

    /** Hits by a drag or a tap: a bar to a little over the medal's goal, the goal marked on it */
    private final class Dial extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); private final int goal, end; Number set;
        Dial(Context c, int goal) { super(c); this.goal = goal; end = goal + Math.max(60, goal / 2); setContentDescription("Hits"); }
        private float x(int n) { float m = dp(14); return m + (getWidth() - 2 * m) * Math.min(1, n / (float) end); }
        @Override protected void onDraw(Canvas g) {
            float y = getHeight() * .64f, h = dp(4), a = x(hits); boolean over = hits >= goal && mode != StarFoxLog.EASY_MODE;
            p.setColor(0xFF223759); g.drawRoundRect(x(0), y - h, x(end), y + h, h, h, p);
            p.setColor(over ? GOLD : ACCENT); g.drawRoundRect(x(0), y - h, a, y + h, h, h, p);
            if (mode != StarFoxLog.EASY_MODE) { p.setColor(GOLD); g.drawRect(x(goal) - dp(1), y - dp(9), x(goal) + dp(1), y + dp(9), p); star(path, x(goal) - dp(16), y - dp(15.5f), dp(5.5f)); g.drawPath(path, p); p.setTypeface(NUM); p.setTextSize(dp(12)); p.setTextAlign(Paint.Align.LEFT); g.drawText(String.valueOf(goal), x(goal) - dp(8), y - dp(11.5f), p); }
            p.setColor(0x55000000); g.drawCircle(a, y + dp(1), dp(10), p); p.setColor(TEXT); g.drawCircle(a, y, dp(9), p);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float m = dp(14);
            if (e.getActionMasked() == MotionEvent.ACTION_UP) performClick();
            if (e.getActionMasked() != MotionEvent.ACTION_CANCEL && set != null) set.at(Math.max(0, Math.min(end, Math.round((e.getX() - m) / (getWidth() - 2 * m) * end))));
            return true;
        }
        @Override public boolean performClick() { return super.performClick(); }
    }

    private static final Paint P = new Paint(Paint.ANTI_ALIAS_FLAG);
    /** A stage's mark, drawn: a planet, a sun, a nebula (the sectors), rocks (Meteo), a fleet (Area 6) or a station (Bolse) */
    private static void mark(Canvas g, StarFoxLog.Stage s, float x, float y, float r) {
        Paint p = P; p.setStyle(Paint.Style.FILL); p.setShader(null);
        int c = s.color; java.util.Random n = new java.util.Random(s.name.hashCode());
        if (s.name.startsWith("Sector")) {
            for (int i = 0; i < 9; i++) {
                double a = n.nextDouble() * 6.28; float d = r * .5f * n.nextFloat(), q = r * (.55f + .4f * n.nextFloat()), cx = x + d * (float) Math.cos(a), cy = y + d * (float) Math.sin(a);
                p.setColor(0xFF000000); p.setShader(new RadialGradient(cx, cy, q, c & 0x00FFFFFF | 0x77000000, c & 0x00FFFFFF, Shader.TileMode.CLAMP)); g.drawCircle(cx, cy, q, p);
            }
            p.setShader(null); p.setColor(0xFFFFFFFF); p.setTypeface(CAPS); p.setTextAlign(Paint.Align.CENTER); p.setTextSize(r * 1.25f);
            g.drawText(s.name.substring(7), x, y + r * .44f, p);
            return;
        }
        if (s.name.equals("Meteo")) {
            float[][] k = {{-.35f, -.2f, .55f}, {.5f, .3f, .42f}, {.35f, -.6f, .28f}, {-.55f, .6f, .3f}, {.05f, .8f, .18f}, {-.85f, -.6f, .16f}};
            for (float[] a : k) { ball(g, x + a[0] * r, y + a[1] * r, a[2] * r, c); }
            return;
        }
        if (s.name.equals("Area 6") || s.name.equals("Bolse")) {
            if (s.name.equals("Bolse")) {
                ball(g, x, y, r * .55f, c);
                p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(r * .13f); p.setColor(light(c, 1.25f)); g.drawCircle(x, y, r * .82f, p);
                for (int i = 0; i < 6; i++) { double a = i * Math.PI / 3; g.drawLine(x + r * .55f * (float) Math.cos(a), y + r * .55f * (float) Math.sin(a), x + r * (float) Math.cos(a), y + r * (float) Math.sin(a), p); }
            } else {
                float[][] k = {{0, -.35f, .62f}, {-.62f, .5f, .4f}, {.62f, .5f, .4f}};
                for (float[] a : k) { Path t = new Path(); float X = x + a[0] * r, Y = y + a[1] * r, q = a[2] * r; t.moveTo(X, Y - q); t.lineTo(X + q * .8f, Y + q * .8f); t.lineTo(X, Y + q * .4f); t.lineTo(X - q * .8f, Y + q * .8f); t.close();
                    p.setColor(0xFF000000); p.setShader(new LinearGradient(X - q, Y, X + q, Y, light(c, 1.4f), light(c, .5f), Shader.TileMode.CLAMP)); g.drawPath(t, p); }
                p.setShader(null);
            }
            p.setStyle(Paint.Style.FILL);
            return;
        }
        if (s.name.equals("Solar")) { p.setColor(0xFF000000); p.setShader(new RadialGradient(x, y, r * 1.5f, new int[] {0xFFFFE08A, 0xCCFF8A3D, 0x00FF5A1F}, new float[] {.45f, .68f, 1}, Shader.TileMode.CLAMP)); g.drawCircle(x, y, r * 1.5f, p); p.setShader(null); }
        ball(g, x, y, r, c);
        g.save(); Path clip = new Path(); clip.addCircle(x, y, r, Path.Direction.CW); g.clipPath(clip);   // bands and spots, the same each time
        for (int i = 0; i < 4; i++) { p.setColor((i % 2 == 0 ? 0x26FFFFFF : 0x30000000)); float h = r * (.12f + .22f * n.nextFloat()), yy = y - r + 2 * r * n.nextFloat(); g.save(); g.rotate(-18, x, y); g.drawOval(x - r * 1.3f, yy, x + r * 1.3f, yy + h, p); g.restore(); }
        p.setColor(0xFF000000); p.setShader(new RadialGradient(x - r * .5f, y - r * .55f, r * 1.95f, 0x00000000, 0xC8000814, Shader.TileMode.CLAMP)); g.drawCircle(x, y, r, p); p.setShader(null);
        g.restore();
        if (s.name.startsWith("Venom")) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(r * .1f); p.setColor(light(c, 1.5f) & 0x00FFFFFF | 0xB0000000); g.save(); g.rotate(-20, x, y); g.drawOval(x - r * 1.45f, y - r * .34f, x + r * 1.45f, y + r * .34f, p); g.restore(); p.setStyle(Paint.Style.FILL); }
    }
    private static void ball(Canvas g, float x, float y, float r, int c) {
        P.setStyle(Paint.Style.FILL);
        P.setColor(0xFF000000); P.setShader(new RadialGradient(x - r * .4f, y - r * .4f, r * 1.6f, light(c, 1.3f), light(c, .28f), Shader.TileMode.CLAMP)); g.drawCircle(x, y, r, P); P.setShader(null);
    }
    private final class Planet extends View {
        private final StarFoxLog.Stage s; private final boolean won; private final Path path = new Path();
        Planet(Context c, StarFoxLog.Stage s) { this(c, s, false); }
        Planet(Context c, StarFoxLog.Stage s, boolean won) { super(c); this.s = s; this.won = won; }
        @Override protected void onDraw(Canvas g) {
            float x = getWidth() / 2f, y = getHeight() / 2f, r = Math.min(x, y) * .7f; mark(g, s, x, y, r);
            if (won) { P.setShader(null); star(path, x + r * .8f, y - r * .75f, dp(6.5f)); P.setStyle(Paint.Style.STROKE); P.setStrokeWidth(dp(3)); P.setColor(0xFF10203E); g.drawPath(path, P); P.setStyle(Paint.Style.FILL); P.setColor(GOLD); g.drawPath(path, P); }
        }
    }

    /** The Lylat System: every route in its lane's colour, the run's bright over them, a mission's hits and who came back under its stage, an arrow on where the run is */
    private final class MapView extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final android.graphics.PathMeasure along = new android.graphics.PathMeasure(); private final Path part = new Path();
        private final android.graphics.DashPathEffect dash = new android.graphics.DashPathEffect(new float[] {dp(7), dp(6)}, 0);
        private long from;   // the newest leg draws itself from here (ms), 0: all there
        MapView(Context c) { super(c); if (!drawn) { drawn = true; from = SystemClock.uptimeMillis(); } }
        private float grown() { if (from == 0) return 1; float t = (SystemClock.uptimeMillis() - from) / 900f; if (t >= 1) { from = 0; return 1; } postInvalidateOnAnimation(); return 1 - (1 - t) * (1 - t); }
        private float x(StarFoxLog.Stage s) { float m = dp(36); return m + (getWidth() - 2 * m) * s.col / 6f; }
        private float y(StarFoxLog.Stage s) { float t = dp(33), b = dp(37); return t + (getHeight() - t - b) * (s.row - .1f) / .8f; }
        private float r() { return Math.max(dp(12), Math.min(dp(20), getHeight() * .08f)); }

        @Override protected void onDraw(Canvas g) {
            StarFoxLog.Run run = log.now(); float grown = grown();
            StarFoxLog.Result last = run == null ? null : run.last();
            for (int pass = 0; pass < 2; pass++) for (StarFoxLog.Stage s : StarFoxLog.STAGES) for (StarFoxLog.Exit e : s.exits) {   // the run's legs over the others
                boolean on = false, ahead = last != null && last.stage.equals(s.name) && last.next.equals(e.to), newest = ahead;   // ahead: the game said so, not flown yet
                if (run != null) for (int i = 0; i + 1 < run.missions.size(); i++) if (run.missions.get(i).stage.equals(s.name) && run.missions.get(i + 1).stage.equals(e.to)) { on = true; newest = i + 2 == run.missions.size() && last.next.isEmpty(); }
                on |= ahead;
                if (on != (pass == 1)) continue;
                StarFoxLog.Stage t = StarFoxLog.stage(e.to);
                float x0 = x(s), y0 = y(s), x1 = x(t), y1 = y(t), mid = (x0 + x1) / 2;
                path.reset(); path.moveTo(x0, y0); path.cubicTo(mid, y0, mid, y1, x1, y1);
                if (on && newest && grown < 1) { along.setPath(path, false); part.reset(); along.getSegment(0, along.getLength() * grown, part, true); path.set(part); }
                p.setStyle(Paint.Style.STROKE); int c = LANE[t.lane];
                if (on) { p.setStrokeWidth(dp(8)); p.setColor(c & 0x00FFFFFF | 0x44000000); g.drawPath(path, p); }
                p.setStrokeWidth(dp(on ? 3.5f : s == picked ? 2.4f : 1.5f));
                p.setColor(on ? c : c & 0x00FFFFFF | (s == picked ? 0xCC000000 : 0x55000000));
                if (ahead) p.setPathEffect(dash);
                g.drawPath(path, p); p.setPathEffect(null);
            }
            String at = StarFoxLog.stage(area) != null ? area : last != null ? last.next.isEmpty() ? last.stage : last.next : StarFoxLog.STAGES[0].name;
            for (StarFoxLog.Stage s : StarFoxLog.STAGES) {
                float cx = x(s), cy = y(s), r = r();
                if (s == picked) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(dp(2)); p.setColor(TEXT); float q = r + dp(5), k = q * .45f;   // brackets around the one picked, as the crosshairs
                    for (int i = 0; i < 4; i++) { int sx = i % 2 == 0 ? -1 : 1, sy = i < 2 ? -1 : 1; path.reset(); path.moveTo(cx + sx * q, cy + sy * (q - k)); path.lineTo(cx + sx * q, cy + sy * q); path.lineTo(cx + sx * (q - k), cy + sy * q); g.drawPath(path, p); } }
                mark(g, s, cx, cy, r);
                StarFoxLog.Result m = run == null ? null : run.of(s.name);
                p.setStyle(Paint.Style.FILL); p.setTextAlign(Paint.Align.CENTER); p.setTypeface(NUM); p.setTextSize(dp(13)); p.setColor(m != null || s == picked ? TEXT : SOFT);
                g.drawText(s.name, cx, cy + r + dp(17), p);
                if (m != null && m.hits >= 0) {
                    p.setTypeface(NUM); p.setTextSize(dp(12)); p.setColor(m.medal() ? GOLD : TEXT);
                    String w = String.valueOf(m.hits); float half = p.measureText(w) / 2, ty = cy + r + dp(31), x0 = cx - dp(11);
                    g.drawText(w, x0, ty, p);
                    for (int i = 0; i < 3; i++) { p.setColor(m.back[i] ? GREEN : RED); g.drawRect(x0 + half + dp(4) + i * dp(6), ty - dp(8), x0 + half + dp(8) + i * dp(6), ty, p); }   // Falco, Peppy, Slippy
                }
                if (medal(s)) { star(path, cx + r * .85f, cy - r * .8f, dp(7) * (last != null && s.name.equals(last.stage) ? 2.2f - 1.2f * grown : 1)); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(dp(3)); p.setColor(0xFF0A1730); g.drawPath(path, p); p.setStyle(Paint.Style.FILL); p.setColor(GOLD); g.drawPath(path, p); }
                if (s.name.equals(at)) { float a = cy - r - dp(8), k = dp(7); path.reset(); path.moveTo(cx - k, a - k * 1.2f); path.lineTo(cx + k, a - k * 1.2f); path.lineTo(cx, a); path.close(); p.setColor(GREEN); g.drawPath(path, p); }
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) return true;
            if (e.getActionMasked() != MotionEvent.ACTION_UP) return super.onTouchEvent(e);
            StarFoxLog.Stage best = null; float d = dp(48);
            for (StarFoxLog.Stage s : StarFoxLog.STAGES) { float v = (float) Math.hypot(e.getX() - x(s), e.getY() - y(s)); if (v < d) { d = v; best = s; } }
            if (best != null) { performClick(); if (best == picked) { goals = false; open(MISSION); } else { picked = best; show(); } }
            return true;
        }
        @Override public boolean performClick() { return super.performClick(); }
    }
}
