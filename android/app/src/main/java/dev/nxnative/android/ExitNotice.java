package dev.nxnative.android;

import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * Why the game's process (":game") ended, in one plain sentence for the launcher's notice (ExitWatch; pure Java: dm/tools/tests/test_android_exitnotice.py runs it on
 * the JVM). Three sources are combined: the run's exit record (last-exit.txt in the app's files: GameActivity writes "state=running" at the start and "state=stopped"
 * on Stop; the uncaught-exception handler appends "state=java", nxlaunch.c's signal handler "state=native", the host's return "state=host_exit"), Android's
 * ApplicationExitInfo for that process, and the end of the run's log (the host's "CRASH sig=", "FATAL" and "GPU hang" lines). Keys are "key=value" lines, the last of a
 * key wins (the record is only appended to).
 */
final class ExitNotice {
    private ExitNotice() {}

    // ApplicationExitInfo.REASON_* (the values Android documents), mirrored so this class needs no Android
    static final int UNKNOWN = 0, EXIT_SELF = 1, SIGNALED = 2, LOW_MEMORY = 3, CRASH = 4, CRASH_NATIVE = 5, ANR = 6, INITIALIZATION_FAILURE = 7, PERMISSION_CHANGE = 8,
            EXCESSIVE_RESOURCE_USAGE = 9, USER_REQUESTED = 10, USER_STOPPED = 11, DEPENDENCY_DIED = 12, OTHER = 13, FREEZER = 14, PACKAGE_STATE_CHANGE = 15, PACKAGE_UPDATED = 16;
    /** No ApplicationExitInfo was found for the run's process */
    static final int NONE = -1;

    static String TITLE() { return Words.s("err_the_game_stopped_unexpectedly", "The game stopped unexpectedly"); }
    static String MEANING_TITLE() { return Words.s("err_what_it_means", "What it means"); }

    /** A GPU that is lost, not one the kernel reset while the game went on: that one's lines are "GPU hang: breadcrumb <n> (never written)" (vka_exec.c crumb_line) */
    private static final java.util.regex.Pattern REAL_HANG = java.util.regex.Pattern.compile("GPU hang(?!: breadcrumb \\d)");
    static String JAVA() { return Words.s("err_the_app_ran_into_an", "The app ran into an error and had to close the game."); }
    static String NATIVE() { return Words.s("err_the_game_ran_into_an", "The game ran into an error and crashed."); }
    static String FATAL() { return Words.s("err_the_game_reached_something_the", "The game reached something the app cannot handle yet, so it was stopped."); }
    static String GPU() { return Words.s("err_the_gpu_driver_stopped_responding", "The GPU driver stopped responding, so the game had to close."); }
    static String MEMORY() { return Words.s("err_android_closed_it_the_phone", "Android closed it: the phone ran out of memory. Closing other apps before playing can help."); }
    static String MEMORY_BG() { return Words.s("err_android_closed_it_while_it", "Android closed it while it was in the background: the phone ran out of memory. Unsaved progress is lost."); }
    static String KILLED() { return Words.s("err_android_closed_it_without_saying", "Android closed it without saying why. This is often for memory: closing other apps before playing can help."); }
    static String ANR_TEXT() { return Words.s("err_android_closed_it_because_it", "Android closed it because it stopped responding."); }
    static String RESOURCES() { return Words.s("err_android_closed_it_for_using", "Android closed it for using too much of the phone's resources."); }
    static String PERMISSION() { return Words.s("err_android_closed_it_because_one", "Android closed it because one of the app's permissions changed."); }
    static String HOST_ERROR() { return Words.s("err_the_game_ended_with_an", "The game ended with an error."); }
    static String UNKNOWN_TEXT() { return Words.s("err_it_closed_without_saying_why", "It closed without saying why."); }

    /** The record's keys (last value wins); an empty map for no record */
    static Map<String, String> parse(String text) {
        Map<String, String> m = new HashMap<>();
        if (text == null) return m;
        for (String l : text.split("\n")) {
            int eq = l.indexOf('=');
            if (eq > 0) m.put(l.substring(0, eq).trim(), l.substring(eq + 1).trim());
        }
        return m;
    }

