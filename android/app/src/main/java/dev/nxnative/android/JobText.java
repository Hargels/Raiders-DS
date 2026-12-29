// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;

/** Texts a Prepare job keeps about itself, kept short: its file is read whole at each start of the app. No Android in it (JobTextJvmTest) */
final class JobText {
    static final int MOST = 8000;
    /** A text's beginning and end */
    static String shorter(String s) {
        if (s == null || s.length() <= MOST) return s; int head = MOST - 2000, tail = s.length() - 1900; if (Character.isHighSurrogate(s.charAt(head - 1))) head--; if (Character.isLowSurrogate(s.charAt(tail))) tail++;
        return s.substring(0, head) + "\n\u2026 (" + (tail - head) + " more characters; the step's log has them)\n" + s.substring(tail);
    }
    /** A JSON file with every string in it cut to at most bytes, in one pass, without holding the rest. A cut falls between characters and between escapes */
    static byte[] cut(InputStream in, int most) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream(); boolean text = false, over = false, hex = false; int n = 0, esc = 0;   // esc: bytes of an escape still to come
        for (int b; (b = in.read()) >= 0; ) {
            if (!text) { out.write(b); if (b == '"') { text = true; over = false; n = 0; esc = 0; } continue; }
            if (esc > 0) { esc--; if (esc == 0 && b == 'u' && !hex) { esc = 4; hex = true; } else if (esc == 0) hex = false; if (!over) out.write(b); n++; continue; }
            if (b == '"') { text = false; out.write(b); continue; }
            if (!over && n >= most && (b & 0xC0) != 0x80) over = true;
            if (b == '\\') { esc = 1; hex = false; } if (!over) out.write(b); n++;
        }
        return out.toByteArray();
    }
    private JobText() {}
}
