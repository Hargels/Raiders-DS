package dev.nxnative.android;

/**
 * AlpineRange on the JVM: {@code ridge <i>} prints its heights, one per line; {@code pines <n>} and {@code stars <n>} print their spots, one per line;
 * {@code aurora <t>} each curtain's lower and upper edge at 41 points; {@code flake <k> <t>} and {@code count <w> <h> <density>} the snow's.
 * Run by dm/tools/tests/test_android_alpinerange.py.
 */
public final class AlpineRangeJvmTest {
    public static void main(String[] a) {
        switch (a[0]) {
            case "ridge": for (float v : AlpineRange.ridge(Integer.parseInt(a[1]))) System.out.println(v); break;
            case "pines": for (float[] p : AlpineRange.pines(Integer.parseInt(a[1]))) System.out.println(p[0] + " " + p[1]); break;
            case "flake": { float[] f = AlpineRange.flake(Integer.parseInt(a[1]), Double.parseDouble(a[2])); System.out.println(f[0] + " " + f[1] + " " + f[2] + " " + f[3]); break; }
            case "aurora": for (int j = 0; j < 2; j++) for (int x = 0; x <= 40; x++) System.out.println(j + " " + AlpineRange.aurora(j, x / 40f, Double.parseDouble(a[1]), true) + " " + AlpineRange.aurora(j, x / 40f, Double.parseDouble(a[1]), false)); break;
            case "count": System.out.println(AlpineRange.flakeCount(Integer.parseInt(a[1]), Integer.parseInt(a[2]), Float.parseFloat(a[3]))); break;
            default: for (float[] s : AlpineRange.stars(Integer.parseInt(a[1]))) System.out.println(s[0] + " " + s[1] + " " + s[2]); break;
        }
    }
}
