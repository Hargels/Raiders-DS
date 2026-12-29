package dev.nxnative.android;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.net.Uri;
import android.os.Build;
import android.text.InputFilter;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.Date;
import java.util.List;
import java.util.Map;

/**
 * Report a problem: one page for Help, a game's page and the notice after a game stopped. The run is picked already (the newest, or the one that ended), what went wrong is one
 * tap, a sentence and a name are optional, Send does the rest (ReportSend) and gives a number to quote. The page says what goes; the pictures the player marked go only with
 * their box ticked. A build with no relay shares the log as before, or opens the report form of Alpine's page with what is known filled in
 */
final class ReportUi {
    private ReportUi() {}

    static final String FORM = "https://github.com/AlpineBuilds/alpine-releases/issues/new?template=bug.yml";

    /** The page for a run: log (null: the newest of the game, or of any), what (Report.KINDS, null: not chosen), end: how it ended, the notice's words in English */
    static void open(MainActivity a, String titleId, File log, String what, String end) {
        File l = log != null ? log : LogProvider.newest(a, titleId);
        if (l == null) { a.error(Tx.s(titleId == null ? R.string.home_no_log_yet : R.string.home_no_log_of_this_game)); return; }
        new Page(a, l, what, end).show();
    }

    /** Settings › Help › Report a problem: when the last one went, or what it is for */
    static String status(MainActivity a) {
        int w = ReportSend.available() ? ReportSend.waiting(a) : 0;
        if (w > 0) return Tx.s(R.string.report_waiting);
        String n = Prefs.lastReport(a);
        return n.isEmpty() ? Tx.s(ReportSend.available() ? R.string.report_row : R.string.report_row_share)
                : Tx.s(R.string.report_last, n, DateFormat.getDateInstance(DateFormat.MEDIUM).format(new Date(Prefs.lastReportAt(a))));
    }

    /** The report of a run that ended by itself, sent without the page when the player turned that on (ExitWatch): packed on a thread of its own, so the notice does not wait for it */
    static void auto(MainActivity a, File log, String end) { new Thread(() -> autoSend(a, log, end), "nx-report-pack").start(); }

    private static void autoSend(MainActivity a, File log, String end) {
        try {
            Report r = report(a, log, "stopped", end);
            r.auto = true;
            Report.Packed p = r.pack();
            ReportSend.send(a, p, x -> { if (x == ReportSend.Result.SENT) Toast.makeText(a.getApplicationContext(), Tx.s(R.string.report_auto_sent, p.number), Toast.LENGTH_LONG).show(); });
        } catch (IOException | RuntimeException ignored) { /* the notice still offers the page */ }
    }

    static String titleOf(File log) { String n = log.getName(); int i = n.indexOf('-'); return i == 16 ? n.substring(0, 16) : ""; }

    private static Game gameOf(MainActivity a, String titleId) {
        for (Game g : Game.load(a)) if (g.titleId.equals(titleId)) return g;
        return null;
    }

    static String nameOf(MainActivity a, String titleId) {
        Game g = gameOf(a, titleId);
        Profile p = Profile.of(titleId);
        return g != null ? g.name : p != null ? p.name : titleId;
    }

