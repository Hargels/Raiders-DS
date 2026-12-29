package dev.nxnative.android;

import android.view.Surface;

/**
 * libnxlaunch.so (src/main/cpp/nxlaunch.c), which forwards to the C interface of libnxhost.so (dm/host/android/input_android.h, dm/gfx/vk_android/vk_android.h).
 * Loaded only in the game and selftest processes, and only one game's pair per process: {@link #load} before any other call (each game has its own host,
 * libnxhost_&lt;title ID&gt;.so, with its profile compiled in, and its own shim libnxlaunch_&lt;title ID&gt;.so; the JNI names are the same in each).
 * With BuildConfig.NX_COMMON (experimental) one libnxhost.so and one libnxlaunch.so serve every game, and libnxprofile_&lt;title ID&gt;.so supplies the profile.
 * Each call does nothing (false, -1) in a host without that entry point.
 */
final class Native {
    private static String loaded;

    private Native() {}

    /** Loads the host of a game this APK runs (Profile). Throws IllegalStateException with a sentence for the user when it has none, or another game's is loaded */
    static synchronized void load(String titleId) {
        if (titleId.equals(loaded)) return;
        if (loaded != null) throw new IllegalStateException("this process runs the host of " + loaded + ", not " + titleId);
        String why = Profile.missing(titleId, null);
        if (why != null) throw new IllegalStateException(why);
        try {
            if (BuildConfig.NX_COMMON) {
                // the common host: libnxhost.so, then the game's profile (its constructor hands the profile to the host), then the shim
                System.loadLibrary("nxhost");
                System.loadLibrary("nxprofile_" + titleId);
                System.loadLibrary("nxlaunch");
            } else {
                System.loadLibrary("nxhost_" + titleId);
                System.loadLibrary("nxlaunch_" + titleId);
            }
        } catch (UnsatisfiedLinkError e) {
            throw new IllegalStateException("The host of " + titleId + " cannot be loaded: " + e.getMessage());
        }
        loaded = titleId;
    }

    /** Starts nxhost_main(args) on a thread with an 8 MB stack after setting env (KEY=VALUE) and sending stdout / stderr to logPath. 0 = started. */
    static native int start(String[] args, String[] env, String logPath, String cwd);

    /** The game's own decoder (OodleService): the host in its tool mode with the pack's code, requests on the descriptor in, answers on out (both are taken). 0 = started */
    static native int decode(String pack, int in, int out, String logPath);

    /** A launcher line in the host's log. */
    static native void note(String line);

    /** The game screen's surface for the host (nxhost_set_window), null when it goes. */
    static native void setSurface(Surface surface);

    /** Whether this host takes input events (nxhost_input_*). */
    static native boolean hasInput();

    /** A gamepad connected (player 0..7, -1 when every player is taken) or gone. */
    static native int deviceAdded(int device, String name, boolean labelled);

    static native void deviceRemoved(int device);

    /** A gamepad / D-pad key; true when it is a pad button (the event is consumed). */
    static native boolean key(int device, int keyCode, boolean down);

    /** One joystick MotionEvent: the axes the device has (MotionEvent.AXIS_*) and their values. True when any is used. */
    static native boolean axes(int device, int[] axes, float[] values);

    /** One pointer: MotionEvent.getActionMasked(), the pointer ID, the position divided by the view's width and height. */
    static native void touch(int action, int pointer, float x, float y);

    /** The view's size in pixels and the game picture's rectangle in it, normalized. */
    static native void touchLayout(float viewW, float viewH, float picX, float picY, float picW, float picH);

    static native void touchControlsEnable(boolean on);

    /** The on-screen controls' layout, six floats per control: kind (0 button, 1 stick, 2 D-pad), buttons (DM_BTN_* bits), stick (0 left, 1 right), x, y (normalized
     *  to the view), r (in units of the view's height). The number the host kept; -1 when this host has no such entry point (no controls are drawn). */
    static native int touchControlsSet(float[] controls);

