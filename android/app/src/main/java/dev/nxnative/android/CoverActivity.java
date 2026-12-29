package dev.nxnative.android;

import android.app.Activity;
import android.app.ActivityOptions;
import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.view.Display;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * A black screen over the other screens while a game shows (the AYN Thor's second screen), in the game's own process (:game). Android's low-memory killer spares
 * the top app (oom_score_adj 0) and takes a visible one (100 and up). With an app of another process on the second screen, that app taking the top (it is killed under
 * memory pressure and started again, as a visible activity is) moved the game to adj 102, and the game was the next kill: every low-memory kill of 2026-11-25 on the
 * Thor (builds 399-402), with that screen's panel off but the display on. Over that screen the other app is no longer visible (cached, killed first, not started again),
 * and when the cover itself takes the top the top app is still the game's process. It never keeps the top: it hands it back to the game (GameActivity.coverBack).
 * NX_COVER_SCREENS=0 (Extra environment, env.txt) leaves the other screens alone; the default is on in Alpine builds (BuildConfig.NX_ALPINE), off in the others.
 * When the game's screen leaves (Home, another app; build 415) the cover stays for NX_COVER_KEEP_MIN minutes (default 10; 0: it goes with the game's screen) and says
 * the game is paused, a tap there brings the game back: while it shows the game's process keeps a visible activity (oom_score_adj 100, not 200). In build 414 the game
 * was killed for low memory a second after it left the screen, at adj 200 with 6.8 GB resident.
 */