    /** The record has an end to tell about: a run that was not stopped by the player, not yet shown */
    static boolean pending(Map<String, String> rec) {
        String st = rec.get("state");
        return st != null && !st.equals("stopped") && !"1".equals(rec.get("shown"));
    }

    /** The pid of the game the record says runs now when it is title (the game the launcher started last), else -1: another title, a run that was stopped or
     *  ended, no pid (GameReturn: the app's icon goes back only to the game that was started) */
    static int runningPid(Map<String, String> rec, String title) {
        if (title == null || !title.equalsIgnoreCase(rec.get("title")) || !"running".equals(rec.get("state"))) return -1;
        try { int pid = Integer.parseInt(rec.getOrDefault("pid", "")); return pid > 0 ? pid : -1; }
        catch (NumberFormatException e) { return -1; }
    }

    /** Whether the record's own state says enough without Android's exit reason (a crash the app saw itself) */
    static boolean selfExplained(Map<String, String> rec) {
        String st = rec.get("state");
        return "java".equals(st) || "native".equals(st) || "host_exit".equals(st);
    }

    /** An end Android reports as for memory: its low-memory reason, or a kill whose description names the low-memory killer */
    static boolean memoryKill(int reason, String desc) {
        if (reason == LOW_MEMORY) return true;
        String d = desc == null ? "" : desc.toLowerCase(Locale.ROOT);
        return d.contains("lmk") || d.contains("low memory") || d.contains("lowmemory") || d.contains("oom");
    }

    /**
     * The sentence for a run's end, or null when there is nothing to tell (the player stopped it, swiped it away, the app was updated, the game ended by itself).
     * reason / status / desc: the process's ApplicationExitInfo (reason NONE without one); background: Android's importance for it was below visible; logTail: the
     * end of the run's log ("" without one)
     */
    static String cause(Map<String, String> rec, int reason, int status, String desc, boolean background, String logTail) {
        if (!pending(rec)) return null;
        String st = rec.get("state"), log = logTail == null ? "" : logTail;
        boolean gpu = REAL_HANG.matcher(log).find() || log.contains("VK_ERROR_DEVICE_LOST") || log.contains("device lost");
        boolean crashLine = log.contains("CRASH sig="), fatal = log.contains("FATAL ");
        boolean oomLine = log.toLowerCase(Locale.ROOT).contains("out of memory");
        // What the player did or an update: no notice
        if (reason == USER_REQUESTED || reason == USER_STOPPED || reason == PACKAGE_UPDATED || reason == PACKAGE_STATE_CHANGE) return null;
        if (gpu) return GPU();
        if ("java".equals(st) || reason == CRASH) return JAVA();
        if ("native".equals(st) || reason == CRASH_NATIVE || crashLine) {
            if (oomLine) return MEMORY();
            return fatal ? FATAL() : NATIVE();   // die(): a FATAL() line, then abort
        }
        if ("host_exit".equals(st)) {
            String rc = rec.get("rc");
            return rc == null || rc.equals("0") ? null : HOST_ERROR();
        }
        // state=running: the process ended without the app seeing it
        if (memoryKill(reason, desc)) return background ? MEMORY_BG() : MEMORY();
        switch (reason) {
            case ANR: return ANR_TEXT();
            case EXCESSIVE_RESOURCE_USAGE: return RESOURCES();
            case PERMISSION_CHANGE: return PERMISSION();
            case SIGNALED: return status == 9 ? (background ? MEMORY_BG() : short_(log) ? MEMORY() : KILLED()) : NATIVE();   // SIGKILL from the system, else a crash signal
            case EXIT_SELF:
                if (status >= 128 + 1 && status < 128 + 32) return NATIVE();   // the host's crash path ends with _exit(128 + signal)
                if (fatal) return FATAL();
                if (status != 0) return HOST_ERROR();
                return log.contains("graceful exit") ? null : UNKNOWN_TEXT();   // the game's own exit (dm_host_shutdown) ends with 0 after "graceful exit"
            case NONE: case UNKNOWN: case OTHER: case FREEZER: case DEPENDENCY_DIED: case INITIALIZATION_FAILURE: default:
                return fatal ? FATAL() : short_(log) ? (background ? MEMORY_BG() : MEMORY()) : UNKNOWN_TEXT();
        }
    }

