package dev.nxnative.android;

import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;

/** FaceModel on a made-up box with a smaller one beside it (a "hand"): python3 dm/tools/tests/test_android_starfox.py */
final class FaceModelJvmTest {
    private static void check(boolean b, String what) { if (!b) throw new AssertionError(what); }
    private static int box(StringBuilder s, String name, float x, float h, int at) {
        s.append("g ").append(name).append("\nusemtl M\n");
        for (int i = 0; i < 8; i++) s.append("v ").append(x + ((i & 1) == 0 ? -h : h)).append(' ').append((i & 2) == 0 ? -h : h).append(' ').append((i & 4) == 0 ? -h : h).append('\n');
        for (String f : "1 3 4 2,5 6 8 7,1 2 6 5,3 7 8 4,1 5 7 3,2 4 8 6".split(",")) { s.append('f'); for (String v : f.split(" ")) s.append(' ').append(Integer.parseInt(v) + at).append("/1"); s.append('\n'); }
        return at + 8;
    }
    /** A head of boxes with a rig over it: told apart by place, never still, each pulled by itself */
    private static void rig() {
        StringBuilder s = new StringBuilder(), d = new StringBuilder("<COLLADA><node id=\"r\" name=\"Root\">"); int at = 0;
        float[][] box = {{0, 0, 0, 10, 14, 6}, {-4, 7, 7, 2, 1, 1}, {4, 7, 7, 2, 1, 1}, {-4, 3, 7, 1.5f, 1.5f, 1.5f}, {4, 3, 7, 1.5f, 1.5f, 1.5f}, {0, -2, 7, 3, 3, 2}, {0, -9, 7, 4, 2, 2}, {-13, 4, 0, 3, 5, 1}, {13, 4, 0, 3, 5, 1}};   // skull, brows, eyes, muzzle, jaw, ears
        for (int k = 0; k < box.length; k++) {
            s.append("g Mesh").append(k).append('\n'); d.append("<node id=\"n").append(k).append("\" name=\"N").append(k).append("\"><node name=\"Mesh").append(k).append("\"><instance_geometry url=\"#g\"/></node></node>");
            for (int i = 0; i < 8; i++) { s.append('v'); for (int c = 0; c < 3; c++) s.append(' ').append(box[k][c] + ((i >> c & 1) == 0 ? -1 : 1) * box[k][3 + c]); s.append('\n'); }
            for (String f : "1 3 4 2,5 6 8 7,1 2 6 5,3 7 8 4,1 5 7 3,2 4 8 6".split(",")) { s.append('f'); for (String v : f.split(" ")) s.append(' ').append(Integer.parseInt(v) + at); s.append('\n'); }
            at += 8;
        }
        Map<String, byte[]> f = new HashMap<>(); f.put("a/h.obj", b(s)); f.put("a/h.dae", b(d + "</node></COLLADA>"));
        FaceModel m = FaceModel.load(f, (n, z) -> null); check(m != null && m.alive(), "a rig");
        m.resize(200, 150); m.draw(); int[] was = m.pixels.clone(); boolean moved = false;
        for (int i = 0; i < 300; i++) { check(m.step(1 / 60f), "never still"); m.draw(); moved |= !java.util.Arrays.equals(was, m.pixels); } check(moved && !m.busy() && m.stretch() < .001f, "moves by itself, off no spring");
        check(m.grab(0, 100, 75), "taken"); m.drag(0, 160, 75); for (int i = 0; i < 60; i++) m.step(1 / 60f); check(m.busy() && m.stretch() > .1f, "pulled"); m.release(0);
        for (int i = 0; i < 600; i++) { m.look(i < 300, i % 200, 40); m.step(1 / 60f); m.draw(); } check(!m.busy() && m.stretch() < .01f, "back");
        f.put("a/h.dae", b("<node name=\"Mesh0\"><instance_geometry/></node></node></node>")); m = FaceModel.load(f, (n, z) -> null); check(m != null && !m.alive(), "a rig that says nothing");
    }
    private static byte[] b(CharSequence s) { return s.toString().getBytes(StandardCharsets.UTF_8); }
    public static void main(String[] a) {
        StringBuilder s = new StringBuilder("mtllib box.mtl\nvt 0 0\n"); box(s, "hand", 60, 3, box(s, "head", 0, 10, 0));
        Map<String, byte[]> f = new HashMap<>(); f.put("in/Box.obj", b(s)); f.put("in/box.mtl", b("newmtl M\nmap_Kd Skin.png\n"));
        String[] asked = {""};
        FaceModel m = FaceModel.load(f, (n, z) -> { asked[0] = n; z[0] = z[1] = 1; return new int[] {0xFF808080}; });
        check(m != null && asked[0].equals("skin.png"), "read"); check(m.triangles() > 12 && m.points() > 8, "split"); int points = m.points();
        m.resize(120, 90); m.draw();
        check(m.pixels[45 * 120 + 60] >>> 24 == 255 && m.pixels[0] == 0, "drawn"); check(m.pixels[45 * 120 + 118] == 0, "the hand stays out");
        check(!m.grab(0, 2, 2), "nothing in the corner"); check(m.grab(0, 60, 45), "taken"); m.drag(0, 90, 45);
        for (int i = 0; i < 60; i++) m.step(1 / 60f); check(m.stretch() > .1f, "pulled");
        m.release(0); int n = 0; while (m.step(1 / 60f) && n < 1000) n++; check(n > 10 && n < 600 && m.stretch() < .01f, "swings back: " + n);
        m.hold = true; m.draw(); m.grab(1, 60, 45); m.drag(1, 60, 20); m.release(1); for (int i = 0; i < 600; i++) m.step(1 / 60f); check(m.stretch() > .1f, "held");
        for (int i = 0; i < 50; i++) { m.draw(); m.grab(1, 60, 45); m.drag(1, 119, 0); m.release(1); m.step(1 / 30f); } for (int i = 0; i < 600; i++) m.step(1 / 60f); check(m.stretch() < 1, "never without end");
        m.reset(); for (int i = 0; i < 600; i++) m.step(1 / 60f); check(m.stretch() < .01f && m.points() == points, "reset");
        f.put("in/Box.obj", b("v 1 2\nf 1 2 3\n")); check(FaceModel.load(f, (x, z) -> null) == null, "damaged");
        f.put("in/Box.obj", b("v 0 0 0\nv 1 0 0\nv 0 NaN 0\nf 1 2 3\n")); check(FaceModel.load(f, (x, z) -> null) == null, "not a number");
        f.put("in/Box.obj", b("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9\n")); check(FaceModel.load(f, (x, z) -> null) == null, "a point that is not there");
        f.clear(); check(FaceModel.load(f, (x, z) -> null) == null, "nothing");
        rig();
        System.out.println("ok");
    }
}
