// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

/** ELDEN RING's file forms (EldenFiles) on files made here: a BND4 archive with names in 16 bits, a DCX both ways, texts by their numbers, and a font of one square with a round side */
public final class EldenFilesJvmTest {
    private static void ok(boolean b, String s) { if (!b) throw new AssertionError(s); }
    private static ByteBuffer le(int n) { return ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN); }
    private static byte[] dcx(byte[] raw, byte[] in, String how) { ByteBuffer b = ByteBuffer.allocate(0x4c + in.length); b.put("DCX\0".getBytes(StandardCharsets.ISO_8859_1)); b.putInt(0x1c, raw.length).putInt(0x20, in.length); b.position(0x28); b.put(how.getBytes(StandardCharsets.ISO_8859_1)); b.position(0x4c); b.put(in); return b.array(); }
    public static void main(String[] a) throws Exception {
        byte[] name = "a\\b.fmg\0".getBytes(StandardCharsets.UTF_16LE); ByteBuffer f = le(0x28 + 32 + 24 + 20); f.put(2, (byte) 2); f.putInt(0x0c, 2).putInt(0x10, 3).putLong(0x18, 0x48); f.putInt(0x28, 0).putInt(0x2c, 10).putInt(0x30, 11).putInt(0x38, 2).putInt(0x3c, 500).putInt(0x40, 500); f.putLong(0x48, 0x60).putLong(0x50, 0).putLong(0x58, 0x64); f.position(0x60); f.put("A\0grace\0".getBytes(StandardCharsets.UTF_16LE), 0, 12);
        java.util.Map<Integer, String> t = EldenFiles.texts(f.array()); ok(t.size() == 2 && t.get(10).equals("A") && t.get(500).equals("grac"), "texts " + t);
        int at = 0x64 + name.length; ByteBuffer b = le(at + f.capacity()); b.put("BND4".getBytes(StandardCharsets.ISO_8859_1)); b.put(0x0a, (byte) 1); b.putInt(0x0c, 1).putLong(0x20, 0x24); b.put(0x30, (byte) 1).put(0x31, (byte) 0x74); b.putLong(0x48, f.capacity()).putLong(0x50, f.capacity()).putInt(0x58, at).putInt(0x5c, 7).putInt(0x60, 0x64); b.position(0x64); b.put(name).put(f.array());
        EldenFiles.Unpack turn = (in, raw) -> { byte[] o = new byte[raw]; for (int i = 0; i < raw; i++) o[i] = in[raw - 1 - i]; return o; }; byte[] back = turn.block(b.array(), b.capacity());
        java.util.zip.Deflater z = new java.util.zip.Deflater(); z.setInput(b.array()); z.finish(); byte[] q = new byte[4096]; q = java.util.Arrays.copyOf(q, z.deflate(q));
        for (byte[] d : new byte[][] {dcx(b.array(), back, "KRAK"), dcx(b.array(), q, "DFLT"), b.array()}) { byte[] o = EldenFiles.open(d, turn); EldenFiles.Entry e = EldenFiles.entries(o).get(0); ok(e.name.equals("a/b.fmg") && java.util.Arrays.equals(EldenFiles.data(o, e), f.array()), "archive " + e.name); }
        // the font: 'A' at 0 0, right 10000, up 10000, a curve back
        StringBuilder s = new StringBuilder(); s.append("00010000"); s.append("0").append("00011").append("00001").append("00"); /* move, fill 0 */ s = new StringBuilder("00010000").append("000001").append("00001").append("00"); s.append("11").append("1101").append("0").append("0").append(bits(10000, 15)); s.append("11").append("1101").append("0").append("1").append(bits(-10000, 15)); s.append("10").append("1101").append(bits(-9000, 15)).append(bits(0, 15)).append(bits(-1000, 15)).append(bits(10000, 15)).append("000000"); while (s.length() % 8 != 0) s.append('0');
        byte[] shape = new byte[s.length() / 8]; for (int i = 0; i < s.length(); i++) if (s.charAt(i) == '1') shape[i / 8] |= 0x80 >> i % 8;
        ByteBuffer tag = le(5 + 1 + 2 + 8 + shape.length + 2 + 6 + 2); tag.putShort((short) 1).put((byte) 0x8c).put((byte) 1).put((byte) 1).put((byte) 'x').putShort((short) 1).putInt(8).putInt(8 + shape.length).put(shape).putShort((short) 'A').putShort((short) 16000).putShort((short) 4000).putShort((short) 0).putShort((short) 11000);
        ByteBuffer g = le(8 + 1 + 4 + 6 + tag.capacity()); g.put("GFX".getBytes(StandardCharsets.ISO_8859_1)).put((byte) 11).putInt(g.capacity()).put((byte) 0).put(new byte[4]).putShort((short) (75 << 6 | 63)).putInt(tag.capacity()).put(tag.array());
        java.awt.Font y = java.awt.Font.createFont(java.awt.Font.TRUETYPE_FONT, new java.io.ByteArrayInputStream(EldenFiles.letters(g.array()))).deriveFont(2048f); ok(y.canDisplay('A') && !y.canDisplay('B'), "codes");
        java.awt.geom.Rectangle2D r = y.createGlyphVector(new java.awt.font.FontRenderContext(null, true, true), "A").getOutline().getBounds2D(); ok(Math.abs(r.getWidth() - 1000) < 20 && Math.abs(r.getHeight() - 1000) < 20 && r.getMaxY() < 20, "the letter " + r);
        System.out.println("EldenFiles: ok");
    }
    private static String bits(int v, int n) { StringBuilder s = new StringBuilder(); for (int i = n - 1; i >= 0; i--) s.append(v >> i & 1); return s.toString(); }
}
