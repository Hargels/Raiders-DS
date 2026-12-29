// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.Map;

/** Splatoon Raiders' tables and archives as the companion reads them, on made-up files: no game data in here */
public final class RaidersJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static ByteBuffer le(int n) { return ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN); }
    private static byte[] words(String... s) { ByteArrayOutputStream t = new ByteArrayOutputStream(); ByteBuffer h = le(4 + 4 * (s.length + 1)); h.putInt(0xC2 | s.length << 8); for (String w : s) { h.putInt(h.capacity() + t.size()); byte[] b = (w + "\0").getBytes(StandardCharsets.UTF_8); t.write(b, 0, b.length); } h.putInt(h.capacity() + t.size()); byte[] a = t.toByteArray(); ByteBuffer o = ByteBuffer.allocate(h.capacity() + a.length + 3 & ~3); o.put(h.array()).put(a); return o.array(); }

    /** [ { "Lv": {hash("Hard"): 7}, "Name": "abc", "On": true } ] */
    private static byte[] table() {
        byte[] k = words("Lv", "Name", "On"), w = words("abc"); int keys = 16, strings = keys + k.length, list = strings + w.length, map = list + 12, lv = map + 28; ByteBuffer b = le(lv + 16);
        b.put((byte) 'Y').put((byte) 'B').putShort((short) 7).putInt(keys).putInt(strings).putInt(list).put(k).put(w); b.putInt(0xC0 | 1 << 8).putInt(0xC1).putInt(map);
        b.putInt(0xC1 | 3 << 8).putInt(0x20 << 24).putInt(lv).putInt(0xA0 << 24 | 1).putInt(0).putInt(0xD0 << 24 | 2).putInt(1); b.putInt(0x20 | 1 << 8).putInt(RaidersTable.hash("Hard")).putInt(7).putInt(0xD1); return b.array();
    }
    private static byte[] archive() {
        byte[] n = "a/b.msbt\0\0\0\0".getBytes(StandardCharsets.UTF_8); int data = 0x20 + 16 + 8 + n.length; ByteBuffer b = le(data + 3); b.putInt(0x43524153).putShort((short) 20).putShort((short) 0xFEFF).putInt(b.capacity()).putInt(data).putInt(0x100); b.putInt(0x54414653).putShort((short) 12).putShort((short) 1).putInt(0x65);
        b.putInt(0).putInt(1 << 24).putInt(0).putInt(3); b.putInt(0x544E4653).putInt(8).put(n).put(new byte[] {1, 2, 3}); return b.array();
    }

    public static void main(String[] a) throws Exception {
        check(RaidersTable.hash("Invalid") == 2117934662, "the hash of a name"); check(RaidersTable.hash("None") == (int) 3069107721L, "the hash of a name of one word"); check(RaidersTable.hash("") == 0, "the hash of nothing");
        Object o = RaidersTable.of(table()); check(o instanceof List && ((List<?>) o).size() == 1, "a list"); Map<?, ?> m = (Map<?, ?>) ((List<?>) o).get(0); check("abc".equals(m.get("Name")) && Boolean.TRUE.equals(m.get("On")), "a map's values: " + m); check(Integer.valueOf(7).equals(((Map<?, ?>) m.get("Lv")).get(RaidersTable.hash("Hard"))), "a map by hash");
        byte[] cut = java.util.Arrays.copyOf(table(), 60); try { RaidersTable.of(cut); check(false, "a table cut short was read"); } catch (IOException e) { /* right */ }
        Map<String, byte[]> f = RaidersTable.files(archive()); check(f.size() == 1 && java.util.Arrays.equals(f.get("a/b.msbt"), new byte[] {1, 2, 3}), "an archive's file: " + f.keySet()); check(RaidersTable.files(archive(), "other").isEmpty(), "only the wanted files");
        check(RaidersWords.folder("nl").equals("EUnl") && RaidersWords.folder(null).equals("USen") && RaidersWords.folder("ja").equals("JPja"), "the texts' folder"); progress(); System.out.println("ok");
    }

    /** The player's progress as the host writes it, against words filled in by hand */
    private static void progress() throws Exception {
        RaidersWords w = new RaidersWords(); for (String id : new String[] {"ph0_04", "ph1_a", "ph2_a"}) { RaidersWords.Place p = new RaidersWords.Place(); p.id = id; p.part = id.charAt(2) - '0'; w.places.put(id, p); }
        w.relics.put("Quick", new RaidersWords.Relic()); w.scrolls.put("Scrap_1", "a"); w.scrolls.put("Scrap_2", "b"); w.challenges.put(201, "C_x"); w.materials.put("Tower_00", "t"); w.materials.put("Tower_01", "t");
        RaidersWords.Build b = new RaidersWords.Build(); b.id = "room_Shop"; b.kind = RaidersWords.ROOM; b.shards = 50; RaidersWords.Need n = new RaidersWords.Need(); n.key = "Tower_00"; n.many = 3; b.needs.add(n); w.builds.put(b.id, b); RaidersWords.Build c = new RaidersWords.Build(); c.id = "ship_2"; c.kind = RaidersWords.SHIP; c.ship = 1; w.builds.put(c.id, c);
        ByteBuffer d = le(256); d.putInt(0x314C5053).putInt(9).putInt(60).putInt(1).putInt(2).putInt(RaidersTable.hash("ph1_a")).putInt(0); d.putInt(3).putInt(RaidersTable.hash("ph0_04")).put(new byte[] {3, 2, 0, 1}).putInt(RaidersTable.hash("ph2_a")).put(new byte[] {0, 0, 0, 1}).putInt(5).put(new byte[4]);
        d.putInt(1).putInt(RaidersTable.hash("Quick")).putInt(1); d.putInt(2).putInt(RaidersTable.hash("Scrap_1")).putInt(1).putInt(RaidersTable.hash("Scrap_2")).putInt(0); d.putInt(1).putInt(201).putInt(1); d.putInt(1).putInt(RaidersTable.hash("Tower")).putInt(1).putInt(4); d.putInt(1).putInt(RaidersTable.hash("Shop")); d.putInt(0); int len = d.position();
        ByteBuffer x = ByteBuffer.allocateDirect(256); x.put(d.array(), 0, len); RaidersState s = RaidersState.of(x, len, w);
        check(s.done.toString().equals("[Scrap_1, build_room_Shop, build_ship_2, map_C_x, ph0_04, relic_Quick]"), "what is done: " + s.done); check(s.reach == 1 && "ph1_a".equals(s.last) && s.harder.contains("1/ph0_04") && s.ready.contains("ph2_a"), "how far: " + s); check(s.has("Tower_01") == 4 && s.has("Tower_00") == 0 && !s.enough(b) && s.unknown == 0, "what is carried: " + s.has); check(s.same(RaidersState.of(x, len, w)), "the same again");
        try { RaidersState.of(x, len - 6, w); check(false, "progress cut short was read"); } catch (IOException e) { /* right */ }
    }
}
