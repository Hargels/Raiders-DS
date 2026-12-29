// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;

/**
 * What Pokemon Pokopia's own files say, for its companion: the names of items, Pokemon, habitats and areas in the language the game is played in, which Pokemon a Pokedex place is and what a
 * recipe makes. Read while the game runs, from the copy it runs from; none of it is in the app. The archive's layout and which entry is which are from PokoHex by berichan
 * (github.com/berichan/PokoHex, GPL-3.0) as Recompia extends it for 3.0.0 (launcher/pokohex/launcher.patch): GameArchive, GameItemDumper, GameCatalogueDumper, GameNameDumper.
 */
final class PokopiaFiles {
    /** A piece of one of the game's files: the bytes read, below 0 when there is none; out null: the file's size */
    interface Source { long read(String path, long off, byte[] out); }

    static final int ITEMS = 6000, CHARAS = 1050, DEX = 1024, HABITATS = 512, RECIPES = 1500, DISHES = 101, AREAS = 32, FIRST = 4;   // FIRST: Pokemon n has the name table's place n - 4
    /** {entries in the index, items, item names, Pokedex rows, residents, recipes, dishes, Pokemon names, area names, habitat names, item row size, items, item names' count, species names} */
    private static final int[] V3 = {12897, 1097, 4914, 1186, 519, 551, 548, 2439, 5364, 4797, 56, 6000, 4000, 5211}, V2 = {12298, 983, 4645, 1066, 469, 493, 490, 2260, 5086, 4537, 68, 4600, 3001, 4933};

    final String[] item = blank(ITEMS), chara = blank(CHARAS), habitat = blank(HABITATS), area = blank(AREAS);
    final int[] model = new int[ITEMS];
    final int[] who = new int[DEX], place = new int[CHARAS], makes = new int[RECIPES], dish = new int[DISHES];   // a Pokedex place's Pokemon, a Pokemon's place, a recipe's item, a dish's item; 0 none
    /** The Pokedex: a place's number as the game prints it, the list it is in (MAIN, EVENT, BASIN, 4: none the game shows yet) and the first of the places with the same number (a Pokemon's forms) */
    static final int MAIN = 1, EVENT = 2, BASIN = 3; final int[] number = new int[DEX], kind = new int[DEX], first = new int[DEX]; final int[][] forms = new int[DEX][];
    /** A habitat: its place in the game's list, 0 when it has no number there; the list it is in; the game's own words about it */
    final int[] order = new int[HABITATS], sort = new int[HABITATS]; final String[] says = blank(HABITATS);
    /** Who comes to which habitat: the Pokedex place, the habitat, how often (the game's weight) */
    final java.util.List<int[]> comes = new java.util.ArrayList<>(); String lacks = "";
    private final String[] species = blank(DEX);
    final int language;

    private final Source from; private final byte[] index; private final int[] v;

