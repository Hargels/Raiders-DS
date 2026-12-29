package dev.nxnative.android;

import android.content.Context;

import java.time.LocalDate;

/**
 * Alpine's Christmas look (Settings, Appearance, Christmas theme): pine green with cranberry for the thing to press and gold for switches, lights on the page's trees and along its
 * top (BananaBackgroundView), a cap of snow on the cover. By itself from 1 December to 1 January, always, or never. The colors change in one place: Ui.col gives {@link #color}'s
 */
final class Season {
    private Season() {}

    /** Whether the look is on in this process (read) */
    static boolean on;

    /** Whether Alpine's Alpinist look is on (Settings, Appearance): the forest green and gold of the field watch the app is named after. It goes before the Christmas one */
    static boolean alpinist;

    static boolean read(Context c) {
        alpinist = BuildConfig.NX_ALPINE && Prefs.alpinist(c);
        return on = BuildConfig.NX_ALPINE && !alpinist && SeasonDays.wanted(Prefs.season(c), LocalDate.now());
    }

    /** The activity's theme for the look that is on, 0 for the app's own */
    static int theme() { return alpinist ? R.style.Theme_Banana_Alpinist : on ? R.style.Theme_Banana_Christmas : 0; }

    /** The Alpinist palette: deep forest for the page, gold for the thing to press and for switches, cream for the words */
    static int gold(int res, int plain) {
        if (res == R.color.bn_bg) return 0xFF0A1D10;
        if (res == R.color.bn_card) return 0xFF142D1A;
        if (res == R.color.bn_card_stroke) return 0x47D9B45F;
        if (res == R.color.bn_tint) return 0xFF2B4A2B;
        if (res == R.color.bn_banana) return 0xFFD9B45F;
        if (res == R.color.bn_banana_deep) return 0xFFB98F3E;
        if (res == R.color.bn_on_banana) return 0xFF1C1606;
        if (res == R.color.bn_text) return 0xFFF8F1DE;
        if (res == R.color.bn_text_2) return 0xFFC3C6A8;
        if (res == R.color.bn_accent) return 0xFFEBCF8A;
        if (res == R.color.bn_leaf) return 0xFFA5D08C;
        if (res == R.color.al_sheet) return 0xFF18351E;
        if (res == R.color.al_aurora) return 0xFFE3C679;
        return plain;
    }

    /** The palette's color for the season: res as the app has it, or the winter one */
    static int color(int res, int plain) {
        if (res == R.color.bn_bg) return 0xFF06231A;
        if (res == R.color.bn_card) return 0xFF0E3829;
        if (res == R.color.bn_card_stroke) return 0x3DF6D98A;
        if (res == R.color.bn_tint) return 0xFF7C1F2C;
        if (res == R.color.bn_banana) return 0xFFC8313E;
        if (res == R.color.bn_banana_deep) return 0xFFE0535E;
        if (res == R.color.bn_on_banana) return 0xFFFFFFFF;
        if (res == R.color.bn_text) return 0xFFFFFBF2;
        if (res == R.color.bn_text_2) return 0xFFC3D6CB;
        if (res == R.color.bn_accent) return 0xFFF6CF6B;
        if (res == R.color.bn_danger) return 0xFFFFB1A6;
        return plain;
    }
}
