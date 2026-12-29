package dev.nxnative.android;

import android.graphics.Bitmap;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Moments the player marks while a game runs (the in-game menu's Mark this moment): a "[mark]" line in the run's log at the second it happened, and a small picture of the
 * game beside the log (logs/marks/&lt;log&gt;-&lt;n&gt;.jpg). A report of that run (ReportUi) names them and can carry the pictures. The newest {@link #KEEP} pictures are kept
 */
final class Marks {
    private Marks() {}

    static final int KEEP = 24, PER_LOG = 6;
    /** What a mark's line starts with, after the log's own prefix */
    static final String LINE = "[mark] ";

    private static File dir(File log) { return new File(log.getParentFile(), "marks"); }
    private static String base(File log) { return log.getName().replaceFirst("\\.log$", ""); }

    /** The pictures of a run's marks, oldest first */
    static List<File> of(File log) {
        List<File> out = new ArrayList<>();
        if (log == null) return out;
        String b = base(log) + "-";
        File[] l = dir(log).listFiles((d, n) -> n.startsWith(b) && n.endsWith(".jpg"));
        if (l == null) return out;
        Arrays.sort(l, (x, y) -> Long.compare(x.lastModified(), y.lastModified()));
        out.addAll(Arrays.asList(l));
        return out;
    }

    /** One mark: its line in the log, and its picture (null: none could be taken). Not on the main thread (it writes a file). Returns the mark's number in this run */
    static int add(File log, int n, Bitmap picture) {
        Native.note("[nxlaunch] " + LINE + n + " at " + new SimpleDateFormat("HH:mm:ss", Locale.ROOT).format(new Date()) + ": the player marked this moment" + (picture == null ? " (no picture)" : ""));
        if (log == null || picture == null) return n;
        File d = dir(log);
        if (!d.isDirectory() && !d.mkdirs()) return n;
        try (FileOutputStream o = new FileOutputStream(new File(d, base(log) + "-" + n + ".jpg"))) {
            picture.compress(Bitmap.CompressFormat.JPEG, 78, o);
        } catch (IOException e) {
            return n;   // the line alone
        }
        File[] all = d.listFiles((x, f) -> f.endsWith(".jpg"));
        if (all != null && all.length > KEEP) {
            Arrays.sort(all, (x, y) -> Long.compare(x.lastModified(), y.lastModified()));
            for (int i = 0; i < all.length - KEEP; i++) all[i].delete();
        }
        return n;
    }
}
