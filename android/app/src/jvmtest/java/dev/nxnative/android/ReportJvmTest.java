package dev.nxnative.android;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.List;

/**
 * Problem reports and Home pictures on the JVM (Report, ShotScore, SidePicture), compiled by dm/tools/tests/test_android_report.py: {@code pack <log> <out.json> [picture]} writes
 * the report the app would send (the test gives it to the relay's own checks); {@code checks <folder>} runs the rest. Prints "ok &lt;n&gt;"
 */
public final class ReportJvmTest {
    private static int n;

    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); n++; }
    static void same(Object want, Object got) { check(String.valueOf(want).equals(String.valueOf(got)), "wanted " + want + ", got " + got); }

    public static void main(String[] a) throws Exception {
        if (a[0].equals("pack")) {
            Report r = new Report();
            r.app = "2.0.774"; r.build = "Alpine test 2.0.774"; r.titleId = "0400486024DEC000"; r.game = "Pok\u00e9mon \uD83D\uDE00 \"x\\y\""; r.what = "picture"; r.note = "mist\nat the gate, mail me@example.com\u0001"; r.from = "Name";
            r.model = "AYN Thor"; r.chip = "SM8550"; r.driver = "Turnip"; r.android = 33; r.ramGb = 16; r.playedS = 1050; r.digest = "== log digest\n[x]"; r.log = new File(a[1]);
            r.hide.addAll(List.of("Zelma", "/storage/emulated/0/My stuff/Games"));
            if (a.length > 3) r.pictures.add(new File(a[3]));
            Report.Packed p = r.pack();
            Files.write(new File(a[2]).toPath(), p.body);
            same(p.number, r.pack().number);   // the same report has the same number
            r.note = "another";
            check(!p.number.equals(r.pack().number), "another note, another number");
            System.out.println(p.number);
            return;
        }
        List<String> hide = List.of("Zelma", "/storage/emulated/0/My stuff/Games");
        same("(folder)/A game.nup", Report.scrub("/storage/emulated/0/My stuff/Games/A game.nup", hide));
        same("DM_USERS=ab:(name)", Report.scrub("DM_USERS=ab:Zelma", hide));
        same("/storage/(card)/ROMs/x.nup", Report.scrub("/storage/1A2B-3C4D/ROMs/x.nup", hide));
        same("to (mail) now", Report.scrub("to a.b+c@mail.example.org now", hide));
        same("pad (address) on (address)", Report.scrub("pad 0A:1b:2C:3d:4E:5f on 192.168.1.20", hide));
        same("[vk] build 27.0.0.1 at 22:48:17.123 in 10.4 ms, 1024x576", Report.scrub("[vk] build 27.0.0.1 at 22:48:17.123 in 10.4 ms, 1024x576", hide));
        check(Report.scrub("title key = 00112233445566778899aabbccddeeff", hide) == null, "a key line goes");
        File d = new File(a[1]), big = new File(d, "big.log");
        byte[] line = "0123456789012345678901234567890123456789012345678901234567890123456789\n".getBytes(StandardCharsets.UTF_8);
        try (java.io.OutputStream o = new java.io.BufferedOutputStream(new java.io.FileOutputStream(big))) { o.write("first\n".getBytes()); for (int i = 0; i < 120000; i++) o.write(line); o.write("last\n".getBytes()); }
        String t = Report.logText(big);
        check(t.startsWith("first\n") && t.endsWith("last\n") && t.contains("\n[report] ") && t.length() < Report.HEAD + Report.TAIL + 200, "a long log keeps its start and its end");

        int w = 48, h = 48;
        int[] flat = new int[w * h], dark = new int[w * h], scene = new int[w * h], fade = new int[w * h];
        java.util.Random r = new java.util.Random(7);
        for (int i = 0; i < w * h; i++) {
            flat[i] = 0xFF808080; dark[i] = r.nextInt(20) == 0 ? 0xFFFFFFFF : 0xFF000000;
            int x = i % w, y = i / w, g = y < 20 ? 0xFF6FA8DC : (x / 6 + y / 6) % 2 == 0 ? 0xFF4C8B3F : 0xFFB98A2E;
            scene[i] = g; fade[i] = 0xFF000000 | (g >> 3) & 0x1F1F1F;
        }
        same(0f, ShotScore.of(flat, w, h)); same(0f, ShotScore.of(dark, w, h)); same(0f, ShotScore.of(fade, w, h));
        check(ShotScore.of(scene, w, h) > 30, "a scene scores " + ShotScore.of(scene, w, h));

        File roms = new File(d, "ROMs/switch"), game = new File(roms, "Game [0400].nup"), media = new File(d, "ES-DE/downloaded_media/switch/covers");
        check(roms.mkdirs() && media.mkdirs() && game.createNewFile(), "folders");
        same(null, SidePicture.find(game));
        File es = new File(media, "Game [0400].png"), side = new File(roms, "Game [0400].jpg");
        Files.write(es.toPath(), new byte[] {1});
        same(es, SidePicture.find(game));
        Files.write(side.toPath(), new byte[] {1});
        same(side, SidePicture.find(game));   // the one beside the file first
        System.out.println("ok " + n);
    }
}