    /** Whether the phone's memory was all but gone at the log's end (the memory trail's last word on it): some phones close a game for that and give no reason */
    private static final java.util.regex.Pattern AVAIL = java.util.regex.Pattern.compile("\\[mem\\] trail: [^\\n]*?: avail (\\d+) free");
    private static boolean short_(String log) { java.util.regex.Matcher m = AVAIL.matcher(log); int last = -1; while (m.find()) last = Integer.parseInt(m.group(1)); return last >= 0 && last < 400; }

    /** The notice's text: the game's name and the sentence, then where to find the details */
    static String message(String name, String cause) { return message(name, cause, null); }

    /** The same with the log's likely cause (LogDigest.likely: what a line of the log means, from dm/tools/log_rules.tsv), when one was found */
    static String message(String name, String cause, String likely) {
        String n = name == null || name.isEmpty() || name.equals("null") ? "The game" : name;
        return n + ": " + cause + (likely == null || likely.isEmpty() ? "" : "\n\nLikely cause: " + likely) + Words.s("err_n_nshare_log_sends_the", "\n\nShare log sends the log of that run, which says more.");
    }

    /** The "What it means" dialog text: the plain-words meaning, with the technical cause below it */
    static String meaningMessage(String meaning, String cause) {
        if (meaning == null || meaning.isEmpty()) return cause == null ? "" : cause;
        if (cause == null || cause.isEmpty() || cause.equals(meaning)) return meaning;
        return meaning + "\n\n" + cause;
    }

    static String meaningMessage(String meaning) { return meaningMessage(meaning, null); }
    static String meaning(String meaning, String cause) { return meaningMessage(meaning, cause); }

    /** The log's block for an uncaught Java exception: "[RED] crash: " before every line of the trace, at most maxLines lines */
    /** Android's trace of a process that did not respond, for the log: what it was waiting for and the main thread's stack, with the thread that holds the lock it waits for */
    static String anrBlock(String desc, String trace, int maxLines) {
        StringBuilder b = new StringBuilder("[nxlaunch] not responding: ").append(desc == null ? "no description" : desc.replace('\n', ' ')).append('\n'); String[] all = trace == null ? new String[0] : trace.replace("\r", "").split("\n"); String holder = null;
        for (int pass = 0; pass < 2; pass++) {
            boolean in = false; int n = 0; for (String s : all) {
                if (!in) { in = pass == 0 ? s.startsWith("\"main\"") : holder != null && s.startsWith("\"") && (s + " ").contains(" tid=" + holder + " "); if (!in) { if (pass == 0 && (s.startsWith("Subject:") || s.startsWith("Reason:"))) b.append("[nxlaunch] not responding: ").append(s).append('\n'); continue; } }
                if (s.trim().isEmpty() || n++ >= maxLines) break; if (s.trim().startsWith("|") && !s.contains("state=")) continue; b.append("[nxlaunch] not responding: ").append(s).append('\n');
                int h = s.indexOf("held by thread "); if (pass == 0 && h >= 0) { int k = h + 15, e = k; while (e < s.length() && Character.isDigit(s.charAt(e))) e++; if (e > k) holder = s.substring(k, e); }
            }
        } return b.toString();
    }

    static String crashBlock(String thread, String trace, int maxLines) {
        StringBuilder b = new StringBuilder("[RED] crash: uncaught exception on thread ").append(thread).append(Words.s("err_the_game_process_ends_n", ", the game process ends\n"));
        String[] l = trace == null ? new String[0] : trace.replace("\r", "").split("\n");
        int n = 0;
        for (String s : l) {
            if (s.trim().isEmpty()) continue;
            if (n++ == maxLines) { b.append("[RED] crash: ... ").append(l.length - maxLines).append(" more lines\n"); break; }
            b.append("[RED] crash: ").append(s).append('\n');
        }
        return b.toString();
    }

    /** The record's line for an uncaught exception: its class and message on one line, no line breaks */
    static String exceptionLine(String cls, String msg) {
        String s = msg == null ? cls : cls + ": " + msg;
        return s.replace('\n', ' ').replace('\r', ' ');
    }
}
