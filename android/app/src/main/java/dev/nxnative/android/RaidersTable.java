// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The tables of Splatoon Raiders (BYML, version 7 and up) and its archives (SARC), as plain Java values: a map, a list, a String, a Number, a Boolean or null. No Android classes:
 * RaidersJvmTest runs it.
 */
final class RaidersTable {
    private final ByteBuffer x; private final String[] keys, words; private int nodes;
    private RaidersTable(byte[] b) throws IOException {
        x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 16 || b[0] != 'Y' || b[1] != 'B') throw new IOException("no table");
        keys = strings(x.getInt(4)); words = strings(x.getInt(8));
    }
    /** The table in b; its top is a list or a map */
    static Object of(byte[] b) throws IOException {
        try { RaidersTable t = new RaidersTable(b); int root = t.x.getInt(12); return root == 0 ? null : t.node(root, 0); } catch (RuntimeException e) { throw new IOException("a broken table: " + e.getMessage()); }
    }
    private String[] strings(int o) {
        if (o == 0) return new String[0]; int n = x.getInt(o) >>> 8; if (n > x.capacity() / 4) throw new IllegalArgumentException(n + " words"); String[] s = new String[n];
        for (int i = 0; i < n; i++) { int a = o + x.getInt(o + 4 + 4 * i), e = a; while (x.get(e) != 0) e++; s[i] = new String(x.array(), a, e - a, StandardCharsets.UTF_8); } return s;
    }
    private Object node(int o, int deep) {
        if (deep > 40 || ++nodes > 4_000_000) throw new IllegalArgumentException("nested too deep"); int kind = x.get(o) & 255, n = x.getInt(o) >>> 8; if (n > x.capacity() / 4) throw new IllegalArgumentException(n + " values");
        if (kind == 0xC0) { List<Object> l = new ArrayList<>(n); int at = o + 4 + (n + 3 & ~3); for (int i = 0; i < n; i++) l.add(value(x.get(o + 4 + i) & 255, at + 4 * i, deep)); return l; }
        Map<Object, Object> m = new LinkedHashMap<>();
        if (kind == 0xC1) { for (int i = 0; i < n; i++) { int w = x.getInt(o + 4 + 8 * i); m.put(keys[w & 0xFFFFFF], value(w >>> 24, o + 8 + 8 * i, deep)); } return m; }
        if (kind == 0x20 || kind == 0x21) {   // a map whose keys are hashes of 4 or 8 bytes; the kinds of its values come after them
            int wide = kind == 0x20 ? 4 : 8, each = wide + 4, kinds = o + 4 + n * each; for (int i = 0; i < n; i++) { int q = o + 4 + i * each; m.put(wide == 4 ? (Object) x.getInt(q) : (Object) x.getLong(q), value(x.get(kinds + i) & 255, q + wide, deep)); } return m;
        }
        throw new IllegalArgumentException("a node of kind " + kind);
    }
    private Object value(int kind, int o, int deep) {
        int v = x.getInt(o);
        switch (kind) {
            case 0xA0: return words[v]; case 0xC0: case 0xC1: case 0x20: case 0x21: return node(v, deep + 1); case 0xD0: return v != 0; case 0xD1: case 0xD3: return v; case 0xD2: return Float.intBitsToFloat(v);
            case 0xD4: case 0xD5: return x.getLong(v); case 0xD6: return x.getDouble(v); case 0xFF: return null; default: throw new IllegalArgumentException("a value of kind " + kind);
        }
    }

    /** The number the game's tables give a name of its lists (MurmurHash3, 32 bits, seed 0) */
    static int hash(String s) {
        byte[] b = s.getBytes(StandardCharsets.UTF_8); int h = 0, i = 0; for (; i + 4 <= b.length; i += 4) { h ^= mix(b[i] & 255 | (b[i + 1] & 255) << 8 | (b[i + 2] & 255) << 16 | b[i + 3] << 24); h = Integer.rotateLeft(h, 13) * 5 + 0xE6546B64; }
        int k = 0; for (int j = b.length - 1; j >= i; j--) k = k << 8 | b[j] & 255; if (i < b.length) h ^= mix(k); h ^= b.length; h ^= h >>> 16; h *= 0x85EBCA6B; h ^= h >>> 13; h *= 0xC2B2AE35; return h ^ h >>> 16;
    }
    private static int mix(int k) { return Integer.rotateLeft(k * 0xCC9E2D51, 15) * 0x1B873593; }

    /** The files of an archive whose names are in want (all of them when it is empty) */
    static Map<String, byte[]> files(byte[] b, String... want) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 32 || x.getInt(0) != 0x43524153) throw new IOException("no archive"); Map<String, byte[]> m = new LinkedHashMap<>(); java.util.Set<String> w = new java.util.HashSet<>(java.util.Arrays.asList(want));
        try {
            int data = x.getInt(12), n = x.getShort(0x1A) & 0xFFFF, names = 0x20 + 16 * n + 8;
            for (int i = 0; i < n; i++) { int o = 0x20 + 16 * i, a = names + 4 * (x.getInt(o + 4) & 0xFFFFFF), e = a; while (b[e] != 0) e++; String s = new String(b, a, e - a, StandardCharsets.UTF_8); if (w.isEmpty() || w.contains(s)) m.put(s, java.util.Arrays.copyOfRange(b, data + x.getInt(o + 8), data + x.getInt(o + 12))); }
        } catch (RuntimeException e) { throw new IOException("a broken archive: " + e.getMessage()); }
        return m;
    }
}
