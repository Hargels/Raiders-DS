// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.ByteArrayInputStream;
import java.nio.charset.StandardCharsets;

/** JobText: a job's file with a text of many megabytes is cut without breaking its JSON */
public final class JobTextJvmTest {
    static String cut(String s, int n) throws Exception { return new String(JobText.cut(new ByteArrayInputStream(s.getBytes(StandardCharsets.UTF_8)), n), StandardCharsets.UTF_8); }
    static void is(Object a, Object b) { if (!a.equals(b)) throw new AssertionError(a + " / " + b); }
    public static void main(String[] a) throws Exception {
        String s = "{\"a\": \"abcdef\", \"b\\\"c\": [1, \"x\"], \"d\": {\"e\": \"\"}}"; is(cut(s, 100), s); is(cut("{\"a\": \"abcdef\", \"k\": 2}", 3), "{\"a\": \"abc\", \"k\": 2}");
        is(cut("{\"a\":\"ab\\nq\\\"z\",\"k\":\"\\\\\"}", 3), "{\"a\":\"ab\\n\",\"k\":\"\\\\\"}"); is(cut("{\"a\":\"a\\u00e9b\",\"k\":1}", 2), "{\"a\":\"a\\u00e9\",\"k\":1}"); is(cut("{\"a\":\"\u20ac\u20ac\u20ac\"}", 4), "{\"a\":\"\u20ac\u20ac\"}");
        StringBuilder big = new StringBuilder("{\"error_detail\": \""); for (int i = 0; i < 400000; i++) big.append("[RED] /a/b\\\\c: \\\"packed\\\" \\u2026 "); big.append("\", \"state\": \"failed\"}"); String c = cut(big.toString(), JobText.MOST); if (c.length() > 9000 || !c.endsWith("\", \"state\": \"failed\"}")) throw new AssertionError(c.length());
        is(JobText.shorter("kurz"), "kurz"); String l = JobText.shorter("x".repeat(20000000)); if (l.length() > 8200) throw new AssertionError(l.length()); System.out.println("ok");
    }
}