    /** What each control holds now (DM_BTN_* bits) and the sticks (lx, ly, rx, ry; -1..1, y up). */
    static native void touchControlsState(long[] pressed, float[] stick);

    /** One sample of a gamepad's own accelerometer (m/s², Android's specific force) and gyroscope (rad/s), PadMotion: the player's six-axis sensor. False: the host takes none (DM_MOTION=0 / DM_PAD_MOTION=0, or no such entry point). */
    static native boolean padMotion(int device, float ax, float ay, float az, float gx, float gy, float gz);

    static native boolean motionStart();

    static native void motionStop();

    /** The in-game panel's Motion sensitivity, live (a factor: 1 = the real turn). */
    static native void motionSens(float factor);

    /** Display.getRotation(). */
    static native void motionRotation(int rotation);

    /** 0 onPause, 1 onStop, 2 onStart, 3 onResume, 4 pause, 5 continue, 6 save before process exit (after 1). */
    static native void lifecycle(int event);

    /** Whether the host is paused (4 until 5; nxhost_paused): 1 or 0, -1 when this host has no such entry point. */
    static native int paused();

    static native void audioInterrupt(boolean on);

    static native void audioRouteChanged();
    /** Android's memory warning (onTrimMemory's level): the host gives back what it can (vka_mem_trim) */
    static native void memTrim(int level);

    /** The overlay's frame rate (nxhost_fps): out[0] game frames a second, out[1] images presented a second, out[2] the game's frame time in ms, out[3] frame generation
     *  (0 off, 1 generating, 2 on and not generating, -1 unavailable), out[4] images per game frame, out[5] GPU ms a game frame (-1: none). False when stale (no present for 2.5 s) or not in this host. */
    static native boolean fps(float[] out);

    /** The overlay's block for the present to draw into the game's images (nxhost_overlay_set): slot 0 top left (the build tag), 1 top right (the frame rate and the other items);
     *  px a direct buffer with an ARGB_8888 bitmap's pixels (stride bytes a row), null to empty the slot. False: the present does not draw it, the launcher's views show it */
    static native boolean overlaySet(int slot, java.nio.ByteBuffer px, int w, int h, int stride);

    /** 1 = the present has drawn the overlay (the launcher's views hide), 0 = not yet, -1 = the present does not draw it (DM_VK_OVERLAY=0, a failure, or not in this host) */
    static native int overlayState();
    /** Where the block of slot 2 to 6 is in the game's picture, its middle, 0 to 1 each way; below 0: not shown */
    static native void overlayAt(int slot, float x, float y);

    /** Frame generation's settings for the next frames (nxhost_framegen_set): on, images per game frame 2..4, target rate (0 = fixed), flow scale % (0 = auto). */
    static native void frameGenSet(boolean on, int multiplier, int targetRate, int flowPct);
    /** Frame generation's shader set (nxhost_framegen_quality): true quality, false performance; the chain is made again at the next frame. */
    static native void frameGenQuality(boolean quality);

    /** "<state> <reason>": state 0 off, 1 generating, 2 on and not generating, -1 unavailable, -2 not in this host. */
    static native String frameGenStatus();

    /** Where the letterboxed picture sits in the window's free space (nxhost_picture_place), never scaled: 0 = left / top, 0.5 = centred, 1 = right / bottom. */
    static native void picturePlace(float x, float y);

    /** The frame rate cap while the game runs: 0 = the game's own, else 15, 20, 30 or 60, the launcher's choices (Prefs.FPS_CAPS; nxhost_fps_cap_set) */
    static native void fpsCapSet(int fps);

    /** "<cap> <rates> <game fps>[ <limit held>]": the cap in effect, a bit per cap this game can hold (the host's bits: 15, 20, 30, 40, 45, 60), the game's frame rate now, and the rate
     *  the frame limit holds (0 = none; a game that steps in whole vsyncs holds 60, 30 or 20: 45 and 40 run at 30); "-1 0 0" without a cap in the host. rates 0: the game picks its own frame rate */
    static native String fpsCapStatus();

