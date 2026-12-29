package dev.nxnative.android;

import java.time.LocalDate;
import java.util.Arrays;

/** A setting changed on its own row (Steps) on the JVM; run by dm/tools/tests/test_android_steps.py. Prints "ok &lt;n&gt;" */
public final class StepsJvmTest {
    private static int n;
    static void same(Object want, Object got) { if (!String.valueOf(want).equals(String.valueOf(got))) throw new AssertionError("wanted " + want + ", got " + got); n++; }
    static void parts(String v, String head, String rest) { same(Arrays.asList(head, rest), Arrays.asList(Steps.parts(v, "As in Settings: "))); }

    /** The choices the arrows reach from cur, in order, until they are round */
    static String walk(String[] names, int cur, int d, boolean follows) {
        StringBuilder s = new StringBuilder();
        for (int k = Steps.next(names, cur, d, follows), i = 0; k >= 0 && i < 20; k = Steps.next(names, k, d, follows), i++) { s.append(k).append(' '); if (k == cur) break; }
        return s.toString().trim();
    }

    public static void main(String[] a) {
        parts("1080p", "1080p", "");
        parts("Fit (keep aspect)", "Fit", "Keep aspect");
        parts("SGSR 1 (sharp, fast, one pass)", "SGSR 1", "Sharp, fast, one pass");
        parts("Auto: hidden while a controller is connected", "Auto", "Hidden while a controller is connected");
        parts("720p Fast \u00b7 window 1280x720 \u00b7 3D dynamic", "720p Fast", "Window 1280x720 \u00b7 3D dynamic");
        parts("As in Settings: Fit (keep aspect)", "Fit", "As in Settings \u00b7 Keep aspect");
        parts("As in Settings: 100 %", "100 %", "As in Settings");
        parts("16:9 (as shipped)", "16:9", "As shipped");
        parts("", "", "");
        same("Fit (keep aspect)", Steps.stands("Default (Settings: Fit (keep aspect))"));
        same("720p", Steps.stands("Recommended (720p)"));
        same(null, Steps.stands("Default"));

        String[] plain = {"Off", "On", "Pick a file\u2026"};
        same("1 0", walk(plain, 0, 1, false));   // what opens something else is passed over
        same("1 0", walk(plain, 0, -1, false));
        String[] own = {"Default (Settings: Fit (keep aspect))", "Fit (keep aspect)", "Stretch to screen"};
        same("2 0", walk(own, 0, 1, true));    // the one Default stands for is reached as Default
        same("2 0", walk(own, 0, -1, true));
        same("0 2", walk(own, 2, 1, true));
        String[] four = {"Recommended (B)", "A", "B", "C"};
        same("3 1 0", walk(four, 0, 1, true));
        same("1 3 0", walk(four, 0, -1, true));
        same(0, Steps.next(four, 1, 1, true));
        String[] other = {"Default (Z)", "A", "B"};   // it stands for something the list has not
        same(1, Steps.next(other, 0, 1, true));
        same(2, Steps.next(other, 0, -1, true));
        same(-1, Steps.next(new String[] {"Only"}, 0, 1, false));
        String[] size = {"100 %", "95 %", "50 %"}, sizeOwn = {"Default (100 %)", "100 %", "95 %", "50 %"};   // a scale stops at its ends
        same(-1, Steps.next(size, 0, -1, false));
        same(1, Steps.next(size, 0, 1, false));
        same(-1, Steps.next(size, 2, 1, false));
        same(-1, Steps.next(sizeOwn, 0, -1, true));
        same(2, Steps.next(sizeOwn, 0, 1, true));
        same(0, Steps.next(sizeOwn, 2, -1, true));

        same(true, SeasonDays.wanted(SeasonDays.AUTO, LocalDate.of(2026, 12, 25)));
        same(true, SeasonDays.wanted(SeasonDays.AUTO, LocalDate.of(2027, 1, 1)));
        same(false, SeasonDays.wanted(SeasonDays.AUTO, LocalDate.of(2027, 1, 2)));
        same(false, SeasonDays.wanted(SeasonDays.AUTO, LocalDate.of(2026, 11, 30)));
        same(true, SeasonDays.wanted(SeasonDays.ALWAYS, LocalDate.of(2026, 7, 1)));
        same(false, SeasonDays.wanted(SeasonDays.NEVER, LocalDate.of(2026, 12, 25)));
        same(false, SeasonDays.christmas(LocalDate.of(2026, 12, 23)));
        same(true, SeasonDays.christmas(LocalDate.of(2026, 12, 26)));
        System.out.println("ok " + n);
    }
}
