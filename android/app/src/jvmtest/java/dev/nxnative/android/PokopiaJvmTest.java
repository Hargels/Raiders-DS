package dev.nxnative.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.StringReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.function.IntFunction;
import java.util.zip.Deflater;

/** Pokopia's companion without its screen (dm/tools/tests/test_android_pokopia.py): an archive and an asset store made here in the game's format, with invented names, and the running game's picture */
public final class PokopiaJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    static ByteBuffer le(int n) { return ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN); }
    static byte[] deflate(byte[] b, int at, int n) { Deflater z = new Deflater(); z.setInput(b, at, n); z.finish(); byte[] o = new byte[n + 100]; int k = z.deflate(o); z.end(); return Arrays.copyOf(o, k); }

    /** The game's files */
    static final class Disc implements PokopiaFiles.Source {
        final Map<String, byte[]> file = new HashMap<>(); private final ByteArrayOutputStream data = new ByteArrayOutputStream(), store = new ByteArrayOutputStream(), rdb = new ByteArrayOutputStream(); final ByteBuffer index; int assets;
        Disc(int entries) { index = le(entries * 32); }
        @Override public long read(String p, long off, byte[] out) { byte[] f = file.get(p); if (f == null) return -1; if (out == null) return f.length; int n = (int) Math.max(0, Math.min(out.length, f.length - off)); System.arraycopy(f, (int) off, out, 0, n); return n; }
        Disc put(int i, byte[] b, boolean pack) {
            byte[] w = b; if (pack) { int block = 0x10000, n = (b.length + block - 1) / block; ByteArrayOutputStream o = new ByteArrayOutputStream(); ByteBuffer h = le(12 + n * 4 + 127 & ~127); h.putInt(0, block); h.putInt(4, n); h.putInt(8, b.length); o.writeBytes(h.array()); for (int k = 0; k < n; k++) { int len = Math.min(block, b.length - k * block); byte[] z = deflate(b, k * block, len); boolean raw = k == 1; byte[] s = raw ? Arrays.copyOfRange(b, k * block, k * block + len) : le(z.length + 4).putInt(z.length).put(z).array(); h.putInt(12 + k * 4, s.length); o.writeBytes(Arrays.copyOf(s, s.length + 127 & ~127)); } w = o.toByteArray(); System.arraycopy(h.array(), 0, w, 0, h.capacity()); }
            index.putLong(i * 32, data.size()); index.putLong(i * 32 + 8, b.length); index.putLong(i * 32 + 16, w.length); index.putLong(i * 32 + 24, pack ? 1 : 0); data.writeBytes(w); return this;
        }
        Disc names(int i, int count, int row, IntFunction<String> name) {
            ByteArrayOutputStream t = new ByteArrayOutputStream(); ByteBuffer b = le(64 + count * row); b.putInt(0, count); b.putInt(4, 2);
            for (int k = 0; k < count; k++) { int f = 64 + k * row; b.putInt(f, b.capacity() + t.size() - f); t.writeBytes((name.apply(k) + "\0").getBytes(StandardCharsets.UTF_8)); } byte[] w = Arrays.copyOf(b.array(), b.capacity() + t.size()); System.arraycopy(t.toByteArray(), 0, w, b.capacity(), t.size()); return put(i, w, true);
        }
        interface Row { void at(ByteBuffer b, int i, int o); }
        Disc table(int i, int count, int version, int row, int tail, Row r) { ByteBuffer b = le(64 + count * row + tail); b.putInt(0, count); b.putInt(4, version); for (int k = 0; k < count; k++) r.at(b, k, 64 + k * row); return put(i, b.array(), i % 2 == 0); }
        /** An asset: its bytes in pieces of zlib, and its line in the store's table */
        Disc asset(int id, int type, byte[] b) {
            ByteArrayOutputStream o = new ByteArrayOutputStream(); for (int at = 0; at < b.length; at += 0x4000) { byte[] z = deflate(b, at, Math.min(0x4000, b.length - at)); o.writeBytes(le(10).putShort((short) z.length).array()); o.writeBytes(z); } byte[] p = o.toByteArray(); int head = 0x38, off = store.size();
            ByteBuffer h = le(head); h.put("IDRK0000".getBytes()); h.putLong(head + p.length).putLong(p.length).putLong(b.length); store.writeBytes(h.array()); store.writeBytes(p); while (store.size() % 16 != 0) store.write(0);
            ByteBuffer t = le(0x3E); t.put("IDRK0000".getBytes()); t.putLong(0x3E).putLong(14).putLong(b.length); t.putInt(0x24, id); t.putInt(0x28, type); t.putInt(0x30 + 2, off); t.putInt(0x30 + 6, head + p.length); t.putShort(0x30 + 10, (short) 5); rdb.writeBytes(t.array()); while (rdb.size() % 4 != 0) rdb.write(0); assets++; return this;
        }
        Disc done() {
            file.put("LI_C0_R.IDX", index.array()); file.put("LD_C0_R.BIN", data.toByteArray()); String r = "motor_asset_re/KIDS_PLATFORM_OUNCE/"; ByteBuffer x = le(16); x.putShort(8, (short) 5); x.putInt(12, 0xBEEF); file.put(r + "root.rdx", x.array()); file.put(r + "MountPoint_2/0x0000beef.fdata", store.toByteArray());
            byte[] t = rdb.toByteArray(); ByteBuffer h = le(32 + t.length); h.put("_DRK0000".getBytes()); h.putInt(8, 32); h.putInt(16, assets); h.position(32); h.put(t); file.put(r + "root.rdb", h.array()); return this;
        }
    }
    interface Color { int of(int x, int y); }
    /** An uncompressed 64 x 64 texture in the console's order */
    static byte[] texture(Color c) {
        int w = 64, h = 64, across = w * 4, gobs = 4, tall = 8; ByteBuffer b = le(0x20 + 4 + 12 + 64 * 64 * 4); b.put("GT1G0600".getBytes()); b.putInt(12, 0x20); b.putInt(16, 1); b.putInt(0x20, 4); int e = 0x24; b.put(e + 1, (byte) 0x0A); b.put(e + 2, (byte) 0x66); b.putInt(e + 8, 4);
        for (int y = 0; y < h; y++) for (int x = 0; x < across; x++) { int v = c.of(x / 4, y), k = x % 4, p = k == 0 ? v >> 16 : k == 1 ? v >> 8 : k == 2 ? v : v >>> 24, in = x & 15 | (y & 1) << 4 | (y >> 1 & 1) << 5 | (x >> 4 & 1) << 6 | (y >> 2 & 1) << 7 | (x >> 5 & 1) << 8; b.put(e + 12 + (y / 8 / tall * gobs * tall + y / 8 % tall + x / 64 * tall) * 512 + in, (byte) p); } return b.array();
    }
    static byte[] sprites(String... name) { ByteBuffer b = le(4 + name.length * 104); b.putInt(0, name.length); for (int i = 0; i < name.length; i++) { int o = 4 + i * 104; byte[] n = name[i].getBytes(); for (int k = 0; k < n.length; k++) b.put(o + k, n[k]); float[] u = {0, 0, 1, 0, 0, .5f, 1, .5f}; for (int k = 0; k < 8; k++) b.putFloat(o + 68 + k * 4, u[k]); b.putInt(o + 100, 1); } return b.array(); }

    /** Version 3.0.0's lists: item k is named by names[k] and so on; Pokedex place p is table row p + 100, and Pokemon p + 20 */
    static Disc disc(int language, IntFunction<String> item, IntFunction<String> chara, IntFunction<String> habitat, IntFunction<String> area, int dex, int recipes) {
        return new Disc(12897).table(1097, 6000, 3, 56, 0, (b, i, o) -> b.putShort(o + 34, (short) (i < 4000 ? i : 0))).names(4914 + language, 4000, 32, item).names(2439 + language, 1024, 8, i -> chara.apply(i + 4)).names(5364 + language, 32, 8, area).names(5211 + language, 1024, 8, i -> i > 100 && i <= 100 + dex ? chara.apply(i - 80) : "").names(4806 + language, 501, 8, i -> habitat.apply(i).isEmpty() ? "" : "Looks like " + habitat.apply(i) + ".<br>Someone may come by.")
                .table(1180, 1000, 2, 8, 0, (b, i, o) -> { b.putShort(o, (short) (i == 5 ? 4 : i)); b.putShort(o + 2, (short) 1); b.putShort(o + 4, (short) (i <= dex - 10 || dex < 20 ? 256 + (i == 5 ? 2 : i == 4 ? 1 : 0) : i <= dex - 4 ? 768 : 512)); }).table(1076, 501, 3, 8, 0, (b, i, o) -> { b.putShort(o, (short) (i == 3 ? 1 : i + 1)); b.putShort(o + 2, (short) (i == 3 ? 1 : i % 40 == 9 ? 0xffff : i + 1)); b.putShort(o + 6, (short) 257); })
                .table(1079, 2048, 3, 40, 0, (b, i, o) -> { if (i > 0 && i <= dex * 2 && i % 23 != 0) { b.putShort(o + 4, (short) (17 + (i - 1) / 2)); b.putShort(o + 10, (short) (i * 7 % 250 + 1)); b.putShort(o + 28, (short) new int[] {1300, 500, 50, 6, 1}[i % 5]); } }).names(4797 + language, 501, 12, habitat)
                .table(1186, 1024, 3, 104, 0, (b, i, o) -> { b.putShort(o + 24, (short) i); b.putShort(o + 40, (short) (i > 100 && i <= 100 + dex ? i - 100 : 0)); }).table(519, 1024, 3, 48, 0, (b, i, o) -> b.putShort(o + 18, (short) (i >= 17 && i < 17 + dex ? i - 17 + 101 : 0)))
                .table(551, 1500, 0, 44, 0, (b, i, o) -> b.putShort(o + 18, (short) (i > 0 && i <= recipes ? i * 3 : 0))).table(548, 101, 0, 20, 4, (b, i, o) -> b.putShort(o, (short) (i == 0 ? 0 : 200 + i / 2)));
    }

    /** What the running game's reader writes (pkp_companion.c) */
    static final class Game {
        int area = 1, coins = 1234, claim = 0; double played = 3700; float[] me = {0, 1000, 0, 0, 1}; float day = 52320; final List<float[]> near = new ArrayList<>(); final int[][] bag = new int[130][2]; final byte[] dex = new byte[1024], hab = new byte[512], rec = new byte[1500], dish = new byte[101], item = new byte[6000]; final Map<Integer, float[]> far = new HashMap<>(); final Map<Integer, int[]> home = new HashMap<>(); final Map<Integer, float[]> job = new HashMap<>(); final List<int[]> boxes = new ArrayList<>();
        final List<float[]> hiding = new ArrayList<>(), spots = new ArrayList<>();   // who, habitat, which one, x y z; which one, habitat, x y z, who lives there
        int live(ByteBuffer b) { b.clear(); b.order(ByteOrder.LITTLE_ENDIAN); b.put("PKL1".getBytes()).putInt(3).put((byte) area).put((byte) 1).put((byte) 1).put((byte) 0).putFloat(day).putFloat(me[0]).putFloat(me[1]).putFloat(me[2]).putFloat(0).putFloat(me[3]).putFloat(me[4]).putInt(near.size()); for (float[] n : near) b.putShort((short) n[0]).putShort((short) 0).putFloat(n[1]).putFloat(n[2]).putFloat(n[3]); b.putInt(hiding.size()); for (float[] n : hiding) b.putShort((short) n[0]).putShort((short) n[1]).putShort((short) n[2]).putShort((short) 0).putFloat(n[3]).putFloat(n[4]).putFloat(n[5]); return b.position(); }
        int save(ByteBuffer b) {
            b.clear(); b.order(ByteOrder.LITTLE_ENDIAN); b.put("PKS1".getBytes()).putInt(17).putInt(coins).putDouble(played).put((byte) area).put((byte) 0).putShort((short) 0).putInt(claim).putInt(6000); for (int[] s : bag) b.putShort((short) s[0]).putShort((short) s[1]); b.put(dex).put(hab).put(rec).put(dish).put(item);
            for (int c = 0; c < 1050; c++) { float[] p = far.get(c), j = job.get(c); int[] h = home.getOrDefault(c, new int[2]); b.put((byte) h[0]).put((byte) h[1]).putShort((short) 0).put((byte) (p != null ? 1 : 0)).put((byte) (p != null ? 2 : 0)).putShort((short) c); for (int k = 0; k < 3; k++) b.putFloat(p == null ? k == 1 ? 100 : 96850 : p[k]); if (j == null) j = new float[6]; b.putShort((short) j[0]).put((byte) j[1]).put((byte) j[2]).put((byte) j[3]).put((byte) j[4]).putShort((short) 0).putFloat(j[5]); }
            b.putInt(boxes.size()); for (int[] x : boxes) { b.put((byte) x[0]).put((byte) 0).putShort((short) x[1]).putShort((short) x[2]).putShort((short) x[3]).putShort((short) x[4]).putShort((short) x[5]).putShort((short) ((x.length - 6) / 2)); for (int k = 6; k < x.length; k++) b.putShort((short) x[k]); }
            b.putInt(spots.size()); for (float[] n : spots) b.putShort((short) n[0]).putShort((short) n[1]).putFloat(n[2]).putFloat(n[3]).putFloat(n[4]).putShort((short) n[5]).putShort((short) 0); return b.position();
        }
        /** a box of a type, its number, cell and slots, then what it holds: item, count, ... */
        Game box(int... x) { boxes.add(x); return this; }
    }

    public static void main(String[] a) throws Exception {
        Disc d = disc(1, i -> i == 0 || i % 50 == 49 ? "" : i == 7 ? "<kind:reading> of <b>thing" : "thing " + i, i -> i < 20 ? "" : "Pal " + i, i -> i == 0 ? "" : "spot " + i, i -> i == 1 ? "First Field" : "", 60, 40);
        int red = 0xFFFF2010, glass = 0x40102030; d.asset(0x11, 1, sprites("other", "item_0007_m")).asset(0x22, 2, texture((x, y) -> y < 10 ? glass : x < 32 ? red : 0xFF000000 | x << 8 | y)).asset(0x33, 1, sprites("icon_one")).done();
        PokopiaFiles f = new PokopiaFiles(d, 1); check(f.item[7].equals("Kind of thing") && f.item[8].equals("Thing 8") && f.item[49].isEmpty() && f.item[4100].isEmpty(), "items: " + f.item[7]); check(f.chara[20].equals("Pal 20") && f.chara[1027].equals("Pal 1027") && f.area[1].equals("First Field") && f.habitat[500].equals("Spot 500"), "names");
        check(f.who[1] == 21 && f.place[21] == 1 && f.dex(60).equals("Pal 80") && f.who[61] == 0 && f.lacks.isEmpty() && f.first[5] == 4 && f.forms[4].length == 2 && f.number[5] == 4 && f.kind[55] == PokopiaFiles.BASIN && f.kind[60] == PokopiaFiles.EVENT && f.order[3] == 1 && f.order[9] == 0 && f.says[2].equals("Looks like spot 2. Someone may come by.") && f.comes.get(0)[0] == 1 && f.comes.get(0)[1] == 8 && f.comes.get(0)[2] == 500 && PokopiaFiles.often(500).equals("Common"), "the Pokedex: " + f.who[1] + " " + f.lacks); check(f.makes[2] == 6 && f.makes[41] == 0 && f.dish[2] == 201 && f.dish[3] == 201, "recipes");
        try { new PokopiaFiles(d, 4); check(false, "a language that is not there"); } catch (IOException e) { /* its entry is empty */ } try { new PokopiaFiles(new Disc(100).done(), 1); check(false, "another version"); } catch (IOException e) { /* unknown */ }

        PokopiaArt art = new PokopiaArt(d, new StringReader("# a line\ni\t7\t11\t22\nf\t3\t33\t22\ticon_one\ni\t9\t44\t55\np\t0\t0\t3\n")); check(art.hasItem(7) && !art.hasItem(8) && art.hasFace(2) && !art.hasFace(1), "pictures"); PokopiaArt.Pic p = art.item(7); check(p.w == 64 && p.h == 32 && p.px[0] == glass && p.px[10 * 64] == red && p.px[31 * 64 + 63] == (0xFF000000 | 63 << 8 | 31), "a picture: " + p.w + " x " + p.h + " " + Integer.toHexString(p.px[10 * 64])); check(art.face(2).w == 64, "a face");
        try { art.item(9); check(false, "a picture that is not in the store"); } catch (IOException e) { /* named */ }
        check(PokopiaArt.chunks(le(10 + 3).putShort((short) 3).putLong(0).put(new byte[] {1, 2, 3}).array(), 3)[2] == 3, "a stored piece"); bc7();

        ByteBuffer b = ByteBuffer.allocateDirect(1 << 18); Game g = new Game(); g.me = new float[] {1000, 500, 2000, 0, 1}; g.near.add(new float[] {21, 1000, 500, 3000}); g.near.add(new float[] {25, -1000, 1500, 2000}); g.near.add(new float[] {3, 0, 0, 1}); g.far.put(30, new float[] {1000, 500, 1000}); g.far.put(21, new float[] {9, 9, 9});
        g.bag[0] = new int[] {7, 40}; g.bag[5] = new int[] {7, 2}; g.bag[6] = new int[] {8, 1}; g.dex[1] = 3; g.dex[5] = 8; g.dex[6] = 2; g.hab[2] = 1; g.hab[3] = 3; g.rec[2] = 2; g.job.put(21, new float[] {2, 10, 9, 0, 1, 0}); g.job.put(22, new float[] {3, 5, 1, 1, 0, 90}); g.job.put(23, new float[] {3, 5, 5, 5, 1, 0}); g.home.put(40, new int[] {1, 1}); g.box(1, 4, 1034, 5, 1024, 20, 7, 5, 9, 60, 7, 6);
        PokopiaState.Live l = PokopiaState.Live.of(b, g.live(b)); PokopiaState.Save s = null; check(l.n == 3 && l.camera && l.area == 1 && l.x == 1000, "the place"); s = PokopiaState.Save.of(b, g.save(b)); check(s != null && s.coins == 1234 && s.used() == 3 && s.goals && s.home[40] == 1, "the save");
        check(s.dex(1) == 2 && s.dex(5) == 1 && s.dex(6) == 0 && s.habitat(2) == 1 && s.habitat(3) == 2 && s.recipe(2) == 2 && s.recipe(3) == 0, "the lists"); check(s.jobs.size() == 2 && s.jobs.get(0).who == 21 && s.jobs.get(0).ready() == 10 && s.jobs.get(1).ready() == 0 && s.jobs.get(1).left == 90, "the jobs: " + s.jobs.size());
        PokopiaState.Pile q = PokopiaState.piles(s).stream().filter(x -> x.item == 7).findFirst().get(); check(q.bag == 42 && q.stacks == 2 && q.boxed == 11 && q.in.size() == 1 && q.each.get(0) == 11 && q.in.get(0).at[0] == 1050 && q.in.get(0).at[1] == 500 && q.in.get(0).at[2] == 50, "an item: " + q.bag + " " + q.boxed);
        List<PokopiaState.Blip> r = PokopiaState.around(l, s, f); check(r.size() == 3 && r.stream().filter(x -> x.who == 21).allMatch(x -> x.z == 3000 && !x.fresh && x.moving) && r.stream().filter(x -> x.who == 25).allMatch(x -> x.fresh), "around: " + r.size()); PokopiaState.turn(r, l.x, l.y, l.z, l.wayX, l.wayZ, false);
        PokopiaState.Blip e = r.stream().filter(x -> x.who == 21).findFirst().get(), w = r.stream().filter(x -> x.who == 25).findFirst().get(); check(e.ahead == 10 && e.right == 0 && w.up == 10 && Math.abs(w.right - 20) < .01 && Math.abs(w.ahead) < .01, "the way: " + w.right + " " + w.ahead); check(r.get(r.size() - 1) == w, "closest first"); w.turn(l.x, l.y, l.z, l.wayX, l.wayZ, true); check(Math.abs(w.right + 20) < .01, "a camera the other way round"); g.dex[4] = 0; g.dex[5] = 3; check(PokopiaState.Save.of(b, g.save(b)).dex(4, f) == 2, "one form is enough");   // looking along +z with y up, -x is to the right
        g.hiding.add(new float[] {40, 3, 101, 1000, 500, 2500}); g.hiding.add(new float[] {21, 2, 102, 0, 0, 0}); g.spots.add(new float[] {101, 3, 1000, 500, 2500, 0}); g.spots.add(new float[] {102, 2, 5, 6, 7, 21}); l = PokopiaState.Live.of(b, g.live(b)); s = PokopiaState.Save.of(b, g.save(b)); r = PokopiaState.around(l, s, f);
        check(l.hiding.size() == 2 && l.hiding.get(0).habitat == 3 && s.spots.size() == 2 && s.spots.get(1).lives == 21 && s.spots.get(1).z == 7, "who hides"); check(r.size() == 4 && r.stream().filter(x -> x.habitat > 0).count() == 1, "the one that is out already is not hiding"); check(PokopiaState.only(r, PokopiaState.WILD).size() == 1 && PokopiaState.only(r, PokopiaState.WILD).get(0).who == 40 && PokopiaState.only(r, PokopiaState.ALL).size() == 4, "only those that hide");
        PokopiaState.Hiding hi = new PokopiaState.Hiding(); hi.who = f.who[f.comes.get(0)[0]]; hi.habitat = f.comes.get(0)[1]; check(PokopiaState.comes(hi, f), "one that comes there"); hi.habitat = 499; check(!PokopiaState.comes(hi, f), "one that does not");
        List<Integer> may = PokopiaState.could(f.comes.get(0)[1], s, f); check(!may.contains(1) && may.stream().allMatch(x -> f.first[x] == x) && !PokopiaState.could(f.comes.get(20)[1], s, f).isEmpty(), "who may still come");
        check(PokopiaState.Live.of(b, 3) == null && PokopiaState.Save.of(b, 900) == null && PokopiaState.Live.of(b, 60) == null, "cut short"); check(PokopiaState.clock(3725).equals("1h 2m") && PokopiaState.clock(61).equals("1m 1s") && PokopiaState.initial("\u00C9toile").equals("E") && PokopiaState.initial("3 rocks").equals("#") && PokopiaState.initials(Arrays.asList("b", "A", "a")).size() == 2, "words");
        System.out.println("ok");
    }
    /** One block of each BC7 mode, made at random, against what another decoder (texture2ddecoder) gives: a sum over its pixels */
    private static void bc7() {
        String[] q = {"07213a2ac1a1016bb89094b0f204046b", "365b8fa2967500480d54a67a1b1be1d7", "54b74c37e35e5efd1805eaca7a7b8279", "188acfceb84295f60f553083122fff2e", "f0314d8196670d8796306e3c20d0d4c9", "2072d000ed749d0376eafc5e288ccaee", "4051da95eeee9d6df855bb11609d1925", "804433cb5f8556c0fbe9743bdf18e7eb", "73e5913bf9a4a4b1727ed60a04cad56f", "da2b60ff35c4d0fef1a31abde4b04cc5", "149702e0bb04226819f9aa9d8a711c71", "a8d0b808039aeef4b5b634546a3a478a", "b0965f7fb670a4b127b6a51d43d118a6", "a0ebb3f392ea1af0e484525eab04f205", "40d4a127629ab3bd934c48d1f491a516", "80f2f71f304101cfb6ba8ded78320105", "8f2b007406c23d29760f508d753a7cba", "c2b2c957546ebe66b489157cee54ae26", "bc40d92f558644aa59fa8109a41e4e78", "78adaadd87fbf4d1b02f203cdc831a13", "b013bfc73d538732535564356bc97dac", "a03e01f89cbe8bcdc3f1dae4a26672a8", "c0133ac192be05f3fc6046c36a87bbe5", "800fad94654023fd2a61d1bab4422812", "adb55a1f5538648fe675f0798bdc168f", "0e75b7d31f955463eef079336aec5a57", "b4b354ecb4286a25011d37e303b32b89", "18a8db68fdadbf4aea177f5db6a85af4", "70d0897307505e808753c262cd4a6551", "6003aefea413057cf9c6f76236380544", "c0b3de0638ee88d5b80de0174689b028", "80ead4b77da44bb7beac29fe76077efb", "d38ffa7eee98b9003f8ad57df029f311", "060ae98c1dd77099b47688bf9f1ead85", "fc27d73814084f922cf6e09b73779251", "98ee758ee0f5e0faff33649fe289da1c", "10df402e01e76faba4238b2bba1c62a0", "a01c245953a66ad526b254edc2bc1655", "40a8bb5898bd08c3e97ee498e00e01ee", "80407e4e747bea3e5a1d701a0a6d2f2b", "850ace10813b52ecf45e4ed075738c2c", "aab0eac69349c06d29d8f75f6d3aee28", "b424f0aea7ff640925e607ade29e0885", "580c11e6926471a892d851f5c86ad63d", "d01c326810e1f3eaf44936fd7c04c029", "e04220f67e96eabd703d2c9783b9a603", "406817e2bb65bb584c66ac7decfd9181", "80b524602754bcaa6e02493fc388b0ef"}; int[] want = {1780177900, -2042290187, -1727495545, -329667506, -74832136, 1921520730, -1572953079, 1743404463, -720223738, 1514971306, -931552369, -305167206, -114900433, 1139808561, -483801184, 199590073, 1325571032, 1477901164, -2138214465, 544600559, 2126626682, 736490093, 884130857, -2025087071, 607492575, -1985400045, 491492128, 792042009, -519870958, -792886143, 553564410, -326847462, 1146432019, -1240980740, 567461262, 1188521276, -95618287, 1786525710, 1827654297, 1146923268, -748687040, -1481002193, 224186272, 571027105, 578724069, -15107380, -1320941011, -1419759428};
        for (int i = 0; i < q.length; i++) { byte[] k = new byte[16]; for (int j = 0; j < 16; j++) k[j] = (byte) Integer.parseInt(q[i].substring(j * 2, j * 2 + 2), 16); int[] o = new int[16]; PokopiaArt.bc7(k, o); check(Arrays.hashCode(o) == want[i], "a BC7 block of mode " + i % 8); }
    }
}
