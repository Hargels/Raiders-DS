package dev.nxnative.android;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Base64;
import java.util.List;
import java.util.regex.Pattern;
import java.util.zip.GZIPOutputStream;

/**
 * A problem report as it goes to the report relay (ci/alpine/report-relay): what the player says, the run's log and its digest, what device and build it was, and the
 * pictures of moments they marked. Made of text the app wrote itself: no save, no game file, no account. {@link #scrub} takes out what could name a person: the players' names
 * on the device, the folders the game lies in, a memory card's ID, e-mail and network addresses, and any line that looks like a key. Plain Java: ReportJvmTest runs it
 */
final class Report {
    static final int VERSION = 1;
    /** What went wrong, in the order of the page's choices; the relay takes these words and AUTO */
    static final String[] KINDS = {"stopped", "slow", "picture", "sound", "controls", "other"};
    /** A long log keeps its start (the settings and the device) and its end (what happened) */
    static final int HEAD = 512 << 10, TAIL = 5 << 20;
    static final int NOTE_MAX = 1500, FROM_MAX = 60, DIGEST_MAX = 48 << 10, PICTURES = 4, PICTURE_MAX = 220 << 10;

    String app = "", build = "", titleId = "", game = "", what = "other", note = "", from = "", model = "", chip = "", driver = "", end = "", digest = "";
    int android, ramGb;
    long playedS = -1;
    boolean auto;
    File log;
    final List<File> pictures = new ArrayList<>();
    /** Words that must not leave the device: the players' names, the folders above the game */
    final List<String> hide = new ArrayList<>();

    private static final Pattern MAIL = Pattern.compile("[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\\.[A-Za-z0-9-]+)*\\.[A-Za-z]{2,}"),
            MAC = Pattern.compile("\\b(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\\b"),
            LAN = Pattern.compile("\\b(?:192\\.168|10\\.\\d{1,3}|172\\.(?:1[6-9]|2\\d|3[01]))\\.\\d{1,3}\\.\\d{1,3}\\b"),
            CARD = Pattern.compile("/storage/[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}");

    /** One line without what could name a person or a network; null for a line that looks like a key */
    static String scrub(String line, List<String> hide) {
        if (LogDigest.keyLike(line)) return null;
        String s = line;
        for (String h : hide) if (s.contains(h)) s = s.replace(h, h.indexOf('/') >= 0 ? "(folder)" : "(name)");
        if (s.indexOf('@') >= 0) s = MAIL.matcher(s).replaceAll("(mail)");
        if (s.contains("/storage/")) s = CARD.matcher(s).replaceAll("/storage/(card)");
        if (s.indexOf(':') >= 0 || s.indexOf('-') >= 0) s = MAC.matcher(s).replaceAll("(address)");
        if (s.contains("192.168.") || s.contains("10.") || s.contains("172.")) s = LAN.matcher(s).replaceAll("(address)");
        return s;
    }

    static String scrubAll(String text, List<String> hide) {
        StringBuilder o = new StringBuilder(text.length());
        for (String l : text.split("\n", -1)) { String s = scrub(l, hide); o.append(s == null ? "(a line that looks like a key is left out)" : s).append('\n'); }
        if (o.length() > 0) o.setLength(o.length() - 1);
        return o.toString();
    }

    /** The log's text for the report: all of it, or its first HEAD and last TAIL bytes with a line between them that says what is missing */
    static String logText(File log) throws IOException {
        long n = log.length();
        if (n <= HEAD + TAIL) return new String(Files.readAllBytes(log.toPath()), StandardCharsets.UTF_8);
        try (RandomAccessFile r = new RandomAccessFile(log, "r")) {
            byte[] h = new byte[HEAD], t = new byte[TAIL];
            r.readFully(h);
            r.seek(n - TAIL);
            r.readFully(t);
            String a = new String(h, StandardCharsets.UTF_8), b = new String(t, StandardCharsets.UTF_8);
            a = a.substring(0, a.lastIndexOf('\n') + 1);
            b = b.substring(b.indexOf('\n') + 1);
            return a + "[report] " + (n - HEAD - TAIL) / 1024 + " KiB of the log's middle are left out here\n" + b;
        }
    }

