package dev.nxnative.android;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Comparator;
import java.util.function.Consumer;

/**
 * Sends reports (Report) to Alpine's relay, which files them where the developer reads them (ci/alpine/report-relay). A report is written to the app's private files first and
 * goes from there: one that cannot be sent now (no network, the relay asks to wait) stays and is tried again when Alpine opens. Nothing is sent without the player's tap on
 * Send, or the switch that sends a report when a game stopped unexpectedly (off until they turn it on)
 */
final class ReportSend {
    private ReportSend() {}

    enum Result { SENT, LATER, REFUSED }

    private static final int KEEP = 10;
    private static final long KEEP_MS = 14L * 24 * 3600 * 1000;
    private static final Object LOCK = new Object();
    private static final Handler ui = new Handler(Looper.getMainLooper());

    /** The build has a relay to send to; without one the page shares the log instead */
    static boolean available() { return BuildConfig.NX_REPORT_URL.startsWith("https://"); }

    private static File dir(Context c) { File d = new File(c.getFilesDir(), "reports"); d.mkdirs(); return d; }

    /** Queues a report and sends it; done gets how it went, on the main thread */
    static void send(Context c, Report.Packed p, Consumer<Result> done) {
        Context app = c.getApplicationContext();
        new Thread(() -> {
            Result r;
            synchronized (LOCK) {
                File f = new File(dir(app), p.number + ".json");
                try { Files.write(f.toPath(), p.body); r = post(f); }
                catch (IOException e) { r = Result.LATER; }
                if (r != Result.LATER) f.delete();
            }
            if (r == Result.SENT) Prefs.lastReport(app, p.number, System.currentTimeMillis());
            Result out = r;
            ui.post(() -> done.accept(out));
        }, "nx-report").start();
    }

    /** MainActivity.onResume: the reports that wait, oldest first; stops at the first that still cannot go */
    static void flush(Context c) {
        if (!available()) return;
        File[] l = dir(c).listFiles((d, n) -> n.endsWith(".json"));
        if (l == null || l.length == 0) return;
        Context app = c.getApplicationContext();
        new Thread(() -> {
            synchronized (LOCK) {
                Arrays.sort(l, Comparator.comparingLong(File::lastModified));
                for (int i = 0; i < l.length; i++) {
                    if (!l[i].isFile()) continue;
                    if (i < l.length - KEEP || System.currentTimeMillis() - l[i].lastModified() > KEEP_MS) { l[i].delete(); continue; }
                    Result r = post(l[i]);
                    if (r == Result.LATER) return;
                    if (r == Result.SENT) Prefs.lastReport(app, l[i].getName().replace(".json", ""), System.currentTimeMillis());
                    l[i].delete();
                }
            }
        }, "nx-report").start();
    }

    /** How many reports wait to be sent */
    static int waiting(Context c) { String[] l = dir(c).list((d, n) -> n.endsWith(".json")); return l == null ? 0 : l.length; }

    private static Result post(File f) {
        HttpURLConnection h = null;
        try {
            byte[] b = Files.readAllBytes(f.toPath());
            h = (HttpURLConnection) new URL(BuildConfig.NX_REPORT_URL).openConnection();
            h.setRequestMethod("POST");
            h.setConnectTimeout(15000);
            h.setReadTimeout(60000);
            h.setInstanceFollowRedirects(false);
            h.setDoOutput(true);
            h.setFixedLengthStreamingMode(b.length);
            h.setRequestProperty("Content-Type", "application/json");
            h.setRequestProperty("User-Agent", "Alpine/" + BuildConfig.VERSION_NAME);
            try (OutputStream o = h.getOutputStream()) { o.write(b); }
            int code = h.getResponseCode();
            if (code != 200) {
                android.util.Log.w("nxnative", "report " + f.getName() + ": the relay answered " + code);
                return code == 400 || code == 413 || code == 415 ? Result.REFUSED : Result.LATER;   // a report it will never take is not kept; a busy or paused relay is asked again
            }
            return body(h.getInputStream()).contains("\"ok\":true") ? Result.SENT : Result.LATER;
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("nxnative", "report " + f.getName() + " not sent: " + e.getClass().getSimpleName());
            return Result.LATER;
        } finally {
            if (h != null) h.disconnect();
        }
    }

    private static String body(InputStream in) throws IOException {
        try (InputStream i = in; ByteArrayOutputStream o = new ByteArrayOutputStream()) {
            byte[] b = new byte[4096];
            for (int k; o.size() < 65536 && (k = i.read(b)) > 0; ) o.write(b, 0, k);
            return new String(o.toByteArray(), StandardCharsets.UTF_8);
        }
    }
}