public final class CoverActivity extends Activity {
    static CoverActivity live;
    static GameActivity game;   // the game's screen that showed it (null: none, as after the process was started again for this activity alone)
    static boolean away;   // the game's screen left: a "paused, tap to return" cover until the keep time ends
    private TextView v;
    private View companion;
    private FrameLayout root;
    /** NX_COVER_GPU as the run's env.txt has it: 1 the GPU draws the second screen, 0 the CPU, -1 (not set) as byGpu says for the game */
    static int wantGpu = -1;
    private boolean gpu;
    /**
     * (2.0.865) Who draws the second screen. Android's own drawing goes to the GPU through the device's GL driver, a second GPU context in the game's process beside the game's own
     * driver, and on the Thor the kernel named such contexts for GPU hangs (this one once, the system UI's once: not the cause by itself, docs/reference/rendering.md, "A GPU hang or lost
     * device in warm play"). A companion that redraws now and then is drawn by the CPU instead. The live maps (Ocarina, Mario Kart, Pokopia, Bananza) redraw 16 to 60 times a second
     * on the thread that also takes the controller's input, so they stay on the GPU until that is measured
     */
    static boolean byGpu(String tid, int want) {
        if (want >= 0) return want != 0;
        return AlpineBundle.OOT.equals(tid) || AlpineBundle.KART.equals(tid) || AlpineBundle.POKOPIA.equals(tid) || AlpineBundle.BANANZA.equals(tid);
    }
    /** The second screen's root: what the CPU's drawing of it takes, once a minute in the log */
    private static final class Timed extends FrameLayout {
        private long since, sum, worst; private int n;
        Timed(android.content.Context c) { super(c); }
        @Override protected void dispatchDraw(android.graphics.Canvas c) {
            if (c.isHardwareAccelerated()) { super.dispatchDraw(c); return; }
            long a = System.nanoTime(); super.dispatchDraw(c); long b = System.nanoTime(), t = b - a;
            if (since == 0) since = a;
            sum += t; worst = Math.max(worst, t); n++;
            if (b - since < 60_000_000_000L) return;
            Native.note(String.format(java.util.Locale.US, "[nxlaunch] second screen drawn by the CPU: %d times in %d s, %.1f ms each, worst %.1f ms", n, (b - since) / 1_000_000_000L, sum / 1e6 / n, worst / 1e6));
            since = b; sum = worst = 0; n = 0;
        }
    }
    private final Runnable expire = () -> { if (away) gone(); };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        if (game == null) { finish(); return; }   // Android started it again in a new process: no game here
        live = this;
        // Keep the cover visible on the second display (preserving oom_score_adj 0) without stealing key/gamepad focus from GameActivity.
        // Not over the main screen, with the game on the other one: Android sends the controller to the screen it holds as focused, and with nothing there that takes focus a button
        // press waited 5 s and the game was closed as not responding (a player's report, 2026-12-26: "does not have a focused window"). There it takes focus and hands it back (below)
        if (getDisplay() == null || getDisplay().getDisplayId() != Display.DEFAULT_DISPLAY) getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        // Drawn by the CPU (the manifest's hardwareAccelerated="false"), or by the GPU for a companion that redraws all the time: said once, before the window is made
        gpu = byGpu(game.titleId(), wantGpu);
        if (gpu) getWindow().setFlags(WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED, WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED);
        Native.note("[nxlaunch] the second screen is drawn by the " + (gpu ? "GPU" : "CPU") + " (NX_COVER_GPU=" + (gpu ? "0: the CPU)" : "1: the GPU)"));
        FrameLayout root = new Timed(this);
        root.setBackgroundColor(Color.BLACK);
        this.root = root;
        v = new TextView(this);
        v.setBackgroundColor(Color.BLACK);
        v.setTextColor(0xffb0b0b0); v.setTextSize(20); v.setGravity(Gravity.CENTER);
        v.setOnClickListener(x -> { if (away) { GameActivity g = game; if (g != null) g.returnFromCover(); } else back(); });
        root.addView(v, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        setContentView(root);
        look();
        WindowInsetsController c = getWindow().getInsetsController();
        if (c != null) { c.hide(WindowInsets.Type.systemBars()); c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE); }
    }
    @Override public void onTopResumedActivityChanged(boolean top) {
        super.onTopResumedActivityChanged(top);
        if (top && !away) { GameActivity g = game; if (g != null) g.coverTook(); }   // a tap here, or its own start: the controller's input belongs to the game's screen (away: only a tap brings the game back)
    }
    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && !away) back();
    }
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        GameActivity g = game;
        if (!away && g != null) { back(); return g.dispatchKeyEvent(e); }
        return super.dispatchKeyEvent(e);
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        GameActivity g = game;
        if (!away && g != null) { back(); return g.onGenericMotionEvent(e); }
        return super.dispatchGenericMotionEvent(e);
    }
    private void back() { GameActivity g = game; if (g != null) g.coverBack(); }
    @Override protected void onDestroy() { if (live == this) live = null; if (v != null) v.removeCallbacks(expire); super.onDestroy(); }
    /** The game's companion under the cover's own text, as its setting says now: put up, or taken away, when that changed since the cover was made */
    private void companion() {
        GameActivity g = game; if (g == null) return;
        String tid = g.titleId(); boolean on = Prefs.dualCompanion(this, tid) && !plain();
        if (on == (companion != null)) return;
        if (companion != null) { root.removeView(companion); companion = null; }
        else if (AlpineBundle.OOT.equals(tid)) companion = new CompanionView(this, tid);
        else if (AlpineBundle.STAR_FOX.equals(tid)) companion = new StarFoxCompanionView(this, tid);
        else if (AlpineBundle.KART.equals(tid)) companion = new KartCompanionView(this, tid);
        else if (AlpineBundle.BANANZA.equals(tid)) companion = new BananzaCompanionView(this, tid, () -> GameActivity.savePlayed);
        else if (AlpineBundle.POKOPIA.equals(tid)) companion = new PokopiaCompanionView(this, tid);
        else if (AlpineBundle.FORTUNES.equals(tid)) companion = new WeaveCompanionView(this, tid);
        else if (AlpineBundle.RAIDERS.equals(tid)) companion = new RaidersCompanionView(this, tid);
        else if (AlpineBundle.ORBITALS.equals(tid)) companion = new OrbitalsCompanionView(this, tid);
        else if (AlpineBundle.YOSHI.equals(tid)) companion = new YoshiCompanionView(this, tid);
        else if (AlpineBundle.ELDEN.equals(tid)) companion = new EldenCompanionView(this, tid);
        if (companion != null) root.addView(companion, 0, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        Native.note("[nxlaunch] companion screen " + (companion != null ? "on" : on ? "none for this game" : "off"));
    }
    private void look() {
        if (v == null) return;
        if (!away) companion();
        if (away) {
            if (companion != null) companion.setVisibility(View.GONE);
            v.setVisibility(View.VISIBLE);
            v.setText(getString(R.string.alpine_cover_paused));
        } else if (companion != null) {
            v.setVisibility(View.GONE);
            companion.setVisibility(View.VISIBLE);
        } else {
            v.setVisibility(View.VISIBLE);
            v.setText("");
        }
    }

    /** The game's screen left (its stop): the cover stays keepMs, saying the game is paused (nothing when it is not up, or keepMs is 0) */
    static void left(long keepMs) {
        CoverActivity c = live;
        if (c == null || keepMs <= 0) { gone(); return; }
        away = true; c.look();
        c.v.removeCallbacks(c.expire); c.v.postDelayed(c.expire, keepMs);
        Native.note("[nxlaunch] the game left the screen: the other screen's cover stays " + keepMs / 60000 + " min (a tap there brings the game back; NX_COVER_KEEP_MIN=0: off)");
    }

    /** The game's screen was made again by Android while the game runs: the cover up (with its companion) is the new screen's from now on */
    static void adopt(GameActivity g) { if (live != null) game = g; }

    /** (2.0.826) A screen of the device itself, not a TV or monitor. "Turn off second screen" there keeps the cover, all black: without it an app on that screen can take the top, and the
     *  game is the next one Android closes for memory (a player's Odin 2 with a second screen, turned off there: killed after 12 and 27 minutes, 2.0.797). Android's own text for a
     *  screen says which it is ("type INTERNAL"); one that does not say so counts as a TV and is left alone, as was asked.
     *  (2.0.854) The AYN Thor's and the Odin 2's do not say so (four kills after 1 to 8 minutes in the reports of 2.0.853), so also: the product info says built in, or the name is Android's own for a built-in screen
     *  (in the phone's language) or the Thor's. A TV or monitor has the name it gives itself, or Android's "HDMI Screen" */
    static boolean builtIn(Display d) {
        if (String.valueOf(d).contains("type INTERNAL")) return true; try { android.hardware.display.DeviceProductInfo p = d.getDeviceProductInfo(); if (p != null && p.getConnectionToSinkType() == android.hardware.display.DeviceProductInfo.CONNECTION_TO_SINK_BUILT_IN) return true; } catch (RuntimeException ignored) { /* the name alone */ }
        android.content.res.Resources r = android.content.res.Resources.getSystem(); int id = r.getIdentifier("display_manager_built_in_display_name", "string", "android"); String own = null; try { own = id == 0 ? null : r.getString(id); } catch (RuntimeException ignored) { /* not on this phone */ }
        return builtInName(d.getName(), own);
    }
    static boolean builtInName(String name, String androids) { return name != null && (name.equals(androids) || name.equals("Built-in Screen") || name.matches("Screen-\\d+")); }
    /** What Android says of a screen, for the log: its kind alone */
    private static String kind(Display d) { java.util.regex.Matcher m = java.util.regex.Pattern.compile("type [A-Z_]+").matcher(String.valueOf(d)); String s = m.find() ? m.group() : "no type"; try { android.hardware.display.DeviceProductInfo p = d.getDeviceProductInfo(); s += p == null ? ", no product info" : ", connection " + p.getConnectionToSinkType(); } catch (RuntimeException ignored) { /* the type alone */ } return s; }
    /** This cover's screen was turned off in the in-game menu: black, no companion */
    private boolean plain() { Display d = getDisplay(); return d != null && Prefs.screenLeftAlone(this, d.getName()); }

    /** Over each other screen that is on (the first one: one cover), from the game's screen g; nothing when there is none */
    static void show(GameActivity g) {
        game = g;
        if (live != null) { if (away) { away = false; live.v.removeCallbacks(live.expire); } live.look(); return; }
        away = false;
        try {
            int mine = g.getDisplay() != null ? g.getDisplay().getDisplayId() : Display.DEFAULT_DISPLAY;
            for (Display d : ((android.hardware.display.DisplayManager) g.getSystemService(DISPLAY_SERVICE)).getDisplays()) {
                if (d.getDisplayId() == mine || d.getState() != Display.STATE_ON || (d.getFlags() & Display.FLAG_PRIVATE) != 0) continue;
                boolean off = Prefs.screenLeftAlone(g, d.getName());
                if (off && builtIn(d)) Native.note("[nxlaunch] screen " + d.getDisplayId() + " (" + d.getName() + ") turned off in the in-game menu: a screen of the device, so it stays black");
                else if (off) { Native.note("[nxlaunch] screen " + d.getDisplayId() + " (" + d.getName() + ") left alone, as the in-game menu was asked (" + kind(d) + ")"); continue; }
                ActivityOptions o = ActivityOptions.makeBasic().setLaunchDisplayId(d.getDisplayId());
                g.startActivity(new Intent(g, CoverActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NO_ANIMATION), o.toBundle());
                Native.note("[nxlaunch] screen " + d.getDisplayId() + " (" + d.getName() + ") covered while the game shows: an app there that takes the top no longer moves the game off oom_score_adj 0 (NX_COVER_SCREENS=0: off)");
                return;
            }
        } catch (RuntimeException e) { Native.note("[nxlaunch] the other screen not covered: " + e); }
    }
    /** What the in-game menu's second screen row does now: 1 turns it off (ours is up), 2 turns it on again (a connected screen was turned off), 0 no row */
    static int canToggle(GameActivity g) {
        if (live != null && !away) return live.plain() ? 2 : 1;
        for (Display d : others(g)) if (Prefs.screenLeftAlone(g, d.getName())) return 2;
        return 0;
    }
    /** (2.0.789, a player's idea) One tap for a dock: ours leaves the screen it is on, for good, so a TV shows the game; or every connected screen gets it back */
    static void toggle(GameActivity g) {
        int what = canToggle(g);
        if (what == 1) {
            Display d = live.getDisplay();
            if (d == null) return;
            Prefs.screenLeftAlone(g, d.getName(), true);
            Native.note("[nxlaunch] second screen turned off: " + d.getDisplayId() + " (" + d.getName() + "; " + kind(d) + ")");
            if (builtIn(d)) { live.look(); return; }   // (black from now on; a TV or monitor is left to the game)
            gone();
        } else if (what == 2) {
            for (Display d : others(g)) Prefs.screenLeftAlone(g, d.getName(), false);
            Native.note("[nxlaunch] second screen turned on again");
        } else return;
        // (turned off with another one connected, as a docked AYN Thor: the companion goes to that, once the one here is gone)
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> { if (!g.isFinishing() && g.hasWindowFocus()) show(g); }, what == 1 ? 800 : 0);
    }
    private static java.util.List<Display> others(GameActivity g) {
        java.util.List<Display> l = new java.util.ArrayList<>();
        try {
            int mine = g.getDisplay() != null ? g.getDisplay().getDisplayId() : Display.DEFAULT_DISPLAY;
            for (Display d : ((android.hardware.display.DisplayManager) g.getSystemService(DISPLAY_SERVICE)).getDisplays())
                if (d.getDisplayId() != mine && (d.getFlags() & Display.FLAG_PRIVATE) == 0) l.add(d);
        } catch (RuntimeException ignored) { }
        return l;
    }
    /** Gone, with the game's screen (its stop or its end): the second screen shows what it showed */
    static void gone() {
        game = null; away = false;
        CoverActivity c = live; live = null;
        if (c != null) c.finish();
    }
}