    private static final String LETTERS = "23456789ABCDEFGHJKMNPQRSTVWXYZ";   // no 0 O 1 I L U: the number is read out loud and typed

    /** The report's number, from what is in it: the same report sent twice has the same one (the relay then keeps one) */
    static String number(String... parts) {
        try {
            MessageDigest d = MessageDigest.getInstance("SHA-256");
            for (String p : parts) { d.update(p.getBytes(StandardCharsets.UTF_8)); d.update((byte) 0); }
            byte[] h = d.digest();
            StringBuilder s = new StringBuilder();
            for (int i = 0; i < 8; i++) { if (i == 4) s.append('-'); s.append(LETTERS.charAt((h[i] & 0xff) * LETTERS.length() >> 8)); }
            return s.toString();
        } catch (NoSuchAlgorithmException e) { throw new IllegalStateException(e); }
    }

    /** The finished report: its number and the JSON the relay takes */
    static final class Packed { String number; byte[] body; }

    Packed pack() throws IOException {
        String text = log == null ? "" : scrubAll(logText(log), hide), said = scrubAll(cut(note, NOTE_MAX), new ArrayList<>());
        Packed p = new Packed();
        p.number = number(titleId, what, said, log == null ? "" : log.getName(), text);
        ByteArrayOutputStream z = new ByteArrayOutputStream();
        try (GZIPOutputStream g = new GZIPOutputStream(z)) { g.write(text.getBytes(StandardCharsets.UTF_8)); }
        StringBuilder o = new StringBuilder("{");
        o.append("\"v\":").append(VERSION);
        str(o, "id", p.number); str(o, "app", app); str(o, "build", build); str(o, "title", titleId); str(o, "game", game); str(o, "what", what); str(o, "note", said);
        str(o, "from", cut(from, FROM_MAX)); str(o, "model", model); str(o, "chip", chip); str(o, "driver", driver); str(o, "end", end);
        o.append(",\"android\":").append(android).append(",\"ram\":").append(ramGb).append(",\"played\":").append(playedS).append(",\"auto\":").append(auto);
        str(o, "digest", cut(scrubAll(digest, hide), DIGEST_MAX));
        str(o, "log", log == null ? "" : log.getName());
        o.append(",\"bytes\":").append(log == null ? 0 : log.length());
        o.append(",\"gz\":\"").append(log == null ? "" : Base64.getEncoder().encodeToString(z.toByteArray())).append("\",\"pictures\":[");
        int k = 0;
        for (File f : pictures) {
            if (k == PICTURES || !f.isFile() || f.length() > PICTURE_MAX) continue;
            o.append(k++ > 0 ? "," : "").append('"').append(Base64.getEncoder().encodeToString(Files.readAllBytes(f.toPath()))).append('"');
        }
        p.body = o.append("]}").toString().getBytes(StandardCharsets.UTF_8);
        return p;
    }

    private static String cut(String s, int n) {
        if (s == null) return "";
        s = s.trim();
        return s.length() <= n ? s : s.substring(0, Character.isHighSurrogate(s.charAt(n - 1)) ? n - 1 : n);
    }

    private static void str(StringBuilder o, String key, String v) {
        o.append(",\"").append(key).append("\":\"");
        for (int i = 0; v != null && i < v.length(); i++) {
            char c = v.charAt(i);
            if (c == '"' || c == '\\') o.append('\\').append(c);
            else if (c == '\n') o.append("\\n");
            else if (c == '\t') o.append("\\t");
            else if (c < 0x20 || c >= 0x7F && c < 0xA0 || c == '\u2028' || c == '\u2029' || Character.isSurrogate(c)) o.append(String.format("\\u%04x", (int) c));
            else o.append(c);
        }
        o.append('"');
    }
}