    /** The readiness check's Vulkan facts ("key=value" lines, nxhost_vk_readiness) on the driver env names (DM_VK_DRIVER / DM_VK_HOOKDIR; the other keys are not set);
     *  null when this host has no such entry point. Before start: the driver is opened once per process, and the host's replay gets the same one */
    static native String readiness(String[] env);

    /** Sends stdout / stderr to logPath (and logcat), without starting the host: for the selftest. 0 = done. */
    static native int openLog(String logPath);

    /** Whether this host has nxhost_vk_selftest. */
    static native boolean hasSelftest();

    /** nxhost_vk_selftest(window, frames): blocks for about frames / 60 s. 0 = passed, -1 = not in this host. */
    static native int selftest(Surface surface, int frames);
    /** The environment the selftest's Vulkan device is made under (KEY=VALUE: the picked GPU driver), set and logged before {@link #selftest} */
    static native void selftestEnv(String[] env);

    /** The player a gamepad drives (0..7), -1 when it has none (yet). */
    static native int devicePlayer(int device);

    /** The gamepad becomes player 1 (PadOrder); player 1's device moves to its old player. 0, or -1 (every player taken, or not in this host). */
    static native int deviceFirst(int device, String name);

    /** The controller applet's join screen (CtrlScreen): its state as UTF-8 text (nxhost_ctrl_state: "closed", or "open" and a line per player). */
    static native byte[] ctrlState();

    /** The join screen's own buttons: 0 cancel (Back), 1 OK, 2 the on-screen controls join as player 1 (nxhost_ctrl_button). */
    static native void ctrlButton(int what);

    /** Rumble (Rumble.java): the listener's onRumble(player, intensity, sharpness) gets every change of a player's vibration; set once, before start. False without rumble in this host. */
    static native boolean setRumbleListener(Object listener);

    /** Whether a player has a vibrator: the host sends that player's vibration only while it has one. */
    static native void rumbleRoute(int player, boolean on);

