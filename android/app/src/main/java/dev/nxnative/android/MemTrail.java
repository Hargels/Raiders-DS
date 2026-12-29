package dev.nxnative.android;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * The game process's memory trail, kept so that a run Android kills without warning (lmkd's SIGKILL leaves no last line in the log) still says what its memory was
 * doing in its last seconds. A daemon thread samples every 500 ms: the phone's MemAvailable, MemFree and SwapFree (/proc/meminfo), the process's RSS by kind and swap
 * (/proc/self/status), memory pressure (/proc/pressure/memory, some / full avg10), the process's oom_score_adj (what Android ranks it at: 0 is the visible app), and
 * the system's Cached / Dirty / Writeback / Shmem, the process's own
 * GPU memory (KGSL's gpumem_mapped + gpumem_unmapped for this pid) and the KGSL driver's pages in all (/sys/class/kgsl/kgsl/page_alloc), each where readable. Each sample goes to a slot of &lt;app files&gt;/mem-trail.txt, a ring of
 * {@link #SLOTS} fixed-size records written in place, so the file is always whole and its last records survive the kill (they are in the page cache once written).
 * The next run's log gets the last {@link #TAIL} of them (ExitWatch.previousNotes). In the run's own log a line goes out only when something changes fast:
 * MemAvailable down by 1 GiB or more within 2 s, under 1.5 GiB, the oom_score_adj changed, or the pressure's full avg10 over 5 %, at most one line every 5 s.
 */
final class MemTrail {
    private MemTrail() {}

    static final int SLOTS = 240, SLOT_BYTES = 360, TAIL = 24;
    private static final StringBuilder events = new StringBuilder();   // the activity's events since the last sample (event), put at the end of the next record
    private static final java.util.concurrent.ArrayBlockingQueue<String> eventQueue = new java.util.concurrent.ArrayBlockingQueue<>(32);
    private static volatile Thread thread;

    static File file(android.content.Context c) { return new File(c.getFilesDir(), "mem-trail.txt"); }

    /** GameActivity.start, once the host's log is open: the sampler starts; the previous run's trail must have been read first (ExitWatch.game) */
    static synchronized void start(File f) {
        if (thread != null) return;
        f.delete();
        Thread evThread = new Thread(() -> {
            for (;;) {
                try {
                    String what = eventQueue.take();
                    Native.note("[mem] trail: event " + what + ": " + sample().text());
                } catch (InterruptedException e) {
                    return;
                } catch (Throwable ignored) { /* no log yet */ }
            }
        }, "mem-trail-ev");
        evThread.setDaemon(true);
        evThread.setPriority(Thread.MIN_PRIORITY);
        evThread.start();
        Thread t = new Thread(() -> run(f), "mem-trail");
        t.setDaemon(true);
        t.setPriority(Thread.MIN_PRIORITY);
        thread = t;
        t.start();
    }

    /** GameActivity: a lifecycle, focus or memory event ("focus lost", "top lost", "pause", "trim 15"): written with the next record (| ev ...) and logged off the UI thread.
     *  Never runs /proc or KGSL file I/O on the UI thread, so memory warnings under heavy swap cannot stall controller or touch dispatch. */
    static void event(String what) {
        synchronized (events) { if (events.length() < 64) events.append(events.length() == 0 ? "" : ",").append(what); }
        if (thread != null) eventQueue.offer(what);
    }

    private static void run(File f) {
        long t0 = System.nanoTime(), lastNote = -1;
        long[] availHist = new long[4];
        int adjPrev = Integer.MIN_VALUE;
        try (RandomAccessFile out = new RandomAccessFile(f, "rw")) {
            for (long seq = 0; ; seq++) {
                Sample s = sample();
                double t = (System.nanoTime() - t0) / 1e9;
                String ev; synchronized (events) { ev = events.toString(); events.setLength(0); }
                String line = String.format(java.util.Locale.ROOT, "#%07d t=%.1fs %s%s", seq, t, s.text(), ev.isEmpty() ? "" : " | ev " + ev);
                byte[] b = new byte[SLOT_BYTES];
                java.util.Arrays.fill(b, (byte) ' ');
                byte[] lb = line.getBytes(StandardCharsets.UTF_8);
                System.arraycopy(lb, 0, b, 0, Math.min(lb.length, SLOT_BYTES - 1));
                b[SLOT_BYTES - 1] = '\n';
                out.seek((seq % SLOTS) * (long) SLOT_BYTES);
                out.write(b);
                // the run's log: fast changes only
                long availAgo = availHist[(int) (seq % 4)];
                availHist[(int) (seq % 4)] = s.availMb;
                String why = null;
                if (seq >= 4 && s.availMb >= 0 && availAgo - s.availMb >= 1024) why = "MemAvailable fell " + (availAgo - s.availMb) + " MiB in 2 s";
                else if (s.availMb >= 0 && s.availMb < 1536) why = "MemAvailable under 1.5 GiB";
                else if (adjPrev != Integer.MIN_VALUE && s.adj != adjPrev) why = "oom_score_adj " + adjPrev + " -> " + s.adj;
                else if (s.psiFull > 5) why = "memory pressure full avg10 over 5 %";
                adjPrev = s.adj;
                if (why != null && (lastNote < 0 || seq - lastNote >= 10)) {
                    lastNote = seq;
                    try { Native.note("[mem] trail: " + why + ": " + s.text()); } catch (Throwable ignored) { /* no log: the file has it */ }
                }
                Thread.sleep(500);
            }
        } catch (IOException | InterruptedException | RuntimeException ignored) {
            // no trail: the run goes on without it
        }
    }

    static final class Sample {
        long availMb = -1, freeMb = -1, swapFreeMb = -1, cachedMb = -1, dirtyMb = -1, wbMb = -1, shmemSysMb = -1, gpuMappedMb = -1, gpuUnmappedMb = -1, rssMb = -1, anonMb = -1, fileMb = -1, shmemMb = -1, swapMb = -1, kgslMb = -1;
        double psiSome = -1, psiFull = -1; int adj = Integer.MIN_VALUE;
        String text() {
            return "avail " + availMb + " free " + freeMb + " swapfree " + swapFreeMb + " cached " + cachedMb + " dirty " + dirtyMb + " wb " + wbMb + " shmem " + shmemSysMb
                    + " | gpu " + gpuMappedMb + "+" + gpuUnmappedMb + " | rss " + rssMb + " (anon " + anonMb + " file " + fileMb + " shmem " + shmemMb
                    + ") swap " + swapMb + " | kgsl " + kgslMb + " | psi " + psiSome + "/" + psiFull + " | adj " + (adj == Integer.MIN_VALUE ? "?" : String.valueOf(adj)) + " (MiB)";
        }
    }

    private static String read(String path) {
        try { return new String(Files.readAllBytes(new File(path).toPath()), StandardCharsets.UTF_8); }
        catch (IOException | RuntimeException e) { return null; }
    }

    /** kB value of a "Key:   123 kB" line, as MiB, or -1 */
    private static long kb(String text, String key) {
        if (text == null) return -1;
        int i = text.indexOf(key + ":");
        if (i < 0) return -1;
        int j = i + key.length() + 1, n = text.length();
        while (j < n && (text.charAt(j) == ' ' || text.charAt(j) == '\t')) j++;   // (/proc/self/status pads with a tab, /proc/meminfo with spaces)
        long v = 0; boolean any = false;
        while (j < n && Character.isDigit(text.charAt(j))) { v = v * 10 + (text.charAt(j++) - '0'); any = true; }
        return any ? v / 1024 : -1;
    }

    private static double avg10(String psi, String kind) {
        if (psi == null) return -1;
        for (String l : psi.split("\n")) {
            if (!l.startsWith(kind)) continue;
            int i = l.indexOf("avg10=");
            if (i < 0) return -1;
            int j = l.indexOf(' ', i);
            try { return Double.parseDouble(l.substring(i + 6, j < 0 ? l.length() : j)); } catch (RuntimeException e) { return -1; }
        }
        return -1;
    }

    private static long bytesMb(String v) { try { return v == null ? -1 : Long.parseLong(v.trim()) / (1024 * 1024); } catch (RuntimeException e) { return -1; } }

    static Sample sample() {
        Sample s = new Sample();
        String mi = read("/proc/meminfo");
        s.availMb = kb(mi, "MemAvailable"); s.freeMb = kb(mi, "MemFree"); s.swapFreeMb = kb(mi, "SwapFree"); s.cachedMb = kb(mi, "Cached");
        s.dirtyMb = kb(mi, "Dirty"); s.wbMb = kb(mi, "Writeback"); s.shmemSysMb = kb(mi, "Shmem");
        // the process's own GPU memory as KGSL counts it (mapped into the CPU's view or not), where the kernel exposes it
        int pid = android.os.Process.myPid();
        s.gpuMappedMb = bytesMb(read("/sys/class/kgsl/kgsl/proc/" + pid + "/gpumem_mapped"));
        s.gpuUnmappedMb = bytesMb(read("/sys/class/kgsl/kgsl/proc/" + pid + "/gpumem_unmapped"));
        String st = read("/proc/self/status");
        s.rssMb = kb(st, "VmRSS"); s.anonMb = kb(st, "RssAnon"); s.fileMb = kb(st, "RssFile"); s.shmemMb = kb(st, "RssShmem"); s.swapMb = kb(st, "VmSwap");
        String psi = read("/proc/pressure/memory");
        s.psiSome = avg10(psi, "some"); s.psiFull = avg10(psi, "full");
        String adj = read("/proc/self/oom_score_adj");
        try { if (adj != null) s.adj = Integer.parseInt(adj.trim()); } catch (RuntimeException ignored) { /* unknown */ }
        String kg = read("/sys/class/kgsl/kgsl/page_alloc");
        try { if (kg != null) s.kgslMb = Long.parseLong(kg.trim()) / (1024 * 1024); } catch (RuntimeException ignored) { /* not this kernel */ }
        return s;
    }

    /** The last n records of a trail file in order, or an empty list */
    static List<String> tail(File f, int n) {
        List<String> out = new ArrayList<>();
        if (f == null || !f.isFile()) return out;
        String all = read(f.getPath());
        if (all == null) return out;
        for (String l : all.split("\n")) { l = l.trim(); if (l.startsWith("#")) out.add(l); }
        Collections.sort(out);   // "#%07d": the sequence orders them
        return out.size() > n ? out.subList(out.size() - n, out.size()) : out;
    }
}