    PokopiaFiles(Source from, int language) throws IOException {
        this.from = from; this.language = language < 0 || language > 8 ? 1 : language;
        long n = from.read("LI_C0_R.IDX", 0, null); if (n <= 0 || n % 32 != 0 || n > 1 << 22) throw new IOException("the archive's index: " + n);
        index = new byte[(int) n]; if (from.read("LI_C0_R.IDX", 0, index) != n) throw new IOException("the archive's index was cut short");
        v = n / 32 == V3[0] ? V3 : n / 32 == V2[0] ? V2 : null; if (v == null) throw new IOException("an archive of " + n / 32 + " files, not a version known here");
        int l = this.language; ByteBuffer t = table(v[1], v[11], 3, v[10], 0); String[] names = names(v[2] + l, v[12], 32);
        for (int i = 1; i < v[11]; i++) { int k = u16(t, 64 + i * v[10] + 34); if (k > 0 && k < names.length) item[i] = names[k]; if (v[10] == 56) model[i] = u16(t, 64 + i * v[10] + 26); }
        String[] p = names(v[7] + l, 1024, 8); System.arraycopy(p, 0, chara, FIRST, 1024);
        System.arraycopy(names(v[8] + l, 32, 8), 0, area, 0, 32); System.arraycopy(names(v[9] + l, 501, 12), 0, habitat, 0, 501);
        t = table(v[3], 1024, 3, 104, 0); int[] at = new int[1024]; String[] kindOf = names(v[13] + l, 1024, 8);
        for (int i = 0; i < 1024; i++) {
            int o = 64 + i * 104, k = u16(t, o + 40); if (k > 0 && k < 1000) { at[i] = k; species[k] = kindOf[i]; number[k] = k; kind[k] = MAIN; first[k] = k; }
        }
        t = table(v[4], 1024, 3, 48, 0);
        for (int i = 0; i < 1024; i++) { int row = u16(t, 64 + i * 48 + 18); int k = row < 1024 ? at[row] : 0; if (k > 0) { place[i + FIRST] = k; if (who[k] == 0) who[k] = i + FIRST; } }
        t = table(v[5], RECIPES, 0, 44, 0); for (int i = 1; i < RECIPES; i++) makes[i] = known(u16(t, 64 + i * 44 + 18));
        t = table(v[6], DISHES, 0, 20, 4); for (int i = 1; i < DISHES; i++) dish[i] = known(u16(t, 64 + i * 20));
        try { more(l); } catch (IOException | RuntimeException e) { lacks = String.valueOf(e.getMessage()); }   // the lists do without
        for (int k = 1; k < DEX; k++) { if (first[k] == 0) first[k] = k; int[] f = forms[first[k]]; f = f == null ? new int[1] : Arrays.copyOf(f, f.length + 1); f[f.length - 1] = k; forms[first[k]] = f; }
    }
    /** What 3.0.0's tables say beside: told by their size and head, so another version's are found if they are the same */
    private void more(int l) throws IOException {
        ByteBuffer t = find(1000, 2, 8); int[] form = new int[DEX]; java.util.Map<Integer, Integer> one = new java.util.HashMap<>();
        for (int k = 1; k < 1000; k++) { number[k] = u16(t, 64 + k * 8); int f = u16(t, 64 + k * 8 + 4); kind[k] = f >> 8; form[k] = f & 255; }
        for (int k = 1; k < 1000; k++) if (!species[k].isEmpty() && number[k] > 0) { int g = kind[k] << 16 | number[k]; Integer o = one.get(g); if (o == null || form[k] < form[o]) one.put(g, k); }
        for (int k = 1; k < 1000; k++) { Integer o = one.get(kind[k] << 16 | number[k]); first[k] = o == null || species[k].isEmpty() || number[k] == 0 ? k : o; }
        t = find(2048, 3, 40); for (int i = 0; i < 2048; i++) { int o = 64 + i * 40, c = u16(t, o + 4) + FIRST, h = u16(t, o + 10), n = u16(t, o + 28); if (h > 0 && h < 501 && c > FIRST && c < CHARAS && place[c] > 0 && n > 0) comes.add(new int[] {place[c], h, n}); }
        t = find(501, 3, 8, x -> u16(x, 64 + 3 * 8) == 1 && u16(x, 64 + 3 * 8 + 2) == 1); for (int h = 1; h < 501; h++) { int o = 64 + h * 8, n = u16(t, o + 2); sort[h] = u16(t, o + 6) >> 8; order[h] = n == 0xffff || sort[h] < MAIN || sort[h] > BASIN ? 0 : u16(t, o); }
        String[] w = names(v[9] + 9 + l, 501, 8); System.arraycopy(w, 0, says, 0, 501);
    }
    /** The archive's index in bytes: another for each version of the game */
    int size() { return index.length; }
    private ByteBuffer find(int count, int version, int row) throws IOException { return find(count, version, row, x -> true); }
    private ByteBuffer find(int count, int version, int row, java.util.function.Predicate<ByteBuffer> like) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(index).order(ByteOrder.LITTLE_ENDIAN); int size = 64 + count * row;
        for (int i = 0; i < 1700 && i * 32 < index.length; i++) if (x.getLong(i * 32 + 8) == size) { ByteBuffer t = ByteBuffer.wrap(entry(i)).order(ByteOrder.LITTLE_ENDIAN); if (t.getInt(0) == count && t.getInt(4) == version && like.test(t)) return t; }
        throw new IOException("no table of " + count + " rows of " + row);
    }
    /** How often a Pokemon comes, of the game's weights (10,000 to 1) */
    static String often(int weight) { return weight >= 300 ? "Common" : weight > 1 ? "Rare" : "Very rare"; }
    private int known(int i) { return i < ITEMS && !item[i].isEmpty() ? i : 0; }
    private static String[] blank(int n) { String[] s = new String[n]; Arrays.fill(s, ""); return s; }
    private static int u16(ByteBuffer b, int at) { return b.getShort(at) & 0xffff; }

    /** Entry i of the archive: stored as it is, or in blocks of zlib */
    byte[] entry(int i) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(index).order(ByteOrder.LITTLE_ENDIAN); long off = x.getLong(i * 32), raw = x.getLong(i * 32 + 8), packed = x.getLong(i * 32 + 16), how = x.getLong(i * 32 + 24), n = how == 0 ? raw : packed;
        if (how < 0 || how > 1 || raw <= 0 || raw > 1 << 26 || n <= 0 || n > 1 << 26 || off < 0) throw new IOException("the archive's entry " + i);
        byte[] b = new byte[(int) n]; if (from.read("LD_C0_R.BIN", off, b) != n) throw new IOException("the archive's entry " + i + " was cut short");
        return how == 0 ? b : unpack(b, (int) raw);
    }
    static byte[] unpack(byte[] b, int raw) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 12) throw new IOException("a block's head");
        int block = x.getInt(0), count = x.getInt(4); if (block <= 0 || x.getInt(8) != raw || count != (int) ((raw + (long) block - 1) / block) || 12L + count * 4L > b.length) throw new IOException("a block's head");
        byte[] out = new byte[raw]; int at = 12 + count * 4 + 127 & ~127, done = 0;
        for (int i = 0; i < count; i++) {
            int n = x.getInt(12 + i * 4), want = Math.min(block, raw - done); if (n <= 0 || n > b.length - at) throw new IOException("block " + i);
            if (n == want) System.arraycopy(b, at, out, done, want); else if (n <= 4 || inflate(b, at + 4, n - 4, out, done, want) != want) throw new IOException("block " + i);
            done += want; at = at + n + 127 & ~127;
        }
        return out;
    }
    static int inflate(byte[] in, int at, int n, byte[] out, int to, int want) throws IOException {
        Inflater z = new Inflater(); z.setInput(in, at, n); int got = 0;
        try { while (got < want && !z.finished()) { int k = z.inflate(out, to + got, want - got); if (k == 0 && (z.needsInput() || z.needsDictionary())) break; got += k; } }
        catch (DataFormatException e) { throw new IOException("zlib: " + e.getMessage()); } finally { z.end(); }
        return got;
    }
    private ByteBuffer table(int i, int count, int version, int row, int tail) throws IOException {
        byte[] b = entry(i); ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);
        if (b.length != 64 + count * row + tail || x.getInt(0) != count || x.getInt(4) != version) throw new IOException("table " + i + ": " + b.length + " bytes");
        return x;
    }
    /** A list of words: for each a field of its own, with how far on from there the word is */
    private String[] names(int i, int count, int row) throws IOException {
        byte[] b = entry(i); ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 64 + count * row || x.getInt(0) != count || x.getInt(4) != 2) throw new IOException("names " + i);
        String[] s = new String[count];
        for (int k = 0; k < count; k++) {
            int f = 64 + k * row; long at = f + (x.getInt(f) & 0xffffffffL); if (at < 64 + (long) count * row || at >= b.length) throw new IOException("name " + k + " of " + i);
            int e = (int) at; while (e < b.length && b[e] != 0) e++; s[k] = plain(new String(b, (int) at, e - (int) at, StandardCharsets.UTF_8));
        }
        return s;
    }
    /** A name without the game's marks: "<word:how it is read>" is the word, any other mark is nothing. The first letter large, as the names of things are small in the files */
    static String plain(String s) {
        if (s.indexOf('<') >= 0) s = s.replaceAll("<br>", " ").replaceAll("<([^:<>]*):[^<>]*>", "$1").replaceAll("<[^<>]*>", "");
        s = s.replaceAll("\\s+", " ").trim(); if (s.isEmpty()) return s;
        int c = s.codePointAt(0), u = Character.toUpperCase(c); return c == u ? s : new StringBuilder().appendCodePoint(u).append(s, Character.charCount(c), s.length()).toString();
    }
    /** What a Pokedex place is called */
    String dex(int k) { return !species[k].isEmpty() ? species[k] : who[k] > 0 ? chara[who[k]] : ""; }
}
