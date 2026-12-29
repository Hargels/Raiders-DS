package dev.nxnative.android;

import java.io.File;
import java.io.StringReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

/** BananzaSave on the JVM (dm/tools/tests/test_android_bananza.py): the table of bananas, a save made here in the game's format, damaged ones, and which of the game's files is played */
public final class BananzaSaveJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    /** A save in the game's format: what is put in, the rest of the flags off */
    static final class Maker {
        final List<TreeMap<Integer, Object>> t = new ArrayList<>(); Maker() { for (int i = 0; i < 0x21; i++) t.add(new TreeMap<>()); }
        Maker put(int type, int hash, Object v) { t.get(type).put(hash, v); return this; }
        static byte[] bits(int n, int... on) { ByteBuffer b = ByteBuffer.allocate(4 + (n + 31) / 32 * 4).order(ByteOrder.LITTLE_ENDIAN); b.putInt(0, n); for (int i : on) b.putInt(4 + 4 * (i >> 5), b.getInt(4 + 4 * (i >> 5)) | 1 << (i & 31)); return b.array(); }
        static byte[] texts(int size, String... s) { ByteBuffer b = ByteBuffer.allocate(4 + size * s.length).order(ByteOrder.LITTLE_ENDIAN); b.putInt(0, s.length); for (int i = 0; i < s.length; i++) { b.position(4 + size * i); b.put(s[i].getBytes(StandardCharsets.UTF_8)); } return b.array(); }
        static byte[] big(long v) { return ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(v).array(); }
        byte[] make() {
            int pairs = t.size() - 1, blobs = 0; for (Map<Integer, Object> m : t) { pairs += m.size(); for (Object v : m.values()) if (v instanceof byte[]) blobs += ((byte[]) v).length; }
            int at = 0x28 + 8 * pairs, o = 0x28; ByteBuffer b = ByteBuffer.allocate(at + blobs).order(ByteOrder.LITTLE_ENDIAN); b.putInt(0, 0x01020304); b.putInt(4, 1); b.putInt(8, at);
            for (int i = 0; i < t.size(); i++) {
                if (i > 0) { b.putInt(o + 4, i); o += 8; }
                for (Map.Entry<Integer, Object> e : t.get(i).entrySet()) { b.putInt(o, e.getKey()); if (e.getValue() instanceof byte[]) { byte[] v = (byte[]) e.getValue(); b.putInt(o + 4, at); b.position(at); b.put(v); at += v.length; } else b.putInt(o + 4, (Integer) e.getValue()); o += 8; }
            }
            return b.array();
        }
    }
    static Maker progress(BananzaSave.World w, int... have) {
        Maker m = new Maker(); for (BananzaSave.Gem g : w.gems) { if (g.chip < 0) m.put(0, g.flag, 0); if (g.hint != 0) m.put(0, g.hint, 0); } List<Integer> chips = new ArrayList<>();
        for (int i : have) { BananzaSave.Gem g = w.gems.get(i); if (g.chip >= 0) chips.add(g.chip); else m.put(0, g.flag, 1); }
        return m.put(1, BananzaSave.CHIP_BANANAS, Maker.bits(21, chips.stream().mapToInt(i -> i).toArray())).put(2, BananzaSave.COUNT, have.length);
    }
    static Maker select(int slot, String... layers) { return new Maker().put(2, BananzaSave.SLOT, slot).put(0x0f, BananzaSave.HERE, Maker.texts(32, layers)).put(0x11, BananzaSave.PLACE, Maker.texts(64, layers)); }

    private static void hints(BananzaSave.World w) {
        // the hints and the radar: every banana says how it is got, all but the rehearsals' and the shops' where; left is left
        int placed = 0; for (BananzaSave.Gem g : w.gems) { check(!g.kind.isEmpty() && !BananzaHint.how(g).isEmpty(), "a hint: " + g.name); boolean none = g.room.equals("trial") || g.kind.equals("shop"); check((BananzaHint.place(g) == null) == none, "a place: " + g.name); check(g.room.isEmpty() || g.at != null && !g.stage.isEmpty(), "a room"); if (!BananzaHint.where(w, g).isEmpty()) placed++; }
        check(placed > 650, "said to be near a place: " + placed); boolean[] got = new boolean[777]; int[] p = null; int gi = 0; for (int i = 0; i < 777; i++) if (w.gems.get(i).layer == 6 && w.gems.get(i).kind.equals("cranky")) { gi = i; p = w.gems.get(i).at; }
        java.util.Set<Integer> none = new java.util.HashSet<>(); float[] me = {p[0] - 40, p[1] - 30, p[2] + 20, 0, 0, -1};   // it lies 20 ahead, 40 to the right, 30 up
        List<BananzaHint.Blip> l = BananzaHint.here(w, got, "IceLevelStage", false, none); BananzaHint.turn(l, me); BananzaHint.Blip q = null; for (BananzaHint.Blip o : l) if (o.gem == gi) q = o;
        check(q != null && Math.abs(q.ahead - 20) < .1 && Math.abs(q.right - 40) < .1 && Math.abs(q.up - 30) < .1 && BananzaHint.high(q).equals("30 m above you"), "the way to it"); for (int i = 1; i < l.size(); i++) check(l.get(i - 1).far() <= l.get(i).far(), "nearest first");
        BananzaHint.turn(q, new float[] {p[0], p[1], p[2] + 50, -1, 0, 0}); check(q.right > 49 && BananzaHint.high(q).isEmpty(), "looking west, north is right"); int doors = 0; for (BananzaHint.Blip o : l) if (o.door && o.rest > 0) doors++; check(doors == 5, "a blip a room: " + doors);
        int late = 0; for (BananzaSave.Gem g : w.gems) if (g.late) late++; check(late == 105, "after the story: " + late); int n0 = BananzaHint.here(w, got, "UnderLevelStage", false, none).size(), n1 = BananzaHint.here(w, got, "UnderLevelStage", true, none).size(); check(n1 > n0, "more after it");
        l = BananzaHint.here(w, got, "IceLeadingStage", false, none); check(l.size() == 3 && !l.get(0).door, "a room's own"); got[l.get(0).gem] = true; check(BananzaHint.here(w, got, "IceLeadingStage", false, none).size() == 2, "a found one is gone");
        String bat = "VersusDebrischanAStage|IceLevelStage|";   // a battle's door, in and out (the device's log, 2026-12-23)
        check(BananzaHint.stage(w, bat + "1|3", new float[] {-5, 287, -274, 0, 0, 1}, null, null).equals("VersusDebrischanAStage"), "opened for it"); check(BananzaHint.stage(w, bat + "0|4", new float[] {42.8f, 247.5f, -271.3f, 0, 0, 1}, null, null).equals("IceLevelStage"), "out again");
        check(BananzaHint.stage(w, bat + "0|5", new float[] {1000, 5, 20, 0, 0, 1}, null, null).equals("VersusDebrischanAStage"), "once more"); check(BananzaHint.stage(w, "", new float[6], null, null).isEmpty(), "no camera"); check(BananzaHint.stage(w, "IceLevelStage|IceLevelStage|0|1", new float[6], null, null).equals("IceLevelStage"), "the layer");
        String dig = "BonusDigAStage|LakeLevelStage|"; float[] lf = {-248.9f, -1.9f, -162}, bg = {12, 8, -18}, bk = {-247.1f, -2.9f, -162.4f};   // a bonus room, without a banana (the device's log, 2026-12-23)
        check(BananzaHint.stage(w, dig + "1|3", bg, lf, null).equals("BonusDigAStage"), "a bonus room"); check(BananzaHint.stage(w, dig + "0|4", bk, lf, bg).equals("LakeLevelStage"), "out of it"); check(BananzaHint.stage(w, dig + "0|4", new float[] {10, 8, -20}, lf, bg).equals("BonusDigAStage"), "that room again");
        check(BananzaHint.stage(w, dig + "1|4", bk, lf, bg).equals("LakeLevelStage"), "out, a passage loaded"); check(BananzaHint.stage(w, "VersusMimichiAStage|LakeLevelStage|1|5", bk, lf, bg).equals("VersusMimichiAStage"), "into a battle");
        check(BananzaHint.stage(w, dig + "0|4", bk, null, null).equals("LakeLevelStage"), "not seen going in"); check(!BananzaHint.holds(w, "BonusDigAStage") && BananzaHint.holds(w, "LakeLevelStage") && BananzaHint.holds(w, "VersusDebrischanAStage"), "rooms without one");
        int wrong = 0, all = 0; for (BananzaSave.Gem g : w.gems) if (!g.room.isEmpty() && g.door != null) { String lay = w.layers.get(g.layer).id + "LevelStage", c = g.stage + "|" + lay + "|";
            all++; float[] d = {g.door[0] + 6, g.door[1] + 2, g.door[2] - 8, 0, 0, 1}; if (!BananzaHint.stage(w, c + "0|2", d, null, null).equals(lay)) { wrong++; System.err.println("out: " + g.name + " " + c); } if (!BananzaHint.stage(w, c + "1|1", d, null, null).equals(g.stage)) { wrong++; System.err.println("in: " + g.name); }
            if (g.at != null) { d = new float[] {g.at[0] + 9, g.at[1] + 2, g.at[2] - 9, 0, 0, 1}; if (!BananzaHint.stage(w, c + "0|2", d, null, null).equals(g.stage)) { wrong++; System.err.println("again: " + g.name + " " + c); } } }
        check(wrong == 0 && all > 200, "every room's door: " + wrong + " of " + all);
        none.add(l.get(1).gem); check(BananzaHint.here(w, got, "IceLeadingStage", false, none).size() == 1, "a skipped one too"); check(BananzaHint.here(w, got, "Nowhere", false, none).isEmpty(), "no stage"); check(!BananzaHint.after(w, got), "not over");
    }
    public static void main(String[] a) throws Exception {
        BananzaSave.World w = BananzaSave.world(new StringReader(new String(Files.readAllBytes(new File(a[0]).toPath()), StandardCharsets.UTF_8)));
        check(w.gems.size() == 777 && w.layers.size() == 18 && w.fossils.size() == 696 && w.discs.size() == 118, "how many there are");
        java.util.Set<String> all = new java.util.HashSet<>(); int chips = 0; for (BananzaSave.Gem g : w.gems) { check(all.add(g.chip + ":" + g.flag), "a flag of its own: " + g.name); if (g.chip >= 0) chips++; } check(chips == 14, "chip exchanges");
        check(w.layers.get(w.layer("Lake")).gems.size() == 56 && w.layers.get(w.layer("Freezer Layer")).gems.size() == 87 && w.layers.get(w.layer("Wild")).floors == 3, "a layer's");
        check(w.layer("World/LakeHomeStage") == 2 && w.layer("") == -1 && w.layer("Nowhere") == -1, "a layer by name");
        int x = -1; for (int i = 0; i < 777; i++) if (w.gems.get(i).chip == 2) x = i;
        BananzaSave s = BananzaSave.read(progress(w, 0, 5, x).put(2, BananzaSave.CHIPS, 83).put(0x16, BananzaSave.GOLD, Maker.big(2065330)).put(1, BananzaSave.DISCS, Maker.bits(118, 49, 117)).make());
        check(s != null && s.progress() && !s.select(), "a progress"); int n = 0; for (BananzaSave.Gem g : w.gems) if (s.got(g)) n++; check(n == 3 && s.got(w.gems.get(x)) && s.got(w.gems.get(5)) && !s.got(w.gems.get(1)), "the bananas");
        check(s.number(BananzaSave.CHIPS) == 83 && s.number(BananzaSave.SKILL) == -1 && s.big(BananzaSave.GOLD) == 2065330 && s.bit(BananzaSave.DISCS, 117) && !s.bit(BananzaSave.DISCS, 118) && !s.bit(BananzaSave.DISCS, -1), "numbers");
        byte[] d = progress(w, 0).make(); check(BananzaSave.read(new byte[0]) == null && BananzaSave.read(new byte[100]) == null && BananzaSave.read(java.util.Arrays.copyOf(d, 900)) == null, "damaged");
        byte[] cut = java.util.Arrays.copyOf(d, d.length - 4); BananzaSave c = BananzaSave.read(cut); check(c == null || !c.bit(BananzaSave.CHIP_BANANAS, 1), "cut in its lists");
        hints(w);
        // the game's folder: two files and the file select, the later written one played
        File dir = Files.createTempDirectory("dkb").toFile();
        try {
            File one = new File(dir, "File0/progress.sav"), two = new File(dir, "File1/progress.sav"), sel = new File(dir, "caption.sav"); one.getParentFile().mkdirs(); two.getParentFile().mkdirs();
            check(BananzaSave.find(dir, w).now == null, "no save yet"); Files.write(one.toPath(), progress(w, 0, 1, 2, 3).make()); Files.write(two.toPath(), progress(w, 0).make()); one.setLastModified(5000000); two.setLastModified(9000000);
            BananzaSave.Found f = BananzaSave.find(dir, w); check(f.file.equals("File1/progress.sav") && f.layer == -1 && f.now.got(w.gems.get(0)) && !f.now.got(w.gems.get(1)), "the later one");
            Files.write(sel.toPath(), select(0, "Lake", "Ice").make()); f = BananzaSave.find(dir, w); check(f.layer == w.layer("Ice"), "its layer");
            long st = BananzaSave.stamp(dir); check(st == BananzaSave.stamp(dir), "the same stamp"); one.setLastModified(12000000); check(st != BananzaSave.stamp(dir), "another stamp"); f = BananzaSave.find(dir, w); check(f.file.equals("File0/progress.sav") && f.layer == w.layer("Lake"), "the other file");
            check(BananzaSave.slot("a3/b/progress.sav") == 3 && BananzaSave.slot("progress.sav") == -1 && BananzaSave.slot("slot_05/x.sav") == 5, "slots");
        } finally { for (File q : new File[] {new File(dir, "File0/progress.sav"), new File(dir, "File1/progress.sav"), new File(dir, "caption.sav"), new File(dir, "File0"), new File(dir, "File1"), dir}) q.delete(); }
        if (a.length > 1) { s = BananzaSave.read(Files.readAllBytes(new File(a[1]).toPath())); n = 0; for (BananzaSave.Gem g : w.gems) { if (s.got(g)) n++; check(g.chip >= 0 || s.has(0, g.flag), "in the save: " + g.name); check(g.hint == 0 || s.has(0, g.hint), "mark in the save: " + g.name); }
            for (List<BananzaSave.Flag> l : java.util.Arrays.asList(w.fossils, w.checkpoints, w.getaways)) for (BananzaSave.Flag f : l) check(s.has(0, f.flag), "in the save: " + f.name); System.err.println(n + " bananas, chips " + s.number(BananzaSave.CHIPS) + ", gold " + s.big(BananzaSave.GOLD)); }
        System.out.println("ok");
    }
}