    /** Places the replay thread on the phone's fastest cores and the encoder and the game's threads off the small ones (nxlaunch.c); the number placed by this call, -1 when the phone reports no clocks */
    static native int pinThreads();
    /** The frame limit while the game runs (games whose speed follows the measured rate: Prefs.paced); 0 = none */
    static native void fpsLimitSet(int fps);
    /** Full game speed at low frame rates while the game runs (games whose profile has fps_decouple: Prefs.fullSpeed; hle_fpslock.c nxhost_fps_decouple_set) */
    static native void decoupleSet(boolean on);
    /** Hold 60 fps while the game runs (games whose profile has fps_steps: Prefs.steps; hle_fpslock.c nxhost_fps_hold60_set) */
    static native void hold60Set(boolean on);
    /** A cheat on or off while the game runs, by its key (Cheats.Entry.key: the name, "Name #2" for a duplicate's second entry), for a game started with its Cheats switch on
     *  (hle_cheats.c nxhost_cheat_set, which also rewrites the folder's &lt;build&gt;.enabled): 1 now in that state, 0 no plain cheat, -1 no such key, -2 not in this host */
    static native int cheatSet(String key, boolean on);
    /** Game resolution while the game runs, for a game with graphics_scale rows (Profile.resolutionLive): the graphics scale (0-2, -1 following the operation mode) and the operation mode
     *  (0 handheld, 1 console, -1 the profile's own); the host posts the console's change notifications and the game queries them again (hle_oe.c nxhost_graphics_mode_set). False when this host has no such call */
    static native boolean graphicsModeSet(int scale, int opmode);
    /** Game resolution while the game runs with a graphics size too (DM_GRAPHICS_SIZE, a game whose size gate draws below its scales; 0x0 the game's own): the scale, mode and size
     *  set together, one round of notifications (hle_oe.c nxhost_graphics_set). False when this host has no such call */
    static native boolean graphicsStateSet(int scale, int opmode, int width, int height);
    /** Profile.resolutionLive's {scale, mode, width, height} while the game runs */
    static boolean graphicsSet(int[] m) { return graphicsStateSet(m[0], m[1], m[2], m[3]); }
    /** Resolution and Upscaling quality while the game runs, for a game with a render_cfg row (Profile.renderCfg): the output height (0 Original), the render scale in percent and the
     *  graphics quality (1 quality, 0 performance), -1 keeping one; the host writes them at the game's next notification 31, clamped to the render target pool the game started with
     *  (hle_render.c nxhost_render_set). False when this host has no such call */
    static native boolean renderSet(int outh, int pct, int quality);
    /** Donkey Kong Bananza's dynamic resolution range while it runs, % of the window (probe.c nxhost_drs_set); 100, 100 = off (the native size) */
    static native void drsSet(int minPct, int maxPct);
    /** Whether the running game has dispatched a neural upscaler network that the Upscaler can replace (vka_draw.c nxhost_ndsr_status): 1 yes, 0 not yet, -1 this host cannot say */
    static native int ndsrStatus();
    /** The skipped-work warning (vka_exec.c nxhost_skip_status): "<percent> <causes>" once the replay skipped a large share of the game's draws for causes of the GPU driver or for shaders missing from the pack, "" before or when it is off; SkipNotice reads it */
    static native String skipStatus();
    /** The GPU driver picked for this game when it did not load and the phone's own runs instead (vka_dev.c nxhost_driver_fell), "" otherwise */
    static native String driverFell();
    /** The compiling-shaders screen (vka_pso.c nxhost_pso_prepare_status): "<taken> <total> <seconds left or -1>" while the host's boot hold runs (DM_VK_PREPARE), "" otherwise or from a host without it; PrepareScreen reads it */
    static native String prepareStatus();
    /** Ends the boot hold: the game goes on and the rest of the pipelines are made beside it (vka_pso.c nxhost_pso_prepare_skip; nothing from a host without it) */
    static native void prepareSkip();
    /** Optional dual-screen companion live telemetry (oot_companion.c nxhost_oot_telemetry): key=value line or "" when unavailable */
    static native String ootTelemetry();
    /** What the game last said of its levels in its own log (nxhost_game_area, dm/host/game_area.h): up to 8 lines "<n> level <path>", "<n> left", "<n> result <name>",
     *  "<n> next <from>_debrief_to_<to>", n going up; "" when none or not in this host */
    static native String gameArea();
    /** Parts of the game's picture for a companion screen (vka_lens.c nxhost_lens_set): x, y, w, h each as shares of the picture from its top left, at most five, copied at most
     *  hz times a second, every step-th texel; null or empty: none */
    static native void lensSet(float[] parts, int hz, int step);
    /** The newest copy after number last (map: of lensMap's stream): its parts one after another as RGBA rows in the direct buffer, width and height of each in wh (10 ints). Its number, 0 when none is newer */
    static native long lensRead(boolean map, java.nio.ByteBuffer out, int[] wh, long last);
    /** The game's own map picture beside them (vka_lens.c nxhost_lens_map), at most hz times a second, 0 not; lensRead(true, ...) reads it, one part, its alpha the game's */
    static native void lensMap(int hz);
    /** Mario Kart World's map (dm/host/android/mkw_map.c nxhost_kart_map): mode (0 none on screen, 1 a race's, 2 free roam's), its rectangle x, y, w, h as shares of the 16:9 picture,
     *  the icons' count, then for each: id, kind (0 a racer, 1 an item), u, v on the map (shares from its top left), size (share of its height), draw order. How many numbers */
    static native int kartMap(float[] out);
    /** Donkey Kong Bananza's camera: its place and the way it looks (6 numbers, dkb_cam.c); false while not known */
    static native boolean dkbCam(float[] out);
    /** The stage Donkey Kong Bananza loaded last ("IceLevelStage", a room's name), "" before the first */
    static native String dkbStage();
    /** Pokopia's companion: where the player and the Pokemon are (save false) or what the save knows, as pkp_companion.c writes it, into a direct buffer: how many bytes, 0 for nothing yet */
    static native int pkpRead(boolean save, java.nio.ByteBuffer out);
    /** Fortune's Weave's companion: what the game knows now, as few_companion.c writes it, into a direct buffer: how many bytes, 0 for nothing yet. One caller at a time */
    static native int fewRead(java.nio.ByteBuffer out);
    /** What the running game of Orbitals knows, as JSON (orb_companion.c; OrbitalsLive): how many bytes, 0 nothing yet, -1 not this game or another build. One caller at a time */
    static native int orbRead(java.nio.ByteBuffer out);
    static native int orbPlaces(java.nio.ByteBuffer out);   // where both characters of Orbitals are, 12 doubles each (orb_companion.c)
    static native int orbAims(java.nio.ByteBuffer out, int from);   // what can be aimed at (orb_companion.c orb_aims); from 0 the ship, 1 Maki, 2 Omura
    static native byte[] yosLive();   // the player's progress in the Mysterious Book, as YoshiLive's lines (yos_companion.c); null when it cannot be read, empty before the game has it
    static native void pageTurn(int[] over, int[] under, int[] out, int w, int h, float at, float tilt, int paper);   // a companion's page being turned, drawn by the CPU (page_turn.h): over goes, under comes
    static native int yosDump(String path);   // what Yoshi and the Mysterious Book holds of the player's progress, as it lies in memory, into a file (yos_companion.c): objects taken, 0 nothing yet, -1 another build
    static native int orbSeats();   // both in the ship's seats: 1 Maki flies, 2 Omura; else 0
    static native int orbSpots(java.nio.ByteBuffer out, double pin, boolean omura);   // what the player is at and the place that goes with it
    static native int orbKeys(java.nio.ByteBuffer out);   // the game's own table of buttons, "<context> <action> <key>" a line
    /** Splatoon Raiders' companion: the player's progress now, as spl_companion.c writes it, into a direct buffer: how many bytes, 0 for nothing yet. One caller at a time */
    static native int splRead(java.nio.ByteBuffer out);
    /** A piece of one of the running game's own files into out: the bytes read; out null: the file's size. Below 0: not there (-2: a large compressed file the game has not opened) */
    static native long gameFile(String path, long off, byte[] out);
    static native int eldWorld(String path);   // where ELDEN RING's graces, foes and things to find are, its tables as they lie (EldenWorld): tables found of 9, 0 not yet, -1 cannot look
    static native int eldItems(String path);   // which picture belongs to which of ELDEN RING's items, out of its running tables into a file (eld_companion.c): tables found of 5, 0 not yet, -1 cannot look
    /** A file of the running game's, unpacked to a path of this app: "<file>" or "<archive>#<file in it>" (oot_companion.c nxhost_game_unpack). Its size, below 0 when there is none */
    static native long gameUnpack(String path, String out);
    /** Pictures by name (one a line) out of one large picture file of the running game's, read through once in pieces (oot_companion.c nxhost_game_pictures): how many went to out, below 0 when the file cannot be read */
    static native int gamePictures(String path, String names, String out);
    /** The course map pictures the game opened last (mkw_map.c nxhost_kart_maps): their names in its files, the newest first, a line each */
    static native String kartMaps();
    /** The race's HUD read from the game (mkw_hud.c nxhost_kart_hud): place=, lap=, coins=, items=, behind=, time=, faces=, each only when it is known; pictures by their textures' names */
    static native String kartHud();
    /** Optional dual-screen companion runtime RomFS map extractor (oot_companion.c nxhost_oot_extract_map): 0 on success */
    static native int ootExtractMap(String relPath, String outPath);
    /** Optional dual-screen companion runtime RomFS collectible & projection extractor (oot_companion.c nxhost_oot_map_pins) */
    static native String ootMapPins(String bancName, int texW, int texH);
}
