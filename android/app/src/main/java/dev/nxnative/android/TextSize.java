package dev.nxnative.android;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;

/**
 * Alpine's text size (Settings, Appearance, Text size): Large to begin with. A system font set smaller than normal, as handhelds often come, does not make the launcher's
 * text smaller; one set larger adds to it. Applied to a screen before it reads its resources (attachBaseContext), so every sp in it follows
 */
final class TextSize {
    private TextSize() {}

    static final float[] FACTOR = {1f, 1.15f, 1.3f};

    /** The font scale for a system scale and a choice */
    static float scale(float system, int choice) { return Math.max(1f, system) * FACTOR[Math.max(0, Math.min(FACTOR.length - 1, choice))]; }

    static void apply(Activity a, Context base) {
        if (!BuildConfig.NX_ALPINE) return;
        Configuration c = new Configuration();
        c.fontScale = scale(base.getResources().getConfiguration().fontScale, Prefs.textSize(base));
        a.applyOverrideConfiguration(c);
    }
}
