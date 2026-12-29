package dev.nxnative.android;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * A face to pull about, from a model file of the player's own (an .obj with its .mtl and pictures; the app has none). Points of the model hang on springs: fingers take the surface
 * near them along, and let go it swings back, or stays where it was put (hold). When the zip has the model's rig too (a .dae whose nodes name the .obj's groups), its parts are told
 * apart by where they are (eyes, brows, cheeks, ears, muzzle, jaw) and move by themselves: the eyes follow the finger or look about, it blinks, frowns, sways, chatters, and gapes
 * when pulled; and a finger takes the part it touches before what is around it. Drawn in software to an int buffer (a console-sized picture of a few thousand triangles: no GL
 * context beside the game's). Free of Android, for the JVM test. Not thread safe: one thread owns it.
 */
final class FaceModel {
    interface Images { int[] argb(String name, int[] size); }   // a picture's pixels, its width and height into size; null: none
    static final int FINGERS = 5, MAX_FACES = 60000;

    private float[] rest = new float[0], off, vel, kept, now, nrm, scr; private int n; private int[] of;   // points (of: the part of each), x y z each: at rest, moved by, speed, moved by for good; then this frame's, normals, on screen
    private int[] tri = new int[0], mat; private float[] uv = new float[0]; private int t;   // three points a triangle, its picture, a u v for each corner
    private int[][] pic; private int[] picW, picH; private boolean[] edge;   // edge: its border goes on outside it (an eye has one pupil), not the picture again
    private static final int HEAD = 0, EYE = 1, BROW = 2, CHEEK = 3, EAR = 4, MUZZLE = 5, JAW = 6;
    /** A piece of the rig: what it is, which side (-1, 0, 1), its box at rest, the point it turns about, and this frame's turn (about x, y, z), move and height */
    private static final class Piece { int role, side, count; final float[] lo = {1e9f, 1e9f, 1e9f}, hi = {-1e9f, -1e9f, -1e9f}, pin = new float[3], turn = new float[3], move = new float[3]; float tall = 1, sx, sy, gx, gy;   // sx, sy: its middle on the screen; gx, gy: an eye's look
       
        float mid(int d) { return (lo[d] + hi[d]) / 2; } }
    private Piece[] piece = new Piece[0]; private boolean rigged;
    private float size, mid;   // the model's height, and half its depth
    float yaw, pitch; boolean hold;

    private final boolean[] on = new boolean[FINGERS]; private final float[][] w = new float[FINGERS][]; private final float[] at = new float[FINGERS * 3], pull = new float[FINGERS * 3];

    int width, height; int[] pixels = new int[0]; private float[] z = new float[0]; private int[] who = new int[0];

    int points() { return n; }
    int triangles() { return t; }

    // ---------- Reading ----------
    private static String base(String p) { return p.substring(Math.max(p.lastIndexOf('/'), p.lastIndexOf('\\')) + 1).toLowerCase(Locale.ROOT); }
    private static final class Part { String name = ""; int piece; final List<int[]> faces = new ArrayList<>(); final List<String> mats = new ArrayList<>(); float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f; }

    /** From a zip's files: its .obj with the most faces. Null when there is none that can be used */
    static FaceModel load(Map<String, byte[]> files, Images images) {
        String best = null; int most = 0;
        for (Map.Entry<String, byte[]> f : files.entrySet()) {
            if (!f.getKey().toLowerCase(Locale.ROOT).endsWith(".obj")) continue;
            int c = 0; byte[] b = f.getValue(); for (int i = 0; i + 1 < b.length; i++) if (b[i] == 'f' && b[i + 1] == ' ' && (i == 0 || b[i - 1] == '\n')) c++;
            if (c > most) { most = c; best = f.getKey(); }
        }
        if (best == null || most > MAX_FACES) return null;
        try { return new FaceModel().read(files, best, images); } catch (RuntimeException e) { return null; }   // a damaged file
    }
    private FaceModel read(Map<String, byte[]> files, String obj, Images images) {
        List<float[]> v = new ArrayList<>(), vt = new ArrayList<>(); List<Part> parts = new ArrayList<>(); Part part = new Part(); parts.add(part); String m = "", lib = "";
        for (String line : new String(files.get(obj), StandardCharsets.UTF_8).split("\n")) {
            String[] a = line.trim().split("\\s+");
            switch (a[0]) {
                case "v": v.add(new float[] {num(a[1]), num(a[2]), num(a[3])}); break;
                case "vt": vt.add(new float[] {num(a[1]), num(a[2])}); break;
                case "g": case "o": parts.add(part = new Part()); part.name = a.length > 1 ? a[1] : ""; break;
                case "usemtl": m = a.length > 1 ? a[1] : ""; break;
                case "mtllib": lib = base(line.trim().substring(6).trim()); break;
                case "f":
                    for (int i = 2; i + 1 < a.length; i++) {
                        int[] f = new int[6]; int[] k = {1, i, i + 1};
                        for (int c = 0; c < 3; c++) {
                            String[] q = a[k[c]].split("/");
                            f[c] = index(q[0], v.size()); f[3 + c] = q.length > 1 && !q[1].isEmpty() ? index(q[1], vt.size()) : -1;
                            float[] p = v.get(f[c]);
                            part.x0 = Math.min(part.x0, p[0]); part.x1 = Math.max(part.x1, p[0]); part.y0 = Math.min(part.y0, p[1]); part.y1 = Math.max(part.y1, p[1]);
                        }
                        part.faces.add(f); part.mats.add(m);
                    }
                    break;
                default:
            }
        }
        // The head is the widest part and what is near it: hands beside it stay out
        Part head = null; for (Part p : parts) if (!p.faces.isEmpty() && (head == null || (p.x1 - p.x0) * (p.y1 - p.y0) > (head.x1 - head.x0) * (head.y1 - head.y0))) head = p;
        if (head == null) return null;
        float cx = (head.x0 + head.x1) / 2, half = Math.max((head.x1 - head.x0) / 2, 1e-3f);
        int pieces = group(files, obj, parts);
        Map<String, String> picture = new HashMap<>(); String name = "";
        for (Map.Entry<String, byte[]> f : files.entrySet()) if (base(f.getKey()).equals(lib)) for (String line : new String(f.getValue(), StandardCharsets.UTF_8).split("\n")) {
            String s = line.trim(); if (s.startsWith("newmtl ")) name = s.substring(7).trim(); else if (s.startsWith("map_Kd ")) picture.put(name, base(s.substring(7).trim()));
        }
        Map<String, Integer> mats = new HashMap<>(), weld = new HashMap<>(); List<int[]> pics = new ArrayList<>(), sizes = new ArrayList<>();
        List<float[]> pts = new ArrayList<>(), uvs = new ArrayList<>(); List<int[]> tris = new ArrayList<>();
        float[] lo = {1e9f, 1e9f, 1e9f}, hi = {-1e9f, -1e9f, -1e9f};
        for (Part p : parts) {
            if (p.faces.isEmpty() || Math.abs((p.x0 + p.x1) / 2 - cx) > 2 * half) continue;
            for (int i = 0; i < p.faces.size(); i++) {
                int[] f = p.faces.get(i), q = new int[4]; float[] c = new float[6]; String mt = p.mats.get(i);
                Integer id = mats.get(mt);
                if (id == null) {
                    int[] s = new int[2], px = picture.containsKey(mt) ? images.argb(picture.get(mt), s) : null;
                    if (px == null || s[0] < 1 || s[1] < 1 || px.length < s[0] * s[1]) { px = new int[] {0xFFB0B0B0}; s = new int[] {1, 1}; }
                    mats.put(mt, id = pics.size()); pics.add(px); sizes.add(s);
                }
                for (int k = 0; k < 3; k++) {
                    float[] a = v.get(f[k]); String key = p.piece + ":" + Math.round(a[0] * 50) + "," + Math.round(a[1] * 50) + "," + Math.round(a[2] * 50);   // corners of a piece at one place are one point: no seam opens in it
                    Integer at = weld.get(key);
                    if (at == null) { weld.put(key, at = pts.size()); pts.add(new float[] {a[0], a[1], a[2], p.piece}); for (int d = 0; d < 3; d++) { lo[d] = Math.min(lo[d], a[d]); hi[d] = Math.max(hi[d], a[d]); } }
                    q[k] = at; if (f[3 + k] >= 0) { c[2 * k] = vt.get(f[3 + k])[0]; c[2 * k + 1] = vt.get(f[3 + k])[1]; }
                }
                q[3] = id; if (q[0] != q[1] && q[1] != q[2] && q[2] != q[0]) { tris.add(q); uvs.add(c); }
            }
        }
        size = hi[1] - lo[1]; if (tris.isEmpty() || !(size > 0) || !(size < 1e8f)) return null;
        for (float[] p : pts) for (int d = 0; d < 3; d++) p[d] -= (lo[d] + hi[d]) / 2;
        mid = (hi[2] - lo[2]) / 2;
        for (int pass = 0; pass < 4 && tris.size() < 12000; pass++) if (!split(pts, tris, uvs, size * .07f)) break;
        n = pts.size(); rest = new float[3 * n]; of = new int[n];
        for (int i = 0; i < n; i++) { System.arraycopy(pts.get(i), 0, rest, 3 * i, 3); of[i] = (int) pts.get(i)[3]; }
        off = new float[3 * n]; vel = new float[3 * n]; kept = new float[3 * n]; now = new float[3 * n]; nrm = new float[3 * n]; scr = new float[4 * n];
        rig(pieces);
        t = tris.size(); tri = new int[3 * t]; mat = new int[t]; uv = new float[6 * t]; double vol = 0;
        for (int i = 0; i < t; i++) {
            int[] q = tris.get(i); System.arraycopy(q, 0, tri, 3 * i, 3); mat[i] = q[3]; System.arraycopy(uvs.get(i), 0, uv, 6 * i, 6);
            float[] a = pts.get(q[0]), b = pts.get(q[1]), c = pts.get(q[2]);
            vol += a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
        }
        if (vol < 0) for (int i = 0; i < t; i++) {   // the other winding: normals point out all the same
            int x = tri[3 * i + 1]; tri[3 * i + 1] = tri[3 * i + 2]; tri[3 * i + 2] = x;
            for (int k = 0; k < 2; k++) { float y = uv[6 * i + 2 + k]; uv[6 * i + 2 + k] = uv[6 * i + 4 + k]; uv[6 * i + 4 + k] = y; }
        }
        edge = new boolean[pics.size()]; for (int i = 0; i < t; i++) if (piece[of[tri[3 * i]]].role == EYE) edge[mat[i]] = true;
        pic = pics.toArray(new int[0][]); picW = new int[pic.length]; picH = new int[pic.length]; for (int i = 0; i < pic.length; i++) { picW[i] = sizes.get(i)[0]; picH[i] = sizes.get(i)[1]; }
        return this;
    }
    /** The pieces: groups of the .obj under one node of the rig (the .dae of the same name, else any that names them). Their count; 1: no rig */
    private static int group(Map<String, byte[]> files, String obj, List<Part> parts) {
        String same = obj.substring(0, obj.length() - 4).toLowerCase(Locale.ROOT) + ".dae"; Map<String, Integer> best = null; int most = 0;
        for (Map.Entry<String, byte[]> f : files.entrySet()) {
            String k = f.getKey().toLowerCase(Locale.ROOT); if (!k.endsWith(".dae")) continue;
            Map<String, Integer> under = new HashMap<>(); java.util.ArrayDeque<String[]> open = new java.util.ArrayDeque<>(); Map<String, Integer> ids = new HashMap<>(); int count = 0;
            java.util.regex.Matcher m = java.util.regex.Pattern.compile("<node\\b([^>]*)>|</node>|<instance_(?:geometry|controller)\\b").matcher(new String(f.getValue(), StandardCharsets.UTF_8));
            while (m.find() && ++count < 200000) {
                if (m.group().startsWith("</")) { open.poll(); continue; }
                if (m.group(1) == null) { String[] me = open.poll(), up = open.peek(); if (me == null) continue; String id = up == null ? "" : up[0]; Integer i = ids.get(id); if (i == null) ids.put(id, i = ids.size()); under.put(me[1], i); open.push(me); continue; }
                if (m.group().endsWith("/>")) continue;
                java.util.regex.Matcher at = java.util.regex.Pattern.compile("\\bname=\"([^\"]*)\"").matcher(m.group(1)); open.push(new String[] {String.valueOf(m.start()), at.find() ? at.group(1) : ""});
            }
            int hit = 0; for (Part p : parts) if (!p.faces.isEmpty() && under.containsKey(p.name)) hit++;
            if (hit > most || hit == most && hit > 0 && k.equals(same)) { most = hit; best = under; }
        }
        if (best == null) return 1;
        Map<Integer, Integer> dense = new HashMap<>(); dense.put(-1, 0); 
        for (Part p : parts) if (!p.faces.isEmpty()) { Integer g = best.get(p.name); if (g == null) continue; if (!dense.containsKey(g)) dense.put(g, dense.size()); p.piece = dense.get(g); }
        return dense.size();
    }
    /** What each piece is, by its place: the widest is the head; pairs beside each other are, from the outside, ears, then from the top brows, eyes, cheeks; in the middle, the
     *  lowest is the jaw and the one over it the muzzle */
    private void rig(int count) {
        piece = new Piece[Math.max(1, count)]; for (int i = 0; i < piece.length; i++) piece[i] = new Piece();
        for (int i = 0; i < n; i++) { Piece p = piece[of[i]]; for (int d = 0; d < 3; d++) { p.lo[d] = Math.min(p.lo[d], rest[3 * i + d]); p.hi[d] = Math.max(p.hi[d], rest[3 * i + d]); } }
        List<Piece> pair = new ArrayList<>(), mids = new ArrayList<>(); Piece head = null;
        for (Piece p : piece) if (p.hi[0] >= p.lo[0] && (head == null || (p.hi[0] - p.lo[0]) * (p.hi[1] - p.lo[1]) > (head.hi[0] - head.lo[0]) * (head.hi[1] - head.lo[1]))) head = p;
        if (head == null) return;
        for (Piece p : piece) {
            if (p == head || p.hi[0] < p.lo[0]) continue;
            if (Math.abs(p.mid(0)) < size * .02f) { mids.add(p); continue; }
            for (Piece q : piece) if (q != p && q != head && Math.abs(q.mid(0) + p.mid(0)) < size * .03f && Math.abs(q.mid(1) - p.mid(1)) < size * .03f) { p.side = p.mid(0) < 0 ? -1 : 1; if (p.side > 0) pair.add(p); break; }
        }
        float half = (head.hi[0] - head.lo[0]) / 2; int seen = 0;
        pair.sort((a, b) -> Float.compare(b.mid(1), a.mid(1)));
        for (Piece p : pair) if (Math.abs(p.mid(0)) > half * .85f) p.role = EAR; else p.role = seen++ == 0 ? BROW : seen == 2 ? EYE : CHEEK;
        for (Piece q : piece) if (q.side < 0) for (Piece p : pair) if (Math.abs(q.mid(0) + p.mid(0)) < size * .03f && Math.abs(q.mid(1) - p.mid(1)) < size * .03f && q.role == HEAD) q.role = p.role;
        mids.sort((a, b) -> Float.compare(a.mid(1), b.mid(1)));
        if (mids.size() >= 2) { mids.get(0).role = JAW; mids.get(1).role = MUZZLE; }
        for (Piece p : piece) {
            for (int d = 0; d < 3; d++) p.pin[d] = p.mid(d);
            if (p.role == JAW) { p.pin[1] = p.hi[1]; p.pin[2] = p.lo[2]; } else if (p.role == MUZZLE) p.pin[2] = p.lo[2];
            else if (p.role == EAR || p.role == BROW) p.pin[0] = p.side > 0 ? p.lo[0] : p.hi[0];   // at the head's side, or by the nose
        }
        rigged = seen >= 2;
    }
    private static float num(String s) { float f = Float.parseFloat(s); if (!(Math.abs(f) < 1e8f)) throw new NumberFormatException(s); return f; }
    private static int index(String s, int count) { int i = Integer.parseInt(s); i = i < 0 ? count + i : i - 1; if (i < 0 || i >= count) throw new IndexOutOfBoundsException(s); return i; }
    /** Each edge longer than len gets a point in its middle (the same one for both its sides): a coarse model bends instead of folding */
    private static boolean split(List<float[]> pts, List<int[]> tris, List<float[]> uvs, float len) {
        Map<Long, Integer> mids = new HashMap<>(); List<int[]> out = new ArrayList<>(); List<float[]> outUv = new ArrayList<>(); boolean any = false;
        for (int i = 0; i < tris.size(); i++) {
            int[] q = tris.get(i); float[] c = uvs.get(i); int[] h = new int[3]; int cut = 0;
            for (int k = 0; k < 3; k++) {
                int a = q[k], b = q[(k + 1) % 3]; float[] p = pts.get(a), r = pts.get(b); h[k] = -1;
                if (Math.hypot(Math.hypot(p[0] - r[0], p[1] - r[1]), p[2] - r[2]) <= len) continue;
                long key = (long) Math.min(a, b) << 32 | Math.max(a, b); Integer m = mids.get(key);
                if (m == null) { mids.put(key, m = pts.size()); pts.add(new float[] {(p[0] + r[0]) / 2, (p[1] + r[1]) / 2, (p[2] + r[2]) / 2, p[3]}); }
                h[k] = m; cut++;
            }
            if (cut == 0) { out.add(q); outUv.add(c); continue; }
            any = true;
            int[] ring = new int[6]; float[][] ru = new float[6][]; int m = 0;   // the corners and the new points around; a fan from a new point covers it
            int first = -1;
            for (int k = 0; k < 3; k++) {
                ring[m] = q[k]; ru[m++] = new float[] {c[2 * k], c[2 * k + 1]};
                if (h[k] >= 0) { if (first < 0) first = m; int j = (k + 1) % 3; ring[m] = h[k]; ru[m++] = new float[] {(c[2 * k] + c[2 * j]) / 2, (c[2 * k + 1] + c[2 * j + 1]) / 2}; }
            }
            if (cut == 3) { int[][] f = {{0, 1, 5}, {1, 2, 3}, {3, 4, 5}, {1, 3, 5}}; for (int[] x : f) put(out, outUv, ring, ru, x[0], x[1], x[2], q[3]); }
            else for (int k = 1; k + 1 < m; k++) put(out, outUv, ring, ru, first, (first + k) % m, (first + k + 1) % m, q[3]);
        }
        tris.clear(); tris.addAll(out); uvs.clear(); uvs.addAll(outUv);
        return any;
    }
    private static void put(List<int[]> out, List<float[]> outUv, int[] ring, float[][] ru, int a, int b, int c, int mat) {
        out.add(new int[] {ring[a], ring[b], ring[c], mat}); outUv.add(new float[] {ru[a][0], ru[a][1], ru[b][0], ru[b][1], ru[c][0], ru[c][1]});
    }

    // ---------- Pulling ----------
    private float scale() { return Math.min(height * .86f, width * 1.02f) / size; }
    private float far() { return size * 2.6f; }   // the eye's distance from the middle
    /** A finger at a place of the picture takes the face there; false: nothing under it */
    boolean grab(int f, float x, float y) {
        if (f < 0 || f >= FINGERS || who.length == 0) return false;
        int hit = -1, reach = Math.max(4, height / 30), bx = 0, by = 0; float near = 1e9f;
        for (int j = -reach; j <= reach; j++) for (int i = -reach; i <= reach; i++) {
            int px = Math.round(x) + i, py = Math.round(y) + j; float d = i * i + j * j;
            if (px >= 0 && py >= 0 && px < width && py < height && d < near && who[py * width + px] >= 0) { near = d; hit = who[py * width + px]; bx = px; by = py; }
        }
        if (hit < 0) return false;
        int a = tri[3 * hit], b = tri[3 * hit + 1], c = tri[3 * hit + 2];
        float x0 = scr[4 * a], y0 = scr[4 * a + 1], ux = scr[4 * b] - x0, uy = scr[4 * b + 1] - y0, vx = scr[4 * c] - x0, vy = scr[4 * c + 1] - y0, det = ux * vy - vx * uy;
        float s = 0, r = 0; if (Math.abs(det) > 1e-4f) { s = ((bx - x0) * vy - vx * (by - y0)) / det; r = (ux * (by - y0) - (bx - x0) * uy) / det; }
        s = Math.max(0, Math.min(1, s)); r = Math.max(0, Math.min(1 - s, r));
        float[] m = new float[n], p = new float[3]; Piece in = piece[of[a]];
        for (int d = 0; d < 3; d++) p[d] = rest[3 * a + d] * (1 - s - r) + rest[3 * b + d] * s + rest[3 * c + d] * r;
        boolean whole = !rigged || in.role == HEAD;   // the skull: all near it comes along; a piece: itself first, what is around it less
        float wide = (float) Math.hypot(in.hi[0] - in.lo[0], in.hi[1] - in.lo[1]), R = whole ? size * .27f : Math.max(size * .2f, wide * (in.role == EYE ? 2.2f : .95f)), O = size * .2f;
        for (int i = 0; i < n; i++) {
            boolean own = whole || piece[of[i]] == in; float dx = rest[3 * i] - p[0], dy = rest[3 * i + 1] - p[1], dz = rest[3 * i + 2] - p[2], D = own ? R : O, q = 1 - (dx * dx + dy * dy + dz * dz) / (D * D);
            if (q > 0) m[i] = own ? q * q : q * q * (piece[of[i]].role == EYE ? .3f : .6f);
        }
        w[f] = m; on[f] = true; at[3 * f] = x; at[3 * f + 1] = y; at[3 * f + 2] = 1 / scr[4 * a + 3]; tx[f] = x; ty[f] = y; Arrays.fill(pull, 3 * f, 3 * f + 3, 0);
        return true;
    }
    void drag(int f, float x, float y) { if (f >= 0 && f < FINGERS) { tx[f] = x; ty[f] = y; if (on[f]) haul(f); } }
    private final float[] tx = new float[FINGERS], ty = new float[FINGERS];   // where each finger is
    private void haul(int f) {   // the pull that brings the place taken under the finger, as the head is turned now
        float k = at[3 * f + 2] / (far() * scale()), dx = (tx[f] - at[3 * f]) * k, dy = -(ty[f] - at[3 * f + 1]) * k, len = (float) Math.hypot(dx, dy), most = size * .75f;
        if (len > most) { dx *= most / len; dy *= most / len; len = most; }
        float dz = len * .22f;   // a little towards the eye: it stretches off the face
        float cr = (float) Math.cos(-rz), sr = (float) Math.sin(-rz), ex = cr * dx - sr * dy; dy = sr * dx + cr * dy; dx = ex;
        float cy = (float) Math.cos(ry), sy = (float) Math.sin(ry), cp = (float) Math.cos(rx), sp = (float) Math.sin(rx), y1 = cp * dy + sp * dz, z1 = -sp * dy + cp * dz;   // back out of the view's turn
        pull[3 * f] = cy * dx - sy * z1; pull[3 * f + 1] = y1; pull[3 * f + 2] = sy * dx + cy * z1;
    }

    // ---------- Moving by itself ----------
    private final java.util.Random dice = new java.util.Random(64);
    private float clock, calm = 1, rx, ry, rz, gape, wide, frown, tilt, gazeX, gazeY, seekX, seekY, seekAt, blinkAt = 1.5f, mood, crook, moodAt = 2, talkAt = 5, talkTo, flickAt = 3, shake;
    private boolean looking; private float lookX, lookY;   // a finger beside the face: looked at, and turned after
    /** A finger on the screen that holds nothing: the eyes go to it (false: it left) */
    void look(boolean there, float x, float y) { looking = there; lookX = x; lookY = y; }
    boolean alive() { return rigged; }
    private static float near(float v, float to, float rate, float dt) { return v + (to - v) * (1 - (float) Math.exp(-rate * dt)); }
    private void live(float dt) {
        if (!rigged) { rx = pitch; ry = yaw; rz = 0; return; }
        clock += dt; float t = clock, pulled = 0; int held = 0; float hx = 0, hy = 0;
        for (int f = 0; f < FINGERS; f++) if (on[f]) { held++; hx += tx[f]; hy += ty[f]; pulled = Math.max(pulled, (float) Math.sqrt(pull[3 * f] * pull[3 * f] + pull[3 * f + 1] * pull[3 * f + 1]) / size); }
        boolean eyes = held > 0 || looking; if (held > 0) { hx /= held; hy /= held; } else { hx = lookX; hy = lookY; }
        calm = near(calm, held > 0 ? .15f : 1, 6, dt); shake = near(shake, 0, 2.2f, dt);
        // the eyes: at the finger, or about, now and then straight ahead
        if (t > seekAt) { seekAt = t + .7f + dice.nextFloat() * 1.9f; boolean ahead = dice.nextInt(3) == 0; seekX = ahead ? 0 : dice.nextFloat() * 1.6f - .8f; seekY = ahead ? 0 : dice.nextFloat() * 1.1f - .55f; }
        gazeX = near(gazeX, seekX, 16, dt); gazeY = near(gazeY, seekY, 16, dt);
        // the head: slow sway, a little after its eyes
        float toX = eyes ? Math.max(-1, Math.min(1, (hx - width / 2f) / (width * .5f))) : gazeX * .5f, toY = eyes ? Math.max(-1, Math.min(1, (hy - height / 2f) / (height * .5f))) : gazeY * .4f;
        ry = near(ry, yaw + (.09f * (float) Math.sin(t * .8f) + .2f * toX) * calm, 5, dt); rx = near(rx, pitch + (.05f * (float) Math.sin(t * 1.15f + 1) + .13f * toY) * calm, 5, dt);
        rz = near(rz, (.045f * (float) Math.sin(t * .55f + 2)) * calm, 5, dt) + shake * .05f * (float) Math.sin(t * 31) * dt * 60 * .3f;
        // what it makes of things: pulled, it gapes; else a frown, a raised brow, some chatter
        if (t > moodAt) { moodAt = t + 1.8f + dice.nextFloat() * 3; mood = dice.nextFloat() * 2 - 1; crook = dice.nextInt(3) == 0 ? dice.nextFloat() * 2 - 1 : 0; }
        if (t > talkAt) { talkTo = t + .8f + dice.nextFloat() * 1.4f; talkAt = talkTo + 4 + dice.nextFloat() * 6; }
        float say = t < talkTo && held == 0 ? .16f + .15f * (float) Math.sin(t * 17) * (float) Math.sin(t * 5.3f) : .02f + .015f * (float) Math.sin(t * 1.7f);
        gape = near(gape, held > 0 ? Math.min(.5f, .1f + pulled * 1.1f) : say + shake * .25f, held > 0 ? 9 : 22, dt);
        wide = near(wide, held > 0 ? Math.min(1, .3f + pulled * 2) : shake, 10, dt); frown = near(frown, held > 0 ? -1.2f : mood, 7, dt); tilt = near(tilt, held > 0 ? 0 : crook, 7, dt);
        if (t > blinkAt + .17f) blinkAt = t + (dice.nextInt(5) == 0 ? .12f : 1.6f + dice.nextFloat() * 3.4f);
        float shut = t < blinkAt || held > 0 ? 0 : (float) Math.sin(Math.PI * Math.min(1, (t - blinkAt) / .17f));
        if (t > flickAt + .5f) flickAt = t + 2 + dice.nextFloat() * 4;
        float flick = t < flickAt ? 0 : (float) Math.sin((t - flickAt) * 25) * (1 - (t - flickAt) / .5f);
        for (Piece p : piece) {
            Arrays.fill(p.turn, 0); Arrays.fill(p.move, 0); p.tall = 1;
            switch (p.role) {
                case EYE: {
                    float ax = gazeX * .42f, ay = gazeY * .3f;
                    if (eyes) { ax = .5f * soft((hx - p.sx) / (width * .16f)); ay = .4f * soft((hy - p.sy) / (height * .2f)); }   // each on its own: a finger on the nose crosses them
                    p.turn[1] = p.gx = near(p.gx, ax, 18, dt); p.turn[0] = p.gy = near(p.gy, ay, 18, dt); p.tall = 1 - .8f * shut; p.move[2] = size * .012f * wide; break; }
                case BROW: p.move[1] = size * (-.012f * Math.max(0, frown) + .02f * Math.max(0, -frown) + .022f * wide - .034f * shut + .012f * tilt * p.side); p.move[2] = size * .012f * shut; p.turn[2] = p.side * (.16f * frown - .12f * wide) ; break;
                case CHEEK: p.move[1] = size * (.012f * shut + .006f * Math.max(0, frown) - .02f * gape); break;
                case MUZZLE: p.turn[0] = -.22f * gape - .03f * Math.max(0, mood) * calm; break;
                case JAW: p.turn[0] = gape; break;
                case EAR: p.turn[2] = p.side * (.05f * (float) Math.sin(t * .9f) + .16f * flick - .3f * wide); p.turn[1] = p.side * .12f * flick; break;
                default:
            }
        }
    }
    private static float soft(float v) { return v / (float) Math.sqrt(1 + v * v); }

    void release(int f) {
        if (f < 0 || f >= FINGERS || !on[f]) return;
        on[f] = false; shake = Math.min(1, shake + (float) Math.sqrt(pull[3 * f] * pull[3 * f] + pull[3 * f + 1] * pull[3 * f + 1]) / size * 2.5f); if (!hold) return;
        float most = size * .9f;
        for (int i = 0; i < n; i++) if (w[f][i] > 0) {
            float l = 0; for (int d = 0; d < 3; d++) { kept[3 * i + d] += w[f][i] * pull[3 * f + d]; l += kept[3 * i + d] * kept[3 * i + d]; }
            if (l > most * most) { l = most / (float) Math.sqrt(l); for (int d = 0; d < 3; d++) kept[3 * i + d] *= l; }
        }
    }
    /** Back to its own shape, by the springs */
    void reset() { Arrays.fill(kept, 0); yaw = pitch = 0; }

    /** dt seconds on; false: all still (a face with a rig never is) */
    boolean step(float dt) {
        live(Math.min(dt, .07f)); for (int f = 0; f < FINGERS; f++) if (on[f]) haul(f);
        int k = Math.max(1, Math.min(8, Math.round(dt * 120))); float h = Math.min(dt, .07f) / k, most = 0; boolean held = false; for (boolean b : on) held |= b;
        for (int s = 0; s < k; s++) for (int i = 0; i < n; i++) {
            float grip = 0; for (int f = 0; f < FINGERS; f++) if (on[f]) grip = Math.max(grip, w[f][i]);
            float stiff = 270 + grip * 1100, damp = 4.4f + grip * 55;   // let go: about 2.6 swings a second, a few of them
            for (int d = 0; d < 3; d++) {
                int j = 3 * i + d; float to = kept[j]; for (int f = 0; f < FINGERS; f++) if (on[f]) to += w[f][i] * pull[3 * f + d];
                vel[j] = (vel[j] + h * stiff * (to - off[j])) / (1 + h * damp); off[j] += h * vel[j];
                most = Math.max(most, Math.max(Math.abs(vel[j]) * .06f, Math.abs(to - off[j])));
            }
        }
        busy = held || most > size * .0012f;
        return busy || rigged;
    }
    private boolean busy;
    /** Pulled, or swinging back: worth every frame */
    boolean busy() { return busy; }
    /** The farthest any point is from its place, of the model's height */
    float stretch() { float m = 0; for (int i = 0; i < n; i++) m = Math.max(m, (float) Math.hypot(Math.hypot(off[3 * i], off[3 * i + 1]), off[3 * i + 2])); return m / size; }

    // ---------- Drawing ----------
    void resize(int w, int h) { width = w; height = h; pixels = new int[w * h]; z = new float[w * h]; who = new int[w * h]; }
    void draw() {
        Arrays.fill(pixels, 0); Arrays.fill(z, 0); Arrays.fill(who, -1);
        if (!rigged) { rx = pitch; ry = yaw; rz = 0; }
        float cy = (float) Math.cos(ry), sy = (float) Math.sin(ry), cp = (float) Math.cos(rx), sp = (float) Math.sin(rx), cr = (float) Math.cos(rz), sr = (float) Math.sin(rz), far = far(), k = far * scale();
        float[][] turn = new float[piece.length][];
        for (int i = 0; i < piece.length; i++) {
            Piece p = piece[i]; if (p.role == HEAD) continue;
            float a = (float) Math.cos(p.turn[0]), b = (float) Math.sin(p.turn[0]), c = (float) Math.cos(p.turn[1]), d = (float) Math.sin(p.turn[1]), e = (float) Math.cos(p.turn[2]), f = (float) Math.sin(p.turn[2]);
            turn[i] = new float[] {c * e, -c * f, d,  a * f + b * d * e, a * e - b * d * f, -b * c,  b * f - a * d * e, b * e + a * d * f, a * c};   // about x after y after z
        }
        for (int i = 0; i < n; i++) {
            float x = rest[3 * i], y = rest[3 * i + 1], q = rest[3 * i + 2]; float[] m = turn[of[i]];
            if (m != null) {
                Piece p = piece[of[i]]; float u = x - p.pin[0], v = y - p.pin[1], o = q - p.pin[2];
                x = p.pin[0] + p.move[0] + m[0] * u + m[1] * v + m[2] * o; y = p.pin[1] + p.move[1] + (m[3] * u + m[4] * v + m[5] * o) * p.tall; q = p.pin[2] + p.move[2] + m[6] * u + m[7] * v + m[8] * o;
            }
            x += off[3 * i]; y += off[3 * i + 1]; q += off[3 * i + 2];
            float X = cy * x + sy * q, Z = -sy * x + cy * q, Y = cp * y - sp * Z; Z = sp * y + cp * Z; float T = cr * X - sr * Y; Y = sr * X + cr * Y; X = T;
            now[3 * i] = X; now[3 * i + 1] = Y; now[3 * i + 2] = Z;
            float iz = 1 / Math.max(far * .2f, far - Z + mid * .4f); scr[4 * i] = width / 2f + X * k * iz; scr[4 * i + 1] = height / 2f - Y * k * iz; scr[4 * i + 3] = iz;
        }
        for (Piece p : piece) p.sx = p.sy = p.count = 0;
        for (int i = 0; i < n; i++) { Piece p = piece[of[i]]; p.sx += scr[4 * i]; p.sy += scr[4 * i + 1]; p.count++; }
        for (Piece p : piece) if (p.count > 0) { p.sx /= p.count; p.sy /= p.count; }
        Arrays.fill(nrm, 0);
        for (int i = 0; i < t; i++) {
            int a = 3 * tri[3 * i], b = 3 * tri[3 * i + 1], c = 3 * tri[3 * i + 2];
            float ax = now[b] - now[a], ay = now[b + 1] - now[a + 1], az = now[b + 2] - now[a + 2], bx = now[c] - now[a], by = now[c + 1] - now[a + 1], bz = now[c + 2] - now[a + 2];
            float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
            for (int p : new int[] {a, b, c}) { nrm[p] += nx; nrm[p + 1] += ny; nrm[p + 2] += nz; }
        }
        for (int i = 0; i < n; i++) {   // light from the upper left, before the face
            float x = nrm[3 * i], y = nrm[3 * i + 1], q = nrm[3 * i + 2], l = (float) Math.sqrt(x * x + y * y + q * q), d = l > 0 ? (-.4f * x + .5f * y + .77f * q) / l : 0;
            scr[4 * i + 2] = .58f + .52f * Math.max(0, d) + .35f * (float) Math.pow(Math.max(0, d), 12);
        }
        for (int i = 0; i < t; i++) fill(i);
    }
    private void fill(int i) {
        int a = 4 * tri[3 * i], b = 4 * tri[3 * i + 1], c = 4 * tri[3 * i + 2];
        float x0 = scr[a], y0 = scr[a + 1], x1 = scr[b], y1 = scr[b + 1], x2 = scr[c], y2 = scr[c + 1], det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (Math.abs(det) < 1e-3f) return;
        int lx = Math.max(0, (int) Math.ceil(Math.min(x0, Math.min(x1, x2)))), hx = Math.min(width - 1, (int) Math.floor(Math.max(x0, Math.max(x1, x2))));
        int ly = Math.max(0, (int) Math.ceil(Math.min(y0, Math.min(y1, y2)))), hy = Math.min(height - 1, (int) Math.floor(Math.max(y0, Math.max(y1, y2))));
        float za = scr[a + 3], zb = scr[b + 3], zc = scr[c + 3]; int[] px = pic[mat[i]]; int tw = picW[mat[i]], th = picH[mat[i]], o = 6 * i;
        float ua = uv[o] * za, va = uv[o + 1] * za, ub = uv[o + 2] * zb, vb = uv[o + 3] * zb, uc = uv[o + 4] * zc, vc = uv[o + 5] * zc, inv = 1 / det;
        float sx = (y2 - y0) * inv, rx = -(y1 - y0) * inv, dz = -(sx + rx) * za + sx * zb + rx * zc, du = -(sx + rx) * ua + sx * ub + rx * uc, dv = -(sx + rx) * va + sx * vb + rx * vc; boolean stop = edge[mat[i]];
        for (int y = ly; y <= hy; y++) {
          float s = ((lx - x0) * (y2 - y0) - (x2 - x0) * (y - y0)) * inv, r = ((x1 - x0) * (y - y0) - (lx - x0) * (y1 - y0)) * inv; int from = 0, to = hx - lx;   // the pixels of this line inside its three sides
          for (int side = 0; side < 3; side++) {
              float v = (side == 0 ? s : side == 1 ? r : 1 - s - r) + 1e-4f, d = side == 0 ? sx : side == 1 ? rx : -(sx + rx);
              if (d > 1e-9f) from = Math.max(from, (int) Math.ceil(-v / d)); else if (d < -1e-9f) to = Math.min(to, (int) Math.floor(-v / d)); else if (v < 0) to = -1;
          }
          if (from > to) continue;
          s += from * sx; r += from * rx; float q0 = 1 - s - r, izz = q0 * za + s * zb + r * zc, uu = q0 * ua + s * ub + r * uc, vv = q0 * va + s * vb + r * vc;
          for (int x = from, at = y * width + lx + from; x <= to; x++, at++, s += sx, r += rx, izz += dz, uu += du, vv += dv) {
            float iz = izz, q = 1 - s - r; if (iz <= z[at]) continue;
            float w = 1 / iz, u = uu * w * tw - .5f, v = (1 - vv * w) * th - .5f;
            if (stop) { u = Math.max(0, Math.min(tw - 1.001f, u)); v = Math.max(0, Math.min(th - 1.001f, v)); }
            int iu = (int) u, iv = (int) v; if (iu > u) iu--; if (iv > v) iv--; int fu = (int) ((u - iu) * 256), fv = (int) ((v - iv) * 256);
            int u0 = Math.floorMod(iu, tw), u1 = u0 + 1 == tw ? 0 : u0 + 1, v0 = Math.floorMod(iv, th) * tw, v1 = v0 + tw == th * tw ? 0 : v0 + tw;
            int p0 = px[v0 + u0], p1 = px[v0 + u1], p2 = px[v1 + u0], p3 = px[v1 + u1], w0 = (256 - fu) * (256 - fv), w1 = fu * (256 - fv), w2 = (256 - fu) * fv, w3 = fu * fv;
            if (((p0 >>> 24) * w0 + (p1 >>> 24) * w1 + (p2 >>> 24) * w2 + (p3 >>> 24) * w3) >>> 16 < 110) continue;   // a cut-out's hole
            float l = q * scr[a + 2] + s * scr[b + 2] + r * scr[c + 2]; int out = 0xFF;
            for (int sh = 16; sh >= 0; sh -= 8) { int g = ((p0 >> sh & 255) * w0 + (p1 >> sh & 255) * w1 + (p2 >> sh & 255) * w2 + (p3 >> sh & 255) * w3) >>> 16; out = out << 8 | Math.min(255, (int) (g * l)); }
            z[at] = iz; who[at] = i; pixels[at] = out;
          }
        }
    }
}