    /** When the run of a log started, from its name (<title ID>-yyyyMMdd-HHmmss.log); 0 when it does not say */
    static long started(File log) {
        try {
            String n = log.getName();
            Date d = new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.ROOT).parse(n.substring(17, 32));
            return d == null ? 0 : d.getTime();
        } catch (java.text.ParseException | StringIndexOutOfBoundsException e) { return 0; }
    }

    /** "Ocarina of Time · Dec 24, 5:10 PM · 17 min" */
    static String runLine(MainActivity a, File log) {
        long s = started(log), min = s > 0 ? Math.max(0, (log.lastModified() - s) / 60000) : 0;
        String t = DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(new Date(s > 0 ? s : log.lastModified()));
        return t + (min > 0 ? " · " + Tx.s(R.string.report_minutes, min) : "");
    }

    static Report report(MainActivity a, File log, String what, String end) {
        Report r = new Report();
        r.app = BuildConfig.VERSION_NAME;
        r.build = Prefs.buildTag(a);
        r.titleId = titleOf(log);
        r.game = nameOf(a, r.titleId);
        r.what = what == null ? "other" : what;
        r.end = end == null ? "" : end;
        r.log = log;
        r.model = Build.MANUFACTURER + " " + Build.MODEL;
        r.chip = Build.VERSION.SDK_INT >= 31 ? Build.SOC_MODEL : Build.HARDWARE;
        r.android = Build.VERSION.SDK_INT;
        GpuDriver.Info d = r.titleId.isEmpty() ? GpuDriver.selected(a) : GpuDriver.selected(a, r.titleId);
        r.driver = d == null ? "system" : d.label();
        ActivityManager am = a.getSystemService(ActivityManager.class);
        ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
        if (am != null) { am.getMemoryInfo(mi); r.ramGb = (int) Math.round(mi.totalMem / 1e9); }
        long s = started(log);
        r.playedS = s > 0 ? Math.max(0, (log.lastModified() - s) / 1000) : -1;
        for (Users.User u : Users.list(a)) if (u.name.length() > 2 && !u.name.equals("Player")) r.hide.add(u.name);
        Game g = gameOf(a, r.titleId);
        if (g != null) for (String p : new String[] {g.gameDir, g.packDir}) {   // the folders above the game's file: their names are the player's own
            File up = new File(p).getParentFile();
            if (up != null && up.getPath().length() > 24 && !up.getPath().contains("/Android/data/")) r.hide.add(up.getPath());
        }
        File dg = ExitWatch.digestOf(log);
        if (!dg.isFile()) ExitWatch.digest(a, log);
        if (dg.isFile()) {
            try { r.digest = new String(java.nio.file.Files.readAllBytes(dg.toPath()), java.nio.charset.StandardCharsets.UTF_8); } catch (IOException ignored) { /* the log alone */ }
        }
        return r;
    }

    /** The report form of Alpine's page on GitHub with the build, the device and the game filled in */
    static String form(String build, String model, int ramGb, String game, String note) {
        String dev = model.toLowerCase(java.util.Locale.ROOT).contains("thor") ? ramGb >= 14 ? "AYN Thor Max (16 GB)" : ramGb >= 10 ? "AYN Thor Pro (12 GB)" : "AYN Thor Base (8 GB)" : "Something else (say which below)";
        StringBuilder u = new StringBuilder(FORM);
        for (String[] kv : new String[][] {{"build", build}, {"device", dev}, {"game", game}, {"what", note}}) if (kv[1] != null && !kv[1].isEmpty()) u.append('&').append(kv[0]).append('=').append(Uri.encode(kv[1]));
        return u.toString();
    }

    private static final class Page {
        final MainActivity a;
        final String end;
        File log;
        int what = -1;
        final List<TextView> chips = new ArrayList<>();
        final LinearLayout box;
        final EditText note, from;
        final CheckBox pics, always;
        final Ui.Setting run;
        AlertDialog dlg;

        Page(MainActivity a, File log, String kind, String end) {
            this.a = a; this.log = log; this.end = end;
            box = new LinearLayout(a);
            box.setOrientation(LinearLayout.VERTICAL);
            boolean send = ReportSend.available();
            box.addView(Ui.small(a, Tx.s(send ? R.string.report_goes : R.string.report_goes_share)), Ui.fill());   // what goes, before anything to tap
            LinearLayout card = Ui.listCard(a);
            run = new Ui.Setting(a, "", "", v -> pickRun()).chevron(a);
            card.addView(run.view);
            Ui.add(box, card, 10);
            Ui.add(box, Ui.text(a, Tx.s(R.string.report_what), 15, R.color.bn_text, 700), 12);
            String[] names = Tx.arr(R.array.arr_report_kinds);
            for (int row = 0; row < 2; row++) {
                LinearLayout r = Ui.row(a);
                for (int k = row * 3; k < row * 3 + 3; k++) {
                    int i = k;
                    TextView t = Ui.text(a, names[k], 14, R.color.bn_text, 600);
                    t.setGravity(Gravity.CENTER);
                    t.setSingleLine(true);
                    t.setEllipsize(android.text.TextUtils.TruncateAt.END);
                    t.setMinHeight(Ui.dp(a, 44));
                    t.setPadding(Ui.dp(a, 8), 0, Ui.dp(a, 8), 0);
                    t.setClickable(true);
                    t.setFocusable(true);
                    t.setOnClickListener(v -> choose(i));
                    chips.add(t);
                    LinearLayout.LayoutParams lp = Ui.weight();
                    if (k > row * 3) lp.setMarginStart(Ui.dp(a, 8));
                    r.addView(t, lp);
                }
                Ui.add(box, r, 8);
            }
            note = field(Tx.s(R.string.report_note), Report.NOTE_MAX);
            note.setMinLines(2);
            note.setMaxLines(5);
            note.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE | android.text.InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
            pics = check("", true);
            always = check(Tx.s(R.string.report_always), Prefs.autoReports(a));
            always.setVisibility(send && end != null ? View.VISIBLE : View.GONE);
            from = field(Tx.s(R.string.report_from), Report.FROM_MAX);
            from.setSingleLine(true);
            from.setText(Prefs.reportFrom(a));
            from.setVisibility(send ? View.VISIBLE : View.GONE);
            choose(kind == null ? -1 : Math.max(0, Arrays.asList(Report.KINDS).indexOf(kind)));
            fill();
        }

        private EditText field(String hint, int max) {
            EditText t = new EditText(a);
            t.setHint(hint);
            t.setTextSize(15);
            t.setTextColor(Ui.col(a, R.color.bn_text));
            t.setHintTextColor(Ui.col(a, R.color.bn_text_2));
            t.setBackground(Ui.round(Ui.col(a, R.color.bn_card), Ui.dp(a, 12), Ui.col(a, R.color.bn_card_stroke), Ui.dp(a, 1)));
            t.setPadding(Ui.dp(a, 14), Ui.dp(a, 10), Ui.dp(a, 14), Ui.dp(a, 10));
            t.setGravity(Gravity.TOP | Gravity.START);
            t.setFilters(new InputFilter[] {new InputFilter.LengthFilter(max)});
            Ui.add(box, t, 10);
            return t;
        }

        private CheckBox check(String label, boolean on) {
            CheckBox c = new CheckBox(a);
            c.setText(label);
            c.setTextSize(14);
            c.setTextColor(Ui.col(a, R.color.bn_text));
            c.setChecked(on);
            c.setMinHeight(Ui.dp(a, 40));
            Ui.add(box, c, 6);
            return c;
        }

        private void choose(int k) {
            what = k;
            for (int i = 0; i < chips.size(); i++) {
                boolean on = i == k;
                TextView t = chips.get(i);
                t.setBackground(Ui.ripple(a, Ui.round(Ui.col(a, on ? R.color.bn_banana : R.color.bn_card), Ui.dp(a, 12), Ui.col(a, R.color.bn_card_stroke), on ? 0 : Ui.dp(a, 1))));
                t.setTextColor(Ui.col(a, on ? R.color.bn_on_banana : R.color.bn_text));
                t.setSelected(on);
            }
        }

        private void fill() {
            run.title.setText(nameOf(a, titleOf(log)));
            run.value(runLine(a, log));
            int n = Math.min(Report.PICTURES, Marks.of(log).size());
            pics.setText(Tx.n(R.plurals.report_pictures, n, n));
            pics.setVisibility(n > 0 && ReportSend.available() ? View.VISIBLE : View.GONE);
        }

        /** Another run: the newest logs of every game */
        private void pickRun() {
            File[] l = LogProvider.dir(a).listFiles((d, n) -> n.endsWith(".log"));
            if (l == null || l.length == 0) return;
            Arrays.sort(l, Comparator.comparingLong(File::lastModified).reversed());
            int n = Math.min(12, l.length);
            String[] names = new String[n];
            int cur = -1;
            for (int i = 0; i < n; i++) { names[i] = nameOf(a, titleOf(l[i])) + "\n" + runLine(a, l[i]); if (l[i].equals(log)) cur = i; }
            new PadFocus.Builder(a).setTitle(Tx.s(R.string.report_which)).setSingleChoiceItems(names, cur, (d, w) -> { log = l[w]; fill(); d.dismiss(); })
                    .setNegativeButton(Tx.s(R.string.common_cancel), null).show();
        }

        void show() {
            boolean send = ReportSend.available();
            dlg = Ui.sheet(a, Tx.s(R.string.report_title), box)
                    .setPositiveButton(Tx.s(send ? R.string.report_send : R.string.common_share_log), null)
                    .setNeutralButton(Tx.s(send ? R.string.report_share_instead : R.string.report_form), null)
                    .setNegativeButton(Tx.s(R.string.common_cancel), null).create();
            dlg.setOnShowListener(d -> {
                dlg.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> { if (send) send(); else share(); });
                dlg.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> { if (send) share(); else form(); });
            });
            dlg.show();
        }

        private void share() {
            dlg.dismiss();
            File dg = ExitWatch.digestOf(log);
            a.shareLog(log, dg.isFile() ? dg : null, said());
        }

        /** What the player chose and wrote, in one line for a message or the form */
        private String said() {
            String t = note.getText().toString().trim(), k = what < 0 ? "" : Tx.arr(R.array.arr_report_kinds)[what];
            return k.isEmpty() ? t : t.isEmpty() ? k : k + ". " + t;
        }

        private void form() {
            dlg.dismiss();
            Report r = report(a, log, null, end);
            a.openLink(ReportUi.form(r.app, r.model, r.ramGb, r.game, said()));
        }

        private void send() {
            if (what < 0) { Toast.makeText(a, Tx.s(R.string.report_pick), Toast.LENGTH_SHORT).show(); return; }
            android.widget.Button b = dlg.getButton(AlertDialog.BUTTON_POSITIVE);
            b.setEnabled(false);
            b.setText(Tx.s(R.string.report_sending));
            String said = note.getText().toString(), who = from.getText().toString().trim();
            Prefs.reportFrom(a, who);
            if (always.getVisibility() == View.VISIBLE) Prefs.autoReports(a, always.isChecked());
            boolean withPics = pics.getVisibility() == View.VISIBLE && pics.isChecked();
            File l = log;
            new Thread(() -> {
                Report.Packed p = null;
                try {
                    Report r = report(a, l, Report.KINDS[what], end);
                    r.note = said;
                    r.from = who;
                    if (withPics) { List<File> m = Marks.of(l); r.pictures.addAll(m.subList(Math.max(0, m.size() - Report.PICTURES), m.size())); }
                    p = r.pack();
                } catch (IOException | RuntimeException | OutOfMemoryError ignored) { /* said below */ }
                Report.Packed q = p;
                a.runOnUiThread(() -> {
                    if (q == null) { failed(b); return; }
                    ReportSend.send(a, q, x -> done(q.number, x, b));
                });
            }, "nx-report-pack").start();
        }

        private void failed(android.widget.Button b) {
            b.setEnabled(true);
            b.setText(Tx.s(R.string.report_send));
            Toast.makeText(a, Tx.s(R.string.report_failed), Toast.LENGTH_LONG).show();
        }

        private void done(String number, ReportSend.Result x, android.widget.Button b) {
            if (a.isFinishing() || a.isDestroyed()) return;
            if (x == ReportSend.Result.REFUSED) { failed(b); return; }
            dlg.dismiss();
            a.settingsChanged();
            boolean sent = x == ReportSend.Result.SENT;
            AlertDialog.Builder m = new PadFocus.Builder(a).setTitle(Tx.s(sent ? R.string.report_sent : R.string.report_later)).setMessage(Tx.s(sent ? R.string.report_sent_text : R.string.report_later_text, number))
                    .setPositiveButton(Tx.s(R.string.common_done), null);
            if (sent) m.setNeutralButton(Tx.s(R.string.report_copy), (d, w) -> a.getSystemService(android.content.ClipboardManager.class).setPrimaryClip(android.content.ClipData.newPlainText("report", number)));
            m.show();
        }
    }
}
